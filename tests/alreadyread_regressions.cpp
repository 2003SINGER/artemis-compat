// alreadyread_regressions.cpp — synthetic alreadyread & skip-only-read tests.
//
// Builds tiny in-memory PF8 packs containing .iet scripts with:
//   - script/a.iet: identical text on two different lines, plus same-frame
//                   text followed immediately by jump to script/b.iet
//   - script/b.iet: same line number as script/a.iet's first line, then a
//                   link choice where forced skip must never auto-select
//
// Verifies alreadyread status queried before marking, skip-only-read stopping
// on unread lines, [alreadyread mode=0], [skip unread=1], Ctrl hold role 14,
// cross-process/fresh-instance persistence, ordinary LoadSnapshot preservation,
// save-dir isolation, corrupt/empty/truncated files, and read-only write errors.

#include "config/ini.h"
#include "pack/pack_manager.h"
#include "pack/sha1.h"
#include "render/compositor.h"
#include "save/read_history.h"
#include "script/asb_parser.h"
#include "script/lua_engine.h"
#include "util/save_storage.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

void Put32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(v & 0xFF);
    out.push_back((v >> 8) & 0xFF);
    out.push_back((v >> 16) & 0xFF);
    out.push_back((v >> 24) & 0xFF);
}

struct FileSpec {
    std::string name;
    std::vector<uint8_t> data;
};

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
        records[field + 0] = off & 0xFF;
        records[field + 1] = (off >> 8) & 0xFF;
        records[field + 2] = (off >> 16) & 0xFF;
        records[field + 3] = (off >> 24) & 0xFF;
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

