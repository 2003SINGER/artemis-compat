#include "pack/pack_manager.h"
#include "log/logger.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace artc {
namespace {

namespace fs = std::filesystem;

void TraceResource(const std::string &name, const std::string &origin) {
    if (std::getenv("ARTC_RESOURCE_TRACE"))
        Log(kLogInfo, "resource: " + name + " -> " + origin);
}

// First TTF/OTF below a directory root (real relative spelling). Symlinks are
// not followed. Entries under "font/" are preferred over other locations.
std::string FindFontInDirectory(const fs::path &root) {
    std::error_code ec;
    std::string fallback;
    for (fs::recursive_directory_iterator it(
             root, fs::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        std::error_code sec;
        const fs::file_status st = it->symlink_status(sec);
        if (sec || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        std::error_code rec;
        const std::string logical =
            fs::relative(it->path(), root, rec).generic_u8string();
        if (rec) continue;
        const std::string lower = HostVfs::FoldKey(logical);
        const size_t dot = lower.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string ext = lower.substr(dot);
        if (ext != ".ttf" && ext != ".otf") continue;
        if (lower.find("font/") != std::string::npos) return logical;
        if (fallback.empty()) fallback = logical;
    }
    return fallback;
}

// Direct children of logical directory `dir` inside one pack. Folded child
// name -> real child name (first record wins, matching Pf8Reader lookup).
bool PackListChildren(const Pf8Reader &pack, const std::string &dir,
                      std::vector<std::string> *names) {
    const std::string dir_fold = HostVfs::FoldKey(dir);
    const std::string prefix =
        dir_fold.empty() ? std::string() : dir_fold + "/";
    std::map<std::string, std::string> found;
    for (const Pf8Entry &e : pack.Entries()) {
        std::string normalized;
        if (!HostVfs::NormalizePath(e.name, &normalized)) continue;
        const std::string folded = HostVfs::FoldKey(normalized);
        if (!prefix.empty()) {
            if (folded.size() <= prefix.size()) continue;
            if (folded.compare(0, prefix.size(), prefix) != 0) continue;
        }
        const size_t pos = prefix.size();
        if (pos >= folded.size()) continue;
        const size_t slash = folded.find('/', pos);
        const std::string child_fold =
            slash == std::string::npos ? folded.substr(pos)
                                       : folded.substr(pos, slash - pos);
        if (child_fold.empty()) continue;
        const size_t actual_slash = normalized.find('/', pos);
        const std::string child =
            actual_slash == std::string::npos
                ? normalized.substr(pos)
                : normalized.substr(pos, actual_slash - pos);
        if (child.empty()) continue;
        found.emplace(child_fold, child);
    }
    if (names)
        for (const auto &kv : found) names->push_back(kv.second);
    return !found.empty();
}

} // namespace

bool PackManager::OpenChain(const std::string &base_path,
                            const std::vector<uint8_t> &key) {
    return OpenChain(base_path, key, {});
}

bool PackManager::OpenChain(const std::string &base_path,
                            const std::vector<uint8_t> &key,
                            const FileProvider &provider) {
    return OpenChain(base_path, key, provider, {});
}

bool PackManager::OpenChain(const std::string &base_path,
                            const std::vector<uint8_t> &key,
                            const FileProvider &provider,
                            const std::vector<Overlay> &overlays) {
    for (const auto &overlay : overlays) {
        std::error_code ec;
        if (overlay.root.empty() ||
            !std::filesystem::is_directory(std::filesystem::u8path(overlay.root),
                                           ec)) {
            Log(kLogError, "pack: overlay layer not found: " +
                               (overlay.label.empty() ? overlay.root
                                                      : overlay.label));
            return false;
        }
    }
    packs_.clear();
    base_path_ = base_path;
    provider_ = provider;
    overlays_ = overlays;
    pack_file_keys_.clear();
    overlay_vfs_.ClearRoots();
    loose_vfs_.ClearRoots();
    overlay_vfs_.SetProvider(provider_);
    loose_vfs_.SetProvider(provider_);
    loose_writable_ = true;
    loose_root_ = fs::u8path(base_path)
                      .parent_path()
                      .lexically_normal()
                      .generic_u8string();
    for (const auto &overlay : overlays_) {
        overlay_vfs_.AddRoot(HostVfs::Root{
            overlay.label, fs::u8path(overlay.root).generic_u8string(), false,
            true});
    }
    loose_vfs_.AddRoot(
        HostVfs::Root{"loose", loose_root_, true, false});

    auto base = std::make_unique<Pf8Reader>();
    const int base_fd = provider_.openRead ? provider_.openRead(base_path) : -1;
    const bool opened = base_fd >= 0 ? base->OpenFd(base_path, base_fd, key)
                                     : (!provider_.openRead && base->Open(base_path, key));
    if (!opened) {
        overlay_vfs_.ClearRoots();
        loose_vfs_.ClearRoots();
        loose_root_.clear();
        pack_file_keys_.clear();
        return false;
    }
    packs_.push_back(std::move(base));
    pack_file_keys_.push_back(
        HostVfs::FoldKey(fs::u8path(base_path).filename().generic_u8string()));

    // Patch volumes are `<base>.000`, `.001`, ... Some rips ship with a gap
    // (e.g. a missing `.001`), so scan a bounded index range and load whichever
    // exist instead of stopping at the first missing volume. Order is preserved
    // so "later pack wins" still holds.
    for (uint32_t idx = 0; idx < 64; ++idx) {
        char suffix[16];
        std::snprintf(suffix, sizeof(suffix), ".%03u", idx);
        const std::string patch_path = base_path + suffix;
        auto patch = std::make_unique<Pf8Reader>();
        const int patch_fd =
            provider_.openRead ? provider_.openRead(patch_path) : -1;
        const bool patch_opened =
            patch_fd >= 0
                ? patch->OpenFd(patch_path, patch_fd, key)
                : (!provider_.openRead && patch->Open(patch_path, key));
        if (!patch_opened) continue; // skip a gap
        packs_.push_back(std::move(patch));
        pack_file_keys_.push_back(HostVfs::FoldKey(
            fs::u8path(patch_path).filename().generic_u8string()));
    }
    return true;
}

bool PackManager::PackImpliedDirectory(const std::string &normalized) const {
    const std::string prefix = HostVfs::FoldKey(normalized) + "/";
    for (const auto &pack : packs_) {
        for (const Pf8Entry &e : pack->Entries()) {
            std::string entry;
            if (!HostVfs::NormalizePath(e.name, &entry)) continue;
            const std::string folded = HostVfs::FoldKey(entry);
            if (folded.size() > prefix.size() &&
                folded.compare(0, prefix.size(), prefix) == 0)
                return true;
        }
    }
    return false;
}

bool PackManager::PackOwns(const std::string &normalized) const {
    for (const auto &pack : packs_) {
        Pf8Entry e;
        if (pack->Find(normalized, e)) return true;
    }
    return PackImpliedDirectory(normalized);
}

bool PackManager::ResolveFile(const std::string &normalized,
                              ResolvedFile *out) const {
    if (out) *out = ResolvedFile{};
    HostVfs::Stat st;
    HostVfs::Resolved res;
    auto try_loose = [&]() {
        if (!loose_vfs_.StatOf(normalized, &st, &res) || st.is_directory)
            return false;
        if (out) {
            out->kind = ResolvedFile::Kind::Loose;
            out->index = res.root_index;
            out->full_path = res.full_path;
            out->origin = "loose:" + res.full_path;
        }
        return true;
    };
    if (overlay_vfs_.StatOf(normalized, &st, &res) && !st.is_directory) {
        if (out) {
            out->kind = ResolvedFile::Kind::Overlay;
            out->index = res.root_index;
            out->full_path = res.full_path;
            out->origin = "overlay:" + res.label;
        }
        return true;
    }
    // Desktop policy (--loose-first): sidecar files beside the base pack win
    // over packed entries. Overlays above stay authoritative, and the legacy
    // default keeps the pack chain first.
    if (provider_.loose_first && try_loose()) return true;
    for (size_t i = packs_.size(); i-- > 0;) {
        Pf8Entry e;
        if (packs_[i]->Find(normalized, e)) {
            if (out) {
                out->kind = ResolvedFile::Kind::Pack;
                out->index = i;
                out->entry = e;
                out->origin = "pfs:" + packs_[i]->Path();
            }
            return true;
        }
    }
    return !provider_.loose_first && try_loose();
}

bool PackManager::ReadWithOrigin(const std::string &name,
                                 std::vector<uint8_t> &out,
                                 std::string *origin) const {
    out.clear();
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    ResolvedFile rf;
    if (!ResolveFile(logical, &rf)) return false;

    if (rf.kind == ResolvedFile::Kind::Overlay) {
        HostVfs::Resolved res;
        if (!overlay_vfs_.Read(logical, out, &res)) {
            Log(kLogError, "pack: cannot read overlay resource " + name +
                               " from " + rf.origin);
            out.clear();
            return false;
        }
        const std::string o = "overlay:" + res.label;
        if (origin) *origin = o;
        TraceResource(name, o);
        return true;
    }
    if (rf.kind == ResolvedFile::Kind::Pack) {
        const bool ok = packs_[rf.index]->Read(rf.entry, out);
        if (ok && origin) *origin = rf.origin;
        if (ok) TraceResource(name, rf.origin);
        return ok;
    }
    if (rf.kind == ResolvedFile::Kind::Loose) {
        HostVfs::Resolved res;
        if (!loose_vfs_.Read(logical, out, &res)) {
            out.clear();
            return false;
        }
        const std::string o = "loose:" + res.full_path;
        if (origin) *origin = o;
        TraceResource(name, o);
        return true;
    }
    return false;
}

bool PackManager::Read(const std::string &name,
                       std::vector<uint8_t> &out) const {
    return ReadWithOrigin(name, out, nullptr);
}

bool PackManager::ReadRange(const std::string &name, uint64_t offset,
                            size_t size, std::vector<uint8_t> &out) const {
    out.clear();
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    ResolvedFile rf;
    if (!ResolveFile(logical, &rf)) return false;

    if (rf.kind == ResolvedFile::Kind::Overlay) {
        HostVfs::Resolved res;
        if (!overlay_vfs_.ReadRange(logical, offset, size, out, &res)) {
            out.clear();
            return false;
        }
        return true;
    }
    if (rf.kind == ResolvedFile::Kind::Pack) {
        const Pf8Entry &e = rf.entry;
        // Empty entries are readable as empty; for regular entries an offset
        // at/past EOF is a successful empty read.
        if (e.offset == 0 || e.size == 0 || size == 0 || offset >= e.size)
            return true;
        const size_t want = static_cast<size_t>(std::min<uint64_t>(
            static_cast<uint64_t>(size),
            static_cast<uint64_t>(e.size) - offset));
        std::vector<uint8_t> bytes;
        if (!packs_[rf.index]->ReadRange(e, offset, want, bytes)) {
            out.clear();
            return false;
        }
        out = std::move(bytes);
        return true;
    }
    if (rf.kind == ResolvedFile::Kind::Loose) {
        HostVfs::Resolved res;
        if (!loose_vfs_.ReadRange(logical, offset, size, out, &res)) {
            out.clear();
            return false;
        }
        return true;
    }
    return false;
}

bool PackManager::Exists(const std::string &name) const {
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    return ResolveFile(logical, nullptr);
}

std::string PackManager::OriginOf(const std::string &name) const {
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return {};
    ResolvedFile rf;
    if (!ResolveFile(logical, &rf)) return {};
    return rf.origin;
}

bool PackManager::Stat(const std::string &name, HostVfs::Stat *out) const {
    if (out) *out = HostVfs::Stat{};
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    HostVfs::Stat st;

    // Regular files win across layers, matching Read/Exists/OriginOf.
    if (overlay_vfs_.StatOf(logical, &st) && !st.is_directory) {
        if (out) *out = st;
        return true;
    }
    if (provider_.loose_first &&
        loose_vfs_.StatOf(logical, &st) && !st.is_directory) {
        if (out) *out = st;
        return true;
    }
    for (size_t i = packs_.size(); i-- > 0;) {
        Pf8Entry e;
        if (packs_[i]->Find(logical, e)) {
            if (out) {
                out->exists = true;
                out->is_directory = false;
                out->size = e.size;
                out->mtime = 0;
            }
            return true;
        }
    }
    if (!provider_.loose_first &&
        loose_vfs_.StatOf(logical, &st) && !st.is_directory) {
        if (out) *out = st;
        return true;
    }

    // No layer holds a regular file: report a directory when one exists.
    if (overlay_vfs_.StatOf(logical, &st) && st.is_directory) {
        if (out) *out = st;
        return true;
    }
    if (PackImpliedDirectory(logical)) {
        if (out) {
            out->exists = true;
            out->is_directory = true;
            out->size = 0;
            out->mtime = 0;
        }
        return true;
    }
    if (loose_vfs_.StatOf(logical, &st) && st.is_directory) {
        if (out) *out = st;
        return true;
    }
    return false;
}

bool PackManager::List(const std::string &dir,
                       std::vector<std::string> *children) const {
    if (children) children->clear();
    std::string logical;
    if (!HostVfs::NormalizeDirectory(dir, &logical)) return false;

    std::map<std::string, std::string> merged; // folded child -> real spelling
    bool exists = false;
    auto add_names = [&](const std::vector<std::string> &names) {
        for (const std::string &n : names) {
            if (n.empty()) continue;
            merged.emplace(HostVfs::FoldKey(n), n);
        }
    };
    auto add_loose_names = [&]() {
        std::vector<std::string> names;
        if (!loose_vfs_.List(logical, &names)) return;
        exists = true;
        for (const std::string &n : names) {
            if (logical.empty()) {
                const std::string key = HostVfs::FoldKey(n);
                if (std::find(pack_file_keys_.begin(), pack_file_keys_.end(),
                              key) != pack_file_keys_.end())
                    continue; // pack containers are not loose resources
            }
            merged.emplace(HostVfs::FoldKey(n), n);
        }
    };

    // Overlay layers (HostVfs already merges them later-wins).
    if (!overlays_.empty()) {
        std::vector<std::string> names;
        if (overlay_vfs_.List(logical, &names)) {
            exists = true;
            add_names(names);
        }
    }
    // Desktop --loose-first: sidecar spelling wins over the pack chain too.
    if (provider_.loose_first) add_loose_names();
    // Pack chain, later pack wins the spelling.
    for (size_t i = packs_.size(); i-- > 0;) {
        std::vector<std::string> names;
        const bool any = PackListChildren(*packs_[i], logical, &names);
        if (logical.empty() || any) {
            exists = true;
            add_names(names);
        }
    }
    // Loose base directory (lowest priority by default).
    if (!provider_.loose_first) add_loose_names();
    if (!exists) return false;
    if (children)
        for (const auto &kv : merged) children->push_back(kv.second);
    return true;
}

bool PackManager::Write(const std::string &name,
                        const std::vector<uint8_t> &data) const {
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    HostVfs::Stat st;
    HostVfs::Resolved res;
    // Overlay layers are read-only, even for names only they contain.
    if (overlay_vfs_.StatOf(logical, &st, &res)) return false;
    // Packed resources are read-only: never modify a pack (or shadow its
    // entries with a loose write).
    if (PackOwns(logical)) return false;
    return loose_vfs_.Write(logical, data);
}

bool PackManager::Delete(const std::string &name, bool *deleted) const {
    if (deleted) *deleted = false;
    std::string logical;
    if (!HostVfs::NormalizePath(name, &logical)) return false;
    HostVfs::Stat st;
    HostVfs::Resolved res;
    if (overlay_vfs_.StatOf(logical, &st, &res)) return false;
    if (PackOwns(logical)) return false;
    return loose_vfs_.Delete(logical, deleted);
}

bool PackManager::SetWritableRoot(const std::string &root) {
    if (!loose_vfs_.SetWritableRoot(root, true)) return false;
    const std::vector<HostVfs::Root> roots = loose_vfs_.Roots();
    if (!roots.empty()) loose_writable_ = roots.front().writable;
    return true;
}

void PackManager::SetLooseWritable(bool writable) {
    loose_writable_ = writable;
    loose_vfs_.SetWritableRoot(loose_root_, writable);
}

bool PackManager::LooseWritable() const { return loose_writable_; }

std::string PackManager::FindFont() const {
    // Overlay layers first: the highest layer containing any font wins, with
    // entries below "font/" preferred inside that layer.
    for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
        const std::string font =
            FindFontInDirectory(std::filesystem::u8path(it->root));
        if (!font.empty()) return font;
    }
    std::string fallback;
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        for (const Pf8Entry &e : (*it)->Entries()) {
            std::string name = e.name;
            for (char &c : name)
                if (c == '\\') c = '/';
            const std::string lower = HostVfs::FoldKey(name);
            const size_t dot = lower.rfind('.');
            if (dot == std::string::npos) continue;
            const std::string ext = lower.substr(dot);
            if (ext != ".ttf" && ext != ".otf") continue;
            if (lower.find("font/") != std::string::npos)
                return e.name; // preferred: pack font directory
            if (fallback.empty()) fallback = e.name;
        }
    }
    if (!fallback.empty()) return fallback;
    // Base loose directory is the lowest-priority layer.
    const std::filesystem::path loose =
        loose_root_.empty() ? std::filesystem::path(".")
                            : std::filesystem::u8path(loose_root_);
    const std::string font = FindFontInDirectory(loose);
    if (!font.empty()) return font;
    return {};
}

} // namespace artc
