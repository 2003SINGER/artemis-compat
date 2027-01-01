#include "pack/pack_manager.h"
#include "log/logger.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <algorithm>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace artc {
namespace {
std::filesystem::path LoosePath(const std::string& base, std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    const auto relative=std::filesystem::path(name).lexically_normal();
    if(base.empty() || relative.empty() || relative.is_absolute()) return {};
    for(const auto& part:relative) if(part=="..") return {};
    return std::filesystem::u8path(base).parent_path()/relative;
}

// Lexically safe overlay-relative path. Absolute paths and parent traversal
// are rejected before they ever touch the filesystem.
bool OverlayRelative(const std::string& name, std::filesystem::path* out) {
    std::string normalized = name;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    const auto rel = std::filesystem::u8path(normalized).lexically_normal();
    if (rel.empty() || rel.is_absolute() || rel == ".") return false;
    for (const auto& part : rel) if (part == "..") return false;
    *out = rel;
    return true;
}

bool ReadWholeFile(const std::filesystem::path& path, std::vector<uint8_t>* out) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto size = in.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > 0x7fffffff) return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (size && !in.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
    *out = std::move(bytes);
    return true;
}

std::string FindFontInOverlay(const std::filesystem::path& root) {
    std::error_code ec;
    std::string fallback;
    for (std::filesystem::recursive_directory_iterator it(
             root, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string logical = std::filesystem::relative(it->path(), root, ec).generic_u8string();
        if (ec) { ec.clear(); continue; }
        std::string lower = logical;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto dot = lower.rfind('.');
        if (dot == std::string::npos) continue;
        const std::string ext = lower.substr(dot);
        if (ext != ".ttf" && ext != ".otf") continue;
        if (lower.find("font/") != std::string::npos) return logical;
        if (fallback.empty()) fallback = logical;
    }
    return fallback;
}
}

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
    for (const auto& overlay : overlays) {
        std::error_code ec;
        if (overlay.root.empty() ||
            !std::filesystem::is_directory(std::filesystem::u8path(overlay.root), ec)) {
            Log(kLogError, "pack: overlay layer not found: " +
                               (overlay.label.empty() ? overlay.root : overlay.label));
            return false;
        }
    }
    packs_.clear();
    base_path_ = base_path;
    provider_ = provider;
    overlays_ = overlays;
    auto base = std::make_unique<Pf8Reader>();
    const int base_fd = provider_.openRead ? provider_.openRead(base_path) : -1;
    const bool opened = base_fd >= 0 ? base->OpenFd(base_path, base_fd, key)
                                     : (!provider_.openRead && base->Open(base_path, key));
    if (!opened) return false;
    packs_.push_back(std::move(base));

    // Patch volumes are `<base>.000`, `.001`, ... Some rips ship with a gap
    // (e.g. a missing `.001`), so scan a bounded index range and load whichever
    // exist instead of stopping at the first missing volume. Order is preserved
    // so "later pack wins" still holds.
    for (uint32_t idx = 0; idx < 64; ++idx) {
        char suffix[16];
        std::snprintf(suffix, sizeof(suffix), ".%03u", idx);
        const std::string patch_path = base_path + suffix;
        auto patch = std::make_unique<Pf8Reader>();
        const int patch_fd = provider_.openRead ? provider_.openRead(patch_path) : -1;
        const bool opened = patch_fd >= 0 ? patch->OpenFd(patch_path, patch_fd, key)
                                          : (!provider_.openRead && patch->Open(patch_path, key));
        if (!opened) continue; // skip a gap
        packs_.push_back(std::move(patch));
    }
    return true;
}

