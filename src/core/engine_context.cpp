// engine_context.cpp — see engine_context.h.
#include "core/engine_context.h"

#include "audio/audio.h"
#include "audio/audio_channels.h"
#include "log/logger.h"
#include "pack/pack_manager.h"
#include "render/compositor.h"
#include "script/asb_parser.h"
#include "script/lua_engine.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace fs = std::filesystem;

namespace artc {
namespace {

std::string ToLower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower((unsigned char)c));
    return s;
}

bool EndsWith(const std::string &s, const std::string &suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// See EngineContext::Current — registry only (hosts publish their instance).
EngineContext *g_current_ctx = nullptr;

} // namespace

EngineContext::EngineContext() = default;
EngineContext::~EngineContext() { Shutdown(); }

// A directory holding root.pfs (and its patch chain), or a direct .pfs path.
// root.pfs sorts first, matching every host's historical resolution.
std::string EngineContext::ResolvePack(const std::string &data_dir,
                                       const PackManager::FileProvider *provider) const {
    std::vector<std::string> packs;
    // A direct `.pfs` path is already the chain base.  This check must happen
    // before provider directory enumeration because a DocumentsProvider
    // cannot list a file URI as a directory.
    if (EndsWith(ToLower(data_dir), ".pfs")) {
        return data_dir;
    } else if (provider && provider->list) {
        std::vector<std::string> names;
        if (!provider->list(data_dir, names)) return {};
        for (const auto &name : names) {
            if (EndsWith(ToLower(name), ".pfs")) packs.push_back(data_dir + "/" + name);
        }
    } else {
        const fs::path dir = fs::u8path(data_dir);
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return data_dir;
        for (const auto &e : fs::directory_iterator(dir, ec)) {
            if (e.is_regular_file(ec) &&
                EndsWith(ToLower(e.path().filename().generic_u8string()), ".pfs"))
                packs.push_back(e.path().generic_u8string());
        }
    }
    if (packs.empty()) return {};
    std::sort(packs.begin(), packs.end(), [](const std::string &a, const std::string &b) {
        const bool ra = EndsWith(ToLower(a), "/root.pfs");
        const bool rb = EndsWith(ToLower(b), "/root.pfs");
        if (ra != rb) return ra;
        return a < b;
    });
    return packs.front();
}

int EngineContext::StageInt(const char *key, int fallback) const {
    // Stage geometry follows the host OS section so a desktop pack keeps its
    // native design resolution (assets and script coordinates are authored
    // for it). Packs without the requested section still fall back to the
    // other platform's values that every host used to get unconditionally.
    const char *preferred = (os_id_ == "windows") ? "WINDOWS" : "ANDROID";
    const char *secondary = (os_id_ == "windows") ? "ANDROID" : "WINDOWS";
    int v = ini_.GetInt(preferred, key, 0);
    if (v <= 0) v = ini_.GetInt(secondary, key, 0);
    return v > 0 ? v : fallback;
}

bool EngineContext::Open(const std::string &data_dir, const std::string &os_id,
                         const std::vector<uint8_t> &explicit_key) {
    return Open(data_dir, os_id, explicit_key, {});
}

bool EngineContext::Open(const std::string &data_dir, const std::string &os_id,
                         const std::vector<uint8_t> &explicit_key,
                         const std::string &save_dir) {
    return Open(data_dir, os_id, explicit_key, save_dir, {});
}

bool EngineContext::Open(const std::string &data_dir, const std::string &os_id,
                         const std::vector<uint8_t> &explicit_key,
                         const std::string &save_dir,
                         const PackManager::FileProvider &provider) {
    return Open(data_dir, os_id, explicit_key, save_dir, provider, {});
}

bool EngineContext::Open(const std::string &data_dir, const std::string &os_id,
                         const std::vector<uint8_t> &explicit_key,
                         const std::string &save_dir,
                         const PackManager::FileProvider &provider,
                         const std::vector<PackManager::Overlay> &overlays) {
    os_id_ = os_id;
    if (packs_) return true;  // keep the current chain until Shutdown()
    const std::string pack = ResolvePack(data_dir, provider.list ? &provider : nullptr);
    if (pack.empty()) {
        Log(kLogError, "engine: no .pfs pack at " + data_dir);
        return false;
    }
    save_dir_ = save_dir.empty()
                    ? fs::u8path(pack).parent_path().generic_u8string()
                    : save_dir;
    packs_ = std::make_unique<PackManager>();
    if (!packs_->OpenChain(pack, explicit_key, provider, overlays)) {
        Log(kLogError, "engine: cannot open pack chain: " + pack);
        Shutdown();
        return false;
    }
    // The compositor object belongs to the opened graph; its GL allocation
    // is deferred to Start(true). Window detach/reattach retains this object
    // and the live session; only explicit reset or shutdown releases it.
    if (!compositor_) {
        compositor_ = std::make_unique<Compositor>();
        compositor_->SetPackManager(packs_.get());
    }
    std::vector<uint8_t> ini_bytes;
    if (packs_->Read("system.ini", ini_bytes))
        ini_.Parse(std::string(ini_bytes.begin(), ini_bytes.end()));
    audio_ = std::make_unique<Audio>();
    audio_->Init(packs_.get());
    sounds_ = std::make_unique<AudioChannels>(*audio_);
    stage_w_ = std::max(1, StageInt("WIDTH", 1280));
    stage_h_ = std::max(1, StageInt("HEIGHT", 720));
    Log(kLogInfo, "engine: pack=" + pack + " os=" + os_id_ + " stage=" +
                      std::to_string(stage_w_) + "x" + std::to_string(stage_h_));
    Log(kLogInfo, "engine: save dir=" + save_dir_);
    for (size_t i = 0; i < overlays.size(); ++i)
        Log(kLogInfo, "engine: overlay[" + std::to_string(i) + "]=" +
                          overlays[i].label + " path=" + overlays[i].root);
    return true;
}

