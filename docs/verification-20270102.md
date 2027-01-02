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

---

## Second-round verification (2027-01-02, later)

**Additional code commits:** `8bc06a4` (drive key injection), `38a0ada`
(indirect `calllua`/`call`/`jump` variables), `d9fa40e` (native history,
full key roles, hide/avoid, transition policy, headless thumbnail
diagnostic), `b47d75f` (legacy FX HLSL normalizer), `d397170` (pre-callback
keymap snapshot), `554658a` (HLSL integer-literal promotion), `565f76d`
(post-X55 PF8 table validation), and the docs commit containing this
section. Reports `docs/shader-compat-analysis.md` and
`docs/sample-matrix-firstpass.md` are from read-only sub-audits.

### Build and test results

- **WSL headless:** full build and **40/40 ctest** pass after the second-round
  changes. New suites cover indirect targets (`asb_runner_regressions`,
  `iet_regressions`), message/backlog pseudo-arrays, full key roles and the
  same-edge start/stop case, transition `type`/`input`, choice protection,
  and legacy/register/DX11 HLSL translation (31/31 real legacy files also
  passed the translator in an out-of-tree scratch harness; no game shader
  was committed).
- **Real GLES (Mesa EGL/GLES 3.2):** a separate `ARTC_TEST_GLES=ON` build
  compiled and executed a synthetic legacy-D3D9-FX fixture on the real GLES
  context (uniform array + `out COLOR0` + `sampler_state`; pixel result
  matched the expected `(96,16,128)` within tolerance), and the malformed
  sampler fixture was rejected before GL. That environment's full
  `compositor_regressions` later stops at the pre-existing
  `outline darkens the border` assertion under Mesa/llvmpipe (the project's
  GLES suite targets ANGLE or CGL); the legacy-HLSL block runs and passes
  before that point.
- **ARM64 GLES/SDL:** rebuilt `artc` at `554658a`. Final binary sha256
  `b6e9c2181ee5254bf2c2b399389319688efe1559e9a783350f3e49d98979bb7c` (the
  previous first-round binary was `df4acfa9…`).
- **Post-X55 generic hardening:** `565f76d` rejects a PF8 record table that
  stops before all `file_count` records (and an impossible count before
  reserving); `pf8_regressions` covers both. This is in source HEAD and the
  WSL suite, but was not rebuilt into the X55 binary above.

### WSL real-resource follow-up (ART-05)

Fresh `/tmp` save directories and scheduled taps/keys were used; no formal
save was touched.

- **QLOAD after an indirect calllua fix:** `system/ui.asb *return_ui` uses
  `[calllua function="$t.lua"]`; resolving the function name (and
  `call`/`jump` file/label) through `ResolveValue` lets the yes/no dialog
  complete. With taps paused during the dialog and `key 13` confirming
  `bt_yes`, the log shows `load: v2 checkpoint restored via onLoad:
  save1214.dat layers=152`, followed by story prints and choices, 0 ERROR.
  After restart the title's thumbnail lookup warns in the headless host
  because headless `LoadImage` does not read the save directory; the X55 GL
  run below confirms thumbnails work.
- **F3 command skip:** pressing key 114 after the text reveal settles runs
  `adv_skip` → `skip {allow=1, unread=1}` → `exec command=skip mode=1`.
  When the flow reaches the name-input dialog/selection, framework
  `autoskip_disable` stops skip (observed `commandskip` 1 → 0 and
  `skipmode_stop*`). Starting skip and mapping the same key to stop role 13
  in one callback no longer self-stops; the role snapshot fix is covered by
  a regression and the new mapping applies on the next physical edge.
- **F2 auto:** key 113 at a settled text wait calls `adv_auto`, registers
  `automode {allow=1, stopbyclick=1, stopbystop=1}` and `exec command=automode
  mode=1`, advances one page automatically, then stops when the following
  name dialog/selection opens. A longer uninterrupted auto run was not
  obtained because the automated tap path loops back to the name dialog.
