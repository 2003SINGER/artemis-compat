// pack_manager.h — multi-pack resolution over a base .pfs plus its patch chain.
//
// Behavior spec (from engine docs + samples):
//   * a game ships `xxx.pfs` and optional patch packs `xxx.pfs.000`, `.001`, ...
//   * lookup order is later-pack-wins: a name present in a patch pack resolves
//     there; names missing from patches fall through to the base pack
//   * every pack in the chain shares the same XOR key (title-dependent)
#pragma once
#include "pack/pf8_reader.h"

#include <memory>
#include <functional>
#include <string>
#include <vector>

namespace artc {

class PackManager {
public:
    struct FileProvider {
        // Return an owned, seekable read-only descriptor, or -1.
        std::function<int(const std::string &)> openRead;
        // Return direct child names for a logical directory.
        std::function<bool(const std::string &, std::vector<std::string> &)> list;
        // Read a loose sidecar file. Packed entries do not use this callback.
        std::function<bool(const std::string &, std::vector<uint8_t> &)> read;
    };
    // An ordered host directory layer (Game is the base pack, not an overlay).
    // Later layers override earlier ones and all overlays override the PFS
    // chain, matching the portable Game -> common -> platform -> device order.
    struct Overlay {
        std::string label;
        std::string root;   // absolute UTF-8 directory
    };
    // `base_path` is the main pack; patch packs `base_path.000` and upward are
    // opened while they exist. All packs share `key`.
    bool OpenChain(const std::string &base_path, const std::vector<uint8_t> &key);
    bool OpenChain(const std::string &base_path, const std::vector<uint8_t> &key,
                   const FileProvider &provider);
    bool OpenChain(const std::string &base_path, const std::vector<uint8_t> &key,
                   const FileProvider &provider,
                   const std::vector<Overlay> &overlays);

    // Resolve a name across the chain (patch packs win). Returns the content.
    bool Read(const std::string &name, std::vector<uint8_t> &out) const;
    // Same as Read, additionally reporting the winning source
    // ("overlay:<label>", "pfs:<path>" or "loose:<path>").
    bool ReadWithOrigin(const std::string &name, std::vector<uint8_t> &out,
                        std::string *origin) const;
    bool Exists(const std::string &name) const;
    std::string OriginOf(const std::string &name) const;

    // First TTF/OTF in the chain (prefers entries under font/); "" when none.
    std::string FindFont() const;

    const std::vector<std::unique_ptr<Pf8Reader>> &Packs() const { return packs_; }
    const std::vector<Overlay> &Overlays() const { return overlays_; }
    // Base pack path passed to OpenChain (the primary .pfs / chain base).
    const std::string &PackPath() const { return base_path_; }

private:
    std::vector<std::unique_ptr<Pf8Reader>> packs_;
    std::string base_path_;
    FileProvider provider_;
    std::vector<Overlay> overlays_;
};

} // namespace artc
