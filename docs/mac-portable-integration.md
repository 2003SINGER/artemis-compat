# Mac host integration for the portable Artemis runtime

This note is the contract for the macOS launcher owner. The Mac GUI and
`.app` packaging are not part of this branch; this branch supplies the
engine-side resource/save API and the `artc` test harness.

## What the Mac launcher should pass

Use the portable root as the single unit. Resolve paths from the `.app`
parent (or the launcher's own directory), not from the current working
directory:

```text
<root>/
  Game/          original game directory (read-only)
  Save/          player saves
  Patches/
    common/
    macos/
```

For macOS the launcher selects `platform = "macos"`. A device layer is empty
unless a specific Mac device profile exists. If the launcher needs an
explicit patch order, it passes the ordered list of absolute directories
(or directories relative to `<root>`) in `PortableOptions::patch_dirs`;
otherwise the engine uses:

```text
Game → common → macos
```

The launcher should verify that the host bundle and engine build can run
the game before starting it. Missing required patches, a version mismatch or
a host capability failure should be reported by the launcher with a concrete
reason and stop.

## Calling the engine

```cpp
#include "core/engine_context.h"
#include "pack/portable_layout.h"

artc::PortableOptions o;
o.root = root_utf8_absolute;      // UTF-8, absolute path
o.platform = "macos";             // chosen by the Mac launcher
// o.patch_dirs = { ... };        // optional explicit launcher order
// o.save_dir = ...;              // optional; default <root>/Save

artc::EngineContext ctx;
if (!ctx.OpenPortable(o, "macos")) return 1;
if (!ctx.Start()) return 2;
if (!ctx.BootFramework()) return 3;
```

The existing Mac host can keep its SDL/window/compositor lifecycle; only the
resource/save setup changes from a direct pack path to `OpenPortable`.

The engine logs the actual effective layers and save directory:

```text
portable: root=... game=.../Game save=.../Save platform=macos device=(none)
portable: layer[0]=Game path=.../Game read-only
portable: layer[1]=common path=.../Patches/common read-only
portable: layer[2]=macos path=.../Patches/macos read-only
engine: save dir=.../Save
```

For per-file diagnostics set `ARTC_RESOURCE_TRACE=1`; each read reports
`overlay:<layer>`, `pfs:<pack>` or `loose:<path>`.

## Rules and guarantees

- `Game/` is never written to. `Save/` is required to be outside `Game/`.
- Paths are UTF-8 and absolute after discovery; CWD changes after open do not
  affect reads or saves. Spaces and Chinese/Japanese directory names work.
- Overlay order is `Game → common → platform → device`; later layers win.
  Patch resources live at their logical names inside each layer.
- Multiple `EngineContext` instances in one process keep separate packs,
  Lua states and saves.
- Moving the complete portable directory and reopening it from another CWD
  preserves layers and saves; `Game/` remains unchanged.

## Validation on macOS

The repository test suite includes a synthetic portable regression target;
run it with the Mac build:

```sh
cmake -S . -B build -G Ninja -DARTC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure -R portable_regressions
```

For an interactive engine check, the CLI harness can open a portable root:

```sh
build/artc drive --portable-root "/path/游戏 名称" \
  --platform macos --frames 1200 --save-dir "/path/保存 目录"
```

Verify title, story advance, save, restart/load, exit, and that `Game/`
contains no new files. Check the layers/save log lines and, for a sample
resource, the `ARTC_RESOURCE_TRACE=1` source.

### Test matrix and platform limits

These are the expected counts and known gaps for a macOS validation run.
They are written from Linux/cross-compile review, not from a macOS run.

- **Default standalone build:** graphics `AUTO` resolves to `HEADLESS` and
  audio `AUTO` resolves to `NULL` on macOS desktop. Expect 43 CTest targets
  on a clean tree; a Homebrew `ffmpeg` CLI adds
  `video_decoder_regressions` (+1), and an explicit
  `-DARTC_AUDIO_BACKEND=APPLE` adds `apple_audio_regressions` (+1).
  `ctest -N` is authoritative.
- **Case-insensitive APFS:** `host_vfs_regressions` detects the test volume.
  On a case-insensitive volume it gates only the index-only stale-window
  assertion; all case-spelling assertions should pass because `LookupFs`
  now resolves the indexed spelling when `fs::equivalent` confirms it is the
  same object. Verified on ext4 (43/43) and on an NTFS mount used as an
  APFS proxy (only the two permission assertions fail, which require a
  non-root Unix permission model). Real APFS remains for the operator to run.
- **Mac dev host:** `ARTC_BUILD_MAC_HOST` defaults to `ON` for a Darwin
  standalone build and builds `artemis-mac`, a dev Cocoa/OpenGL host that
  still opens a pack directly instead of calling `OpenPortable`. For the
  portable-layout validation pass `-DARTC_BUILD_MAC_HOST=OFF`; `artemis-mac`
  can at most serve as a desktop-GL smoke host.
- **Desktop GL via CGL:** `-DARTC_TEST_CGL=ON` adds
  `compositor_regressions` (CTest) and the `emote_preview` tool (not a
  CTest). It needs a GUI/WindowServer session; `kCGLPFAAccelerated` can fail
  over SSH/CI. It covers the coverage glyph shader's fill/outline pixels,
  but not `TextMetricsForLayer` or the real `-medium` fallback load log.
  When `ARTC_AUDIO_BACKEND=APPLE` is also selected, both CGL targets carry
  the AVFoundation/CoreAudio/AudioToolbox/Foundation frameworks because they
  recompile `ARTC_CORE_SOURCES` (which then includes `audio_apple.mm`).
- **GLES/ANGLE coverage:** `font_style_regressions` is built only with
  `ARTC_TEST_GLES` (needs ANGLE or `ARTC_GLES_TARGET`); the default macOS
  build does not have it. Without ANGLE the real-GL text metrics/font-style
  inheritance path is not exercised, though the headless
  `font_layout_regressions` covers the fallback candidate order/resolver.
- **Apple audio:** `ARTC_AUDIO_BACKEND=APPLE` needs a working CoreAudio
  output device for `apple_audio_regressions`. It is independent of CGL;
  either run it in a separate headless build or use the fixed combined CGL
  build.

### Final test infrastructure and X55 BGM audit (`1ec75b3`, `65544af`)

These follow-ups combine Linux/WSL x86-64 GLES test infrastructure with the
X55 ART-05 real-play/BGM audit. The test-matrix counts below were measured on
Linux/WSL x86-64, not on the X55 device. **macOS impact: none** — the macOS
runtime/build rules, CGL/ANGLE/Apple-audio notes above, and the default Mac
headless target count (43) are unchanged. Real macOS validation still remains
pending for the operator.

- **`1ec75b3` (test-only):** desktop GLES test builds now use a test-only
  `artemis_core_test_headless` (host renderer/audio mock, `ARTC_HEADLESS=1`)
  for backend-independent logic suites, while `compositor_regressions`,
  `font_style_regressions`, `emote_regressions` and the Apple/SDL audio suites
  keep the real selected-backend core. Linux GLES builds discover system Mesa
  EGL/GLES2 by default when `ARTC_GLES_TARGET` is unset, and
  `session_pause_regressions` is built in GLES runs. This fixes the five former
  GLES failures (mock text homing in `runtime_regressions`; missing EGL
  contexts in `compositor_index_regressions` and the three `emote_*` suites).
  Verified on Linux/WSL x86-64: headless 43/43 (NULL audio), headless + SDL 44/44,
  GLES + NULL 45/45, GLES + SDL 46/46. These are not macOS CGL/GLES runs.
- **`65544af` (docs):** records the X55 ART-05 BGM audit and the full
  Linux/WSL x86-64 GLES test environment. The audit found all 13 BGM entries
  in `root.pfs.001`; all 5
  requested BGM tracks resolved there with 0 audio warnings, while a base-only
  layout hid 6 audio files. This is an X55 TEST deployment/layout finding, not
  a product-code change; it does not alter the Mac candidates or the pending
  macOS validation status.

## Open coordination points

- The Mac host's current direct-pack open call must be switched to
  `OpenPortable` (or to the existing `Open` overload with explicit
  `save_dir` + overlays) by the Mac owner.
- If the Mac launcher needs a non-default patch order, it must pass the
  explicit `patch_dirs`; engine auto-discovery only covers the conventional
  `Patches/common` and `Patches/macos` names.
- Fullscreen/mouse/gamepad behaviour and `.app` packaging remain owned by the
  Mac host, not by the portable resource layer.
