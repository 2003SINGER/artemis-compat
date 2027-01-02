// portable_regressions.cpp — synthetic tests for the portable engine layout.
//
// Uses only generated packs and text files. Covers:
//   * Game -> common -> platform -> device overlay ordering and origin
//   * explicit launcher-ordered patch_dirs and invalid layout rejection
//   * Unicode/space absolute paths independent of the current directory
//   * moving the whole portable root and reopening it
//   * Game/ staying byte-identical (read-only original resources)
//   * Save/ isolation and multiple simultaneous engine instances

#include "core/engine_context.h"
#include "pack/pack_manager.h"
#include "pack/portable_layout.h"
#include "pack/sha1.h"
#include "script/lua_engine.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
int failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

void Put32(std::vector<uint8_t> &out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((v >> (i * 8)) & 0xFF);
}
struct FileSpec { std::string name; std::string data; };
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
        for (int i = 0; i < 4; ++i) records[field + i] = (off >> (i * 8)) & 0xFF;
        data.insert(data.end(), f.data.begin(), f.data.end());
        record_pos += 4 + f.name.size() + 12;
    }
    std::vector<uint8_t> hashed;
    Put32(hashed, static_cast<uint32_t>(files.size()));
    hashed.insert(hashed.end(), records.begin(), records.end());
    std::vector<uint8_t> key(20);
    artc::Sha1(hashed.data(), hashed.size(), key.data());
    std::vector<uint8_t> out = {'p', 'f', '8'};
    Put32(out, index_size);
    Put32(out, static_cast<uint32_t>(files.size()));
    out.insert(out.end(), records.begin(), records.end());
    size_t offset = 0;
    for (const auto &f : files) {
        for (size_t i = 0; i < f.data.size(); ++i)
            data[offset + i] ^= key[i % key.size()];
        offset += f.data.size();
    }
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void WriteBytes(const fs::path &path, const std::string &data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::map<std::string, std::vector<uint8_t>> Snapshot(const fs::path &dir) {
    std::map<std::string, std::vector<uint8_t>> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::ifstream in(it->path(), std::ios::binary | std::ios::ate);
        if (!in) continue;
        const auto size = in.tellg();
        std::vector<uint8_t> bytes(static_cast<size_t>(size));
        in.seekg(0);
        if (size) in.read(reinterpret_cast<char *>(bytes.data()), size);
        out[fs::relative(it->path(), dir).generic_u8string()] = std::move(bytes);
    }
    return out;
}

struct CwdGuard {
    fs::path old;
    CwdGuard() : old(fs::current_path()) {}
    ~CwdGuard() { std::error_code ec; fs::current_path(old, ec); }
};

void MakePortableRoot(const fs::path &root, const std::string &label) {
    fs::create_directories(root / "Game");
    const auto pack_bytes = BuildPack({
        {"system.ini", "[WINDOWS]\nWIDTH=1920\nHEIGHT=1080\n"
                       "[ANDROID]\nWIDTH=1280\nHEIGHT=720\n"},
        {"system/first.iet", "[lua]\nportable_boot=1\n[/lua]\n[stop]\n"},
        {"data.txt", "game"},
        {"only_game.txt", "game-only"},
    });
    WriteBytes(root / "Game" / "root.pfs",
               std::string(reinterpret_cast<const char *>(pack_bytes.data()),
                           pack_bytes.size()));
    WriteBytes(root / "Patches" / "common" / "data.txt", "common");
    WriteBytes(root / "Patches" / "common" / "common_only.txt", "common");
    WriteBytes(root / "Patches" / "common" / "common_font.ttf", "synthetic");
    WriteBytes(root / "Patches" / "windows" / "data.txt", "windows");
    WriteBytes(root / "Patches" / "windows" / "win_only.txt", "windows");
    WriteBytes(root / "Patches" / "macos" / "data.txt", "macos");
    WriteBytes(root / "Patches" / "linux" / "data.txt", "linux");
    WriteBytes(root / "Patches" / "linux" / "linux_only.txt", "linux");
    WriteBytes(root / "Patches" / "linux" / "x55" / "data.txt", "x55");
    WriteBytes(root / "Patches" / "linux" / "x55" / "device_only.txt", "x55");
    WriteBytes(root / "Game" / "marker.txt", label);
}

