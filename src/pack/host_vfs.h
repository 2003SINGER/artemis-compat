// host_vfs.h — host-side virtual filesystem over ordered directory roots.
//
// The VFS exposes one logical namespace shared by loose files and overlay
// layers. Logical names use '/' separators, are ASCII case-folded for lookup
// and may not be absolute, empty, or contain a ".." segment. Filesystem roots
// are indexed lazily: the first lookup that is not an exact path match scans
// the root without following symbolic links and skips unreadable directories.
// Directory entries keep their real spelling so origin strings and logs show
// the name that actually exists on disk.
//
// Resolution priority is the root order: roots added later win over earlier
// roots. Within a root an exact path (case included) is preferred, then the
// case-folded directory index. Overlay roots are always read-only.
//
// Optional host callbacks receive root-qualified candidate paths ("<root>/<
// normalized logical name>"), the same convention the legacy
// PackManager::FileProvider::read/openRead callbacks used. A callback that is
// absent, or declines a read/stat/list request, falls back to the filesystem
// for that root. Writes and deletes use a provider callback when present and
// otherwise require an explicitly writable root.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace artc {

class HostVfs {
public:
    // Metadata returned by Stat. `mtime` is Unix epoch seconds (0 when the
    // source cannot report one, e.g. packed resources).
    struct Stat {
        bool exists = false;
        bool is_directory = false;
        uint64_t size = 0;
        int64_t mtime = 0;
    };

    // Optional host callbacks. The first three members keep the original
    // PackManager::FileProvider order and names. Extensions:
    //   stat(path, out)             true when `out` describes the path
    //   readRange(path, off, n, out) true with 0..n bytes; empty at/past EOF
    //   write(path, data)           true when the host stored the bytes
    //   deleteFile(path)            true when removed or already absent
    struct Provider {
        // Return an owned, seekable read-only descriptor, or -1.
        std::function<int(const std::string &)> openRead;
        // Return direct child names for a logical directory.
        std::function<bool(const std::string &, std::vector<std::string> &)> list;
        // Read a loose sidecar file. Packed entries do not use this callback.
        std::function<bool(const std::string &, std::vector<uint8_t> &)> read;

        std::function<bool(const std::string &, Stat &)> stat;
        std::function<bool(const std::string &, uint64_t, size_t,
                           std::vector<uint8_t> &)> readRange;
        std::function<bool(const std::string &, const std::vector<uint8_t> &)> write;
        std::function<bool(const std::string &)> deleteFile;
        // Desktop policy for trusted game directories: prefer loose sidecar
        // files beside the base pack over packed entries. Overlay roots remain
        // the highest-priority layer.
        bool loose_first = false;
    };

    struct Root {
        std::string label;   // reported in Resolved and "overlay:<label>" origins
        std::string path;    // UTF-8 root directory; empty means the cwd
        bool writable = false;
        bool overlay = false; // overlay roots are always read-only
    };

    // Details of the winning root for a read/stat/write. `full_path` is the
    // root-qualified candidate path; for filesystem hits `actual` and
    // `full_path` keep the real on-disk spelling.
    struct Resolved {
        size_t root_index = 0;
        std::string label;
        std::string root;
        std::string logical;
        std::string actual;
        std::string full_path;
        bool via_provider = false;
    };

    HostVfs();
    ~HostVfs();
    HostVfs(HostVfs &&) noexcept;
    HostVfs &operator=(HostVfs &&) noexcept;
    HostVfs(const HostVfs &) = delete;
    HostVfs &operator=(const HostVfs &) = delete;

    // ---- configuration -------------------------------------------------
    void SetProvider(const Provider &provider);
    // Appends a root with higher priority than each previously added root.
    // An overlay root is never writable. Returns false only when both the
    // label and the path are empty.
    bool AddRoot(const Root &root);
    bool AddRoot(const std::string &label, const std::string &path,
                 bool writable = false);
    void ClearRoots();
    std::vector<Root> Roots() const;
    // Marks roots whose path compares equal to `root` writable/read-only.
    // Overlay roots are rejected. Returns true when a root matched.
    bool SetWritableRoot(const std::string &root, bool writable = true);
    // Drops all lazy directory indexes; existing data is kept. Rebuilds occur
    // on the next lookup, so externally created files become visible.
    void Invalidate();

    // ---- shared logical-path helpers ----------------------------------
    // Returns false for empty names, absolute paths, drive/colon/ADS forms,
    // NUL bytes and any ".." segment. Backslashes become '/', empty and "."
    // segments are dropped, so "A\\b/./c" normalizes to "A/b/c".
    static bool NormalizePath(const std::string &name, std::string *normalized);
    // Like NormalizePath, but "" and "." designate the root directory and are
    // accepted (normalized to the empty string).
    static bool NormalizeDirectory(const std::string &name, std::string *normalized);
    // ASCII lower-case lookup key (non-ASCII bytes are preserved).
    static std::string FoldKey(const std::string &normalized);

    // ---- operations ----------------------------------------------------
    // Resolve the highest-priority regular file. `out` (if non-null) is
    // cleared on failure. `resolved` reports the winning root/path.
    bool Read(const std::string &name, std::vector<uint8_t> &out,
              Resolved *resolved = nullptr) const;
    // Range read of the winning regular file. Returns true with `out` empty
    // when offset is at/past EOF or size is zero; false for invalid names,
    // missing files and IO errors.
    bool ReadRange(const std::string &name, uint64_t offset, size_t size,
                   std::vector<uint8_t> &out, Resolved *resolved = nullptr) const;
    // Reports a regular file first (across roots in priority order); only if
    // no root holds a file does it report a directory. This matches Read/
    // Exists: a directory in a higher root does not hide a lower-root file.
    // (Named StatOf because the nested Stat type occupies the name inside the
    // class scope; PackManager exposes the operation as Stat.)
    bool StatOf(const std::string &name, Stat *out, Resolved *resolved = nullptr) const;
    // Direct children of a logical directory, sorted by folded name (stable).
    // "" or "." lists the root. Returns false for invalid/non-directory paths.
    bool List(const std::string &dir, std::vector<std::string> *children) const;
    // Writes/overwrites a loose file. Existing files are overwritten in place
    // (keeping their real spelling). Overlay roots, read-only roots and
    // directories are rejected. New parent directories are created inside a
    // writable root. Provider `write` is used when present, otherwise the
    // filesystem. Never touches packed resources (PackManager rejects those).
    bool Write(const std::string &name, const std::vector<uint8_t> &data,
               Resolved *resolved = nullptr) const;
    // Deletes a loose file. Returns true when the file was removed or was
    // already absent (idempotent); false for invalid names, overlay/read-only
    // targets and IO errors. `deleted` reports whether a file was removed.
    bool Delete(const std::string &name, bool *deleted = nullptr,
                Resolved *resolved = nullptr) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace artc
