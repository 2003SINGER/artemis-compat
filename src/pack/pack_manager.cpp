#include "pack/pack_manager.h"

#include <cstdio>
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
    return std::filesystem::path(base).parent_path()/relative;
}

bool LocalFile(const std::filesystem::path &path, const std::filesystem::path &base,
               bool restrict_to_game) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec)) return false;
    if (!restrict_to_game) return true;
    const auto root = fs::canonical(base.has_parent_path() ? base.parent_path() : fs::path("."), ec);
    if (ec) return false;
    const auto file = fs::canonical(path, ec);
    if (ec) return false;
    const auto relative = file.lexically_relative(root);
    return !relative.empty() && *relative.begin() != "..";
}
}

bool PackManager::OpenChain(const std::string &base_path,
                            const std::vector<uint8_t> &key) {
    return OpenChain(base_path, key, {});
}

bool PackManager::OpenChain(const std::string &base_path,
                            const std::vector<uint8_t> &key,
                            const FileProvider &provider) {
    packs_.clear();
    base_path_ = base_path;
    provider_ = provider;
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

bool PackManager::Read(const std::string &name, std::vector<uint8_t> &out) const {
    if (provider_.loose_first && ReadLoose(name, out)) return true;
    // later-pack-wins: walk the chain backwards
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        if ((*it)->Read(name, out)) return true;
    }
    return !provider_.loose_first && ReadLoose(name, out);
}

bool PackManager::ReadLoose(const std::string &name, std::vector<uint8_t> &out) const {
    // Games commonly distribute movies beside the PFS rather than inside it.
    const auto path=LoosePath(base_path_,name);
    if(path.empty()) return false;
    if (provider_.read) return provider_.read(path, out);
    if (!LocalFile(path, base_path_, provider_.loose_first)) return false;
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input) return false;
    const auto size=input.tellg();
    if(size<0 || static_cast<uint64_t>(size)>0x7fffffff) return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    input.seekg(0);
    if(size && !input.read(reinterpret_cast<char*>(bytes.data()),size)) return false;
    out=std::move(bytes);
    return true;
}

bool PackManager::Exists(const std::string &name) const {
    Pf8Entry e;
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        if ((*it)->Find(name, e)) return true;
    }
    const auto path=LoosePath(base_path_,name);
    if (path.empty()) return false;
    if (provider_.openRead) {
        const int fd = provider_.openRead(path);
        if (fd < 0) return false;
#if !defined(_WIN32)
        ::close(fd);
#endif
        return true;
    }
    return LocalFile(path, base_path_, provider_.loose_first);
}

std::string PackManager::FindFont() const {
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
