#include "pack/host_vfs.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace artc {
namespace {

namespace fs = std::filesystem;

enum class RootRead { Missing, Ok, Error };

struct IndexEntry {
    std::string actual; // real on-disk relative path, '/' separated
    bool is_dir = false;
};

struct VfsRootState {
    HostVfs::Root root;
    std::string compare_path; // normalized for SetWritableRoot matching
    bool index_built = false;
    std::unordered_map<std::string, IndexEntry> index;
};

struct FsLookup {
    bool found = false;
    bool is_dir = false;
    std::string actual;
};

std::string AsciiLower(std::string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string JoinPath(const std::string &root, const std::string &rel) {
    if (rel.empty()) return root;
    std::string r = root;
    while (!r.empty() && (r.back() == '/' || r.back() == '\\')) r.pop_back();
    if (r.empty()) return rel;
    return r + "/" + rel;
}

fs::path RootFsPath(const std::string &root) {
    return root.empty() ? fs::path(".") : fs::u8path(root);
}

std::string RootCompare(const std::string &root) {
    fs::path p = root.empty() ? fs::path(".") : fs::u8path(root);
    std::error_code ec;
    fs::path c = fs::weakly_canonical(p, ec);
    if (!ec) p = c;
    std::string s = p.lexically_normal().generic_u8string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

bool NormalizeImpl(const std::string &name, bool allow_root,
                   std::string *out) {
    if (name.find('\0') != std::string::npos) return false;
    if (name.find(':') != std::string::npos) return false;
    if (!name.empty() && (name[0] == '/' || name[0] == '\\')) return false;
    std::string normalized;
    size_t pos = 0;
    bool invalid = false;
    while (pos <= name.size()) {
        size_t end = name.find_first_of("/\\", pos);
        const std::string seg = name.substr(
            pos, end == std::string::npos ? std::string::npos : end - pos);
        if (seg == "..") {
            invalid = true;
            break;
        }
        if (!seg.empty() && seg != ".") {
            if (!normalized.empty()) normalized += '/';
            normalized += seg;
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    if (invalid || (!allow_root && normalized.empty())) return false;
    if (out) *out = normalized;
    return true;
}

bool SplitSegments(const std::string &logical, std::vector<std::string> *out) {
    out->clear();
    size_t pos = 0;
    while (pos < logical.size()) {
        size_t slash = logical.find('/', pos);
        const std::string seg = logical.substr(
            pos, slash == std::string::npos ? std::string::npos : slash - pos);
        if (!seg.empty()) out->push_back(seg);
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return !out->empty();
}

int64_t FileMtime(const fs::path &p) {
    std::error_code ec;
    const auto ft = fs::last_write_time(p, ec);
    if (ec) return 0;
    const auto now_ft = fs::file_time_type::clock::now();
    const auto now_sys = std::chrono::system_clock::now();
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - now_ft + now_sys);
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch())
            .count());
}

enum class ExactResult { Missing, Blocked, Found };

// Checks an exact logical path under `root` without following symbolic links
// in any component. `Blocked` means a symlink (or a non-directory parent) was
// encountered, so the exact spelling cannot be used; the folded index may
// still hold a different, real spelling.
ExactResult ExactStatus(const std::string &root, const std::string &logical,
                        fs::file_status *out) {
    std::vector<std::string> segments;
    if (!SplitSegments(logical, &segments)) return ExactResult::Missing;
    fs::path p = RootFsPath(root);
    for (size_t i = 0; i < segments.size(); ++i) {
        p /= fs::u8path(segments[i]);
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(p, ec);
        if (ec || st.type() == fs::file_type::not_found ||
            st.type() == fs::file_type::none)
            return ExactResult::Missing;
        if (fs::is_symlink(st)) return ExactResult::Blocked;
        if (i + 1 < segments.size() && !fs::is_directory(st))
            return ExactResult::Missing;
        if (i + 1 == segments.size()) {
            *out = st;
            return ExactResult::Found;
        }
    }
    return ExactResult::Missing;
}

void BuildIndex(VfsRootState &rs) {
    if (rs.index_built) return;
    rs.index_built = true;
    const fs::path rootp = RootFsPath(rs.root.path);
    std::error_code ec;
    if (!fs::is_directory(rootp, ec)) return;

    struct Pending {
        fs::path dir;
        std::string rel;
    };
    std::vector<Pending> pending;
    pending.push_back({rootp, ""});
    while (!pending.empty()) {
        Pending cur = std::move(pending.back());
        pending.pop_back();
        std::error_code dec;
        fs::directory_iterator it(cur.dir,
                                  fs::directory_options::skip_permission_denied,
                                  dec),
            end;
        if (dec) continue;
        std::vector<fs::directory_entry> entries;
        for (; it != end; it.increment(dec)) {
            if (dec) {
                dec.clear();
                break;
            }
            entries.push_back(*it);
        }
        std::sort(entries.begin(), entries.end(),
                  [](const fs::directory_entry &a, const fs::directory_entry &b) {
                      return a.path().filename().generic_u8string() <
                             b.path().filename().generic_u8string();
                  });
        for (const auto &de : entries) {
            std::error_code sec;
            const fs::file_status st = de.symlink_status(sec);
            if (sec || fs::is_symlink(st)) continue;
            const std::string fname = de.path().filename().generic_u8string();
            if (fname.empty()) continue;
            const std::string rel =
                cur.rel.empty() ? fname : cur.rel + "/" + fname;
            if (fs::is_directory(st)) {
                rs.index.emplace(AsciiLower(rel), IndexEntry{rel, true});
                pending.push_back({de.path(), rel});
            } else if (fs::is_regular_file(st)) {
                rs.index.emplace(AsciiLower(rel), IndexEntry{rel, false});
            }
        }
    }
}

// Caller holds the VFS mutex.
FsLookup LookupFs(VfsRootState &rs, const std::string &logical, bool want_dir) {
    fs::file_status st;
    const ExactResult exact = ExactStatus(rs.root.path, logical, &st);
    if (exact == ExactResult::Found) {
        const bool type_matches =
            want_dir ? fs::is_directory(st) : fs::is_regular_file(st);
        if (!type_matches) {
            // The exact spelling exists with the other type; do not fall
            // through to a differently-cased entry in the same root.
            return FsLookup{};
        }
        // On a case-insensitive filesystem (APFS/NTFS defaults) an exact
        // probe also matches a differently-cased on-disk name. Resolve the
        // real spelling through the lazy index before falling back to the
        // query spelling. `equivalent` keeps this safe when a case-sensitive
        // root holds two casing variants or the index is stale: only use the
        // indexed spelling when both paths name the same object.
        BuildIndex(rs);
        const auto it = rs.index.find(AsciiLower(logical));
        if (it != rs.index.end() && it->second.is_dir == want_dir &&
            it->second.actual != logical) {
            std::error_code ec;
            const fs::path exact_path =
                RootFsPath(rs.root.path) / fs::u8path(logical);
            const fs::path indexed_path =
                RootFsPath(rs.root.path) / fs::u8path(it->second.actual);
            if (fs::equivalent(exact_path, indexed_path, ec) && !ec)
                return FsLookup{true, want_dir, it->second.actual};
        }
        return FsLookup{true, want_dir, logical};
    }
    // Missing or blocked exact path: consult the real directory index, which
    // never contains symbolic links.
    BuildIndex(rs);
    const auto it = rs.index.find(AsciiLower(logical));
    if (it == rs.index.end()) return FsLookup{};
    if (it->second.is_dir != want_dir) return FsLookup{};
    return FsLookup{true, it->second.is_dir, it->second.actual};
}

bool ReadWholeFile(const fs::path &p, std::vector<uint8_t> *out) {
    out->clear();
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) return false;
    const uint64_t size = fs::file_size(p, ec);
    if (ec || size > 0x7fffffffULL) return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (size) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        if (!in.read(reinterpret_cast<char *>(bytes.data()),
                     static_cast<std::streamsize>(size)))
            return false;
    }
    *out = std::move(bytes);
    return true;
}

bool ReadRangeFile(const fs::path &p, uint64_t offset, size_t size,
                   std::vector<uint8_t> *out) {
    out->clear();
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) return false;
    const uint64_t fsz = fs::file_size(p, ec);
    if (ec) return false;
    if (offset >= fsz || size == 0) return true;
    const size_t want = static_cast<size_t>(
        std::min<uint64_t>(static_cast<uint64_t>(size), fsz - offset));
    std::vector<uint8_t> bytes(want);
    if (want) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return false;
        in.seekg(static_cast<std::streamoff>(offset));
        if (!in) return false;
        if (!in.read(reinterpret_cast<char *>(bytes.data()),
                     static_cast<std::streamsize>(want)))
            return false;
    }
    *out = std::move(bytes);
    return true;
}

} // namespace

