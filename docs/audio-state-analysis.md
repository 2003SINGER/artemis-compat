# Audio state in ARCV checkpoints

Analysis of the remaining "audio/channel state in checkpoints" gap against the
audio snapshot/restore design in `art3m1s-core`.

## Basis and scope

- This is a read-only analysis of `feat/portable-runtime`, dispatched against
  `9363870` and analyzed against commit `0e6a232`. The gap described in
  Section 1 is the state at `0e6a232`, before the fix; line references in
  Sections 1-5 are tied to that revision so the evidence can be checked
  against a stable commit. While the review ran, `2e8393f` (native backlog
  plus voice-tag semantics) and several render/history commits were committed
  by other work, so some line numbers moved.
- `art3m1s-core` is MPL-2.0. Its behavior and data model are used as a reference
  only; no core source was copied into compat or into this document.
- Real framework evidence comes from anonymous samples: **O** (older framework
  generation), **N1** and **N2** (newer generations). File paths below are the
  generic framework paths inside those packs; no title, character, story, or
  commercial text/data is reproduced. The existing X55 validation run is
  referred to as the anonymous save/load run.

## Decision in brief

**Implement now: persist the logical BGM channel only. Defer SE, voice, and
full channel-state snapshots.**

The core design persists every active BGM/SE/voice channel and replays all of
them from the beginning. Compat should not mirror that wholesale:

- Real frameworks already replay looping SE and the current voice from their own
  restored script tables (samples O and N2), or deliberately clear/reset those
  channels during load (sample N1). An engine snapshot of SE/voice would
  duplicate, restart, or resurrect sounds the framework owns.
- Real frameworks do **not** reliably replay BGM. Sample O has a BGM replay
  helper, but its saved-file equality guard makes it a no-op after `scr` is
  restored. Samples N1 and N2 have no BGM replay on their load paths. They rely
  on BGM continuing through load. Compat currently calls `StopAll()` on every
  load, so BGM is lost whenever the saved state had BGM playing.
- BGM is the one channel that is single, long-lived, not reliably reconstructed
  by scripts, and small enough to persist without a backend redesign.

The recommended scope is a new ARCV `audio` section carrying one optional BGM
record (file, loop flag, target gain, target pan), restored **before** `onLoad`
so the framework's own `sfade`/stop/replacement logic remains authoritative.
Playback position, fade phase, decoded PCM, device state, and backend voice
keys stay out of the checkpoint.

## Implementation status

**Implemented in `d09788e` (`feat(audio): persist logical BGM continuity in
checkpoints`).** That commit adds:

- the ARCV v4 optional BGM record (`CheckpointBgm`/`CheckpointAudio`) with
  file, loop, target gain, and target pan;
- `AudioChannels::SnapshotChannel` plus file/loop metadata on the logical voice
  record;
- save capture from the `bgm` channel and restore before `onLoad`, including
  pan reapplication;
- v2/v3 decode compatibility with an empty audio record;
- container and runtime ordering regressions (reported as 41/41 passing).

The BGM gap in Section 1 is therefore closed. SE, voice, one-shot, wait, and
finish-handler persistence remain deliberately deferred as described in
Sections 3.6 and 5.

---

## 1. Compat behavior at the analysis baseline and gaps

### 1.1 Checkpoint model and save path

- `CheckpointV2` contains variables, runner flow, macro scopes, semantic scene
  commands, and native backlog history. There is no audio member
  (`src/save/checkpoint.h:67-73`).
- The container is ARCV version 3: `variables`, `flow`, `scopes`, `scene`, and
  `backlog` sections, with a final CRC (`src/save/checkpoint.cpp:333-355`).
  Decode accepts the earlier four-section version 2 and the five-section
  version 3; version 1 is handled by the legacy path, and other versions are
  rejected (`src/save/checkpoint.cpp:357-384`, and the legacy detection at
  `src/script/lua_engine.cpp:2521-2522`). Version 3 was introduced for backlog
  history and is already committed on this branch.
- `LuaEngine::SaveSnapshot` runs the optional `onSave` callback, then captures
  variables (excluding `g.`, `s.`, `t.`), runner flow, scopes, scene commands,
  layer events, and backlog settings/pages, and writes the ARCV file
  (`src/script/lua_engine.cpp:2465-2512`). There is no audio capture.
- Scenario slots remain atomic through `WriteSaveFile`; the system bank is
  committed separately after the checkpoint write (`src/script/lua_engine.cpp:2507-2510`).

### 1.2 Load path and ordering

`LuaEngine::LoadSnapshot` (`src/script/lua_engine.cpp:2515-2638`) decodes and
validates the complete checkpoint before mutating state, then:

1. restores variables and macro scopes (`:2550-2557`, `:2573-2574`);
2. clears the tag queue and wait state, restores backlog and ephemeral flags
   (`:2559-2567`);
3. stops video/emote/audio and resets logical channels
   (`videos_.clear(); emotes_.clear(); if(audio_) audio_->StopAll(); if(sounds_) sounds_->Reset();`
   at `:2569-2570`);
