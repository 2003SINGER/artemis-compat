// host_vfs_regressions.cpp — synthetic coverage for HostVfs, case-folded
// loose/overlay lookup, directory indexes, ranged reads, stat/write/delete and
// host provider callbacks. All fixtures are generated in temporary directories.
#include "pack/host_vfs.h"
#include "pack/pack_manager.h"
#include "pack/sha1.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>
#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
bool g_case_insensitive_fs = false;

void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

std::vector<uint8_t> Bytes(const std::string &s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

std::string Text(const std::vector<uint8_t> &bytes) {
    return std::string(bytes.begin(), bytes.end());
}

void Put32(std::vector<uint8_t> &out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((v >> (i * 8)) & 0xFF);
}

struct FileSpec {
    std::string name;
    std::vector<uint8_t> data;
};

FileSpec PackFile(const std::string &name, const std::string &data) {
    return FileSpec{name, Bytes(data)};
}

// Synthetic encrypted pf8 container: payload XORed with SHA1(count||records).
std::vector<uint8_t> BuildPack(const std::vector<FileSpec> &files) {
    std::vector<uint8_t> records;
    for (const auto &f : files) {
        Put32(records, static_cast<uint32_t>(f.name.size()));
        records.insert(records.end(), f.name.begin(), f.name.end());
        Put32(records, 0);
        Put32(records, 0);
        Put32(records, static_cast<uint32_t>(f.data.size()));
    }
    const uint32_t index_size = static_cast<uint32_t>(records.size() + 4);
    const uint32_t data_start = 7 + index_size;
    std::vector<uint8_t> data;
    size_t record_pos = 0;
    for (const auto &f : files) {
        const uint32_t off = data_start + static_cast<uint32_t>(data.size());
        const size_t field = record_pos + 4 + f.name.size() + 4;
        for (int i = 0; i < 4; ++i)
            records[field + i] = (off >> (i * 8)) & 0xFF;
        data.insert(data.end(), f.data.begin(), f.data.end());
        record_pos += 4 + f.name.size() + 12;
    }
    std::vector<uint8_t> hashed;
    Put32(hashed, static_cast<uint32_t>(files.size()));
    hashed.insert(hashed.end(), records.begin(), records.end());
    std::vector<uint8_t> key(20);
    artc::Sha1(hashed.data(), hashed.size(), key.data());
    size_t offset = 0;
    for (const auto &f : files) {
        for (size_t i = 0; i < f.data.size(); ++i)
            data[offset + i] ^= key[i % key.size()];
        offset += f.data.size();
    }
    std::vector<uint8_t> out = {'p', 'f', '8'};
    Put32(out, index_size);
    Put32(out, static_cast<uint32_t>(files.size()));
    out.insert(out.end(), records.begin(), records.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void WriteBytes(const fs::path &path, const std::vector<uint8_t> &data) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!data.empty())
        out.write(reinterpret_cast<const char *>(data.data()),
                  static_cast<std::streamsize>(data.size()));
}

void WriteText(const fs::path &path, const std::string &data) {
    WriteBytes(path, Bytes(data));
}

std::vector<uint8_t> ReadBytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto size = in.tellg();
    if (size <= 0) return {};
    std::vector<uint8_t> out(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char *>(out.data()),
                 static_cast<std::streamsize>(size)))
        return {};
    return out;
}

std::map<std::string, std::vector<uint8_t>> SnapshotDir(const fs::path &dir) {
    std::map<std::string, std::vector<uint8_t>> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(
             dir, fs::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        out[fs::relative(it->path(), dir, ec).generic_u8string()] =
            ReadBytes(it->path());
    }
    return out;
}

