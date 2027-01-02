// mac_main.mm — native macOS host for the compat engine.
//
// Opens a Cocoa window with a legacy (OpenGL 2.1) context, boots the pack
// chain exactly like the Android host (packs -> system.ini -> Lua ->
// system/first.iet -> native .asb runner) and drives the per-frame loop on an
// NSTimer. Mouse/keyboard events feed the same normalized input model as the
// Android JNI host, so the button/lyevent flow behaves identically.
//
//   artemis-mac <game-dir|pack.pfs> [--os windows|android] [--headless --frames N [--test-input text]] [--loose-first] [--scheduled-boot] [--zero-if-unset g.name]
//
// The compositor is compiled with ARTC_HAS_GLES for this target; the GLES2
// calls are mapped onto desktop GL by render/gles2_headers.h and the GLSL ES
// sources are adapted by render/shader_compat.h.

#define GL_SILENCE_DEPRECATION 1
#import <Cocoa/Cocoa.h>

#include "config/ini.h"
#include "core/engine_context.h"
#include "log/logger.h"
#include "pack/pack_manager.h"
#include "render/compositor.h"
#include "render/gles2_headers.h"
#include "script/asb_parser.h"
#include "script/dialog_request.h"
#include "script/iet_interpreter.h"
#include "script/lua_engine.h"
#include "util/snapshot_image.h"

#include "audio/audio.h"
#include <chrono>
#include <thread>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fcntl.h>
#include <memory>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <unistd.h>

using namespace artc;

namespace {

namespace fs = std::filesystem;

constexpr int kKeyTap = 1;

// Dev-only scripted taps: `artemis-mac <game> --tap x,y@frame ...` injects a
// stage-space click at the given 60 fps frame, mirroring `artc drive --tap`
// so save/load flows can be reproduced locally without a device.
struct ScriptedTap {
    float x = 0, y = 0;
    long long frame = 0;
};
std::vector<ScriptedTap> g_scripted_taps;
long long g_frame_index = 0;
// Dev-only frame snapshot: --snapshot <out.png>@<frame> writes the composited
// stage at that frame (full resolution ground truth for local repro).
struct ScriptedSnapshot {
    std::string path;
    long long frame = 0;
};
std::vector<ScriptedSnapshot> g_snapshot_list;
std::vector<ScriptedSnapshot> g_snapshot_requests;
long long g_exit_at_frame = 0;  // zero retains the interactive host contract

// Dev-only scripted hover: `--hover x,y@frame` injects one internal pointer
// move through the same queued event path as mouseMoved. Combined with
// `--hidden` it exercises real NSOpenGLView buffer swaps without OS input
// events, visible windows or focus changes.
struct ScriptedHover {
    float x = 0, y = 0;
    long long frame = 0;
};
std::vector<ScriptedHover> g_scripted_hovers;
// Dev-only hidden-window exercise: --exercise-view N forces an AppKit expose
// at frame N, a 90% window resize at N+10 and restores it at N+20. The window
// is never ordered or activated, so no visible window or focus change occurs.
long long g_exercise_view_frame = 0;
NSRect g_exercise_original_frame;

bool ParseFrame(const std::string &text, long long &frame) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), frame);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() && frame > 0;
}

bool ParseCoordinate(const std::string &text, float &value) {
    char *end = nullptr;
    errno = 0;
    value = std::strtof(text.c_str(), &end);
    return !text.empty() && text.find_first_of(" \t\r\n\f\v") == std::string::npos &&
           end == text.c_str() + text.size() && errno != ERANGE &&
           std::isfinite(value) &&
           static_cast<double>(value) >= std::numeric_limits<int>::min() &&
           static_cast<double>(value) <= std::numeric_limits<int>::max();
}

// Snapshot files are diagnostic artifacts, not saves. Never truncate an older
// capture (including when another process wins a race after argument parsing).
bool WriteSnapshot(const std::string &path, const std::vector<uint8_t> &png) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    size_t offset = 0;
    while (offset < png.size()) {
        const ssize_t n = ::write(fd, png.data() + offset, png.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { const int saved = errno; ::close(fd); errno = saved; return false; }
        offset += static_cast<size_t>(n);
    }
    return ::close(fd) == 0;
}

// Set while a native [dialog] input box is up so the frame timer does not
// re-enter the engine from inside the nested modal run loop.
BOOL g_dialog_open = NO;

struct Engine {
    struct RawInput {
        bool is_key = false;
        bool is_move = false;
        int key = 0;
        bool down = false;
        float x = 0, y = 0; // view point coordinates (top-left origin)
    };

    std::unique_ptr<artc::EngineContext> ctx;
    int stage_w = 1280, stage_h = 720;
    std::string zero_if_unset;
    bool scheduled_boot = false, loose_first = false, headless = false;
    bool hidden_window = false;
    std::deque<std::string> test_inputs;
    bool booted = false;
    uint64_t drawn_rev = ~0ull;   // redraw gate: last presented layer revision
    bool exit_requested = false;
    int exit_code = 0;
    std::vector<std::string> pending_snapshots;
    std::set<std::string> completed_snapshots;
    long long completed_frame = 0;
    bool acceptance_reported = false;
    // Dev-only hover diagnostics (ARTC_HOVER_PROBE, off by default). They
    // measure what the window actually displays: presents, buffer swaps and a
    // hash of the front-buffer region around the pointer.
    bool hover_probe = false;
    std::string hover_probe_dir;
    uint64_t present_count = 0;
    uint64_t flush_count = 0;
    bool presented_this_tick = false;
    std::set<uint64_t> probe_front_hashes;