4. clears sound-finish handlers, pending clicks, drags, layer events
   (`:2571`);
5. restores the compositor scene, runner flow, and layer events
   (`:2575-2584`);
6. calls `onLoad` (`:2586`).

The native BOWS and legacy ARCV v1 branch does the same audio teardown at
`:2621-2623` and calls `onLoad` at `:2634`. No branch restores audio afterward.

Consequences today:

- Loading any ARCV v2/v3 checkpoint, native BOWS import, or legacy ARCV v1
  checkpoint silences BGM/SE/voice. Only whatever the framework's `onLoad` (or
  subsequent queued tags) starts will play.
- `onLoad` runs after audio has been cleared. Tags it dispatches immediately
  take effect before `LoadSnapshot` returns; tags it enqueues are processed
  later by the runner.
- The checkpoint already records sound wait intent in the runner flow
  (`CheckpointWait::sound`/`sound_key`, `src/save/checkpoint.h:15-21`),
  but `sounds_->Reset()` removes the playing channel, so a restored
  `[wait se=]` cannot observe the saved channel (`src/script/lua_engine.cpp:2276-2278`).
  Sound-finish handlers are cleared and never persisted
  (`:2337-2347`, `:2571`).

### 1.3 What audio state exists in the engine

The audio subsystem has two layers, and only one of them is a candidate for
serialization.

- **Tag/logical layer** — `LuaEngine::TagAudio` maps BGM tags to the fixed
  channel name `bgm`; `seplay`, `voplay`, `vbplay`, `bplay`, `s2play`, and the
  newer `voice` tag share the remaining channel namespace. SE/voice tags use
  their `id` attribute (default `"0"`); `voice` without an id gets
  `voice:<serial>` (`src/script/lua_tags_audio.cpp:18-45`). BGM loops by
  default, other channels loop only with `loop=1` (`:46-50`). Playback goes
  through `AudioChannels::Play`; stop/fade/pan go through the matching methods
  (`:68-79`). `allsoundstop` calls only `Audio::StopAll()` (`:83-87`).
- **Logical channel bookkeeping** — `AudioChannels` owns a `serial_`, a
  `voices_` map of backend key to gain/pan ramps, and a `current_` map of
  channel name to current backend key (`src/audio/audio_channels.h:12-44`).
  `Play` creates a backend key, asks the backend to start it, stops the
  channel's previous tracks, and records a ramp (`src/audio/audio_channels.cpp:12-28`).
  `Update` prunes finished tracks and applies interpolated gain/pan
  (`:73-89`). `Reset` clears the maps without stopping the backend (`:91-94`);
  the load path calls `Audio::StopAll()` first.
  - **The current `Voice` record does not retain the file or loop flag**
    (`src/audio/audio_channels.h:34-39`). Only the backend key, channel,
    ramps, and stopping flag are kept. A snapshot cannot be produced from this
    layer without first adding that metadata.
  - `current_` identifies the audible track for a channel; `voices_` may also
    contain retiring tracks from a BGM crossfade (`src/audio/audio_channels.cpp:30-44,73-89`).
    A BGM snapshot must use `current_["bgm"]` and reject a stopping track.
  - SE and voice share one channel map. The newer `voice_channels_` map records
    only the latest tag kind for auto-mode gating
    (`src/script/lua_engine.h:529-535`, `src/script/lua_tags_audio.cpp:40-45`),
    not a durable kind for playback state.
- **Output/backend layer** — `Audio` exposes only `Play`, `PlayStream`,
  `PlaybackMs`, `Stop`, `StopAll`, `IsPlaying`, `SetVolume`, `SetPan`, pause
  and resume (`src/audio/audio.h:28-43`). It has no getter for the current
  file, loop flag, gain, or logical channel. The host build is a silent stub
  (`src/audio/audio.cpp:34-56`); the Android backend owns private voices,
  decoder sources, ring buffers, and a feed thread
  (`src/audio/audio.cpp:62-171,213-291`). Apple and OHOS have their own
  backend implementations. Presentation position is a backend value
  (`Audio::PlaybackMs`, `src/audio/audio.cpp:262-267`).

### 1.4 Gaps, by channel

| Channel | Current compat behavior | What the frameworks do on load | Assessment |
| --- | --- | --- | --- |
| BGM | Stopped by `StopAll()` on every load; no snapshot | O attempts a guarded replay that does not emit a new play after `scr` restore; N1/N2 do not replay BGM and rely on continuity | **Real gap.** BGM should be persisted and restored. |
| Looping SE | Stopped/reset on load | O `replay_se()` replays loop entries from `scr.se`; N2 `sesys_resume()` replays loop entries; N1 clears SE state and stops engine SE slots | **Script-owned.** Engine persistence would duplicate or contradict the script. |
| One-shot SE | Stopped/reset on load | Not replayed; N1 explicitly stops SE slots; O/N2 replay loops only | **Do not persist.** |
| Voice | Stopped/reset on load; no durable SE/voice kind | O replays the current page's voice from its text state; N2 does the same via `sesys_voreplay`; N1 clears voice state and does not replay | **Script-owned.** Engine persistence could replay a voice that finished, is suppressed by config, or was intentionally dropped. |
| Playback position, fade phase | Backend-only; not introspectable | Not part of any framework state | **Do not persist.** Replay from start as core does. |
| Sound wait / finish handlers | Flow records the wait, but channel and handlers are cleared | Frameworks re-register handlers and re-decide waits while rebuilding text | **Out of this change.** Core does not persist these either. |

