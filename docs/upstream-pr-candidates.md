# Upstream PR candidates

These are separated from X55-only deployment/evidence and from any
single-title configuration. Proposed order follows dependencies.

1. **fix(script): unify boot/estag queue semantics** — `5f5fae2` (AsbRunner
   queued-call barrier/drain) + the `BootFramework` portion of `8da024b`.
   Files: `src/script/asb_parser.*`, `src/core/engine_context.*`.
   Why general: the original interpreter drains Lua `e:tag`/`e:enqueueTag`
   at command boundaries; without this, frameworks that enqueue system
   scripts/estag chains from `system_initlua` deadlock or run initialization
   out of order. Tests: engine/script regressions.
2. **fix(lua): native e:convertEncoding + persistent-bank defaults** —
   `5f5fae2`. Files: `src/script/lua_engine.*`, `tests/engine_context_regressions.cpp`.
   Adds UTF-8↔CP932 raw-byte conversion and restores native unknown-variable
   defaults (`g.*/st.*/f.*` → `"0"`, scratch banks → `""`) and managed `s.*`
   keys. No sample-specific logic.
3. **fix(script): alreadyread macro identity and sticky unread page state** —
   `5f5fae2`. Files: `src/script/asb_parser.*`,
   `src/script/lua_tags_text.cpp`, `tests/alreadyread_regressions.cpp`.
   Macro prints are attributed to the caller line; any unread print on a
   page keeps skip stopped.
4. **fix(script): autoskip_disable and cursor-sync hover retry** — `5f5fae2`.
   Files: `src/script/lua_tags_input.cpp`, `src/script/lua_tag_dispatch.cpp`,
   `src/script/lua_engine.cpp`, `tests/runtime_regressions.cpp`.
   Script-level cancel of auto/command skip; cached hover retries a refused
   over handler so cursor-sync buttons activate.
5. **feat(pack): portable ordered overlay + origin API + Unicode paths** —
   `8da024b`. Files: `src/pack/portable_layout.*`, `src/pack/pack_manager.*`,
   `src/pack/pf8_reader.cpp`, `src/util/save_storage.cpp`,
   `src/core/engine_context.*`, `tests/portable_regressions.cpp`.
   Host-selectable `Game → common → platform → device` overlay, provenance,
   read-only Game/Save separation, UTF-8/wide Windows I/O, multi-instance
   isolation. Keep launcher platform/device policy outside the engine.
6. **fix(core): stage geometry follows host OS section** — part of `8da024b`.
   `src/core/engine_context.cpp` + engine regression. Restores
   `[WINDOWS]` design resolution for desktop packs.
7. **docs: portable runtime and Mac host contract** — `8948ad3`,
   `docs/portable-runtime.md`, `docs/mac-portable-integration.md`.
   Interface documentation; no Mac GUI code.
8. **feat(host): optional SDL/GLES drive harness** — `462bf67` is useful for
   X55 but contains fork-specific host integration and the X55 FPS SHM writer;
   propose only after separating generic SDL/GLES host support from
   X55-specific `x55_fps_shm.hpp`/launcher conventions.
9. **feat(host): drive harness key injection** — `8bc06a4`.
   `src/cli/artc.cpp`, `src/cli/host_drive.cpp`. Adds
   `--key/--keydown/--keyup` and `KEY[@frame]` through the normal
   `InputState`/`setonpush`/`keyconfig` path; no device or title constants.
10. **fix(script): resolve indirect calllua/call/jump targets** — `38a0ada`.
    `src/script/asb_parser.cpp`, `src/script/iet_interpreter.cpp` and
    `asb_runner_regressions`/`iet_regressions`. Handles
    `function="$t.lua"` and variable `file`/`label` in both execution paths;
    needed by shared dialog/return stubs.
11. **feat(script): native backlog/message-tag history** — part of `d9fa40e`
    (recommend splitting the history part into its own PR). `lua_engine.*`,
    `lua_tags_text.cpp`, `lua_tags_var.cpp`, `tests/runtime_regressions.cpp`.
    `writebacklog`/`backlog` settings, page capture on `rp`, and
    `get_backlog_size`/`get_backlog_tags`/`get_message_tags` pseudo-arrays.
    Native backlog is not yet persisted in checkpoints.