    void FinishAcceptance() {
        if (!g_exit_at_frame || acceptance_reported) return;
        acceptance_reported = true;
        size_t unfinished = 0;
        for (const auto &request : g_snapshot_requests) {
            if (completed_snapshots.count(request.path)) continue;
            ++unfinished;
            Log(kLogError, "mac host: unfinished snapshot " + request.path + " @" +
                           std::to_string(request.frame));
        }
        if (completed_frame < g_exit_at_frame || unfinished) exit_code = 1;
        Log(exit_code ? kLogError : kLogInfo,
            "mac host: acceptance completed_frame=" + std::to_string(completed_frame) +
            " target_frame=" + std::to_string(g_exit_at_frame) +
            " unfinished_snapshots=" + std::to_string(unfinished) +
            " exit_code=" + std::to_string(exit_code));
    }

    // view metrics: points for input mapping, backing pixels for glViewport
    float pt_w = 1280, pt_h = 720;
    float fb_w = 1280, fb_h = 720;

    std::mutex mutex;
    std::deque<RawInput> events;

    bool Open(const std::string &game_path, const std::string &os,
              const std::string &save_dir) {
        ctx = std::make_unique<artc::EngineContext>();
        artc::PackManager::FileProvider files;
        files.loose_first = loose_first;
        if (!ctx->Open(game_path, os, {}, save_dir, files)) {
            ctx.reset();
            return false;
        }
        stage_w = ctx->stageW();
        stage_h = ctx->stageH();
        artc::Log(kLogInfo, "mac host: stage=" + std::to_string(stage_w) + "x" +
                                std::to_string(stage_h));
        return true;
    }

    bool Boot() {
        if (!ctx || !ctx->Start()) return false;

        if (!zero_if_unset.empty()) ctx->lua().DefaultVariable(zero_if_unset, "0");

        // Native [dialog] host box: message-only alert, yes/no confirm, or
        // text input depending on the tag attributes set by the framework.
        ctx->lua().SetDialogHandler([this](artc::DialogRequest &req) -> bool {
            // Hidden runs must never create a visible modal either: they use
            // scripted --test-input or fail the bounded run.
            if (headless || hidden_window) {
                if (req.has_input && !test_inputs.empty()) {
                    req.text = test_inputs.front();
                    test_inputs.pop_front();
                    req.accepted = true;
                    return true;
                }
                Log(kLogError, std::string(headless ? "headless" : "hidden") +
                                   ": interactive dialog requires user input");
                exit_code = 1;
                exit_requested = true;
                req.accepted = false;
                return false;
            }
            g_dialog_open = YES;
            bool accepted = false;
            @autoreleasepool {
                NSAlert *alert = [[NSAlert alloc] init];
                alert.messageText = [NSString
                    stringWithUTF8String:req.title.empty() ? "Notice" : req.title.c_str()];
                if (!req.message.empty())
                    alert.informativeText = [NSString stringWithUTF8String:req.message.c_str()];
                if (req.has_input) {
                    [alert addButtonWithTitle:@"OK"];
                    [alert addButtonWithTitle:@"Cancel"];
                    NSTextField *field = [[NSTextField alloc]
                        initWithFrame:NSMakeRect(0, 0, 280, 24)];
                    [alert setAccessoryView:field];
                    [alert.window setInitialFirstResponder:field];
                    const NSModalResponse r = [alert runModal];
                    if (r == NSAlertFirstButtonReturn) {
                        accepted = true;
                        std::string s = field.stringValue ? [field.stringValue UTF8String] : "";
                        if (req.textfieldsize > 0 && s.size() > (size_t)req.textfieldsize)
                            s.resize(req.textfieldsize);
                        req.text = s;
                    }
                } else if (req.has_result) {
                    [alert addButtonWithTitle:@"OK"];
                    [alert addButtonWithTitle:@"Cancel"];
                    accepted = ([alert runModal] == NSAlertFirstButtonReturn);
                } else {
                    [alert addButtonWithTitle:@"OK"];
                    [alert runModal];
                    accepted = true;  // message-only: dismissed
                }
            }
            req.accepted = accepted;
            g_dialog_open = NO;
            return accepted;
        });
        if (!ctx->BootFramework(false, scheduled_boot)) return false;
        booted = true;
        return true;
    }

    void Enqueue(const RawInput &ev) {
        std::lock_guard<std::mutex> lk(mutex);
        events.push_back(ev);
        if (events.size() > 512) events.pop_front();
    }

    void Pointer(float x, float y, bool move, bool down) {
        RawInput ev;
        ev.x = x;
        ev.y = y;
        ev.is_move = move;
        ev.down = down;
        ev.key = kKeyTap;
        Enqueue(ev);
    }

    void Key(int key, bool down) {
        RawInput ev;
        ev.is_key = true;
        ev.key = key;
        ev.down = down;
        Enqueue(ev);
    }

    void MapPoint(float px, float py, float *sx, float *sy) const {
        const float s = std::min(pt_w / stage_w, pt_h / stage_h);
        const float vw = stage_w * s, vh = stage_h * s;
        const float vx = (pt_w - vw) * 0.5f, vy = (pt_h - vh) * 0.5f;
        *sx = (px - vx) / vw * stage_w;
        *sy = (py - vy) / vh * stage_h;
    }