std::string ReadOrigin(artc::PackManager &packs, const std::string &name,
                       const std::string &expected_data) {
    std::vector<uint8_t> out;
    std::string origin;
    Check(packs.ReadWithOrigin(name, out, &origin), "read " + name);
    Check(std::string(out.begin(), out.end()) == expected_data,
          name + " has expected winning content");
    return origin;
}

} // namespace

int main() {
    const auto base = fs::temp_directory_path() /
        ("artc-portable-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(base);
    const std::string unicode_part = std::string("\xE4\xB8\xAD\xE6\x96\x87") + " space";
    const fs::path root = base / ("portable " + unicode_part);
    const fs::path elsewhere = base / "elsewhere";
    fs::create_directories(elsewhere);
    MakePortableRoot(root, "one");
    const auto game_before = Snapshot(root / "Game");

    // 1. Conventional layers follow the launcher-selected platform/device.
    artc::PortableLayout windows_layout;
    std::string error;
    artc::PortableOptions windows_options;
    windows_options.root = root.generic_u8string();
    windows_options.platform = "windows";
    windows_options.device = "x55";
    Check(artc::PortableLayout::Discover(windows_options, &windows_layout, &error),
          "discover windows layout: " + error);
    Check(windows_layout.layers().size() == 3 &&
              windows_layout.layers()[0].label == "Game" &&
              windows_layout.layers()[1].label == "common" &&
              windows_layout.layers()[2].label == "windows",
          "windows effective layers are Game -> common -> windows");
    Check(windows_layout.saveDir() == (root / "Save").generic_u8string(),
          "default Save is <root>/Save");
    Check(windows_layout.gameDir() == (root / "Game").generic_u8string(),
          "default Game is <root>/Game");

    artc::PortableLayout linux_layout;
    artc::PortableOptions linux_options = windows_options;
    linux_options.platform = "linux";
    linux_options.device = "x55";
    Check(artc::PortableLayout::Discover(linux_options, &linux_layout, &error),
          "discover linux layout: " + error);
    Check(linux_layout.layers().size() == 4 &&
              linux_layout.layers()[1].label == "common" &&
              linux_layout.layers()[2].label == "linux" &&
              linux_layout.layers()[3].label == "linux/x55",
          "linux/x55 effective layers are Game -> common -> linux -> linux/x55");

    auto overlays_for = [](const artc::PortableLayout &layout) {
        std::vector<artc::PackManager::Overlay> out;
        for (const auto &layer : layout.overlayLayers())
            out.push_back({layer.label, layer.path});
        return out;
    };
    auto pack_path = [](const artc::PortableLayout &layout) {
        return (fs::u8path(layout.gameDir()) / "root.pfs").generic_u8string();
    };

    // 2. Overlay precedence, source reporting and Game fallback.
    artc::PackManager win_packs;
    Check(win_packs.OpenChain(pack_path(windows_layout), {}, {},
                              overlays_for(windows_layout)),
          "open windows overlay chain");
    Check(ReadOrigin(win_packs, "data.txt", "windows") == "overlay:windows",
          "windows layer overrides common/Game");
    Check(ReadOrigin(win_packs, "common_only.txt", "common") == "overlay:common",
          "common layer overrides Game");
    Check(ReadOrigin(win_packs, "only_game.txt", "game-only").rfind("pfs:", 0) == 0,
          "unoverridden resource falls back to the Game pack");
    Check(win_packs.OriginOf("only_game.txt").rfind("pfs:", 0) == 0,
          "OriginOf reports the PFS source");
    Check(win_packs.FindFont() == "common_font.ttf",
          "FindFont sees overlay font files");
    Check(win_packs.Exists("win_only.txt") && !win_packs.Exists("device_only.txt"),
          "windows layout does not expose linux/x55-only resources");
    std::vector<uint8_t> rejected;
    Check(!win_packs.Read("../Game/data.txt", rejected),
          "overlay traversal path is rejected");

    artc::PackManager lin_packs;
    Check(lin_packs.OpenChain(pack_path(linux_layout), {}, {},
                              overlays_for(linux_layout)),
          "open linux overlay chain");
    Check(ReadOrigin(lin_packs, "data.txt", "x55") == "overlay:linux/x55",
          "device layer has the highest priority");
    Check(ReadOrigin(lin_packs, "linux_only.txt", "linux") == "overlay:linux",
          "platform layer overrides common");
    Check(lin_packs.Exists("device_only.txt") && lin_packs.Exists("common_only.txt"),
          "linux/x55 layout exposes all lower layers");

    // 3. Explicit launcher-ordered patch_dirs and invalid layouts.
    artc::PortableLayout reverse_layout;
    artc::PortableOptions reverse_options;
    reverse_options.root = root.generic_u8string();
    reverse_options.platform = "linux";
    reverse_options.device = "x55";
    reverse_options.patch_dirs = {"Patches/linux", "Patches/common"};
    Check(artc::PortableLayout::Discover(reverse_options, &reverse_layout, &error),
          "discover explicit reverse patch order: " + error);
    artc::PackManager reverse_packs;
    Check(reverse_packs.OpenChain(pack_path(reverse_layout), {}, {},
                                  overlays_for(reverse_layout)),
          "open reverse patch chain");
    Check(ReadOrigin(reverse_packs, "data.txt", "common") == "overlay:common",
          "later explicit patch layer wins regardless of its name");
    Check(ReadOrigin(reverse_packs, "linux_only.txt", "linux") == "overlay:linux",
          "earlier explicit patch layer still supplies unique files");

    artc::PortableOptions bad_options = windows_options;
    bad_options.patch_dirs = {"Patches/missing"};
    artc::PortableLayout bad_layout;
    Check(!artc::PortableLayout::Discover(bad_options, &bad_layout, &error) &&
              !error.empty(),
          "missing explicit patch layer fails with a reason");
    bad_options = windows_options;
    bad_options.save_dir = (root / "Game" / "Save").generic_u8string();
    Check(!artc::PortableLayout::Discover(bad_options, &bad_layout, &error),
          "Save directory inside Game is rejected");
    bad_options = windows_options;
    bad_options.platform = "../windows";
    Check(!artc::PortableLayout::Discover(bad_options, &bad_layout, &error),
          "platform path traversal is rejected");

    // 4. CWD independence, Unicode/space paths, boot and save isolation.
    {
        CwdGuard cwd;
        std::error_code ec;
        fs::current_path(elsewhere, ec);
        artc::EngineContext ctx;
        Check(ctx.OpenPortable(windows_options, "windows"), "open portable engine");
        Check(ctx.portableLayout() &&
                  ctx.portableLayout()->root() == root.generic_u8string(),
              "EngineContext exposes the effective portable layout");
        Check(ctx.stageW() == 1920 && ctx.stageH() == 1080,
              "windows portable pack uses the desktop stage");
        Check(ReadOrigin(ctx.packs(), "data.txt", "windows") == "overlay:windows",
              "EngineContext pack manager uses the overlay chain");
        Check(ctx.Start(false) && ctx.BootFramework(), "portable headless boot");
        Check(ctx.lua().DoString("assert(portable_boot==1)", "portable boot lua"),
              "portable boot executed system/first.iet");
        Check(ctx.lua().DoString(
                  "e:tag{'var', name='g.portable_probe', data='ok'}", "portable var"),
              "set portable save probe variable");
        Check(ctx.lua().SaveSystemData(), "save system data into portable Save");
        Check(fs::is_regular_file(root / "Save" / "system.dat"),
              "system.dat is written inside <root>/Save");
        ctx.Shutdown();
    }
    const auto after_boot = Snapshot(root / "Game");
    Check(after_boot == game_before,
          "Game/ is byte-identical after boot and save (read-only original)");

    // 5. Move the whole portable root to another Unicode/space path, reopen.
    const fs::path moved = base /
        ("moved " + std::string("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E") + " dir");
    std::error_code ec;
    fs::rename(root, moved, ec);
    Check(!ec, "move portable root directory");
    artc::PortableOptions moved_options = linux_options;
    moved_options.root = moved.generic_u8string();
    artc::PortableLayout moved_linux_layout;
    Check(artc::PortableLayout::Discover(moved_options, &moved_linux_layout, &error),
          "discover moved linux layout: " + error);
    {
        CwdGuard cwd;
        fs::current_path(elsewhere, ec);
        artc::EngineContext moved_ctx;
        Check(moved_ctx.OpenPortable(moved_options, "windows"),
              "reopen moved portable root");
        Check(ReadOrigin(moved_ctx.packs(), "data.txt", "x55") == "overlay:linux/x55",
              "moved root keeps the same overlay priority");
        Check(fs::is_regular_file(moved / "Save" / "system.dat"),
              "Save/ moves with the portable root and keeps existing saves");
        Check(moved_ctx.Start(false) && moved_ctx.BootFramework(),
              "boot after moving the portable root");
        moved_ctx.Shutdown();
    }
    Check(Snapshot(moved / "Game") == game_before,
          "Game/ remains unchanged after moving and rebooting");

    // 6. Two independent portable instances: distinct resources/saves, shared
    //    process without cross-contamination.
    const fs::path root2 = base / "portable second";
    MakePortableRoot(root2, "two");
    fs::remove_all(root2 / "Patches" / "windows");
    WriteBytes(root2 / "Patches" / "common" / "data.txt", "common-two");
    WriteBytes(root2 / "Patches" / "common" / "only_game.txt", "overlay-two");
    artc::PortableOptions options2;
    options2.root = root2.generic_u8string();
    options2.platform = "windows";
    artc::EngineContext ctx1, ctx2;
    Check(ctx1.OpenPortable(moved_options, "windows"), "open first instance");
    Check(ctx2.OpenPortable(options2, "windows"), "open second instance");
    Check(ReadOrigin(ctx1.packs(), "data.txt", "x55") == "overlay:linux/x55",
          "first instance keeps its own overlay");
    Check(ReadOrigin(ctx2.packs(), "data.txt", "common-two") == "overlay:common",
          "second instance keeps its own overlay");
    Check(ReadOrigin(ctx2.packs(), "only_game.txt", "overlay-two") == "overlay:common",
          "second instance overlay overrides its own Game resource");
    Check(ctx1.saveDir() != ctx2.saveDir(), "instances use separate Save directories");
    Check(ctx1.Start(false) && ctx1.BootFramework(), "boot first instance");
    Check(ctx2.Start(false) && ctx2.BootFramework(), "boot second instance");
    Check(ctx1.lua().DoString("e:tag{'var', name='g.owner', data='one'}", "owner1") &&
              ctx2.lua().DoString("e:tag{'var', name='g.owner', data='two'}", "owner2"),
          "set per-instance variables");
    Check(ctx1.lua().DoString("assert(e:var('g.owner')=='one')", "check1") &&
              ctx2.lua().DoString("assert(e:var('g.owner')=='two')", "check2"),
          "simultaneous Lua instances keep separate variables");
    Check(ctx1.lua().SaveSystemData() && ctx2.lua().SaveSystemData(),
          "save both instances");
    Check(fs::is_regular_file(fs::u8path(ctx1.saveDir()) / "system.dat") &&
              fs::is_regular_file(fs::u8path(ctx2.saveDir()) / "system.dat"),
          "each instance writes only its own Save directory");
    ctx1.Shutdown();
    ctx2.Shutdown();

    // 7. Multi-instance PackManagers (no EngineContext) also stay isolated.
    artc::PackManager p1, p2;
    Check(p1.OpenChain(pack_path(moved_linux_layout), {}, {},
                       overlays_for(moved_linux_layout)),
          "open standalone pack manager 1");
    artc::PortableOptions opt2 = options2;
    artc::PortableLayout layout2;
    Check(artc::PortableLayout::Discover(opt2, &layout2, &error),
          "discover second portable layout: " + error);
    Check(p2.OpenChain(pack_path(layout2), {}, {}, overlays_for(layout2)),
          "open standalone pack manager 2");
    Check(ReadOrigin(p1, "data.txt", "x55") == "overlay:linux/x55" &&
              ReadOrigin(p2, "data.txt", "common-two") == "overlay:common",
          "standalone pack managers resolve independently");

    std::error_code cleanup;
    fs::remove_all(base, cleanup);
    if (failures == 0) std::cout << "portable_regressions: ok\n";
    return failures ? 1 : 0;
}