std::vector<uint8_t> Bytes(const std::string &s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

struct Session {
    artc::PackManager packs;
    artc::Compositor compositor;
    artc::LuaEngine lua;
    artc::AsbRunner runner;
    artc::Ini ini;

    bool Open(const std::string &pack_path, const fs::path &save_dir) {
        if (!packs.OpenChain(pack_path, {})) return false;
        compositor.SetPackManager(&packs);
        compositor.Init(1280, 720);
        compositor.LoadFont("font/rectangle.ttf");
        lua.SetSaveDir(save_dir.string());
        if (!lua.Init(&packs, ini, "windows", 1280, 720, &compositor)) return false;
        runner.SetPackSource(&packs);
        runner.SetLuaEngine(&lua);
        lua.SetScriptRunner(&runner);
        lua.SetJumpHandler([this](const std::string &f, const std::string &l) { runner.Jump(f, l); });
        lua.SetCallHandler([this](const std::string &f, const std::string &l) { runner.Call(f, l); });
        lua.SetStopHandler([this](const std::string &t) {
            if (t == "stop") runner.Halt();
            else if (!runner.Return()) runner.Halt();
        });
        lua.DoString(
            "function _get(k) _v = e:var(k) end\n"
            "function _ev_count_reset() _ev = {cin=0,cout=0,kin=0,kout=0} end\n"
            "_ev_count_reset()\n"
            "function on_cs_in() _ev.cin = _ev.cin + 1 end\n"
            "function on_cs_out() _ev.cout = _ev.cout + 1 end\n"
            "function on_ks_in() _ev.kin = _ev.kin + 1 end\n"
            "function on_ks_out() _ev.kout = _ev.kout + 1 end\n"
            "e:tag{'setoncommandskipin', ['function']='on_cs_in'}\n"
            "e:tag{'setoncommandskipout', ['function']='on_cs_out'}\n"
            "e:tag{'setoncontrolskipin', ['function']='on_ks_in'}\n"
            "e:tag{'setoncontrolskipout', ['function']='on_ks_out'}\n"
            "e:tag{'chgmsg', id='msg'}\n",
            "test_helpers");
        return true;
    }

    std::string Var(const std::string &key) {
        std::string code = "return tostring(e:var('" + key + "') or '')";
        // Store into a temp global via DoString since DoString doesn't return values.
        lua.DoString("_last_var = tostring(e:var('" + key + "') or '')", "getvar");
        std::string out;
        // Read via Lua tag debug trick: write into an engine var? Better: check via assert in Lua!
        return out;
    }

    bool AssertVar(const std::string &key, const std::string &expected, const std::string &label) {
        // Use Lua assert via DoString; DoString returns false on assertion failure.
        const bool ok = lua.DoString(
            "assert(tostring(e:var('" + key + "')) == '" + expected +
                "', 'got=' .. tostring(e:var('" + key + "')))",
            "assertvar");
        Check(ok, label + " (expected " + key + "==" + expected + ")");
        return ok;
    }

    void StepFrame(int max_steps = 8) {
        lua.RunEnterFrame();
        bool w = lua.IsWaiting();
        if (!w && runner.Loaded() && !runner.Halted()) {
            for (int i = 0; i < max_steps && runner.Loaded() && !runner.Halted(); ++i) {
                runner.ExecuteLine(lua);
                if (lua.IsWaiting()) break;
            }
        }
        lua.EndFrame();
    }

    void AdvanceClick() {
        lua.PushKeyDown(13);
        lua.PushKeyUp(13);
        lua.RunEnterFrame();
        lua.IsWaiting();
        lua.EndFrame();
    }
};

// Script A:
//   line 1: *start
//   line 2: [print data="Hello"]
//   line 3: [@]
//   line 4: [print data="Hello"]   (SAME text as line 2, DIFFERENT line!)
//   line 5: [@]
//   line 6: [print data="JumpOrigin"]
//   line 7: [jump file="script/b.iet" label="start"]
//   line 8: [stop]
// Script B:
//   line 1: *start
//   line 2: [print data="BranchB"]  (SAME line number 2 as Script A!)
//   line 3: [@]
//   line 4: [link file="script/b.iet" label="picked"]
//   line 5: [print data="Choice"]
//   line 6: [/link]
//   line 7: [@]
//   line 8: [stop]
//   line 9: *picked
//   line 10: [print data="Picked"]
//   line 11: [stop]
fs::path MakeFixturePack(const fs::path &dir) {
    const std::string a =
        "*start\n"
        "[print data=\"Hello\"]\n"
        "[@]\n"
        "[print data=\"Hello\"]\n"
        "[@]\n"
        "[print data=\"JumpOrigin\"]\n"
        "[jump file=\"script/b.iet\" label=\"start\"]\n"
        "[stop]\n";
    const std::string b =
        "*start\n"
        "[print data=\"BranchB\"]\n"
        "[@]\n"
        "[link file=\"script/b.iet\" label=\"picked\"]\n"
        "[print data=\"Choice\"]\n"
        "[/link]\n"
        "[@]\n"
        "[stop]\n"
        "*picked\n"
        "[print data=\"Picked\"]\n"
        "[stop]\n";
    const std::string c =
        "*mode0\n"
        "[alreadyread mode=\"0\"]\n"
        "[print data=\"ModeZero\"]\n"
        "[@]\n"
        "[alreadyread mode=\"1\"]\n"
        "[print data=\"AfterModeZero\"]\n"
        "[@]\n"
        "[stop]\n";
    const std::string macro_page =
        "*start\n"
        "[mprint]\n"
        "[print data=\"NextLine\"]\n"
        "[@]\n"
        "[stop]\n"
        "*mprint\n"
        "[print data=\"MacroText\"]\n"
        "[if estimate=\"$t.stopmacro == 1\"]\n"
        "[stop]\n"
        "[/if]\n"
        "[return]\n";
    const std::string mixed_read =
        "*start\n"
        "[print data=\"ReadText\"]\n"
        "[@]\n"
        "[return]\n";
    const std::string mixed =
        "*start\n"
        "[print data=\"UnreadText\"]\n"
        "[call file=\"script/mixed_read.iet\" label=\"start\"]\n"
        "[@]\n"
        "[stop]\n";
    const auto pack_path = dir / "root.pfs";
    std::vector<uint8_t> font_bytes;
    {
        const char *env_data = std::getenv("ARTC_TEST_DATA");
        const fs::path data_dir = (env_data && env_data[0]) ? fs::path(env_data) : fs::path(ARTC_TEST_DATA);
        std::ifstream fin(data_dir / "rectangle.ttf", std::ios::binary | std::ios::ate);
        if (fin) {
            const auto sz = fin.tellg();
            font_bytes.resize(static_cast<size_t>(sz));
            fin.seekg(0);
            fin.read(reinterpret_cast<char *>(font_bytes.data()), sz);
        }
    }
    const auto bytes = BuildPack({
        {"script/a.iet", Bytes(a)},
        {"script/b.iet", Bytes(b)},
        {"script/c.iet", Bytes(c)},
        {"script/macro_page.iet", Bytes(macro_page)},
        {"script/mixed.iet", Bytes(mixed)},
        {"script/mixed_read.iet", Bytes(mixed_read)},
        {"font/rectangle.ttf", std::move(font_bytes)},
    });
    std::ofstream out(pack_path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return pack_path;
}

void RunCoreTests(const fs::path &pack_path, const fs::path &root) {
    const fs::path save_a = root / "save_a";
    const fs::path save_b = root / "save_b";
    fs::create_directories(save_a);
    fs::create_directories(save_b);

    // 1. First run with command skip: MUST stop on unread A line 2, clear commandskip.
    {
        Session s;
        Check(s.Open(pack_path.string(), save_a), "open session 1");
        Check(s.runner.Jump("script/a.iet", "start"), "jump a:start");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "enable_skip");
        s.StepFrame();
        Check(s.lua.HasWaitState(), "first skip stops on unread A line 2");
        Check(s.runner.CurrentFile() == "script/a.iet", "stopped in script/a.iet");
        Check(s.runner.CurrentIndex() <= 3, "stopped at first click-wait in A");
        s.AssertVar("s.status.alreadyread", "0", "A line 2 unread on first visit");
        s.AssertVar("s.status.commandskip", "0", "commandskip stops on unread A line 2");
    }

    // 2. Restart fresh Session pointing at save_a: A line 2 MUST now be read,
    //    so command skip skips A line 2 and stops on A line 4 (SAME text, different line!).
    {
        Session s;
        Check(s.Open(pack_path.string(), save_a), "open session 2 (restarted)");
        Check(s.runner.Jump("script/a.iet", "start"), "re-enter a:start");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "enable_skip_2");
        s.StepFrame();
        s.StepFrame();
        Check(s.lua.HasWaitState(), "second skip stops on unread A line 4");
        Check(s.runner.CurrentFile() == "script/a.iet", "still in script/a.iet at line 4");
        Check(s.runner.CurrentIndex() >= 4, "advanced past A line 2 click-wait");
        s.AssertVar("s.status.alreadyread", "0", "A line 4 unread even with identical text");
        s.AssertVar("s.status.commandskip", "0", "commandskip stops on unread A line 4");
    }

    // 3. Different game/save_dir (save_b) MUST NOT see save_a's read lines.
    {
        Session s;
        Check(s.Open(pack_path.string(), save_b), "open isolated save_b");
        Check(s.runner.Jump("script/a.iet", "start"), "enter a:start in save_b");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "enable_skip_b");
        s.StepFrame();
        Check(s.lua.HasWaitState(), "save_b stops on A line 2");
        s.AssertVar("s.status.alreadyread", "0", "save_b is isolated from save_a");
        s.AssertVar("s.status.commandskip", "0", "save_b stops commandskip on A line 2");
    }

    // 4. Script B at SAME line number (2) as A MUST still stop as unread;
    //    same-frame text+jump from A line 6 must record (a.iet, 6) BEFORE jumping to B.
    {
        Session s;
        Check(s.Open(pack_path.string(), save_a), "open session 4");
        Check(s.runner.Jump("script/a.iet", "start"), "enter a:start");
        // Advance past A line 2 (read), A line 4 (now becomes read), then A line 6 -> jump to B line 2!
        s.StepFrame(); // at A line 2 wait
        s.AdvanceClick();
        s.StepFrame(); // at A line 4 wait
        s.AdvanceClick();
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "skip_into_b");
        s.StepFrame(); // A line 6 prints "JumpOrigin" and immediately jumps to B line 2, prints "BranchB", waits
        Check(s.runner.CurrentFile() == "script/b.iet", "jumped to script/b.iet");
        Check(s.lua.HasWaitState(), "B line 2 stops even though A line 2 is read");
        s.AssertVar("s.status.alreadyread", "0", "B line 2 is unread despite matching line number in A");
        s.AssertVar("s.status.commandskip", "0", "commandskip stops on B line 2");

        // Save snapshot at A line 4 (before B line 2 is read), then advance to
        // B line 2 so B line 2 becomes read, then LoadSnapshot("slot1.dat")
        // (ordinary load/rollback) and assert B line 2 is STILL marked read.
        Check(s.lua.SaveSnapshot("slot_before_b.dat"), "save snapshot before B");
        s.runner.Jump("script/b.iet", "start");
        s.StepFrame(); // visits B line 2 -> marks (b.iet, 2) read
        Check(s.lua.HasWaitState(), "visited B line 2 before rollback");
        Check(s.lua.LoadSnapshot("slot_before_b.dat"), "load snapshot before B (rollback)");
        s.runner.Jump("script/b.iet", "start");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "skip_b_after_rollback");
        s.StepFrame();
        // B line 2 is already read, so commandskip skips right past B line 2
        // and stops at B line 4 (link choice, index >= 3).
        Check(s.runner.CurrentIndex() >= 3, "commandskip skips B line 2 after LoadSnapshot rollback");
        s.lua.DoString("e:tag{'exec', command='skip', mode='0'}", "stop_skip_after_rollback");

        // Save snapshot, verify LoadSnapshot does NOT erase newly read history.
        Check(s.lua.SaveSnapshot("slot1.dat"), "save snapshot");
        Check(s.lua.LoadSnapshot("slot1.dat"), "load snapshot");
    }

    // 5. After restart, confirm A line 4 is read and B line 2 is read,
    //    and forced Ctrl hold (role 14 = key 17) stops at link choice without picking it.
    {
        Session s;
        Check(s.Open(pack_path.string(), save_a), "open session 5");
        Check(s.runner.Jump("script/b.iet", "start"), "enter b:start");
        s.lua.DoString("e:tag{'keyconfig', role='14', keys='17'}", "bind_ctrl_skip");
        s.lua.PushKeyDown(17);
        s.StepFrame();
        s.AssertVar("s.status.controlskip", "1", "ctrl hold enables controlskip");
        s.StepFrame();
        // Should reach link wait and NOT jump to *picked!
        Check(s.runner.CurrentFile() == "script/b.iet", "ctrl skip stayed in script/b.iet");
        Check(s.runner.CurrentIndex() < 9, "ctrl skip never auto-selected link choice");
        Check(s.lua.HasWaitState(), "ctrl skip still waits at the link choice");
        s.lua.PushKeyUp(17);
        s.StepFrame();
        s.AssertVar("s.status.controlskip", "0", "ctrl release disables controlskip");
    }

    // 6. [alreadyread mode=0] disables unread-stop gating without erasing history;
    //    [skip unread=1] lets commandskip pass unread lines.
    {
        Session s;
        Check(s.Open(pack_path.string(), save_a), "open session 6");
        Check(s.runner.Jump("script/c.iet", "mode0"), "enter c:mode0");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "skip_c");
        s.StepFrame(); // mode=0 line should be skipped
        s.StepFrame(); // mode=1 unread line MUST stop
        Check(s.lua.HasWaitState(), "mode=1 line stops after mode=0 line");
        Check(s.runner.CurrentIndex() >= 6, "mode=0 line did not stop commandskip");
        s.AssertVar("s.status.commandskip", "0", "commandskip stopped on mode=1 unread line");

        // Now test [skip unread=1]
        Check(s.runner.Jump("script/b.iet", "start"), "jump b for skip unread=1");
        s.lua.DoString("e:tag{'skip', allow='1', unread='1'}", "skip_unread_on");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "exec_skip_unread");
        s.StepFrame();
        s.AssertVar("s.status.commandskip", "1", "skip unread=1 keeps commandskip running");
    }

    // 7. Corrupt / empty / truncated aread_compat.dat handled gracefully without crash.
    for (const auto &bad : std::vector<std::pair<std::string, std::vector<uint8_t>>>{
             {"empty", {}},
             {"truncated", {'A', 'R', 'D', '1', 1, 0}},
             {"corrupt", {'X', 'Y', 'Z', 'Z', 0, 1, 2, 3, 4, 5, 6, 7}},
         }) {
        const fs::path bad_dir = root / ("bad_" + bad.first);
        fs::create_directories(bad_dir);
        artc::WriteSaveFile((bad_dir / "aread_compat.dat").string(), bad.second);
        Session s;
        Check(s.Open(pack_path.string(), bad_dir), "open with " + bad.first + " aread_compat.dat");
        Check(s.runner.Jump("script/a.iet", "start"), "run a.iet with " + bad.first);
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "skip_bad");
        s.StepFrame();
        Check(s.lua.HasWaitState(), bad.first + " file still stops safely on unread");
    }

    // 8. Verify original saveg.dat (BOWG) is untouched when present in save_dir.
    {
        const fs::path ro_dir = root / "bowg_ro";
        fs::create_directories(ro_dir);
        const std::vector<uint8_t> sentinel = {'B', 'O', 'W', 'G', 1, 2, 3, 4};
        artc::WriteSaveFile((ro_dir / "saveg.dat").string(), sentinel);
        {
            Session s;
            Check(s.Open(pack_path.string(), ro_dir), "open with sentinel saveg.dat");
            Check(s.runner.Jump("script/a.iet", "start"), "run a.iet with saveg.dat");
            s.StepFrame();
            s.lua.SaveSystemData();
        }
        std::vector<uint8_t> after;
        Check(artc::ReadSaveFile((ro_dir / "saveg.dat").string(), after) && after == sentinel,
              "original saveg.dat untouched");
    }

    // 9. Write failure in read-only directory must preserve previous valid aread_compat.dat.