    void DrainInput() {
        std::deque<RawInput> batch;
        {
            std::lock_guard<std::mutex> lk(mutex);
            batch.swap(events);
        }
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine *lua = &ctx->lua();
        int touch = 0;
        bool tapped = false;
        float tap_x = 0, tap_y = 0;
        for (const auto &ev : batch) {
            if (ev.is_key) {
                if (ev.down) lua->PushKeyDown(ev.key);
                else lua->PushKeyUp(ev.key);
                continue;
            }
            float sx = 0, sy = 0;
            MapPoint(ev.x, ev.y, &sx, &sy);
            if (ev.is_move) {
                lua->SetMousePoint(sx, sy);
                lua->DragMove(sx, sy);
                continue;
            }
            lua->SetMousePoint(sx, sy);
            if (ev.down) {
                lua->PushKeyDown(kKeyTap);
                touch = 1;
                lua->BeginDrag(sx, sy);
            } else {
                lua->PushKeyUp(kKeyTap);
                touch = 0;
                const bool dragging = lua->DragMoved();
                lua->EndDrag();
                if (!dragging) { tapped = true; tap_x = sx; tap_y = sy; }
            }
            lua->SetTouchCount(touch);
        }
        if (tapped && lua) lua->ClickAt(tap_x, tap_y);
    }

    void DrainQueued() {
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine &lua = ctx->lua();
        artc::AsbRunner &runner = ctx->runner();
        while (!lua.IsWaiting() && lua.HasQueuedTag()) {
            std::string name;
            std::vector<std::pair<std::string, std::string>> attrs;
            if (!lua.PopQueuedTag(&name, &attrs)) break;
            if (name == "jump" || name == "call") {
                std::string file, label;
                for (const auto &kv : attrs) {
                    if (kv.first == "file") file = kv.second;
                    else if (kv.first == "label") label = kv.second;
                }
                if (name == "call") runner.Call(file, label);
                else runner.Jump(file, label);
            } else {
                lua.DispatchTag(name, attrs, false);
            }
        }
    }

    void Step() {
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine &lua = ctx->lua();
        artc::AsbRunner &runner = ctx->runner();
        if (runner.Loaded() && !runner.Halted() && !lua.IsWaiting()) {
            for (int i = 0; i < 4 && runner.Loaded() && !runner.Halted(); ++i) {
                runner.ExecuteLine(lua);
                DrainQueued();
                if (lua.IsWaiting()) break;
            }
        } else if (!lua.IsWaiting() && lua.HasQueuedTag()) {
            DrainQueued();
        }
    }

    GLuint target_fbo = 0;
    void Present() {
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glViewport(0, 0, (GLsizei)fb_w, (GLsizei)fb_h);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        const float s = std::min(fb_w / stage_w, fb_h / stage_h);
        const int vw = (int)(stage_w * s), vh = (int)(stage_h * s);
        const int vx = ((int)fb_w - vw) / 2, vy = ((int)fb_h - vh) / 2;
        glViewport(vx, vy, vw, vh);
        ctx->compositor().Draw();
    }

    // Mark the next frame dirty. Window reshape/expose/restore paths call this
    // so the redraw gate cannot leave a resized or uncovered drawable stale.
    void RequestRedraw() { drawn_rev = ~0ull; }

    void SetViewMetrics(float backing_w, float backing_h, float points_w,
                        float points_h) {
        fb_w = backing_w;
        fb_h = backing_h;
        pt_w = points_w;
        pt_h = points_h;
    }

    // Inverse of MapPoint(): stage coordinates to view points, used by the
    // scripted hover so it enters through the real queued event path.
    void StageToView(float sx, float sy, float *px, float *py) const {
        const float s = std::min(pt_w / stage_w, pt_h / stage_h);
        const float vw = stage_w * s, vh = stage_h * s;
        const float vx = (pt_w - vw) * 0.5f, vy = (pt_h - vh) * 0.5f;
        *px = vx + sx / stage_w * vw;
        *py = vy + sy / stage_h * vh;
    }

    // Draw the current compositor state into the default framebuffer and
    // remember which revision it reflects. Only the caller may swap buffers
    // after this returns true, so every flush is paired with a fresh draw.
    bool DrawNow() {
        if (!ctx || !ctx->Started()) return false;
        Present();
        drawn_rev = ctx->compositor().Revision();
        ++present_count;
        presented_this_tick = true;
        return true;
    }

