# Verification report — portable runtime, P0–P4

**Branch:** `feat/portable-runtime` (based on `feat/alreadyread-and-pf8-diff`
`90cb9ff`, itself `x55/main` + six alreadyread/PF8 commits).

**Code commits covered:** `5f5fae2`, `8da024b`, `8948ad3`, `462bf67` (plus
this documentation commit).

All game references in this report use anonymous IDs. Commercial resources
and screenshots are not in the repository; screenshots were analyzed locally
as pixels and deleted.

## Build and test matrix

| Target | Build | Result |
|---|---|---|
| WSL x86-64 headless | `cmake -S . -B build -G Ninja -DARTC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release` | build OK; **40/40 ctest** |
| WSL ARM64 cross, GLES/SDL | `-DCMAKE_SYSTEM_PROCESSOR=aarch64`, aarch64 gcc/g++, `-DARTC_GRAPHICS_BACKEND=GLES -DARTC_GLES_TARGET=system_gles -DARTC_ENABLE_FFMPEG=OFF`, `CMAKE_PROJECT_INCLUDE=<system_gles_arm64.cmake>` | `artc` sha256 `df4acfa9…`; links `libSDL2-2.0.so.0`, `libmali.so.1` |
| X55 ROCKNIX | binary deployed to `/storage/x55-port-tests/artemis-portable-20270102/` | real Wayland/SDL/Mali run (below) |

Reproduce the WSL suite:

```sh
cmake -S . -B build -G Ninja -DARTC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

`portable_regressions` is ctest target #5 (40 total). It covers overlay
precedence/origin, explicit patch order, traversal rejection, Unicode/space
absolute paths from another CWD, read-only `Game/`, moved roots, Save
isolation, and two simultaneous engine/pack instances.

## P0/P2 synthetic coverage added

- `engine_context_regressions`: unified boot queue order (direct estag call +
  three queued calls before `system_starting`), `e:convertEncoding`
  (UTF-8↔CP932 raw bytes, auto-detect, unknown encoding passthrough),
  persistent-variable defaults and managed `s.*` keys, Windows/Android stage
  selection.
- `alreadyread_regressions`: macro print attributes to the caller line (not
  the next line); a page mixing unread then read prints still stops command
  skip; existing cross-process persistence/corruption/isolation cases remain.
- `runtime_regressions`: `autoskip_disable` cancels active auto + command
  skip while retaining permission bits; refused hover is retried before a
  cursor-sync click; existing click/rollover, wait-announce and auto tests
  remain.
- `portable_regressions`: as above.

## WSL real-resource results

| Sample | Observed | Result |
|---|---|---|
| ART-01 | Boot reaches language/title initialization; `estag03/estag02`, queued ui/save/script calls, `system_starting`, language layers; no engine ERROR before game auth | **Blocked by game's own Windows authentication** (it emits `exit` when no valid auth/debug configuration is present). Not bypassed. Android mode lacks `list_android.tbl`. |
| ART-02 | Paced run (42000 frames, 1 ms harness pacing, scheduled clicks): title layers → START click → `btn_click`/`title_click` → `estag04` → `title_start2` → repeated dialogue prints and click advance; 0 ERROR | **Title → start → story progression verified** in WSL. Save/exit/restart/load/read-skip real-UI flow not fully automated. |
| ART-05 | Paced run: boot → title → START button (`805,328`) → `title_click` → story text/choices, 0 ERROR | Used for X55 real-render verification. |

## X55 real-render report (ART-05)

Setup: independent portable root `.../ART-05`; `Game/game.pfs` is a symlink to
the original PFS (read-only), `Save/` is separate, `Patches/common/system.ini`
and `Patches/linux/x55/system.ini` are identical copies used as an overlay
probe. The original PFS directory was not modified. No TEST entry, formal
save, or global FPS overlay was changed.

Command shape (scripts are in the local evidence directory):

```sh
artc-portable-arm64 drive --portable-root ".../ART-05" \
  --platform linux --device x55 --os windows --frames 6000 [scheduled taps]