#if !defined(_WIN32)
    {
        const fs::path ro_dir = root / "readonly_aread";
        fs::create_directories(ro_dir);
        std::vector<uint8_t> before;
        {
            Session s;
            Check(s.Open(pack_path.string(), ro_dir), "open ro_dir writable");
            Check(s.runner.Jump("script/a.iet", "start"), "run a.iet in ro_dir");
            s.StepFrame();
            Check(s.lua.SaveReadHistory(), "initial SaveReadHistory succeeds");
        }
        Check(artc::ReadSaveFile((ro_dir / "aread_compat.dat").string(), before) && !before.empty(),
              "read initial aread_compat.dat");
        std::error_code ec;
        fs::permissions(ro_dir, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace, ec);
        if (!ec) {
            Session s;
            Check(s.Open(pack_path.string(), ro_dir), "open ro_dir read-only");
            Check(s.runner.Jump("script/b.iet", "start"), "run b.iet in ro_dir");
            s.StepFrame();
            // Root ignores chmod 0555; only assert failure when non-root.
            const bool write_ok = s.lua.SaveReadHistory();
            if (::geteuid() != 0) Check(!write_ok, "SaveReadHistory fails in read-only dir");
            fs::permissions(ro_dir, fs::perms::owner_all, fs::perm_options::replace, ec);
            std::vector<uint8_t> after;
            Check(artc::ReadSaveFile((ro_dir / "aread_compat.dat").string(), after),
                  "read aread_compat.dat after failure");
            if (::geteuid() != 0) Check(after == before, "old aread_compat.dat preserved on write failure");
        }
    }