struct HostVfs::Impl {
    Provider provider;
    std::vector<VfsRootState> roots;
    mutable std::mutex mutex;

    Resolved MakeResolved(const VfsRootState &rs, size_t index,
                          const std::string &logical, bool via_provider,
                          const std::string &actual) const {
        Resolved r;
        r.root_index = index;
        r.label = rs.root.label;
        r.root = rs.root.path;
        r.logical = logical;
        r.actual = actual;
        r.via_provider = via_provider;
        r.full_path = JoinPath(rs.root.path, actual);
        return r;
    }

    // ---- read ----------------------------------------------------------
    RootRead ReadRoot(size_t index, const std::string &logical,
                      std::vector<uint8_t> *out, Resolved *resolved) const {
        const VfsRootState &rs = roots[index];
        const std::string full = JoinPath(rs.root.path, logical);
        if (provider.read) {
            std::vector<uint8_t> bytes;
            if (provider.read(full, bytes)) {
                *out = std::move(bytes);
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return RootRead::Ok;
            }
            // Provider declined; fall back to this root's filesystem.
        } else if (provider.readRange) {
            std::vector<uint8_t> all;
            uint64_t offset = 0;
            bool started = false;
            const size_t kChunk = 256 * 1024;
            while (true) {
                std::vector<uint8_t> chunk;
                if (!provider.readRange(full, offset, kChunk, chunk)) {
                    if (!started) break; // provider miss -> filesystem fallback
                    return RootRead::Error;
                }
                started = true;
                if (chunk.size() > kChunk) return RootRead::Error;
                if (chunk.empty()) break;
                all.insert(all.end(), chunk.begin(), chunk.end());
                offset += chunk.size();
                if (chunk.size() < kChunk) break;
            }
            if (started) {
                *out = std::move(all);
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return RootRead::Ok;
            }
        }
        FsLookup hit;
        {
            std::lock_guard<std::mutex> lock(mutex);
            hit = LookupFs(const_cast<VfsRootState &>(rs), logical, false);
        }
        if (!hit.found) return RootRead::Missing;
        std::vector<uint8_t> bytes;
        const fs::path p = RootFsPath(rs.root.path) / fs::u8path(hit.actual);
        if (!ReadWholeFile(p, &bytes)) return RootRead::Error;
        *out = std::move(bytes);
        if (resolved)
            *resolved =
                MakeResolved(rs, index, logical, false, hit.actual);
        return RootRead::Ok;
    }

