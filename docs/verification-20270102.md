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

---

## Third integration round: audited tags/APIs, font/text, host VFS and
## synthetic X55 BGM continuity (2027-01-02)

**Code commits covered:** `0821377` (host VFS), `dc3a213` (per-face font
cache, coverage glyph cache, real message metrics), `bacbff5` (audited native
tags, Lua audio/engine APIs, unknown-tag audit), plus the documentation
commit containing this section. No commercial resource, screenshot, script
body or dialogue text was added to the repository.

### Tag/API audit

A read-only audit covered **17 unique readable packs** (20 parseable samples
of the 21-row matrix; duplicated packages deduplicated), **3,533 unique
scripts**: 811 `.lua`, 86 `.iet`, 306 `.txt`, 2,287 `.ast` (the modern main
script format) and 43 decoded `.asb` files. `.ast`/`.txt`/`.asb` must be
counted alongside `.iet`: counting only IET files misses the modern and
legacy story paths. Observed 398,521 tag occurrences (368 names) and 15,790
direct `e:*` calls (42 members). ART-04 volumes `.500`/`.721` lie outside the
`.000–.063` auto-scan range, so its counts are a lower bound.

Implemented from the frequency ranking:

| Gap | Sample coverage | Compat behavior |
|---|---|---|
| `/font` | 60 / 15 packs | alias of existing `font_close` |
| `mouse` | 82 / 16 | `left`/`top` update `getMousePoint` synchronously; `hide`/`autohide` state recorded, host cursor visibility still open |
| `file` | 40 / 17 | `delete`/`copy`/`move` bounded to `save_dir`; traversal rejected; unsupported commands WARN once |
| `caption` | 22 / 17 | latest title stored/logged; no host title callback yet |
| `debugprint` | 519 / 3 | core debug-mode/level gate, emits debug payload |
| `autosave` | 133 / 16 | `allow=0/1/2`; startup default 0; `allow=2` saves `__Autosave.dat` on `@`/`p`/`wt0`/`exkey` waits; `allow=1` on `e:exit`/`[exit]`/`NotifyBackground()` |
| `syssave`, `wt0`, `gotitle`, `exkey` | 60 / 35 / 14 / 112 | system-bank save; Generic0 click wait; host reset/reboot signal; key-code wait (not checkpointed; degrades to advance wait) |
| `setonvideofinish`/`delonvideofinish` | not observed | non-loop natural finish dispatch by layer/global; stop/replace/loop do not fire |
| `slider`, `statusbar` | not observed | recognized, logged once as no-op |
| `set*Volume`, `exit`, `restoreFontCache` | 0 / 0 / 14 | 0..1 target gains scaling play/fade and live target; exit request; font/glyph cache invalidation |
| `get_sound_info` | framework query | BGM top-level + sorted non-BGM channel pseudo-array; target gain/pan |

Confirmed false positives that were **not** added natively: `lyc2`
(230/17 packs), `se_saveok`/`se_loadok`/`se_exitok` (framework `tags.*`),
IET `yesno` (framework `tags.yesno` + tag filter), and `seton*/delon*`
events already covered by the generic registry. `wt0` was *not* previously
covered by `TagWt`; the new mapping is intentional.

Unknown native tags are now reported **once per name** as
`WARN unknown native tag: <name>` from both Lua `e:tag` and runner dispatch.
Excluded from the warning: raw/exact handlers, `seton*/delon*` family, Lua
global fallback and framework `e:setTagFilter` table handlers; `tag[trace]`
remains the per-execution trace.

Known gaps deliberately left for a later round: `yesno` native (Lua fallback
would be pre-empted), `callnative`, `openbrowser`, `setLogFilter`,
`callShellExecute`, `writeClipboard`, `setScriptStack`; `caption`/`mouse`
host UI callbacks; `autosave allow=1` host window-close hook (the host must
call `EngineContext::lua().NotifyBackground()`); `gotitle` reuses the host
reset path (full media/scene cleanup is owned by host restart).

### Font/text layout and coverage cache

- `Compositor` caches font faces by resolved pack path; `LoadFont` switching
  between cached faces no longer clears the glyph atlas. Missing
  `-medium`/`_medium` faces fall back to `regular` then `bold`
  (`FontFallbackCandidates` / `ResolveFontFacePath` pure helpers). The
  requested face always wins when present; failed loads keep the active face.
- `GlyphAtlas::Key` identity is now (face, glyph, scale, outline); fill and
  outline colors are draw-time attributes. Atlas pages hold coverage only
  (R=fill, G=outline/edge, A=fill+edge, B=0). The main shader tints glyph
  batches via per-vertex fill/outline RGB; ordinary textures, meshes, masks
  and the final scene composite keep the original formula.
