# artemis-compat ↔ art3m1s-core capability diff audit

**Audit date:** 2027-01-02 (UTC+8)
**Audit type:** static, read-only capability diff; no builds or tests were run.
**Auditor scope:** artemis-compat C++ runtime vs art3m1s-core Rust reference, 12 requested areas.

## 0. Status update after second-round implementation (2027-01-02, later)

The evidence and ratings below are the **original static audit snapshot at
`90cb9ff`**; they are retained for traceability. Subsequent commits
`8bc06a4`, `38a0ada`, `d9fa40e`, `b47d75f`, `d397170`, `554658a`, `2e8393f`,
`b81deb3`, `0b3d479`, `0e6a232`, `d09788e` (plus the docs commits) supersede
these specific findings:

| Original finding | Current state after second round |
| --- | --- |
| Area 5: `backlog`/`writebacklog` are no-ops; no history queries | **Implemented natively** (`d9fa40e`): per-message-layer page tags (`font`/`print`/`rt`/`ruby`), `writebacklog`/`backlog` configuration, page capture on `rp`, and `get_backlog_size`/`get_backlog_tags`/`get_message_tags` pseudo-arrays; synthetic regressions cover clear/query semantics. ART-02's real `get_message_tags` use and ART-05's framework backlog UI (which uses its Lua-level log plus `get_lastlog`) were exercised in WSL. Native backlog pages and settings are persisted in ARCV version 3+ (`2e8393f`). |
| Area 6: `autoskip_disable` ignored | Already fixed in first phase (`5f5fae2`); second-round role work confirms the active auto/command-skip flags are cleared while permission bits stay. |
| Area 9: `lyedit` different, `trans` ignores `type`/`input` | `trans` now honors `type` (0 cut, 1 fade, 2 rule) and `input` (0 never, 1 default, 2 while skipping), with `[uitrans]` defaulting to a plain fade (`d9fa40e`). Legacy PC D3D9 FX HLSL now has a strict normalizer to ESSL (globals→uniforms, `sampler_state` aliases, `out COLOR0` entry, helpers, prelude, integer-literal promotion); register-style stays supported; DX11 HLSL has a strict normalizer for the common corpus (`b47d75f`, `554658a`, `0b3d479`): 30/31 real DX11 files translate and validate as ESSL 1.00, while one malformed file is rejected before GL. `lyedit` pixel ops and `lyc mask=` are implemented with ARCV capture/restore (`0e6a232`); headless hosts record metadata only and real pixel semantics are verified on GLES. Remaining open: uncommon DX11 reflection/storage forms, mask/texture cache sharing, and the pre-existing Mesa outline assertion in the full GLES suite. |
| Area 11: only roles 0/1/14 consumed | **Full role dispatch** for roles 3–16 with the core default Windows keymap, explicit-empty disable, comma/whitespace key lists, hide/avoid state, and pre-callback keymap snapshots (so a key that starts skip is not immediately treated as its new stop binding). Host wheel/gamepad plumbing is still absent; keys 136/137 can be driven only through the existing key IDs. |
| Area 1 (HLSL rendering) / ART-01 X55 blocker | The 21 PC shader compile errors are resolved on X55: the second-round ARM64 run reports **0 layer-shader errors and 0 total errors**. The game's own Windows authentication `exit` still ends the run at frame 600; it was not bypassed. Four trapezoid shaders needed integer-literal promotion on Mali and now compile as well. |
| Area 7: BOWG read-lines decoded but not applied | Native BOWG read-node sets are imported through a compiled-`.asb` resolver (`b81deb3`): node index → `AsbLine::lineno`, labels/unresolved nodes skipped. Text `.iet` sets are conservatively skipped because native nodes include closing/structural nodes with no 1:1 compat line identity. `saveg.dat` is never rewritten; imported history persists through `aread_compat.dat`. |
| Audio state in checkpoints | ARCV v4 persists only logical BGM continuity (resolved file, loop, target gain/pan) via `AudioChannels::SnapshotChannel`, restored before `onLoad` (`d09788e`). SE/voice/finish-handler/position remain script/backend-owned by design; see `docs/audio-state-analysis.md`. |

New read-only analyses added in the same round:
`docs/shader-compat-analysis.md` (exact PC HLSL failure map and translator
design) and `docs/sample-matrix-firstpass.md` (anonymous 21-sample boot
survey, PF2/PF6/PF8 and volume coverage).

## 1. Scope, method, and limits

- **artemis-compat**: `/mnt/d/desk/X55/_wt-artemis-portable` (on this machine `D:\desk\X55\_wt-artemis-portable`), branch `feat/portable-runtime`, HEAD `90cb9ff` as supplied by the task. The worktree's `.git` link points at a missing worktree directory in this environment, so the revision could not be re-verified with git; findings are against the files present in the worktree.
- **art3m1s-core**: `/mnt/d/desk/X55/art3m1s-core` (`D:\desk\X55\art3m1s-core`), branch `master`, HEAD `c3f8ef7` (verified with git).
- Both repositories were read as source and documentation only. No device was accessed, no network was used, no game data or saves were opened, and no commercial sample is named here. No sample ID (ART-0x or otherwise) was required for the evidence below.
- **No build or test was executed.** Test statements below come from the presence and content of test files and from repository documentation. They are not runtime validation. "Synthetic" means repository fixtures only; "unproven" means the behavior is implemented in code but no dedicated test or official comparison was found.
- **Citation convention:** `compat:<repo-relative path>:<line>` and `core:<repo-relative path>:<line>`. Line numbers are from the revisions above. Where a negative claim is made ("no handler", "no gamepad"), it was checked by searching the whole source tree; the absence itself is the evidence.

### Rating legend

| Rating | Meaning |
| --- | --- |
| **fully implemented** | The requested capability exists end-to-end in that repository's runtime/API surface for the audited scope. It does not imply official-runtime equivalence. |
| **partial** | A meaningful subset works; named sub-capabilities are absent or limited. |
| **no-op or silently ignored** | The tag/API exists but does nothing, or an unknown member resolves to a no-op stub. |
| **missing** | No implementation found. |
| **semantic mismatch** | Code performs a different action than the reference/format implies, or writes a foreign format under a native name. |
| **no evidence** | No implementation and no test/documentation support found for the claim. |

### Priority scale (used in the tables)

- **P0** — breaks common story flow, control, or user data, or risks overwriting user data.
- **P1** — significant general compatibility feature absent or wrong.
- **P2** — advanced/edge capability, embedding quality, or a gap shared with the reference.

Priorities below are for the **artemis-compat** side. Areas 7 and 12 contain compat-ahead capabilities; those are not proposed porting targets.

## 2. License and provenance (MPL-2.0)

- artemis-compat is **GPL-3.0**: `compat:LICENSE:1`. art3m1s-core is **MPL-2.0**: `core:LICENSE:1`; the package also declares `license = "MPL-2.0"` at `core:Cargo.toml:4`.
- MPL-2.0 is a **file-level copyleft** license. If MPL-covered code is copied or modified, the source form of the covered files must remain under MPL-2.0, recipients must be told how to obtain the license and source, and notices must be preserved: `core:LICENSE:160-188` (§3.1–3.3). An executable containing covered code must make the covered source available (`core:LICENSE:170-183`). A "Larger Work" may be distributed under other terms, but the MPL obligations for the covered files still apply (`core:LICENSE:185-199`). MPL-2.0 is generally combinable with GPLv3, but combination does not remove those obligations.
- Because this repository is an independent compatibility implementation, and because the task is design absorption only, the decision is: **do not copy, translate, vendor, link, or otherwise import art3m1s-core code, comments, identifiers, test fixtures, or verbatim tables into artemis-compat.** Read for behavior/format facts, then implement natively in the existing C++ modules. Do not add a Rust crate, FFI dependency, or build-time code generation from the reference. No commit should contain reference-derived code.
- The core E-Mote crate additionally records that its PSB behavior was cross-checked against an MIT-licensed project and other implementations (`core:crates/art3m1s-emote/README.md:9-13`). Those references are not a copying license either; only format/behavior facts were used here.
- This audit document itself contains no copied source code, only file/line observations and paraphrased behavior.

