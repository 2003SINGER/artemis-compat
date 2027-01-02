#include "pack/portable_layout.h"

#include "log/logger.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace artc {
namespace fs = std::filesystem;

namespace {
[[maybe_unused]] std::string LowerAscii(std::string s) {
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool SafeLayerToken(const std::string &token) {
    if (token.empty() || token == "." || token == "..") return false;
    for (char c : token) {
        if (c == '/' || c == '\\' || c == '\0') return false;
    }
    return true;
}

std::string NormalizeForCompare(const std::string &path) {
    std::string s = path;
#if defined(_WIN32)
    s = LowerAscii(s);
#endif
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

std::string RelativeLabel(const fs::path &root, const fs::path &path) {
    std::error_code ec;
    fs::path rel = fs::relative(path, root, ec);
    if (!ec && !rel.empty() && rel != ".") {
        const std::string s = rel.generic_u8string();
        if (s.rfind("..", 0) != 0) return s;
    }
    return path.filename().generic_u8string();
}
} // namespace

std::string AbsoluteUtf8Path(const std::string &path,
                             const std::string &base) {
    if (path.empty()) return {};
    std::error_code ec;
    fs::path p = fs::u8path(path);
    if (p.is_relative()) {
        fs::path b = base.empty() ? fs::current_path(ec) : fs::u8path(base);
        p = b / p;
    }
    return p.lexically_normal().generic_u8string();
}

bool IsSubPath(const std::string &child, const std::string &parent) {
    if (child.empty() || parent.empty()) return false;
    const fs::path c = fs::u8path(child).lexically_normal();
    const fs::path p = fs::u8path(parent).lexically_normal();
    auto ci = c.begin();
    for (auto pi = p.begin(); pi != p.end(); ++pi, ++ci) {
        if (ci == c.end()) return false;
        std::string cs = ci->generic_u8string();
        std::string ps = pi->generic_u8string();
#if defined(_WIN32)
        cs = LowerAscii(cs);
        ps = LowerAscii(ps);
#endif
        if (cs != ps) return false;
    }
    return true;
}

bool PortableLayout::Discover(const PortableOptions &options,
                              PortableLayout *out, std::string *error) {
    if (!out) {
        if (error) *error = "portable layout output is null";
        return false;
    }
    auto fail = [&](const std::string &message) {
        if (error) *error = message;
        return false;
    };
    if (options.root.empty()) return fail("portable root is empty");
    const std::string root = AbsoluteUtf8Path(options.root);
    std::error_code ec;
    if (!fs::is_directory(fs::u8path(root), ec))
        return fail("portable root is not a directory: " + root);

    const std::string game = options.game_dir.empty()
        ? (fs::u8path(root) / "Game").generic_u8string()
        : AbsoluteUtf8Path(options.game_dir, root);
    if (!fs::is_directory(fs::u8path(game), ec))
        return fail("portable Game directory not found: " + game);

    const std::string save = options.save_dir.empty()
        ? (fs::u8path(root) / "Save").generic_u8string()
        : AbsoluteUtf8Path(options.save_dir, root);
    if (save.empty()) return fail("portable Save directory is empty");
    if (IsSubPath(save, game))
        return fail("portable Save directory must be outside Game: " + save);
    fs::create_directories(fs::u8path(save), ec);
    if (ec || !fs::is_directory(fs::u8path(save), ec))
        return fail("cannot create portable Save directory: " + save);

    const std::string platform = options.platform;
    const std::string device = options.device;
    if (!platform.empty() && !SafeLayerToken(platform))
        return fail("portable platform contains a path separator: " + platform);
    if (!device.empty() && !SafeLayerToken(device))
        return fail("portable device contains a path separator: " + device);

    PortableLayout next;
    next.root_ = root;
    next.game_dir_ = game;
    next.save_dir_ = save;
    next.platform_ = platform;
    next.device_ = device;
    next.layers_.push_back({"Game", game, false, true});

    std::vector<std::string> seen;
    auto add_overlay = [&](const std::string &label, const fs::path &path,
                           bool required) {
        std::error_code local_ec;
        if (!fs::is_directory(path, local_ec)) {
            if (required)
                return fail("portable patch layer not found: " +
                            path.generic_u8string());
            return true;
        }
        const std::string abs = path.lexically_normal().generic_u8string();
        const std::string key = NormalizeForCompare(abs);
        if (NormalizeForCompare(game) == key)
            return fail("patch layer points at Game: " + abs);
        if (std::find(seen.begin(), seen.end(), key) != seen.end())
            return fail("duplicate portable patch layer: " + abs);
        seen.push_back(key);
        next.overlays_.push_back({label, abs, false, false});
        return true;
    };

    if (!options.patch_dirs.empty()) {
        for (const std::string &raw : options.patch_dirs) {
            if (raw.empty()) return fail("empty portable patch directory");
            const std::string abs = AbsoluteUtf8Path(raw, root);
            std::string label = RelativeLabel(fs::u8path(root), fs::u8path(abs));
            const fs::path patches_root = fs::u8path(root) / "Patches";
            if (IsSubPath(abs, patches_root.generic_u8string()))
                label = RelativeLabel(patches_root, fs::u8path(abs));
            if (!add_overlay(label, fs::u8path(abs), true)) return false;
        }
    } else {
        const fs::path patches_root = fs::u8path(root) / "Patches";
        if (fs::is_directory(patches_root, ec)) {
            if (!add_overlay("common", patches_root / "common", false))
                return false;
            if (!platform.empty()) {
                if (!add_overlay(platform, patches_root / platform, false))
                    return false;
                if (!device.empty()) {
                    if (!add_overlay(platform + "/" + device,
                                     patches_root / platform / device, false))
                        return false;
                }
            } else if (!device.empty()) {
                if (!add_overlay(device, patches_root / device, false))
                    return false;
            }
        }
    }
    for (const auto &layer : next.overlays_) next.layers_.push_back(layer);
    *out = std::move(next);
    return true;
}

void PortableLayout::LogSummary() const {
    Log(kLogInfo, "portable: root=" + root_ + " game=" + game_dir_ +
                      " save=" + save_dir_ + " platform=" +
                      (platform_.empty() ? "(none)" : platform_) + " device=" +
                      (device_.empty() ? "(none)" : device_));
    for (size_t i = 0; i < layers_.size(); ++i) {
        const auto &layer = layers_[i];
        Log(kLogInfo, "portable: layer[" + std::to_string(i) + "]=" +
                          layer.label + " path=" + layer.path +
                          (layer.writable ? " writable" : " read-only"));
    }
}

} // namespace artc