    // ---- read range ----------------------------------------------------
    RootRead ReadRangeRoot(size_t index, const std::string &logical,
                           uint64_t offset, size_t size,
                           std::vector<uint8_t> *out, Resolved *resolved) const {
        out->clear();
        const VfsRootState &rs = roots[index];
        const std::string full = JoinPath(rs.root.path, logical);
        if (provider.stat) {
            HostVfs::Stat pst;
            if (provider.stat(full, pst) && pst.exists) {
                if (pst.is_directory) {
                    // Directory in the provider: not a file; use the
                    // filesystem fallback for this root.
                } else if (provider.readRange || provider.read) {
                    if (offset >= pst.size || size == 0) {
                        if (resolved)
                            *resolved = MakeResolved(rs, index, logical, true,
                                                     logical);
                        return RootRead::Ok;
                    }
                    const size_t want = static_cast<size_t>(
                        std::min<uint64_t>(static_cast<uint64_t>(size),
                                           pst.size - offset));
                    if (provider.readRange) {
                        std::vector<uint8_t> chunk;
                        if (!provider.readRange(full, offset, want, chunk))
                            return RootRead::Error;
                        if (chunk.size() > want) return RootRead::Error;
                        *out = std::move(chunk);
                    } else {
                        std::vector<uint8_t> whole;
                        if (!provider.read(full, whole)) return RootRead::Error;
                        if (offset < whole.size()) {
                            const size_t n = static_cast<size_t>(
                                std::min<uint64_t>(static_cast<uint64_t>(want),
                                                   whole.size() - offset));
                            out->assign(
                                whole.begin() + static_cast<std::ptrdiff_t>(offset),
                                whole.begin() +
                                    static_cast<std::ptrdiff_t>(offset + n));
                        }
                    }
                    if (resolved)
                        *resolved = MakeResolved(rs, index, logical, true,
                                                 logical);
                    return RootRead::Ok;
                }
            }
            // Provider stat answered missing/unsupported or directory:
            // fall through to the filesystem (never probe readRange here,
            // since stat is the authoritative provider description).
        } else if (provider.readRange || provider.read) {
            if (provider.readRange) {
                std::vector<uint8_t> chunk;
                if (provider.readRange(full, offset, size, chunk)) {
                    if (chunk.size() > size) return RootRead::Error;
                    *out = std::move(chunk);
                    if (resolved)
                        *resolved = MakeResolved(rs, index, logical, true,
                                                 logical);
                    return RootRead::Ok;
                }
            } else {
                std::vector<uint8_t> whole;
                if (provider.read(full, whole)) {
                    if (offset < whole.size() && size > 0) {
                        const size_t n = static_cast<size_t>(
                            std::min<uint64_t>(static_cast<uint64_t>(size),
                                               whole.size() - offset));
                        out->assign(
                            whole.begin() + static_cast<std::ptrdiff_t>(offset),
                            whole.begin() +
                                static_cast<std::ptrdiff_t>(offset + n));
                    }
                    if (resolved)
                        *resolved = MakeResolved(rs, index, logical, true,
                                                 logical);
                    return RootRead::Ok;
                }
            }
        }
        FsLookup hit;
        {
            std::lock_guard<std::mutex> lock(mutex);
            hit = LookupFs(const_cast<VfsRootState &>(rs), logical, false);
        }
        if (!hit.found) return RootRead::Missing;
        std::vector<uint8_t> bytes;
        const fs::path p = RootFsPath(rs.root.path) / fs::u8path(hit.actual);
        if (!ReadRangeFile(p, offset, size, &bytes)) return RootRead::Error;
        *out = std::move(bytes);
        if (resolved)
            *resolved = MakeResolved(rs, index, logical, false, hit.actual);
        return RootRead::Ok;
    }