    // Dev-only (ARTC_HOVER_PROBE=1): after the view has swapped, record what
    // the front buffer actually shows around the pointer. The compositor's
    // scene FBO cannot expose a stale front/back swap; this can. One compact
    // line is emitted per frame while a rollover layer is active.
    void ProbeFrontBuffer() {
        if (!hover_probe || !ctx || !ctx->Started()) return;
        artc::LuaEngine &lua = ctx->lua();
        const std::string hover = lua.HoverId();
        if (hover.empty()) return;
        const float mx = lua.MouseX(), my = lua.MouseY();
        const float s = std::min(fb_w / stage_w, fb_h / stage_h);
        if (!(s > 0) || fb_w < 1 || fb_h < 1) return;
        const float vw = stage_w * s, vh = stage_h * s;
        const float vx = (fb_w - vw) * 0.5f, vy = (fb_h - vh) * 0.5f;
        const float px = vx + mx / stage_w * vw;
        const float py_top = vy + my / stage_h * vh;
        // A button-sized window around the pointer (stage px * backing scale).
        const int half_w = std::max(1, (int)std::lround(240.0f * s));
        const int half_h = std::max(1, (int)std::lround(80.0f * s));
        const int x0 = std::max(0, (int)std::lround(px) - half_w);
        const int y0 = std::max(0, (int)std::lround(fb_h - py_top) - half_h);
        const int w = std::min((int)fb_w - x0, half_w * 2);
        const int h = std::min((int)fb_h - y0, half_h * 2);
        if (w <= 0 || h <= 0) return;
        std::vector<uint8_t> pixels(size_t(w) * size_t(h) * 4);
        GLint previous_fbo = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glReadBuffer(GL_FRONT);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(x0, y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        const GLenum error = glGetError();
        glReadBuffer(GL_BACK);
        glBindFramebuffer(GL_FRAMEBUFFER, previous_fbo);
        // FNV-1a over the displayed region: stable iff the same image is shown.
        uint64_t hash = 1469598103934665603ull;
        for (uint8_t value : pixels) {
            hash ^= value;
            hash *= 1099511628211ull;
        }
        char hex[17];
        std::snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)hash);
        const std::string hit = ctx->compositor().HitLayer(mx, my);
        char line[768];
        std::snprintf(line, sizeof(line),
                      "hover-probe frame=%lld hover=%s hit=%s rev=%llu layers=%zu "
                      "over=%llu out=%llu presents=%llu flushes=%llu presented=%d "
                      "front=%s region=%dx%d@%d,%d err=0x%x",
                      g_frame_index, hover.c_str(), hit.c_str(),
                      (unsigned long long)ctx->compositor().Revision(),
                      ctx->compositor().Layers().size(),
                      (unsigned long long)lua.HoverOverCount(),
                      (unsigned long long)lua.HoverOutCount(),
                      (unsigned long long)present_count,
                      (unsigned long long)flush_count,
                      presented_this_tick ? 1 : 0, hex, w, h, x0, y0,
                      (unsigned)error);
        Log(kLogInfo, line);
        // Optional visual evidence: first sighting of each distinct front image.
        if (!hover_probe_dir.empty() && error == GL_NO_ERROR &&
            probe_front_hashes.insert(hash).second) {
            SnapshotImage image;
            image.width = w;
            image.height = h;
            image.rgba.resize(pixels.size());
            for (int y = 0; y < h; ++y)
                std::copy_n(pixels.begin() + size_t(h - 1 - y) * size_t(w) * 4,
                            size_t(w) * 4,
                            image.rgba.begin() + size_t(y) * size_t(w) * 4);
            std::vector<uint8_t> png;
            if (image.EncodePng(w, h, png)) {
                const std::string path =
                    hover_probe_dir + "/front-" + hex + ".png";
                if (WriteSnapshot(path, png))
                    Log(kLogInfo, "hover-probe: front-buffer image -> " + path);
            }
        }
    }

    void Tick(float backing_w, float backing_h, float points_w, float points_h) {
        SetViewMetrics(backing_w, backing_h, points_w, points_h);
        presented_this_tick = false;

        if (ctx && ctx->Started() && ctx->lua().ConsumeResetRequest()) {
            artc::Log(kLogInfo, "mac host: reset requested; re-running boot chain");
            ctx->ResetSession();
            booted = false;
            drawn_rev = ~0ull;
        }
        if (ctx && ctx->Started() && ctx->lua().ConsumeExitRequest()) {
            artc::Log(kLogInfo, "mac host: exit requested");
            exit_requested = true;
            return;
        }
        if (!booted && !Boot()) {
            exit_code = 1;
            exit_requested = true;
            return;
        }
        DrainInput();
        if (ctx && ctx->Started()) {
            ++g_frame_index;
            // Dev-only scripted hover (--hover x,y@frame): one queued move at
            // a stage pixel, drained on the next frame like a real mouseMoved.
            for (auto it = g_scripted_hovers.begin(); it != g_scripted_hovers.end();) {
                if (it->frame == g_frame_index) {
                    float px = 0, py = 0;
                    StageToView(it->x, it->y, &px, &py);
                    Log(kLogInfo, "mac host: scripted hover " +
                                      std::to_string(int(it->x)) + "," +
                                      std::to_string(int(it->y)) + " @" +
                                      std::to_string(g_frame_index));
                    Pointer(px, py, true, false);
                    it = g_scripted_hovers.erase(it);
                } else {
                    ++it;
                }
            }
            // Dev-only scripted taps (--tap x,y@frame): stage pixels, one-shot.
            for (auto it = g_scripted_taps.begin(); it != g_scripted_taps.end();) {
                if (it->frame == g_frame_index) {
                    Log(kLogInfo, "mac host: scripted tap " + std::to_string(int(it->x)) + "," +
                                      std::to_string(int(it->y)) + " @" + std::to_string(g_frame_index));
                    // Mirror a real tap: move + press + release, then ClickAt.
                    // Nudge the pointer first so the hover/rollover pass always
                    // runs (HoverMove only reacts to position changes).
                    ctx->lua().SetMousePoint(1, 1);
                    ctx->lua().SetMousePoint(it->x, it->y);
                    ctx->lua().PushKeyDown(kKeyTap);
                    ctx->lua().BeginDrag(it->x, it->y);
                    ctx->lua().PushKeyUp(kKeyTap);
                    ctx->lua().EndDrag();
                    ctx->lua().SetTouchCount(0);
                    ctx->lua().ClickAt(it->x, it->y);
                    it = g_scripted_taps.erase(it);
                } else {
                    ++it;
                }
            }
            // Dev-only full-resolution frame snapshots (--snapshot out.png@frame).
            for (auto it = g_snapshot_list.begin(); it != g_snapshot_list.end();) {
                if (it->frame == g_frame_index) {
                    pending_snapshots.push_back(it->path);
                    it = g_snapshot_list.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (ctx && ctx->Started()) {
            ctx->lua().RunEnterFrame();
            DrainQueued();
        }
        Step();
        if (ctx && ctx->Started()) {
            ctx->compositor().Update(ctx->lua().NowMs());
            // Redraw gate (T2-2): a fully static scene skips clear+draw.
            const double now = ctx->lua().NowMs();
            const bool animating =
                ctx->compositor().PendingAnimationMs(now) > 0 ||
                ctx->compositor().TransitionActive() ||
                ctx->compositor().PendingTextMs(now) > 0;
            if (drawn_rev != ctx->compositor().Revision() || animating)
                DrawNow();
            if (!pending_snapshots.empty()) {
                SnapshotImage image;
                std::vector<uint8_t> png;
                if (!ctx->compositor().Snapshot(image) ||
                    !image.EncodePng(image.width, image.height, png)) {
                    Log(kLogError, "mac host: snapshot capture/encode failed");
                    exit_code = 1;
                    exit_requested = true;
                } else {
                    for (const auto &path : pending_snapshots) {
                        if (!WriteSnapshot(path, png)) {
                            Log(kLogError, "mac host: snapshot write failed: " + path +
                                           ": " + std::strerror(errno));
                            exit_code = 1;
                            exit_requested = true;
                        } else {
                            completed_snapshots.insert(path);
                            Log(kLogInfo, "mac host: snapshot -> " + path);
                        }
                    }
                }
                pending_snapshots.clear();
            }
            ctx->lua().EndFrame();
            completed_frame = g_frame_index;
            if (g_exit_at_frame && g_frame_index >= g_exit_at_frame)
                exit_requested = true;  // capture and EndFrame happen before exit
        }
    }
};

// Offscreen tests never create NSApplication, a window or OS input events.
int RunOffscreen(std::unique_ptr<Engine> engine) {
    NSOpenGLPixelFormatAttribute attrs[] = {
        NSOpenGLPFAAccelerated, NSOpenGLPFAColorSize, 24, NSOpenGLPFAAlphaSize, 8,
        NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersionLegacy, 0};
    NSOpenGLPixelFormat *format = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
    NSOpenGLContext *gl = format ? [[NSOpenGLContext alloc] initWithFormat:format shareContext:nil] : nil;
    if (!gl) { Log(kLogError, "headless: no GL context"); return 1; }
    [gl makeCurrentContext];
    const int w = engine->stage_w, h = engine->stage_h;
    GLuint color = 0, fbo = 0;
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    if (fbo && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        engine->target_fbo = fbo;
        engine->ctx->audio().MuteNewVoices();
        using Clock = std::chrono::steady_clock;
        while (!engine->exit_requested) {
            const auto start = Clock::now();
            @autoreleasepool {
                engine->Tick(w, h, w, h);
                glFlush();
            }
            std::this_thread::sleep_until(start + std::chrono::microseconds(16667));
        }
    } else {
        Log(kLogError, "headless: incomplete framebuffer");
        engine->exit_code = 1;
    }
    engine->FinishAcceptance();
    const int result = engine->exit_code;
    engine.reset();
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &color);
    [NSOpenGLContext clearCurrentContext];
    return result;
}

Engine *g_engine = nullptr;

int KeyCodeForEvent(NSEvent *event) {
    switch (event.keyCode) {
        case 53: return 8;   // Escape -> BS/MWOFF
        case 51: return 8;   // Delete (backspace)
        case 36:             // Return
        case 76: return 13;  // keypad Enter
        case 123: return 37; // left
        case 124: return 39; // right
        case 125: return 40; // down
        case 126: return 38; // up
        case 49: return 32;  // space
        default: return 0;
    }
}

} // namespace