### 1.5 Real-framework evidence

**Sample O (older generation) — replays SE/voice, but its BGM replay is
guard-suppressed.**

- Registers `onLoad = "restore"` in `system/init.lua:225-232`.
- `restore` calls `loadconv(true)` to restore `scr`/`log`/`btn`
  (`system/adv/fileio.lua:12-15`; persistence at `:185-205`). It then closes UI,
  resets flags, and either replays directly from a select branch
  (`:114-116`) or calls the UI `load_next` label (`:122-125`).
- The compiled UI label `load_next` invokes `restoreText` (verified from the
  label/function strings in `system/ui.asb`).
- `restoreText` calls `systemsound("replay")` and, when the current page has
  voice data, `voice_mainloop()` (`system/adv/fileio.lua:153-166`).
- `systemsound("replay")` copies `scr.bgm` and calls `bgm_play`, then
  `replay_se()`, then `lvoRestart()` (`system/media/sound.lua:26-34`).
  `replay_se` replays only entries with `loop == 1` (`system/media/se.lua:106-116`).
- `bgm_play` returns without emitting `splay`/`sxfade` when the mapped file
  equals `scr.bgm.file` (`system/media/bgm.lua:31-54`). The replay helper
  passes the restored script's BGM name through `getplaybgmfile`
  (`system/media/bgm.lua:5-23`); after `loadconv`, that maps back to the same
  file, so the equality guard hits. **The script's BGM replay is effectively a
  no-op; BGM must already be playing for this framework's guard to be
  correct.**
- Therefore sample O owns looping SE and voice replay, while still depending on
  the engine to keep BGM alive across load.

**Sample N1 (newer generation) — stops SE and drops voice, never touches BGM.**

- `restore` calls `loadconv(true)` and sets `loadstart = true`, then runs
  `quickjumpui(..., "load")` (`system/adv/fileio.lua:12-15,116`).
- `quickjumpui` skips `allsound_stop` precisely when `loadstart` is set
  (`system/adv/quickjump.lua:449-458`, with the same guard inside `quickjump`
  at `:65-69`). The comment there states that load does not stop sound.
- `quickjump` calls `sesys_reset()`, which resets the SE/voice script buffers
  and emits `sestop` for the tracked SE slots
  (`system/media/se.lua:19-37`). Its `restoreText` block is commented out in
  this generation (`system/adv/fileio.lua:169-204`).
- No `bgm_play` call exists on this sample's load path; use sites are title,
  extra, staff, and config screens. N1 thus also expects the engine to carry
  BGM through load, and it does not replay loop SE/voice at all.

**Sample N2 (newer generation) — replays loop SE and voice, never BGM.**

- `restore` again loads `scr` and reaches the UI `load_next` label for a
  click-wait load (`system/adv/fileio.lua:12-15,131`); the select branch calls
  `sesys_resume` directly (`:123`).
- The active `restoreText` calls `sesys_resume()` and replays the current
  text's voice via `sesys_voreplay` (`:160-176`). The compiled UI
  `load_next` references `restoreText` (verified from `system/ui.asb` strings).
- As with N1, no load-path `bgm_play` call was found in the extracted
  framework scripts; the only BGM starts are title/extra/staff/config/UI
  operations.

**Recorded X55-style run.** The existing verification records a successful
QLOAD (`load: v2 checkpoint restored via onLoad`) and resumed prints/clicks
(`docs/verification-20270102.md:185-190,225-228`). The companion run log for
that save shows BGM had been stopped before the checkpoint was written, so
that run does not prove BGM resume; it also shows no engine-level audio
restore. The open item list still names audio/channel state in checkpoints
(`docs/verification-20270102.md:243-246`).

**Conclusion.** The earlier assumption that `onLoad` replays audio
(`docs/superpowers/specs/2026-10-24-arcv-v2-runtime-checkpoint-design.md:162-163`)
is true for looping SE and voice in O/N2, but not for BGM. It is also not
uniform: N1 clears SE/voice and replays neither. This is exactly why a
full-engine snapshot would be wrong for SE/voice and a BGM-only snapshot is
appropriate.

---

## 2. Core behavior and design reference

### 2.1 Snapshot model

- `SaveData.audio` is an optional `AudioSnapshot`
  (`art3m1s-core:src/save/mod.rs:76-78`). A missing field keeps old saves
  readable; the load path then restores no audio and waits for later script
  events.
- `AudioSnapshot` has one optional `bgm` and vectors of `se` and `voice`
  channels (`art3m1s-core:src/save/mod.rs:32-43`). The file comment states the
  design contract: it records what should currently play, not progress, and
  every channel is replayed from the start.
