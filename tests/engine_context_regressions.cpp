#include "core/engine_context.h"
#include "render/compositor.h"
#include "script/lua_engine.h"
#include "script/asb_parser.h"
#include "pack/pack_manager.h"
#include "pack/sha1.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
namespace fs = std::filesystem;
namespace {
int failures = 0;
int gc_completed = 0;
int RecordGc(lua_State *) { ++gc_completed; return 0; }
void Check(bool ok, const char *what) {
    if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; }
}
void Put32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(v & 0xFF);
    out.push_back((v >> 8) & 0xFF);
    out.push_back((v >> 16) & 0xFF);
    out.push_back((v >> 24) & 0xFF);
}

struct FileSpec { std::string name; std::string data; };
std::vector<uint8_t> BuildPack(const std::vector<FileSpec> &files) {
    std::vector<uint8_t> records;
    for (const auto &f : files) {
        Put32(records, (uint32_t)f.name.size());
        records.insert(records.end(), f.name.begin(), f.name.end());
        Put32(records, 0);
        Put32(records, 0);
        Put32(records, (uint32_t)f.data.size());
    }
    const uint32_t index_size = (uint32_t)records.size() + 4;
    const uint32_t data_start = 7 + index_size;
    std::vector<uint8_t> data;
    size_t record_pos = 0;
    for (const auto &f : files) {
        const uint32_t off = data_start + (uint32_t)data.size();
        const size_t field = record_pos + 4 + f.name.size() + 4;
        records[field + 0] = off & 0xFF;
        records[field + 1] = (off >> 8) & 0xFF;
        records[field + 2] = (off >> 16) & 0xFF;
        records[field + 3] = (off >> 24) & 0xFF;
        data.insert(data.end(), f.data.begin(), f.data.end());
        record_pos += 4 + f.name.size() + 12;
    }
    std::vector<uint8_t> hashed;
    Put32(hashed, (uint32_t)files.size());
    hashed.insert(hashed.end(), records.begin(), records.end());
    std::vector<uint8_t> key(20);
    artc::Sha1(hashed.data(), hashed.size(), key.data());
    size_t offset = 0;
    for (const auto &f : files) {
        for (size_t i = 0; i < f.data.size(); ++i)
            data[offset + i] ^= key[i % key.size()];
        offset += f.data.size();
    }
    std::vector<uint8_t> out;
    out.push_back('p'); out.push_back('f'); out.push_back('8');
    Put32(out, index_size);
    Put32(out, (uint32_t)files.size());
    out.insert(out.end(), records.begin(), records.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

}
int main() {
    const auto root = fs::temp_directory_path() / ("artc_context_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto a = root / "a", b = root / "b", saves = root / "private-saves";
    for (const auto &dir : {a, b, saves}) fs::create_directories(dir);
    auto write = [](const fs::path &dir, std::vector<FileSpec> files) {
        const auto bytes = BuildPack(files);
        std::ofstream out(dir / "root.pfs", std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    };
    write(a, {{"system.ini", "[ANDROID]\nWIDTH=640\nHEIGHT=480\n[WINDOWS]\nWIDTH=1920\nHEIGHT=1080\n"},
              {"system/first.iet", "[lua]\ncontext_marker=17\n[/lua]\n"}});
    write(b, {{"system/first.iet", "[lua]\ncontext_marker=23\n[/lua]\n"}});
    artc::EngineContext ctx;
    Check(!ctx.Start(false), "start before open is rejected");
    Check(!ctx.BootFramework(), "boot before start is rejected");
    Check(!ctx.Open((root / "missing.pfs").string(), "android"), "failed pack open");
    Check(!ctx.Opened(), "failed open leaves no pack");
    Check(ctx.Open(a.string(), "android"), "open default layout");
    Check(ctx.saveDir() == a.string(), "default saves next to pack");
    Check(ctx.stageW() == 640 && ctx.stageH() == 480, "read initial stage");
    // Android frame-loop regression: a surface change before the first
    // Start() releases stale compositor GL state. The compositor must exist
    // as soon as the pack chain is open and releasing it before Start() must
    // be a safe no-op (it owns no GL objects yet).
    Check(ctx.Opened() && !ctx.Started(), "open keeps the session unstarted");
    ctx.compositor().ReleaseGl();
    ctx.compositor().ReleaseGl();
    Check(ctx.Start(false) && ctx.BootFramework(), "boot initial session");
    Check(ctx.lua().SaveDir() == a.string(), "Lua receives default save directory");
    auto *audio = &ctx.audio();
    ctx.ResetSession();
    Check(ctx.Opened() && !ctx.Started(), "reset keeps packs and drops session");
    Check(ctx.Start(false) && ctx.BootFramework(), "boot reset session");
    Check(&ctx.audio() == audio, "audio remains owned by context across reset");
    artc::EngineContext::SetCurrent(&ctx);
    ctx.Shutdown();
    ctx.Shutdown();
    Check(!ctx.Opened() && !ctx.Started(), "shutdown is idempotent");
    Check(artc::EngineContext::Current() == nullptr, "shutdown removes registry entry");
    std::ofstream(a / "system.ini") << "[WINDOWS]\nWIDTH=960\nHEIGHT=540\n";
    Check(ctx.Open(a.string(), "windows") && ctx.stageW() == 1920 && ctx.stageH() == 1080,
          "Windows selects its own packed canvas by default");
    ctx.Shutdown();
    artc::PackManager::FileProvider local;
    local.loose_first = true;
    Check(ctx.Open(a.string(), "windows", {}, saves.string(), local) &&
          ctx.stageW() == 960 && ctx.stageH() == 540, "explicit sidecar priority");
    std::vector<uint8_t> content;
    Check(ctx.packs().Read("system/first.iet", content) && !content.empty(),
          "missing sidecar falls through to packed data");
    std::ofstream(a / "blank.txt");
    Check(ctx.packs().Read("blank.txt", content) && content.empty(), "empty local file");
    std::error_code link_error;
    fs::create_symlink(b / "root.pfs", a / "outside", link_error);
    if (!link_error)
        Check(!ctx.packs().Exists("outside") && !ctx.packs().Read("outside", content),
              "local override cannot escape through a symlink");
    ctx.Shutdown();
    fs::remove(a / "system.ini");
    Check(ctx.Open(b.string(), "ohos", {}, saves.string()), "reopen another game");
    Check(ctx.stageW() == 1280 && ctx.stageH() == 720, "new game does not inherit old ini");
    Check(ctx.Start(false) && ctx.BootFramework(), "boot with explicit save directory");
    Check(ctx.lua().SaveDir() == saves.string(), "Lua receives explicit save directory");
    Check(ctx.lua().SaveSystemData(), "write system data in selected directory");
    Check(fs::exists(saves / "system.dat"), "system data written outside game directory");
    Check(!fs::exists(b / "system.dat"), "explicit save path leaves game directory untouched");
    ctx.Shutdown();
    // An unguarded framework callback may abort that function, but must not
    // corrupt the VM stack or prevent later boot instructions from running.
    // This verifies the existing protected boundary; it does not invent a
    // catalog schema or claim incomplete game initialization is repaired.
    const auto faulty = root / "faulty-catalog";
    fs::create_directories(faulty);
    write(faulty, {{"system/first.iet", R"([lua]
        function boot_sysvo(e,p)
            assert(e:file('absent.csv'), 'synthetic missing system-voice catalog')
        end
    [/lua]
    [calllua function=boot_sysvo]
    [lua]
        after_sysvo_error=29
        assert(user_func_sysvo==nil and type(conf)=='table')
    [/lua]
    )"}});
    Check(ctx.Open(faulty.string(), "android") && ctx.Start(false), "initialize catalog error boot");
    Check(ctx.BootFramework(), "protected callback failure does not abort the boot interpreter");
    Check(ctx.lua().DoString("assert(after_sysvo_error==29)", "boot callback boundary"),
          "boot instructions after a callback failure still execute");
    ctx.Shutdown();
    const auto scheduled = root / "scheduled";
    fs::create_directories(scheduled);
    write(scheduled, {{"system/first.iet", R"(*top
[lua]
function first(e)
    e:tag{ "call", file="init.iet", label="init" }
end
function second(e)
    after_init = initialized and e:var("g.flag") == "1"
end
[/lua]
[calllua function=first]
[calllua function=second]
[stop]
)"}, {"init.iet", "*init\n[lua]\ninitialized=true\n[/lua]\n[return]\n"}});
    Check(ctx.Open(scheduled.string(), "windows") && ctx.Start(false), "open scheduled boot");
    ctx.lua().DefaultVariable("g.flag", "1");
    ctx.lua().DefaultVariable("g.flag", "0");
    Check(ctx.BootFramework(false, true), "start on first.iet top");
    for (int i = 0; i < 32 && !ctx.runner().Halted(); ++i)
        ctx.runner().ExecuteLine(ctx.lua());
    Check(ctx.lua().DoString("assert(after_init)", "scheduled startup"),
          "boot subroutine returns before next callback and preserves variables");
    ctx.Shutdown();
    // ResetSession retires the runner before lua_close executes __gc.
    // Finalizers may query the bridge but must not invoke retired flow hooks.
    const auto finalizer = root / "retired-runner-finalizer";
    fs::create_directories(finalizer);
    write(finalizer, {{"system/first.iet", "*top\n[stop]\n"},
                      {"story.iet", "*story\n[clickwait]\n[stop]\n"},
                      {"settings.iet", "*settings\n[stop]\n"}});
    const bool ready = ctx.Open(finalizer.string(), "android") &&
                       ctx.Start(false) && ctx.BootFramework();
    Check(ready, "boot synthetic finalizer session");
    if (ready) {
        int retired_hook_calls = 0;
        ctx.lua().SetJumpHandler([&](const std::string &, const std::string &) { ++retired_hook_calls; });
        ctx.lua().SetCallHandler([&](const std::string &, const std::string &) { ++retired_hook_calls; });
        ctx.lua().SetStopHandler([&](const std::string &) { ++retired_hook_calls; });
        lua_pushcfunction(ctx.lua().state(), RecordGc);
        lua_setglobal(ctx.lua().state(), "record_gc");
        Check(ctx.lua().DoString(R"(
            assert(#e:getScriptStack() > 0)
            session_gc=newproxy(true)
            getmetatable(session_gc).__gc=function()
                e:getScriptWaitReason()
                assert(#e:getScriptStack() == 0)
                e:tag{'jump',file='story.iet',label='story'}
                e:tag{'call',file='settings.iet',label='settings'}
                e:tag{'stop'}
                record_gc()
            end
        )", "session finalizer"), "retain finalizer until reset");
        ctx.ResetSession();
        Check(gc_completed == 1 && retired_hook_calls == 0 && !ctx.Started(),
              "Lua finalizer cannot invoke a retired runner's hooks");
        Check(ctx.Start(false) && ctx.BootFramework(), "session reboots after finalizer teardown");
    }
    ctx.Shutdown();
    // Unified boot ordering: system_initlua enqueues system-script calls and
    // starts an estag-style direct call. The estag chain must finish before
    // the queued calls, and all of them before the following system_starting
    // calllua resumes. This is the ART-01 boot shape without game data.
    const auto queuepack = root / "boot-queue";
    fs::create_directories(queuepack);
    write(queuepack, {
        {"system.ini", "[WINDOWS]\nWIDTH=1920\nHEIGHT=1080\n"
                       "[ANDROID]\nWIDTH=1280\nHEIGHT=720\n"},
        {"system/first.iet", R"BOOT([lua]
function system_initlua(engine)
    e = engine
end
function boot_ready(e)
    e:tag{"var", name="t.ready", data="1"}
end
function boot_cache(e, p)
    e:tag{"var", name="t."..p.what, data="1"}
end
function boot_init(e)
    e:enqueueTag{"call", file="system/ui.asb", label="last"}
    e:enqueueTag{"call", file="system/save.asb", label="last"}
    e:enqueueTag{"call", file="system/script.asb", label="last"}
    e:tag{"call", file="system/script.asb", label="estag03"}
end
function system_starting(e)
    assert(e:var("t.ready") == "1", "estag chain did not run first")
    assert(e:var("t.cache_ui") == "1", "queued ui cache call did not run")
    assert(e:var("t.cache_save") == "1", "queued save cache call did not run")
    assert(e:var("t.cache_script") == "1", "queued script cache call did not run")
    e:tag{"var", name="t.started", data="1"}
end
function boot_after(e)
    assert(e:var("t.started") == "1", "system_starting did not run")
    e:tag{"var", name="t.after", data="1"}
end
[/lua]
[calllua function="system_initlua"]
[calllua function="boot_init"]
[calllua function="system_starting"]
[calllua function="boot_after"]
[stop]
)BOOT"},
        {"system/ui.asb", "*last\n[calllua function=\"boot_cache\" what=\"cache_ui\"]\n[return]\n"},
        {"system/save.asb", "*last\n[calllua function=\"boot_cache\" what=\"cache_save\"]\n[return]\n"},
        {"system/script.asb", "*estag03\n[calllua function=\"boot_ready\"]\n[return]\n"
                              "*last\n[calllua function=\"boot_cache\" what=\"cache_script\"]\n[return]\n"},
    });
    Check(ctx.Open(queuepack.string(), "windows"), "open synthetic boot-queue pack");
    Check(ctx.stageW() == 1920 && ctx.stageH() == 1080,
          "windows section selects the desktop stage");
    const bool queued_boot = ctx.Start(false) && ctx.BootFramework();
    Check(queued_boot, "unified boot completes synthetic queue chain");
    if (queued_boot) {
        Check(ctx.lua().DoString(R"(
            assert(e:var("t.ready") == "1" and e:var("t.started") == "1" and
                   e:var("t.after") == "1" and e:var("t.cache_ui") == "1" and
                   e:var("t.cache_save") == "1" and e:var("t.cache_script") == "1")
            local utf8 = string.char(0xE3, 0x83, 0x86, 0xE3, 0x82, 0xB9, 0xE3, 0x83, 0x88)
            local sjis = e:convertEncoding{from="utf8", to="sjis", source=utf8}
            assert(sjis == string.char(0x83, 0x65, 0x83, 0x58, 0x83, 0x67))
            assert(e:convertEncoding{from="sjis", to="utf8", source=sjis} == utf8)
            assert(e:convertEncoding{from="", to="utf8", source=sjis} == utf8)
            assert(e:convertEncoding{from="utf8", to="bogus", source="abc"} == "abc")
            assert(e:var("g.never_set") == "0")
            assert(e:var("t.never_set") == "")
            assert(e:var("save.never_set") == "")
            e:tag{"var", name="s.llp64", data="0"}
            assert(e:var("s.llp64") == "1")
        )", "boot queue + encoding + var semantics"),
              "unified boot drains estag/queued calls before system_starting; "
              "convertEncoding and e:var bank defaults match native semantics");
    }
    ctx.Shutdown();
    {
        artc::EngineContext android_ctx;
        Check(android_ctx.Open(queuepack.string(), "android"),
              "open pack for android stage");
        Check(android_ctx.stageW() == 1280 && android_ctx.stageH() == 720,
              "android section selects the mobile stage");
        android_ctx.Shutdown();
    }
    fs::remove_all(root);
    return failures ? 1 : 0;
}