    // ---- stat ----------------------------------------------------------
    bool StatFileRoot(size_t index, const std::string &logical,
                      HostVfs::Stat *out, Resolved *resolved) const {
        const VfsRootState &rs = roots[index];
        const std::string full = JoinPath(rs.root.path, logical);
        if (provider.stat) {
            HostVfs::Stat pst;
            if (provider.stat(full, pst) && pst.exists) {
                if (pst.is_directory) return false;
                // A provider file is only considered a readable resource when
                // the provider can also serve its bytes; otherwise Stat could
                // report a file that Read (filesystem fallback) cannot see.
                if (!provider.read && !provider.readRange) {
                    // Fall through to the filesystem implementation below.
                } else {
                    pst.exists = true;
                    pst.is_directory = false;
                    *out = pst;
                    if (resolved)
                        *resolved =
                            MakeResolved(rs, index, logical, true, logical);
                    return true;
                }
            }
            // Provider stat missing/unsupported: filesystem fallback.
        } else if (provider.read) {
            std::vector<uint8_t> bytes;
            if (provider.read(full, bytes)) {
                HostVfs::Stat st;
                st.exists = true;
                st.is_directory = false;
                st.size = bytes.size();
                *out = st;
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return true;
            }
        } else if (provider.readRange) {
            uint64_t offset = 0;
            bool started = false;
            uint64_t total = 0;
            const size_t kChunk = 256 * 1024;
            while (true) {
                std::vector<uint8_t> chunk;
                if (!provider.readRange(full, offset, kChunk, chunk)) {
                    if (!started) break;
                    return false;
                }
                started = true;
                if (chunk.empty()) break;
                if (chunk.size() > kChunk) return false;
                total += chunk.size();
                offset += chunk.size();
                if (chunk.size() < kChunk) break;
            }
            if (started) {
                HostVfs::Stat st;
                st.exists = true;
                st.is_directory = false;
                st.size = total;
                *out = st;
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return true;
            }
        }
        FsLookup hit;
        {
            std::lock_guard<std::mutex> lock(mutex);
            hit = LookupFs(const_cast<VfsRootState &>(rs), logical, false);
        }
        if (!hit.found) return false;
        HostVfs::Stat st;
        st.exists = true;
        st.is_directory = false;
        const fs::path p = RootFsPath(rs.root.path) / fs::u8path(hit.actual);
        std::error_code ec;
        const uint64_t fsz = fs::file_size(p, ec);
        if (ec) return false;
        st.size = fsz;
        st.mtime = FileMtime(p);
        *out = st;
        if (resolved)
            *resolved = MakeResolved(rs, index, logical, false, hit.actual);
        return true;
    }