- `Compositor::TextMetricsForLayer` returns real width / height / last-line
  width including outline padding. `get_message_layer_width/height/line_width`
  return these on GL; headless hosts without a rasterizer return width=0,
  line_width=0 and keep the font-tag height fallback for
  `get_message_layer_height`.
- `InvalidateFontCache()` (used by `e:restoreFontCache`) clears faces/atlas,
  drops GL glyph pages and invalidates text layouts referencing them; face
  ids stay monotonic. It is safe without a GL context and idempotent.
- Regression evidence: `glyph_atlas_regressions` checks color-free cells,
  recolor hits, face identity and A=R+G; `font_layout_regressions` checks
  fallback candidates/resolution, face identity and invalid-cache contracts;
  `font_style_regressions` checks real GL layout metrics and Lua
  `get_message_layer_*` values; `compositor_regressions` was updated to
  sample the actual outlined border pixel (`At(6,4)`) and passes, including
  green-glyph rendering.

### Host VFS

- New `HostVfs` over ordered roots and optional callbacks; `FileProvider`
  keeps legacy `openRead`/`list`/`read` and adds `stat`, `readRange`, `write`,
  `deleteFile`.
- `PackManager` resolves overlays (later wins) > pack chain (later wins) >
  loose through one case-folded, path-safe namespace with lazy directory
  indexes. `ReadRange`, `Stat`, `List`, `Write`, `Delete` are exposed;
  overlays and packs are never writable, writes/deletes target only the base
  loose root (or host write callbacks) and reject traversal.
- `host_vfs_regressions` (synthetic fixtures) covers case-folded loose and
  overlay lookup, precedence, origin consistency, merged directory listings,
  range reads at non-zero offsets across the PF8 XOR phase, stat/mtime,
  write/delete, read-only roots, symlink/permission skipping, legacy provider
  compatibility and traversal rejection.

### Build and test matrix (third round)

| Target | Configuration | Result |
|---|---|---|
| WSL x86-64 headless | `ARTC_GRAPHICS_BACKEND=HEADLESS`, Release, tests+CLI | build OK; **43/43 ctest** |
| WSL x86-64 SDL audio | `ARTC_GRAPHICS_BACKEND=HEADLESS -DARTC_AUDIO_BACKEND=SDL`, Release | build OK; **44/44 ctest** (dummy SDL) |
| WSL x86-64 GLES | `ARTC_TEST_GLES=ON` (Mesa EGL/GLES 3.2), Release | build OK; **45/45 ctest** with NULL audio (system EGL), **46/46** with SDL audio |
| WSL ARM64 GLES/SDL | cross build, `artc` target | build OK; sha256 `1741e739303bca58480e9647eff492dc57f426262ffe4933261a9c466a7b285c` |

The earlier full-GLES limitation (five failing suites under Mesa/llvmpipe)
is fixed: `1ec75b3` builds a test-only headless core for the backend-
independent logic suites while the explicit GL suites keep the real GLES
core, and Linux GLES builds now find system Mesa EGL/GLES2 by default. See
"Full GLES test environment fix" below for the design, commands and
per-configuration results.

### X55 synthetic OGG BGM acceptance (final binary)

Independent root:
`/storage/x55-port-tests/artemis-portable-20270102-synth-audio` (fully
synthetic; separate from v3/v4 and formal saves). `Game/game.pfs` is 8,643
bytes with only `system.ini`, `system/first.iet`, `sound/ogg/tone_a.ogg` and
`sound/ogg/tone_b.ogg` (the two OGGs are the repository's synthetic tone
fixtures). The script branches on `var system=file_exists` for
`qsave_test.dat`: run 1 issues `splay(tone_a,loop=1,gain=1000)`, `sfade(200/500)`,
`sxfade(tone_b,loop=1,gain=1000,time=700)`, `sfade(400/400)`, `save`,
`sstop(400)`, `stop`; run 2 issues `load` and a long wait.

Environment: X55 Wayland/SDL, `SDL_AUDIODRIVER=pulseaudio`, PulseAudio
default-sink monitor capture at 48 kHz stereo s16le, dense `pactl`
sink-inputs sampling. Raw PCM was deleted after numeric analysis.

**Final binary** `artc-portable-arm64-synth` sha256
`1741e739303bca58480e9647eff492dc57f426262ffe4933261a9c466a7b285c`
(built from the three code commits above):