- `AudioChannelSnapshot` stores `id`, `file`, `loop_play`, raw `gain`, raw
  `pan`, and `skippable` (`art3m1s-core:src/save/mod.rs:44-53`). There is no
  position, fade phase, or backend handle.

### 2.2 Capture

- The runtime save path calls `onSave`, applies the gameplay checkpoint,
  captures scene/message text, sets the waiting flag, then attaches
  `AudioSnapshot::from_audio(self.audio)` and writes the JSON save
  (`art3m1s-core:src/runtime/save_io.rs:51-93`; audio at `:90`).
- `AudioSnapshot::from_audio` reads the logical `AudioBackend` state and keeps
  only channels whose `playing` flag is set. BGM is optional; SE and voice
  vectors are sorted by id (`art3m1s-core:src/save/legacy_audio.rs:17-40`).
  Raw gain/pan are the stored targets, not the current interpolated values
  (`:4-15`).
- The FFI/host path snapshots its logical active map instead: each `Playback`
  holds an `AudioChannelSnapshot`, and `Audio::snapshot` emits BGM/SE/voice
  records from those still active (`art3m1s-core:src/host/script_io/audio.rs:75-116`).
  Captures occur only when the scene exists in that path
  (`art3m1s-core:src/host/script_io.rs:1476-1489`).
- Gain/pan controls update the recorded gain/pan target in the active snapshot
  (`art3m1s-core:src/host/script_io/audio.rs:614-630`).
- `allsoundstop` with a fade marks active tracks `snapshot = None`, so a save
  during the fade records no channel; an immediate stop clears active tracks
  (`art3m1s-core:src/host/script_io/audio.rs:471-484`). This is tested: a save
  during a 3000 ms all-sound fade captures only later playbacks
  (`art3m1s-core:src/host/script_io/tests.rs:5602-5633`).
- Voice serials are derived from auto ids such as `voice:N` when present
  (`art3m1s-core:src/host/script_io/audio.rs:149-155`).

### 2.3 Restore and ordering

- Load stops all media, resets scene/control state, restores interpreter
  variables and position, fires `onLoad`, flushes pending tags, restores the
  scene, re-applies system volumes, and **then** restores the saved audio
  snapshot (`art3m1s-core:src/runtime/save_io.rs:240-313`; stop at `:263`,
  `onLoad` at `:291-293`, pending-tag flush at `:297-300`, audio restore at
  `:311-313`).
- Core therefore treats the saved snapshot as authoritative after `onLoad`.
  Any audio started by `onLoad` is replaced/overridden by what was actually
  playing at save time; old saves without a snapshot leave `onLoad`'s audio in
  place.
- `restore_audio_snapshot` calls `AudioSnapshot::restore_into`, which replays
  BGM, then SE, then voice with fade-in zero and no buffer hint
  (`art3m1s-core:src/runtime/media.rs:65-123`;
  `art3m1s-core:src/save/legacy_audio.rs:42-83`). It reconstructs the A-B loop
  companion from the `_a`/`_b` file naming convention for BGM
  (`art3m1s-core:src/runtime/media.rs:68-90`), then emits host media play
  records for each channel (`:78-121`).
- The host protocol has a pre-commit `prepare_restore`: it builds an active map
  from the snapshot, rejects duplicate channels and more than 1024 playback
  entries, allocates fresh playback ids, and sends one `restore` command
  (`art3m1s-core:src/host/script_io/audio.rs:118-185`). `commit_restore`
  installs the map, clears pending/ready handler state, and leaves stale ids
  invalid (`:187-201`).
- The host/sink owns real output and completion status; core only stores
  logical channels and emits commands. Playback position and PCM are not in
  the save.

### 2.4 Evidence from core tests

- Snapshot round-trip and old-file compatibility:
  `art3m1s-core:src/save/mod.rs:289-344`.
- Active channels replay from the start with target gain/pan and no fade:
  `art3m1s-core:src/save/legacy_audio.rs:92-137` (restored gain is the target
  linear value and `fade` is `None`).
- A fresh runtime restores BGM (including the `_a` → `_b` loop companion) and
  voice from the saved state, emits a single `restore` command, and treats the
  pre-load playback id as stale:
  `art3m1s-core:src/host/script_io/tests.rs:5635-5866`.
- Save during all-sound fade: `art3m1s-core:src/host/script_io/tests.rs:5602-5633`.

### 2.5 Limits of the core design worth knowing

- Every active SE/voice is persisted, including one-shots, and a mid-fade
  channel that was stopping can still have its snapshot retained in the
  runtime active map unless a fade-stop path cleared it. This is acceptable for
  core's host model but is a poor match for compat's script-owned SE/voice.
- Fade progress and playback position are deliberately discarded, so restore is
  a restart, not continuity.
- Gain/pan are target values; a save taken during a transient fade records the
  fade target, not the value at the save instant.
- Restoring after `onLoad` means a framework's load-time fades/volume
  resynchronization can be overridden by the snapshot. Compat can improve on
  this by restoring BGM before `onLoad`.
