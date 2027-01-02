# Artemis portable runtime — engine-side resource contract

This document describes the engine-side half of the cross-engine portable
layout. The launcher owns platform detection, patch selection and process
arguments; the engine owns resource resolution, overlay priority and save
isolation. No platform checks belong in the Lua/ASB interpreters.

## Directory layout

```text
<root>/
├── Game/                    original game directory (read-only)
├── Save/                    player saves
└── Patches/                 optional
    ├── common/              shared patches
    ├── windows/             Windows patches
    ├── macos/               macOS patches
    └── linux/
        └── x55/             X55 device patches
```

Effective priority, lowest to highest:

```text
Game → common → <platform> → <platform>/<device>   (later wins)
```

`Game/` is the base: it holds the original `*.pfs` chain (including its
`.000`…`.063` volumes) and any loose resources beside the pack. Patch layers
are host overlay directories. For any logical resource name, the engine looks
for the file in the overlay layers first (highest layer first), then in the
PFS chain (highest volume first), then in the loose files beside the base
pack. A patch layer therefore overrides both base-pack entries and base-pack
patch volumes.

## C++ API

Declared in `src/pack/portable_layout.h`, `src/pack/pack_manager.h` and
`src/core/engine_context.h`.

```cpp
#include "core/engine_context.h"
#include "pack/portable_layout.h"

artc::PortableOptions options;
options.root = "/absolute/path/游戏 名称"; // UTF-8; absolute recommended
options.platform = "linux";                // launcher-selected
options.device = "x55";                    // launcher-selected; empty = none
// optional:
// options.patch_dirs = {"Patches/common", "Patches/linux", "Patches/linux/x55"};
// options.save_dir = "/writable/elsewhere/Save";
// options.game_dir = "/readonly/Game";

artc::EngineContext ctx;
if (!ctx.OpenPortable(options, "windows")) {
    // Log already states the concrete reason (missing Game, bad patch layer,
    // Save inside Game, pack open failure, …).
    return 1;
}
// ctx.portableLayout() exposes the effective layers for host diagnostics.
ctx.Start();
ctx.BootFramework();
```

Behaviour:

- `PortableLayout::Discover` resolves `root`/`Game`/`Save`/patch paths to
  lexically normal absolute UTF-8 paths and creates `Save/` if needed. It
  fails loudly when `root` or `Game` is missing, when `Save` is inside
  `Game`, when a platform/device token contains a path separator, or when an
  explicitly listed patch directory is missing.
- When `patch_dirs` is empty, existing `Patches/common`,
  `Patches/<platform>` and `Patches/<platform>/<device>` directories are used.
  When `patch_dirs` is non-empty, that exact launcher order is used; entries
  are absolute or relative to `<root>`. Duplicate layers are rejected.
- `EngineContext::OpenPortable` opens `<Game>/<*.pfs|root.pfs>` with the
  overlay list and sets the Lua/audio save directory to `<root>/Save` (or the
  explicit `save_dir`). It refuses to reuse an already-open context.
- `PackManager::Overlays()` lists the active overlay layers;
  `PackManager::ReadWithOrigin(name, out, &origin)` and
  `PackManager::OriginOf(name)` report `overlay:<label>`, `pfs:<path>` or
  `loose:<path>`.
- `Game/` is only read. The engine never passes `Game/` as a save directory;
  `Save/` is validated to be outside it.

### Path rules

- All strings exchanged with the engine are UTF-8. On Windows, pack reads and
  save writes go through `std::filesystem::u8path`/wide APIs so Chinese,
  Japanese, spaces and absolute paths work; POSIX uses UTF-8 directly.
- Once opened, the layout stores absolute paths; subsequent reads and saves
  do not depend on the current working directory.
- Moving the entire portable directory and reopening it from another working
  directory preserves overlays and saves. `Game/` remains byte-identical.
- Multiple `EngineContext` instances in one process own independent pack
  managers, Lua states and save directories.

## CLI harness

`artc drive` accepts either the historical direct pack path or a portable root:

```sh
artc drive --portable-root "/path/游戏 名称" \
    --platform linux --device x55 \
    --frames 3000 --tap 500,500@1000
```

Options:

- `--portable-root DIR`
- `--platform windows|macos|linux` (defaults to `--os`)
- `--device NAME` (optional)
- `--patch DIR` (repeatable; when present replaces conventional discovery)
- `--game-dir DIR` and `--save-dir DIR` (optional overrides)
- existing `--os`, `--frames`, `--tap`, `--journey`, `--assert`
- `--key KEY[@frame]`, `--keydown KEY[@frame]`, `--keyup KEY[@frame]` —
  inject key press / hold-start / release through the normal host
  `InputState` path (so `setonpush`, `keyconfig` roles and Ctrl-skip behave
  as they do for a real keyboard). A bare `--key` sends down+up on the same
  frame; `@frame` defaults to the first frame when omitted.

The old form `artc drive <pack> ...` is unchanged.