| Observation | run 1 (QSAVE) | run 2 (QLOAD) |
|---|---|---|
| Frames / return code / duration | 650 / 0 / 15 s | 300 / 0 / 8 s |
| Window found / peak RSS | yes / 66,260 KB | yes / 65,424 KB |
| `audio: SDL play` count | 2 (`tone_a` vol=1000, `tone_b` vol=0 then fade) | 1 (`tone_b` vol=400) |
| `SDL_OpenAudioDevice failed` / underrun | 0 / 0 | 0 / 0 |
| Log ERROR / WARN | 0 / 0 | 0 / 0 |
| Monitor capture | 573,440 frames = 11.95 s | 294,912 frames = 6.14 s |
| Max 1 s RMS / peak | **1663.4 / 3038** | **780.3 / 1214** |
| Non-zero 1 s windows | 5/11 | 2/6 |
| Save result | `qsave_test.dat` 185 B sha256 `69c475c4b075f26942e8c03e01cfc0d24984deb10235dfbc92d75d8b41987fe0` | re-saved after load; same sha256 |

- **sxfade**: both SDL flows succeeded. PulseAudio sink-inputs sampled two
  artc streams concurrently (`#1713` and `#1724`, same pid `330510`,
  `s16le 2ch 44100Hz`); `#1713` disappeared while `#1724` remained through
  the `sfade(400)` hold and `sstop`. This is direct evidence of concurrent
  crossfade on real PulseAudio (the WSL dummy driver allows only one device).
- **BGM fade envelope**: run 1's 0.5 s windows go 798.5 (0.5–1.0 s) →
  2043.4 → 1165.4 → 771.8 → 1910.7 → 1602.8 → 820.1 (3.5–4.0 s) → 801.3 →
  284.9 → 0 from 5.0 s, matching `splay`/`sfade`/`sxfade`/`sstop`.
- **QLOAD restore ordering**: run 2 log shows
  `tag[trace]: load` → `audio: SDL play track:1 ... vol=400` →
  `load: v2 checkpoint restored: qsave_test.dat layers=0`. The restored
  steady-state RMS 780.3 / peak 1214 matches run 1's `tone_b` at gain 400
  hold (peak 1214), proving the saved BGM target (`tone_b`, vol=400) was
  restored before the checkpoint continuation, not a new default track.
- Expected flow detail: the saved continuation resumes at the `[save]` tag,
  so run 2 re-executes `save`, the following wait and `sstop`; the qsave
  sha256 is unchanged across that re-save. Script `wait` states are not
  replayed.
- **End state**: `essway` active; only `emulationstation` PID 2264; GPU
  governor `simple_ondemand` (`/sys/class/devfreq/fde60000.gpu/governor`);
  `/dev/shm` empty; `pactl` sink-inputs only ES `#102`; no `artc`/`parec`
  and no `/tmp/x55-synth*`; v4 `ART-05/Save` timestamps unchanged.

