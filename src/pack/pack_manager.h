// pack_manager.h — multi-pack resolution over a base .pfs plus its patch chain.
//
// Behavior spec (from engine docs + samples):
//   * a game ships `xxx.pfs` and optional patch packs `xxx.pfs.000`, `.001`, ...
//   * lookup order is later-pack-wins: a name present in a patch pack resolves
//     there; names missing from patches fall through to the base pack
//   * every pack in the chain shares the same XOR key (title-dependent)
//
// Portable overlay layers sit above the pack chain and loose sidecar files
// beside the base pack sit below it. All three use one case-folded logical
// namespace (ASCII fold, '\' and '/' equivalent, path-safe). Filesystem roots
// are indexed lazily by HostVfs, so mixed-case loose/overlay files resolve on
// case-sensitive hosts while origins still report the real on-disk spelling.
#pragma once
#include "pack/host_vfs.h"
#include "pack/pf8_reader.h"

#include <memory>
#include <functional>
#include <string>
#include <vector>

namespace artc {

class PackManager {
public:
    // Legacy members keep their names/order; stat/readRange/write/deleteFile
    // are optional extensions documented on HostVfs::Provider. Callbacks get
    // root-qualified candidate paths (base loose root / overlay root joined
    // with the normalized logical name), matching the legacy read/openRead
    // convention. openRead is only used for pack containers.
    using FileProvider = HostVfs::Provider;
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

    // Read a byte range of the winning source without materializing the whole
    // packed/fs file. Packs use Pf8Reader::ReadRange (entry-relative phase);
    // overlays and loose files are ranged directly. Same priority as Read:
    // overlay (later wins) > pack chain (later wins) > loose. Returns true with
    // empty `out` at/past EOF; false for invalid names/missing sources/errors.
    bool ReadRange(const std::string &name, uint64_t offset, size_t size,
                   std::vector<uint8_t> &out) const;
    // Metadata of the winning resource. Regular files win over directories
    // (matching Read/Exists); a directory is reported when no layer has a file
    // at that name. Packed resources report size and mtime 0; packed
    // directories are implied by entry paths and report size 0/mtime 0.
    bool Stat(const std::string &name, HostVfs::Stat *out) const;
    // Direct children of a logical directory across all layers, merged by
    // folded name with the higher-priority layer's spelling, sorted by folded
    // name. ""/"." lists the root; loaded pack container files are not loose
    // resources and are omitted from the root listing. Returns false for
    // invalid paths or a missing/non-directory path.
    bool List(const std::string &dir, std::vector<std::string> *children) const;

    // Loose writes/deletes only. Packed entries (and packed directories) and
    // overlay entries are always rejected, so pack bytes and overlay layers
    // are never modified. With no provider write/delete callback the base
    // loose root must be writable (it is by default; see SetLooseWritable).
    // Write overwrites the existing loose file in place (keeping its real
    // spelling) or creates it under the base loose root. Delete removes a
    // loose file and is idempotent: true when removed or already absent,
    // `deleted` (optional) says whether a file was removed.
    bool Write(const std::string &name, const std::vector<uint8_t> &data) const;
    bool Delete(const std::string &name, bool *deleted = nullptr) const;
    // Restricts/enables filesystem writes for the base loose root only.
    // Overlay roots never become writable. SetWritableRoot returns false when
    // `root` does not name the base loose root.
    bool SetWritableRoot(const std::string &root);
    void SetLooseWritable(bool writable);
    bool LooseWritable() const;
    // Base loose directory (parent of the base pack path; may be empty for a
    // pack path without a directory component).
    const std::string &LooseRoot() const { return loose_root_; }

    // First TTF/OTF in the chain (prefers entries under font/); "" when none.
    std::string FindFont() const;

    const std::vector<std::unique_ptr<Pf8Reader>> &Packs() const { return packs_; }
    const std::vector<Overlay> &Overlays() const { return overlays_; }
    // Base pack path passed to OpenChain (the primary .pfs / chain base).
    const std::string &PackPath() const { return base_path_; }

private:
    struct ResolvedFile {
        enum class Kind { None, Overlay, Pack, Loose };
        Kind kind = Kind::None;
        size_t index = 0;       // overlay root index or pack index
        Pf8Entry entry;         // pack entry when kind == Pack
        std::string origin;
        std::string full_path;  // overlay/loose resolved path
    };
    // `normalized` is already path-safe and separator-normalized.
    bool ResolveFile(const std::string &normalized, ResolvedFile *out) const;
    bool PackImpliedDirectory(const std::string &normalized) const;
    bool PackOwns(const std::string &normalized) const;

    std::vector<std::unique_ptr<Pf8Reader>> packs_;
    std::string base_path_;
    FileProvider provider_;
    std::vector<Overlay> overlays_;
    HostVfs overlay_vfs_;
    HostVfs loose_vfs_;
    std::string loose_root_;
    bool loose_writable_ = true;
    std::vector<std::string> pack_file_keys_;
};

} // namespace artc