## 3. Master capability table

| # | Area | artemis-compat | art3m1s-core | Priority | Headline general gap (compat side) |
| --- | --- | --- | --- | --- | --- |
| 1 | PFS/PF8 resource management + virtual filesystem | Partial | Fully implemented | P2 | No host-owned VFS/directory index; loose-file lookup is not case-folded |
| 2 | AST/ASB script parsing + scheduling | Partial | Fully implemented | P1 | 99 vs 167 tag names; 68 core names absent; scheduler state split across runner/Lua/host |
| 3 | Lua API, encoding conversion, string handling | Partial | Fully implemented | P1 | No `e:convertEncoding`; 43 vs 52 `e.*` members; no non-numeric string arithmetic coercion |
| 4 | estag, event queue, waits, async callbacks | Partial | Fully implemented | P1 | Queue drained at host command boundaries; no resumable host-I/O continuation |
| 5 | alreadyread, auto-play, fast-skip, backlog | Partial | Partial | P1 | `backlog`/`writebacklog` are no-ops; no history queries; auto timing/voice gating differs |
| 6 | `autoskip_disable` true semantics | No-op or silently ignored | Fully implemented (unproven) | P1 | Compat silently ignores the tag; core cancels auto mode and command skip |
| 7 | Saves/global state/BOWG `saveg.dat` compatibility | Partial | Semantic mismatch | P1 | Compat imports native only; core writes JSON under native filenames; neither has native round-trip |
| 8 | Fonts, layout, line wrapping, typewriter | Partial | Partial | P1 | No per-face font cache/variant fallback; message metrics approximated; style model thinner |
| 9 | Layers, transitions, clipping, alpha, compositing | Partial | Partial | P1 | `lyedit` does a different operation; `trans` ignores `type`/`input`; no `lyc mask` source |
| 10 | Audio, voice, movie + playback state | Partial | Partial | P1 | No `voice` tag, no `setonvideofinish`, no audio state in saves, OGG-only decode |
| 11 | Mouse/keyboard/gamepad input | Partial | Partial | P2 | Keyconfig roles mostly ignored; no wheel; no gamepad in either repository |
| 12 | Dynamic character/emote extensions | Partial | Partial | P2 | Compat has broader API/formats; both lack full SDK; core is not a port source |

## 4. Area-by-area evidence

### 1. PFS/PF8 resource management + virtual filesystem

**Ratings:** compat **partial**; core **fully implemented** (for its crate + host scope). **Priority P2.**

**Compat evidence.**
- PF8/PF2/PF6 read support, automatic SHA-1 key derivation, first-record-wins and per-file XOR phase: `compat:src/pack/pf8_reader.cpp:92`, `:105`, `:154`, `:177`. Lookup is case-insensitive plus a UTF-8→CP932 query fallback: `compat:src/pack/pf8_reader.cpp:159-174`.
- Separate patch volumes `.000`…`.063`, later-volume-wins, and loose-file fallback beside the base pack: `compat:src/pack/pack_manager.cpp:44`, `:59-71`; path sanitization is at `:10-15`. The provider callback type only exposes open/read/list, not write/delete/mtime or a directory index: `compat:src/pack/pack_manager.h:20-27`.
- Loose lookup builds a filesystem path from the requested name without case folding (`compat:src/pack/pack_manager.cpp:10-15`, `:68`); on a case-sensitive host filesystem this differs from the other repository.

**Core evidence.**
- PF2/PF6/PF8 recognition, SHA-1 key derivation and lowercased `/`-normalized lookup keys: `core:crates/pf8/src/format.rs:26`, `:57`, `core:crates/pf8/src/crypto.rs:7`, `core:crates/pf8/src/reader.rs:23`. A writer/builder exists as well (`core:crates/pf8/src/writer.rs:13`, `core:crates/pf8/src/builder.rs:12`).
- Split-volume `VolumeReader` for `.pfs` + `.pfs.NNN` (`core:crates/pfs-upk-rust/src/split.rs:8`, `:18`) and a host mount that indexes every sibling archive, prefers UTF-8 names when valid, and keeps the parent directory as a lazy loose-file fallback: `core:src/host/files.rs:447-535`, `:414-432`, `:434-445`, `:478-481`.
- A host-owned VFS provider with query/read_range/write/delete/mtime (`core:src/host/provider.rs:13-31`), overrides, case-folded directory indexing and a public read/size API: `core:src/host/files.rs:324-337`, `:382-410`, `:145`, `:167`.

**Compatibility impact.** Packed-resource behavior is close. The practical deltas are mixed-case loose files (compat can miss them on case-sensitive hosts), and embedding: a host cannot supply a full virtual filesystem, writes, or overrides through compat's two-callback provider. Neither derives non-standard title keys automatically; compat exposes an explicit key parameter, while core's PF8 reader derives only the SHA-1 key.

**General engine gap.** A host-owned virtual filesystem abstraction (stat/read-range/write/delete/mtime + overrides), one case-folded namespace shared by packed and loose resources, and a mounted directory index. The general fix is a resource provider, not per-title path handling.

**Verification.** Compat has `compat:tests/pf8_regressions.cpp`; core has `core:crates/pf8/tests/integration_tests.rs` and host file tests. All synthetic. No device run and no official comparison.

### 2. AST/ASB script parsing + scheduling

**Ratings:** compat **partial**; core **fully implemented** (artifact interpreter; some tag TODOs remain). **Priority P1.**

**Compat evidence.**
- Binary ASB parser and native runner, plus text `.iet`/AST-shaped scripts decoded through the configured charset and preprocessed: `compat:src/script/asb_parser.cpp:58`, `:90-113`, `:808`; preprocessor directives at `compat:src/script/preprocess.cpp:144` and `:363`.
- Runner executes one line and owns a call stack; compiled branch indices drive `if`/`elseif`/`loop` and text scripts compile their conditionals: `compat:src/script/asb_parser.cpp:641`, `:679-795`, `:808-870`.
- Tag dispatch has **99 unique tag names** across the raw and normal tables (`compat:src/script/lua_tag_dispatch.cpp:61-181`). The project's own gap comment and no-op list are at `:147-158`. `macroadd`/`macrodel` are no-ops (`:157`); there is no dynamic macro registry. Unknown tags fall through to a same-named Lua global if one exists (`:200-220`), otherwise they are logged and ignored.
- Scheduling is split: the host loop calls `ExecuteLine` (`compat:src/jni/native_activity.cpp:640`), then drains queued tags at command boundaries (`:555-560`, `:645-648`); the runner holds a separate `WaitState` (`compat:src/script/lua_engine.h:218`, `:559`), and event suspension uses `BeginEvent`/`EndEvent` (`compat:src/script/asb_parser.cpp:304`, `:483`).