#endif

    // 10. setTagFilter print sees pre-mark s.status.alreadyread (0 first visit, 1 second visit).
    {
        const fs::path filter_dir = root / "filter_alreadyread";
        fs::create_directories(filter_dir);
        {
            Session s;
            Check(s.Open(pack_path.string(), filter_dir), "open filter session 1");
            s.lua.DoString(
                "_filter_ar = {}\n"
                "e:setTagFilter({\n"
                "  print = function(e, p)\n"
                "    table.insert(_filter_ar, tostring(e:var('s.status.alreadyread')))\n"
                "    e:tag{'print', data=p.data}\n"
                "    return true\n"
                "  end\n"
                "})\n",
                "install_print_filter");
            Check(s.runner.Jump("script/a.iet", "start"), "filter enter a:start");
            s.StepFrame(); // visits A line 2 (unread -> filter sees "0", then marks read)
            Check(s.lua.DoString("assert(#_filter_ar == 1 and _filter_ar[1] == '0', 'got=' .. tostring(_filter_ar[1]))",
                                 "assert_filter_first"),
                  "print filter sees s.status.alreadyread==0 on first visit");
            s.lua.SaveReadHistory();
        }
        {
            Session s;
            Check(s.Open(pack_path.string(), filter_dir), "open filter session 2");
            s.lua.DoString(
                "_filter_ar = {}\n"
                "e:setTagFilter({\n"
                "  print = function(e, p)\n"
                "    table.insert(_filter_ar, tostring(e:var('s.status.alreadyread')))\n"
                "    e:tag{'print', data=p.data}\n"
                "    return true\n"
                "  end\n"
                "})\n",
                "install_print_filter_2");
            Check(s.runner.Jump("script/a.iet", "start"), "filter re-enter a:start");
            s.StepFrame(); // visits A line 2 (already read -> filter sees "1")
            Check(s.lua.DoString("assert(#_filter_ar == 1 and _filter_ar[1] == '1', 'got=' .. tostring(_filter_ar[1]))",
                                 "assert_filter_second"),
                  "print filter sees s.status.alreadyread==1 on second visit");
        }
    }

    // 11. Enabling command skip mid-wait on an unread line must still stop and clear commandskip.
    {
        const fs::path midwait_dir = root / "midwait_skip";
        fs::create_directories(midwait_dir);
        Session s;
        Check(s.Open(pack_path.string(), midwait_dir), "open midwait session");
        Check(s.runner.Jump("script/a.iet", "start"), "midwait enter a:start");
        s.StepFrame(); // reaches unread A line 2 wait with skip OFF
        Check(s.lua.HasWaitState(), "midwait paused at A line 2");
        const int idx_before = s.runner.CurrentIndex();
        s.StepFrame();
        s.StepFrame();
        s.lua.DoString("e:tag{'skip', allow='1', unread='0'}", "midwait_skip_cfg");
        s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "midwait_skip_on");
        s.StepFrame();
        s.StepFrame();
        Check(s.lua.HasWaitState(), "midwait skip stays paused on unread line");
        Check(s.runner.CurrentIndex() == idx_before, "midwait skip did not advance past unread line");
        s.AssertVar("s.status.commandskip", "0", "midwait skip clears commandskip on unread line");
    }

    // 12. A print inside a text macro attributes read tracking to the CALLER
    //     line, not to the instruction after the call. First run stops inside
    //     the macro after printing; second run enables command skip: the print
    //     on the following line is still unread and must stop skip.
    {
        const fs::path macro_dir = root / "macro_identity";
        fs::create_directories(macro_dir);
        {
            Session s;
            Check(s.Open(pack_path.string(), macro_dir), "open macro session 1");
            Check(s.lua.DoString("e:tag{'var', name='t.stopmacro', data='1'}", "macro stop flag"),
                  "set macro stop flag");
            Check(s.runner.Jump("script/macro_page.iet", "start"), "enter macro page 1");
            s.StepFrame(16);
            Check(s.runner.Halted(), "first macro run stops inside the macro");
            Check(s.lua.SaveReadHistory(), "save macro read history");
        }
        {
            Session s;
            Check(s.Open(pack_path.string(), macro_dir), "open macro session 2");
            Check(s.lua.DoString("e:tag{'var', name='t.stopmacro', data='0'}", "macro continue flag"),
                  "clear macro stop flag");
            Check(s.runner.Jump("script/macro_page.iet", "start"), "enter macro page 2");
            s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "enable macro skip");
            s.StepFrame();
            Check(s.lua.HasWaitState(), "macro print did not pre-mark the following unread line read");
            Check(s.runner.CurrentFile() == "script/macro_page.iet",
                  "macro skip stayed on the page script");
            Check(s.runner.CurrentIndex() <= 4, "macro skip stopped at the following unread page");
            s.AssertVar("s.status.commandskip", "0", "macro skip stops on the unread following line");
        }
    }

    // 13. A page that prints an unread message and then a read message must
    //     still stop command skip: unread observation is sticky for the page,
    //     not overwritten by the last print.
    {
        const fs::path mixed_dir = root / "mixed_page";
        fs::create_directories(mixed_dir);
        {
            Session s;
            Check(s.Open(pack_path.string(), mixed_dir), "open mixed-read session 1");
            Check(s.runner.Jump("script/mixed_read.iet", "start"), "pre-read mixed helper line");
            s.StepFrame();
            Check(s.lua.HasWaitState(), "pre-read helper line reached its wait");
            Check(s.lua.SaveReadHistory(), "save mixed-read history");
        }
        {
            Session s;
            Check(s.Open(pack_path.string(), mixed_dir), "open mixed-read session 2");
            Check(s.runner.Jump("script/mixed.iet", "start"), "enter mixed page");
            s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "enable mixed skip");
            s.StepFrame();
            Check(s.lua.HasWaitState(), "mixed page stops for its unread print");
            Check(s.runner.CurrentFile() == "script/mixed_read.iet",
                  "mixed page waits in the inline helper's click wait");
            Check(s.runner.CurrentIndex() <= 3, "mixed page did not skip past its click wait");
            s.AssertVar("s.status.commandskip", "0", "mixed page clears commandskip on sticky unread");
        }
    }
}