// ---------------------------------------------------------------------------

@interface ArctView : NSOpenGLView
@end

@implementation ArctView

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)becomeFirstResponder { return YES; }

- (void)prepareOpenGL {
    [super prepareOpenGL];
    GLint one = 1;
    [[self openGLContext] setValues:&one
                       forParameter:NSOpenGLContextParameterSwapInterval];
}

- (void)tick:(NSTimer *)timer {
    if (!g_engine) return;
    if (g_dialog_open) return;  // modal input box owns the run loop
    [[self openGLContext] makeCurrentContext];
    const NSRect bounds = [self bounds];
    const NSRect backing = [self convertRectToBacking:bounds];
    g_engine->Tick((float)backing.size.width, (float)backing.size.height,
                   (float)bounds.size.width, (float)bounds.size.height);
    // Swap only after Tick() actually completed a draw. NSOpenGLView keeps
    // both buffers; an unconditional swap alternates a stale back buffer with
    // the front whenever the redraw gate skipped drawing. A one-shot hover
    // state change would then flash the pre-hover frame at half rate.
    if (g_engine->presented_this_tick) {
        [[self openGLContext] flushBuffer];
        ++g_engine->flush_count;
    }
    if (g_engine->hover_probe) g_engine->ProbeFrontBuffer();
    if (g_engine->hidden_window &&
        (g_frame_index == 1 || g_engine->exit_requested)) {
        artc::Log(kLogInfo,
                  std::string("mac host: hidden window state frame=") +
                      std::to_string(g_frame_index) +
                      " visible=" + ([self.window isVisible] ? "yes" : "no") +
                      " key=" + ([self.window isKeyWindow] ? "yes" : "no") +
                      " appActive=" + ([NSApp isActive] ? "yes" : "no"));
    }
    if (g_engine->hidden_window && g_exercise_view_frame > 0) {
        if (g_frame_index == g_exercise_view_frame) {
            Log(kLogInfo, "mac host: view exercise: AppKit expose/display");
            [self setNeedsDisplay:YES];
            [self displayIfNeeded];
        } else if (g_frame_index == g_exercise_view_frame + 10) {
            const NSRect frame = [self.window frame];
            g_exercise_original_frame = frame;
            Log(kLogInfo, "mac host: view exercise: window resize 90%");
            [self.window setFrame:NSMakeRect(frame.origin.x, frame.origin.y,
                                             frame.size.width * 0.9,
                                             frame.size.height * 0.9)
                          display:YES];
        } else if (g_frame_index == g_exercise_view_frame + 20) {
            Log(kLogInfo, "mac host: view exercise: window resize restore");
            [self.window setFrame:g_exercise_original_frame display:YES];
        }
    }
    if (g_engine->exit_requested) {
        g_engine->FinishAcceptance();
        if (g_exit_at_frame || g_engine->exit_code) {
            [timer invalidate];
            [NSApp stop:nil];
            // stop: can wait for the next event before run returns. Wake it
            // even when a scripted run has no mouse/keyboard traffic.
            [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
                location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
                context:nil subtype:0 data1:0 data2:0] atStart:NO];
        } else [NSApp terminate:nil];
    }
}

