// lua_tags_nav.cpp — script-flow control and system save.
//
// jump/call/stop/return drive the native runner through the host hooks;
// reset/exit terminate the flow; wait/wt gate the runner on time, input,
// animation or a specific voice; save/load/takess/savess persist and
// restore the engine state.
#include "script/lua_engine.h"
#include "render/compositor.h"
#include "render/video_player.h"
#include "audio/audio_channels.h"
#include "util/save_storage.h"
#include "log/logger.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace artc {

bool LuaEngine::TagVideo(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const bool fullscreen=m["id"].empty();
    const std::string id=fullscreen ? "2147483647.artc_movie" : m["id"];
    if(m["file"].empty()) { videos_.erase(id); return true; }
    auto bytes=std::make_shared<std::vector<uint8_t>>();
    const std::string file=ResolvePackPath(m["file"]);
    if(!packs_ || !packs_->Read(file,*bytes)) {
        Log(kLogError,"video: file not found: "+file); return true;
    }
    videos_.erase(id);
    auto player=std::make_unique<VideoPlayer>(*compositor_,*audio_);
    const auto volume=vars_.find("s.videovol");
    const int gain=volume==vars_.end() ? 1000 : std::atoi(volume->second.c_str());
    if(!player->Start(bytes,id,m["loop"]=="1",fullscreen,gain,NowMs())) {
        Log(kLogError,"video: decoder failed: "+file); return true;
    }
    videos_[id]=std::move(player);
    if(fullscreen) {
        video_wait_=id; video_skip_=std::atoi(m["skip"].c_str());
        SetWaiting(true);
    }
    Log(kLogInfo,"video: playing "+file+(fullscreen ? " fullscreen" : " layer="+id));
    return true;
}

// Official wait semantics (spec/tag/script/wait.md): suspend the script
// until a user input (input=1/2) and/or the time (ms) elapses. `scenario`
// and trans_flag wait for active animation. The story page's separate click
// barrier is established by the `@` tag.
bool LuaEngine::TagWait(const std::string &tag, TagAttrs &m) {
    const std::string sc = m["scenario"];
    const bool after_trans = transition_wait_;
    if (!sc.empty() || after_trans) {
        // KrKr2-Next: tweens/transitions now run for real — hold the
        // runner for their remaining time (a tap still skips it).
        transition_wait_ = false;
        // A wait that follows [trans] is the kernel's wt: it holds the
        // script for the TRANSITION's remaining time, not for every
        // pending tween. Slow decorative tweens started under the trans
        // (e.g. a 150s background pan at a route intro) are meant to keep
        // running beneath the dialogue — waiting on max pending animation
        // serialized the whole intro behind the pan and locked input.
        double pending = 0;
        if (compositor_) {
            if (after_trans)
                pending = compositor_->TransitionRemainingMs(NowMs());
            else
                pending = std::max(
                    compositor_->PendingBlockingAnimationMs(NowMs()),
                    compositor_->PendingTextMs(NowMs()));
        }
        if (pending > 1) {
            // The script's [trans input=] policy, not [wait input=], decides
            // whether a transition can be skipped by input/skip mode.
            const bool skipping = control_skip_ || command_skip_;
            const bool accept = transition_input_ == 1 ||
                                (transition_input_ == 2 && skipping);
            transition_waiting_ = true;
            SetTimedWait(static_cast<int>(std::min(pending, 2147483647.0)), accept);
        } else {
            transition_waiting_ = false;
        }
        return true;
    }
    int time = 0;
    const auto it = m.find("time");
    if (it != m.end()) time = std::atoi(it->second.c_str());
    const auto i0 = m.find("0");
    if (time == 0 && i0 != m.end()) time = std::atoi(i0->second.c_str());
    const std::string in = m["input"];
    // KrKr2-Next: se=N waits for that voice to end (input may still skip).
    const std::string se = m["se"];
    if (!se.empty()) {
        if (sounds_ && sounds_->IsPlaying(se)) {
            wait_se_key_ = se;
            se_wait_ = true;
            SetWaiting(true);
            wait_accept_input_ = in == "1" || in == "2";
            if (time > 0) SetTimedWait(time, wait_accept_input_);
        } else if (time > 0) {
            SetTimedWait(time);
        }
        return true;
    }
    if (time > 0) {
        SetTimedWait(time, in == "1" || in == "2");
    } else {
        // `input` permits skipping an existing wait; it does not create
        // a click barrier. Framework wt() emits {wait,input=1}, sometimes
        // twice after a transition. The second must complete immediately
        // when there is no animation left. `@` establishes a click wait.
        const double pending = compositor_
            ? compositor_->PendingBlockingAnimationMs(NowMs()) : 0;
        if (pending > 1) SetTimedWait(static_cast<int>(std::min(pending, 2147483647.0)), in == "1" || in == "2");
    }
    return true;
}