size_t CountFilesFolded(const fs::path &dir, const std::string &folded_name) {
    size_t count = 0;
    std::error_code ec;
    for (fs::directory_iterator it(
             dir, fs::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string name = it->path().filename().generic_u8string();
        for (char &c : name)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (name == folded_name) ++count;
    }
    return count;
}

fs::path UniqueTemp(const std::string &tag) {
    return fs::temp_directory_path() /
           ("artc-" + tag + "-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
}

// Some assertions describe behavior that can only be observed on a
// case-sensitive filesystem (a folded lookup must go through the lazy index).
// APFS and NTFS are case-insensitive by default; detect the test volume so
// those index-only assertions can be gated without weakening the rest.
bool ProbeCaseInsensitiveFs() {
    const fs::path dir = UniqueTemp("casefs-probe");
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    WriteText(dir / "CaseProbe.TXT", "probe");
    const bool insensitive = fs::exists(dir / "caseprobe.txt", ec) && !ec;
    std::error_code cleanup;
    fs::remove_all(dir, cleanup);
    return insensitive;
}

// ---------------------------------------------------------------------------
void TestPathSafetyHelpers() {
    std::string n;
    Check(artc::HostVfs::NormalizePath("A\\b/./c", &n) && n == "A/b/c",
          "normalize separators and dot segments");
    Check(artc::HostVfs::NormalizePath("a//b/.", &n) && n == "a/b",
          "normalize repeated separators");
    Check(artc::HostVfs::NormalizePath("dir/file", &n) && n == "dir/file",
          "plain logical name accepted");
    Check(artc::HostVfs::FoldKey("A/B.TTF") == "a/b.ttf", "ASCII fold key");
    Check(!artc::HostVfs::NormalizePath("../x", &n), "reject parent traversal");
    Check(!artc::HostVfs::NormalizePath("a/../b", &n),
          "reject embedded parent traversal");
    Check(!artc::HostVfs::NormalizePath("/x", &n), "reject absolute slash path");
    Check(!artc::HostVfs::NormalizePath("\\x", &n),
          "reject absolute backslash path");
    Check(!artc::HostVfs::NormalizePath("C:\\x", &n), "reject drive path");
    Check(!artc::HostVfs::NormalizePath("", &n), "reject empty name");
    Check(!artc::HostVfs::NormalizePath(".", &n),
          "reject dot as a file name");
    Check(!artc::HostVfs::NormalizePath(std::string("a\0b", 3), &n),
          "reject NUL byte");
    Check(artc::HostVfs::NormalizeDirectory("", &n) && n.empty(),
          "empty directory is the root");
    Check(artc::HostVfs::NormalizeDirectory(".", &n) && n.empty(),
          "dot directory is the root");
    Check(artc::HostVfs::NormalizeDirectory("Data/", &n) && n == "Data",
          "directory trailing slash normalized");
    Check(!artc::HostVfs::NormalizeDirectory("..", &n),
          "reject directory traversal");
    Check(!artc::HostVfs::NormalizeDirectory("/", &n),
          "reject absolute directory");
}

// ---------------------------------------------------------------------------
void TestLooseAndOverlayCaseFolding() {
    const fs::path base = UniqueTemp("host-vfs");
    const fs::path root = base / "root";
    const fs::path game = root / "Game";
    const fs::path common = root / "Patches" / "common";
    const fs::path windows = root / "Patches" / "windows";
    fs::create_directories(game / "Data");
    fs::create_directories(game / "Fonts");
    fs::create_directories(game / "LooseOnly" / "Deep");
    fs::create_directories(common / "Data");
    fs::create_directories(common / "Fonts");
    fs::create_directories(windows / "Data");

    std::vector<uint8_t> clip(96);
    for (size_t i = 0; i < clip.size(); ++i)
        clip[i] = static_cast<uint8_t>((i * 37 + 11) & 0xFF);
    std::vector<uint8_t> overlay_clip(48);
    for (size_t i = 0; i < overlay_clip.size(); ++i)
        overlay_clip[i] = static_cast<uint8_t>((i * 13 + 7) & 0xFF);

    const std::string base_pack_path = (game / "root.pfs").generic_u8string();
    const std::string patch_pack_path =
        (game / "root.pfs.000").generic_u8string();
    WriteBytes(game / "root.pfs",
               BuildPack({
                   PackFile("system/first.iet", "pack-first"),
                   PackFile("Data/PackOnly.txt", "pack-only"),
                   PackFile("Data/Shared.txt", "pack-base"),
                   PackFile("Data/OverlayVsPack.txt", "pack-overlay-vs"),
                   FileSpec{"Media/Clip.bin", clip},
                   PackFile("Media/OverlayClip.bin",
                            "PACK-OVERLAY-CLIP-0123456789"),
               }));
    WriteBytes(game / "root.pfs.000",
               BuildPack({
                   PackFile("Data/Shared.txt", "pack-patch"),
                   PackFile("Data/PatchOnly.txt", "patch-only"),
               }));

    WriteText(game / "Data" / "Hello.txt", "loose-hello");
    WriteText(game / "Data" / "LooseOnlyData.txt", "loose-data");
    WriteText(game / "Data" / "Shared.txt", "loose-shared");
    WriteText(game / "Fonts" / "Test.TTF", "loose-font-data");
    WriteText(game / "LooseOnly" / "Deep" / "File.txt", "loose-deep");
    WriteText(game / "plain.txt", "loose-root");

    WriteText(common / "Data" / "Hello.txt", "overlay-common");
    WriteText(common / "Data" / "COMMON_ONLY.txt", "common-only");
    WriteText(common / "Data" / "OverlayVsPack.txt",
              "overlay-over-vs-pack");
    WriteText(common / "Fonts" / "Common.TTF", "common-font");
    WriteText(windows / "Data" / "Hello.txt", "overlay-windows");
    WriteText(windows / "Data" / "Windows_Only.txt", "windows-only");
    WriteBytes(windows / "Media" / "OverlayClip.bin", overlay_clip);

    artc::PackManager packs;
    const std::vector<artc::PackManager::Overlay> overlays = {
        {"common", common.generic_u8string()},
        {"windows", windows.generic_u8string()}};
    Check(packs.OpenChain(base_pack_path, {}, {}, overlays),
          "open pack chain with overlays");
    Check(packs.Packs().size() == 2, "base pack and one patch volume loaded");
    Check(packs.Overlays().size() == 2, "both overlay layers recorded");
    Check(packs.PackPath() == base_pack_path, "PackPath preserved");
    Check(packs.LooseRoot() == game.generic_u8string(), "LooseRoot is pack directory");

    auto expect = [&](const std::string &name, const std::string &data,
                      const std::string &origin, const std::string &what) {
        std::vector<uint8_t> out;
        std::string org;
        Check(packs.ReadWithOrigin(name, out, &org), "read " + what);
        Check(Text(out) == data, what + " content");
        Check(org == origin, what + " origin: got " + org);
        Check(packs.Exists(name), what + " Exists matches Read");
        Check(packs.OriginOf(name) == origin, what + " OriginOf matches Read");
    };

    expect("data/hello.TXT", "overlay-windows", "overlay:windows",
           "later overlay wins (case-folded query)");
    expect("DATA\\HELLO.txt", "overlay-windows", "overlay:windows",
           "backslash query over later overlay");
    expect("Data/Hello.txt", "overlay-windows", "overlay:windows",
           "exact overlay query");
    expect("data/common_only.TXT", "common-only", "overlay:common",
           "lower overlay supplies unique resource");
    expect("Data/OverlayVsPack.txt", "overlay-over-vs-pack",
           "overlay:common", "overlay wins over pack");
    expect("DATA/shared.txt", "pack-patch", "pfs:" + patch_pack_path,
           "later patch pack wins");
    expect("data/PackOnly.TXT", "pack-only", "pfs:" + base_pack_path,
           "base pack fallback");
    expect("data/PatchOnly.txt", "patch-only", "pfs:" + patch_pack_path,
           "unique patch resource");
    expect("data/looseonlydata.txt", "loose-data",
           "loose:" + (game / "Data" / "LooseOnlyData.txt").generic_u8string(),
           "loose case-folded lookup reports real spelling");
    expect("Fonts/test.TTF", "loose-font-data",
           "loose:" + (game / "Fonts" / "Test.TTF").generic_u8string(),
           "mixed-case loose file resolves");
    expect("looseonly/deep/file.TXT", "loose-deep",
           "loose:" + (game / "LooseOnly" / "Deep" / "File.txt").generic_u8string(),
           "nested mixed-case loose path resolves");
    expect("PLAIN.TXT", "loose-root",
           "loose:" + (game / "plain.txt").generic_u8string(),
           "root-level loose file resolves case-insensitively");
    expect("Media/clip.BIN", Text(clip), "pfs:" + base_pack_path,
           "packed binary payload");
    expect("media/OVERLAYCLIP.bin", Text(overlay_clip), "overlay:windows",
           "overlay binary payload wins over packed entry");

    {
        std::vector<uint8_t> out = Bytes("stale");
        std::string org = "stale";
        Check(!packs.Read("missing.txt", out) && out.empty(),
              "missing resource read fails and clears output");
        Check(!packs.Exists("missing.txt"), "missing resource does not exist");
        Check(packs.OriginOf("missing.txt").empty(), "missing origin empty");
        Check(!packs.ReadWithOrigin("missing.txt", out, &org) && org == "stale",
              "failed ReadWithOrigin leaves origin untouched");
        for (const std::string &bad :
             {std::string(), std::string("../Game/root.pfs"),
              std::string("/etc/passwd"), std::string("Data/../../escape"),
              std::string("C:\\Windows\\win.ini"), std::string("Data/hello.txt/x")}) {
            std::vector<uint8_t> ignored;
            Check(!packs.Read(bad, ignored), "reject invalid/missing read: " + bad);
            Check(!packs.Exists(bad), "reject invalid/missing Exists: " + bad);
            Check(packs.OriginOf(bad).empty(),
                  "reject invalid/missing OriginOf: " + bad);
        }
    }

    // Directory listing: overlays first, then packs, then loose; folded
    // dedupe keeps the higher-priority spelling; sorted by folded name.
    {
        std::vector<std::string> names;
        const std::vector<std::string> data_children = {
            "COMMON_ONLY.txt", "Hello.txt", "LooseOnlyData.txt",
            "OverlayVsPack.txt", "PackOnly.txt", "PatchOnly.txt",
            "Shared.txt", "Windows_Only.txt"};
        Check(packs.List("Data", &names) && names == data_children,
              "List Data merged and stable");
        Check(packs.List("data", &names) && names == data_children,
              "List is case-insensitive");
        Check(packs.List("DATA/", &names) && names == data_children,
              "List normalizes trailing slash");
        const std::vector<std::string> root_children = {
            "Data", "Fonts", "LooseOnly", "Media", "plain.txt", "system"};
        Check(packs.List("", &names) && names == root_children,
              "List root omits packed container files and merges dirs");
        Check(packs.List(".", &names) && names == root_children,
              "List dot root");
        Check(packs.List("Fonts", &names) &&
                  names == std::vector<std::string>({"Common.TTF", "Test.TTF"}),
              "List Fonts merges overlay and loose fonts");
        Check(packs.List("media", &names) &&
                  names == std::vector<std::string>({"Clip.bin", "OverlayClip.bin"}),
              "List media merges overlay and pack");
        Check(packs.List("LooseOnly", &names) &&
                  names == std::vector<std::string>({"Deep"}),
              "List loose directory");
        Check(packs.List("looseonly/deep", &names) &&
                  names == std::vector<std::string>({"File.txt"}),
              "List nested loose directory case-insensitively");
        Check(packs.List("system", &names) &&
                  names == std::vector<std::string>({"first.iet"}),
              "List packed directory");
        Check(!packs.List("MissingDir", &names) && names.empty(),
              "List missing directory fails");
        Check(!packs.List("Data/Hello.txt", &names) && names.empty(),
              "List file path fails");
        Check(!packs.List("../Data", &names) && names.empty(),
              "List traversal fails");
        Check(!packs.List("/", &names) && names.empty(),
              "List absolute path fails");
    }

    // Ranged reads: packed entries decrypt mid-stream with the right phase,
    // overlays win over packs and loose files are ranged directly.
    {
        auto expect_range = [&](const std::string &name, uint64_t offset,
                                size_t size, const std::vector<uint8_t> &full,
                                const std::string &what) {
            std::vector<uint8_t> out;
            Check(packs.ReadRange(name, offset, size, out), "ReadRange " + what);
            std::vector<uint8_t> want;
            if (offset < full.size() && size > 0) {
                const size_t begin = static_cast<size_t>(offset);
                const size_t end = std::min(full.size(), begin + size);
                want.assign(full.begin() + begin, full.begin() + end);
            }
            Check(out == want, "ReadRange bytes " + what);
        };
        for (uint64_t offset : {uint64_t(0), uint64_t(1), uint64_t(7),
                                uint64_t(19), uint64_t(20), uint64_t(21),
                                uint64_t(27), uint64_t(40), uint64_t(80),
                                uint64_t(95), uint64_t(96), uint64_t(200)}) {
            for (size_t size : {size_t(0), size_t(1), size_t(5), size_t(13),
                                size_t(64), size_t(200)}) {
                expect_range("media/clip.BIN", offset, size, clip,
                             "packed @" + std::to_string(offset) + "+" +
                                 std::to_string(size));
            }
        }
        expect_range("Media/OverlayClip.bin", 5, 17, overlay_clip,
                     "overlay-wins-medium-range");
        expect_range("Media/OverlayClip.bin", 0, 1000, overlay_clip,
                     "overlay full range");
        expect_range("Fonts/test.TTF", 4, 5, Bytes("loose-font-data"),
                     "loose range");
        expect_range("data/looseonlydata.txt", 0, 1000, Bytes("loose-data"),
                     "loose full range");
        std::vector<uint8_t> out = Bytes("stale");
        Check(packs.ReadRange("media/clip.bin", 96, 5, out) && out.empty(),
              "ReadRange at EOF is empty success");
        Check(packs.ReadRange("media/clip.bin", 1000, 5, out) && out.empty(),
              "ReadRange past EOF is empty success");
        Check(packs.ReadRange("media/clip.bin", 0, 0, out) && out.empty(),
              "ReadRange zero length is empty success");
        out = Bytes("stale");
        Check(!packs.ReadRange("missing.bin", 0, 4, out) && out.empty(),
              "ReadRange missing fails");
        out = Bytes("stale");
        Check(!packs.ReadRange("../escape.bin", 0, 4, out) && out.empty(),
              "ReadRange traversal fails");
        std::vector<uint8_t> full;
        Check(packs.ReadRange("MEDIA/CLIP.BIN", 0, 4096, full) && full == clip,
              "ReadRange full equals Read");
    }

    // Stat: files, packed files (mtime 0), directories (real or pack-implied).
    {
        artc::HostVfs::Stat st;
        Check(packs.Stat("data/hello.TXT", &st) && st.exists &&
                  !st.is_directory && st.size == 15 && st.mtime > 0,
              "Stat overlay file size/mtime");
        Check(packs.Stat("DATA/PACKONLY.txt", &st) && st.exists &&
                  !st.is_directory && st.size == 9 && st.mtime == 0,
              "Stat packed file size and zero mtime");
        Check(packs.Stat("Data/OverlayVsPack.txt", &st) && st.exists &&
                  !st.is_directory &&
                  st.size == std::string("overlay-over-vs-pack").size(),
              "Stat overlay-over-pack reports overlay size");
        Check(packs.Stat("data/looseonlydata.txt", &st) && st.exists &&
                  !st.is_directory && st.size == 10 && st.mtime > 0,
              "Stat loose file size/mtime");
        Check(packs.Stat("FONTS/TEST.TTF", &st) && st.exists &&
                  st.size == 15 && st.mtime > 0,
              "Stat mixed-case loose file");
        Check(packs.Stat("Fonts", &st) && st.exists && st.is_directory &&
                  st.size == 0 && st.mtime > 0,
              "Stat overlay directory");
        Check(packs.Stat("LooseOnly", &st) && st.exists && st.is_directory &&
                  st.mtime > 0,
              "Stat loose directory");
        Check(packs.Stat("looseonly/deep", &st) && st.exists &&
                  st.is_directory && st.mtime > 0,
              "Stat nested loose directory");
        Check(packs.Stat("system", &st) && st.exists && st.is_directory &&
                  st.size == 0 && st.mtime == 0,
              "Stat pack-implied directory");
        Check(packs.Stat("Data", &st) && st.exists && st.is_directory,
              "Stat merged directory from overlay");
        Check(packs.Stat("Media", &st) && st.exists && st.is_directory,
              "Stat pack directory");
        Check(!packs.Stat("missing.bin", &st) && !st.exists &&
                  !st.is_directory && st.size == 0 && st.mtime == 0,
              "Stat missing clears output");
        Check(!packs.Stat("../escape", &st) && !st.exists,
              "Stat traversal fails");

        const fs::path loose = game / "Data" / "LooseOnlyData.txt";
        artc::HostVfs::Stat before;
        Check(packs.Stat("Data/LooseOnlyData.txt", &before), "Stat before mtime shift");
        std::error_code ec;
        const auto ft = fs::last_write_time(loose, ec);
        if (!ec) fs::last_write_time(loose, ft - std::chrono::seconds(120), ec);
        Check(!ec, "shift loose file mtime");
        artc::HostVfs::Stat after;
        Check(packs.Stat("data/looseonlydata.txt", &after),
              "Stat after mtime shift");
        const int64_t delta = before.mtime - after.mtime;
        Check(delta >= 118 && delta <= 122,
              "Stat loose mtime tracks the filesystem");
    }

    Check(packs.FindFont() == "Fonts/Common.TTF",
          "FindFont prefers overlay font and is case-insensitive");

    const std::vector<uint8_t> base_pack_before = ReadBytes(game / "root.pfs");
    const std::vector<uint8_t> patch_before = ReadBytes(game / "root.pfs.000");
    const auto common_before = SnapshotDir(common);
    const auto windows_before = SnapshotDir(windows);

    // Loose writes/overwrites/deletes, keeping real casing.
    {
        Check(packs.Write("Data/WriteMe.txt", Bytes("written-one")),
              "write new loose file");
        Check(fs::is_regular_file(game / "Data" / "WriteMe.txt"),
              "new loose file lands in the base loose root");
        std::vector<uint8_t> out;
        std::string org;
        Check(packs.ReadWithOrigin("data/writeme.TXT", out, &org) &&
                  Text(out) == "written-one",
              "read written loose file case-insensitively");
        Check(org ==
                  "loose:" + (game / "Data" / "WriteMe.txt").generic_u8string(),
              "written file origin keeps real spelling");
        Check(packs.Write("data/writeme.txt", Bytes("written-two")),
              "overwrite loose file via different query casing");
        Check(Text(ReadBytes(game / "Data" / "WriteMe.txt")) == "written-two",
              "overwrite targets the existing real spelling");
        Check(CountFilesFolded(game / "Data", "writeme.txt") == 1,
              "overwrite does not create a second differently-cased file");
        Check(packs.ReadWithOrigin("DATA/WRITEME.TXT", out, &org) &&
                  Text(out) == "written-two" &&
                  org == "loose:" +
                             (game / "Data" / "WriteMe.txt").generic_u8string(),
              "overwritten loose content and origin");

        Check(packs.Write("NewDir/Sub/New.txt", Bytes("nested")),
              "write nested new loose file");
        Check(fs::is_regular_file(game / "NewDir" / "Sub" / "New.txt"),
              "nested loose file created with parent directories");
        Check(packs.Read("NEWDIR/sub/NEW.TXT", out) && Text(out) == "nested",
              "nested written file reads case-insensitively");
        std::vector<std::string> names;
        Check(packs.List("newdir", &names) &&
                  names == std::vector<std::string>({"Sub"}),
              "List sees newly written loose directory");
        Check(packs.List("newdir/sub", &names) &&
                  names == std::vector<std::string>({"New.txt"}),
              "List sees newly written nested file");
        Check(packs.List("", &names) &&
                  names == std::vector<std::string>(
                               {"Data", "Fonts", "LooseOnly", "Media", "NewDir",
                                "plain.txt", "system"}),
              "root listing includes new loose directory");

        Check(packs.Write("data/looseonlydata.TXT", Bytes("loose-updated")),
              "overwrite existing loose file with folded query");
        Check(Text(ReadBytes(game / "Data" / "LooseOnlyData.txt")) ==
                  "loose-updated",
              "existing loose file overwritten in place");
        Check(packs.ReadWithOrigin("DATA/LOOSEONLYDATA.TXT", out, &org) &&
                  Text(out) == "loose-updated" &&
                  org == "loose:" +
                             (game / "Data" / "LooseOnlyData.txt")
                                 .generic_u8string(),
              "existing loose file keeps real spelling");

        // Pack and overlay are read-only.
        Check(!packs.Write("Data/Hello.txt", Bytes("hacked")),
              "overlay write is rejected");
        Check(Text(ReadBytes(windows / "Data" / "Hello.txt")) ==
                  "overlay-windows",
              "windows overlay file unchanged");
        Check(!packs.Write("Data/OverlayVsPack.txt", Bytes("hacked")),
              "common overlay write is rejected");
        Check(Text(ReadBytes(common / "Data" / "OverlayVsPack.txt")) ==
                  "overlay-over-vs-pack",
              "common overlay file unchanged");
        Check(packs.Read("Data/OverlayVsPack.txt", out) &&
                  Text(out) == "overlay-over-vs-pack",
              "overlay content unchanged after rejected write");
        Check(!packs.Write("Data/Shared.txt", Bytes("hacked")),
              "packed entry write is rejected");
        Check(!packs.Write("Data/PackOnly.txt", Bytes("hacked")),
              "packed-only entry write is rejected");
        Check(!packs.Write("system/first.iet", Bytes("hacked")),
              "packed script write is rejected");
        Check(!packs.Write("system", Bytes("hacked")),
              "pack-implied directory write is rejected");
        Check(packs.Read("Data/Shared.txt", out) &&
                  Text(out) == "pack-patch",
              "pack content unchanged after rejected write");

        // Traversal/absolute/empty names never write.
        Check(!packs.Write("../escape.txt", Bytes("x")),
              "traversal write rejected");
        Check(!fs::exists(base / "escape.txt"),
              "no file written outside the root");
        Check(!packs.Write("/tmp/artc-vfs-escape.txt", Bytes("x")),
              "absolute write rejected");
        Check(!packs.Write("", Bytes("x")), "empty name write rejected");
        Check(!packs.Write("Data/../../escape.txt", Bytes("x")),
              "embedded traversal write rejected");
        Check(!packs.Write("Data/Hello.txt/sub.txt", Bytes("x")),
              "write through a file path rejected");

        bool deleted = false;
        Check(packs.Delete("data/writeme.txt", &deleted) && deleted,
              "delete loose file via folded name");
        Check(!fs::exists(game / "Data" / "WriteMe.txt"),
              "deleted loose file removed");
        Check(!packs.Exists("Data/WriteMe.txt"),
              "deleted loose file no longer exists");
        deleted = true;
        Check(packs.Delete("data/writeme.txt", &deleted) && !deleted,
              "delete absent loose file is idempotent");
        deleted = false;
        Check(packs.Delete("NewDir/Sub/New.txt", &deleted) && deleted,
              "delete nested loose file");
        Check(fs::is_directory(game / "NewDir" / "Sub"),
              "delete keeps parent directories");
        std::vector<std::string> names_after;
        Check(packs.List("NewDir/Sub", &names_after) && names_after.empty(),
              "existing empty directory still lists as empty");
        deleted = false;
        Check(packs.Delete("Data/DoesNotExist.txt", &deleted) && !deleted,
              "delete absent loose file reports success without deletion");

        Check(!packs.Delete("Data/Hello.txt"),
              "overlay delete is rejected");
        Check(fs::is_regular_file(windows / "Data" / "Hello.txt") &&
                  Text(ReadBytes(windows / "Data" / "Hello.txt")) ==
                      "overlay-windows",
              "overlay file still present after rejected delete");
        Check(!packs.Delete("Data/OverlayVsPack.txt"),
              "common overlay delete is rejected");
        Check(!packs.Delete("Data/Shared.txt"),
              "packed entry delete is rejected");
        Check(!packs.Delete("Data/PackOnly.txt"),
              "packed-only delete is rejected");
        Check(!packs.Delete("system/first.iet"),
              "packed script delete is rejected");
        Check(!packs.Delete("system"),
              "pack-implied directory delete is rejected");
        Check(packs.Read("Data/Shared.txt", out) &&
                  Text(out) == "pack-patch",
              "pack content unchanged after rejected delete");
        Check(!packs.Delete("../escape.txt"), "traversal delete rejected");
        Check(!packs.Delete(""), "empty name delete rejected");

        // Writable-root control; overlays can never be opted in.
        packs.SetLooseWritable(false);
        Check(!packs.LooseWritable(), "loose writable disabled");
        Check(!packs.Write("Data/Blocked.txt", Bytes("blocked")),
              "write rejected while loose root read-only");
        Check(!fs::exists(game / "Data" / "Blocked.txt"),
              "no blocked file created");
        Check(!packs.Delete("Data/LooseOnlyData.txt"),
              "delete rejected while loose root read-only");
        Check(fs::is_regular_file(game / "Data" / "LooseOnlyData.txt"),
              "read-only loose file kept");
        Check(packs.SetWritableRoot(game.generic_u8string()),
              "SetWritableRoot enables the base loose root");
        Check(packs.LooseWritable(), "loose root writable after SetWritableRoot");
        Check(packs.Write("Data/Reenabled.txt", Bytes("ok")),
              "write works after re-enabling loose root");
        deleted = false;
        Check(packs.Delete("Data/Reenabled.txt", &deleted) && deleted,
              "delete works after re-enabling loose root");
        Check(!packs.SetWritableRoot(common.generic_u8string()),
              "overlay root cannot be made writable");
        Check(!packs.SetWritableRoot((base / "elsewhere").generic_u8string()),
              "unknown root cannot be made writable");
    }

    Check(ReadBytes(game / "root.pfs") == base_pack_before,
          "base pack bytes unchanged after all writes/deletes");
    Check(ReadBytes(game / "root.pfs.000") == patch_before,
          "patch pack bytes unchanged after all writes/deletes");
    Check(SnapshotDir(common) == common_before,
          "common overlay unchanged after all writes/deletes");
    Check(SnapshotDir(windows) == windows_before,
          "windows overlay unchanged after all writes/deletes");

    // Without overlays, a base loose font is the lowest-priority fallback.
    {
        artc::PackManager loose_only;
        Check(loose_only.OpenChain(base_pack_path, {}),
              "open chain without overlays");
        Check(loose_only.FindFont() == "Fonts/Test.TTF",
              "FindFont falls back to mixed-case loose font");
    }

    std::error_code cleanup;
    fs::remove_all(base, cleanup);
}

// ---------------------------------------------------------------------------
void TestHostVfsDirect() {
    const fs::path base = UniqueTemp("vfs-direct");
    const fs::path root_a = base / "a";
    const fs::path root_b = base / "b";
    const fs::path root_over = base / "over";
    const fs::path root_ro = base / "ro";
    const fs::path outside = base / "outside";
    fs::create_directories(root_a / "Fonts");
    fs::create_directories(root_a / "Data");
    fs::create_directories(root_a / "Dir" / "Sub");
    fs::create_directories(root_b / "Fonts");
    fs::create_directories(root_b / "Data");
    fs::create_directories(root_over / "Data");
    fs::create_directories(root_ro / "Data");
    fs::create_directories(outside);

    WriteText(root_a / "Fonts" / "Test.TTF", "low-font");
    WriteText(root_a / "Data" / "LowOnly.txt", "low-only");
    WriteText(root_a / "Data" / "LowOnly2.txt", "l2");
    WriteText(root_a / "Dir" / "Other.txt", "other");
    WriteText(root_a / "Dir" / "Sub" / "Deep.txt", "deep");
    WriteText(root_b / "Fonts" / "TEST.ttf", "high-font");
    WriteText(root_b / "Data" / "High.txt", "high");
    WriteText(root_over / "Data" / "Low.txt", "overlay-low");
    WriteText(root_over / "Data" / "Overlay.txt", "overlay");
    WriteText(root_ro / "Data" / "ReadOnly.txt", "ro");
    WriteText(outside / "Secret.TXT", "secret");

    // Optional symlinks: the index/reads must never follow them.
    bool symlinks = false;
    {
        std::error_code ec;
        fs::create_directory_symlink(outside, root_a / "LinkDir", ec);
        if (!ec) {
            fs::create_symlink(outside / "Secret.TXT", root_a / "LinkFile.txt", ec);
            symlinks = !ec;
        }
    }

    artc::HostVfs vfs;
    Check(vfs.AddRoot("low", root_a.generic_u8string(), true),
          "add low-priority writable root");
    Check(vfs.AddRoot("high", root_b.generic_u8string(), true),
          "add high-priority writable root");
    Check(vfs.AddRoot({"over", root_over.generic_u8string(), true, true}),
          "add overlay root (overlay flag forces read-only)");
    Check(vfs.AddRoot({"ro", root_ro.generic_u8string(), false, false}),
          "add read-only root");
    {
        const std::vector<artc::HostVfs::Root> roots = vfs.Roots();
        Check(roots.size() == 4, "four roots recorded");
        Check(roots[2].overlay && !roots[2].writable,
              "overlay root is never writable");
    }

    std::vector<uint8_t> out;
    artc::HostVfs::Resolved got;
    Check(vfs.Read("fonts/test.ttf", out, &got) && Text(out) == "high-font",
          "higher root wins and folds case");
    Check(got.label == "high" && got.actual == "Fonts/TEST.ttf" &&
              got.full_path ==
                  (root_b / "Fonts" / "TEST.ttf").generic_u8string() &&
              !got.via_provider,
          "Resolved reports real on-disk spelling for folded hit");
    Check(vfs.Read("DATA/low.TXT", out, &got) && Text(out) == "overlay-low" &&
              got.label == "over",
          "later overlay root wins over lower roots");
    Check(vfs.Read("Data/LowOnly.txt", out, &got) &&
              Text(out) == "low-only" && got.label == "low" &&
              got.actual == "Data/LowOnly.txt",
          "low root still supplies unique resources");
    Check(vfs.Read("dir/sub/deep.TXT", out, &got) && Text(out) == "deep" &&
              got.actual == "Dir/Sub/Deep.txt",
          "nested folded lookup keeps real spelling");
    Check(!vfs.Read("missing.txt", out) && out.empty(), "missing read fails");

    // Symlinks and symlinked directories are not followed.
    {
        std::vector<uint8_t> link_out;
        Check(!vfs.Read("LinkFile.txt", link_out),
              "symlinked file is not readable");
        Check(!vfs.Read("LinkDir/Secret.TXT", link_out),
              "symlinked directory is not traversed");
        Check(!vfs.Read("linkdir/secret.txt", link_out),
              "symlinked directory is not matched by folded lookup");
        artc::HostVfs::Stat link_st;
        Check(!vfs.StatOf("LinkFile.txt", &link_st),
              "Stat does not follow symlinked file");
        Check(!vfs.StatOf("LinkDir", &link_st),
              "Stat does not follow symlinked directory");
        std::vector<std::string> link_names;
        Check(!vfs.List("LinkDir", &link_names),
              "List does not follow symlinked directory");
    }

    {
        artc::HostVfs::Stat st;
        Check(vfs.StatOf("DATA/low.txt", &st) && st.exists &&
                  !st.is_directory && st.size == 11 && st.mtime > 0,
              "Stat overlay file");
        Check(vfs.StatOf("Data/High.txt", &st) && st.exists &&
                  !st.is_directory && st.size == 4,
              "Stat high-root file");
        Check(vfs.StatOf("Fonts", &st) && st.exists && st.is_directory,
              "Stat directory (file pass skipped, directory pass found)");
        Check(!vfs.StatOf("missing", &st) && !st.exists,
              "Stat missing reports exists=false (no throw)");
        Check(!vfs.StatOf("../x", &st), "Stat traversal rejected");
    }

    {
        std::vector<std::string> names;
        Check(vfs.List("Data", &names) &&
                  names == std::vector<std::string>(
                               {"High.txt", "Low.txt", "LowOnly.txt",
                                "LowOnly2.txt", "Overlay.txt",
                                "ReadOnly.txt"}),
              "List merges roots with higher priority spelling and stable sort");
        Check(vfs.List("", &names) &&
                  names == std::vector<std::string>({"Data", "Dir", "Fonts"}),
              "List root merges directories");
        Check(vfs.List("dir", &names) &&
                  names == std::vector<std::string>({"Other.txt", "Sub"}),
              "List case-folded directory");
        Check(vfs.List("DIR/SUB", &names) &&
                  names == std::vector<std::string>({"Deep.txt"}),
              "List nested case-folded directory");
        Check(!vfs.List("missing", &names) && names.empty(),
              "List missing directory");
        Check(!vfs.List("Data/High.txt", &names) && names.empty(),
              "List file fails");
        Check(!vfs.List("..", &names) && names.empty(),
              "List traversal rejected");
    }

    {
        const std::string overlay_low = "overlay-low";
        std::vector<uint8_t> part;
        Check(vfs.ReadRange("data/low.txt", 2, 3, part) &&
                  Text(part) == overlay_low.substr(2, 3),
              "HostVfs ReadRange slices winning overlay");
        Check(vfs.ReadRange("data/low.txt", 11, 4, part) && part.empty(),
              "HostVfs ReadRange at EOF is empty success");
        Check(vfs.ReadRange("data/low.txt", 0, 0, part) && part.empty(),
              "HostVfs ReadRange zero length");
        Check(vfs.ReadRange("Fonts/test.ttf", 1, 4, part) &&
                  Text(part) == "igh-",
              "HostVfs ReadRange folds case and keeps phase");
        Check(!vfs.ReadRange("missing", 0, 1, part) && part.empty(),
              "HostVfs ReadRange missing");
    }

    // Writes: highest writable non-overlay owner wins; overlay/read-only/dir
    // targets are rejected; traversal never escapes.
    {
        Check(vfs.Write("Data/New.txt", Bytes("new")),
              "write new file to highest writable root");
        Check(fs::is_regular_file(root_b / "Data" / "New.txt") &&
                  !fs::exists(root_a / "Data" / "New.txt"),
              "new write lands in high root");
        Check(vfs.Read("data/new.TXT", out, &got) && Text(out) == "new" &&
                  got.label == "high" && got.actual == "Data/New.txt",
              "new write reads back from high root");
        Check(vfs.Write("data/lowonly.txt", Bytes("low-updated")),
              "overwrite existing file in lower writable root");
        Check(Text(ReadBytes(root_a / "Data" / "LowOnly.txt")) == "low-updated",
              "lower root file overwritten in place");
        Check(vfs.Read("Data/LowOnly.txt", out, &got) &&
                  Text(out) == "low-updated" && got.label == "low" &&
                  got.actual == "Data/LowOnly.txt",
              "overwrite keeps real spelling");
        Check(vfs.Write("Brand/NewDir/File.txt", Bytes("brand")),
              "write creates nested directories in writable root");
        Check(fs::is_regular_file(root_b / "Brand" / "NewDir" / "File.txt"),
              "nested write created in high root");
        Check(vfs.Read("BRAND/newdir/FILE.TXT", out) &&
                  Text(out) == "brand",
              "nested write reads back case-insensitively");
        std::vector<std::string> names;
        Check(vfs.List("", &names) &&
                  names == std::vector<std::string>(
                               {"Brand", "Data", "Dir", "Fonts"}),
              "List sees written directories");
        Check(!vfs.Write("Data/Overlay.txt", Bytes("x")),
              "overlay write rejected");
        Check(!vfs.Write("Data/ReadOnly.txt", Bytes("x")),
              "read-only root write rejected");
        Check(Text(ReadBytes(root_ro / "Data" / "ReadOnly.txt")) == "ro",
              "read-only root file unchanged");
        Check(!vfs.Write("Dir", Bytes("x")), "directory write rejected");
        Check(!vfs.Write("../escape.txt", Bytes("x")),
              "HostVfs traversal write rejected");
        Check(!fs::exists(base / "escape.txt"), "no escaped file written");
        Check(!vfs.Write("", Bytes("x")), "HostVfs empty write rejected");

        bool deleted = false;
        Check(vfs.Delete("DATA/new.txt", &deleted) && deleted,
              "delete file from high root");
        Check(!fs::exists(root_b / "Data" / "New.txt"),
              "deleted file removed from disk");
        Check(!vfs.Read("Data/New.txt", out), "deleted file unreadable");
        deleted = true;
        Check(vfs.Delete("Data/New.txt", &deleted) && !deleted,
              "delete absent is idempotent");
        deleted = false;
        Check(!vfs.Delete("Data/Overlay.txt", &deleted) && !deleted,
              "overlay delete rejected");
        Check(fs::is_regular_file(root_over / "Data" / "Overlay.txt"),
              "overlay file kept");
        Check(!vfs.Delete("Data/ReadOnly.txt", &deleted),
              "read-only delete rejected");
        Check(fs::is_regular_file(root_ro / "Data" / "ReadOnly.txt"),
              "read-only file kept");
        Check(!vfs.Delete("Dir", &deleted), "directory delete rejected");
        Check(!vfs.Delete("../escape.txt", &deleted),
              "HostVfs traversal delete rejected");
    }

    // Writable flag toggling per root.
    {
        Check(vfs.SetWritableRoot(root_a.generic_u8string(), false),
              "disable writable on base root");
        Check(!vfs.Write("data/lowonly2.txt", Bytes("blocked")),
              "write to disabled writable root rejected");
        Check(Text(ReadBytes(root_a / "Data" / "LowOnly2.txt")) == "l2",
              "disabled root file unchanged");
        bool deleted = false;
        Check(!vfs.Delete("Data/LowOnly2.txt", &deleted),
              "delete on disabled writable root rejected");
        Check(vfs.SetWritableRoot(root_a.generic_u8string(), true),
              "re-enable writable root");
        Check(vfs.Write("data/lowonly2.txt", Bytes("l2b")),
              "write works again after re-enabling");
        Check(!vfs.SetWritableRoot(root_over.generic_u8string(), true),
              "overlay root cannot be enabled");
    }

    // Lazy index invalidation exposes externally created mixed-case files.
    {
        artc::HostVfs::Stat st;
        Check(vfs.StatOf("Dir/other.TXT", &st) && st.exists,
              "force root_a index build via folded lookup");
        WriteText(root_a / "External" / "NewCase.TXT", "external");
        std::vector<uint8_t> ext;
        // On a case-insensitive volume the OS itself resolves the externally
        // created name regardless of the index, so only the index-dependent
        // case-sensitive filesystem can observe the stale window.
        if (!g_case_insensitive_fs) {
            Check(!vfs.Read("external/newcase.txt", ext),
                  "stale index does not see externally added folded file");
        }
        vfs.Invalidate();
        Check(vfs.Read("external/newcase.txt", ext, &got) &&
                  Text(ext) == "external" &&
                  got.actual == "External/NewCase.TXT",
              "Invalidate rebuilds the index and sees the external file");
    }

#if !defined(_WIN32)
    // Permission errors during the lazy scan are skipped without hiding other
    // resources (skipped when running as root, where permissions are advisory).
    if (::geteuid() != 0) {
        const fs::path locked_dir = root_a / "Locked";
        WriteText(locked_dir / "Secret.txt", "locked");
        std::error_code pec;
        fs::permissions(locked_dir, fs::perms::none,
                        fs::perm_options::replace, pec);
        if (!pec) {
            vfs.Invalidate();
            std::vector<uint8_t> locked_out;
            Check(vfs.Read("Dir/Other.txt", locked_out) &&
                      Text(locked_out) == "other",
                  "index scan skips unreadable directory and keeps siblings");
            Check(!vfs.Read("locked/secret.txt", locked_out),
                  "unreadable directory contents are not exposed");
            Check(!vfs.Read("Locked/Secret.txt", locked_out),
                  "unreadable exact path is not exposed");
            fs::permissions(locked_dir, fs::perms::owner_all,
                            fs::perm_options::replace, pec);
            Check(!pec, "restore locked directory permissions");
            vfs.Invalidate();
            Check(vfs.Read("locked/secret.txt", locked_out) &&
                      Text(locked_out) == "locked",
                  "readable directory is indexed after permissions return");
        }
    }
#endif

    // A VFS with only a read-only root rejects all mutations.
    {
        artc::HostVfs ro_vfs;
        Check(ro_vfs.AddRoot({"ro", root_ro.generic_u8string(), false, false}),
              "add read-only-only VFS root");
        std::vector<uint8_t> ro_out;
        Check(ro_vfs.Read("data/readonly.txt", ro_out) &&
                  Text(ro_out) == "ro",
              "read-only VFS reads");
        Check(!ro_vfs.Write("Data/ReadOnly.txt", Bytes("x")),
              "read-only VFS rejects overwrite");
        Check(!ro_vfs.Write("New.txt", Bytes("x")),
              "read-only VFS rejects new file");
        bool deleted = false;
        Check(!ro_vfs.Delete("Data/ReadOnly.txt", &deleted) && !deleted,
              "read-only VFS rejects delete");
        Check(!ro_vfs.Delete("Missing.txt", &deleted) && !deleted,
              "read-only VFS rejects delete of absent file");
        Check(Text(ReadBytes(root_ro / "Data" / "ReadOnly.txt")) == "ro",
              "read-only VFS left file unchanged");
    }

    if (symlinks) {
        std::error_code ec;
        fs::remove(root_a / "LinkDir", ec);
        fs::remove(root_a / "LinkFile.txt", ec);
    }
    std::error_code cleanup;
    fs::remove_all(base, cleanup);
}

// ---------------------------------------------------------------------------
void TestProviderCallbacks() {
    const fs::path base = UniqueTemp("vfs-provider");
    const fs::path root = base / "root";
    const fs::path game = root / "Game";
    const fs::path common = root / "Patches" / "common";
    fs::create_directories(game);
    fs::create_directories(common);

    const std::string game_path = game.generic_u8string();
    const std::string common_path = common.generic_u8string();
    const std::string pack_path = (game / "root.pfs").generic_u8string();
    WriteBytes(game / "root.pfs",
               BuildPack({PackFile("PackOnly.txt", "pack-only")}));

    struct MemEntry {
        std::string path;
        std::vector<uint8_t> data;
    };
    std::map<std::string, MemEntry> mem;
    auto fold = [](std::string s) {
        for (char &c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return s;
    };
    auto put = [&](const std::string &path, const std::string &data) {
        mem[fold(path)] = MemEntry{path, Bytes(data)};
    };

    put(game_path + "/ProviderOnly.txt", "provider-loose");
    put(game_path + "/ProviderDir/Range.bin", "0123456789abcdef");
    put(game_path + "/ProviderDir/Sub/Child.txt", "child");
    put(common_path + "/OverlayProvider.txt", "provider-overlay");
    put(common_path + "/Data/ProviderOverlay.txt", "provider-overlay-data");

    std::map<std::string, int> calls;
    artc::PackManager::FileProvider prov;
    prov.openRead = [&](const std::string &path) -> int {
        ++calls["openRead"];
#if defined(_WIN32)
        return path == pack_path ? 0 : -1;
#else
        if (path == pack_path) return ::open(path.c_str(), O_RDONLY);
        return -1;
#endif
    };
    prov.read = [&](const std::string &path, std::vector<uint8_t> &out) {
        ++calls["read"];
        const auto it = mem.find(fold(path));
        if (it == mem.end()) return false;
        out = it->second.data;
        return true;
    };
    prov.readRange = [&](const std::string &path, uint64_t offset, size_t size,
                         std::vector<uint8_t> &out) {
        ++calls["readRange"];
        const auto it = mem.find(fold(path));
        if (it == mem.end()) return false;
        out.clear();
        const auto &bytes = it->second.data;
        if (offset >= bytes.size() || size == 0) return true;
        const size_t begin = static_cast<size_t>(offset);
        const size_t end = std::min(bytes.size(), begin + size);
        out.assign(bytes.begin() + static_cast<std::ptrdiff_t>(begin),
                   bytes.begin() + static_cast<std::ptrdiff_t>(end));
        return true;
    };
    prov.stat = [&](const std::string &path, artc::HostVfs::Stat &st) {
        ++calls["stat"];
        const std::string key = fold(path);
        const auto it = mem.find(key);
        if (it != mem.end()) {
            st = artc::HostVfs::Stat{};
            st.exists = true;
            st.is_directory = false;
            st.size = it->second.data.size();
            st.mtime = 123456789;
            return true;
        }
        const std::string prefix = key + "/";
        for (const auto &kv : mem) {
            if (kv.first.compare(0, prefix.size(), prefix) == 0) {
                st = artc::HostVfs::Stat{};
                st.exists = true;
                st.is_directory = true;
                st.mtime = 0;
                return true;
            }
        }
        return false;
    };
    prov.list = [&](const std::string &path, std::vector<std::string> &names) {
        ++calls["list"];
        const std::string key = fold(path);
        const std::string prefix = key + "/";
        std::map<std::string, std::string> children;
        for (const auto &kv : mem) {
            if (kv.first.compare(0, prefix.size(), prefix) != 0) continue;
            const std::string &actual = kv.second.path;
            if (actual.size() <= prefix.size()) continue;
            const std::string rest = actual.substr(prefix.size());
            const size_t slash = rest.find('/');
            const std::string child =
                slash == std::string::npos ? rest : rest.substr(0, slash);
            if (child.empty()) continue;
            std::string child_fold = child;
            for (char &c : child_fold)
                if (c >= 'A' && c <= 'Z')
                    c = static_cast<char>(c - 'A' + 'a');
            children.emplace(child_fold, child);
        }
        if (children.empty()) return false;
        for (const auto &kv : children) names.push_back(kv.second);
        return true;
    };
    prov.write = [&](const std::string &path,
                     const std::vector<uint8_t> &data) {
        ++calls["write"];
        mem[fold(path)] = MemEntry{path, data};
        return true;
    };
    prov.deleteFile = [&](const std::string &path) {
        ++calls["delete"];
        const auto it = mem.find(fold(path));
        if (it != mem.end()) mem.erase(it);
        return true; // removed or already absent
    };

    artc::PackManager packs;
    const std::vector<artc::PackManager::Overlay> overlays = {
        {"common", common_path}};
    Check(packs.OpenChain(pack_path, {}, prov, overlays),
          "open chain through provider callbacks");
    Check(calls["openRead"] > 0, "openRead used for the pack container");

    std::vector<uint8_t> out;
    std::string org;
    Check(packs.ReadWithOrigin("packonly.TXT", out, &org) &&
              Text(out) == "pack-only" && org == "pfs:" + pack_path,
          "packed entry still served by the pack chain");
    Check(packs.ReadWithOrigin("ProviderOnly.txt", out, &org) &&
              Text(out) == "provider-loose" &&
              org == "loose:" + game_path + "/ProviderOnly.txt",
          "provider loose read and origin");
    Check(calls["read"] > 0, "read callback used");
    Check(packs.Exists("provideronly.txt"),
          "Exists uses provider read for old-style loose files");
    Check(packs.OriginOf("PROVIDERONLY.txt") ==
              "loose:" + game_path + "/PROVIDERONLY.txt",
          "OriginOf uses provider read path");
    Check(packs.ReadWithOrigin("OverlayProvider.txt", out, &org) &&
              Text(out) == "provider-overlay" &&
              org == "overlay:common",
          "provider callbacks also serve overlay layers");
    Check(packs.ReadWithOrigin("Data/ProviderOverlay.txt", out, &org) &&
              Text(out) == "provider-overlay-data" &&
              org == "overlay:common",
          "provider overlay nested read");

    {
        std::vector<uint8_t> part;
        const std::string range = "0123456789abcdef";
        Check(packs.ReadRange("ProviderDir\\Range.bin", 3, 5, part) &&
                  Text(part) == range.substr(3, 5),
              "provider readRange with normalized separators");
        Check(calls["readRange"] > 0, "readRange callback used");
        Check(packs.ReadRange("ProviderDir/Range.bin", 40, 5, part) &&
                  part.empty(),
              "provider readRange past EOF empty");
        artc::HostVfs::Stat st;
        Check(packs.Stat("ProviderDir/Range.bin", &st) && st.exists &&
                  !st.is_directory && st.size == 16 &&
                  st.mtime == 123456789,
              "provider stat size/mtime");
        Check(packs.Stat("ProviderDir", &st) && st.exists &&
                  st.is_directory && st.mtime == 0,
              "provider stat directory");
        Check(calls["stat"] > 0, "stat callback used");

        std::vector<std::string> names;
        Check(packs.List("ProviderDir", &names) &&
                  names == std::vector<std::string>(
                               {"Range.bin", "Sub"}),
              "provider list direct children sorted");
        Check(packs.List("ProviderDir/Sub", &names) &&
                  names == std::vector<std::string>({"Child.txt"}),
              "provider list nested directory");
        Check(packs.List("", &names) &&
                  names == std::vector<std::string>(
                               {"Data", "OverlayProvider.txt", "PackOnly.txt",
                                "ProviderDir", "ProviderOnly.txt"}),
              "provider list merged with pack and overlay layers");
        Check(calls["list"] > 0, "list callback used");
    }

    // Provider writes/deletes affect only the provider namespace.
    {
        const int writes_before = calls["write"];
        Check(packs.Write("Data/ProviderWritten.txt", Bytes("via-provider")),
              "write routed through provider.write");
        Check(calls["write"] == writes_before + 1, "provider write callback used");
        Check(!fs::exists(game / "Data" / "ProviderWritten.txt"),
              "provider write did not touch the filesystem root");
        Check(packs.ReadWithOrigin("Data/ProviderWritten.txt", out, &org) &&
                  Text(out) == "via-provider" &&
                  org == "loose:" + game_path + "/Data/ProviderWritten.txt",
              "provider-written file reads back");
        Check(packs.Exists("data/PROVIDERWRITTEN.txt"),
              "provider-written file Exists case-insensitively");
        artc::HostVfs::Stat st;
        Check(packs.Stat("Data/ProviderWritten.txt", &st) && st.exists &&
                  st.size == 12 && st.mtime == 123456789,
              "provider-written file Stat");

        Check(packs.Write("ProviderDir/NewFile.txt", Bytes("provider-new")),
              "write new provider directory entry");
        std::vector<std::string> names;
        Check(packs.List("ProviderDir", &names) &&
                  names == std::vector<std::string>(
                               {"NewFile.txt", "Range.bin", "Sub"}),
              "provider list sees newly written file sorted");
        Check(packs.List("", &names) &&
                  names == std::vector<std::string>(
                               {"Data", "OverlayProvider.txt", "PackOnly.txt",
                                "ProviderDir", "ProviderOnly.txt"}),
              "root listing sees provider-written Data directory");

        const int deletes_before = calls["delete"];
        bool deleted = false;
        Check(packs.Delete("ProviderDir/NewFile.txt", &deleted) && deleted &&
                  calls["delete"] > deletes_before,
              "delete routed through provider.deleteFile");
        Check(!packs.Exists("ProviderDir/NewFile.txt"),
              "provider-deleted file no longer exists");
        Check(!packs.Read("ProviderDir/NewFile.txt", out) && out.empty(),
              "provider-deleted file unreadable");
        deleted = true;
        Check(packs.Delete("ProviderDir/NewFile.txt", &deleted) && !deleted,
              "provider delete of absent file is idempotent");

        const int writes_before_reject = calls["write"];
        Check(!packs.Write("OverlayProvider.txt", Bytes("hacked")),
              "provider overlay write rejected");
        Check(!packs.Write("Data/ProviderOverlay.txt", Bytes("hacked")),
              "provider nested overlay write rejected");
        Check(mem[fold(common_path + "/OverlayProvider.txt")].data ==
                  Bytes("provider-overlay"),
              "provider overlay entry unchanged");
        Check(!packs.Write("PackOnly.txt", Bytes("hacked")),
              "pack write rejected even with provider write");
        Check(!packs.Write("../escape.txt", Bytes("x")),
              "provider traversal write rejected");
        Check(calls["write"] == writes_before_reject,
              "rejected writes did not invoke provider.write");
    }

    // Legacy FileProvider callbacks (old fields only) still open the chain and
    // serve read fallbacks.
    {
        const fs::path old_root = base / "legacy";
        const fs::path old_game = old_root / "Game";
        fs::create_directories(old_game);
        const std::string old_pack_path =
            (old_game / "root.pfs").generic_u8string();
        const std::string old_provider_path =
            (old_game / "ProviderRead.txt").generic_u8string();
        WriteBytes(old_game / "root.pfs",
                   BuildPack({PackFile("packed.txt", "P")}));
        WriteText(old_game / "Loose.txt", "L");

        auto open_old_pack = [&](const std::string &path) -> int {
#if defined(_WIN32)
            return path == old_pack_path ? 0 : -1;
#else
            if (path == old_pack_path) return ::open(path.c_str(), O_RDONLY);
            return -1;
#endif
        };
        artc::PackManager::FileProvider old_provider;
        old_provider.openRead = open_old_pack;
        old_provider.read = [&](const std::string &path,
                                std::vector<uint8_t> &data) {
            if (path == old_provider_path) {
                data = Bytes("provider-read");
                return true;
            }
            return false;
        };
        int old_list_calls = 0;
        old_provider.list = [&](const std::string &, std::vector<std::string> &) {
            ++old_list_calls;
            return false; // fall back to the filesystem listing
        };

        artc::PackManager old_packs;
        Check(old_packs.OpenChain(old_pack_path, {}, old_provider),
              "open chain with legacy openRead/list/read provider");
        Check(old_packs.Read("packed.txt", out) && Text(out) == "P",
              "legacy provider opens packed entries");
        Check(old_packs.ReadWithOrigin("ProviderRead.txt", out, &org) &&
                  Text(out) == "provider-read" &&
                  org == "loose:" + old_provider_path,
              "legacy provider read serves loose sidecar");
        Check(old_packs.Exists("ProviderRead.txt") &&
                  old_packs.OriginOf("ProviderRead.txt") ==
                      "loose:" + old_provider_path,
              "legacy provider loose Exists/OriginOf stay consistent");
        Check(old_packs.ReadWithOrigin("Loose.txt", out, &org) &&
                  Text(out) == "L" &&
                  org == "loose:" +
                             (old_game / "Loose.txt").generic_u8string(),
              "legacy provider read decline falls back to filesystem loose");
        Check(old_packs.Exists("Loose.txt"), "legacy provider filesystem loose Exists");
        {
            std::vector<std::string> names;
            Check(old_packs.List("", &names) &&
                      names == std::vector<std::string>(
                                   {"Loose.txt", "packed.txt"}),
                  "legacy provider List falls back to filesystem and hides pack files");
            Check(old_list_calls > 0,
                  "legacy list callback was consulted by PackManager List");
        }

        artc::PackManager::FileProvider open_only;
        open_only.openRead = open_old_pack;
        artc::PackManager opens;
        Check(opens.OpenChain(old_pack_path, {}, open_only),
              "open chain with openRead-only legacy provider");
        Check(opens.Read("packed.txt", out) && Text(out) == "P",
              "openRead-only provider opens packed entries");
        Check(opens.ReadWithOrigin("Loose.txt", out, &org) &&
                  Text(out) == "L" &&
                  org == "loose:" +
                             (old_game / "Loose.txt").generic_u8string(),
              "openRead-only provider falls back to filesystem loose read");
        Check(opens.Exists("Loose.txt") &&
                  opens.OriginOf("Loose.txt") ==
                      "loose:" +
                          (old_game / "Loose.txt").generic_u8string(),
              "openRead-only provider Exists/OriginOf match filesystem read");
    }

    std::error_code cleanup;
    fs::remove_all(base, cleanup);
}

// ---------------------------------------------------------------------------
void TestFindFont() {
    const fs::path base = UniqueTemp("vfs-font");
    const auto write_pack = [&](const fs::path &dir,
                                const std::vector<FileSpec> &files) {
        fs::create_directories(dir);
        WriteBytes(dir / "root.pfs", BuildPack(files));
    };

    // Pack fonts: uppercase extension and font/ directory are recognized.
    {
        const fs::path dir = base / "pack_upper";
        write_pack(dir, {PackFile("Fonts/PackFont.TTF", "f"),
                         PackFile("Fallback.TTF", "f2")});
        artc::PackManager packs;
        Check(packs.OpenChain((dir / "root.pfs").generic_u8string(), {}),
              "open uppercase pack font chain");
        Check(packs.FindFont() == "Fonts/PackFont.TTF",
              "FindFont finds uppercase-extension pack font under font/");
    }
    // Pack fallback font still outranks loose fonts.
    {
        const fs::path dir = base / "pack_fallback";
        write_pack(dir, {PackFile("Fallback.TTF", "f2"),
                         PackFile("Data/Plain.txt", "x")});
        WriteText(dir / "Fonts" / "LooseFont.OTF", "loose");
        artc::PackManager packs;
        Check(packs.OpenChain((dir / "root.pfs").generic_u8string(), {}),
              "open pack fallback font chain");
        Check(packs.FindFont() == "Fallback.TTF",
              "FindFont prefers pack fallback over loose font");
    }
    // Loose font is used when no overlay/pack font exists.
    {
        const fs::path dir = base / "loose_only";
        write_pack(dir, {PackFile("Data/Plain.txt", "x")});
        WriteText(dir / "Fonts" / "LooseFont.OTF", "loose");
        artc::PackManager packs;
        Check(packs.OpenChain((dir / "root.pfs").generic_u8string(), {}),
              "open loose-only font chain");
        Check(packs.FindFont() == "Fonts/LooseFont.OTF",
              "FindFont falls back to mixed-case loose font");
    }
    // Highest overlay containing any font wins; otherwise the font/ entry in
    // a lower overlay is found.
    {
        const fs::path dir = base / "overlay_order";
        const fs::path common = base / "overlay_order_common";
        const fs::path windows = base / "overlay_order_windows";
        write_pack(dir, {PackFile("Data/Plain.txt", "x")});
        fs::create_directories(common / "Fonts");
        fs::create_directories(windows / "Data");
        WriteText(common / "Fonts" / "Common.TTF", "c");
        WriteText(windows / "Data" / "Upper.OTF", "w");
        const std::vector<artc::PackManager::Overlay> both = {
            {"common", common.generic_u8string()},
            {"windows", windows.generic_u8string()}};
        artc::PackManager packs;
        Check(packs.OpenChain((dir / "root.pfs").generic_u8string(), {}, {},
                              both),
              "open overlay font chain");
        Check(packs.FindFont() == "Data/Upper.OTF",
              "FindFont highest overlay layer with any font wins");
        fs::remove(windows / "Data" / "Upper.OTF");
        artc::PackManager lower;
        Check(lower.OpenChain((dir / "root.pfs").generic_u8string(), {}, {},
                              both),
              "reopen overlay font chain");
        Check(lower.FindFont() == "Fonts/Common.TTF",
              "FindFont finds font in lower overlay when higher has none");
    }

    std::error_code cleanup;
    fs::remove_all(base, cleanup);
}

} // namespace

int main() {
    g_case_insensitive_fs = ProbeCaseInsensitiveFs();
    TestPathSafetyHelpers();
    TestLooseAndOverlayCaseFolding();
    TestHostVfsDirect();
    TestProviderCallbacks();
    TestFindFont();
    if (g_failures == 0) std::cout << "host_vfs_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