- The core runtime and the host/FFI capture paths differ slightly (runtime
  always attaches audio; the host path only when a scene exists). They agree
  on the snapshot content and replay contract.

---

## 3. Recommended minimal general implementation and risks

### 3.1 Scope

Persist only the logical BGM channel. Leave looping SE, one-shot SE, voice,
sound-finish handlers, sound waits, and playback progress to the script,
`onLoad`, and the backend.

This is a deliberate behavioral choice, not a claim of full core parity. It
closes the observed BGM-continuity gap without taking ownership of state the
frameworks already manage.

### 3.2 Proposed data model

Add a small, self-contained record to the checkpoint model, for example:

```text
CheckpointAudio:
    has_bgm: bool
    bgm: CheckpointBgm

CheckpointBgm:
    file: string        # resolved pack path passed to AudioChannels::Play
    loop: bool
    gain: int           # target, 0..1000
    pan: int            # target, -1000..1000
```

No `id` is needed for the single `bgm` channel. No `skippable` field has
meaning for BGM. If future evidence justifies persisting looping SE/voice, add
a separate generic channel list rather than changing the meaning of these
fields; do not do that now.

### 3.3 Logical-layer capture

- Extend `AudioChannels::Voice` to retain the `file` and `loop` passed to
  `Play` (`src/audio/audio_channels.h:34-39`), or add an equivalent small
  record alongside the gain/pan ramps. This is engine-internal state; the
  backend API does not change.
- Add a capture method on `AudioChannels` (`d09788e` adds
  `SnapshotChannel` plus `ChannelSnapshot`) that:
  1. looks up `current_["bgm"]`, not the whole `voices_` map, so a retiring
     crossfade track is excluded;
  2. rejects a track whose `stopping` flag is set;
  3. verifies the backend still reports the track as playing (this also
     protects against stale `current_` after `allsoundstop`, which calls
     `Audio::StopAll()` without `AudioChannels::Reset()`,
     `src/script/lua_tags_audio.cpp:83-87`);
  4. returns the stored file/loop and the target (`to`) gain/pan, rounded and
     clamped.
- A host with a silent stub reports nothing as playing
  (`src/audio/audio.cpp:42-52`), so no snapshot is written there; that is
  correct because it has no audible output. Real backends report playing
  tracks, and tests use a recording stub (Section 4).

### 3.4 Save and load integration

- In `LuaEngine::SaveSnapshot`, capture BGM after the optional `onSave`
  callback has completed, alongside the backlog capture
  (`src/script/lua_engine.cpp:2476-2505`). If `sounds_` is null or the capture
  reports no playing BGM, encode an empty `has_bgm = false` record.
  Capturing after `onSave` matches core and records any audio change the save
  callback deliberately made.
- On load, retain the existing stop/reset at
  `src/script/lua_engine.cpp:2569-2570`. After variables, scene, and flow are
  restored and **before** `CallEvent(onLoad, ...)` at `:2586`, if the checkpoint
  has BGM and `sounds_` exists:
  - call `AudioChannels::Play("bgm", file, loop, gain, 0, NowMs(), false)`;
  - if pan is nonzero, call `AudioChannels::Pan("bgm", pan, 0, NowMs())`
    (the `Play` API does not take a pan argument);
  - if the call fails (missing/corrupt asset), log a warning and continue the
    load; do not reject a valid checkpoint because one audio asset is absent.
- Do not clear or reconcile other channels after `onLoad`. If `onLoad` starts
  looping SE/voice, those remain; if it stops or replaces BGM, the script wins.
- Legacy/BOWS/ARCV v1 paths have no audio record and keep their current
  behavior. v2/v3 checkpoints decode with `has_bgm = false`.

Restoring before `onLoad` is the important compat-specific choice:

- Sample O's restored `scr.bgm.file` guard sees BGM already playing and skips
  its ineffective replay.
- Sample N1/N2's `sesys_resume`/voice replay and `sload`-style `sfade` calls
  operate on an existing BGM channel, so volume/pan resynchronization is not
  lost.
- A framework that deliberately calls `sstop`/`allsoundstop` in `onLoad` can
  still stop the restored BGM.
- A framework that unconditionally `splay`s the same BGM again will restart it
  from the beginning; this is an audible restart but not a duplicate channel.
  Tests should pin the final state rather than the number of play calls.

### 3.5 Container format

- ARCV version 3 is already committed and carries the five backlog-era
  sections (`src/save/checkpoint.cpp:333-355`). Do not silently add a sixth
  section under version 3: existing v3 files would then fail trailing-data
  checks, and the format would be ambiguous.
- Add **ARCV version 4** with six sections: the current five plus `audio`.
  Decode should accept 2, 3, and 4; v2/v3 produce an empty audio record, while
  v4 requires and validates the audio section. Update the version guards
  (`src/save/checkpoint.cpp:364-380`) and test fixtures accordingly.
- Encode the BGM record with the existing bounded string/section helpers
  (`src/save/checkpoint.cpp:34-43`). Reject non-finite/out-of-range numeric
  values if the types are widened later; for the initial integer fields,
  validate/clamp gain to 0..1000 and pan to -1000..1000 and reject an empty
  `file` when `has_bgm` is true.