// A [stop]/[return] arriving as a tag (e.g. estag_call's final stop) halts
// the native runner through the host hook. The tag name ("stop" or
// "return") is passed so the host can distinguish the real engine's
// "stop → 停机等待 eqtag 排水" (pause, don't pop while a wait is queued)
// from a [return] (always pops the frame).
bool LuaEngine::TagStopReturn(const std::string &tag, TagAttrs &m) {
    if (!stop_handler_) return false;
    if (tag == "stop" && auto_stop_stop_) SetAutoMode(false);
    stop_handler_(tag);
    return true;
}

// estag chains are driven by `call system/script.asb label=estagNN` tags
// (estag("...") → e:tag{"call", ...}); nesting chains use the runner
// call-stack (estag_call chains start inside each other — e.g. uitrans
// starts its own mid-way).
bool LuaEngine::TagJump(const std::string &tag, TagAttrs &m) {
    if (!jump_handler_ || m["file"].empty()) return false;
    jump_handler_(ResolvePackPath(m["file"]), m["label"]);
    return true;
}

bool LuaEngine::TagCall(const std::string &tag, TagAttrs &m) {
    if (!call_handler_ || m["file"].empty()) return false;
    call_handler_(ResolvePackPath(m["file"]), m["label"]);
    return true;
}

// reset = engine reboot (official spec: 重启引擎). The language-selection
// flow ends with estag{uitrans, syssave, reset}: after the player picks a
// language the engine restarts so the boot chain re-runs with the new
// config. syssave() only *queues* the [save] tag (eqtag) — a reboot would
// drop that queue, so flush the variable bank to disk first.
bool LuaEngine::TagReset(const std::string &tag, TagAttrs &m) {
    SaveSystemData();
    RequestReset();
    return true;
}

// [exit] — title exit dialog YES → sv.go_exit → ui.asb *go_exit → engine
// terminates the process (host loop + Android activity finish).
bool LuaEngine::TagExit(const std::string &tag, TagAttrs &m) {
    RequestExit();
    return true;
}

// [save] — the framework's syssave() ends with eqtag{"save"}: persist the
// script variable bank (fsave_pluto values) to disk so a [reset] reboot
// can restore them (language config, system data, …).
bool LuaEngine::TagSave(const std::string &tag, TagAttrs &m) {
    if(m.count("file") && !m.at("file").empty())SaveSnapshot(m.at("file"));
    else SaveSystemData();
    return true;
}

// [syssave] — core SaveAction::SystemSave: persist the system variable bank
// (system.dat + pending read history), without touching a gameplay slot.
bool LuaEngine::TagSysSave(const std::string &tag, TagAttrs &m) {
    (void)tag;
    (void)m;
    SaveSystemData();
    return true;
}

// [autosave allow=2] — the input-wait trigger. Core saves gameplay state to
// the fixed __Autosave.dat slot once per input wait (not every frame). A host
// without a configured save directory (headless/CLI) skips instead of writing
// into an unknown location.
void LuaEngine::MaybeAutosaveOnInputWait() {
    if (autosave_allow_ != 2 || saving_) return;
    if (save_dir_.empty()) {
        if (!autosave_nodir_logged_) {
            autosave_nodir_logged_ = true;
            Log(kLogWarn, "autosave: no save directory configured; skipped");
        }
        return;
    }
    Log(kLogInfo, "[autosave] input wait -> __Autosave.dat");
    if (!SaveSnapshot("__Autosave.dat"))
        Log(kLogWarn, "[autosave] checkpoint save failed");
}

// [autosave allow=1] — save on engine exit. RequestExit is the exit path the
// engine owns (the [exit] tag and e:exit()); a host that closes its window
// without requesting exit must call this notification itself, since the
// per-host lifecycle hooks are outside the engine bridge.
void LuaEngine::MaybeAutosaveOnExit() {
    MaybeAutosaveOnLifecycle("exit");
}

void LuaEngine::NotifyBackground() {
    MaybeAutosaveOnLifecycle("background");
}

