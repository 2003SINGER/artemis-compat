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

## Open coordination points

- The Mac host's current direct-pack open call must be switched to
  `OpenPortable` (or to the existing `Open` overload with explicit
  `save_dir` + overlays) by the Mac owner.
- If the Mac launcher needs a non-default patch order, it must pass the
  explicit `patch_dirs`; engine auto-discovery only covers the conventional
  `Patches/common` and `Patches/macos` names.
- Fullscreen/mouse/gamepad behaviour and `.app` packaging remain owned by the
  Mac host, not by the portable resource layer.