12. **feat(script): full keyconfig roles, hide/avoid and transition policy** —
    `d9fa40e` + `d397170` (recommend a separate PR from item 11).
    `lua_engine.*`, `lua_tags_input.cpp`, `lua_tags_layer.cpp`,
    `lua_tags_nav.cpp`, `compositor.*`, `tests/runtime_regressions.cpp`,
    `tests/alreadyread_regressions.cpp`. Full role dispatch, explicit-empty
    disable, default Windows keymap, hide/avoid state, `[trans]`
    `type`/`input`, link-choice skip protection, and pre-callback keymap
    snapshot. Wheel/gamepad host plumbing remains separate.
13. **fix(render): legacy FX HLSL → ESSL normalizer and diagnostics** —
    `b47d75f` + `554658a`. `src/render/hlsl_glsl.*`,
    `src/render/layer_shader.*`, `tests/hlsl_glsl_regressions.cpp`, and the
    synthetic legacy fixture in `tests/compositor_regressions.cpp`. Handles
    the 31-shader legacy D3D9 FX family (texture/sampler_state, globals to
    uniforms, out COLOR0, helpers, technique/vs removal, ESSL prelude,
    integer-literal promotion), keeps register-style support, rejects DX11
    with a clear diagnostic, and logs the shader id on failure. No compiler
    dependency added; no game shader included.
14. **fix(pack): reject truncated PF8 record tables** — `565f76d`.
    `src/pack/pf8_reader.cpp`, `tests/pf8_regressions.cpp`. A table that ends
    before all declared records no longer opens as a partial index; an
    impossible record count is rejected before reserving. Keeps the existing
    first-record-wins lookup and stale-high-priority-volume read semantics.
15. **feat(script): persist native backlog history** — `2e8393f` (backlog part).
    `src/save/checkpoint.*`, `src/script/lua_engine.*`,
    `tests/checkpoint_regressions.cpp`, `tests/runtime_regressions.cpp`.
    ARCV v3 backlog section plus v2 decode compatibility and ordering tests.
    For upstream, split from the auto/voice part of `2e8393f`.
16. **fix(script): auto physical-click and voice-channel parity** —
    `2e8393f` (auto/voice part). `src/script/lua_engine.*`,
    `src/script/lua_tags_audio.cpp`, `src/script/lua_tag_dispatch.cpp`.
    Dummy Decide no longer cancels auto; empty `syncse` waits on tracked
    voice channels; `voice`/`vstop`/`vfade`/`vpan` and fade-in/out aliases.
17. **feat(script): import native BOWG read nodes** — `b81deb3`.
    `src/save/read_history.*`, `src/script/lua_engine.cpp` (LoadSystemData),
    `tests/alreadyread_regressions.cpp`, `tests/runtime_regressions.cpp`.
    Conservative compiled-`.asb` resolver; text `.iet` sets skipped until a
    native-node-compatible parser maps structural nodes.
18. **feat(render): D3D11 HLSL normalized for ESSL** — `0b3d479`.
    `src/render/hlsl_glsl.*`, `tests/hlsl_glsl_regressions.cpp`. Common
    struct/`TEXCOORD` entries, `cbuffer`, `Texture2D`/`SamplerState`/
    `Sample`, helpers, integer-literal promotion; unsupported reflection and
    storage shapes rejected with diagnostics.
19. **feat(render): lyc mask and lyedit pixel operations** — `0e6a232`.
    `src/render/compositor.*`, `src/script/lua_tags_layer.cpp`,
    `tests/layer_image_ops_regressions.cpp`,
    `tests/compositor_regressions.cpp`. Includes ARCV replay and GL-free
    headless pixel tests.
20. **feat(audio): persist logical BGM continuity** — `d09788e`.
    `src/audio/audio_channels.*`, `src/save/checkpoint.*`,
    `src/script/lua_engine.*`, `tests/checkpoint_regressions.cpp`,
    `tests/runtime_regressions.cpp`. ARCV v4 optional BGM record restored
    before `onLoad`; SE/voice remain script/backend-owned.

Do **not** upstream: X55 test root layouts, device evidence/logs, local
launcher/entry changes, or single-title diagnostics. `art3m1s-core` is
MPL-2.0 and was used as a behavioral reference only; none of its code or
comments were copied.