- **Backlog key:** key 38 calls `adv_backlog`, performs `takess` and loads the
  framework blog UI (buttons/resources such as `pc/uija/blog/*`), 0 ERROR.
  ART-05 uses its Lua-level `log`/`get_lastlog` for this UI; the native
  `get_backlog*` APIs are exercised by synthetic tests and ART-02's real
  `get_message_tags` call site.
- **Return to title:** key 122 at a settled wait calls `adv_title`, opens the
  confirmation dialog, and `key 13` (`yesno_click` with `btn=bt_yes`) returns
  through `estag02`/title assets without ERROR.

### X55 v2 real-device results

Independent test root: `/storage/x55-port-tests/artemis-portable-20270102-v2`
(a copy of the first-round root with `ART-05/Save` cleared and a separate
binary); `Game/game.pfs` remains a symlink to the read-only original pack.
Scripts and logs are kept locally under
`aetherartemis-arm64-port-report/x55-tests/artemis-portable-20270102-v2/`.
Environmental note: the same pre-existing non-fatal `lyc: image not found:
image/xga/bg/white|black` warnings appear as in the first-round log.

| Probe | Result |
| --- | --- |
| ART-05 QSAVE stress run (6200 frames, 175 s, window found, peak RSS 157,112 KB) | `savess: wrote save1213.png … save1224.png 159x114` (30 thumbnail writes); first QSAVE committed `save1213.dat` and `system.dat`; **29** later QSAVE callbacks under the 100-frame stress schedule hit framework `system/ui/backlog.lua:660: bad argument #1 to 'pairs' (table expected, got nil)` and did not commit another checkpoint. The first normal-text QSAVE is clean; see remaining issues. |
| ART-05 QLOAD run with taps paused during the dialog (5200 frames, 151 s, window found, peak RSS 157,052 KB) | **0 ERROR**, 13 pre-existing background warnings; title loaded `Save/save1213` thumbnail; `key 116` opened the dialog, `key 13` confirmed `bt_yes`; `load: v2 checkpoint restored via onLoad: save1213.dat layers=147`; 63 `1.80.mw.adv` prints and 84 choice-layer prints followed, with clicks resuming after the transition. |
| ART-01 auth/shader probe (600 frames, 2 s) | **0 layer-shader errors, 0 total ERROR** (previously 21 shader compile errors + `lyshader failed` pairs). The game still emits its own Windows authentication `exit`; not bypassed. Process started and exited before the window poller observed it. |
| Post-run state | `emulationstation` still the only listed emulator process (PID 2264), GPU governor `simple_ondemand`, `/dev/shm` empty, focus restored to ES (`RESTORED_ES=active`). No production save or entry script was modified. |

### Remaining open items after this round

1. **ART-01 authentication gate** still prevents a real title/story run; only
   shader loading/compilation was revalidated on X55.
2. **Repeated QSAVE outside a normal text state:** after the first successful
   save, the stress schedule produced a framework Lua nil in `get_lastlog`
   (`getText(block)` returned nil) and the subsequent save callbacks did not
   commit a checkpoint. This needs a controlled reproduction on normal user
   timings before deciding whether the fix belongs in the engine's stop/wait
   state or is purely a title-script edge; the first normal QSAVE and the
   subsequent QLOAD are verified.
3. **Native backlog persistence/read-history import**, **DX11 HLSL
   execution** (explicitly rejected with a diagnostic), **`lyedit` pixel
   operations**, **`lyc mask=`**, audio/channel state in checkpoints, and
   truncated-PF8-header stale-fallback hardening remain open.
4. **Layer-button choice protection** during forced skip relies on the
   framework's `autoskip_ctrl`/`autoskip_disable`; the engine's sticky
   `page_has_choice_` flag covers `[link]` choices and synthetic tests, not
   arbitrary `lyevent` choice layers.
5. **X55 runs covered ART-05 save/load/thumbnail and ART-01 shader
   loading**; skip/auto/backlog/return-title were verified in WSL and remain
   to be repeated on X55 after the automated path loops past the name dialog.