    bool StatDirRoot(size_t index, const std::string &logical,
                     HostVfs::Stat *out, Resolved *resolved) const {
        const VfsRootState &rs = roots[index];
        const std::string full = JoinPath(rs.root.path, logical);
        if (provider.stat) {
            HostVfs::Stat pst;
            if (provider.stat(full, pst) && pst.exists) {
                if (!pst.is_directory) return false;
                pst.exists = true;
                pst.is_directory = true;
                *out = pst;
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return true;
            }
        } else if (provider.list) {
            std::vector<std::string> names;
            if (provider.list(full, names)) {
                HostVfs::Stat st;
                st.exists = true;
                st.is_directory = true;
                *out = st;
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                return true;
            }
        }
        FsLookup hit;
        {
            std::lock_guard<std::mutex> lock(mutex);
            hit = LookupFs(const_cast<VfsRootState &>(rs), logical, true);
        }
        if (!hit.found) return false;
        HostVfs::Stat st;
        st.exists = true;
        st.is_directory = true;
        const fs::path p = RootFsPath(rs.root.path) / fs::u8path(hit.actual);
        st.mtime = FileMtime(p);
        *out = st;
        if (resolved)
            *resolved = MakeResolved(rs, index, logical, false, hit.actual);
        return true;
    }

    bool RootHasEntry(size_t index, const std::string &logical) const {
        HostVfs::Stat st;
        if (StatFileRoot(index, logical, &st, nullptr)) return true;
        if (StatDirRoot(index, logical, &st, nullptr)) return true;
        return false;
    }

    // ---- filesystem listing -------------------------------------------
    // Caller must not hold the mutex. Emits folded child -> real child name.
    bool ListFsRoot(size_t index, const std::string &logical,
                    std::map<std::string, std::string> *out) const {
        const VfsRootState &rs = roots[index];
        std::lock_guard<std::mutex> lock(mutex);
        VfsRootState &mutable_rs = const_cast<VfsRootState &>(rs);
        if (logical.empty()) {
            std::error_code ec;
            if (!fs::is_directory(RootFsPath(rs.root.path), ec)) return false;
        } else {
            const FsLookup hit = LookupFs(mutable_rs, logical, true);
            if (!hit.found) return false;
        }
        BuildIndex(mutable_rs);
        const std::string dir_fold = logical.empty() ? std::string() : AsciiLower(logical);
        const size_t prefix_len = dir_fold.empty() ? 0 : dir_fold.size() + 1;
        for (const auto &kv : mutable_rs.index) {
            if (dir_fold.empty()) {
                if (kv.first.find('/') != std::string::npos) continue;
                if (kv.second.actual.find('/') != std::string::npos) continue;
                out->emplace(kv.first, kv.second.actual);
            } else {
                if (kv.first.size() <= prefix_len) continue;
                if (kv.first.compare(0, dir_fold.size(), dir_fold) != 0) continue;
                if (kv.first[dir_fold.size()] != '/') continue;
                const std::string rest = kv.first.substr(prefix_len);
                if (rest.find('/') != std::string::npos) continue;
                const std::string &actual = kv.second.actual;
                if (actual.size() <= prefix_len) continue;
                const std::string actual_rest = actual.substr(prefix_len);
                if (actual_rest.find('/') != std::string::npos) continue;
                out->emplace(rest, actual_rest);
            }
        }
        return true;
    }

    // ---- write helpers -------------------------------------------------
    std::string ResolveNewActualLocked(VfsRootState &rs,
                                       const std::string &logical) const {
        BuildIndex(rs);
        std::vector<std::string> segments;
        if (!SplitSegments(logical, &segments)) return std::string();
        std::string actual;
        std::string prefix;
        for (size_t i = 0; i < segments.size(); ++i) {
            prefix = prefix.empty() ? segments[i] : prefix + "/" + segments[i];
            const bool last = i + 1 == segments.size();
            const auto it = rs.index.find(AsciiLower(prefix));
            if (it != rs.index.end()) {
                if (last) {
                    if (it->second.is_dir) return std::string();
                    actual = it->second.actual;
                } else {
                    if (!it->second.is_dir) return std::string();
                    actual = it->second.actual;
                }
            } else {
                actual = actual.empty() ? segments[i] : actual + "/" + segments[i];
            }
        }
        return actual;
    }