```

Environment: `ARTC_SDL_WINDOW=1 ARTC_SDL_WINDOWED=1280x768
ARTC_SWAP_INTERVAL=1 ARTC_SCRIPT_STEPS_PER_FRAME=4096 ARTC_TEXT_YIELD=1
ARTC_TEXT_TRACE=1` (first pass additionally `ARTC_FRAME_SLEEP_MS=16`).

Observed:

- Layers logged: `Game (read-only) → common → linux → linux/x55`;
  `resource: system.ini -> overlay:linux/x55`; save dir is
  `.../ART-05/Save`.
- SDL/Wayland window created; `OpenGL ES 3.2`, renderer `Mali-G52`,
  viewport `128,0,1024,768` in `1280x768`; stage `1024x768`.
- Flow: boot → title → `btn_click` + `title_click` (1 each) → story
  `1.80.mw.adv` prints (42 in pass 1, 21 in pass 2) and choice-layer prints
  (56 / 28), repeated story/choice waits, no ERROR in either pass.
- Pass 1 (with extra 16 ms harness sleep; 6000 frames / 170 s):
  FPS windows 33–37 (mean 35.3), peak RSS **141,216 KB**, 93 slow frames
  (max 234 ms; 18 ≥100 ms). Screenshots at 8 s intervals: title/story frame
  had 8,380 sampled colors and mean RGB 165.8/170.7/161.0; subsequent choice
  wait frames were byte-stable (diff 0.0), confirming the real GL surface
  changed and then held while waiting for input. Screenshots were removed
  after pixel statistics.
- Pass 2 (no extra sleep; 2400 frames / 44 s): FPS windows **54–57**
  (mean 55.9), peak RSS **142,296 KB**, 51 slow frames (max 233 ms; 9 ≥100
  ms), no ERROR.
- Post-run: focus `emulationstation`, ES active, governor `ondemand`,
  kill-data `emulationstation`, no residual process, no FPS SHM. `Game/`
  contains only the `game.pfs` symlink; `Save/` contains
  `aread_compat.dat` and `system.dat`.

## ART-01 X55 probe (unresolved gate)

Using a copy of an existing 2-file test save (`system.dat` +
`aread_compat.dat`) in the independent `ART-01/Save`:

- SDL/Mali window opened at stage 1920×1080; language layers registered;
  game still emitted `tag[trace]: exit` and `drive: exit requested`
  (external Windows authentication gate persists).
- 21 layer-shader compile errors: PC HLSL shaders
  (`system/shader/pc/*.hlsl`) fail on GLES with
  `L0001: Typename expected, found 'texture'` (e.g. `raster.hlsl`,
  `trapezoid_*.hlsl`, `sepia*.hlsl`, `blur_k*.hlsl`, …). This is a real X55
  rendering gap independent of the auth gate.

## Unresolved / evidence

1. **ART-01 external authentication**: game's own `authentication()` exits
   because no valid auth/debug configuration is present in the test
   environment; no `script.ini` or `debug/lua/index.lua` exists on X55 and
   Android tables are absent from the pack. Not bypassed.
2. **ART-01 PC HLSL layer shaders on GLES**: 21 compile errors as above.
3. **ART-02 on X55**: its PFS (1,896,424,690 B) is not present in the X55
   resource library; WSL coverage only.
4. **Real-UI save/exit/restart/load/read-skip** was not fully automated for
   commercial samples. Engine-level alreadyread/save/PF8 semantics are
   covered by synthetic regressions; ART-05 X55 produced real saves
   (`aread_compat.dat`, `system.dat`).
5. **Physical input**: X55 SDL opened a controller and scheduled taps drove
   the normal click path; physical mouse/pad button events were not
   independently injected. ART-05 run used scheduled taps (click path).
6. **Frame pacing**: pass 1's 16 ms harness sleep is additive to vsync
   (33–37 FPS); pass 2 without it measured 54–57 FPS. No global 60 fps cap or
   FPS HUD was added.
7. **Remaining audit gaps** (not implemented): native BOWG read-line import,
   backlog/get_backlog history queries, automatic/voice timing parity,
   choice-aware forced skip and full key-role dispatch, `lyedit` pixel
   operations/`lyc mask`/`trans` type semantics, audio-save state, and
   truncated-PF8-header stale-fallback hardening.
