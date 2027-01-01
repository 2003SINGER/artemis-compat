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

Do **not** upstream: X55 test root layouts, device evidence/logs, local
launcher/entry changes, or single-title diagnostics. `art3m1s-core` is
MPL-2.0 and was used as a behavioral reference only; none of its code or
comments were copied.