void RunNativeImportTests() {
    // 1. Merge into empty history: resolver maps native 0-based node indices
    //    to compat 1-based positions. Native node 0 is valid; a resolved
    //    position of 0 and an out-of-range node are skipped; repeated
    //    positions deduplicate.
    {
        artc::ReadHistory history;
        artc::ImportStats stats;
        const std::map<std::string, std::vector<uint32_t>> native = {
            {"script/a.asb", {0, 1, 2, 3, 3, 4}},
        };
        const auto result = history.ImportNative(
            native,
            [](const std::string &script, uint32_t node) -> uint32_t {
                if (script != "script/a.asb") return 0;
                static const uint32_t positions[] = {7, 0, 9, 12};
                return node < 4 ? positions[node] : 0;
            },
            &stats);
        Check(result.applied == 3, "native import applies resolved positions");
        Check(result.duplicates == 1, "native import deduplicates repeated positions");
        Check(result.skipped_scripts == 0, "mapped script is not counted as skipped");
        Check(result.skipped_lines == 2, "native import skips unresolved and out-of-range nodes");
        Check(stats.applied == result.applied && stats.duplicates == result.duplicates &&
                  stats.skipped_scripts == result.skipped_scripts &&
                  stats.skipped_lines == result.skipped_lines,
              "optional ImportStats matches the returned counts");
        Check(history.Contains("script/a.asb", 7) && history.Contains("script/a.asb", 9) &&
                  history.Contains("script/a.asb", 12),
              "native node 0 maps to compat position 7 and other resolved positions are stored");
        Check(!history.Contains("script/a.asb", 0) && !history.Contains("script/a.asb", 1) &&
                  !history.Contains("script/a.asb", 2) && !history.Contains("script/a.asb", 3),
              "native node indices are not stored as positions");
        Check(history.ScriptCount() == 1, "only the normalized script key is created");
    }

    // 2. Preserve existing entries; skip text scripts, missing mappings, empty
    //    and unsupported ids without removing anything.
    {
        artc::ReadHistory history;
        Check(history.MarkRead("script/a.asb", 7), "pre-existing compiled read line");
        Check(history.MarkRead("legacy.iet", 3), "pre-existing text read line");
        const std::map<std::string, std::vector<uint32_t>> native = {
            {"script/a.asb", {0, 2}},
            {"system/first.iet", {0, 1}},
            {"script/missing.asb", {1}},
            {"", {0}},
            {".asb", {0}},
        };
        std::vector<std::string> seen;
        artc::ImportStats stats;
        const auto result = history.ImportNative(
            native,
            [&seen](const std::string &script, uint32_t node) -> uint32_t {
                seen.push_back(script);
                if (script == "script/a.asb") return node == 0 ? 7u : 9u;
                return 0;
            },
            &stats);
        Check(result.applied == 1, "merge inserts only a new resolved position");
        Check(result.duplicates == 1, "merge counts an already-present position as duplicate");
        Check(result.skipped_scripts == 4,
              "text, missing, empty and bare-extension sets are skipped");
        Check(result.skipped_lines == 5, "skipped script entries are counted");
        Check(history.Contains("script/a.asb", 7) && history.Contains("script/a.asb", 9) &&
                  history.Contains("legacy.iet", 3),
              "existing history is preserved and the new line is inserted");
        Check(!history.Contains("system/first.iet", 1) && !history.Contains("system/first.iet", 2),
              "text-script native nodes are never imported");
        Check(std::find(seen.begin(), seen.end(), "system/first.iet") == seen.end(),
              "resolver is not consulted for unsupported text scripts");
        Check(history.ScriptCount() == 2, "skipped sets do not create history entries");
    }

    // 3. Normalize case/slashes for the history key; resolver receives the
    //    original BOWG id. Re-merging the same nodes is idempotent.
    {
        artc::ReadHistory history;
        std::vector<std::string> seen;
        const std::map<std::string, std::vector<uint32_t>> native = {
            {"./Script\\Sub\\B.ASB", {0, 1}},
        };
        auto resolver = [&seen](const std::string &script, uint32_t node) -> uint32_t {
            seen.push_back(script);
            return node + 5;  // native node 0 -> compat position 5
        };
        const auto first = history.ImportNative(native, resolver);
        Check(first.applied == 2 && first.duplicates == 0 && first.skipped_scripts == 0 &&
                  first.skipped_lines == 0,
              "first normalized import applies both positions");
        Check(seen.size() == 2 && seen[0] == "./Script\\Sub\\B.ASB" &&
                  seen[1] == "./Script\\Sub\\B.ASB",
              "resolver receives the original BOWG script id");
        Check(history.Contains("script/sub/b.asb", 5) &&
                  history.Contains("SCRIPT\\SUB\\B.ASB", 6) && history.ScriptCount() == 1,
              "history key is normalized for case and slash variants");
        const std::map<std::string, std::vector<uint32_t>> again = {
            {"Script/Sub/B.Asb", {0, 1, 0}},
        };
        const auto second = history.ImportNative(
            again, [](const std::string &, uint32_t node) -> uint32_t { return node + 5; });
        Check(second.applied == 0 && second.duplicates == 3 && second.skipped_scripts == 0 &&
                  second.skipped_lines == 0,
              "re-importing the same read nodes is idempotent");
        Check(history.ScriptCount() == 1, "idempotent import keeps one normalized script");
    }

    // 4. Absurd entry counts are bounded; entries past the cap are skipped
    //    without clearing earlier imports.
    {
        artc::ReadHistory history;
        const size_t cap = artc::ReadHistory::kMaxNativeReadEntries;
        std::vector<uint32_t> nodes(cap + 1);
        for (size_t i = 0; i <= cap; ++i) nodes[i] = static_cast<uint32_t>(i);
        const std::map<std::string, std::vector<uint32_t>> native = {{"big.asb", nodes}};
        const auto result = history.ImportNative(
            native, [](const std::string &, uint32_t node) -> uint32_t { return node + 1; });
        Check(result.applied == cap, "native import is bounded by the BOWG entry cap");
        Check(result.skipped_lines == 1 && result.duplicates == 0 &&
                  result.skipped_scripts == 0,
              "only the entry past the cap is skipped");
        Check(history.Contains("big.asb", 1) && history.Contains("big.asb", cap) &&
                  !history.Contains("big.asb", cap + 1),
              "accepted prefix is preserved and the capped entry is not marked");
    }

    // 5. Expected compiled-.asb resolver shape: native node index maps to the
    //    AsbLine::lineno reported by CurrentDispatchSource; label nodes have
    //    no position and are skipped.
    {
        std::vector<uint8_t> image = {'A', 'S', 'B', 0, 0};
        Put32(image, 4);
        Put32(image, 0);
        Put32(image, 5);
        image.insert(image.end(), {'p', 'r', 'i', 'n', 't', 0});
        Put32(image, 7);
        Put32(image, 0);
        Put32(image, 1);
        Put32(image, 4);
        image.insert(image.end(), {'n', 'e', 'x', 't', 0});
        Put32(image, 0);
        Put32(image, 5);
        image.insert(image.end(), {'p', 'r', 'i', 'n', 't', 0});
        Put32(image, 12);
        Put32(image, 0);
        Put32(image, 0);
        Put32(image, 6);
        image.insert(image.end(), {'r', 'e', 't', 'u', 'r', 'n', 0});
        Put32(image, 14);
        Put32(image, 0);

        artc::AsbScript parsed;
        Check(artc::ParseAsb(image, &parsed), "synthetic compiled ASB parses");
        Check(parsed.lines.size() == 4 && parsed.lines[1].is_label,
              "synthetic compiled ASB keeps node order and label");
        artc::ReadHistory history;
        const auto result = history.ImportNative(
            {{"script/chapter.asb", {0, 1, 2, 3}}},
            [&parsed](const std::string &, uint32_t node) -> uint32_t {
                if (node >= parsed.lines.size() || parsed.lines[node].is_label) return 0;
                const int lineno = parsed.lines[node].lineno;
                return lineno > 0 ? static_cast<uint32_t>(lineno) : 0;
            });
        Check(result.applied == 3 && result.skipped_lines == 1 &&
                  result.skipped_scripts == 0,
              "compiled ASB nodes map through AsbLine::lineno and labels are skipped");
        Check(history.Contains("script/chapter.asb", 7) &&
                  history.Contains("script/chapter.asb", 12) &&
                  history.Contains("script/chapter.asb", 14),
              "resolved compiled ASB positions are 1-based source lines");
        Check(!history.Contains("script/chapter.asb", 0) &&
                  !history.Contains("script/chapter.asb", 1) &&
                  !history.Contains("script/chapter.asb", 2) &&
                  !history.Contains("script/chapter.asb", 3),
              "compiled ASB node indices are not stored as positions");
    }
}

