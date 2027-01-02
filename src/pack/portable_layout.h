// portable_layout.h — portable game directory contract for engine hosts.
//
//   <root>/
//     Game/                 original game directory (read-only)
//     Save/                 player save directory
//     Patches/
//       common/             shared patches
//       <platform>/         launcher-selected platform patches
//       <platform>/<device>/ launcher-selected device patches
//
// The launcher selects the platform, device and (if it wants explicit order)
// the patch directories. The engine only composes the ordered read-only
// overlay: Game -> common -> platform -> device (later layers win). Save/ is
// deliberately kept outside Game/ so original resources are never written.
#pragma once

#include <string>
#include <vector>

namespace artc {

struct PortableLayer {
    std::string label;
    std::string path;       // absolute UTF-8 directory
    bool writable = false;  // Game and patch layers are read-only
    bool game = false;      // true only for the base Game layer
};

struct PortableOptions {
    std::string root;        // portable game root (absolute preferred)
    std::string platform;    // launcher-selected: windows / macos / linux
    std::string device;      // launcher-selected device layer, e.g. x55
    std::string game_dir;    // optional; default <root>/Game
    std::string save_dir;    // optional; default <root>/Save
    // Explicit ordered patch directories chosen by the launcher. Entries are
    // absolute or relative to <root>. When empty, Patches/common,
    // Patches/<platform> and Patches/<platform>/<device> are discovered.
    std::vector<std::string> patch_dirs;
};

class PortableLayout {
public:
    static bool Discover(const PortableOptions &options, PortableLayout *out,
                         std::string *error);

    const std::string &root() const { return root_; }
    const std::string &gameDir() const { return game_dir_; }
    const std::string &saveDir() const { return save_dir_; }
    const std::string &platform() const { return platform_; }
    const std::string &device() const { return device_; }
    // Effective layers in increasing priority order, starting with Game.
    const std::vector<PortableLayer> &layers() const { return layers_; }
    // Patch layers only (Game excluded), in increasing priority order.
    const std::vector<PortableLayer> &overlayLayers() const { return overlays_; }

    // Log the effective layers, save location and source mode. Resource reads
    // can be traced with ARTC_RESOURCE_TRACE=1.
    void LogSummary() const;

private:
    std::string root_, game_dir_, save_dir_, platform_, device_;
    std::vector<PortableLayer> layers_;
    std::vector<PortableLayer> overlays_;
};

// Resolve `path` to an absolute, lexically normal UTF-8 path. Relative paths
// are resolved against `base` (or the current directory when base is empty).
std::string AbsoluteUtf8Path(const std::string &path,
                             const std::string &base = {});
// True when `child` equals `parent` or lies inside it (component-wise;
// case-insensitive on Windows).
bool IsSubPath(const std::string &child, const std::string &parent);

} // namespace artc