- If the team ever decides to combine audio with the backlog change before v3
  is published, coordinate a single writer and re-run both suites; once a v3
  writer exists, use v4 rather than redefining v3.

### 3.6 What remains out of scope

- **Looping SE/voice snapshots.** O/N2 already replay them; N1 intentionally
  resets them. Any future addition must restore before `onLoad`, deduplicate by
  channel id, and never restore one-shots. There is no current evidence that
  this is needed.
- **One-shot SE and voice.** Don't persist. A voice that finished before save
  would be resurrected; N1 deliberately clears voice; config-driven voice
  suppression would be bypassed.
- **Wait/finish-handler persistence.** `onsoundfinish_` and `se_wait_` are
  script/frame state; frameworks rebuild them in `restoreText`. Core does not
  persist them either. If a specific wait bug appears, fix it in the runner
  layer, not in the audio snapshot.
- **Playback position, fade phase, PCM/decoder/ring state, device handles, and
  backend voice keys.** Backend-owned. Replay from the start with fade 0, as
  core does. A-B companion discovery is repeated by `VorbisStream::Open`
  (`src/audio/vorbis_stream.cpp:47-67`), so only the base file and loop flag
  need saving.

### 3.7 Risks and mitigations

| Risk | Evidence / why | Mitigation |
| --- | --- | --- |
| Duplicate or restarting BGM from `onLoad` | O guards same-file replay; a framework may still issue an unguarded `splay` | Restore before `onLoad`; keep one `bgm` channel; test final state and single active BGM; accept at most a restart glitch. |
| `onLoad` fades/stops BGM and is overridden | Core restores after `onLoad`; compat would differ | Restore **before** `onLoad`; do not clear other channels after it; add ordering tests. |
| Saved gain/pan is a transient UI state | Save menus may fade/duck BGM before `onSave`; bridge/capture records the target | Test save-from-menu behavior; frameworks' loadmask/restore fades normally reapply the volume; if a real sample shows silent BGM, capture only file/loop or a stable gain in a follow-up. |
| Fade progress and position lost | Core explicitly replays from start (`src/save/mod.rs:32-33`; `legacy_audio.rs:92-137`) | Accept; document that BGM starts at 0 after load. |
| Old v2/v3 saves regress | New version guard could reject existing files | Accept 2/3/4; v2/v3 audio defaults empty; add explicit v2 and v3 fixtures to `checkpoint_regressions`. |
| Missing/corrupt BGM asset fails load | Replay at load can fail | Log warning and keep the checkpoint restored; do not make audio failure fatal. |
| Silent host/headless captures nothing | Host stub `IsPlaying` is always false | Use recording stub in tests; verify real Android/Apple/OHOS backends; no snapshot on silent hosts is acceptable. |
| Stale channel state after `allsoundstop` | Raw handler stops backend but does not reset `sounds_` (`lua_tags_audio.cpp:83-87`) | Capture checks backend `IsPlaying` and `stopping`; add a test for save immediately after `allsoundstop`. |
| Crossfade old track leaks into snapshot | `voices_` retains retiring tracks; only `current_` names the current track | Capture via `current_["bgm"]`; test a mid-crossfade save. |
| Concurrent format work | v3 was committed by another workstream; parallel edits to checkpoint files are active | Use v4 and coordinate one writer; do not edit v3 in place; re-run checkpoint/runtime suites after merge. |
| Host/backend ownership creep | `Audio` has no introspection; adding state to the backend would couple platforms | Keep capture in `AudioChannels`; leave `Audio` API and platform backends unchanged. |

### 3.8 If full core parity is demanded later

It would require: a generic channel record with kind/id/file/loop/gain/pan;
persisting SE and voice; restoring before `onLoad` with dedupe by channel id;
defining whether one-shots are replayed; and reconciling with framework replay.
The real-sample evidence argues against that expansion. The gap should
therefore be narrowed from "audio/channel state" to "BGM continuity" and
tracked separately.

---

## 4. Test plan using synthetic audio stubs and fixtures

### 4.1 Existing harness and fixtures to reuse

- Recording backend stub: `tests/runtime_regressions.cpp:32-49` defines an
  `Output : artc::Audio` that records backend keys/files/gain/pan and lets the
  test mark a voice stopped. `d09788e` extends it to record the
  loop flag as well; extend it further with play counts and stop/stop-all
  calls as needed. Pass it to
  `AudioChannels` and to `LuaEngine::Init` as the existing audio tests do
  (`tests/runtime_regressions.cpp:670-710`).
- Synthetic tones: `tests/data/tone_a.ogg` and `tests/data/tone_b.ogg` are
  generated 50 ms mono sine tones used for the `_a`/`_b` loop tests
  (`tests/data/README.md`; `tests/audio_stream_regressions.cpp:17-76`). No
  commercial audio is needed.
- Container tests: `tests/checkpoint_regressions.cpp` currently round-trips
  variables/flow/scopes/scene/backlog and checks v2 compatibility and
  version/CRC rejection (`:17-99`). Extend it for the audio section and the new
  version.