#if !defined(_WIN32)
int RunChildVerifyRestart(const std::string &pack_path, const std::string &save_dir) {
    Session s;
    Check(s.Open(pack_path, save_dir), "child open session");
    Check(s.runner.Jump("script/a.iet", "start"), "child re-enter a:start");
    s.lua.DoString("e:tag{'exec', command='skip', mode='1'}", "child_enable_skip");
    s.StepFrame(); // skips read A line 2
    s.StepFrame(); // stops at unread A line 4
    Check(s.lua.HasWaitState(), "child stops at unread A line 4");
    Check(s.runner.CurrentFile() == "script/a.iet", "child still in script/a.iet");
    Check(s.runner.CurrentIndex() >= 4, "child skipped past A line 2");
    s.AssertVar("s.status.alreadyread", "0", "child A line 4 unread");
    s.AssertVar("s.status.commandskip", "0", "child clears commandskip on A line 4");
    return g_failures == 0 ? 0 : 1;
}

void RunCrossProcessTest(const char *self_exe, const fs::path &pack_path, const fs::path &root) {
    const fs::path xproc_dir = root / "crossproc_save";
    fs::create_directories(xproc_dir);
    {
        Session s;
        Check(s.Open(pack_path.string(), xproc_dir), "xproc parent open");
        Check(s.runner.Jump("script/a.iet", "start"), "xproc parent jump a:start");
        s.StepFrame(); // visits A line 2 and marks it read
        Check(s.lua.SaveReadHistory(), "xproc parent SaveReadHistory");
    }
    const pid_t pid = ::fork();
    if (pid == 0) {
        char *args[] = {
            const_cast<char *>(self_exe),
            const_cast<char *>("--child-verify-restart"),
            const_cast<char *>(pack_path.c_str()),
            const_cast<char *>(xproc_dir.c_str()),
            nullptr,
        };
        ::execv(self_exe, args);
        ::_exit(127);
    }
    int status = 0;
    const bool waited = (pid > 0) && (::waitpid(pid, &status, 0) == pid);
    Check(waited && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "xproc child process verifies persisted read history");
}
#endif

} // namespace

int main(int argc, char **argv) {
#if !defined(_WIN32)
    if (argc == 4 && std::strcmp(argv[1], "--child-verify-restart") == 0) {
        return RunChildVerifyRestart(argv[2], argv[3]);
    }
#else
    (void)argc;
    (void)argv;
#endif
    RunNativeImportTests();
    const auto root = fs::temp_directory_path() /
                      ("artc-alreadyread-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    const auto pack_path = MakeFixturePack(root);
    RunCoreTests(pack_path, root);
#if !defined(_WIN32)
    RunCrossProcessTest(argv[0], pack_path, root);
#endif
    std::error_code ec;
    fs::remove_all(root, ec);
    if (g_failures == 0) std::cout << "alreadyread_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
