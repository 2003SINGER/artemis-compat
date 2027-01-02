// host_drive.cpp — `artc drive`: host frame-loop harness for the compat engine.
//
// The Android build runs the whole game in a native-engine frame loop
// (native_activity.cpp: boot first.iet → jump-handler → per-frame script
// stepping + input + onEnterFrame + composer present). That loop is what M3
// title interaction lives in, but it is only exercisable on a phone. This
// driver replicates the loop on the host with the *real* frame-loop code paths
// (same LuaEngine / AsbRunner / Compositor objects), replacing GL with the
// math-only host compositor. Injected taps drive the lyevent/button flow, so
// the title → click-wait → language/story sequence can be iterated against the
// DT pack without a device.
//
//   artc drive <pack> [--os android|windows] [--frames N] [--tap x,y@frame ...]
//
// A tap reproduces the Android touch model: mouse(point) + key 1 down/up +
// ClickAt, all on the requested frame.

#include "config/ini.h"
#include "core/engine_context.h"
#include "log/logger.h"
#include "pack/pack_manager.h"
#include "render/compositor.h"
#include "script/asb_parser.h"
#include "script/iet_interpreter.h"
#include "script/lua_engine.h"
#if defined(ARTC_SDL_WINDOW)
#include "x55_fps_shm.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include <chrono>
#include <algorithm>
#include <thread>

#if defined(ARTC_TEST_VIRTUAL_PAD)
#include "sdl_virtual_pad_test.h"   // QA-only virtual gamepad autopilot
#endif

#if defined(ARTC_HAS_GLES)
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#endif
#if defined(ARTC_SDL_WINDOW)
// SDL2's public SDL.h pulls SDL_cpuinfo.h which includes x86-only immintrin.h
// in the cross setup. We only need these small ABI-stable entry points.
extern "C" {
struct SDL_Window;
struct SDL_GameController;
struct SDL_Joystick;
int SDL_Init(unsigned int);
void SDL_Quit(void);
SDL_Window *SDL_CreateWindow(const char *, int, int, int, int, unsigned int);
void SDL_DestroyWindow(SDL_Window *);
void *SDL_GL_CreateContext(SDL_Window *);
void SDL_GL_DeleteContext(void *);
int SDL_GL_MakeCurrent(SDL_Window *, void *);
void SDL_GL_SwapWindow(SDL_Window *);
int SDL_GL_SetSwapInterval(int);
int SDL_GL_SetAttribute(int, int);
const char *SDL_GetError(void);
void SDL_PumpEvents(void);
unsigned int SDL_GetMouseState(int *, int *);
void SDL_GetWindowSize(SDL_Window *, int *, int *);
int SDL_SetHint(const char *, const char *);
int SDL_NumJoysticks(void);
int SDL_IsGameController(int);
SDL_GameController *SDL_GameControllerOpen(int);
int SDL_GameControllerGetButton(SDL_GameController *, int);
short SDL_GameControllerGetAxis(SDL_GameController *, int);
int SDL_JoystickAttachVirtual(int, int, int, int);
SDL_Joystick *SDL_JoystickOpen(int);
int SDL_JoystickSetVirtualButton(SDL_Joystick *, int, unsigned char);
unsigned char SDL_JoystickGetButton(SDL_Joystick *, int);
short SDL_JoystickGetAxis(SDL_Joystick *, int);
}
#endif