    static void AddIndexEntry(VfsRootState &rs, const std::string &actual,
                              bool is_dir) {
        if (!rs.index_built) return;
        rs.index.emplace(AsciiLower(actual), IndexEntry{actual, is_dir});
    }

    bool WriteToRoot(size_t index, const std::string &logical,
                     const std::vector<uint8_t> &data,
                     Resolved *resolved) const {
        const VfsRootState &rs = roots[index];
        const std::string full = JoinPath(rs.root.path, logical);
        if (provider.write) {
            if (!provider.write(full, data)) return false;
            if (resolved)
                *resolved = MakeResolved(rs, index, logical, true, logical);
            return true;
        }
        if (!rs.root.writable) return false;

        std::lock_guard<std::mutex> lock(mutex);
        VfsRootState &mutable_rs = const_cast<VfsRootState &>(rs);
        std::string actual;
        {
            const FsLookup existing = LookupFs(mutable_rs, logical, false);
            if (existing.found) {
                actual = existing.actual;
            } else {
                const FsLookup dir = LookupFs(mutable_rs, logical, true);
                if (dir.found) return false;
                actual = ResolveNewActualLocked(mutable_rs, logical);
                if (actual.empty()) return false;
            }
        }
        std::vector<std::string> segments;
        if (!SplitSegments(actual, &segments)) return false;
        const fs::path rootp = RootFsPath(rs.root.path);
        fs::path cur = rootp;
        for (size_t i = 0; i < segments.size(); ++i) {
            cur /= fs::u8path(segments[i]);
            const bool last = i + 1 == segments.size();
            std::error_code ec;
            const fs::file_status st = fs::symlink_status(cur, ec);
            const bool exists = !ec && st.type() != fs::file_type::not_found &&
                                st.type() != fs::file_type::none;
            if (exists) {
                if (fs::is_symlink(st)) return false;
                if (last) {
                    if (fs::is_directory(st) || !fs::is_regular_file(st))
                        return false;
                } else if (!fs::is_directory(st)) {
                    return false;
                }
            } else if (last) {
                std::error_code cec;
                if (!cur.parent_path().empty())
                    fs::create_directories(cur.parent_path(), cec);
                if (cec) return false;
            } else {
                std::error_code cec;
                if (!fs::create_directory(cur, cec)) return false;
            }
        }
        std::ofstream out(cur, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        if (!data.empty())
            out.write(reinterpret_cast<const char *>(data.data()),
                      static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out.good()) return false;
        out.close();
        if (!out) return false;

        if (mutable_rs.index_built) {
            AddIndexEntry(mutable_rs, actual, false);
            for (size_t i = 0; i + 1 < segments.size(); ++i) {
                std::string parent;
                for (size_t j = 0; j <= i; ++j)
                    parent = parent.empty() ? segments[j]
                                            : parent + "/" + segments[j];
                AddIndexEntry(mutable_rs, parent, true);
            }
        }
        if (resolved)
            *resolved = MakeResolved(rs, index, logical, false, actual);
        return true;
    }

    bool DeleteFromRoot(size_t index, const std::string &logical,
                        bool *deleted, Resolved *resolved) const {
        HostVfs::Stat st;
        Resolved r;
        if (StatFileRoot(index, logical, &st, &r)) {
            const VfsRootState &rs = roots[index];
            if (r.via_provider) {
                if (!provider.deleteFile) return false;
                if (!provider.deleteFile(JoinPath(rs.root.path, logical)))
                    return false;
                if (resolved)
                    *resolved = MakeResolved(rs, index, logical, true, logical);
                if (deleted) *deleted = true;
                return true;
            }
            // A filesystem-resolved file is removed on disk when the root is
            // writable so index and disk stay consistent. An explicit host
            // delete callback may still remove it from a read-only root.
            if (!rs.root.writable && !provider.deleteFile) return false;
            if (!rs.root.writable) {
                if (!provider.deleteFile(JoinPath(rs.root.path, r.actual)))
                    return false;
            } else {
                std::lock_guard<std::mutex> lock(mutex);
                const fs::path p =
                    RootFsPath(rs.root.path) / fs::u8path(r.actual);
                std::error_code ec;
                const fs::file_status fst = fs::symlink_status(p, ec);
                if (ec || fs::is_symlink(fst) || !fs::is_regular_file(fst))
                    return false;
                if (!fs::remove(p, ec) || ec) return false;
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                VfsRootState &mutable_rs = const_cast<VfsRootState &>(rs);
                mutable_rs.index.erase(AsciiLower(r.actual));
                mutable_rs.index.erase(AsciiLower(logical));
            }
            if (resolved)
                *resolved = MakeResolved(rs, index, logical, false, r.actual);
            if (deleted) *deleted = true;
            return true;
        }
        return false;
    }
};

HostVfs::HostVfs() : impl_(std::make_unique<Impl>()) {}
HostVfs::~HostVfs() = default;
HostVfs::HostVfs(HostVfs &&) noexcept = default;
HostVfs &HostVfs::operator=(HostVfs &&) noexcept = default;

bool HostVfs::NormalizePath(const std::string &name, std::string *normalized) {
    std::string out;
    if (!NormalizeImpl(name, false, &out)) {
        if (normalized) normalized->clear();
        return false;
    }
    if (normalized) *normalized = out;
    return true;
}

bool HostVfs::NormalizeDirectory(const std::string &name,
                                 std::string *normalized) {
    std::string out;
    if (!NormalizeImpl(name, true, &out)) return false;
    if (normalized) *normalized = out;
    return true;
}

std::string HostVfs::FoldKey(const std::string &normalized) {
    return AsciiLower(normalized);
}

void HostVfs::SetProvider(const Provider &provider) {
    impl_->provider = provider;
}

bool HostVfs::AddRoot(const Root &root) {
    if (root.label.empty() && root.path.empty()) return false;
    VfsRootState rs;
    rs.root = root;
    if (rs.root.overlay) rs.root.writable = false;
    rs.compare_path = RootCompare(rs.root.path);
    impl_->roots.push_back(std::move(rs));
    return true;
}

bool HostVfs::AddRoot(const std::string &label, const std::string &path,
                      bool writable) {
    Root r;
    r.label = label;
    r.path = path;
    r.writable = writable;
    return AddRoot(r);
}

void HostVfs::ClearRoots() { impl_->roots.clear(); }

std::vector<HostVfs::Root> HostVfs::Roots() const {
    std::vector<Root> out;
    out.reserve(impl_->roots.size());
    for (const auto &rs : impl_->roots) out.push_back(rs.root);
    return out;
}

bool HostVfs::SetWritableRoot(const std::string &root, bool writable) {
    const std::string want = RootCompare(root);
    bool matched = false;
    for (auto &rs : impl_->roots) {
        if (rs.root.overlay) continue;
        if (rs.compare_path != want) continue;
        rs.root.writable = writable;
        matched = true;
    }
    return matched;
}

void HostVfs::Invalidate() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (auto &rs : impl_->roots) {
        rs.index_built = false;
        rs.index.clear();
    }
}

