# Upstream PR candidates — `feat/portable-runtime` vs `x55/main`

Audited 2027-01-02 at `feat/portable-runtime @ 5e48598`, compared with
`x55/main @ ad42f25`; upstream target `origin/main @ f5b0c73`.
The audit was read-only for code and ran no device builds or device tests.
Only this file was modified (no commit, tag or push).

Evidence conventions used below:

- **Recorded** test counts come from the repository's own verification
  reports or commit messages. They were not re-run for this audit.
- **Textual check** means `git apply --check` of a commit diff against a
  scratch extraction of `origin/main`. It is not a build or test result.
- X55 device logs, screenshots, synthesised-device runs and commercial-sample
  evidence stay in the local report; they are supporting context only, not
  repository content for upstream.

## 1. Lineage and comparison basis

- `x55/main` is an ancestor of `feat/portable-runtime`.
- `git rev-list --left-right --count x55/main...feat/portable-runtime` =
  `0 36`: the feature branch is 36 commits ahead and 0 behind.
- `x55/main` = `origin/main` (`f5b0c73`) + six independent fixes
  (`7a528b7`, `c65a082`, `2e98377`, `f8626f5`, `d050114`, `87f0fa6`) +
  docs mapping `ad42f25`. None of the six fixes is on `origin/main`.
- `feat/portable-runtime` = `x55/main` + 36 commits: 26 code/test commits and
  10 docs-only commits. The six x55/main fixes are therefore already included
  in the feature branch, but are still separate upstream candidates.
- Upstream PRs target `origin/main`. The feature branch cannot be merged
  directly: it carries X55 harness/device evidence, a fork-specific README and
  a large amount of bundled history. Everything below is a split candidate.
- `README.md` on `x55/main` and `feat/portable-runtime` is the X55 integration
  fork README; `README.upstream.md` preserves the upstream README. **Do not
  upstream the `README.md` diff.** Upstream docs work should target
  `README.upstream.md` or files under `docs/` only.
- Branch conventions already in the repo: `candidate/save`, `candidate/index`,
  `candidate/multiline` and `origin/pr/iet-indented-lua-close`,
  `origin/pr/filtertag-resolve-attrs`, `origin/pr/lua-random-16bit` are
  single-fix branches based on `origin/main`. `review/*` branches are history
  only. PR state of the `origin/pr/*` branches was not checked.

Recorded final-HEAD test matrix (`docs/verification-20270102.md`):
WSL x86-64 headless **43/43 ctest**; WSL x86-64 with
`-DARTC_AUDIO_BACKEND=SDL` **44/44 ctest** (SDL dummy driver); ARM64 GLES/SDL
cross build OK (sha256 `1741e739…`). The full GLES run is now clean after
`1ec75b3`: **45/45 ctest** with NULL audio (system Mesa EGL) and **46/46**
with SDL audio; the explicit GL suites (`compositor_regressions`,
`font_style_regressions`, `emote_regressions`) still link the real GLES core,
while logic suites use a test-only headless core. Details are in
`docs/verification-20270102.md` ("Full GLES test environment fix").

Textual applicability results (this audit): individual diffs that apply
cleanly to an `origin/main` seed were `66120f4`, `c7b75f5`, `38a0ada`,
`b47d75f`, `565f76d`, `0e6a232`, `f7aab07`, `8370711`, plus x55/main
`7a528b7`, `c65a082`, `f8626f5`. The remaining feat commits conflict because
they stack on earlier feature commits (expected). Three of the six x55/main
combined commits (`2e98377`, `d050114`, `87f0fa6`) conflict only in shared
test/build context; use their single-fix branches instead. Clean textual
application is not a build result.

## 2. Already on `x55/main`, not on `origin/main` — six standalone fixes

All six are generic (no X55 paths, no single-title logic, no commercial
assets). They are the first things to submit; several later candidates assume
them.

| # | Commit | Change | Files | Tests | Generic? | Standalone branch |
|---|---|---|---|---|---|---|
| X1 | `7a528b7` | V2 checkpoints no longer require `onSave`/`onLoad` script callbacks; BOWS and legacy ARCV v1 still require `onLoad` | `src/script/lua_engine.cpp` | `tests/runtime_regressions.cpp` (save/load without handlers; variables restored) | yes | `candidate/save` (be03539; identical to `7a528b7`) |
| X2 | `c65a082` | Evaluate indexed keys in dotted paths (`a.(expr).b`) and `$$` indirect variable references | `src/script/expression.cpp`, `src/script/lua_engine.cpp` | `tests/iet_regressions.cpp` | yes | `candidate/index` (8653f0a) |
| X3 | `2e98377` | Parse IET tags split over lines (`[tag`, one attribute per line, `]`) and whitespace around `=` | `src/script/asb_parser.cpp`, `src/script/iet_parser.cpp` | `tests/iet_regressions.cpp` | yes | `candidate/multiline` (04db805) |
| X4 | `f8626f5` | Accept indented `[/lua]` closing tags and keep following tags | `src/script/asb_parser.cpp` | new `tests/iet_indented_lua_regressions.cpp`; `tests/CMakeLists.txt` | yes | `origin/pr/iet-indented-lua-close` (3b2a3a1) |
| X5 | `d050114` | `e:random()` returns the 16-bit range 0..65535 | `src/script/lua_engine.cpp` | new `tests/lua_random_range_regressions.cpp`; `tests/CMakeLists.txt` | yes (range only; see note) | `origin/pr/lua-random-16bit` (f55fa16) |
| X6 | `87f0fa6` | Resolve `$` variable references in FilterTag attributes before handing them to Lua filters | `src/script/lua_engine.cpp` | new `tests/lua_tag_filter_attrs_regressions.cpp`; `tests/CMakeLists.txt` | yes | `origin/pr/filtertag-resolve-attrs` (57c2a8a) |

Notes:

- The combined six-fix branch is recorded at `87f0fa6` as **38/38 ctest**
  (x55/main `README.md`). That is the baseline for these fixes; perform the
  normal upstream build/test pass per PR.
- `candidate/save` is byte-identical to `7a528b7`; the other single-fix
  branches exclude the other five fixes and their shared test edits. Prefer
  those branches for PRs over cherry-picking the combined x55/main commits.
- X5's (the `e:random` fix's) own README caveat applies: a range test cannot establish the original
  engine's distribution or random sequence.
- X1 is assumed by candidate 31 (autosave without a framework `onSave`);
  X2/X3/X4 are relevant to script parsing tests but are otherwise independent.
- The six fixes are already ancestors of `feat/portable-runtime`; if upstream
  accepts them, later candidates rebase onto them.

## 3. Commit inventory (`x55/main..5e48598`)

Disposition key: numbers are candidates in §4; "docs/local" is covered in §5.

| Commit | Subject | Disposition |
|---|---|---|
| `66120f4` | alreadyread tracking and skip-only-read gating | 5 |
| `8bb0e07` | persist game-level read history atomically | 6 |
| `c7b75f5` | PF8 mount differential regressions; no stale fallback on read error | 1 |
| `7ac411f` | pre-mark alreadyread to print filter; retain unread state during click-wait | 5 |
| `5efe8e6` | true cross-process restart test; reset page state on snapshot load | 6 |
| `90cb9ff` | `ARTC_TEST_DATA` env override for device test runs (test-only) | 6 (optional) |
| `5f5fae2` | boot queue, read-state, encoding and autoskip semantics | 5, 7, 8, 9 |
| `8da024b` | portable overlays, boot runtime, OS stage geometry, CLI modes | 7, 17, 18, 32 |
| `8948ad3` | docs: portable runtime, Mac integration, art3m1s diff | docs/local; 21 |
| `462bf67` | SDL/GLES drive harness; X55 FPS SHM writer | 32; X55 FPS part not upstream |
| `0937f28` | docs: WSL/X55 verification and candidate split | docs/local |
| `8bc06a4` | drive harness key down/up injection | 33 |
| `38a0ada` | indirect `calllua`/`call`/`jump` targets | 10 |
| `d9fa40e` | native history, full key roles and transition policy | 11, 12 |
| `b47d75f` | legacy D3D9 FX HLSL normalizer and shader diagnostics | 22 |
| `f6f181d` | docs: shader compatibility analysis and sample matrix | docs/local |
| `d397170` | dispatch key roles from the pre-callback keymap | 11 |
| `554658a` | promote HLSL integer literals in float expressions | 22 |
| `77a5a3d` | docs: second-round verification and PR candidates | docs/local |
| `565f76d` | reject truncated PF8 record tables | 2 |
| `9363870` | docs: post-X55 PF8 table validation note | docs/local |
| `2e8393f` | persist native backlog; align auto/voice semantics | 13, 14 |
| `0b3d479` | normalize D3D11 HLSL for ESSL | 23 |
| `b81deb3` | import native BOWG read-node history | 16 |
| `0e6a232` | implement `lyc mask=` and `[lyedit]` pixel operations | 24 |
| `d09788e` | persist logical BGM continuity in checkpoints | 15 |
| `1be0bf0` | docs: continuation results, audio-state analysis, compatibility | docs/local; compatibility text folds into 14/15/16/23/24 |
| `16f853a` | docs: repeated-QSAVE root cause and X55 follow-up limits | docs/local |
| `398ba3d` | docs: refine X55 extra-scene probe evidence | docs/local |
| `f7aab07` | preserve halted UI origin across QSAVE thunk | 3 |
| `8370711` | SDL2 audio backend for Linux hosts | 4 |
| `d4e3bae` | docs: X55 SDL audio and repeated-QSAVE fix | docs/local; SDL embedding text folds into 4 |
| `0821377` | HostVfs case-folded lookup, range reads, host writes | 19, 20 |
| `dc3a213` | per-face font cache, coverage glyph cache, real message metrics | 25, 26, 27 |
| `bacbff5` | audited native tags, Lua audio/engine APIs, unknown-tag audit | 28, 29, 30, 31 |
| `5e48598` | docs: tag audit, font/VFS integration, synthetic X55 BGM run | docs/local; embedding text folds into 4/19/20/29/30/31 |