`ARTC_FRAME_SLEEP_MS=<n>` optionally paces the headless harness so real-time
`wait`/`trans` timers advance like a real host; it is not used by native
hosts.

### SDL/GLES and X55 harness options

When built with `-DARTC_GRAPHICS_BACKEND=GLES` and the host GLES target
(`ARTC_SDL_WINDOW` defined by `system_gles_arm64.cmake` on X55), `artc drive`
creates a real SDL2 Wayland/OpenGL ES window and reads real mouse and
controller state. Relevant environment options:

- `ARTC_SDL_WINDOWED=WxH` — normal window instead of fullscreen desktop.
- `ARTC_SWAP_INTERVAL=0|1` — pass to `SDL_GL_SetSwapInterval`; default 0.
- `ARTC_FRAME_SLEEP_MS=n` — optional extra per-frame sleep (test pacing only;
  combined with vsync it lowers measured FPS).
- `ARTC_SCRIPT_STEPS_PER_FRAME=n` — raise the per-frame script line budget;
  default 4.
- `ARTC_TEXT_YIELD=1` — yield after a text update so glyph timing starts on
  the following frame.
- `X55_FPS_SHM=<path>` — publish the real presented count after
  `SDL_GL_SwapWindow` via `src/cli/x55_fps_shm.hpp`; the platform owns the HUD.
  No HUD is created by the engine.

### Layer-shader compatibility

PC layer effects in legacy D3D9 FX form (`texture` globals, `sampler_state`,
`void ps(..., out float4 result : COLOR0)`, `technique`) are normalized to
self-contained ESSL 1.00 before compilation; register-style
`sampler2D ... : register(sN)` sources remain supported. The common D3D11
shape (`cbuffer`, `Texture2D`/`SamplerState`, `texture.Sample(sampler, uv)`,
struct `TEXCOORD` inputs, return-style `SV_TARGET` entry) is also normalized;
unsupported reflection/storage forms and malformed shaders are rejected with
a specific `layer shader translate [id] failed: ...` diagnostic and the
built-in shader remains the fallback; compile/link errors also include the
shader id. `[trans]` honors `type` (0 cut, 1 fade, 2 rule) and `input`
(0 never, 1 default click/skip, 2 only while skipping). See
`docs/shader-compat-analysis.md` for the failure map and test coverage.

### Checkpoint, history and layer-image extensions

- ARCV checkpoints are written at version **4**: version 3 added native
  backlog history/config; version 4 adds an optional logical BGM record
  (resolved file, loop, target gain/pan) restored before `onLoad`. Versions 2
  and 3 still decode with empty default backlog/audio records. SE, voice,
  finish handlers and playback position are script/backend-owned; see
  `docs/audio-state-analysis.md`.
- BOWG `saveg.dat` read-node sets are imported only for compiled `.asb`
  scripts (native 0-based node index → compiled source line) when no
  `aread_compat.dat` exists; text `.iet` sets are skipped. `saveg.dat` is
  never rewritten; imported history is persisted in `aread_compat.dat`.
- `[lyc mask=]` composes a same-size grayscale mask's red channel into image
  alpha; `[lyedit mode=negative|gray|sepia|add|multiply|blend]` applies
  stackable CPU pixel edits. Both replay through ARCV. Headless hosts record
  the state but cannot composite pixels; real GLES hosts do.

## Logging and provenance

`OpenPortable` logs the resolved paths once:

```text
portable: root=...</root> game=.../Game save=.../Save platform=linux device=x55
portable: layer[0]=Game path=.../Game read-only
portable: layer[1]=common path=.../Patches/common read-only
portable: layer[2]=linux path=.../Patches/linux read-only
portable: layer[3]=linux/x55 path=.../Patches/linux/x55 read-only
engine: pack=.../Game/root.pfs os=windows stage=1920x1080
engine: save dir=.../Save
engine: overlay[0]=common path=.../Patches/common
```

Set `ARTC_RESOURCE_TRACE=1` to log each resolved resource:

```text
resource: system/first.iet -> pfs:.../Game/root.pfs
resource: data.txt -> overlay:linux/x55
```

`PackManager::OriginOf` provides the same source string programmatically.

## Verification

`tests/portable_regressions.cpp` (40th ctest target) builds synthetic packs
and covers:

- conventional and explicit layer order, origin, PFS fallback, traversal
  rejection and overlay font discovery;
- Unicode/space absolute paths from a different current directory;
- boot, save into `Save/`, byte-identical `Game/` snapshot;
- moving the whole portable root and reopening it;
- two simultaneous `EngineContext` and `PackManager` instances with distinct
  resources and saves.

Run:

```sh
cmake -S . -B build -G Ninja -DARTC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

## Current limits

- Patch layers are loose-file directories. A whole replacement `.pfs` inside
  `Patches/` is not mounted as a new pack chain; put overridden resources in
  the layer at their logical names.
- The engine does not discover/install launchers, extract archives, watch
  files for changes, or decide platform/device policy. Those remain launcher
  responsibilities.
- Only read-only overlay resolution is provided; a host-owned writable VFS
  is not part of this branch.