void LuaEngine::MaybeAutosaveOnLifecycle(const char *reason) {
    if (autosave_allow_ != 1 || saving_) return;
    if (save_dir_.empty()) return;
    Log(kLogInfo, std::string("[autosave] ") + reason + " -> __Autosave.dat");
    if (!SaveSnapshot("__Autosave.dat"))
        Log(kLogWarn, std::string("[autosave] ") + reason + " save failed");
}

// [gotitle] — core re-runs the project's BOOT script after clearing the
// gameplay scene/media. Compat has no separate title entry: RequestReset is
// the existing "reboot the boot chain" signal the hosts already poll, so
// gotitle reuses that lifecycle path. Unlike [reset] it does not force a
// system-bank write first (core's gotitle does not save).
bool LuaEngine::TagGoTitle(const std::string &tag, TagAttrs &m) {
    (void)tag;
    (void)m;
    RequestReset();
    return true;
}

// [caption data=...] — window title. Hosts have no title callback on the
// engine bridge yet, so keep the latest requested title and log changes
// instead of silently dropping the tag.
bool LuaEngine::TagCaption(const std::string &tag, TagAttrs &m) {
    (void)tag;
    const auto it = m.find("data");
    const std::string data = it == m.end() ? std::string() : it->second;
    if (data != caption_) {
        caption_ = data;
        Log(kLogInfo, "caption: " + caption_);
    }
    return true;
}

// [mouse left= top= hide= autohide=] — core feeds the requested point into
// the input snapshot synchronously (cursor-follow animations read it back
// through e:getMousePoint()), so left/top update mouse_x_/mouse_y_ without
// synthesising hover events. hide/autohide are recorded; this build has no
// host cursor-visibility channel, so they are reported once and left to the
// host.
bool LuaEngine::TagMouse(const std::string &tag, TagAttrs &m) {
    (void)tag;
    auto number = [&](const char *name, double *out) {
        const auto it = m.find(name);
        if (it == m.end() || it->second.empty()) return false;
        char *end = nullptr;
        const double value = std::strtod(it->second.c_str(), &end);
        if (end == it->second.c_str() || *end != '\0' || !std::isfinite(value))
            return false;
        *out = value;
        return true;
    };
    double left = 0, top = 0;
    if (number("left", &left)) mouse_x_ = static_cast<float>(left);
    if (number("top", &top)) mouse_y_ = static_cast<float>(top);
    if (const auto it = m.find("hide"); it != m.end()) {
        mouse_hidden_ = std::atoi(it->second.c_str()) != 0 ? 1 : 0;
        if (mouse_hidden_ && !mouse_hide_logged_) {
            mouse_hide_logged_ = true;
            Log(kLogInfo, "mouse: hide/autohide state is tracked; host cursor visibility is not controlled");
        }
    }
    if (const auto it = m.find("autohide"); it != m.end()) {
        mouse_autohide_ms_ = std::max(0, std::atoi(it->second.c_str()));
        if (mouse_autohide_ms_ > 0 && !mouse_hide_logged_) {
            mouse_hide_logged_ = true;
            Log(kLogInfo, "mouse: hide/autohide state is tracked; host cursor visibility is not controlled");
        }
    }
    return true;
}