## 4. Recommended PR queue

Numbers were re-assigned for dependency order. The old 1–20 mapping is at the
end of this section; no old candidate was dropped.

### 4.1 Standalone small fixes

#### 1. fix(pack): do not fall back to a stale lower-priority volume on read error — `c7b75f5`
- **Dependencies:** none. Individual diff applies cleanly to `origin/main`
  (textual check); later PF8/VFS candidates build on this read semantics.
- **Files:** `src/pack/pack_manager.cpp`; `tests/pf8_regressions.cpp` (+112).
- **Behaviour:** walk the pack chain backwards; once the highest-priority
  volume *contains* the entry, return that volume's read result. A read error
  no longer silently returns older bytes from a lower-priority volume. Adds
  base/patch mount differential regressions.
- **Tests:** `pf8_regressions` (mount chain, error handling); included in the
  recorded final-head 43/43 headless suite.
- **Generic / X55:** fully generic; no X55 content.
- **Risks:** intentional behaviour change for malformed/truncated high-priority
  packs (fail instead of stale success). `565f76d` (candidate 2) builds on it.

#### 2. fix(pack): reject truncated PF8 record tables — `565f76d` *(old #14)*
- **Dependencies:** land after 1 (same test file / Read semantics); no new API.
- **Files:** `src/pack/pf8_reader.cpp`; `tests/pf8_regressions.cpp`.
- **Behaviour:** require every declared record to fit before building the
  index; bound an impossible `file_count` before reserving. A table that ends
  early no longer opens as a partial index. Keeps the existing
  first-record-wins lookup and the no-stale-fallback read semantics from 1.
- **Tests:** truncated-table and huge-count regressions in `pf8_regressions`;
  recorded in the second-round **40/40 ctest** WSL run.
- **Generic / X55:** generic. Textual check: clean against `origin/main`.
- **Risks:** stricter opening of malformed packs (intended). The X55 binary
  built at `554658a` did not include this fix; do not cite that binary for it.

#### 3. fix(script): preserve halted UI origin across QSAVE thunk — `f7aab07`
- **Dependencies:** none; individual diff applies cleanly to `origin/main`
  (textual check). Intended as an independent small PR.
- **Files:** `src/script/asb_parser.cpp`, `src/script/asb_parser.h`;
  `tests/runtime_regressions.cpp` (+51).