**Core evidence.**
- Text/binary auto-detection for `.iet`/`.ast` vs `.asb`, preprocessing, and binary script decoding: `core:crates/asb-interpreter/src/interpreter.rs:1103-1135`, `core:crates/asb-interpreter/src/script.rs:69`, `core:crates/asb-interpreter/src/script/preprocess.rs:1`.
- An event-driven interpreter with explicit wait reasons and execution states: `core:crates/asb-interpreter/src/interpreter.rs:1255`, `:2750`, `core:crates/asb-interpreter/src/event.rs:650-705`.
- **167 registered tag names** (`core:crates/asb-interpreter/src/tags/mod.rs:293-468`), including `voice`, `exkey`, `autosave`, `avoid`, `rclick`, `syssave`, `slider`, `statusbar`, `caption`, `gotitle`, `callnative`, `uidel`, `debugprint`, `httpget`/`httppost`, `mouse`, `file`, `se_*ok`, and the full `seton*`/`delon*` family. A macro registry with registration/lookup/expansion: `core:crates/asb-interpreter/src/macro.rs:95-145`.
- Static diff: **68 core-registered names have no compat table entry**. Some of those (`if`/`elseif`/`else`/`loop`) are handled by compat's runner, but the remaining native semantics above have no compat implementation and would be silent no-ops (or rely on a game framework defining a Lua global of the same name).

**Compatibility impact.** Scripts that use the missing native tags lose the effect silently: voice playback, key/ex-button waits, autosave, avoid-mode, right-click scripts, system save, sliders/status bars/captions, UI delete, http requests, and dynamic macro registration. The exact no-op/log behavior makes this look like a successful run while gameplay/UI semantics diverge. Queue ordering for tags emitted around `call`/`wait` also depends on compat's host-boundary drain order, which differs from an interpreter-owned barrier model.

**General engine gap.** One execution model that owns PC, call frames, scopes, macro registry, queued tags, wait reasons and event suspension, with a complete native tag/event registry. Unknown native tags should surface as an auditable gap rather than silently doing nothing.

**Verification.** Compat has synthetic suites (`compat:tests/asb_runner_regressions.cpp`, `iet_regressions.cpp`, `preprocess_regressions.cpp`, `expression_regressions.cpp`). Core has in-tree interpreter tests (about 745 `#[test]` functions in `src` + `asb-interpreter`) and runtime tests. Neither has an official-runtime comparison.

### 3. Lua API, encoding conversion, string handling

**Ratings:** compat **partial**; core **fully implemented** for the documented Artemis API, with a Luau divergence caveat. **Priority P1.**

**Compat evidence.**
- Stock Lua 5.1.5 (`compat:third_party/lua-5.1.5/src/lua.h:20`), opened with standard libraries (`compat:src/script/lua_engine.cpp:813`), then a block list for `os.execute`, `io.popen`, `dofile`, etc. (`:796-842`).
- **43** registered `e.*` members (`compat:src/script/lua_engine.cpp:862-904`). Missing relative to core: `convertEncoding`, `exit`, `writeClipboard`, `callShellExecute`, the volume setters (`setMasterVolume`, `setBgmVolume`, `setSeVolume`, `setVoiceVolume`), `setLogFilter`, `restoreFontCache`, and `setScriptStack`. Compat-only members are `lyevent` and `getEmoteVersion`. Unknown members resolve to a logging no-op via the `__index` closure (`:2573-2600`): a script calling `e:convertEncoding{...}` gets a stub and `nil`, not an error.
- Encoding support is limited: script text goes through `DecodeToUtf8`, which handles UTF-8 passthrough or CP932, and treats every other charset as Shift_JIS (`compat:src/util/encoding.cpp:135-147`); the project charset is read from `system.ini` at `compat:src/script/lua_engine.cpp:808`. PFS name decoding uses the same CP932-only fallback (`compat:src/pack/pf8_reader.cpp:159-174`).
- Stock Lua 5.1 arithmetic raises on non-numeric strings (for example a non-numeric value used with `*`); compat adds no string metatable coercion (no such code in `compat:src/script`).