bool HostVfs::Read(const std::string &name, std::vector<uint8_t> &out,
                   Resolved *resolved) const {
    out.clear();
    std::string logical;
    if (!NormalizePath(name, &logical)) return false;
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        std::vector<uint8_t> bytes;
        Resolved res;
        const RootRead r = impl_->ReadRoot(i, logical, &bytes, &res);
        if (r == RootRead::Ok) {
            out = std::move(bytes);
            if (resolved) *resolved = res;
            return true;
        }
        if (r == RootRead::Error) return false;
    }
    return false;
}

bool HostVfs::ReadRange(const std::string &name, uint64_t offset, size_t size,
                        std::vector<uint8_t> &out, Resolved *resolved) const {
    out.clear();
    std::string logical;
    if (!NormalizePath(name, &logical)) return false;
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        std::vector<uint8_t> bytes;
        Resolved res;
        const RootRead r =
            impl_->ReadRangeRoot(i, logical, offset, size, &bytes, &res);
        if (r == RootRead::Ok) {
            out = std::move(bytes);
            if (resolved) *resolved = res;
            return true;
        }
        if (r == RootRead::Error) return false;
    }
    return false;
}

bool HostVfs::StatOf(const std::string &name, Stat *out, Resolved *resolved) const {
    if (out) *out = Stat{};
    std::string logical;
    if (!NormalizePath(name, &logical)) return false;
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        Stat st;
        Resolved res;
        if (impl_->StatFileRoot(i, logical, &st, &res)) {
            if (out) *out = st;
            if (resolved) *resolved = res;
            return true;
        }
    }
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        Stat st;
        Resolved res;
        if (impl_->StatDirRoot(i, logical, &st, &res)) {
            if (out) *out = st;
            if (resolved) *resolved = res;
            return true;
        }
    }
    return false;
}