namespace artc {

struct DriveTap {
    int frame = 0;
    float x = 0, y = 0;
    float x2 = 0, y2 = 0;   // drag end point (when drag=true)
    bool drag = false;
};

static bool ParseTap(const std::string &s, DriveTap *out) {
    int f = 0;
    float x = 0, y = 0, x2 = 0, y2 = 0;
    // drag spec: x1,y1,x2,y2@frame
    if (std::sscanf(s.c_str(), "%f,%f,%f,%f@%d", &x, &y, &x2, &y2, &f) == 5) {
        out->frame = f;
        out->x = x; out->y = y;
        out->x2 = x2; out->y2 = y2;
        out->drag = true;
        return true;
    }
    if (std::sscanf(s.c_str(), "%f,%f@%d", &x, &y, &f) != 3) return false;
    out->frame = f;
    out->x = x;
    out->y = y;
    return true;
}

struct DriveKey {
    int frame = 0;
    int key = 0;
    bool down = false;
    bool up = false;
};

static bool ParseKeySpec(const std::string &s, DriveKey *out) {
    // key[@frame] | key:down@frame | key:up@frame
    std::string body = s;
    int frame = 0;
    const size_t at = body.rfind('@');
    if (at != std::string::npos) {
        frame = std::atoi(body.c_str() + at + 1);
        body.resize(at);
    }
    bool down = true, up = true;
    const size_t colon = body.rfind(':');
    if (colon != std::string::npos) {
        const std::string mode = body.substr(colon + 1);
        if (mode == "down") { down = true; up = false; }
        else if (mode == "up") { down = false; up = true; }
        else if (mode == "hold") { down = true; up = false; }
        else if (mode == "press") { down = true; up = true; }
        else return false;
        body.resize(colon);
    }
    if (body.empty()) return false;
    out->frame = frame;
    out->key = std::atoi(body.c_str());
    out->down = down;
    out->up = up;
    return out->key > 0 || body == "0";
}

int RunDrive(const std::string &pack, const std::string &osName, int frames,
             const std::vector<std::string> &tapSpecs,
             const std::vector<std::string> &keySpecs,
             const std::vector<std::string> &asserts,
             const std::string &saveDir,
             const PortableOptions *portable) {
    // Capture engine output so the run can be asserted deterministically.
    std::vector<std::string> captured;
    SetLogSink([&captured](int, const std::string &msg) { captured.push_back(msg); });
    std::vector<DriveTap> taps;
    for (const std::string &t : tapSpecs) {
        DriveTap tap;
        if (!ParseTap(t, &tap)) {
            Log(kLogError, "bad --tap spec: " + t + " (want x,y@frame)");
            return 1;
        }
        taps.push_back(tap);
    }
    std::vector<DriveKey> keys;
    for (const std::string &spec : keySpecs) {
        DriveKey key;
        if (!ParseKeySpec(spec, &key)) {
            Log(kLogError, "bad --key spec: " + spec + " (want key[@frame] or key:down/up@frame)");
            return 1;
        }
        keys.push_back(key);
    }

    // Single assembly point: EngineContext owns packs/ini/audio/compositor/
    // lua/runner (the CLI host runs the compositor's no-GL stub path).
    auto ctx = std::make_unique<EngineContext>();
    // Portable roots carry their own Save/ and overlay chain; direct-pack runs
    // use --save-dir, then ARTC_SAVE_DIR, or the game directory as last resort.
    const char *env_save = std::getenv("ARTC_SAVE_DIR");
    std::string effective_save = saveDir.empty()
        ? (env_save && *env_save ? std::string(env_save) : std::string())
        : saveDir;
    const bool opened = portable
        ? ctx->OpenPortable(*portable, osName, {})
        : ctx->Open(pack, osName, {}, effective_save);
    if (!opened) {
        Log(kLogError, "OpenChain failed: " +
                           (portable ? portable->root : pack));
        return 1;
    }
    // Stage resolution from the level default (kept in ANDROID on all titles);
    // the osName above only selects framework behavior, not the surface size.
    const int stage_w = ctx->stageW();
    const int stage_h = ctx->stageH();

    Log(kLogInfo, "drive: pack=" + ctx->packs().PackPath() + " os=" + osName + " stage=" +
                      std::to_string(stage_w) + "x" + std::to_string(stage_h) +
                      " frames=" + std::to_string(frames) +
                      " taps=" + std::to_string(taps.size()));

    // Save location = the game directory (next to the pack), like the engine
    // writes system.dat beside root.pfs.
    Log(kLogInfo, "drive: save dir=" + ctx->saveDir());

    // Keep the shared 4-line-per-frame script pace by default. A game whose UI
    // builds a layer batch and positions it with a later lyprop can opt into a
    // larger budget so the create->position burst completes in one frame
    // instead of briefly drawing layers at their default (0,0).
    int script_steps_per_frame = 4;
    if (const char *env_steps = std::getenv("ARTC_SCRIPT_STEPS_PER_FRAME")) {
        const int parsed = std::atoi(env_steps);
        if (parsed > 0) script_steps_per_frame = parsed;
    }
    Log(kLogInfo, "drive: script steps per frame=" +
                      std::to_string(script_steps_per_frame));
    const bool text_yield = [] {
        const char *e = std::getenv("ARTC_TEXT_YIELD");
        return e && *e && std::string(e) != "0";
    }();

    // Boot state lives in the context so a [reset] tag can tear the session
    // down and re-run the boot chain (same as native_activity's GL-loss path).
    auto boot = [&]() {
        if (!ctx->Start()) {
            Log(kLogError, "lua init failed");
            return false;
        }
        // Native [dialog] boxes (name entry / confirm / alert). The CLI host
        // has no keyboard IME, so provide a deterministic default name and
        // accept confirmations. Without this the engine treats the name
        // dialog as dismissed and new-game never reaches the story.
        ctx->lua().SetDialogHandler([](DialogRequest &req) -> bool {
            if (req.has_input) {
                // The game pre-fills its default name in `message` (e.g. 悟);
                // use that so name validation accepts it.
                std::string name = req.message.empty() ? "Sora" : req.message;
                if (const char *env_name = std::getenv("ARTC_DIALOG_NAME"))
                    if (*env_name) name = env_name;
                if (req.textfieldsize > 0 &&
                    name.size() > static_cast<size_t>(req.textfieldsize))
                    name.resize(static_cast<size_t>(req.textfieldsize));
                req.text = name;
            }
            req.accepted = true;
            Log(kLogInfo, "drive: dialog handled input=" +
                              std::to_string(req.has_input) + " confirm=" +
                              std::to_string(req.has_result) + " text=" + req.text);
            return true;
        });
        if (!ctx->BootFramework(/*drain_boot_queue=*/true)) return false;
        return true;
    };
    Compositor &compositor = ctx->compositor();

#if defined(ARTC_HAS_GLES) && !defined(ARTC_SDL_WINDOW)
    // Minimal WSL/Linux EGL/GLES host for artemis-compat: offscreen pbuffer,
    // no window needed (the exact pattern used by the compositor GL tests).
    EGLDisplay egl_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (egl_display == EGL_NO_DISPLAY) {
        Log(kLogError, "eglGetDisplay failed");
        return 1;
    }
    EGLint egl_major = 0, egl_minor = 0;
    if (!eglInitialize(egl_display, &egl_major, &egl_minor)) {
        Log(kLogError, "eglInitialize failed");
        return 1;
    }
    const EGLint egl_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE};
    EGLConfig egl_config = nullptr;
    EGLint egl_configs = 0;
    if (!eglChooseConfig(egl_display, egl_attrs, &egl_config, 1, &egl_configs) ||
        egl_configs < 1) {
        Log(kLogError, "eglChooseConfig failed");
        return 1;
    }
    const EGLint egl_pb[] = {EGL_WIDTH, stage_w, EGL_HEIGHT, stage_h, EGL_NONE};
    EGLSurface egl_surface = eglCreatePbufferSurface(egl_display, egl_config, egl_pb);
    if (egl_surface == EGL_NO_SURFACE) {
        Log(kLogError, "eglCreatePbufferSurface failed");
        return 1;
    }
    const EGLint egl_ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext egl_context = eglCreateContext(
        egl_display, egl_config, EGL_NO_CONTEXT, egl_ctx_attrs);
    if (egl_context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(egl_display, egl_surface, egl_surface, egl_context)) {
        Log(kLogError, "eglCreateContext/MakeCurrent failed");
        return 1;
    }
    compositor.Init(stage_w, stage_h);
    Log(kLogInfo, "drive: EGL/GLES host ready " + std::to_string(stage_w) + "x" +
                      std::to_string(stage_h) + " EGL " + std::to_string(egl_major) +
                      "." + std::to_string(egl_minor));
#endif

#if defined(ARTC_HAS_GLES) && defined(ARTC_SDL_WINDOW)
    // X55 Wayland window path: SDL2 creates the wl_surface and a GLES context;
    // compositor.Draw renders directly into its default framebuffer, then
    // SDL_GL_SwapWindow presents the completed frame.
    SDL_SetHint("SDL_TOUCH_MOUSE_EVENTS", "1");
    if (SDL_Init(0x20u | 0x2000u) != 0) {  // SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER
        Log(kLogError, std::string("SDL_Init failed: ") + SDL_GetError());
        return 1;
    }
    SDL_Joystick *sdl_vpad = nullptr;
#if defined(ARTC_TEST_VIRTUAL_PAD)
    sdl_vpad = VirtualPadTestOpen();
#endif
    SDL_GameController *sdl_pad = nullptr;
    for (int j = 0; j < SDL_NumJoysticks(); ++j) {
        if (SDL_IsGameController(j)) {
            sdl_pad = SDL_GameControllerOpen(j);
            if (sdl_pad) break;
        }
    }
    Log(kLogInfo, std::string("drive: SDL gamepad ") +
                      (sdl_pad ? "opened" : "none") +
                      " virtual_test=" + std::to_string(sdl_vpad ? 1 : 0));
    SDL_GL_SetAttribute(21, 4);  // PROFILE_MASK, PROFILE_ES
    SDL_GL_SetAttribute(17, 2);  // CONTEXT_MAJOR_VERSION
    SDL_GL_SetAttribute(18, 0);  // CONTEXT_MINOR_VERSION
    int window_w = stage_w, window_h = stage_h;
    unsigned int window_flags = 0x2u | 0x4u | 0x1001u;  // OPENGL|SHOWN|FULLSCREEN_DESKTOP
    if (const char *window_spec = std::getenv("ARTC_SDL_WINDOWED")) {
        int w = 0, h = 0;
        if (std::sscanf(window_spec, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
            window_w = w;
            window_h = h;
            window_flags = 0x2u | 0x4u;  // OPENGL|SHOWN, a normal sized WSL window
        }
    }
    SDL_Window *sdl_window = SDL_CreateWindow(
        "artemis-compat GLES", 0x2FFF0000, 0x2FFF0000,
        window_w, window_h, window_flags);
    if (!sdl_window) {
        Log(kLogError, std::string("SDL_CreateWindow failed: ") + SDL_GetError());
        return 1;
    }
    void *sdl_gl = SDL_GL_CreateContext(sdl_window);
    if (!sdl_gl) {
        Log(kLogError, std::string("SDL_GL_CreateContext failed: ") + SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(sdl_window, sdl_gl);
    int swap_interval = 0;
    if (const char *si = std::getenv("ARTC_SWAP_INTERVAL")) {
        swap_interval = std::atoi(si);
        if (swap_interval < 0) swap_interval = 0;
    }
    SDL_GL_SetSwapInterval(swap_interval);
    Log(kLogInfo, "drive: SDL swap_interval=" + std::to_string(swap_interval));
    int sdl_win_w = stage_w, sdl_win_h = stage_h;
    SDL_GetWindowSize(sdl_window, &sdl_win_w, &sdl_win_h);
    const float sdl_scale = std::min(
        static_cast<float>(sdl_win_w) / stage_w,
        static_cast<float>(sdl_win_h) / stage_h);
    const int sdl_view_w = std::max(1, static_cast<int>(stage_w * sdl_scale));
    const int sdl_view_h = std::max(1, static_cast<int>(stage_h * sdl_scale));
    const int sdl_view_x = (sdl_win_w - sdl_view_w) / 2;
    const int sdl_view_y = (sdl_win_h - sdl_view_h) / 2;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(sdl_view_x, sdl_view_y, sdl_view_w, sdl_view_h);
    {
        GLint vp[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, vp);
        Log(kLogInfo, std::string("drive: SDL GL version=") +
                          reinterpret_cast<const char *>(glGetString(GL_VERSION)) +
                          " renderer=" +
                          reinterpret_cast<const char *>(glGetString(GL_RENDERER)) +
                          " viewport=" + std::to_string(vp[0]) + "," +
                          std::to_string(vp[1]) + "," + std::to_string(vp[2]) +
                          "," + std::to_string(vp[3]) + " win=" +
                          std::to_string(sdl_win_w) + "x" +
                          std::to_string(sdl_win_h));
    }
    compositor.Init(stage_w, stage_h);
    Log(kLogInfo, "drive: SDL Wayland/OpenGL ES window ready " +
                      std::to_string(stage_w) + "x" + std::to_string(stage_h));
#endif

    if (!boot()) return 1;

    // Session pointers are re-fetched after every boot (a [reset] recreates
    // them); the compositor itself survives resets.
    LuaEngine *lua = &ctx->lua();
    AsbRunner *runner = &ctx->runner();
    auto refresh_session = [&]() {
        lua = ctx->Started() ? &ctx->lua() : nullptr;
        runner = ctx->Started() ? &ctx->runner() : nullptr;
    };
    // ---- frame loop (mirrors native_activity.cpp EngineThreadMain) ----
#if defined(ARTC_SDL_WINDOW)
    auto perf_last = std::chrono::steady_clock::now();
    int perf_last_frame = 0;
    bool mouse_down_prev = false;
    bool pad_click_prev = false;
    float pad_cursor_x = stage_w * 0.5f, pad_cursor_y = stage_h * 0.5f;
    auto pad_last_time = std::chrono::steady_clock::now();
    double pad_combo_hold = 0.0;
    int pad_key_prev[5] = {0, 0, 0, 0, 0};
    X55FpsShmWriter fps_shm;  // no-op unless X55_FPS_SHM is set by x55-run
#endif
    bool waited = false;
    int engages = 0;
    // Headless WSL runs otherwise execute 100k+ frames/sec, so real-time
    // timed waits never expire. Opt-in pacing keeps the harness clock aligned.
    int frame_sleep_ms = 0;
    if (const char *s = std::getenv("ARTC_FRAME_SLEEP_MS"))
        frame_sleep_ms = std::atoi(s);
    // Drain the enqueueTag queue at a command boundary (after each script
    // command AND after input-dispatched calllua). The original engine
    // processes the queue right after every command; a queued "wait" (from
    // eqwait) engages the wait here, which stops further draining.
    auto drain = [&]() {
        if (lua && runner) runner->DrainQueuedTags(*lua);
    };
    for (int frame = 0; frame < frames; ++frame) {
        const auto frame_t0 = std::chrono::steady_clock::now();
#if defined(ARTC_SDL_WINDOW)
        fps_shm.set_host_ticks(static_cast<uint64_t>(frame));
#endif
        // 0) [reset] tag → engine reboot (re-run the boot chain)
        if (lua && lua->ConsumeResetRequest()) {
            Log(kLogInfo, "drive: reset requested; re-running boot chain");
            boot();
            refresh_session();
            waited = false;
        }
        if (lua && lua->ConsumeExitRequest()) {
            Log(kLogInfo, "drive: exit requested; stopping");
            break;
        }
        // 1) scheduled taps: mobile touch model = key 1 down/up + click.
        // A drag spec (x1,y1,x2,y2@frame) drives BeginDrag/DragMove/EndDrag.
        for (const DriveTap &tap : taps) {
            const int at = tap.frame < 0 ? 1 : tap.frame;  // negative = boot-time tap
            if (at != frame) continue;
            if (tap.drag) {
                lua->SetMousePoint(tap.x, tap.y);
                lua->SetTouchCount(1);
                lua->PushKeyDown(1);
                lua->BeginDrag(tap.x, tap.y);
                const int steps = 8;
                for (int s = 1; s <= steps; ++s) {
                    const float px = tap.x + (tap.x2 - tap.x) * s / steps;
                    const float py = tap.y + (tap.y2 - tap.y) * s / steps;
                    lua->SetMousePoint(px, py);
                    lua->DragMove(px, py);
                }
                lua->SetTouchCount(0);
                lua->EndDrag();
                lua->PushKeyUp(1);
                Log(kLogInfo, "drive: drag (" + std::to_string(tap.x) + "," +
                                  std::to_string(tap.y) + ") -> (" +
                                  std::to_string(tap.x2) + "," +
                                  std::to_string(tap.y2) + ") @ frame " +
                                  std::to_string(frame));
            } else {
                lua->SetMousePoint(tap.x, tap.y);
                lua->SetTouchCount(1);
                lua->PushKeyDown(1);
                lua->PushKeyUp(1);
                lua->SetTouchCount(0);
                lua->ClickAt(tap.x, tap.y);
                Log(kLogInfo, "drive: tap (" + std::to_string(tap.x) + "," +
                                  std::to_string(tap.y) + ") @ frame " +
                                  std::to_string(frame));
            }
            drain();   // click handler may enqueue (estag call etc.)
        }
        for (const DriveKey &key : keys) {
            if (key.frame != frame || !lua) continue;
            if (key.down) lua->PushKeyDown(key.key);
            if (key.up) lua->PushKeyUp(key.key);
            Log(kLogInfo, "drive: key " + std::to_string(key.key) +
                              (key.down && key.up ? " press" :
                               key.down ? " down" : " up") +
                              " @ frame " + std::to_string(frame));
            drain();
        }

#if defined(ARTC_SDL_WINDOW)
        // Real mouse/touch click path for interactive play. Sway/Wayland
        // delivers SDL pointer state in window pixels; map it through the
        // letterboxed 4:3 viewport into stage coordinates.
        SDL_PumpEvents();
        int wmx = 0, wmy = 0;
        unsigned int mouse_buttons = SDL_GetMouseState(&wmx, &wmy);
        const float smx = (wmx - sdl_view_x) * static_cast<float>(stage_w) / sdl_view_w;
        const float smy = (wmy - sdl_view_y) * static_cast<float>(stage_h) / sdl_view_h;
        const bool in_view = wmx >= sdl_view_x && wmy >= sdl_view_y &&
                             wmx < sdl_view_x + sdl_view_w &&
                             wmy < sdl_view_y + sdl_view_h;
        const bool mouse_down_now = (mouse_buttons & 1u) != 0;
        if (mouse_down_now && !mouse_down_prev && lua && in_view &&
            smx >= 0.0f && smy >= 0.0f && smx < stage_w && smy < stage_h) {
            // Match the working scheduled-tap predecessor state: pointer at
            // stage centre, then move onto the button in the click frame.
            lua->SetMousePoint(stage_w * 0.5f, stage_h * 0.5f);
            lua->SetMousePoint(smx, smy);
            lua->SetTouchCount(1);
            lua->PushKeyDown(1);
            lua->PushKeyUp(1);
            lua->SetTouchCount(0);
            lua->ClickAt(smx, smy);
            Log(kLogInfo, "drive: mouse click stage(" + std::to_string(smx) + "," +
                              std::to_string(smy) + ") window(" +
                              std::to_string(wmx) + "," + std::to_string(wmy) + ")");
            drain();
        }
        mouse_down_prev = mouse_down_now;
#endif

#if defined(ARTC_SDL_WINDOW)
        if (sdl_pad || sdl_vpad) {
#if defined(ARTC_TEST_VIRTUAL_PAD)
            if (sdl_vpad)
                VirtualPadTestStep(sdl_vpad, frame, pad_cursor_x, pad_cursor_y);
#endif
            auto pad_btn = [&](int b) -> int {
                int r = 0;
                if (sdl_pad) r |= SDL_GameControllerGetButton(sdl_pad, b);
                if (sdl_vpad) r |= SDL_JoystickGetButton(sdl_vpad, b);
                return r;
            };
            auto pad_axis = [&](int a) -> int {
                int v = 0;
                if (sdl_pad) v = SDL_GameControllerGetAxis(sdl_pad, a);
                if (sdl_vpad && !v) v = SDL_JoystickGetAxis(sdl_vpad, a);
                return v;
            };
            const int lx = pad_axis(0), ly = pad_axis(1);
            const int dxb = pad_btn(14) - pad_btn(13);
            const int dyb = pad_btn(12) - pad_btn(11);
            float dx = dxb ? static_cast<float>(dxb) : lx / 32768.0f;
            float dy = dyb ? static_cast<float>(dyb) : ly / 32768.0f;
            if (dx > -0.15f && dx < 0.15f) dx = 0.0f;
            if (dy > -0.15f && dy < 0.15f) dy = 0.0f;
            const auto pad_now = std::chrono::steady_clock::now();
            double dts = std::chrono::duration<double>(pad_now - pad_last_time).count();
            pad_last_time = pad_now;
            // Movement is pixels/second, independent of render FPS.
            dts = std::max(0.0, std::min(dts, 0.1));
            const float kPadSpeed = 520.0f;
            if ((dx != 0.0f || dy != 0.0f) && lua) {
                pad_cursor_x = std::max(0.0f, std::min(stage_w - 1.0f,
                    pad_cursor_x + dx * kPadSpeed * static_cast<float>(dts)));
                pad_cursor_y = std::max(0.0f, std::min(stage_h - 1.0f,
                    pad_cursor_y + dy * kPadSpeed * static_cast<float>(dts)));
                lua->SetMousePoint(pad_cursor_x, pad_cursor_y);
            }
            const bool pad_click = (pad_btn(0) || (pad_btn(6) && !pad_btn(4))) != 0;
            if (pad_click && !pad_click_prev && lua) {
                lua->SetMousePoint(stage_w * 0.5f, stage_h * 0.5f);
                lua->SetMousePoint(pad_cursor_x, pad_cursor_y);
                lua->SetTouchCount(1);
                lua->PushKeyDown(1);
                lua->PushKeyUp(1);
                lua->SetTouchCount(0);
                lua->ClickAt(pad_cursor_x, pad_cursor_y);
                Log(kLogInfo, "drive: pad click (" +
                                  std::to_string(pad_cursor_x) + "," +
                                  std::to_string(pad_cursor_y) + ")");
                drain();
            }
            pad_click_prev = pad_click;
            // Face/shoulder buttons feed the game's own native key handlers:
            // B=ESC/back, X=message-window hide, Y=backlog, LB=QSAVE, RB=QLOAD.
            if (lua) {
                static const int kPadKeyBtn[5] = {1, 2, 3, 9, 10};
                static const int kPadKeyId[5] = {27, 8, 38, 115, 39};
                for (int i = 0; i < 5; ++i) {
                    const bool down = pad_btn(kPadKeyBtn[i]) != 0;
                    if (down != (pad_key_prev[i] != 0)) {
                        if (down) lua->PushKeyDown(kPadKeyId[i]);
                        else lua->PushKeyUp(kPadKeyId[i]);
                        pad_key_prev[i] = down ? 1 : 0;
                    }
                }
            }
            // SELECT+START held for 0.6s is the unified emergency exit chord
            // (peripheral-level only; game menus remain untouched).
            if (pad_btn(4) && pad_btn(6)) {
                pad_combo_hold += dts;
                if (pad_combo_hold >= 0.6) {
                    Log(kLogInfo, "drive: gamepad SELECT+START -> exit");
                    break;
                }
            } else {
                pad_combo_hold = 0.0;
            }
        }
#endif

        // 2) per-frame Lua work (framework vsync polls keys / drives loops)
        lua->RunEnterFrame();

        // 3) click-wait transitions (e:tag @ / p / rp / clickwait ↔ tap)
        const bool w = lua->IsWaiting();
        if (w && !waited) {
            ++engages;
            Log(kLogInfo, "drive: click-wait engaged @ frame " +
                              std::to_string(frame));
        } else if (!w && waited) {
            Log(kLogInfo, "drive: click-wait released @ frame " +
                              std::to_string(frame));
        }
        waited = w;

        // 4) step the native script runner (env-tunable; default 4 lines/frame)
        if (!w && runner && runner->Loaded() && !runner->Halted()) {
            for (int n = 0; n < script_steps_per_frame && runner->Loaded() && !runner->Halted(); ++n) {
                if (std::getenv("ARTC_STEP_TRACE")) {
                    const AsbLine &ln = runner->Current();
                    Log(kLogInfo, std::string("step pc=") +
                                      std::to_string(runner->CurrentIndex()) +
                                      " src# " + std::to_string(ln.lineno) +
                                      ": " +
                                      (ln.is_label ? "*" + ln.command
                                                   : "[" + ln.command + "]"));
                }
                // Lua may jump/call/return while the instruction runs.
                const uint64_t text_before = compositor.TextSerial();
                runner->ExecuteLine(*lua);
                // command-boundary queue processing (estag call chains)
                drain();
                // One line may print/refill a whole text row. End the frame
                // here so a page's rows are not all rasterized in one frame
                // and the per-glyph text_in clock does not start before the
                // heavy frame has finished.
                if (text_yield && compositor.TextSerial() != text_before) break;
                if (lua && lua->IsWaiting()) break;
            }
        } else if (!w && lua && lua->HasQueuedTag()) {
            // runner not loaded yet: still process the boot estag chain.
            drain();
        }

        // 5) advance [lytween] / [trans] animations to this frame's time
        if (lua) compositor.Update(lua->NowMs());

#if defined(ARTC_HAS_GLES)
        // Real GLES2 compositing path; glFinish serializes the GPU work so
        // the wall-clock frame rate measures completed frames rather than
        // queued commands.
#if defined(ARTC_SDL_WINDOW)
        // Make sure Draw() captures the SDL default framebuffer (not a
        // leftover offscreen binding) as its presentation target.
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        // Clear the whole 16:9 output, then expose the 4:3 stage as a
        // letterboxed viewport. Draw() captures and restores this viewport
        // for its final screen quad, so the 1024x768 stage scales to 960x720.
        glViewport(0, 0, sdl_win_w, sdl_win_h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glViewport(sdl_view_x, sdl_view_y, sdl_view_w, sdl_view_h);
#endif
        compositor.Draw();
#if defined(ARTC_SDL_WINDOW)
        glFinish();
        SDL_GL_SwapWindow(sdl_window);
        fps_shm.note_presented();
#else
        glFinish();
#endif
#endif

        // 6) layer tracing: every layer's effective rect, once each
        compositor.DumpRects();

        // 7) clear per-frame input edges
        lua->EndFrame();
        {
            const double fms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - frame_t0).count();
            if (std::getenv("ARTC_TEXT_TRACE") && fms >= 25.0)
                Log(kLogInfo, "slowframe frame=" + std::to_string(frame) +
                                  " ms=" + std::to_string((int)fms));
        }
#if defined(ARTC_SDL_WINDOW)
        if (frame - perf_last_frame >= 300) {
            auto now = std::chrono::steady_clock::now();
            double sec = std::chrono::duration<double>(now - perf_last).count();
            Log(kLogInfo, "drive: perf frames=" +
                              std::to_string(frame - perf_last_frame) +
                              " ms=" + std::to_string(static_cast<int>(sec * 1000.0)) +
                              " fps=" + std::to_string(static_cast<int>((frame - perf_last_frame) / sec)));
            std::printf("BENCH frames=%d ms=%d fps=%d end_frame=%d\n",
                        frame - perf_last_frame,
                        static_cast<int>(sec * 1000.0),
                        static_cast<int>((frame - perf_last_frame) / sec), frame);
            std::fflush(stdout);
            perf_last = now;
            perf_last_frame = frame;
        }
#endif
        if (frame_sleep_ms > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(frame_sleep_ms));
    }

    Log(kLogInfo, "drive: end frames=" + std::to_string(frames) +
                      " click-waits engaged=" + std::to_string(engages));
    SetLogSink(nullptr);
    int rc = 0;
    for (const std::string &want : asserts) {
        bool found = false;
        for (const std::string &line : captured)
            if (line.find(want) != std::string::npos) { found = true; break; }
        if (!found) {
            Log(kLogError, "assert not reached: " + want);
            rc = 1;
        }
    }
    for (const std::string &line : captured)
        if (line.find("ERROR") != std::string::npos) { rc = rc ? rc : 2; break; }
    return rc;
}

} // namespace artc