- Save/load integration pattern: `tests/runtime_regressions.cpp` uses a temp
  save directory, synthetic Lua scripts, `e:setEventHandler{onSave=...,onLoad=...}`,
  `SaveSnapshot`, and `LoadSnapshot` (`:222-301`; the backlog checkpoint
  pattern is at `:2395-2444`). Add audio capture/replay cases to this suite or a dedicated
  `audio_checkpoint_regressions` executable with the same one-subsystem-per-
  executable convention from `AGENT.md:123-144`.
- Existing BGM/SE/voice tag tests do not cover checkpoints; verify them after
  the change, especially `tests/runtime_regressions.cpp:351-376`,
  `tests/audio_stream_regressions.cpp`, `tests/audio_ownership_regressions.cpp`,
  and `tests/system_voice_regressions.cpp`.

### 4.2 Container and compatibility cases

1. **v4 round trip.** A `CheckpointV2` with BGM file/loop/gain/pan encodes as
   ARCV v4 and decodes to an equal record; magic, section order, and CRC are
   intact.
2. **Empty audio.** `has_bgm=false` round-trips; a save with no playback
   (or a silent host) produces no BGM.
3. **v2 and v3 legacy.** Hand-built or fixture v2 (four sections) and existing
   v3 (five sections, backlog) bytes decode with an empty audio record and
   unchanged variables/flow/scene/backlog. A future version is rejected.
4. **Malformed audio.** Truncated section, bad CRC, duplicate/trailing bytes,
   oversized file string, empty file with `has_bgm=true`, and out-of-range
   gain/pan are rejected before mutation; an existing valid slot is preserved.
5. **Old-binary direction not promised.** Document that builds predating v4
   reject v4 files; do not add a fallback that silently writes v3 without BGM.

The tests added in `d09788e` cover the v4 round trip, v2/v3 decode with
empty audio, invalid BGM record rejection, and a BGM save/load with an `onLoad`
that stops it. The cases below are the remaining coverage needed to treat the
feature as complete.

### 4.3 Logical capture cases (no Lua required)

Use a recording `Output` and `AudioChannels`:

1. `Play("bgm", "theme.ogg", true, 800, 0, 0)`; capture returns
   file=`theme.ogg`, loop=true, gain=800, pan=0; a gain/pan fade updates the
   captured target; restore via `Play` produces one BGM track at the saved
   values.
2. **Crossfade:** play BGM A, then `Play("bgm", "B", true, 600, 1000, 0, true)`;
   capture midway returns B only, never A; after `Update` retires A, still B.
3. **Stopping:** `Stop("bgm", 500, 0)` while the fade is pending; capture
   returns nothing. Immediate `Stop("bgm", 0, 0)` likewise.
4. **Backend ended:** mark the stub's voice as not playing without calling
   stop (or call `StopAll` on the backend); capture returns nothing, even if
   `current_` has not yet been pruned. This covers the `allsoundstop` path.
5. **A-B companion:** with `tone_a.ogg` and `tone_b.ogg`, play loop=true; the
   captured file remains `tone_a.ogg`; replay through a real `VorbisStream`
   again discovers the companion (the existing stream test covers the stream
   side).
6. **Missing backend / null `sounds_`:** no crash; no BGM record.

### 4.4 Save/load and onLoad ordering cases (Lua + recording stub)

Build these with synthetic scripts and no commercial fixtures:

The initial worktree test covers case 1 and case 5 (plain save/load and
`onLoad` stop). The following matrix adds the ordering, conflict, and legacy
coverage.

1. **BGM survives a plain load.** Save while `theme.ogg` is active (gain 800,
   pan -100, loop=1) with an `onSave` that serializes placeholder state. On a
   fresh engine, clear a different BGM, then `LoadSnapshot`. Assert exactly one
   active BGM, file `theme.ogg`, loop, gain 800, pan -100; the old BGM's
   backend key is stopped.
2. **Restore-before-onLoad.** Same save; `onLoad` calls
   `e:tag{"sfade", gain="300", time="0"}` (and optionally `span`). After load,
   assert the active BGM has gain 300/pan updated. This fails if the engine
   restores after `onLoad`, so it pins the ordering.