bool HostVfs::List(const std::string &dir,
                   std::vector<std::string> *children) const {
    if (children) children->clear();
    std::string logical;
    if (!NormalizeDirectory(dir, &logical)) return false;
    std::map<std::string, std::string> merged;
    bool exists = false;
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        const VfsRootState &rs = impl_->roots[i];
        std::map<std::string, std::string> local;
        bool root_has_dir = false;
        if (impl_->provider.list) {
            std::vector<std::string> names;
            const std::string full_dir = JoinPath(rs.root.path, logical);
            if (impl_->provider.list(full_dir, names)) {
                root_has_dir = true;
                for (const std::string &raw : names) {
                    std::string child = raw;
                    std::replace(child.begin(), child.end(), '\\', '/');
                    if (child.empty() || child == "." || child == "..") continue;
                    if (child.find('/') != std::string::npos) continue;
                    if (child.find(':') != std::string::npos) continue;
                    if (child.find('\0') != std::string::npos) continue;
                    local.emplace(AsciiLower(child), child);
                }
            }
        }
        if (!root_has_dir)
            root_has_dir = impl_->ListFsRoot(i, logical, &local);
        if (root_has_dir) {
            exists = true;
            for (const auto &kv : local) merged.emplace(kv.first, kv.second);
        }
    }
    if (!exists) return false;
    if (children)
        for (const auto &kv : merged) children->push_back(kv.second);
    return true;
}

bool HostVfs::Write(const std::string &name,
                    const std::vector<uint8_t> &data,
                    Resolved *resolved) const {
    std::string logical;
    if (!NormalizePath(name, &logical)) return false;
    // Overlays are always read-only: writing a name they own is rejected.
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        if (!impl_->roots[i].root.overlay) continue;
        if (impl_->RootHasEntry(i, logical)) return false;
    }
    // Existing file in a non-overlay root: that root must be writable (or the
    // provider must supply write).
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        const VfsRootState &rs = impl_->roots[i];
        if (rs.root.overlay) continue;
        Stat st;
        Resolved r;
        if (impl_->StatFileRoot(i, logical, &st, &r)) {
            if (r.via_provider && !impl_->provider.write) return false;
            if (!(rs.root.writable || impl_->provider.write)) return false;
            return impl_->WriteToRoot(i, logical, data, resolved);
        }
        if (impl_->StatDirRoot(i, logical, &st, &r)) return false;
    }
    // New file: highest-priority non-overlay root that can accept writes.
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        const VfsRootState &rs = impl_->roots[i];
        if (rs.root.overlay) continue;
        if (rs.root.writable || impl_->provider.write)
            return impl_->WriteToRoot(i, logical, data, resolved);
    }
    return false;
}

bool HostVfs::Delete(const std::string &name, bool *deleted,
                     Resolved *resolved) const {
    if (deleted) *deleted = false;
    std::string logical;
    if (!NormalizePath(name, &logical)) return false;
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        if (!impl_->roots[i].root.overlay) continue;
        if (impl_->RootHasEntry(i, logical)) return false;
    }
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        const VfsRootState &rs = impl_->roots[i];
        if (rs.root.overlay) continue;
        Stat st;
        Resolved r;
        if (impl_->StatFileRoot(i, logical, &st, &r)) {
            return impl_->DeleteFromRoot(i, logical, deleted, resolved);
        }
        if (impl_->StatDirRoot(i, logical, &st, &r)) return false;
    }
    // Not present: idempotent success if some root accepts deletes.
    for (size_t i = impl_->roots.size(); i-- > 0;) {
        const VfsRootState &rs = impl_->roots[i];
        if (rs.root.overlay) continue;
        if (impl_->provider.deleteFile) {
            if (!impl_->provider.deleteFile(JoinPath(rs.root.path, logical)))
                return false;
            if (resolved)
                *resolved = impl_->MakeResolved(rs, i, logical, true, logical);
            return true; // deleted stays false
        }
        if (rs.root.writable) {
            if (resolved)
                *resolved = impl_->MakeResolved(rs, i, logical, false, logical);
            return true;
        }
    }
    return false;
}

} // namespace artc