- **Problem/behaviour:** `fn.push` jumps to a `popfuncNN` thunk as a call
  substitute. When an event interrupts a `[stop]`-parked choice screen, that
  halted origin is a real continuation; without it, `save.asb`'s `[return]`
  popped the choice caller frame, advanced the story behind the open choice
  and the next QSAVE read a mismatched backlog block
  (`backlog.lua:660 pairs(nil)`). `EndEvent` now preserves the halted origin
  when the event jumped to a `popfunc*` label. Other halted transfers (for
  example the yes/no dialog's `return_ui`) keep the previous skip behaviour.
  No title-script or backlog special case was added.
- **Tests:** synthetic `qsave_story.iet` + `save.iet` in `runtime_regressions`:
  two consecutive QSAVE events return to the halted choice, keep its caller
  frame, and leaving the choice consumes that frame exactly once. Recorded
  `41/41` AUTO/headless ctest at this commit. X55 v4 (local evidence):
  44 checkpoints committed, 0 ERROR, 0 `backlog.lua:660`, versus v3's
  1 committed save and 29 errors in the choice-screen window.
- **Generic / X55:** generic; no X55 path/name in the code or test. The root
  cause was found on a commercial sample, but the fix is framework-level.
- **Risks / review points:** the `popfunc` label-prefix check encodes the
  framework's function-stack thunk naming. Maintainers may prefer an explicit
  call/adopt flag over a name heuristic. Only event jumps are recorded
  (`Jump`, not `Call`); only halted frames with a valid wait are affected.
  Guard comments around `EndEvent` explain why other halted transfers differ.

#### 4. feat(audio): SDL2 audio backend — `8370711`
- **Dependencies:** none. `audio.cpp` and `cmake/ArtemisBackends.cmake` are
  unchanged between `origin/main` and this commit's parent; the individual
  diff applies cleanly to `origin/main` (textual check).
- **Files:** `cmake/ArtemisBackends.cmake`, `src/audio/audio.cpp`,
  `tests/CMakeLists.txt`, new `tests/sdl_audio_regressions.cpp` (130 lines).
- **Behaviour:** adds `ARTC_AUDIO_BACKEND=SDL`. One SDL audio device per
  logical voice, matching the Apple/OHAudio model: a shared feed thread
  decodes Vorbis into per-voice SPSC rings; the callback pads underruns,
  applies software gain/pan, counts presented frames and detects end.
  `Play`/`PlayStream`/`Stop`/`StopAll`/`PauseAll`/`ResumeAll`/`SetVolume`/
  `SetPan` are implemented. `AUTO` remains `NULL` so headless hosts stay
  silent; Android/OHOS/Apple are rejected. SDL2 comes from `find_package(SDL2)`
  or pkg-config.
- **Tests:** `sdl_audio_regressions` with `SDL_AUDIODRIVER=dummy` (looping
  voice, presentation clock, volume/pan, pause/resume freezing the clock, a
  voice created while paused, finite completion, `Stop`/`StopAll`/restart).
  Recorded `42/42` ctest in the explicit-SDL WSL build (and `41/41` AUTO) at
  this commit; final head records `44/44` SDL and `43/43` headless.
- **Generic / X55:** the implementation and build option are generic. Only
  comments mention X55 (`audio.cpp` "X55 sysroot…"/"Linux/X55 SDL2 audio
  backend"; CMake comment about the X55 toolchain). `SDL_DISABLE_IMMINTRIN_H`
  is a portable guard against an architecture-neutral `SDL_config.h` pulling
  x86 intrinsic headers; reword the comment and keep the guard. X55's
  `ARTC_AUDIO_SDL`/external-target link convention is downstream build glue
  and is not part of this commit.
- **Risks / limits:** the SDL dummy driver allows one device at a time, so
  multi-voice concurrency is not asserted by the unit test; it is covered by
  recorded X55 PulseAudio runs (concurrent 44.1/48 kHz streams, 0 open
  failures, 0 underrun warnings, monitor RMS 5065.5/peak 21980). The X55
  test pack lacks the real title/in-game BGM assets, so real-sample BGM
  restore was not demonstrated; the later synthetic OGG run closes the
  backend/restore gap only (recorded 2 plays, RMS 1663.4/peak 3038, restore
  before continuation, unchanged QSAVE hash). Do not claim full-game audio
  validation. `ARTC_AUDIO_BACKEND` becomes a new public build surface.
- **PulseAudio close race (X55, found during real play):** SDL2's
  `PULSEAUDIO_CloseDevice` can free its stream state while libpulse still
  invokes the write callback; the X55 real-play session aborted in the
  `PulseMainloop` thread with `corrupted double-linked list` after 46 SDL
  play tracks. The signature matches a known SDL2 defect with a one-line
  upstream fix (clear the write callback under the mainloop lock before
  disconnect; see [AnyPS5 PR #26132](https://github.com/boykopovar/AnyPS5/pull/26132)).
  The backend opens one SDL device per voice, so replacing a voice exercises
  that close path. On X55, `SDL_AUDIODRIVER=alsa` (PipeWire ALSA plugin to
  the same Pulse sink) is the verified workaround: 10,500 frames / 309
  prints / 60 `seplay` without an abort. Before upstream, either require an
  SDL2 build with the close fix, document the ALSA workaround, or redesign
  the backend to keep/reuse devices instead of closing per voice. Details in
  `docs/verification-20270102.md`.

### 4.2 Script, state and audio semantics

#### 5. feat(script): alreadyread tracking, macro identity and skip-only-read gating — `66120f4` + `7ac411f` + alreadyread part of `5f5fae2` *(old #3, expanded)*
- **Dependencies:** none before it; candidate 6 follows. Extract only the
  alreadyread/macro hunks from `5f5fae2`; the boot-queue, encoding and autoskip
  hunks are candidates 7/8/9.
- **Files:** `src/save/read_history.h`, `src/save/read_history.cpp` (new);
  `src/script/asb_parser.*`, `src/script/lua_engine.*`,
  `src/script/lua_tags_text.cpp`, `src/script/lua_tags_input.cpp`,
  `src/script/lua_tag_dispatch.cpp`; `tests/alreadyread_regressions.cpp`.
- **Behaviour:** per-script/per-position read history; `status.alreadyread`
  exposed before the mark; unread state stays sticky across multiple prints
  until the click-wait ends; macro prints are attributed to the caller line;
  skip-only-read stops on unread pages; `[alreadyread mode=0]`,
  `[skip unread=1]`, Ctrl-hold role 14. A same-text/different-line and
  same-line-number/different-script fixture prevents text or line-only
  matching.
- **Tests:** the synthetic suite `alreadyread_regressions.cpp` is born in
  `8bb0e07` (candidate 6) and extended by `7ac411f`; `5f5fae2` adds
  macro-identity and mixed unread/read page cases there and in
  `runtime_regressions.cpp`. Recorded in the final-head 43/43 headless suite.
  Because the test file exercises both gating and persistence, the practical
  choices are (a) land 5 and 6 together as one PR with two commits
  (recommended), or (b) split the test file so the tracking/gating fixtures
  travel with 5. Do not submit 5 with a suite that needs 6's implementation.
- **Generic / X55:** generic; synthetic fixtures only.
- **Risks:** `5f5fae2` interleaves several behaviours; split by file/hunk and
  keep `alreadyread_regressions` plus its `runtime_regressions` additions
  together. Read-history semantics affect skip behaviour; test mode=0 and
  unread/read mixtures.

#### 6. feat(save): persist game-level read history across restarts — `8bb0e07` + `5efe8e6` (+ optional `90cb9ff`) *(new)*
- **Dependencies:** 5 (read history); consider one combined PR with 5 because
  the shared `alreadyread_regressions` suite lands here. `5efe8e6` also
  contains a two-line `LoadSnapshot` source reset needed by the cross-process
  test; keep it.
- **Files:** `src/script/lua_engine.cpp`, `src/script/lua_engine.h`;
  `tests/alreadyread_regressions.cpp` (+455, +77); `tests/CMakeLists.txt`.
  `90cb9ff` only changes the test's font-data lookup to honour
  `ARTC_TEST_DATA`.
- **Behaviour:** `aread_compat.dat` is written atomically with
  `WriteSaveFile` (O_EXCL/fsync/rename), loaded in `LoadSystemData`, saved
  when dirty through `SaveSystemData`/destructor, and rejected as a
  checkpoint slot. Corrupt/empty/truncated files are tolerated; save
  directories are isolated. `5efe8e6` verifies a true cross-process restart
  and that an ordinary snapshot load does not clear read history.
- **Tests:** `alreadyread_regressions` covers cross-process/fresh-instance
  persistence, snapshot preservation, save-dir isolation, corrupt/empty/
  truncated files and read-only write errors.
- **Generic / X55:** generic. `90cb9ff` is test-only: fold into the test
  commit or drop if upstream does not want an environment override for
  `ARTC_TEST_DATA` (device-run convenience only).
- **Risks:** new sidecar file/name (`aread_compat.dat`) and a destructor write
  side effect; confirm upstream naming/ownership policy. Single-writer
  assumptions for one save directory. Candidate 16 (BOWG import) checks for
  the presence of `aread_compat.dat`, so it follows this PR.

#### 7. fix(script): unify boot/estag queue semantics — `5f5fae2` (queue part) + `BootFramework` part of `8da024b` *(old #1)*
- **Dependencies:** none logically; split from 5/8/9 and from 17/18/32.
- **Files:** `src/script/asb_parser.*`, `src/core/engine_context.*`;
  `tests/runtime_regressions.cpp`, `tests/engine_context_regressions.cpp`.
- **Behaviour:** queued-call barrier/drain in `AsbRunner`; command-boundary
  drain of Lua `e:tag`/`e:enqueueTag`; execute `system/first.iet` through
  `AsbRunner` and drain the boot queue deterministically. Frameworks that
  enqueue system scripts/estag chains from `system_initlua` no longer
  deadlock or initialize out of order.
- **Tests:** engine/script regressions record boot-queue order; final-head
  recorded suite includes them.
- **Generic / X55:** generic.
- **Risks:** changes boot/initialisation order; requires the shared
  `5f5fae2`/`8da024b` hunk split. Keep handler-install ordering comments and
  the existing `BootFramework` semantics.

#### 8. fix(script): native `e:convertEncoding` and persistent-bank defaults — `5f5fae2` (encoding/defaults part) *(old #2)*
- **Dependencies:** none; split from 5/7/9.
- **Files:** `src/script/lua_engine.*`; `tests/engine_context_regressions.cpp`
  (the `convertEncoding`/bank-default assertions were added by `8da024b`'s
  engine-test hunk; carry those cases if this PR lands before 17),
  `tests/runtime_regressions.cpp` (defaults where present).
- **Behaviour:** UTF-8↔CP932 raw-byte conversion; restores native
  unknown-variable defaults (`g.*`/`st.*`/`f.*` → `"0"`, scratch banks → `""`)
  and managed `s.*` keys. No sample-specific logic.
- **Tests:** encoding and default-bank regressions.
- **Generic / X55:** generic.
- **Risks:** restoring defaults can change apps that depended on empty
  strings; CP932 table coverage is bounded to the documented conversion.

#### 9. fix(script): autoskip_disable and cursor-sync hover retry — `5f5fae2` (autoskip/hover part) *(old #4)*
- **Dependencies:** none; split from 5/7/8.
- **Files:** `src/script/lua_tags_input.cpp`, `src/script/lua_tag_dispatch.cpp`,
  `src/script/lua_engine.cpp`; `tests/runtime_regressions.cpp`.
- **Behaviour:** script-level cancel of auto/command skip; a cached hover
  retries a refused over handler so cursor-sync buttons activate.
- **Tests:** synthetic autoskip and click-cursor-retry regressions.
- **Generic / X55:** generic.
- **Risks:** input/auto state transitions; keep the existing gating rules
  (`rp` is not a click-wait).

#### 10. fix(script): resolve variables in indirect calllua/call/jump targets — `38a0ada` *(old #10)*
- **Dependencies:** none; individual diff applies cleanly to `origin/main`
  (textual check).
- **Files:** `src/script/asb_parser.cpp`, `src/script/iet_interpreter.cpp`;
  `tests/asb_runner_regressions.cpp` (+31), `tests/iet_regressions.cpp` (+19).
- **Behaviour:** resolve `function="$t.lua"` and variable `file`/`label` in
  `calllua`/`call`/`jump` through `ResolveValue` in both `AsbRunner` and
  `IetRunner`. Needed by shared dialog/return stubs.
- **Tests:** synthetic indirect callbacks and cross-file targets in both
  execution paths.
- **Generic / X55:** generic.
- **Risks:** undefined/empty variable targets resolve like other expressions;
  keep both runners consistent.

#### 11. feat(script): full keyconfig roles, hide/avoid and transition policy — `d9fa40e` (non-history part) + `d397170` *(old #12)*
- **Dependencies:** none logically; split from 12 (same `d9fa40e` commit).
  `d397170` builds on the key-role work and should follow it.
- **Files:** `src/script/lua_engine.*`, `src/script/lua_tags_input.cpp`,
  `src/script/lua_tags_layer.cpp`, `src/script/lua_tags_nav.cpp`,
  `src/script/lua_tags_text.cpp`, `src/script/lua_tag_dispatch.cpp`
  (inspect hunks), `src/render/compositor.*`;
  `tests/runtime_regressions.cpp` (+183), `tests/alreadyread_regressions.cpp`.
- **Behaviour:** all core keyconfig roles with default Windows keymap;
  explicit-empty disable; hide/avoid state; `[trans]` `type`/`input`;
  link-choice skip protection; quiet load resets; headless `savess` thumbnail
  degradation with an explicit diagnostic. `d397170`: snapshot the keymap
  before input dispatch so a synchronous `setonpush` that starts skip/auto
  while rebinding the same key does not make the new stop role apply to the
  starting edge.
- **Tests:** role dispatch, same-edge start/stop, transition type/input,
  link-choice protection, hide/avoid in `runtime_regressions`.
- **Generic / X55:** generic; wheel/gamepad host plumbing remains separate.
- **Risks:** large mixed commit; derive this PR from non-history hunks and
  keep `lua_tags_text.cpp`/`lua_tag_dispatch.cpp` ownership explicit. Default
  keymap and transition changes are observable; review host expectations.
  `d397170` is a separate small fix and could be its own PR.

#### 12. feat(script): native backlog/message-tag history — `d9fa40e` (history part) *(old #11)*
- **Dependencies:** none; split from 11.
- **Files:** `src/script/lua_engine.*`, `src/script/lua_tags_text.cpp`,
  `src/script/lua_tags_var.cpp`; `tests/runtime_regressions.cpp`.
- **Behaviour:** `writebacklog`/`backlog` settings, page capture on `rp`, and
  `get_backlog_size`/`get_backlog_tags`/`get_message_tags` pseudo-arrays.
  Native backlog is **not** persisted in this PR; persistence is candidate 13.
- **Tests:** history pseudo-array and page-capture regressions.
- **Generic / X55:** generic.
- **Risks:** page-capture semantics and bounded history; split hunks from 11
  and from `lua_tag_dispatch.cpp`.

#### 13. feat(script): persist native backlog history — `2e8393f` (backlog part) *(old #15)*
- **Dependencies:** 12 (in-memory backlog). This PR introduces ARCV v3; 15
  later raises the format to v4, so land 13 before 15. Split from 14 (the
  other half of `2e8393f`).
- **Files:** `src/save/checkpoint.*`, `src/script/lua_engine.*`;
  `tests/checkpoint_regressions.cpp`, `tests/runtime_regressions.cpp`.
- **Behaviour:** ARCV v3 writes completed native backlog pages plus
  `writebacklog`/`backlog` configuration; v2 decodes with an empty default
  backlog. Ordering and compatibility tests.
- **Tests:** checkpoint container, v2 decode compatibility and save/load
  ordering regressions.
- **Generic / X55:** generic.
- **Risks:** checkpoint format evolution; coordinate version numbering with
  15 (ARCV v4 BGM) and 16 (BOWG import). Split from the auto/voice hunks.

#### 14. fix(script): auto physical-click and voice-channel parity — `2e8393f` (auto/voice part) *(old #16)*
- **Dependencies:** split from 13; introduces `voice_channels_`
  classification used by 30. `d09788e` (15) and the volume API (30) follow.
- **Files:** `src/script/lua_engine.*`, `src/script/lua_tags_audio.cpp`,
  `src/script/lua_tag_dispatch.cpp`; `tests/runtime_regressions.cpp` (the
  auto/voice hunks share this file with 13; the source commit adds a combined
  113 lines there).
- **Behaviour:** only physical pointer clicks cancel auto mode (dummy Decide
  advances without stopping it); empty automode `syncse` waits on tracked
  voice channels; `voice`/`vstop`/`vfade`/`vpan`, fade-in/out aliases and
  `/voice` are routed with voice auto ids.
- **Tests:** auto-mode click cases, empty `syncse` gating and voice routing.
- **Generic / X55:** generic.
- **Risks:** auto-mode and channel classification are subtle; keep the
  `voice_channels_` helper in this PR because 30 depends on it.

#### 15. feat(audio): persist logical BGM continuity in checkpoints — `d09788e` *(old #20)*
- **Dependencies:** 13 (ARCV v3 base; this PR raises it to v4) and the
  x55/main V2 checkpoint work for compatibility. Candidate 14 is adjacent
  (same source commit `2e8393f`) but not a semantic prerequisite; it can land
  before or after. Introduces `AudioChannels::SnapshotChannel`, used by 30.
- **Files:** `src/audio/audio_channels.*`, `src/save/checkpoint.*`,
  `src/script/lua_engine.cpp`; `tests/checkpoint_regressions.cpp`,
  `tests/runtime_regressions.cpp`.
- **Behaviour:** ARCV v4 optional BGM record (resolved file, loop, target
  gain/pan). Snapshot the current audible track only, excluding retiring
  crossfade tracks and stopping/non-playing channels. Load restores BGM
  before `onLoad`; SE/voice, finish handlers and playback position remain
  script/backend-owned. v2/v3 still decode with an empty audio record.
- **Tests:** container, compatibility and Save/Load ordering regressions;
  recorded X55 synthetic OGG QLOAD run restores `tone_b` at vol 400 before
  continuation (local evidence, not a substitute for the synthetic tests).
- **Generic / X55:** generic design; documented decision is BGM-only, not a
  full audio snapshot.
- **Risks:** scope is deliberately BGM-only; `LoadSnapshot` ordering with
  `onLoad`; coordinate v4 with 13/16. Later candidate 30 rescales restored
  effective gains by the current volume multipliers.

#### 16. feat(script): import native BOWG read-node history — `b81deb3` *(old #17)*
- **Dependencies:** 5 and 6 (read history and `aread_compat.dat` semantics).
- **Files:** `src/save/read_history.*`, `src/script/lua_engine.cpp`
  (`LoadSystemData`); `tests/alreadyread_regressions.cpp` (+182),
  `tests/runtime_regressions.cpp` (+71).
- **Behaviour:** BOWG field 1 stores 0-based native node indices.
  `ReadHistory::ImportNative` maps node→`AsbLine::lineno` with a conservative
  compiled-`.asb`-only resolver (labels, unresolved nodes and text scripts
  skipped). `LoadSystemData` merges only after variable-graph validation and
  only when no `aread_compat.dat` exists; imported history is persisted by
  the next `SaveSystemData`; `saveg.dat` is never rewritten.
- **Tests:** helper and end-to-end synthetic regressions (import, merge
  rules, persistence, no rewrite of `saveg.dat`).
- **Generic / X55:** generic; no sample data.
- **Risks:** mapping is intentionally conservative and does not cover `.iet`
  sets until a native-node-compatible parser exists; BOWG field semantics are
  compatibility assumptions. Keep the "do not rewrite native saves" rule.

### 4.3 Portable runtime and host VFS

#### 17. feat(pack): portable ordered overlays, origin API and Unicode paths — `8da024b` (portable part) *(old #5)*
- **Dependencies:** none logically; split from 7/18/32. Candidate 19 refactors
  its pack lookup through HostVfs, so land 17 first if both are accepted.
- **Files:** `src/pack/portable_layout.*` (new), `src/pack/pack_manager.*`,
  `src/pack/pf8_reader.cpp`, `src/util/save_storage.cpp`,
  `src/core/engine_context.*`, CLI plumbing in `src/cli/artc.cpp` /
  `src/cli/host_drive.cpp` (harness modes; see 32);
  `tests/CMakeLists.txt`, `tests/engine_context_regressions.cpp`,
  `tests/portable_regressions.cpp`.
- **Behaviour:** host-selectable `Game → common → platform → device` overlay
  order (later wins), provenance/origin reporting (`ARTC_RESOURCE_TRACE`),
  read-only Game/Save separation, UTF-8/Unicode and space paths (wide
  Windows I/O), explicit save directory, portable root and multi-instance
  isolation via `EngineContext::OpenPortable` / `PortableLayout`. Launcher
  platform/device policy stays outside the engine.
- **Tests:** `portable_regressions` (377 lines) and
  `engine_context_regressions` (+82): overlay precedence, read-only Game,
  moved roots, explicit save dir, multi-instance isolation.
- **Generic / X55:** generic. `portable_layout.h` uses `x55` only as an
  example device-layer name; rename the example. No X55 path constants in the
  engine layout code.
- **Risks:** large mixed commit; split `BootFramework` (7), OS stage (18) and
  CLI/harness changes out. Review discovery policy (conventional
  `Patches/common`, `Patches/macos`, etc.) for host neutrality and the
  write-protection model. `docs/portable-runtime.md` should be edited down
  for upstream (see 21).

#### 18. fix(core): stage geometry follows the host OS section — `8da024b` (stage part) *(old #6)*
- **Dependencies:** none; split hunk from 17.
- **Files:** `src/core/engine_context.cpp`;
  `tests/engine_context_regressions.cpp`.
- **Behaviour:** stage design resolution follows the host OS section
  (`[WINDOWS]` for desktop packs) rather than defaulting to the Android
  section.
- **Tests:** engine regression for stage geometry/OS selection.
- **Generic / X55:** generic.
- **Risks:** precedence between host OS and ini sections; check existing
  Android/JNI default behaviour is unchanged. Could ride with 17 if reviewers
  prefer, but it is a clean separate fix.

#### 19. feat(vfs): HostVfs from ordered roots and read-only PackManager namespace (case-folded lookup, ReadRange, Stat, List) — `0821377` (read core) *(new)*
- **Dependencies:** 17 (overlays/`PortableLayout`; `overlays_` and the overlay
  model are prerequisites), 1 (no-stale-fallback semantics; `ResolveFile`
  reimplements it). The combined commit conflicts on `origin/main`; raise it
  on the accepted overlay/read stack or rebase. Split write/delete into 20.
- **Files:** new `src/pack/host_vfs.h` (155 lines), `src/pack/host_vfs.cpp`
  (1034 lines); `src/pack/pack_manager.h/.cpp`;
  `tests/CMakeLists.txt`; new `tests/host_vfs_regressions.cpp` (1424 lines).
- **Behaviour:** reusable `HostVfs` over ordered directory roots with lazy
  case-folded directory indexes and optional provider callbacks. One
  path-safe logical namespace for overlays (later wins) > pack chain (later
  wins) > loose files. Resolution: exact spelling first, then folded index
  (ASCII fold; `\` and `/` equivalent; non-ASCII bytes preserved). Reject
  absolute paths, drive/colon/ADS forms, NUL and `..` segments; skip
  symlinks and unreadable directories; origin strings keep real on-disk
  spelling (`overlay:<label>`, `pfs:<path>`, `loose:<full>`).
  `PackManager` exposes `ReadRange`, `Stat`, `List` and `ReadWithOrigin`;
  PF8 range reads use entry-relative XOR phase; packed files report mtime 0
  and metadata is merged across layers; `FindFont` goes through the same
  resolution. `FileProvider` keeps legacy `openRead`/`list`/`read` and appends
  `stat`/`readRange`/`write`/`deleteFile`; callbacks receive root-qualified
  candidate paths; a declined/missing read callback falls back to that root's
  filesystem, while a supplied `stat` callback is authoritative for range
  reads. Pack/overlay layers stay read-only.
- **Tests:** `host_vfs_regressions`: path-safety helpers, case-folded loose
  and overlay priority, origin consistency, parent/child `Read`/`Exists`,
  merged listings, range reads at non-zero offsets across the PF8 XOR phase,
  `Stat`/mtime, legacy provider compatibility, traversal rejection. Recorded
  final-head **43/43** headless and **44/44** SDL ctest include this suite.
- **Generic / X55:** generic; synthetic fixtures; no GL needed. No X55 path
  or title data.
- **Risks:**
  - Lookup semantics change from exact-name matching to ASCII-case-folded
    and separator-normalised lookup for loose/overlay files; files that were
    previously missing may now resolve. Within a root an exact spelling wins;
    case collisions in the folded index keep the first entry inserted
    (`emplace` on the folded key; entries are sorted within each directory but
    traversal is depth-first). Review this policy.
  - The lazy index scans a root on the first non-exact lookup (unreadable
    dirs skipped, symlinks excluded); large roots pay that cost once.
  - Provider callbacks now also serve overlay roots (explicitly tested);
    hosts that only expected base-loose callbacks must be audited.
  - `FileProvider` changes from a nested struct to `HostVfs::Provider`; source
    compatibility is kept, but ABI/type identity and callback call patterns
    change.
  - `host_vfs_regressions` is large; reviewers may ask to split the direct
    HostVfs tests from PackManager integration tests.

#### 20. feat(vfs): HostVfs write/delete and provider write/delete extensions — `0821377` (mutation part) *(new)*
- **Dependencies:** 19 (HostVfs + PackManager integration).
- **Files:** same commit; write/delete and provider blocks in
  `src/pack/host_vfs.{h,cpp}`, `src/pack/pack_manager.{h,cpp}`,
  `tests/host_vfs_regressions.cpp`.
- **Behaviour:** `Write`/`Delete` target only the base loose root or a host
  `write`/`deleteFile` callback; packed entries/packed directories and
  overlay entries are always rejected, so pack bytes and overlay layers are
  never modified. Writes overwrite in place keeping the real spelling or
  create parents under the base loose root; deletes are idempotent and never
  remove directories. `SetLooseWritable(false)` / `SetWritableRoot()` gate
  filesystem writes (the base loose root is writable by default for
  compatibility). Traversal, empty names, symlinks and directories are
  rejected.
- **Tests:** `host_vfs_regressions` write/delete/provider blocks (provider
  write not touching the filesystem, create/delete/list round trips,
  read-only roots, rejected writes not invoking provider write, legacy
  providers).
- **Generic / X55:** generic.
- **Risks:** this adds a write surface that did not exist before; security
  policy (path traversal, symlinks, packed/overlay immutability) is the main
  review item. Provider write/delete semantics (write returns true when
  stored; delete true when removed or already absent) must be documented for
  host authors. Consider making the whole write/delete surface opt-in or a
  separate PR (this split) so read-only hosts can adopt 19 first.

#### 21. docs: portable runtime contract and Mac host integration — `8948ad3` (+ portable-runtime/embedding portions of later docs commits) *(old #7)*
- **Dependencies:** 17/18 (and code PRs for embedding sections). This is a
  docs-only candidate; docs-only commits are otherwise dropped (see §5).
- **Files:** `docs/portable-runtime.md`,
  `docs/mac-portable-integration.md` (no Mac GUI code), and relevant
  `docs/embedding.md` sections. Do **not** upstream `README.md`.
- **Behaviour:** documents the Game/Save/Patches overlay contract,
  `PackManager` origin/logging API, CLI harness, and a macOS host integration
  contract. For upstream, remove/relocate X55 harness options, device paths,
  verification counts and commercial-sample evidence; target
  `README.upstream.md` if a README link is needed. The Mac document gives
  validation commands and open coordination points; no macOS run was
  recorded for this audit.
- **Tests:** none (docs). Link checks only.
- **Generic / X55:** concepts generic; current text contains X55 and local
  verification details. Review before submitting.
- **Risks:** `docs/art3m1s-core-diff.md` is a local design-reference diff and
  should stay local (MPL-2.0 reference only). Split portable-runtime text
  so it lands with the code PRs rather than as a standalone doc dump.

### 4.4 Rendering

#### 22. fix(render): legacy FX HLSL normalizer and shader diagnostics — `b47d75f` + `554658a` *(old #13)*
- **Dependencies:** `554658a` builds on `b47d75f`; `b47d75f`'s individual
  diff applies cleanly to `origin/main` (textual check), `554658a` does not
  apply alone. 23 builds on both.
- **Files:** `src/render/hlsl_glsl.*`, `src/render/layer_shader.*`;
  `tests/hlsl_glsl_regressions.cpp`, `tests/compositor_regressions.cpp`.
- **Behaviour:** strict legacy D3D9 FX normalizer (texture/sampler_state,
  globals→uniforms, `out COLOR0` entry, helpers, technique/vs removal, ESSL
  prelude), keeps register-style support, rejects DX11 HLSL with a specific
  reason, and includes the shader id in translate/compile/link diagnostics.
  `554658a` promotes integer tokens outside array subscripts to float
  literals (ESSL 1.00 rejects mixed float/int arithmetic). No compiler
  dependency added and no game shader committed.
- **Tests:** pure translation tests plus a real-GLES synthetic execution
  fixture; 31/31 extracted legacy files translate (out-of-tree corpus; only
  synthetic fixtures committed). Recorded in the second-round WSL test run and
  focused GLES run; the former GLES `compositor_regressions` border failure
  under Mesa was resolved by the test infrastructure in `1ec75b3`.
- **Generic / X55:** generic; text extraction/corpus was local research.
- **Risks:** normalizer scope/source-shape assumptions; diagnostics may be
  noisy; GLES execution is only partially covered in the recorded matrix.

#### 23. feat(render): normalize D3D11 HLSL for ESSL — `0b3d479` *(old #18)*
- **Dependencies:** 22 (stacked; `0b3d479` conflicts alone on `origin/main`).
- **Files:** `src/render/hlsl_glsl.*`, `tests/hlsl_glsl_regressions.cpp`.
- **Behaviour:** common struct/`TEXCOORD` result inputs, `cbuffer` globals
  flattened to uniforms, `Texture2D`/`SamplerState`/`Sample`, return-style
  entries, helper functions and integer-literal promotion. Unsupported
  reflection/method/storage shapes fail before GL with a reason. Legacy FX
  and register-style behaviour unchanged.
- **Tests:** synthetic positive/negative translation shapes; recorded
  out-of-tree corpus 30/31 translate and validate as ESSL 1.00 (remaining
  file is genuinely unbalanced). No corpus files committed.
- **Generic / X55:** generic.
- **Risks:** strict rejection may surface new diagnostics on shapes the
  corpus did not cover; keep the negative tests. Coordinate with 22's
  diagnostics and any GLES harness.

#### 24. feat(render): `lyc mask=` and `[lyedit]` pixel operations — `0e6a232` *(old #19)*
- **Dependencies:** none; individual diff applies cleanly to `origin/main`
  (textual check). Later font work (25–27) also edits `compositor.cpp`; land
  this first or rebase.
- **Files:** `src/render/compositor.*`, `src/script/lua_tags_layer.cpp`;
  `tests/CMakeLists.txt`, `tests/compositor_regressions.cpp` (+145), new
  `tests/layer_image_ops_regressions.cpp` (153 lines).
- **Behaviour:** GL-free mask alpha composition and six `[lyedit]` CPU modes
  (negative/gray/sepia/add/multiply/blend); route `[lyc mask=]` and
  `[lyedit mode=]` through the compositor; preserve legacy `lyedit` reload
  behaviour when `mode` is absent; capture, validate and restore mask/edit
  steps in ARCV. Missing/empty mask files fall back to the base image; unknown
  edit modes leave pixels unchanged.
- **Tests:** headless pixel-op assertions and ARCV replay in
  `layer_image_ops_regressions` / `compositor_regressions`; real-GLES
  compositor fixtures recorded in the second-round report and the full GLES
  run. Included in final-head 43/43 headless.
- **Generic / X55:** generic; synthetic images.
- **Risks:** pixel-operation exactness and mask semantics vs the original
  engine; ARCV step capture/validation; GL fixture coverage under Mesa.

#### 25. feat(render): color-free coverage glyph atlas cache — `dc3a213` (coverage block) *(new)*
- **Dependencies:** none new; conflicts with 24 and earlier render changes in
  `compositor.cpp`; rebase. 26/27 build on this.
- **Files:** `src/render/glyph_atlas.h`, `src/render/glyph_atlas.cpp`;
  coverage-shader and `TextGlyph` colour changes in
  `src/render/compositor.h/.cpp`;
  `tests/glyph_atlas_regressions.cpp`, `tests/font_style_regressions.cpp`,
  `tests/compositor_regressions.cpp`.
- **Behaviour:** glyph cell identity becomes (face, glyph, scale, outline)
  without fill/outline colours (the old colour fields remain in `Key` for
  source compatibility and are ignored by comparison); atlas pages store
  colour-free coverage (R=fill, G=outline/edge, A=fill+edge, B=0). The main
  shader reconstructs straight-alpha RGB from per-vertex fill/outline colours
  only for glyph batches (`u_use_coverage=1`); ordinary textures, meshes,
  masks and the final scene composite keep their previous path. Recolouring
  hits the same cell; ruby glyphs carry the same style colours as base text.
- **Tests:** `glyph_atlas_regressions` (recolor hit, page coverage invariants
  A=R+G, B=0, outline/face/scale distinction, GL-free); `font_style_regressions`
  (green-glyph rendering and real GL layout); `compositor_regressions`
  updated to sample the actual outlined border pixel `At(6,4)`.
- **Generic / X55:** generic. No title assets.
- **Risks:** shader path affects every glyph draw; colour math review and real
  GLES verification are essential. Headless tests only cover atlas storage,
  not shader output. `AGENT.md` glyph-cache rules updated in this commit must
  travel with it. With `1ec75b3` the full GLES suite is clean (45/45 NULL
  audio, 46/46 SDL); a render PR that does not include that test
  infrastructure should cite its focused GLES suites and its own CI result.

#### 26. feat(render): per-face font cache and `-medium`/`_medium` fallback — `dc3a213` (face block) *(new)*
- **Dependencies:** 25 (atlas key/coverage changes); can be reviewed as part
  of the same source commit. 27 follows.
- **Files:** `src/render/compositor.h`, `src/render/compositor.cpp`;
  `tests/font_layout_regressions.cpp` (new, 218 lines; fallback/face parts),
  `tests/glyph_atlas_regressions.cpp` (face identity).
- **Behaviour:** cache font faces by resolved pack path so switching faces
  keeps glyph-atlas pages; missing `-medium`/`_medium` faces resolve through
  `regular` then `bold` in the same family (`FontFallbackCandidates`,
  `FontLoadCandidates`, `ResolveFontFacePath` pure helpers); the requested
  face always wins when present; failed loads keep the active face; face ids
  enter the atlas key and are monotonic. `ReleaseGl` drops atlas pages but
  keeps face bytes for re-selection.
- **Tests:** fallback candidate/resolution tests (case/separator/extension
  variants, negative cases), face identity and atlas hit/miss tests; recorded
  headless 43/43 and SDL 44/44 at final head; GLES focused suites pass.
- **Generic / X55:** generic; synthetic font fixtures.
- **Risks:** cache/memory growth across faces and atlas pages; fallback policy
  (single `regular`→`bold` walk) is a behavioural choice; switching-face
  lifetime and `ReleaseGl` interactions need review.

#### 27. feat(render): real message-layer text metrics and `InvalidateFontCache` — `dc3a213` (metrics/invalidate block) *(new)*
- **Dependencies:** 25 and 26 (atlas/face cache internals). `e:restoreFontCache`
  script wiring is in candidate 30; without it `InvalidateFontCache` is only
  a host API.
- **Files:** `src/render/compositor.h`, `src/render/compositor.cpp`
  (`TextMetricsForLayer`, `text_line_width`/`text_laid_out`,
  `InvalidateFontCache`); `src/script/lua_tags_var.cpp`
  (`get_message_layer_width/height/line_width`);
  `tests/font_layout_regressions.cpp` (invalid-cache/headless parts),
  `tests/font_style_regressions.cpp` (real GL metrics and Lua values),
  `docs/optimization-tier1.md`. The Lua-engine headless fallback test and the
  `e:restoreFontCache` call-site test live in `tests/runtime_regressions.cpp`
  and arrive with candidate 30.
- **Behaviour:** real width/height/last-line-width from the active message
  layer layout, including `outline*2` padding; `var system=get_message_layer_*`
  uses it on GL. Headless hosts without a rasterizer report width=0,
  line_width=0 and keep the previous font-tag height approximation for
  `get_message_layer_height`. `InvalidateFontCache` drops faces/atlas/GL page
  textures and clears text layers that referenced the atlas; ids stay
  monotonic; safe before `Init`, without GL, and idempotent.
- **Tests:** GL metrics (for example recorded width 32 / height 26 /
  last-line width 20), invalidation contracts, and headless
  `TextMetricsForLayer` invalid results in `font_layout_regressions`;
  `e:restoreFontCache` invalidation and the Lua headless fallback (height 37,
  width/line width 0) are asserted in the tag/API tests (candidate 30).
  Recorded final-head 43/43 headless and 44/44 SDL; GLES focused
  `font_layout_regressions`/`font_style_regressions` pass.
- **Generic / X55:** generic.
- **Risks:** metric definition (outline padding, last-line width, wrapping) is
  a contract choice; values are only meaningful with the GL renderer; cache
  invalidation must not leave dangling layer glyph references; headless
  approximations must be documented. Split from 25/26 if maintainers prefer
  three focused PRs (suggested order 25 → 26 → 27).

### 4.5 Audited native tags and Lua APIs (`bacbff5`)

`bacbff5` is one large commit; submit as four PRs in the order 28 → 29 → 30 →
31. 30 assumes 11/14/15/27; 31 assumes X1 (V2 checkpoint) and 11 (6/15 enrich
persisted state but are not hard prerequisites). The existing unknown-tag
audit should land first and independently.

#### 28. feat(script): unknown native-tag audit (one WARN per name) — `bacbff5` (audit block) *(new)*
- **Dependencies:** none; independent of the tag additions.
- **Files:** `src/script/lua_tag_dispatch.cpp` (`ReportUnknownTag`,
  `TagFilterHandles`, `l_tag` tail); `src/script/lua_engine.h`,
  `src/script/lua_engine.cpp` (`DispatchTag` marker);
  `tests/runtime_regressions.cpp`, `tests/asb_runner_regressions.cpp`.
- **Behaviour:** after the native dispatch chain, emit
  `WARN unknown native tag: <name>` once per name for tags not claimed by a
  raw/exact handler, the `seton*`/`delon*` family, a Lua global fallback, or
  an `e:setTagFilter` handler (including dotted names). Lua `e:tag` and
  runner-driven dispatch both pass through `l_tag` and share the dedup set.
  `tag[trace]` stays the per-execution trace, not the warning path.
  **Review note:** `dispatch_tag_pending_` is set in `DispatchTag` and cleared
  in `l_tag`, but a repo-wide grep shows it is never read. The comment's
  "malformed bridge call cannot suppress the next audit" protection is
  therefore not implemented by that flag; the WARN logic does not depend on
  it. Remove the dead flag or make its use explicit before upstream.
- **Tests:** runtime audit block (once per name, no false positives for
  globals/prefix/filter tags, `/font` and `var` not reported);
  `asb_runner_regressions` trace assertions tightened to match
  `tag[trace]: X` because the log sink now also captures warnings.
- **Generic / X55:** generic. Frequency data behind it is local audit
  evidence only.
- **Risks:** warning noise on real games; dedup set lifetime; filter-table
  traversal; a known handler that declines for a gate is still considered
  known. Keep the "do not add UNIMPLEMENTED errors" rule.

#### 29. feat(script): high-frequency host-helper tags (`/font`, mouse, file, caption, debugprint, slider/statusbar) — `bacbff5` (helper-tags block) *(new)*
- **Dependencies:** none for `/font`, caption, debugprint, slider/statusbar;
  `file` relies on existing save-directory helpers. Split tests from 30/31.
- **Files:** `src/script/lua_tag_dispatch.cpp`; `src/script/lua_tags_nav.cpp`
  (`TagCaption`, `TagMouse`, `TagFile`, `TagPlatformNoOp`);
  `src/script/lua_tags_var.cpp` (`TagDebugPrint`); `src/script/lua_engine.h`;
  `tests/runtime_regressions.cpp`.
- **Behaviour:** `/font` is an alias of the existing `font_close` handler;
  `mouse left=/top=` updates `e:getMousePoint()` synchronously while
  `hide=/autohide=` are recorded and the missing host cursor channel is
  reported once; `file command=delete/copy/move` is bounded to the save
  directory (traversal rejected; unsupported commands warn once); `caption`
  stores/logs changed titles once (no host title callback yet); `debugprint`
  obeys the `[debug]` mode/level gate; `slider`/`statusbar` are recognised
  no-ops logged once.
- **Tests:** runtime helper-tag block (mouse point, caption dedup, debugprint
  gating, file delete/copy/move and traversal rejection, no-op log counts,
  `/font` message-tag size change).
- **Generic / X55:** generic; host window title/cursor callbacks are not
  implemented and must be added by hosts.
- **Risks:** `file` is a filesystem-mutation surface restricted to
  `save_dir_`; verify path checks. No-op logging choices; `mouse hide` is
  state-only. Tests are one block and should be split alongside the handlers.

#### 30. feat(script): Lua audio volume API, `get_sound_info`, `e:exit`, `e:restoreFontCache` — `bacbff5` (API block) *(new)*
- **Dependencies:** 14 (`voice_channels_` classification), 15
  (`AudioChannels::SnapshotChannel`), 27 (`InvalidateFontCache`). Adapt if
  upstream lands earlier.
- **Files:** `src/script/lua_engine.cpp`/`.h` (`SetAudioVolume`,
  `ChannelVolumeMultiplier`, `ScaleGain`, `ReapplyChannelVolumes`,
  `l_set*Volume`, `l_exit`, `l_restoreFontCache`, `channel_base_gain_`,
  `LoadSnapshot` BGM rescale); `src/script/lua_tags_audio.cpp` (apply
  multipliers to play/fade targets and remember unscaled base gain);
  `src/script/lua_tags_var.cpp` (`get_sound_info`);
  `src/audio/audio_channels.{h,cpp}` (`ActiveChannels`);
  `tests/runtime_regressions.cpp`.
- **Behaviour:** `e:setMasterVolume`/`setBgmVolume`/`setSeVolume`/
  `setVoiceVolume` accept 0..1 (clamped; non-finite becomes silence), scale
  the effective target gains of play/fade tags and currently playing
  channels, and are independent of the framework's `s.*` variables. Defaults
  are 1.0 so legacy gains are unchanged. `var system=get_sound_info` reports
  target values: BGM at the top level (`playing`/`gain`/`pan`; absent BGM is
  `playing=0,gain=1000,pan=0`) and a sorted non-BGM pseudo-array
  (`<name>.N.id/playing/gain/pan`, `<name>.size`); an explicit non-BGM `id`
  reports only `<name>.playing=0` when absent. `e:exit()` uses the same host
  exit path as `[exit]`. `e:restoreFontCache(path)` invalidates the
  compositor cache; the next `[font]` reloads. BGM restore recovers the
  unscaled base gain before applying current multipliers.
- **Tests:** runtime API block (volume scaling/restore/clamp, get_sound_info,
  `e:exit`, `e:restoreFontCache` invalidating the compositor, headless
  metric fallback), plus audio-channel snapshot tests.
- **Generic / X55:** generic.
- **Risks:** double-scaling interactions between `get_sound_info`, restored
  checkpoint gain and later setters; semantics vs framework `s.*`; `e:exit`
  host loop responsibility; invalidate logging. `e:restoreFontCache` could
  alternatively ride with the font PRs.

#### 31. feat(script): autosave, syssave, setonvideofinish, exkey, wt0, gotitle — `bacbff5` (save/wait/video tags block) *(new)*
- **Dependencies:** X1 (V2 checkpoint without callbacks, for autosave without
  a framework `onSave`), 11 (key-role/pre-callback dispatch context for
  `exkey`). Candidates 6 and 15 are not hard prerequisites for the tags, but
  `syssave` persists pending read history and autosave checkpoints carry BGM
  state once 6/15 are present. Split from 29/30.
- **Files:** `src/script/lua_tags_nav.cpp` (`TagSysSave`,
  `MaybeAutosave*`, `NotifyBackground`, `TagGoTitle`);
  `src/script/lua_tags_input.cpp` (`TagAutoSave`, `TagExkeyRaw`,
  `TagVideoFinish`, `TagClickWait` autosave hook);
  `src/script/lua_tag_dispatch.cpp` (tags/aliases and `exkey` raw entry);
  `src/script/lua_engine.h/.cpp` (`WaitState::key_wait`, `RequestExit`
  autosave, exkey key-wait dispatch/restore, `DispatchVideoFinish`,
  `UpdateVideos`, `videofinish_`, `autosave_allow_`);
  `src/render/video_player.h/.cpp` (`Finished()`); `tests/runtime_regressions.cpp`.
- **Behaviour:** `syssave` persists the system variable bank (and pending
  read history) without touching gameplay slots. `autosave` accepts
  `allow=0/1/2` (startup default 0); `allow=2` saves `__Autosave.dat` once
  when an input wait is established (`@`/`p`/`wt0`/`exkey`); `allow=1` saves
  on `e:exit`/`[exit]` and on `EngineContext::lua().NotifyBackground()`
  (host window close must call it; per-host pause hooks are outside the
  bridge). `setonvideofinish`/`delonvideofinish` register per-layer or
  global handlers; only a natural non-loop end dispatches (stop/replace/loop
  do not), with `handler`, `file`/`label`, and `call=1` selecting
  call-vs-jump hooks. `exkey` waits for listed button codes (`btn` and
  numeric attributes); it is not part of checkpoint wait state and restores
  as an ordinary advance wait. `wt0` is a click wait (core Generic0);
  `gotitle` reuses the host reset signal without forcing a system save.
- **Tests:** runtime tag/event block (syssave/reload, autosave default/
  allow=1 background+exit/allow=2/devices, exkey filters and numeric attrs,
  wt0, gotitle reset once, videofinish layer/global/jump/call/del, unknown
  audit boundary). The first save in a framework without `onSave` is covered
  by the synthetic tests and depends on X1.
- **Generic / X55:** generic; host lifecycle gaps are documented
  (`NotifyBackground`, `caption`/`mouse` callbacks). `syssave`/autosave use
  existing atomic `WriteSaveFile` paths.
- **Risks:** several independent mechanisms in one block; if reviewers
  prefer, split further into (a) syssave/autosave, (b)
  setonvideofinish/VideoPlayer::Finished, (c) exkey/wt0/gotitle. `exkey`
  test/hunks are interleaved with `TagClickWait` autosave; `gotitle` relies
  on the host performing full cleanup; `autosave allow=1` does not cover
  host window close. Verify `__Autosave.dat` naming and slot rejection.

### 4.6 Developer harness

#### 32. feat(host): generic SDL/GLES drive harness (strip X55 FPS writer) — `462bf67` (generic part) (+ CLI modes from `8da024b`) *(old #8)*
- **Dependencies:** 17's CLI/harness plumbing for `--portable-root`/`--save-dir`;
  key injection 33 follows. Optional/low priority for upstream.
- **Files:** `src/cli/host_drive.cpp`, `src/render/compositor.{h,cpp}`
  (`TextSerial`), `src/cli/artc.cpp` (argument plumbing); X55-only
  `src/cli/x55_fps_shm.hpp` excluded.
- **Behaviour:** generic SDL window/GLES context path (`ARTC_SDL_WINDOW`) with
  mouse and controller polling, 16:9 letterboxed stage viewport, opt-in
  `ARTC_SWAP_INTERVAL`; `TextSerial` and `ARTC_TEXT_YIELD`/
  `ARTC_SCRIPT_STEPS_PER_FRAME` pacing; automatic dialog handling; perf
  output. **Do not include** the X55 FPS SHM writer
  (`X55FpsShmWriter`/`X55_FPS_SHM`, `x55-run` conventions) or X55 wording in
  comments. The SDL header workaround (manual prototypes / no
  `x86 intrinsics`) should be reviewed for clean upstream form.
- **Tests:** no dedicated unit suite; recorded manual WSL/X55 evidence
  (54–57 fps at swap_interval=1, RSS, title/story/choice progression).
  Upstream should not cite X55 bench numbers as portable evidence; add
  harness smoke coverage or keep as developer tooling.
- **Generic / X55:** mixed commit; separate generic host path from X55
  platform hooks before any PR. Low priority; keep local if upstream does
  not want a large CLI harness change.
- **Risks:** CLI-only; platform/comment cleanup; virtual-pad test hooks
  (`ARTC_TEST_VIRTUAL_PAD`) may also be X55-specific and need review.

#### 33. feat(host): drive-harness key injection — `8bc06a4` *(old #9)*
- **Dependencies:** 32 (harness) and generic CLI key parsing; not standalone.
- **Files:** `src/cli/artc.cpp`, `src/cli/host_drive.cpp`.
- **Behaviour:** `--key`/`--keydown`/`--keyup` and `KEY[@frame]` parsing feed
  key down/up events through the normal `InputState` → `setonpush`/`keyconfig`
  path. No device or title constants. Enables scripted save/load, skip/auto,
  backlog and menu checks.
- **Tests:** manual WSL/X55 runs only (recorded in verification).
- **Generic / X55:** generic tooling; low priority for upstream.
- **Risks:** depends on harness; if 32 is dropped, drop 33 or keep local.

### 4.7 Old 1–20 → new numbering

| Old | New | | Old | New |
|---|---|---|---|---|
| 1 boot queue | 7 | | 11 backlog history | 12 |
| 2 encoding/defaults | 8 | | 12 key roles/transition | 11 |
| 3 alreadyread | 5 (expanded) | | 13 legacy FX HLSL | 22 |
| 4 autoskip/hover | 9 | | 14 PF8 truncated | 2 |
| 5 portable overlay | 17 | | 15 persist backlog | 13 |
| 6 OS stage geometry | 18 | | 16 auto/voice | 14 |
| 7 portable/Mac docs | 21 | | 17 BOWG import | 16 |
| 8 SDL/GLES harness | 32 | | 18 D3D11 HLSL | 23 |
| 9 key injection | 33 | | 19 lyc/lyedit | 24 |
| 10 indirect targets | 10 | | 20 BGM continuity | 15 |

## 5. Documentation commits: disposition

Ten of the 36 feat commits are docs-only. For upstream they are **dropped or
folded into the relevant code/contract PRs**, not submitted as a batch:

| Commit | Content | Upstream disposition |
|---|---|---|
| `8948ad3` | portable runtime contract, Mac integration contract, art3m1s diff, README link | portable-runtime/Mac docs are a candidate (21) only after removing X55/verification specifics; art3m1s diff and README changes stay local |
| `0937f28` | WSL/X55 verification, candidate split, harness docs | local; generic portable-runtime wording folds into 21; candidate list is internal |
| `77a5a3d` | second-round verification/capabilities/PR candidates | local; portable-runtime/capability wording folds into code PRs |
| `f6f181d` | shader compatibility analysis and sample matrix survey | local research; commercial sample IDs/matrix stay out of upstream; PR bodies may summarize the technical findings |
| `9363870` | PF8 validation note | local; fold the PF8 caveat into PR 2 / `pf8_regressions` |
| `1be0bf0` | continuation results, audio-state analysis, compatibility table, portable-runtime additions | local; `docs/compatibility.md` rows for BGM, `syncse`, lyedit/mask, HLSL and BOWG travel with 14/15/16/23/24; audio-state-analysis stays local (sample-specific decision evidence) |
| `16f853a` | repeated-QSAVE root-cause evidence and X55 limits | local; the root cause explanation can be shortened into PR 3's body; X55 logs/limits are not upstream |
| `398ba3d` | X55 extra-scene probe evidence | local only |
| `d4e3bae` | X55 SDL audio and QSAVE evidence; embedding backend list | local; `docs/embedding.md` SDL backend bullet travels with PR 4 |
| `5e48598` | tag audit, font/VFS integration, synthetic X55 BGM run | local; `docs/embedding.md` Host VFS / script API additions travel with 19/20/29/30/31; X55 synthetic run stays local |

Other docs changes are inside code commits and should travel with those PRs:
`AGENT.md` and `docs/optimization-tier1.md` with the font work (25–27);
`AGENT.md` tag/glyph rules with 28–31; `docs/compatibility.md` and
`docs/embedding.md` sections with the matching code. `README.md` changes are
X55 fork README edits and are not upstream. `README.upstream.md` exists only
to preserve the upstream README on x55/main and does not need a feat PR.
`ad42f25` is x55/main-only docs mapping (README split) and is not on the
feat diff.

## 6. Not upstream

Explicitly exclude from every upstream PR:

- X55 test-root layouts (`/storage/x55-port-tests/...`, test-pack Game/
  Save/Patches trees, `qsave_test.dat`, synthetic test-instance roots) and
  device evidence/logs/screenshots.
- The X55 FPS SHM writer (`src/cli/x55_fps_shm.hpp`, `X55_FPS_SHM`,
  `X55FpsShmWriter`, `x55-run` conventions) and X55-specific harness comments
  or paths in `host_drive.cpp`.
- Local launcher/entry scripts and device tooling (`x55-*` scripts, run
  scripts, deployment/cleanup scripts, ssh/pactl helpers).
- Single-title diagnostics, commercial sample budgets, sample IDs/matrices,
  title-specific workarounds or key/asset assumptions; keep
  `docs/sample-matrix-firstpass.md`, `docs/shader-compat-analysis.md`,
  `docs/audio-state-analysis.md` and X55 verification sections local.
- X55 toolchain glue (external `ARTC_AUDIO_SDL`/SDL link target, `x55`
  device-layer names, sysroot paths, cross-compile cache files). Keep the
  generic `ARTC_AUDIO_BACKEND=SDL` CMake option only.
- The fork README (`README.md`) and the `README.upstream.md` split; do not
  publish `docs/upstream-pr-candidates.md` (planning doc) upstream.
- `art3m1s-core` is MPL-2.0 and was used as a behavioural reference only;
  none of its code or comments were copied. Keep `docs/art3m1s-core-diff.md`
  local and do not vendor/link that project.
- Generated/derived local binaries, logs, saves, screenshots, commercial
  assets and raw audio captures.

## 7. Open questions / decisions for the lead

1. **Order of the first five PRs:** candidates 1–4 are independent and
   textually clean; 5/6 and 10 are also self-contained, while 7/8/9 need a
   careful split of `5f5fae2`. Candidate 3 (QSAVE) is the smallest high-value
   functional fix; candidate 4 (SDL2) is the only new host backend.
2. **VFS scope:** submit the read-only core (19) first and the write/delete +
   provider extension (20) separately? Default writes to the base loose root
   are enabled for compatibility; maintainers may want the whole mutation
   surface opt-in. Provider callbacks now also serve overlay roots.
3. **Tag/API split granularity:** four PRs (28–31) is the recommended split;
   31 can be split further into syssave/autosave, videofinish and
   exkey/wt0/gotitle. `e:restoreFontCache` could move from 30 into 25–27.
   `get_sound_info` and volume setters need 14/15; `exkey` needs 11;
   autosave needs X1.
4. **Font split:** three PRs (coverage → per-face/fallback → metrics +
   `InvalidateFontCache`) match the requested split, but the source commit
   interleaves atlas-key changes (`face` field) with coverage; expect small
   test-hunk movement. If maintainers dislike a 3-PR series, one focused
   font/text PR with three commits may be safer.
5. **QSAVE review:** the `popfunc` prefix heuristic works for the observed
   framework but encodes naming; consider an explicit call/adopt flag in
   review. The test uses synthetic scripts only.
6. **Docs:** `docs/portable-runtime.md` and `docs/mac-portable-integration.md`
   contain X55 harness options and unverified macOS steps; upstream only after
   cleanup. No standalone docs PR is recommended.
7. **Numerical claims:** the recorded 43/43 headless, 44/44 SDL and GLES
   45/45 (NULL audio) / 46/46 (SDL) runs belong to
   `docs/verification-20270102.md` at this branch's head; this audit did not
   rebuild. The former GLES full-suite failures were test-environment
   mismatches and are fixed by `1ec75b3`; PRs without that infrastructure
   should still cite focused suites and their own CI results. The `e:random`
   fix's test establishes range only, not distribution or sequence.
8. **alreadyread PR boundary:** candidates 5 and 6 share
   `tests/alreadyread_regressions.cpp`, which is introduced by the persistence
   commit `8bb0e07`. Either submit 5+6 as one PR with two commits or split the
   test file so gating/tracking fixtures travel with 5.
9. **Dead flag in `bacbff5`:** `dispatch_tag_pending_` is assigned and cleared
   but never read. It does not affect the unknown-tag WARN; remove it or wire
   the intended malformed-bridge guard in PR 28. This was found by grep during
   the audit, not by a failing test.

## 8. Post-audit follow-ups (after `5e48598`)

Follow-up commits were made after this audit. The first three are small and
should travel with the indicated candidates rather than become separate
upstream PRs:

- **`f8ecfec` fix(vfs): report real disk spelling on case-insensitive
  filesystems** — fold into candidate 19 (HostVfs read core) and mention in
  candidate 20. On default APFS/NTFS an exact lookup also matches a
  differently-cased on-disk name; `LookupFs` returned the query spelling and
  `HostVfs` origins disagreed with the directory index. The fix resolves the
  indexed spelling only when `fs::equivalent` confirms both paths name the
  same object (so case-sensitive dual-spelling files and stale indexes keep
  the exact path). `host_vfs_regressions` now detects a case-insensitive test
  volume and gates only the index-only stale-window assertion. Verified on
  ext4 (`host_vfs_regressions` ok, 43/43 ctest) and an NTFS mount proxying
  APFS behavior (only the two chmod/permission assertions remain, because
  they require a non-root Unix permission model).
- **`1a7c1aa` refactor(script): remove unconsumed dispatch-tag marker** —
  resolves item 9 above for candidate 28. The write-only
  `dispatch_tag_pending_` flag and its stale malformed-bridge comment are
  removed; unknown-tag auditing is shared by both origins without it.
- **`4341a4a` fix(tests): link Apple audio frameworks into CGL targets** —
  the CGL `compositor_regressions` and `emote_preview` targets recompile
  `ARTC_CORE_SOURCES`, which includes `audio_apple.mm` under
  `ARTC_AUDIO_BACKEND=APPLE`, but linked only `artemis_deps` and OpenGL.
  They now carry the same AVFoundation/CoreAudio/AudioToolbox/Foundation
  frameworks as `artemis-mac`. This only fixes the combined CGL+APPLE build;
  the macOS link/run still needs the operator. The Mac validation matrix and
  platform limits are recorded in `docs/mac-portable-integration.md`.
- **`1ec75b3` fix(tests): run full GLES suite with headless logic core** —
  a self-contained test-infrastructure commit, independent of the feature
  candidates. On desktop GLES test builds it adds a test-only
  `artemis_core_test_headless` (host renderer/audio mock, `ARTC_HEADLESS=1`)
  and routes backend-independent logic suites to it; `compositor_regressions`,
  `font_style_regressions`, `emote_regressions` and the Apple/SDL audio suites
  stay on the real selected-backend core. It also makes Linux GLES builds
  find system Mesa EGL/GLES2 by default, and enables `session_pause_regressions`
  in GLES test runs. This fixes the five former GLES failures
  (`runtime_regressions` mock text homing; missing EGL contexts in
  `compositor_index_regressions` and three `emote_*` suites). Verified at
  `1ec75b3`: headless 43/43, headless+SDL 44/44, GLES+NULL 45/45,
  GLES+SDL 46/46. Submit as its own PR or prepend to render PRs that depend
  on a clean GLES matrix; do not fold into feature commits.

The X55 TEST binary is built from `5e48598` (plus the ALSA driver workaround in
its TEST root), while the Mac validation package is generated from the final
branch HEAD including these follow-ups; no other product code changes are
implied by this audit. The X55 real-play BGM audit (2027-01-02) found only a
TEST deployment issue — the base-volume-only layout hid assets in
`root.pfs.001` — and does
not change the feature candidates. The 13 BGM entries are present in
`root.pfs.001`; all 5 BGM requests in the full-volume run resolved there with
0 audio warnings, while the base-only control reported 6 missing audio files,
all in `.001`.