3. **Old-framework guard.** `onLoad` restores `scr.bgm.file` from variables and
   calls `splay` only if the current script table differs from the restored
   file (mirroring sample O's guard). Assert BGM remains one track at the saved
   values with no second play, and that saved `scr.bgm.file` is unchanged.
4. **Script replaces BGM.** `onLoad` calls `splay` with a different file;
   assert the final active BGM is the new file and the saved file no longer
   plays.
5. **Script stops BGM.** `onLoad` calls `sstop time=0` or `allsoundstop`;
   assert final BGM is absent. The snapshot must not be re-applied after.
6. **Looping SE/voice are not snapshotted.** Save with BGM plus loop SE and
   voice; snapshot contains only BGM. On load, `onLoad` replays loop SE and
   current voice from synthetic script variables; assert those tracks exist
   once each and BGM exists once. A save with only SE/voice produces no BGM
   record and does not start audio on load.
7. **v2/v3 save with onLoad replay.** A legacy checkpoint with no audio and an
   `onLoad` that starts BGM/SE/voice results in those script-started tracks;
   the loader must not stop them after the callback.
8. **Missing asset.** Save BGM `missing.ogg`; load with a stub that returns
   false for that file. `LoadSnapshot` returns true, state/log is restored,
   warning logged; no partial old channel remains.
9. **No handler.** A v4 save with BGM loads without `onLoad` and restores BGM
   (manual/native BOWS still requires `onLoad` as before).
10. **Save during all-sound stop / crossfade.** Save immediately after
    `allsoundstop` or during a BGM crossfade; capture excludes stopped/retiring
    tracks, matching cases 4.3.3/4.3.4.
11. **UI-ducked BGM.** Save while BGM target gain is 0 from a synthetic menu
    fade, then load with and without an `onLoad` `sfade` restoration; record
    actual behavior. If the no-`onLoad` case is silent in a real framework,
    adjust the captured gain policy in a follow-up rather than silently
    changing SE/voice scope.
12. **No audio backend.** `LuaEngine::Init` without `sounds_`; save/load a BGM
    script should leave the checkpoint valid and not crash.

### 4.5 Platform validation

- Run the full upstream `ctest` suite plus the new cases with the default
  audio-null host.
- Build/link Android, Apple, and OHOS audio configurations; run a synthetic
  BGM save/load with a real backend on available devices. The headless test
  stub is not evidence of device playback.
- On a real sample (anonymously, no asset committed), perform a save while BGM
  is confirmed playing, return to title (or stop BGM), then load and verify BGM
  resumes once with sensible gain/pan and that `onLoad` replay did not produce
  a second BGM. Compare the log against the existing QLOAD run, which did not
  cover an active BGM at save time.
- Keep all fixtures synthetic; do not add sample audio or scripts to the
  repository.

---

## 5. Decision: implement now, narrowly; defer the rest

**Implement now:** the optional BGM record in ARCV v4, restored before
`onLoad`, with capture from `AudioChannels` and a recording-stub test suite.

**Defer:** SE snapshots, voice snapshots, one-shot persistence, wait/finish
handler persistence, and any full mirror of core's `AudioSnapshot`.

**Status:** the BGM-only scope was implemented in `d09788e`; the deferrals
above remain in force.

Reasons, with evidence:

1. **BGM is a real, unowned gap.** Compat stops all audio at
   `src/script/lua_engine.cpp:2569-2570` and restores none. Sample O's BGM
   replay is guard-skipped after `scr` is restored
   (`system/media/bgm.lua:31-54` with `system/media/sound.lua:26-34`), and
   samples N1/N2 contain no load-path BGM replay; they rely on continuity.
   The recorded QLOAD run's save had BGM already stopped, so it does not
   contradict this
   (`docs/verification-20270102.md:185-190,225-228`).
2. **SE/voice are script-owned, not engine-owned.** O replays loop SE and
   current voice (`system/adv/fileio.lua:153-166`,
   `system/media/se.lua:106-116`); N2 does the same with
   `sesys_resume`/`sesys_voreplay` (`system/adv/fileio.lua:160-176`); N1
   clears SE/voice during load (`system/media/se.lua:19-37` and its commented
   `restoreText`, `system/adv/fileio.lua:169-204`). A core-style SE/voice
   snapshot would conflict with all three.
3. **The full core design is a poor fit where scripts are authoritative.**
   Core records every active SE/voice from its logical state and replays them
   after `onLoad` (`art3m1s-core:src/runtime/save_io.rs:290-313`,
   `art3m1s-core:src/save/legacy_audio.rs:17-83`). Compat's newer frameworks
   intentionally stop SE and drop voice on load; mirroring core would revive
   them. A BGM-only scope avoids that.
4. **BGM-only is small and general.** It needs one new field in
   `AudioChannels::Voice`, one capture method, one optional container section,
   and a single `Play` before `onLoad`; no backend change, no title-specific
   logic, no script-table knowledge. The container already has a versioned
   section mechanism (`src/save/checkpoint.cpp:333-355`); v4 adds one section.
5. **Do not expand the scope inside this batch.** v3 was already committed for
   backlog; audio should be v4 with a single writer. SE/voice/wait/handler
   persistence needs separate evidence and tests. If implementation capacity is
   not available in this round, defer the BGM record too; do not ship a
   partial full-channel snapshot, and do not relabel the existing SE/voice
   behavior as an engine bug.

### Follow-up tracking

- Narrow the open item "audio/channel state in checkpoints" to **BGM continuity
  across ARCV load**.
- Acceptance: BGM save/load with an active BGM, restore-before-`onLoad`
  ordering, old v2/v3 compatibility, and no duplicate BGM when `onLoad` replays
  (Section 4.4 cases 1-5, 8-10).
- Keep "SE/voice replay remains onLoad-owned" documented; revisit only if a
  real framework is observed failing to resume one of those channels and no
  script path can be used.