**Core evidence.**
- Lua is **Luau** through `mlua` (`core:crates/asb-interpreter/Cargo.toml:16`; stated platform policy at `core:README.md:20`), with explicit Lua 5.1 compatibility shims for `string.gfind`, `math.mod`, `unpack`, `loadstring`, `table.getn`/`foreach`/`foreachi` (`core:crates/asb-interpreter/src/luau_polyfill.rs:14-50`).
- **52** `EngineApi` methods (the impl starts at `core:crates/asb-interpreter/src/lua_engine.rs:627`), including `e:convertEncoding` at `:1410`, volume setters, clipboard, and script-stack setters. Separately, the E-Mote layer userdata has 10 methods at `:557-623` (compat's emote proxy has 63 name spellings at `compat:src/script/lua_engine.cpp:566-630`).
- `e:convertEncoding` is a real conversion using `encoding_rs`, with `sjis`/`shift_jis`, `euc`/`euc-jp`, `jis`/`iso-2022-jp`, `utf8`, and heuristic source detection when `from` is omitted: `core:crates/asb-interpreter/src/lua_engine.rs:245-252`, `:1407-1428`, `:1560-1588`. An unknown target encoding returns the input unchanged in the default implementation (`:2067-2070`), so it is also not a hard failure in every case.
- String arithmetic coercion is installed as a string metatable so `"off" * 5` becomes `0` and `"100" + 20` becomes `120`, matching Artemis's custom Lua behavior (`core:crates/asb-interpreter/src/interpreter.rs:23-61`).

**Compatibility impact.** Multi-language frameworks commonly call `e:convertEncoding`; compat returns `nil` silently. Scripts doing arithmetic on non-numeric string values work in core and error in compat. Missing `e.*` volume/clipboard/script-stack APIs dead-end or no-op. The Luau choice is itself a risk in the other direction: 5.1-only library/quirks may differ, so this is not a claim that core is a drop-in Lua 5.1.

**General engine gap.** An engine-level conversion service (Shift_JIS/EUC-JP/ISO-2022-JP/UTF-8, plus GBK/GB18030 where the title declares it) and the full engine API namespace, with original-Lua numeric coercion semantics, independent of which script VM is embedded.

**Verification.** Compat has small Lua regressions (for example `compat:tests/lua_random_range_regressions.cpp`), but no conversion test and no exhaustive `e.*` conformance test. Core has Lua-engine unit tests, including `convertEncoding` round-trips (`core:crates/asb-interpreter/src/lua_engine.rs:2047-2099`), and hosted-IO tests. Neither runs a third-party script corpus for comparison.

### 4. estag, event queue, waits, async callbacks

**Ratings:** compat **partial**; core **fully implemented** (hosted path). **Priority P1.**

**Compat evidence.**
- `e:enqueueTag` appends name/attrs to a `std::deque` (`compat:src/script/lua_engine.cpp:2496-2515`; queue member at `compat:src/script/lua_engine.h:559`). It is drained by the host only at command boundaries: `compat:src/jni/native_activity.cpp:555-560`, `compat:src/cli/host_drive.cpp:138-143`.
- Waits are a set of flags plus deadlines (`waiting_`, `timed_wait_`, `se_wait_`, `transition_wait_`, `video_wait_`, `wait_until_`): `compat:src/script/lua_engine.h:218-224`, `compat:src/script/lua_engine.cpp:1975-1995`. External events can suspend into script commands through `BeginEvent`/`EndEvent` (`compat:src/script/asb_parser.cpp:304`, `:483`).
- There is **no coroutine/yield-based async execution**: the only matches for coroutine/yield in compat source are comments (`compat:src/script/lua_engine.cpp:2404`, `compat:src/script/asb_parser.h:103-106`). File operations therefore have to be synchronous and re-entrant from the host's perspective.

**Core evidence.**
- Interpreter-owned queued-call barriers and queued-wait checkpoints: `core:crates/asb-interpreter/src/interpreter.rs:69-96`, `:325-330`; queued tags are flushed inside the interpreter's step loop, not by the host.
- Resumable host I/O: `ExecutionResult::HostIoPending` (`core:crates/asb-interpreter/src/interpreter.rs:194`), `pending_host_io` (`:755`), and an `IoTask` that compiles/steps a coroutine which yields request objects (`core:crates/asb-interpreter/src/io_continuation.rs:1-3`, `:75-183`). The Lua wrapper yields on read/exists/write/delete/transfer (`core:crates/asb-interpreter/src/io_continuation.luau:1-40`), so no borrowed native frame survives suspension.
- Resumable mode is opt-in for hosted construction: `try_new_hosted` at `core:crates/asb-interpreter/src/interpreter.rs:483-491`; the host runtime builds through it at `core:src/host/script_io.rs:358` and `:614`. The synchronous `try_new` path remains for other callers.

**Compatibility impact.** Scripts that read/write files or save/load from inside callbacks must complete synchronously in compat; the host loop must be re-entered at safe boundaries. Core can suspend at the I/O request and resume without the host guessing where the PC is. Queue ordering around a queued `call`, and a queued `wait` after a `return`, are handled explicitly in core; compat relies on host drain order and ad-hoc `pc_pending_`/deferred wait state.

**General engine gap.** A resumable host-I/O continuation mechanism plus interpreter-owned estag/wait bookkeeping (call barriers, wait checkpoints, PC ownership across suspension), instead of draining queues at host command boundaries.

**Verification.** Compat has runner-state regressions (`compat:tests/asb_runner_regressions.cpp`); core has `io_continuation` scenario tests and large `script_io` tests that enqueue save/load/call and inspect ordering. All synthetic; no official comparison.

### 5. alreadyread, auto-play, fast-skip, backlog

**Ratings:** compat **partial**; core **partial** (backlog storage/queries work; some UI settings are only stored). **Priority P1.**

**Compat evidence.**
- `alreadyread` gate is implemented, including dispatch-time source identity, query-before-mark `s.status.alreadyread`, and read-history insertion: `compat:src/script/lua_tags_input.cpp:43-46`, `compat:src/script/lua_tags_text.cpp:195-223`, and the duplicate dispatch path at `compat:src/script/lua_engine.cpp:2735-2755`. Read history is project format `ARD1` in `aread_compat.dat`: `compat:src/save/read_history.h:12-14`, `compat:src/script/lua_engine.cpp:2145`, `:2160`.
- `skip` (`allow`/`unread`) and `automode` (`allow`/`stopbyclick`/`stopbystop`/`syncse`) exist: `compat:src/script/lua_tags_input.cpp:17-40`; skip stops on unread at the wait check and fast-skip finishes text (`compat:src/script/lua_engine.cpp:1944-1963`). Auto starts its timer when text/SE is no longer blocking and uses `s.automodewait` with a **1000 ms** default (`compat:src/script/lua_engine.cpp:2078-2084`). With an empty `syncse` list, no voice gating is applied.
- **`backlog` and `writebacklog` are explicit no-ops** (`compat:src/script/lua_tag_dispatch.cpp:151-152`); no backlog page storage exists, and there is no `get_backlog_size`/`get_backlog_tags`/`get_message_tags` system in `compat:src/script/lua_tags_var.cpp` (the only file query it implements is `file_exist`/`file_exists` at `:111`). `rclick` is also a no-op (`compat:src/script/lua_tag_dispatch.cpp:152`).
- Auto mode ignores the `layer` parameter entirely (the handler only reads `allow`, `stopbyclick`, `stopbystop`, `syncse`: `compat:src/script/lua_tags_input.cpp:17-32`).

**Core evidence.**
- Read-state tracking and dispatch-time marking (`s.status.alreadyread`, `alreadyread mode`, read-lines persistence): `core:src/runtime/control.rs:384-441`, `core:src/save/read_history.rs:3-30`, with persistence via `aread.dat` (`core:src/runtime/save_io.rs:138-166`).
- Auto/skip state and transitions: `core:src/runtime/control.rs:282-338`, `:449-452`; auto default **900 ms** at `:9`, computed in `should_auto_advance` (`:540-552`). An empty `syncse` list degrades to "wait for any voice" (`:543-545`), unlike compat's no-gating behavior.
- Backlog subsystem: page model with reproduction tags, 100-page default, `writebacklog` mode, per-`rp` override, `allow`/`includefont`/`clear`: `core:src/text/backlog.rs:18`, `:87-117`, `:189-215`. Events are applied at `core:src/runtime/text.rs:338-365`. Query hooks `get_backlog_size`/`get_backlog_tags`/`get_message_tags` are installed at `core:crates/asb-interpreter/src/tags/var_handler.rs:510-539` and read through `core:src/runtime/text.rs:62-86`.
- Caveat: `BacklogSettings.message_layer`, `hide`, and `layer` are stored (`core:src/runtime/text.rs:352-361`) but no consumer applies them in the Artemis core; only the data/query path is exercised. The `voice`/video backlog-link replay is an explicit TODO (`core:crates/asb-interpreter/src/tags/sound.rs:277-281`), so core is not fully "SDK complete" here either.

**Compatibility impact.** Any framework UI that depends on backlog history and `get_backlog_*` queries is non-functional in compat: the backlog never records pages, so history panels can be empty or script logic can take a wrong branch. Auto-advance timing differs by 100 ms by default, and a title that relies on "wait for the current voice" with no `syncse` list will advance differently. `automode layer=` is ignored.

**General engine gap.** A persistent history/read-state subsystem: backlog page collection with reproducibility tags, query hooks, `writebacklog`/`rp` override semantics, read-state query/mark with unread-stop gating, and consistent auto-advance timing/voice gating. Native BOWG read-lines also belong in this model (see area 7).

**Verification.** Compat has `compat:tests/alreadyread_regressions.cpp`; core has backlog unit tests (`core:src/text/backlog.rs:216-217`) and control/session tests. The auto timing/gating differences are static code facts, not tested against the official runtime.

### 6. `autoskip_disable` true semantics

**Ratings:** compat **no-op or silently ignored**; core **fully implemented (unproven against official behavior)**. **Priority P1.**

**Compat evidence.** `autoskip_disable` is registered as `TagNoOp` in the exact-name table, with an explicit gap comment: `compat:src/script/lua_tag_dispatch.cpp:154-156`. The only other mention is the no-op registration itself; no state is changed and no callback is fired. It never reaches `exec`/`automode`/`skip` handlers.

**Core evidence.**
- Tag emits `Event::AutoSkipDisable`: `core:crates/asb-interpreter/src/tags/mod.rs:317`, `:903-909`; event variant at `core:crates/asb-interpreter/src/event.rs:121`.
- Runtime consumes it by turning off both auto mode and command skip: `core:src/runtime/events.rs:241-243`, `core:src/runtime/control.rs:449-452`.
- The legacy host control path does the same (`set_auto(false)` and `set_command_skip(false)`): `core:src/host/script_io/control.rs:484-487`.

**Compatibility impact.** A script that uses `[autoskip_disable]` expects auto-play/skip to stop; compat continues auto-advancing/skipping with the current mode untouched. This is a silent behavioral divergence exactly where the script is trying to take manual control. It also matters for menu/dialog transitions inside dialogue.

**General engine gap.** A general "cancel auto + cancel skip from script" primitive, with a defined interaction with `alreadyread`, `controlskip`, and wait state, rather than relying on the framework to toggle `skip`/`automode` externally. The semantics should be pinned by a behavioral test because core's implementation is inferred from a one-line tag description, and **no dedicated test for `AutoSkipDisable` was found in core** (only wiring). Treat core's exact behavior as the design starting point, not proven official semantics.

**Verification.** Untested in both for this tag. Compat's no-op is explicit; core has no dedicated regression and only a one-line API doc (`core:doc/crates/asb-interpreter/API.md:71`). This is the clearest "unproven" item in the audit.

### 7. Saves, global state, BOWG `saveg.dat` compatibility

**Ratings:** compat **partial** (native import only; no native export); core **semantic mismatch** (own JSON under native filenames; no native import). **Priority P1.**

**Compat evidence.**
- Native importers for BOWS (1003) and BOWG: `compat:src/save/native_save.cpp:88-96`, `:99-114`. They validate the whole structure before committing output; BOWG yields global variables and read-line sets.
- The read-line sets are decoded but **not applied**: `compat:src/script/lua_engine.cpp:2203-2204` says native read/skip tracking is not implemented and leaves the original BOWG untouched. Read history lives separately in ARD1/`aread_compat.dat` (`compat:src/save/read_history.h:12`).
- Checkpoints are the project's own ARCV v2 (variables excluding `g.`/`s.`/`t.`, runner flow, variable scopes, scene commands): `compat:src/save/checkpoint.h:24-31`, `compat:src/save/checkpoint.cpp:294`, `compat:src/script/lua_engine.cpp:2212-2253`. Saves are atomic via the save-storage path. Native load (`BOWS`) requires the game's own `onLoad` restorer and refuses scene reconstruction otherwise (`compat:src/script/lua_engine.cpp:2261-2264`, `:2326-2360`).
- No native write facility: the documented limitation is `compat:docs/compatibility.md:41` ("BOWS/BOWG bidirectional writing" unsupported). `saveg.dat` is never rewritten; on first run after a native bank, only `system.dat` is written (`compat:src/script/lua_engine.cpp:2178-2210`).

**Core evidence.**
- Saves are a self-contained JSON `SaveData` (variables, current script/line, call stack, scene, audio snapshot, waiting flag, message text): `core:src/save/mod.rs:4`, `:61-90`; audio snapshot at `:35-50`. Written with `serde_json` at `core:src/runtime/save_io.rs:91`; audio is captured and restored (`:90`, `:312`).
- `saveg.dat` and `system.dat` are the same JSON maps, not BOWG: constants at `core:src/save/system.rs:4-5`; `syssave` at `core:src/runtime/save_io.rs:110-130`; `sysload` at `:172-210`. Startup global bootstrap writes them as JSON too (`core:src/host/script_io.rs:1526-1527`).
- There is **no BOWS/BOWG parser or magic in core**: no occurrence of `BOWG`/`BOWS` in its source; save files carry no format magic check. `sysload` attempts JSON and, on a native file, warns, skips the file, and continues (`core:src/runtime/save_io.rs:177-189`). The next `syssave` then overwrites `saveg.dat` with JSON, which would replace a native global bank.

**Compatibility impact.** This is the largest data-interchange risk in the diff.
- Native-to-compat: compat can read a native BOWS/BOWG (variables, supported scene commands, read-line decode), but only if the game's `onLoad` can rebuild runtime state; it cannot write the native form back.
- Native-to-core: core cannot read native saves at all; it will ignore a native `saveg.dat`, then may overwrite it with its own JSON.
- Compat's own ARCV checkpoints are self-contained and validated, but no audio snapshot, and native BOWG read-lines do not feed `alreadyread`.
- Core's own saves are richer in runtime state than compat's (audio, waiting, message text) but are a different format.

**General engine gap.** A versioned, magic-tagged save envelope with explicit format detection and non-destructive fallback, plus:
1. native BOWG/BOWS import that preserves unknown fields and applies read-line sets;
2. optional native BOWG export for `saveg.dat`/read-history merge rather than writing private JSON under `saveg.dat`;
3. checkpoint completeness for audio/channel state, waits, and player/emote state;
4. never overwrite an unrecognized file: detect, import, or back up.

**Verification.** Compat has `compat:tests/save_regressions.cpp`, `checkpoint_regressions.cpp`; core has save tests and host save-event tests (`core:src/host/script_io/tests.rs`). No native-format save fixture was available or exercised here (no game data accessed). The compatibility claims are static, not validated against real saves.

### 8. Fonts, layout, line wrapping, typewriter

**Ratings:** compat **partial**; core **partial**. **Priority P1.**

**Compat evidence.**
- stb_truetype rasterization with a persistent atlas, glyph cache and per-color/per-outline cache keys: `compat:src/render/glyph_atlas.h:27-39`, `:78`; consumers at `compat:src/render/compositor.cpp:1482`.
- Text style is a loose attribute map: outline, outline color, shadow, `rubykerning`, `rubysize`, `spacetop`/`spacemiddle`/`spacebottom`, `align`, plus wrapping. `compat:src/render/compositor.cpp:1532-1568`, `:1546`, `:1658-1661`. Ruby, scetween and glyph homing are tag handlers (`compat:src/script/lua_tags_text.cpp:119-190`), and typewriter is a per-glyph start-time tween (`compat:src/render/compositor.cpp:732`, `PendingTextMs` at `:773`).
- Kinsoku defaults and hanging punctuation are local helpers: `compat:src/render/line_break.h:8-20`. Word parts/indent/prohibit are configurable (`compat:src/render/compositor.cpp:646-690`).
- Missing: per-face font cache and fallback. `TagFont` loads a face when none is loaded (`compat:src/script/lua_tags_text.cpp:52-64`); a missing glyph has no fallback chain. `get_message_layer_height` is **approximated from the last `font` tag height**, not measured from laid-out text: `compat:src/script/lua_tags_var.cpp:144-149`.
- The glyph cache key includes fill and outline color (`compat:src/render/glyph_atlas.h:29-37`), so color/styling diversity multiplies atlas pages; the eviction watermark is six 1024² pages (`:78`).

**Core evidence.**
- ab_glyph rasterization with a coverage-oriented cache key `(font generation, glyph, scale)` (`core:src/text/glyph.rs:90-104`; `rasterize_glyph` at `:463`), layout including prohibit/indent/ruby/links: `core:src/text/glyph.rs:262-400` (kinsoku at `:324`, line-foot rule at `:353`, indent at `:374`), reveal and click-to-complete at `:1423`, `:1447`, `:1537`.
- A multi-face font map keyed by face name, named font bytes and selection: `core:src/text/glyph.rs:90-104`, `:586-618`. Face-variant fallback candidates (`-medium` → regular/bold) are generated at `core:src/text/mod.rs:48-67` and requested during font preparation (`core:src/host/script_io/scene/text.rs:270-285`). This is a **variant fallback**, not a system-font fallback for missing glyphs.
- Real measured message-layer metrics (`get_message_layer_width/height/line_width`) come from the text layout: `core:crates/asb-interpreter/src/tags/var_handler.rs:544-552`; the renderer exposes active-layer metrics at `core:src/text/glyph.rs:1035`.
- Rich style fields are parsed (`bold`, `italic`, `underline`, `strikeout`, separate shadow/outline sizes, ruby outline/shadow: `core:src/text/render.rs:31-55`, `:116-159`), but in the Artemis glyph renderer **bold/italic/underline/strikeout are not consumed**; only outline/shadow are (search of `core:src/text/glyph.rs` finds outline/shadow handling, no bold/italic/underline/strikeout use). So this is a model improvement, not a finished visual feature.
- No complex shaping or vertical layout in either implementation; core uses ab_glyph and compat uses stb_truetype without a shaping engine.

**Compatibility impact.** Missing-glyph handling and multiple face weights differ: a title that omits a face variant, or a localization that needs a fallback face, can show missing/incorrect glyphs in compat. `get_message_layer_height` can be visibly wrong for centered help dialogs and multi-line layout because compat uses the font-tag height instead of the actual pen extent. The color-keyed cache makes heavily styled text more likely to hit the six-page rebuild watermark. Core's own bold/italic/underline/strikeout gap means those attributes are also not a finished visual win there.

**General engine gap.** A face registry with variant fallback, per-glyph coverage caching independent of color, metrics derived from the actual layout, and a defined style-attribute implementation set (outline/shadow first; bold/italic/underline/strikeout only when actually rendered). Complex shaping and vertical layout remain a known shared gap, not a port target.

**Verification.** Compat has `text_rules_regressions.cpp`, `font_style_regressions.cpp`, `glyph_atlas_regressions.cpp`; core has glyph unit tests (including reveal order) and text tests. All synthetic; no official pixel comparison.

### 9. Layers, transitions, clipping, alpha, compositing

**Ratings:** compat **partial**; core **partial**. **Priority P1.**

**Compat evidence.**
- Retained layer table with ID-order Z, anchors, x/y scale, rotation, UV clip, reverse, optional affine matrix, mesh warp, parent transforms and stage masks: `compat:src/render/compositor.h:33-100`, `:113-170`. Tweens, `anime` frame sequences, draggable layers and layer events exist (`compat:src/render/compositor.cpp:926-957`, `compat:src/script/lua_tags_layer.cpp:184-198`).
- `[trans]` only reads `time`, `rule`, `vague`; it **does not read `type` or `input`** (`compat:src/script/lua_tags_layer.cpp:140-171`). A `type=0` transition with `time>0` therefore still starts a fade; the `input=0/2` policy cannot be honored. `[uitrans]` starts another transition without the same parameter handling (`:200-208`).
- `[lyedit]` is implemented as "reload file and re-apply a small set of transform props" (`compat:src/script/lua_tags_layer.cpp:173-182`), not as a pixel operation. This is a semantic mismatch for negative/gray/sepia/add/multiply/blend edits.
- A `lyc` source `mask=` is not loaded as a layer mask. Mask textures are loaded only for `intermediate_render_mask` (`compat:src/render/compositor.cpp:1419`, `:1822`) and applied through the shader coverage path (`:2134-2143`). There is no general file-mask composition on a plain layer.
- The shader path is a local GLES2 mobile-ABI subset with HLSL→GLSL conversion (`compat:src/render/layer_shader.cpp`, `compat:src/render/hlsl_glsl.cpp`); the project's docs limit it to a validated HLSL subset (`compat:docs/compatibility.md:43`).

**Core evidence.**
- Tree scene with parent transforms/opacity, clip, solid color, source `mask`, events and serialization: `core:src/compositor/scene.rs:29-67`; mask application in the reducer at `core:src/compositor/reduce.rs:952-959` and `:410-412`; props incl. clip/shader/constants/textures at `core:src/compositor/props.rs:28-67`.
- Transition state explicitly distinguishes type 0 (clear), type 1 (crossfade), type 2 (rule image) and honors `input` 0/1/2 when input skips: `core:src/render_pipeline/transition.rs:44-55`, `:77-93`, `:191-283`. Only types 1 and 2 are implemented; other types fall through (`:246-283`).
- `[lyedit]` is a real CPU pixel-edit queue supporting `negative`, `gray`, `sepia`, `add`, `multiply`, `blend`, applied to the layer's texture and redirected: `core:src/compositor/lyedit.rs:1-15`, `:89`.
- Shader pipeline: shared `DrawList`/shader group effects and a runtime HLSL subset compiler in `core:crates/art3m1s-render/src/hlsl.rs` (1122 lines) with host shader caching; see the ABI/limits note at `core:README.md:104` and the subset caveat at `:117`. Core's layer props do not expose compat's affine/mesh-warp extensions; compat remains ahead there for E-Mote ordering.

**Compatibility impact.** Titles using `lyedit` pixel filters get a visibly different result (usually a reload/transform instead of the filter). A `trans` with `type=0` fades when it should cut; input-skipping policy is ignored, so transitions cannot be locked or restricted to skip mode. `lyc mask=` layers lose their mask unless they also go through the intermediate shader path. Core's type coverage is also only 1/2, so multi-type transitions are not fully solved by porting the idea alone.

**General engine gap.** General CPU pixel-edit operations with persistent layer texture redirection; a file-mask source for ordinary layers; complete transition parameter semantics (`type`, `time`, `rule`, `vague`, `input`); and an explicit intermediate-render/shader-group contract shared by all three render paths. Keep compat's affine/mesh ordering extensions; do not regress them in a port.

**Verification.** Compat has `compositor_regressions.cpp` and many emote/compositor suites; core has compositor, lyedit and transition tests. Synthetic only; no official pixel comparison was found.

### 10. Audio, voice, movie + playback state

**Ratings:** compat **partial**; core **partial** (core owns logical state, host owns decode/output). **Priority P1.**

**Compat evidence.**
- Actual output backends: OpenSL ES on Android and equivalent Apple/OHOS paths; engine-side logical channels own gain/pan ramps and crossfades: `compat:src/audio/audio.h:20-40`, `compat:src/audio/audio_channels.h:13-26`. OGG/Vorbis is the packaged audio format via stb_vorbis (`compat:src/audio/vorbis_stream.cpp:1-30`); `PlayStream` exists for decoder audio (`compat:src/audio/audio.cpp:222`).
- Audio tags are 13 names (`splay`, `sxfade`, `sstop`, `sfade`, `span`, `seplay`, `voplay`, `vbplay`, `bplay`, `s2play`, `sestop`, `sefade`, `sepan`) handled by one function (`compat:src/script/lua_tags_audio.cpp:15`, `compat:src/script/lua_tag_dispatch.cpp:122-130`). There is **no `voice`/`/voice` tag entry or handler** and no `se_saveok`/`se_loadok`/`se_exitok` in compat source.
- `setonvideofinish`/`delonvideofinish` are not implemented; the generic `seton*` registry explicitly excludes `videofinish` (`compat:src/script/lua_tags_input.cpp:145-152`). Video end therefore cannot fire a script callback. `setonsoundfinish` is handled for sound IDs (`compat:src/script/lua_tags_input.cpp:113-124`).
- Video is an optional FFmpeg decoder plus layer/fullscreen player (`compat:src/render/video_decoder.cpp:7-11`, `compat:src/render/video_player.h:8-27`). There is no audio/channel snapshot in the ARCV checkpoint (`compat:src/save/checkpoint.h:24-31`), so BGM/SE/voice play state is not restored by the engine's own checkpoint. `get_sound_info` is absent from compat's var systems (`compat:src/script/lua_tags_var.cpp`; the only file query there is `file_exists` at `:111`).

**Core evidence.**
- Core is a logical audio/video state machine that emits host media commands; it does not decode/play itself. Audio state model: `core:src/audio/engine.rs:1-45`; `AudioStateBackend` at `core:src/audio/state.rs:20`; host media dispatch/advance at `core:src/runtime/media.rs:32-63`. Video state is similarly host-owned with layer textures (`core:src/video/engine.rs:1-20`, `core:src/video/state.rs:13`).
- Full tag surface includes `voice`/`/voice` (`core:crates/asb-interpreter/src/tags/mod.rs:375-376`; handler `sound.rs:225-281`) and `setonvideofinish`/`delonvideofinish` (`:461-462`), plus `se_*ok` (`:310-312`).
- Audio is persisted and restored in saves (`core:src/save/mod.rs:35-50`, `core:src/runtime/save_io.rs:90`, `:312`) and queryable through `get_sound_info` (`core:crates/asb-interpreter/src/tags/var_handler.rs:495`).
- Known gap: `/voice` is a no-op because backlog voice-link replay is not implemented (`core:crates/asb-interpreter/src/tags/sound.rs:277-281`); host media completion is required for finish events (`core:src/runtime/media.rs:204`).

**Compatibility impact.** Voice playback driven by the `[voice]` tag is missing in compat; video-end callbacks do not fire; `get_sound_info`-based UIs/logic cannot work; loading a save does not resume BGM/SE/voice unless the game's `onLoad` does it. Compat's own decoders are narrower (Vorbis only for audio), while core depends on the host's decoder set. Compat does have real device output, which core's core library deliberately does not.

**General engine gap.** A decode-agnostic media service boundary with complete logical state: `voice` and video-finish event handlers, sound-info queries, audio/channel snapshots in saves, and a defined engine-vs-host ownership split for PCM and video frames. On the compat side, add these semantics on top of its existing output backends; do not replace them with state-only core behavior.

**Verification.** Compat has `audio_stream_regressions.cpp`, `audio_ownership_regressions.cpp`, `video_decoder_regressions.cpp`; core has audio/video state tests and media host tests. No device audio/video was exercised here.

### 11. Mouse/keyboard/gamepad input

**Ratings:** compat **partial**; core **partial**. **Priority P2.**

**Compat evidence.**
- Normalized key state with 320 slots, press/down/up/decide edges, override bits and a touch-key alias: `compat:src/input/input_state.h:11-60`. Hosts feed mouse/key/touch (`compat:src/jni/native_activity.cpp:269-285`, `compat:src/host/mac_main.mm:257-285`); Android's key translation covers only Back/Enter/DPAD/Menu (`compat:src/jni/native_activity.cpp:269-281`), so letter keys/wheel/gamepad have no path on that platform.
- `keyconfig` parses a role→keys map (`compat:src/script/lua_tags_input.cpp:68-86`), but only roles **0** (advance), **1** (consulted for video-skip cancellation) and **14** (control skip) are actually consulted: `compat:src/script/lua_engine.cpp:1552`, `:1574`, `:1583`. Roles for hide/backlog/automode/skip/avoid (core's 3–13, 15–16) are ignored. There is no default keymap.
- No wheel input path and no gamepad/joystick code anywhere in compat source.

**Core evidence.**
- Host input feeds for mouse, click, mouse buttons, touch, wheel and keys: `core:src/runtime/input.rs:11-80`; a queued host input abstraction in `core:src/host/input.rs:4-30`; pointer hit-testing with alpha, hover/drag handling and override-aware dispatch in `core:src/runtime/input.rs:94-160`.
- 13 role constants and a default Windows keymap (mouse/Enter/wheel-down = advance, Space = hide, ↑/wheel-up = backlog, A = auto, Shift = skip, Ctrl = control skip): `core:src/runtime/control.rs:97-130`; role dispatch at `:850-900`; `avoid` in/out roles 15/16 at `:889-895`.
- Pointer hit tests use sprite alpha and layer events; `draggable`/`dragarea` and hover rollover/rollout are dispatched (`core:src/runtime/input.rs:433`, `:614-720`). Touch and wheel are host-fed (`core:src/runtime/input.rs:45`, `:52`).
- **No gamepad/joystick/controller API exists in core either** (search of `core:src` and `core:crates` returns no gamepad handling). Both repositories are therefore in the same place for gamepad: absent.

**Compatibility impact.** Keyboard shortcuts for auto/skip/backlog/hide that a framework registers through `keyconfig` do nothing in compat; only click/advance/Ctrl-skip work. Wheel scrolling/backlog navigation and gamepad input are unavailable. Gamepad absence is shared, so it is not a porting regression but is still a general gap.

**General engine gap.** A single normalized, queued input frame plus role-based dispatch for the full role table, wheel events, and a gamepad mapping layer. This is general input plumbing; titles should not need per-game key hacks.

**Verification.** Compat has Android JNI/util tests and a host smoke driver; core has input dispatch tests including pointer/touch. No real device or gamepad was exercised.

### 12. Dynamic character/emote extensions

**Ratings:** compat **partial**; core **partial**. **Priority P2.** This is a compat-ahead area in API breadth and texture-format coverage; **core is not a useful port source** for the missing SDK features.

**Compat evidence.**
- PSB v2–v4 parsing, MDF/zlib/limited lzfs, and a texture-format matrix including DXT1/DXT3/DXT5, BC7, RGBA8 and CI8: `compat:src/render/emote_model.cpp:311-317`; block decoders at `compat:src/render/block_decode.cpp:8`, `:145`. Scene evaluation, mesh deformation, masks, controllers, mirroring and ordering extensions live in `compat:src/render/emote_scene.cpp`, `emote_control.cpp`, `emote_combinator.cpp`, `emote_player.cpp`.
- The Lua surface is broad: **63 method-name spellings** (including capitalization aliases) at `compat:src/script/lua_engine.cpp:566-630`, covering rotations, coords, scale, mirror, color, grayscale, mesh division, hair/bust, timeline enumeration/set/blend, variables, queueing, skip/pass/step, etc. Unknown emote methods resolve to a logging stub rather than an error (`:640-652`).
- Documented gaps: no full SDK equivalence, arbitrary template instantiation, all stencil modes, full inheritance/depth/blending, independent shadow/lighting, particles, physics; multi-file PSB, ETC1/PVRTC, some curves/control metadata are incomplete; physics is explicitly not implemented (`compat:docs/compatibility.md:31-32`; `compat:docs/emote-capability-evidence.md:25-27`, `:91`, `:114-116`). ARCV/`onLoad` restoration does not guarantee player/timeline/blend state (`compat:docs/compatibility.md:33`).

**Core evidence.**
- PSB v2–v4 parsing and the object/resource graph (`core:crates/art3m1s-emote/src/lib.rs:1-10`, `core:crates/art3m1s-emote/README.md:38-55`), timelines, motion graph, base-motion resolution, 4×4 deformation grids and mesh interpolation. Texture support is only **DXT5 + BGRA8** (`core:crates/art3m1s-emote/src/atlas.rs:6-9`), with other formats rejected as `Other` (`:132-152`).
- Lua surface is 10 methods: `setScale`, `setCoord`, `setVariable`, `playTimeline`, `fadeInTimeline`, `fadeOutTimeline`, `stopTimeline`, `pass`, `step`, `skip` (`core:crates/asb-interpreter/src/lua_engine.rs:557-623`; commands at `core:crates/art3m1s-emote/src/player.rs:51-86`). No getters/controllers/mirror/timeline enumeration compared with compat.
- Core's own known gaps: stencil wipe and particle/model/camera layer effects; `pass`/`step`/`skip` accepted but not yet affecting timeline sampling; external-texture packages and non-DXT5 atlases (`core:crates/art3m1s-emote/README.md:75-80`).
- Integration: host-side layer content injection before scene children, inheriting parent transform/opacity/clip/shader/visibility/z-order/deletion, with current/pending instance promotion (`core:src/runtime/emote.rs:1-80`).

**Compatibility impact.** Compat can already render more formats and expose more of the SDK surface than core; the remaining gaps (physics, multi-file PSB, full stencil, some curves/control metadata) cannot be filled from core, which lacks them too (and is narrower in formats/API). The useful design takeaway from core is integration hygiene: current/pending layer promotion, host-owned layer injection, and explicit per-layer state; not a feature port. Conversely, core's 10-method API would regress compat if adopted.

**General engine gap.** Full E-Mote SDK parity (physics/particles, multi-file PSB, all stencil modes, more texture formats, complete method/controller surface, player state in saves) remains an independent research/implementation track. For integration, a clean dynamic layer/character attachment contract (owner-local ordering, transform/clip/visibility inheritance, save/restore of player state) is the generalizable part.

**Verification.** Compat has extensive synthetic emote suites and an evidence ledger; core has 42 `#[test]` functions inside its E-Mote crate. Both rely on synthetic fixtures; the core README references ignored game-asset tests that are not present in this revision. Neither has a controlled official-runtime comparison; compat's docs say so explicitly.

## 5. Cross-cutting findings

1. **Silent no-ops are the dominant compatibility hazard in compat.** Unknown `e.*` members become logging stubs (`compat:src/script/lua_engine.cpp:2573-2600`), and 68 core-registered tag names are absent from compat's dispatch tables (a few are handled by its runner; most are not); `backlog`, `writebacklog`, `rclick`, `autoskip_disable`, `macroadd`/`macrodel` are explicit `TagNoOp`s (`compat:src/script/lua_tag_dispatch.cpp:151-157`). A title can run to completion while its save UI, backlog, autosave, voice links or transitions quietly do nothing.
2. **The two runtimes make opposite architecture choices around media and I/O.** Core owns logical state and delegates decode/output to the host; compat owns real Vorbis/OpenSL/Apple/OHOS output and FFmpeg video but has no host I/O continuation. A port should extract semantics (state, events, queries, snapshots), not replace compat's working backends.
3. **Core is not uniformly ahead.** Compat is ahead on native BOWS/BOWG import (core has none), E-Mote API/format breadth, real audio output, and stock Lua 5.1 semantics. Those must be preserved. Core is ahead on tag coverage, backlog, async I/O, encoding conversion, layer edit/mask/transition parameters, and key-role dispatch. Neither implements gamepad input or complex text shaping/vertical layout.
4. **Both save systems are private formats with native-looking names.** Compat writes ARCV checkpoints and its own `system.dat`; core writes JSON into `save0001.dat`-style names, `saveg.dat`, and `system.dat`. Neither round-trips native saves. The generic fix is a magic/version envelope plus non-destructive import, not more filename heuristics.
5. **Static evidence beats label matching.** Compat's comments explicitly mark several gaps (`autoskip_disable`, BOWG read lines, HLSL subset); those comments are accurate in this revision. Core's comments also mark unfinished edges (`voice` backlog link, `pass`/`step`/`skip`, backlog UI settings not consumed). The audit should keep both lists visible rather than treating either side as a finished specification.

## 6. Additional high-value items (outside the top five)

- **Font fallback and face variants:** per-face cache + `-medium` → regular/bold variant lookup (`core:src/text/mod.rs:48-67`); real layout metrics for `get_message_layer_height` instead of last-font-height approximation (`compat:src/script/lua_tags_var.cpp:144-149` vs `core:crates/asb-interpreter/src/tags/var_handler.rs:544-552`).
- **Coverage-only glyph caching:** compat keys atlas cells by fill and outline color (`compat:src/render/glyph_atlas.h:29-37`), so color/style diversity consumes atlas pages (six-page watermark, `:78`); core's cache key is coverage-oriented and color is applied at draw (`core:src/text/glyph.rs:90-104`, `:463`).
- **Full keyconfig role dispatch + wheel:** compat only consumes roles 0/1/14 (`compat:src/script/lua_engine.cpp:1552-1583`) while core has 13 roles/default keymap (`core:src/runtime/control.rs:97-130`).
- **Host VFS provider:** read_range/write/delete/mtime + overrides + case-folded directory index (`core:src/host/provider.rs:13-31`, `core:src/host/files.rs:324-410`).
- **Audio state snapshots and `get_sound_info`:** core persists/restores BGM/SE/voice (`core:src/save/mod.rs:35-50`) and exposes sound info (`core:crates/asb-interpreter/src/tags/var_handler.rs:495`); compat's checkpoint omits audio (`compat:src/save/checkpoint.h:24-31`).
- **Native save interop as an independent track:** compat has the only native importer (`compat:src/save/native_save.cpp:88-114`); add native BOWG write/merge and read-line application, and never overwrite an unrecognized `saveg.dat` with a private format.

## 7. Top 5 high-value general work items

These are the highest-value general (non-title-specific) items for artemis-compat, ordered by compatibility leverage. Each names the design reference to study, not code to copy.

1. **History and read-state subsystem (backlog + read history).**
   Implement backlog page capture with reproduction tags, `writebacklog`/`rp`/`backlog` settings semantics, the `get_backlog_size`/`get_backlog_tags`/`get_message_tags` queries, and apply native BOWG read-line sets to the already-read store. Today compat has no backlog at all (`compat:src/script/lua_tag_dispatch.cpp:151-152`) and decodes but ignores BOWG read lines (`compat:src/script/lua_engine.cpp:2203-2204`). Design reference: `core:src/text/backlog.rs:18-215`, `core:src/runtime/text.rs:338-365`, `core:crates/asb-interpreter/src/tags/var_handler.rs:510-539`. Acceptance: page reproduction round-trip, query hooks, `rp backlog=`/`writebacklog` behavior, and a native read-line import test.

2. **Complete native tag/event coverage and control-state parity.**
   Close the tag-coverage gap (68 core-registered names absent from compat's tables) for the entries that represent native engine semantics (start with `voice`, `setonvideofinish`, `exkey`, `autosave`, `avoid`, `rclick`, `syssave`, `slider`, `statusbar`, `caption`, `uidel`, `debugprint`, `callnative`, `httpget`/`httppost`), make `macroadd`/`macrodel` real, implement `autoskip_disable` by cancelling auto mode and command skip, and wire the full keyconfig role table (including avoid roles). Reference: `core:crates/asb-interpreter/src/tags/mod.rs:293-468`, `core:src/runtime/control.rs:97-130`, `:449-452`; `core:crates/asb-interpreter/src/macro.rs:95-145`. Acceptance: a script using any registered tag never falls into a silent no-op; `autoskip_disable` has a behavioral test; key roles have dispatch tests. This subsumes the separately requested area 6.

3. **Encoding conversion and Lua API/string parity.**
   Add an engine conversion service (`sjis`/`euc-jp`/`iso-2022-jp`/`utf-8`, plus declared GBK/GB18030) exposed through `e:convertEncoding`, add the missing `e.*` members (volume setters, clipboard, script-stack setters, `setLogFilter`, `restoreFontCache`, `exit`), and install original-Lua numeric string coercion for non-numeric arithmetic. Compat currently has 43 `e.*` members and no conversion (`compat:src/script/lua_engine.cpp:862-904`, `compat:src/util/encoding.cpp:135-147`); core's `EngineApi` has 52 methods and a real converter (`core:crates/asb-interpreter/src/lua_engine.rs:627`, `:1410`, `:1560-1588`; coercion at `interpreter.rs:23-61`). Acceptance: conversion round-trips for each charset, API-presence test, and arithmetic-coercion regressions.

4. **Resumable host-I/O continuations and interpreter-owned estag/wait scheduling.**
   Move queue/wait bookkeeping into the execution model (queued-call barriers, wait checkpoints, PC ownership across suspension) and add a host-I/O continuation that can suspend and resume. Compat currently drains `enqueueTag` at host command boundaries (`compat:src/jni/native_activity.cpp:555-560`) and has no coroutine/yield path. Reference: `core:crates/asb-interpreter/src/io_continuation.rs:1-183`, `core:crates/asb-interpreter/src/interpreter.rs:69-96`, `:483-491`. Acceptance: save/load/call from inside callbacks preserves PC and queue order; queued wait after return does not skip an instruction; host I/O can suspend without re-entrant flushing.

5. **Layer semantics parity: pixel edits, source masks, transition parameters.**
   Replace the current `lyedit` "reload + transform" behavior with the six CPU pixel operations and persistent per-layer texture redirection; load `lyc mask=` as an ordinary layer mask; implement `trans` `type` (0/1/2), `input` (0/1/2) and rule/vague matching the reference. Reference: `core:src/compositor/lyedit.rs:1-15`, `core:src/compositor/reduce.rs:952-959`, `core:src/render_pipeline/transition.rs:44-55`, `:77-93`, `:246-283`. Acceptance: `lyedit` visual tests for each mode, mask composition test, transition type/input matrix tests. Keep compat's affine/mesh/order extensions intact.