// AppKit asks for pixels outside the redraw-gated timer ticks too: window
// expose, live resize, restore from miniaturize, or a backing-scale change.
// Render the current scene immediately and swap once, so the drawable never
// sits on an old buffer while waiting for a gate that may not open.
- (void)presentNow {
    if (!g_engine || !g_engine->ctx || !g_engine->ctx->Started()) return;
    [[self openGLContext] makeCurrentContext];
    const NSRect bounds = [self bounds];
    const NSRect backing = [self convertRectToBacking:bounds];
    g_engine->SetViewMetrics((float)backing.size.width, (float)backing.size.height,
                             (float)bounds.size.width, (float)bounds.size.height);
    if (!g_engine->DrawNow()) return;
    [[self openGLContext] flushBuffer];
    ++g_engine->flush_count;
    if (g_engine->hover_probe) g_engine->ProbeFrontBuffer();
}

- (void)drawRect:(NSRect)dirtyRect { [self presentNow]; }

- (void)reshape {
    [super reshape];
    if (g_engine) g_engine->RequestRedraw();
}

- (void)update {
    [super update];
    if (g_engine) g_engine->RequestRedraw();
}

- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    if (g_engine) g_engine->RequestRedraw();
}

- (void)sendPointer:(NSEvent *)event down:(BOOL)down move:(BOOL)move {
    if (!g_engine) return;
    const NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    g_engine->Pointer((float)p.x, (float)p.y, move, down);
}

- (void)mouseDown:(NSEvent *)event { [self sendPointer:event down:YES move:NO]; }
- (void)mouseUp:(NSEvent *)event { [self sendPointer:event down:NO move:NO]; }
- (void)mouseDragged:(NSEvent *)event { [self sendPointer:event down:YES move:YES]; }
- (void)mouseMoved:(NSEvent *)event { [self sendPointer:event down:NO move:YES]; }

// Right button = the framework's "back/return" key (id 2, MWOFF/RCLICK),
// which returns from the settings/manual/backlog/save screens.
- (void)rightMouseDown:(NSEvent *)event { if (g_engine) g_engine->Key(2, true); }
- (void)rightMouseUp:(NSEvent *)event { if (g_engine) g_engine->Key(2, false); }
// Middle button = key 4.
- (void)otherMouseDown:(NSEvent *)event { if (g_engine) g_engine->Key(4, true); }
- (void)otherMouseUp:(NSEvent *)event { if (g_engine) g_engine->Key(4, false); }

- (void)keyDown:(NSEvent *)event {
    const int key = KeyCodeForEvent(event);
    if (key > 0 && g_engine) g_engine->Key(key, true);
}
- (void)keyUp:(NSEvent *)event {
    const int key = KeyCodeForEvent(event);
    if (key > 0 && g_engine) g_engine->Key(key, false);
}

@end

// ---------------------------------------------------------------------------