---

## Continuation: absorbing further core strengths (2027-01-02, later)

**Additional code commits:** `2e8393f` (ARCV v3 native backlog persistence,
auto physical-click semantics, voice-channel gating and voice tags),
`b81deb3` (native BOWG read-node import), `0b3d479` (DX11 HLSL normalization),
`0e6a232` (`lyc mask=` and `lyedit` pixel operations), `d09788e` (ARCV v4
logical BGM continuity). The new analysis is
`docs/audio-state-analysis.md`.

### Build and test

- Headless WSL suite: **41/41 ctest** pass. The added
  `layer_image_ops_regressions` covers mask alpha composition and all six
  `lyedit` modes with synthetic buffers; checkpoint/runtime/alreadyread
  suites cover ARCV v2/v3/v4 compatibility, backlog, BOWG import, BGM
  ordering and voice gating.
- Real-GLES build: `layer_image_ops_regressions` is headless; the synthetic
  mask/edit/ARCV block in `compositor_regressions` completed on Mesa before
  the pre-existing `outline darkens the border` assertion (the suite targets
  ANGLE/CGL). Diagnostics for missing/mismatched masks were observed as
  expected.
- DX11 HLSL corpus (out-of-tree, technical files only): 31/31 classify as
  DX11; **30/31 translate and validate as ESSL 1.00** with
  `glslangValidator -S frag`; the one rejection is a genuinely unbalanced
  `cbuffer` block. Legacy FX and register-style tests remain green.

### Implemented semantics

- **Native backlog persistence:** ARCV version 3 adds completed backlog pages
  (tags + page font) and `writebacklog`/`backlog` configuration; version 2
  still decodes with an empty default backlog. The open page is rebuilt by
  `onLoad` and deliberately not serialized.
- **BOWG read-node import:** native read sets are 0-based node indices.
  `ReadHistory::ImportNative` maps each node through a compiled `.asb` line
  table (`AsbLine::lineno`), skips labels/unresolved nodes, deduplicates, and
  never clears existing history. `LoadSystemData` imports only after graph
  validation and only when no `aread_compat.dat` exists; imported lines are
  persisted on the next system save and `saveg.dat` is untouched. Text
  `.iet` sets are conservatively skipped because their native node stream
  includes structural closing nodes not present in compat's parsed identity.
- **Auto/voice:** only a physical pointer click cancels auto mode; a
  script-injected/dummy `Decide` advances without stopping it. Empty
  `[automode syncse=]` now blocks on tracked voice channels (not SE/BGM).
  `voice` (auto id `voice:N`), `/voice`, `vstop`, `vfade`, `vpan`,
  `sfadein/out`, and `sefadein/out` are routed through the audio handler.
- **DX11 HLSL:** struct-based and direct `TEXCOORD` entries, multiple
  `cbuffer` blocks flattened to uniforms, `Texture2D`/`SamplerState`,
  `texture.Sample(sampler, uv)` → `texture2D`, helper functions and
  return-style entries are normalized; unsupported reflection/storage
  methods fail before GL with a reason. Legacy/register paths are unchanged.
- **Layer image semantics:** `[lyc mask=]` multiplies base alpha by the
  mask's red channel; `[lyedit mode=]` supports `negative`, `gray`, `sepia`,
  `add`, `multiply`, and `blend` with stacking and ARCV replay
  (`mask` clear/reapply, overlay dimensions, precedence over mask). The
  headless stub records metadata but cannot composite pixels; missing or
  size-mismatched masks log a warning and use the base image.
- **BGM continuity:** ARCV version 4 adds an optional BGM record (resolved
  file, loop, target gain/pan) captured only for the current audible track.
  Load restores it before `onLoad`, so framework stop/fade/replacement logic
  wins. SE, voice, one-shot sounds, finish handlers, playback position and
  backend state are intentionally not persisted (framework replay owns
  them). Version 2/3 checkpoints still decode with an empty audio record.