// [file command=...] — core routes delete/copy/move through the save
// directory. SavePath rejects absolute paths and ".." escapes, so a script
// can never use this tag to touch files outside save_dir_. Unknown commands
// (and the wasm_sync/clear_cache host features) are logged once each.
bool LuaEngine::TagFile(const std::string &tag, TagAttrs &m) {
    (void)tag;
    auto attr = [&](const char *name) {
        const auto it = m.find(name);
        return it == m.end() ? std::string() : it->second;
    };
    const std::string command = attr("command");
    if (command == "delete") {
        const std::string target = attr("target");
        if (target.empty()) {
            Log(kLogWarn, "file: delete requires target=");
            return true;
        }
        const std::string path = SavePath(save_dir_, target);
        if (path.empty()) {
            Log(kLogWarn, "file: delete rejected (outside save directory): " + target);
            return true;
        }
        std::error_code error;
        const bool removed = std::filesystem::remove(std::filesystem::u8path(path), error);
        if (error) Log(kLogWarn, "file: delete failed " + target + ": " + error.message());
        else Log(kLogInfo, "file: " + std::string(removed ? "deleted " : "not found ") + target);
        return true;
    }
    if (command == "copy" || command == "move") {
        const std::string src = attr("src"), dst = attr("dst");
        if (src.empty() || dst.empty()) {
            Log(kLogWarn, "file: " + command + " requires src= and dst=");
            return true;
        }
        const std::string src_path = SavePath(save_dir_, src);
        const std::string dst_path = SavePath(save_dir_, dst);
        if (src_path.empty() || dst_path.empty()) {
            Log(kLogWarn, "file: " + command + " rejected (outside save directory): " +
                              src + " -> " + dst);
            return true;
        }
        if (src_path == dst_path) return true;
        std::error_code error;
        std::filesystem::copy_file(std::filesystem::u8path(src_path),
                                   std::filesystem::u8path(dst_path),
                                   std::filesystem::copy_options::overwrite_existing, error);
        if (error) {
            Log(kLogWarn, "file: " + command + " failed " + src + " -> " + dst +
                              ": " + error.message());
            return true;
        }
        if (command == "move") {
            std::error_code remove_error;
            std::filesystem::remove(std::filesystem::u8path(src_path), remove_error);
            if (remove_error)
                Log(kLogWarn, "file: move copied but could not remove " + src +
                                  ": " + remove_error.message());
        }
        Log(kLogInfo, "file: " + command + " " + src + " -> " + dst);
        return true;
    }
    if (command == "clear_cache" || command == "wasm_sync") {
        if (file_warned_.insert(command).second)
            Log(kLogInfo, "file: " + command + " has no host implementation in this build; ignored");
        return true;
    }
    if (file_warned_.insert(command).second)
        Log(kLogWarn, "file: unsupported command: " + command);
    return true;
}

bool LuaEngine::TagLoad(const std::string &tag, TagAttrs &m) {
    if (m.count("file")) return LoadSnapshot(m.at("file"));
    return true;
}

bool LuaEngine::TagTakeSs(const std::string &tag, TagAttrs &m) {
    save_image_={};
    if(!compositor_ || !compositor_->Snapshot(save_image_))
        Log(kLogWarn,"takess: no retained scene to capture");
    return true;
}

bool LuaEngine::TagSaveSs(const std::string &tag, TagAttrs &m) {
    auto file=m["file"];
    if(file.empty()) {Log(kLogError,"savess: missing file");return true;}
    if(file.size()<4 || file.substr(file.size()-4)!=".png")file+=".png";
    auto dimension=[&](const char* name,int fallback) {
        auto p=m.find(name);if(p==m.end())return fallback;
        char* end=nullptr;const double n=std::strtod(p->second.c_str(),&end);
        return end==p->second.c_str()+p->second.size() && std::isfinite(n) && n>=1 && n<=8192 && n==std::floor(n)?int(n):0;
    };
    const int width=dimension("width",save_image_.width),height=dimension("height",save_image_.height);
    const auto path=SavePath(save_dir_,file);std::vector<uint8_t> png;
    if(save_image_.rgba.empty() && (compositor_ && !compositor_->CanSnapshot())) {
        // Headless hosts have no GL scene to read back; the checkpoint itself
        // still saves. Keep this an explicit diagnostic rather than emitting a
        // fake/placeholder image under the game's thumbnail name.
        Log(kLogWarn,"savess: thumbnail skipped (headless host has no GL snapshot): "+file);
    } else if(path.empty() || !save_image_.EncodePng(width,height,png) || !WriteSaveFile(path,png))
        Log(kLogError,"savess: cannot save scene thumbnail "+file);
    else Log(kLogInfo,"savess: wrote "+file+" "+std::to_string(width)+"x"+std::to_string(height));
    return true;
}

// [wt] waits for running tweens/transitions.
bool LuaEngine::TagWt(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    const double pending = compositor_->PendingBlockingAnimationMs(NowMs());
    if (pending > 1) SetTimedWait(static_cast<int>(std::min(pending, 2147483647.0)));
    return true;
}

// Recognized platform/legacy no-ops that have no host surface in this build:
// [slider] is core's LegacyNoopHandler, [statusbar] only toggles the mobile
// status bar. Log the first occurrence of each so they stay auditable instead
// of silently disappearing.
bool LuaEngine::TagPlatformNoOp(const std::string &tag, TagAttrs &m) {
    (void)m;
    if (platform_noop_logged_.insert(tag).second)
        Log(kLogInfo, "tag " + tag + ": recognized no-op in this build");
    return true;
}

// Recognized engine-informational / config tags: the framework owns their
// UI, so store nothing and let the script continue instead of dispatching
// them as unknown.
bool LuaEngine::TagNoOp(const std::string &tag, TagAttrs &m) {
    if (!compositor_) return false;
    return true;
}

} // namespace artc