@interface ArctAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end
@implementation ArctAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    if (g_engine && g_exit_at_frame) {
        g_engine->FinishAcceptance();
        [app stop:nil];
        [app postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
            location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
            context:nil subtype:0 data1:0 data2:0] atStart:NO];
        return NSTerminateCancel;  // bounded runs return their acceptance code from main
    }
    return NSTerminateNow;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
    return YES;
}
- (void)windowDidDeminiaturize:(NSNotification *)notification {
    if (g_engine) g_engine->RequestRedraw();
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2 || std::strcmp(argv[1], "--help") == 0) {
            std::fprintf(stderr,
                         "usage: artemis-mac <game-dir|pack.pfs> [--os windows|android] [--headless|--hidden --frames N [--test-input text]] [--loose-first] [--scheduled-boot] [--zero-if-unset g.name]\n"
                         "  [--save-dir path] [--frames N | --exit-at-frame N]\n"
                         "  [--tap x,y@frame]... [--hover x,y@frame]... [--snapshot out.png@frame]...\n"
                         "  [--diagnostic --test-save-dir DIR]  diagnostic run: never shown/activated (hidden unless\n"
                         "                                      --headless), all saves forced to DIR; --test-save-dir also\n"
                         "                                      accepts =DIR; both flags must be given together\n"
                         "  [--hidden]  window never shown/activated, audio muted, no native dialogs (requires --frames)\n"
                         "  [--exercise-view N]  hidden only: forced expose at N, 90%% resize at N+10, restore at N+20\n"
                         "Frames are positive, 1-based; exit follows snapshots at frame N.\n"
                         "Bounded runs fail if they exit before N or leave requested snapshots unfinished.\n"
                         "Tap coordinates must be finite and within signed int range.\n"
                         "Hover queues one internal pointer move (stage pixels); no OS input events.\n"
                         "ARTC_HOVER_PROBE=1 logs per-frame hover/present/flush/front-buffer hashes;\n"
                         "ARTC_HOVER_PROBE_DIR=<new dir> also saves distinct front-buffer regions as PNG.\n"
                         "Snapshots must be new files; use a unique private output directory.\n");
            return argc < 2 ? 2 : 0;
        }
        std::string game_path = argv[1];
        std::string os = "windows";
        bool scheduled_boot = false, loose_first = false, headless = false, hidden = false;
        bool diagnostic = false;
        std::string zero_if_unset;
        std::string save_dir;
        std::string test_save_dir;
        std::deque<std::string> test_inputs;
        auto bad = [](const std::string &message) {
            std::fprintf(stderr, "artemis-mac: %s\n", message.c_str());
            return 2;
        };
        if (game_path.rfind("--", 0) == 0) return bad("expected game path, got option: " + game_path);
        for (int i = 2; i < argc; ++i) {
            const std::string option = argv[i];
            if (option == "--headless") { headless = true; continue; }
            if (option == "--hidden") { hidden = true; continue; }
            if (option == "--diagnostic") { diagnostic = true; continue; }
            if (option.rfind("--test-save-dir=", 0) == 0) {
                const std::string value =
                    option.substr(std::strlen("--test-save-dir="));
                if (value.empty()) return bad("missing value for --test-save-dir");
                if (!test_save_dir.empty())
                    return bad("--test-save-dir may only be specified once");
                test_save_dir = value;
                continue;
            }
            if (option == "--loose-first") { loose_first = true; continue; }
            if (option == "--scheduled-boot") { scheduled_boot = true; continue; }
            if (option != "--test-input" && option != "--zero-if-unset" && option != "--os" && option != "--save-dir" && option != "--tap" &&
                option != "--hover" && option != "--snapshot" && option != "--frames" &&
                option != "--exit-at-frame" && option != "--exercise-view" &&
                option != "--test-save-dir")
                return bad("unknown option: " + option);
            if (i + 1 >= argc || !*argv[i + 1] || std::strncmp(argv[i + 1], "--", 2) == 0)
                return bad("missing value for " + option);
            const std::string value = argv[++i];
            if (option == "--test-input") {
                test_inputs.push_back(value);
            } else if (option == "--zero-if-unset") {
                if (value.rfind("g.", 0) != 0 || value.size() == 2 || !zero_if_unset.empty())
                    return bad("expected a single g. variable");
                zero_if_unset = value;
            } else if (option == "--os") {
                if (value != "windows" && value != "android") return bad("invalid --os: " + value);
                os = value;
            } else if (option == "--save-dir") {
                if (!save_dir.empty()) return bad("--save-dir may only be specified once");
                save_dir = value;
            } else if (option == "--test-save-dir") {
                if (!test_save_dir.empty())
                    return bad("--test-save-dir may only be specified once");
                test_save_dir = value;
            } else if (option == "--frames" || option == "--exit-at-frame") {
                if (g_exit_at_frame || !ParseFrame(value, g_exit_at_frame))
                    return bad("specify one positive integer frame limit");
            } else if (option == "--tap") {
                float x = 0, y = 0;
                long long frame = 0;
                const auto comma = value.find(','), at = value.rfind('@');
                if (comma == std::string::npos || at == std::string::npos || comma >= at ||
                    !ParseCoordinate(value.substr(0, comma), x) ||
                    !ParseCoordinate(value.substr(comma + 1, at - comma - 1), y) ||
                    !ParseFrame(value.substr(at + 1), frame)) return bad("invalid --tap: " + value);
                g_scripted_taps.push_back({x, y, frame});
            } else if (option == "--hover") {
                float x = 0, y = 0;
                long long frame = 0;
                const auto comma = value.find(','), at = value.rfind('@');
                if (comma == std::string::npos || at == std::string::npos || comma >= at ||
                    !ParseCoordinate(value.substr(0, comma), x) ||
                    !ParseCoordinate(value.substr(comma + 1, at - comma - 1), y) ||
                    !ParseFrame(value.substr(at + 1), frame)) return bad("invalid --hover: " + value);
                g_scripted_hovers.push_back({x, y, frame});
            } else if (option == "--exercise-view") {
                long long frame = 0;
                if (!ParseFrame(value, frame) || g_exercise_view_frame)
                    return bad("expected one positive --exercise-view frame: " + value);
                g_exercise_view_frame = frame;
            } else if (option == "--snapshot") {
                long long frame = 0;
                const auto at = value.rfind('@');
                if (at == std::string::npos || at == 0 || !ParseFrame(value.substr(at + 1), frame))
                    return bad("invalid --snapshot: " + value);
                const std::string path = value.substr(0, at);
                std::error_code ec;
                const auto absolute = fs::absolute(path, ec).lexically_normal();
                if (ec) return bad("invalid snapshot path: " + path);
                const auto status = fs::symlink_status(absolute, ec);
                if (fs::exists(status) || (ec && ec != std::errc::no_such_file_or_directory))
                    return bad("snapshot path exists or is inaccessible: " + path);
                for (const auto &snapshot : g_snapshot_list)
                    if (snapshot.path == absolute.string()) return bad("duplicate snapshot path: " + path);
                g_snapshot_list.push_back({absolute.string(), frame});
                g_snapshot_requests.push_back(g_snapshot_list.back());
            }
        }
        for (const auto &tap : g_scripted_taps)
            if (g_exit_at_frame && tap.frame > g_exit_at_frame) return bad("tap is after exit frame");
        for (const auto &hover : g_scripted_hovers)
            if (g_exit_at_frame && hover.frame > g_exit_at_frame) return bad("hover is after exit frame");
        for (const auto &snapshot : g_snapshot_list)
            if (g_exit_at_frame && snapshot.frame > g_exit_at_frame) return bad("snapshot is after exit frame");

        if (diagnostic && test_save_dir.empty())
            return bad("--diagnostic requires --test-save-dir DIR");
        if (!diagnostic && !test_save_dir.empty())
            return bad("--test-save-dir requires --diagnostic");
        if (headless && !g_exit_at_frame) return bad("--headless requires --frames N");
        // Explicit --hidden keeps its old contract (windowed and bounded).
        if (hidden && headless) return bad("--hidden is a windowed option; omit --headless");
        if (hidden && !g_exit_at_frame) return bad("--hidden requires --frames N");
        // Diagnostic without --headless uses the same never-shown window, but
        // unlike --hidden it may run indefinitely (e.g. from the Launcher).
        if (diagnostic && !headless) hidden = true;
        if (!headless && !hidden && !test_inputs.empty())
            return bad("--test-input requires --headless or --hidden");
        if (g_exercise_view_frame &&
            (!hidden || !g_exit_at_frame || g_exercise_view_frame + 20 > g_exit_at_frame))
            return bad("--exercise-view requires --hidden and 20 frames of headroom");
        // Diagnostic mode owns every save write. The normal --save-dir (if
        // present) is parsed for compatibility but never created or passed to
        // the engine, so the user's Save cannot be touched even if the
        // override below were missed later.
        if (diagnostic) {
            const std::string normal_save = save_dir;
            save_dir = test_save_dir;
            std::string note = "artemis-mac: diagnostic mode: " +
                               std::string(headless ? "headless" : "hidden") +
                               " test-save-dir=" + save_dir;
            if (!normal_save.empty() && normal_save != save_dir)
                note += " (normal --save-dir ignored: " + normal_save + ")";
            std::fprintf(stderr, "%s\n", note.c_str());
        }
        if (!save_dir.empty()) {
            std::error_code ec;
            fs::create_directories(save_dir, ec);
            if (ec) return bad("cannot create save directory: " + save_dir);
        }
        auto engine = std::make_unique<Engine>();
        engine->headless = headless;
        engine->test_inputs = std::move(test_inputs);
        engine->zero_if_unset = zero_if_unset;
        engine->scheduled_boot = scheduled_boot;
        engine->loose_first = loose_first;
        engine->hidden_window = hidden;
        if (const char *probe = std::getenv("ARTC_HOVER_PROBE"))
            engine->hover_probe = probe[0] != '\0' && std::strcmp(probe, "0") != 0;
        if (const char *probe_dir = std::getenv("ARTC_HOVER_PROBE_DIR"))
            engine->hover_probe_dir = probe_dir;
        if (!engine->Open(game_path, os, save_dir)) {
            engine->exit_code = 1;
            engine->FinishAcceptance();
            return 1;
        }
        // Background diagnostics stay silent: the Apple backend still
        // decodes/advances (so script audio waits behave), but writes zeros.
        if (hidden) engine->ctx->audio().MuteNewVoices();
        if (headless) return RunOffscreen(std::move(engine));
        g_engine = engine.get();

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:hidden ? NSApplicationActivationPolicyProhibited
                                          : NSApplicationActivationPolicyRegular];
        ArctAppDelegate *delegate = [[ArctAppDelegate alloc] init];
        [NSApp setDelegate:delegate];

        // Keep the logical canvas intact even on smaller laptop displays.
        const NSSize available = [[NSScreen mainScreen] visibleFrame].size;
        const double scale = std::min(1.0, std::min(available.width * 0.95 / engine->stage_w,
                                                   available.height * 0.90 / engine->stage_h));
        const NSRect frame = NSMakeRect(0, 0, engine->stage_w * scale, engine->stage_h * scale);
        NSWindow *window = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                 NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        [window setTitle:@"artemis-compat"];
        [window setDelegate:delegate];

        NSOpenGLPixelFormatAttribute attrs[] = {
            NSOpenGLPFADoubleBuffer,
            NSOpenGLPFAAccelerated,
            NSOpenGLPFAColorSize, 24,
            NSOpenGLPFAAlphaSize, 8,
            NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersionLegacy,
            0};
        NSOpenGLPixelFormat *pixel_format =
            [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
        ArctView *view = [[ArctView alloc] initWithFrame:frame pixelFormat:pixel_format];
        // Present() renders in backing pixels; request the matching surface so
        // Retina displays do not receive a point-sized quadrant.
        [view setWantsBestResolutionOpenGLSurface:YES];
        [window setContentView:view];
        if (!hidden) {
            [window makeFirstResponder:view];
            [window center];
            [window makeKeyAndOrderFront:nil];
            [NSApp activateIgnoringOtherApps:YES];
            [window setAcceptsMouseMovedEvents:YES];
        } else {
            Log(kLogInfo, "mac host: hidden window mode: never ordered or activated");
        }

        NSTimer *timer = [NSTimer timerWithTimeInterval:1.0 / 60.0
                                                 target:view
                                               selector:@selector(tick:)
                                               userInfo:nil
                                                repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSRunLoopCommonModes];
        [NSApp run];
        [timer invalidate];
        [[view openGLContext] makeCurrentContext];
        engine->FinishAcceptance();
        const int exit_code = engine->exit_code;
        g_engine = nullptr;
        engine.reset();
        return exit_code;
    }
    return 0;
}