### X55 v3 real-device revalidation

Independent root: `/storage/x55-port-tests/artemis-portable-20270102-v3`;
ARM64 binary SHA-256 `3b6dd9e9f2e3bcfb1d1e99835d8b9dcd05b32d9cb059087336f01fd107366a1f`
built at `d09788e`. A clean `ART-05/Save` was used; the original pack remains
a read-only symlink.

| Probe | Result |
| --- | --- |
| ART-05 QSAVE stress (6200 frames, 176 s, window found, peak RSS 157,232 KB) | 30 thumbnail writes; first checkpoint committed and its header is `ARCV` version **4**; the same 29 repeated-QSAVE framework `backlog.lua:660` errors as v2 remain under the stress schedule. BGM had already stopped before the successful QSAVE, so the saved audio record is absent (BGM restore is covered by synthetic ordering tests, not by this X55 save). |
| ART-05 QLOAD (5200 frames, 152 s, window found, peak RSS 158,896 KB) | **0 ERROR**, 13 pre-existing background warnings, thumbnail loaded; `bt_yes` confirmed; `load: v2 checkpoint restored via onLoad: save1213.dat layers=147`; 63 body prints and 84 choice prints after resume. No audio-restore line appears because the checkpoint had no BGM record. |
| ART-01 auth/shader probe (600 frames, 2 s) | **0 layer-shader errors, 0 total ERROR** with the DX11-capable translator; authentication `exit` remains. |
| Post-run state | ES active, only `emulationstation` PID 2264, GPU governor `simple_ondemand`, `/dev/shm` empty, `RESTORED_ES=active`. |

### Open items after the continuation

1. The ART-01 authentication gate is unchanged; no auth bypass was attempted.
2. Repeated QSAVE at non-text states could hit the title framework's
   `get_lastlog` nil; this was root-caused and fixed in the final follow-up
   below (first normal-text QSAVE and subsequent QLOAD were clean in v3).
3. BOWG import covers compiled `.asb` only. Text `.iet` read-node mapping
   needs a native-node-compatible parser (including closing/structural
   nodes); until then those sets are skipped.
4. BGM-on-X55 was not captured in v3 because the host backend was silent and
   BGM had stopped; synthetic tests verify capture/restore and `onLoad`
   ordering. The final follow-up below adds a real SDL2 backend on X55.
   SE/voice persistence remains deliberately deferred.
5. Full GLES `compositor_regressions` still stops on the pre-existing Mesa
   `outline darkens the border` assertion; new mask/edit blocks pass before
   it. Real-Mali pixel checks of mask/edit effects were not captured.

### Focused follow-up: repeated-QSAVE root cause and remaining X55 limits

- **Repeated QSAVE reproduced and root-caused on WSL** using the same
  16 ms/X55 frame schedule (24 title-framework errors, 3 checkpoints
  committed). An overlay-instrumented copy of the title's `fsave.lua`
  (test-only, not in the repo) logged the `get_lastlog` inputs:
  - successful save at the choice screen: `mx=2 block=2 select=table
    selid=nil bl2=3 text=table text0=table`;
  - next save while the same choice UI remained: `mx=3 block=3
    select=table selid=nil bl2=4 text=nil text0=table`.
  The framework's `get_lastlog` adds 1 to `log.stack[#].block` whenever
  `scr.select` is truthy and then calls `pairs(getText(bl))`. Saving once
  during the open choice UI advances the framework's `log.stack`/block while
  `scr.select` stays set; the next save therefore indexes one block past the
  current text and `getText` returns nil. The current block itself is still
  valid (`text0=table`), and a single choice-screen save works (as does the
  first normal-text save), so this initially looked like a title-script edge.
  Later ASB stack tracing showed the real cause in the engine: `EndEvent`
  skipped the halted origin frame, letting `save.asb`'s `[return]` pop the
  choice's pending caller frame and resume the story main loop behind the
  open choice. The final follow-up below fixes this without a title-specific
  guard.