bool EngineContext::OpenPortable(const PortableOptions &options,
                                 const std::string &os_id,
                                 const std::vector<uint8_t> &explicit_key) {
    if (packs_) {
        Log(kLogError, "portable: EngineContext is already open; Shutdown first");
        return false;
    }
    PortableLayout layout;
    std::string error;
    if (!PortableLayout::Discover(options, &layout, &error)) {
        Log(kLogError, "portable: " + error);
        return false;
    }
    layout.LogSummary();
    std::vector<PackManager::Overlay> overlays;
    overlays.reserve(layout.overlayLayers().size());
    for (const auto &layer : layout.overlayLayers())
        overlays.push_back({layer.label, layer.path});
    if (!Open(layout.gameDir(), os_id, explicit_key, layout.saveDir(), {}, overlays))
        return false;
    portable_layout_ = std::make_unique<PortableLayout>(std::move(layout));
    return true;
}

bool EngineContext::Start(bool with_compositor) {
    if (!packs_) {
        Log(kLogError, "engine: Start() before Open()");
        return false;
    }
    if (with_compositor) {
        if (!compositor_) {
            compositor_ = std::make_unique<Compositor>();
            compositor_->SetPackManager(packs_.get());
        }
        compositor_->ReleaseGl();  // previous context (if any) is gone
        compositor_->Init(stage_w_, stage_h_);
    }

    lua_ = std::make_unique<LuaEngine>();
    lua_->SetSaveDir(save_dir_);
    if (!lua_->Init(packs_.get(), ini_, os_id_, stage_w_, stage_h_,
                    compositor_.get(), audio_.get(), sounds_.get())) {
        Log(kLogError, "engine: lua init failed");
        lua_.reset();
        return false;
    }
    return true;
}

bool EngineContext::BootFramework(bool drain_boot_queue, bool scheduled_boot) {
    if (!lua_) {
        Log(kLogError, "engine: BootFramework() before Start()");
        return false;
    }
    (void)drain_boot_queue;
    (void)scheduled_boot;
    runner_ = std::make_unique<AsbRunner>();
    runner_->SetPackSource(packs_.get());
    runner_->SetLuaEngine(lua_.get());
    // Install the control-flow hooks before any boot Lua or queued tag runs.
    // The original interpreter executes first.iet in the same engine as ASB
    // scripts and drains e:tag/e:enqueueTag at every command boundary; the
    // old separate linear IetRunner could not preserve queued call/return
    // ordering (art frameworks enqueue system script calls and estag chains
    // from system_initlua and expect them to finish before system_starting).
    lua_->SetScriptRunner(runner_.get());
    AsbRunner *r = runner_.get();
    lua_->SetJumpHandler([r](const std::string &file, const std::string &label) {
        r->Jump(file, label);
    });
    lua_->SetCallHandler([r](const std::string &file, const std::string &label) {
        r->Call(file, label);
    });
    lua_->SetStopHandler([r](const std::string &tag) {
        // [stop] halts the script until an explicit jump/call re-enters it;
        // [return] pops the call frame.
        if (tag == "stop") {
            r->Halt();
            return;
        }
        if (!r->Return()) r->Halt();
    });

    if (!runner_->LoadBootAnchor("system/first.iet")) {
        Log(kLogError, "engine: system/first.iet missing; boot aborted");
        return false;
    }
    // Execute first.iet from the beginning (pre-*top setup included), exactly
    // like the linear boot interpreter did, but through the unified runner so
    // queued calls/jumps and estag chains are honored at command boundaries.
    // Stop at the first wait so the host frame loop can pace the rest.
    runner_->JumpTo("");
    constexpr int kMaxBootSteps = 1000000;
    int boot_steps = 0;
    while (runner_->Loaded() && !runner_->Halted() && !lua_->IsWaiting()) {
        runner_->ExecuteLine(*lua_);
        runner_->DrainQueuedTags(*lua_);
        if (++boot_steps > kMaxBootSteps) {
            Log(kLogError, "engine: boot step limit reached; pausing boot");
            break;
        }
    }
    Log(kLogInfo, "engine: boot sequence finished");
    return true;
}

bool EngineContext::Boot(const std::string &data_dir, const std::string &os_id,
                         const std::vector<uint8_t> &explicit_key) {
    return Open(data_dir, os_id, explicit_key) && Start() && BootFramework();
}

void EngineContext::ResetSession() {
    runner_.reset();
    lua_.reset();
}

void EngineContext::Shutdown() {
    if (Current() == this) SetCurrent(nullptr);
    ResetSession();
    portable_layout_.reset();
    if (compositor_) {
        compositor_->Shutdown();
        compositor_.reset();
    }
    sounds_.reset();
    if (audio_) {
        audio_->Shutdown();
        audio_.reset();
    }
    packs_.reset();
    ini_ = Ini{};
    save_dir_.clear();
    os_id_ = "windows";
    stage_w_ = 1280;
    stage_h_ = 720;
}

// Registry only (not ownership): hosts that boot an engine publish it here so
// JNI shims can reach it. Cleared by Shutdown().
EngineContext *EngineContext::Current() { return g_current_ctx; }

void EngineContext::SetCurrent(EngineContext *ctx) { g_current_ctx = ctx; }

} // namespace artc