Evidence is in
`D:\desk\X55\aetherartemis-arm64-port-report\x55-tests\artemis-portable-20270102-synth-audio\`
(`REPORT.md`, `final-log-synth-run1.log`, `final-log-synth-run2.log`,
`final-summary-run1.txt`, `final-summary-run2.txt`, `final-run1-console.txt`,
`final-run2-console.txt`, `final-endstate.txt`; the earlier v4-binary run is
archived in `v4-before-integration/`). No raw game audio or commercial data
is retained. Earlier v4 limitations (missing real game BGM assets) remain
unchanged; this synthetic root closes the backend/BGM-restore gap only.
The real-game BGM question is resolved separately in "BGM resource audit"
below: the assets exist in `root.pfs.001`; only the TEST deployment's
single base-volume symlink hid them.

## X55 real playthrough: pack volumes and SDL2 PulseAudio close race

This section records the first real play session of the current portable
binary against ART-05 on X55 (not a synthetic pack). The isolated TEST root
was `/storage/x55-port-tests/artemis-portable-20270102-v5-test`; no
production launcher, formal entry or formal save was changed.

### Pack volumes must all be exposed

- The first TEST layout exposed only `ART-05/Game/game.pfs` (a symlink to the
  game's base `root.pfs`). The pack chain loaded 267 entries, but resources
  in `game.pfs.000` (669 entries) and `game.pfs.001` (3,211 entries) were
  missing: `lyc: image not found` for backgrounds, `audio: cannot open
  Vorbis stream` for BGM, and silent BGM/voice/SE.
- Adding symlinks for `game.pfs.000` and `game.pfs.001` beside `game.pfs`
  restored those resources. The real log then resolved BGM/SE/voice to
  `game.pfs.001` and background images to `game.pfs.000`, and every
  `audio: SDL play` opened a track without a missing-resource warning.
- This is a deployment/layout requirement, not an engine change: every
  volume in the game's pack chain must be reachable at the sibling path the
  game expects.

### BGM resource audit

- The local ART-05 pack chain was read directly with the repository's PF8
  layout and audited read-only; no game files were modified:

  | Volume | Entries | `sound/ogg/` entries | BGM entries |
  |---|---:|---:|---:|
  | `root.pfs` | 267 | 8 | 0 |
  | `root.pfs.000` | 669 | 0 | 0 |
  | `root.pfs.001` | 3,211 | 3,211 | 13 |

  The 13 BGM entries in `root.pfs.001` are `bgm01.ogg` … `bgm11.ogg`,
  `bgm11.ogg.sli` and `bgm11_tr.ogg`. None are in the base volume.
- In the full-volume ALSA run, all 5 `splay` requests (`bgm10`, `bgm02`,
  `bgm05`, `bgm03`, `bgm01`) resolved to `game.pfs.001` and opened
  successfully. The run logged 73 `audio: SDL play` tracks covering 64
  distinct audio resources, with **0 WARN/ERROR**, 0 `cannot open Vorbis
  stream` and 0 `SDL_OpenAudioDevice failed`.
- The base-only control run logged 6 missing-audio warnings: `bgm02`,
  `bgm10`, `se022`, `se046`, `se095` and `se096`. Every one exists in
  `root.pfs.001`; the same run also missed 37 background images that exist
  in `root.pfs.000`. That base-only run logged 115 `print` tags alongside
  these 6 missing-audio warnings.
- Conclusion: there is no engine BGM loading bug and the game does not lack
  BGM assets. The missing BGM was caused solely by the TEST deployment
  exposing only the base volume; exposing `.000`/`.001` restored all
  requested BGM/SE/voice. Of the 13 indexed BGM entries, 5 were requested
  in the verified session; the remaining 8 were not requested by the
  tested prologue and were not decoded individually.

### Real play and the abort

- Sway delivered real pointer clicks (title START, name prompt, YES, story
  advance). The run reached the prologue: 208 `print` tags, 216 mouse
  clicks, 39 `seplay` tags, 3 `splay` tags, at frame 9775 (~3 minutes).
- It then aborted with glibc's `corrupted double-linked list (not small)`
  (SIGABRT). The log had no preceding Lua/engine ERROR or WARN; the last
  lines were an SDL voice open (track 46), a name-layer `SetText`, and the
  glibc message. `SDL_OpenAudioDevice failed` was never logged.
- `dmesg` showed `coredump: 340977(PulseMainloop): |/usr/lib/systemd/systemd-coredump pipe failed`.
  The configured coredump handler pipe failed, so no core file exists; the
  thread name shows the abort happened in the PulseAudio mainloop thread,
  not in the main render/script thread.

### Reproduction and root-cause evidence

- Two deterministic click replays with the SDL PulseAudio backend did not
  reproduce it: the archived fresh-Save replay reached 379 prints and 354
  clicks (no abort), and was stopped after passing the original point.
- Real-PulseAudio synthetic stress did not reproduce it either: 300
  overlapping same-id voices, and 501 plays with BGM plus two SE channels,
  both with 0 open failures and 0 aborts.
- An aarch64 AddressSanitizer build could not start on X55
  (`AddressSanitizer: CHECK failed ... kSpaceBeg`), so no ASAN trace exists;
  the device's address-space layout is not compatible with that shadow.
- The abort signature and thread match a known SDL2 PulseAudio defect:
  `PULSEAUDIO_CloseDevice` disconnects/unrefs the stream and frees
  `this->hidden` while libpulse may still invoke the stream's write callback
  before the server answers `DELETE_PLAYBACK_STREAM`. The resulting
  use-after-free surfaces as `pa_stream_unref -> pa_hashmap_free`/glibc heap
  corruption on the mainloop thread. A public SDL2 fork carries the one-line
  fix that clears the write callback under the mainloop lock before
  disconnect ([AnyPS5 PR #26132](https://github.com/boykopovar/AnyPS5/pull/26132)).
  Our SDL2 backend opens one SDL device per logical voice, so replacing a
  playing voice exercises that close path. The exact call was not confirmed
  with a core/backtrace; this remains a strongly matched intermittent
  library defect, not a demonstrated bug in the Vorbis/ring logic.

### X55 workaround: ALSA driver

- `run-test.sh` now sets `SDL_AUDIODRIVER=alsa` after sourcing the session
  env (the original script is kept as `run-test-pulse.sh`). On X55 the ALSA
  default is the PipeWire ALSA plugin, so streams still reach the same
  PulseAudio sink: during a synthetic run, `pactl list sink-inputs` showed
  `PipeWire ALSA [artc-portable-arm64-test]` entries, and 325 rapid voice
  plays logged 0 `SDL_OpenAudioDevice failed`.
- The real-game ALSA validation ran 5 minutes 36 seconds: 10,500 frames,
  309 `print` tags, 303 mouse clicks, 60 `seplay` tags, 5 `splay` tags, with
  0 `SDL_OpenAudioDevice failed`, 0 engine ERROR, 0 glibc corruption and no
  core. It passed the original abort point (the same target print and the
  same voice file were played).
- This is an X55 deployment workaround. Generic SDL2-backend users on a
  PulseAudio host should use an SDL2 build containing the close fix, or set
  `SDL_AUDIODRIVER=alsa` until their SDL2 is fixed. Candidate 4 in
  `docs/upstream-pr-candidates.md` carries this note.

Evidence is under
`D:\desk\X55\aetherartemis-arm64-port-report\x55-tests\artemis-portable-20270102-v5-test\`
(`REPORT.md`, `log-test-play-crash.log`,
`log-test-play-fresh-pulse.log`, `log-test-play-alsa.log`,
`log-test-play-baseonly.log`, `bgm-audit.txt`, `run-test.sh`,
`run-test-pulse.sh`). The logs contain game text; they are local evidence
only and are not shipped or committed.

## Full GLES test environment fix

`ARTC_TEST_GLES=ON` originally compiled every regression against the real
GLES core. Five suites failed under Mesa/llvmpipe:

- `runtime_regressions` assumed the headless host-mock renderer (40 units
  per glyph, text layer at `(40, 600)`); real GL layout gives different
  text metrics, so the `homing parks the glyph...` assertion failed.
- `compositor_index_regressions`, `emote_timeline_regressions`,
  `emote_control_player_regressions` and `emote_mirror_regressions`
  created textures without an EGL context and failed before exercising
  their assertions.

The fix is test infrastructure only (commit `1ec75b3`); no product source
or test assertion was changed.

### Design

- `CMakeLists.txt` builds a test-only `artemis_core_test_headless` target
  (alias `artemis::test_headless`) for desktop GLES test configurations
  (`ARTC_BUILD_TESTS` + GLES, not Android/OHOS). It uses the host-renderer/
  audio-mock core sources and defines `ARTC_HEADLESS=1`, without linking
  the platform GLES target.
- `tests/CMakeLists.txt` routes backend-independent logic suites to that
  headless test core and keeps the explicit GL/audio suites on the real
  selected-backend `artemis_core`: `compositor_regressions`,
  `font_style_regressions`, `emote_regressions`, plus the Apple/SDL audio
  and Android debug-bridge suites. `session_pause_regressions` now also
  builds in GLES test runs.
- `cmake/ArtemisBackends.cmake` adds Linux system EGL/GLES2 discovery when
  no `ARTC_GLES_TARGET` is supplied (Android/OHOS and explicit external
  targets keep their existing paths). Mesa `libEGL`/`libGLESv2` and headers
  replace the out-of-tree `/tmp/wsl_gles_target.cmake` test glue.

This preserves both kinds of coverage: logic/state tests continue to run
with their intended mock semantics, while real-GL tests still exercise
actual texture/glyph/compositor code on an EGL context.

### Results and reproduction

All results are Release builds at commit `1ec75b3`:

| Configuration | Build directory | Result |
|---|---|---:|
| Headless, NULL audio | `/home/2003singer/artemis-portable-build` | **43/43 ctest** |
| Headless, SDL audio (dummy driver) | `/home/2003singer/artemis-portable-sdl-build` | **44/44 ctest** |
| GLES, NULL audio, system Mesa EGL | `/home/2003singer/artemis-portable-gles-system-build` | **45/45 ctest** |
| GLES, SDL audio, system Mesa EGL | `/home/2003singer/artemis-portable-gles-system-sdl-build` | **46/46 ctest** |

Reproduce the GLES run without external CMake glue:

```sh
cmake -S . -B build-gles -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DARTC_BUILD_TESTS=ON -DARTC_TEST_GLES=ON -DARTC_AUDIO_BACKEND=NULL
cmake --build build-gles -j
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 \
  ctest --test-dir build-gles --output-on-failure
```

`EGL_PLATFORM=surfaceless` selects Mesa's headless EGL platform and
`LIBGL_ALWAYS_SOFTWARE=1` forces llvmpipe; both are required on this
display-less WSL host. The ARM64/X55 cross build still passes its external
GLES target explicitly and is unaffected.