bool PackManager::ReadWithOrigin(const std::string &name,
                                 std::vector<uint8_t> &out,
                                 std::string *origin) const {
    // Portable overlay layers are the highest priority, later layer wins.
    std::filesystem::path rel;
    if (OverlayRelative(name, &rel)) {
        for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
            const auto path = std::filesystem::u8path(it->root) / rel;
            std::error_code ec;
            if (!std::filesystem::is_regular_file(path, ec)) continue;
            if (!ReadWholeFile(path, &out)) {
                Log(kLogError, "pack: cannot read overlay resource " + name +
                                   " from " + it->label);
                return false;
            }
            if (origin) *origin = "overlay:" + it->label;
            if (std::getenv("ARTC_RESOURCE_TRACE"))
                Log(kLogInfo, "resource: " + name + " -> overlay:" + it->label);
            return true;
        }
    }
    // later-pack-wins: walk the chain backwards; once the highest-priority
    // volume owns the entry, fail cleanly instead of returning stale bytes.
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        Pf8Entry e;
        if ((*it)->Find(name, e)) {
            const bool ok = (*it)->Read(e, out);
            if (ok && origin) *origin = "pfs:" + (*it)->Path();
            if (ok && std::getenv("ARTC_RESOURCE_TRACE"))
                Log(kLogInfo, "resource: " + name + " -> pfs:" + (*it)->Path());
            return ok;
        }
    }
    // Games commonly distribute movies beside the PFS rather than inside it.
    const auto path=LoosePath(base_path_,name);
    if(path.empty()) return false;
    if (provider_.read) {
        const bool ok = provider_.read(path.generic_u8string(), out);
        if (ok && origin) *origin = "loose:" + path.generic_u8string();
        if (ok && std::getenv("ARTC_RESOURCE_TRACE"))
            Log(kLogInfo, "resource: " + name + " -> loose:" + path.generic_u8string());
        return ok;
    }
    const bool ok = ReadWholeFile(path, &out);
    if (ok && origin) *origin = "loose:" + path.generic_u8string();
    if (ok && std::getenv("ARTC_RESOURCE_TRACE"))
        Log(kLogInfo, "resource: " + name + " -> loose:" + path.generic_u8string());
    return ok;
}

bool PackManager::Read(const std::string &name, std::vector<uint8_t> &out) const {
    return ReadWithOrigin(name, out, nullptr);
}

bool PackManager::Exists(const std::string &name) const {
    std::filesystem::path rel;
    if (OverlayRelative(name, &rel)) {
        for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(
                    std::filesystem::u8path(it->root) / rel, ec))
                return true;
        }
    }
    Pf8Entry e;
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        if ((*it)->Find(name, e)) return true;
    }
    const auto path=LoosePath(base_path_,name);
    std::error_code error;
    if (provider_.openRead) {
        const int fd = provider_.openRead(path.generic_u8string());
        if (fd < 0) return false;
#if !defined(_WIN32)
        ::close(fd);
#endif
        return true;
    }
    return !path.empty() && std::filesystem::is_regular_file(path,error);
}

std::string PackManager::OriginOf(const std::string &name) const {
    std::filesystem::path rel;
    if (OverlayRelative(name, &rel)) {
        for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(
                    std::filesystem::u8path(it->root) / rel, ec))
                return "overlay:" + it->label;
        }
    }
    Pf8Entry e;
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it)
        if ((*it)->Find(name, e)) return "pfs:" + (*it)->Path();
    const auto path = LoosePath(base_path_, name);
    if (path.empty()) return {};
    std::error_code ec;
    if (provider_.openRead) {
        const int fd = provider_.openRead(path.generic_u8string());
        if (fd >= 0) {
#if !defined(_WIN32)
            ::close(fd);
#endif
            return "loose:" + path.generic_u8string();
        }
        return {};
    }
    if (std::filesystem::is_regular_file(path, ec))
        return "loose:" + path.generic_u8string();
    return {};
}

std::string PackManager::FindFont() const {
    for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
        const std::string font =
            FindFontInOverlay(std::filesystem::u8path(it->root));
        if (!font.empty()) return font;
    }
    std::string fallback;
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        for (const Pf8Entry &e : (*it)->Entries()) {
            const size_t dot = e.name.rfind('.');
            if (dot == std::string::npos) continue;
            const std::string ext = e.name.substr(dot);
            if (ext != ".ttf" && ext != ".otf") continue;
            if (e.name.find("font/") != std::string::npos ||
                e.name.find("font\\") != std::string::npos) {
                return e.name; // preferred: pack font directory
            }
            if (fallback.empty()) fallback = e.name;
        }
    }
    return fallback;
}

} // namespace artc