- **BOWG `.iet` mapping research:** real read-only samples confirm the native
  node stream differs from compat by dropped closing `[/if]` nodes, and for
  more complex scripts also by synthetic gotos (`[elseif]`) and indented
  comment-derived text lines. Aikagi3-shaped scripts are exactly mappable
  (native nodes 0–18 → compat 0–18, node 19 is a dropped closing-if, nodes
  20–33 → compat 19–32); Gokuaku requires dropping three closing-if nodes,
  two synthetic gotos and four indented-comment TEXT lines before the
  remaining tokens match 30-to-30. A safe implementation needs a
  token-identity gate and skip-on-mismatch; text `.iet` import remains
  skipped in the committed resolver.
- **X55 BGM limitation:** the ARM64 X55 test binary is built with the silent
  host audio backend (`audio(host)` log lines; `Audio::IsPlaying` returns
  false). `AudioChannels::SnapshotChannel` therefore cannot capture a BGM
  record on this build even when a BGM tag was issued. BGM save/restore is
  verified with the recording-stub tests; real BGM continuity needs an
  Android/Apple/OHOS backend run. The successful X55 QSAVE also happened
  after BGM had stopped.
- **X55 extra/`lyedit` probe:** a title-extra tap run initially reached the
  extra-button layer but the entry stayed locked. With a test-only title
  overlay forcing `gscr.clearflag=true` (removed afterward; no game file
  changed), `bt_extra` opened the real extra scene on X55 with 0 ERROR and 6
  pre-existing warnings, loading `pc/uija/extra/*` assets. That scene is the
  CG viewer; the `lyedit mode="gray"` tags live in `extra/etc.lua`'s movie
  page, which was not reached by the available category buttons. No
  `lyedit`/`lyc mask` tag was dispatched in this probe, so real-Mali pixel
  validation of mask/edit remains open; GLES synthetic tests and headless
  pixel tests cover the implemented semantics.

---

## Final follow-up: real SDL2 audio and repeated-QSAVE fix (2027-01-02)

**Additional code commits:** `f7aab07` (preserve the halted function-stack
origin across the QSAVE thunk), `8370711` (SDL2 audio backend,
`ARTC_AUDIO_BACKEND=SDL`, and `sdl_audio_regressions`). This section resolves
the earlier repeated-QSAVE open item and replaces the X55 silent-backend
limitation with real-audio measurements.

### Build and test

- AUTO/headless WSL: **41/41 ctest** pass, including the new synthetic
  `qsave_story` case in `runtime_regressions`.
- Explicit SDL WSL (`-DARTC_GRAPHICS_BACKEND=HEADLESS
  -DARTC_AUDIO_BACKEND=SDL -DARTC_BUILD_TESTS=ON`): **42/42 ctest** pass,
  including `sdl_audio_regressions` under SDL's dummy driver (presentation
  clock, pause/resume, a voice created while paused, finite completion,
  Stop/StopAll/restart; the dummy driver allows one device at a time, so
  multi-voice concurrency is covered by the X55 run).
- X55 ARM64 binary SHA-256
  `7462ba26ff133e1fdee5c928217de62252b8cad62dab8ac1746f5d4d45114e74`,
  built from `f7aab07` plus the SDL2 change committed as `8370711`.

### Repeated QSAVE: ASB stack fix

- **Trigger found by call-stack tracing:** on the choice screen the runner is
  halted at `script.asb *select [stop]` with the choice's caller frame
  (`call estag06`, return pc 16) below it. QSAVE from `onpush` opens
  `dialog`/`fn.push`, which jumps to `script.asb *popfunc02` (the
  function-stack call substitute). `EndEvent` used to skip the event origin
  frame for every halted frame, so `save.asb`'s trailing `[return]` popped
  the choice's caller frame at pc 16. The main loop then resumed at pc 16
  behind the still-open choice, wrote a new `block=3` backlog entry, and the
  next `get_lastlog` added 1 and read block 4 (nil).
- **Fix:** `EndEvent` preserves the halted origin frame when the event
  handler jumped to a `popfuncNN` thunk. Other halted transfers—most notably
  the yes/no dialog's jump to `return_ui`—keep the previous skip behavior.
  No title-script or backlog special case was added.
- **Synthetic regression:** `runtime_regressions` adds `qsave_story.iet` and
  `save.iet`: a halted choice plus a popfunc thunk and a save `[return]`.
  Two consecutive QSAVE events must both return to the halted choice and keep
  its caller frame; leaving the choice must consume that frame exactly once
  and run the continuation once.
- **X55 v4 real-device result** (`run-v4-save.sh`, 6200 frames, 204 s, window
  found, peak RSS 185,440 KB): **44 checkpoints committed**, 44 thumbnail
  writes, **0 ERROR**, **0 `backlog.lua:660`**. Of those, 30 commits occurred
  in the 750–3650 choice-screen window where v3 wrote 30 thumbnails but
  committed only the first and errored on the next 29. The remaining 14
  commits occurred after the choice exited and story text resumed.

### SDL2 audio backend

- Implementation: one SDL audio device per logical voice, matching the
  Apple/OHAudio model; a shared feed thread decodes Vorbis into per-voice
  SPSC rings; the callback pads underruns, applies software gain/pan, counts
  presented frames and marks end; `Play`/`PlayStream`/`Stop`/`StopAll`/
  `IsPlaying`/`PlaybackMs`/`SetVolume`/`SetPan`/`PauseAll`/`ResumeAll` are
  implemented. CMake exposes `ARTC_AUDIO_BACKEND=SDL`; X55 also supplies
  `ARTC_AUDIO_SDL` and links SDL2 through its existing external target.
- **X55 v4 save/audio run** (`log-art05-v4-save.log`):
  - `audio: SDL backend ready (driver=pulseaudio)`; 122 successful
    `audio: SDL play` calls; 0 `SDL_OpenAudioDevice failed`, 0 format
    mismatches, 0 `audio: SDL underruns=` warnings.
  - PulseAudio `sink-inputs` showed the game's 44.1 kHz and 48 kHz SDL
    streams (including two concurrent streams during the title/startup
    window).
  - Default-sink monitor capture over the startup/title window:
    **950,272** stereo frames at 48 kHz, maximum 1-second **RMS 5065.5**,
    **peak 21980**, **3/19** one-second windows above the 20 RMS floor. Raw
    game audio was deleted; only the numeric summary is retained.
  - 13 warnings: 12 pre-existing missing `image/xga/bg/*` images and one
    missing `sound/ogg/bgm/bgm10.ogg` (reported as an audio warning, not an
    SDL open failure).
- **X55 v4 QLOAD** (`run-v4-load4.sh`, 5200 frames, 145 s, peak RSS
  165,740 KB): key 116 → `adv_qload`; key 13 → `yesno_click btn=bt_yes`;
  `load: v2 checkpoint restored via onLoad: save1220.dat layers=121`;
  **0 ERROR**, 14 warnings (13 background images + 1 missing BGM), 12 SDL
  plays after load, 0 audio open failures/underruns. This revalidates
  checkpoint restore with the real audio backend active.
- **Story/BGM probe** (`run-v4-bgm.sh`): selecting the first choice reached
  real story text and issued `splay :bgm/bgm02.ogg` and
  `seplay :se/se022.ogg`; 20 QSAVE checkpoints committed during story text
  with 0 ERROR. The test pack contains only eight small OGG assets (system
  SE and title voices); `bgm10`, `bgm02` and `se022` are absent, so those
  opens warn `cannot open Vorbis stream`. Consequently real BGM
  capture/restore is still not demonstrated on this X55 sample; the backend
  is no longer silent and now reports the missing assets accurately.
- **X55 post-run state:** ES active, only `emulationstation` PID 2264, GPU
  governor `simple_ondemand`, `/dev/shm` empty, no residual `artc`/`parec`
  process, no test overlays under the v4 `ART-05/Patches` directory.
