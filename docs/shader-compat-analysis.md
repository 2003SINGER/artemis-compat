# Shader compatibility analysis — PC HLSL layer effects on GLES

**Scope:** read-only analysis of the PC HLSL layer-shader path for P1. No source,
build state, device, or git state was changed; only this report was added.

**Worktree:** `feat/portable-runtime`, HEAD `0937f28` (other worktree edits were
present and were not touched).

**Sample evidence:** the ART-01-labelled PC run loads `system/shader/pc/*.hlsl`
and hits the compile errors recorded in `docs/verification-20270102.md:110-114`.
For this analysis I extracted only technical shader files from the local pack
into a temporary directory: 31 legacy PC HLSL files, their 31 `pc/dx11` HLSL
counterparts, and their 31 `mb` GLSL counterparts. Nothing from the pack was
added to the repository. The `mb` files are useful as a semantic/target-ABI
oracle only; they are not proposed as a runtime fallback (some are themselves
invalid GLSL, e.g. `mb/dimover.glsl` emits `uniform float userFunc(...)`).

Line references are for the worktree state at analysis time; function names are
stable against small edits.

## 1. Prioritized actions

| # | Priority | Action | Outcome |
| --- | --- | --- | --- |
| 1 | **P0** | Replace the regex-only HLSL path with a brace-aware normalizer for the legacy D3D9 FX shape used by all 31 PC shaders (globals, `texture`/`sampler_state`, `void ps(... out float4 result : COLOR0)`, `void vs`, `technique`). | Removes the actual `found 'texture'` error and the follow-on syntax/entry errors. |
| 2 | **P0** | Emit the engine's GLES prelude (`precision`, `varying resultCoord0/1`) and keep the existing post-opacity/premultiply wrapper; validate that no HLSL token or unsupported construct remains before calling the GL compiler. | Output is valid ESSL 1.00; malformed/unsupported shaders fail with a clear reason instead of a driver error at line 2. |
| 3 | **P0** | Add unit tests for the legacy-FX shapes (including masks, arrays, `const`, helper `return`) **and** a real GLES compile/execute test in `compositor_regressions` using a synthetic legacy-FX fixture. | Existing tests only check strings and mobile GLSL; they cannot catch this regression. |
| 4 | **P1** | Handle the `pc/dx11` shape (or reject it explicitly with a diagnostic). It is a distinct D3D11 HLSL dialect; the current regex path mangles it. | Prevents a second failure wave when the x64/NIS shader path selects `pc/dx11`. |
| 5 | **P1** | Verify/fix effect semantics around custom shaders: `colormultiply`/`negative`/`grayscale` are bypassed by a custom shader; `textureMask` is neutral and masks are applied by the coverage pass; `textureUser` only resolves layer IDs. | Avoids silent tint/filter/mask regressions once the 21 shaders compile. |
| 6 | **P1** | Fix `[trans]` type/input handling; implement `lyc mask=` and `[lyedit]` pixel edits (or keep explicit gaps); add shader id to compile diagnostics. | Closes the remaining P1 layer-effect semantic gaps listed in `docs/art3m1s-core-diff.md:243-256`. |
| 7 | **P2** | Cache shader reflection instead of calling `glGetActiveUniform` every layer pass; consider standard resolution/time/frame uniforms and a backend-neutral draw description. | Device performance and future effect coverage; not required to close the 21 errors. |

No third-party shader toolchain is proposed. The MPL-2.0 `art3m1s-core` was read
for behavior only; no code was copied, and no new dependency or notice is
required for the native fix. See §6 for the toolchain/license note.

## 2. Exact root cause of the GLES failures

### 2.1 What the failing shaders actually are

All 31 `system/shader/pc/*.hlsl` files are the same legacy D3D9 FX-style shape:

| Construct | Files (of 31) | Example |
| --- | ---: | --- |
| `texture <name>;` global | 31 | `texture textureBack;` |
| `sampler <name> = sampler_state { ... };` | 31 | `sampler samplerFore = sampler_state { texture = <textureFore>; ... };` |
| `void vs(...)` vertex wrapper | 31 | kept only as dead source; the engine supplies its own vertex shader |
| `void ps(float2 texCoord0 : TEXCOORD0, float2 texCoord1 : TEXCOORD1, out float4 result : COLOR0)` | 31 | body ends in `result = fore;` |
| `technique technique0 { pass p0 { ... compile vs_2_0 ... } }` | 31 | contains only shader-framework plumbing |
| top-level `float`/`float3`/array globals | 31 | `float alpha; float3 colorMultiply; float red; float weights[8];` |
| `tex2D`, `lerp`, `frac`, `smoothstep`, `step`, `distance`, `dot`, `radians`, `sin`, `if` | 31 | portable arithmetic; no loops in this corpus |
| helper function with `return` | 1 (`dimover`) | `float userFunc(float ax, float bx) { return ax + bx; }` |
| `#include`, `#version`, `#define` in source | 0 | none |

The 21 shaders in the reported error list (`raster`, `trapezoid_*`, `sepia*`,
`blur_k*`, `nega`, `noise`, `radial`, `mosaic`, `mul`, `cmul`, `rgb`, `gray`,
`add`, `cadd`, `reset`) are the subset loaded by that run; the other 10
(`blur_h`, `blur_v`, `compbr*`, `compdk*`, `dim*`, `screen`) have the same shape
and fail the same way.

### 2.2 Pipeline and first failing token

The path is:

`TagLyShader` -> `Compositor::LoadShader` (`src/render/compositor.cpp:43-52`) ->
`LayerShaders::Load` (`src/render/layer_shader.cpp:122-126`) ->
`Compile` (`:93-120`) -> `LooksLikeHlsl` / `TranslateHlslToGlsl`
(`:95`, `src/render/hlsl_glsl.cpp:58-119`) -> `glCompileShader`.

`LooksLikeHlsl` returns **true** for these files because the body contains
`tex2D` (`hlsl_glsl.cpp:58-63`), so translation does run. The first error is at
the first global declaration, which the current translator leaves untouched:

```
texture textureBack;
```

`texture` is an HLSL resource type, not a GLSL type. The GLES compiler therefore
reports `Typename expected, found 'texture'` (the reported `0:1/0:2` is
consistent with the first global declaration at translated line 2). Everything
after that is also invalid; the driver simply stops at the first parse error.

The current pass only handles the other, older dialect:

```
sampler2D name : register(s0);
float4 ps(float2 uv : TEXCOORD0) : COLOR0 { ... return expr; }
```

It never sees a `register(...)` in these 31 files, so its sampler conversion at
`hlsl_glsl.cpp:68-73` does nothing. Its entry regex at `hlsl_glsl.cpp:78-86`
requires `float4`/`half4` before `ps`, but the files use `void ps`; the fallback
at `:84-86` only renames `ps(` to `main(`.

### 2.3 Defect map (all 31 files)

| Input | Current behavior | Output today | Required |
| --- | --- | --- | --- |
| `texture textureBack;` | no rule | left as-is | remove; emit `uniform sampler2D textureBack;` only for textures actually used, or emit for all declared ABI textures |
| `sampler samplerFore = sampler_state { texture = <textureFore>; ... };` | only `samplerFore`/`samplerBack` are word-replaced (`hlsl_glsl.cpp:90-91`) | `sampler textureFore = sampler_state { ... };`; `samplerMask`/`samplerUser` unchanged | parse the `texture = <...>` association; drop the sampler declaration; map `tex2D(samplerX, ...)` to `texture2D(textureX, ...)` |
| top-level `float alpha; float3 colorMultiply; float red; float weights[8];` | types converted, no storage qualifier | plain GLSL globals (initialized to zero or undefined; not active uniforms) | `uniform float alpha; uniform vec3 colorMultiply; uniform float red; uniform float weights[8];` |
| `const float3 graydata = ...;` | type converted | `const vec3 graydata = ...;` (correct) | keep `const`, never make it `uniform` |
| `void vs(...) { ... }` | no rule | invalid HLSL wrapper left in GLSL | strip the function (balanced braces) |
| `void ps(..., out float4 result : COLOR0) { ... result = fore; }` | `void ps` does not match the ps regex; fallback renames only `ps(` | `void main(vec2 texCoord0 : TEXCOORD0, ..., out vec4 result : COLOR0)` | `void main()`; bind `texCoord0/1` to `resultCoord0/1`; declare `vec4 result;` and append `gl_FragColor = result;` |
| `technique technique0 { pass p0 { ... } }` | no rule | invalid GLSL | strip the whole block |
| none | `Compile` inserts only `#define main artc_game_main` and the opacity/premultiply suffix (`layer_shader.cpp:96-104`) | no `precision`, no `varying resultCoord0/1` declarations | prepend the GLES prelude (see §3.3) |
| `return` in any function | global word replacement `hlsl_glsl.cpp:116-117` | rewrite to `gl_FragColor =`; this would corrupt `userFunc`'s `return ax + bx;` | rewrite `return` only inside the entry function (or only for return-style entries) |
| `samplerMask` / `samplerUser` uses | not word-replaced at all | `texture2D(samplerMask, ...)` / `texture2D(samplerUser, ...)` are undeclared identifiers | map all four aliases (`Fore`, `Back`, `Mask`, `User`) to their texture declarations |

I verified the current translator on all 31 extracted files: every one emits a
`texture ...;` declaration, a `sampler_state`, a `technique`, a `void vs`, and a
`void main(vec2 ...)` with parameters. So the error reported on `raster` is not
isolated to that file.

### 2.4 Why the engine still renders when the shader fails

`Load` returns `false` when `Compile` fails (`layer_shader.cpp:122-126`) and the
program is not installed. In `End`, a missing/failed custom program leaves
`p = builtin_` (`:180-188`). The layer is therefore still drawn, but with only
the built-in negative/grayscale/colormultiply path (`:48-60`, `:253-256`);
`raster` distortion, sepia, blur, mosaic, radial, trapezoid, noise, and the
user-texture add/mul/screen shaders are silently skipped. That matches the
observed “renders but effects are missing” behavior.

The compile log also lacks the shader id: `layer shader compile: <driver log>`
(`layer_shader.cpp:109-110`), so 21 failures all look alike. `LoadShader` logs
`lyshader: <id> failed <file>` afterward (`compositor.cpp:48-49`), but the driver
error itself cannot be tied to an id or source line.

### 2.5 Detection, version, registers, includes, prelude

- **Language/syntax detection:** `LooksLikeHlsl` is true here via `tex2D`, so
  detection is not the immediate cause. It is still incomplete for this family:
  it does not detect `texture` globals, `sampler_state`, `void ps`, or
  `technique`, and a legacy shader whose body used no `tex2D` would be passed to
  GLSL unmodified. It also does not classify the dialect (legacy FX vs DX11 vs
  mobile GLSL), which is why one translator is asked to handle all of them.
- **`texture` type:** the first hard error. Neither GLES 1.00 nor GLES 3.00 has
  an HLSL `texture` type; the fix is to parse the declaration and emit
  `uniform sampler2D`, not to macro-replace the word.
- **Uniforms:** top-level HLSL globals are external parameter declarations. They
  must become `uniform` declarations; the engine’s generic binding already
  discovers active uniforms by name (`layer_shader.cpp:194-252`) and accepts
  `shaderconstant` values by attribute name. Without this, the shader would
  compile to zero/unbound parameters even after syntax repair.
- **Registers:** these 31 files use `sampler_state`, not `register(...)`. The
  existing register rule is for another dialect and would produce invalid
  `uniform Texture2D` / `uniform SamplerState` for the 31 `pc/dx11` files. The
  engine’s sampler ABI is name-based (`textureFore/Back/Mask/User`), so register
  numbers are not semantically needed here.
- **Includes:** none in the corpus. No `#include` implementation is needed for
  this fix; unknown includes should be rejected explicitly.
- **Version/prelude:** none of the legacy files has `#version`; they are
  compiled under the engine’s default GLES2/ESSL 1.00 context. On GLES,
  `ShaderSourceForBackend` is the identity function (`shader_compat.h:65-71`);
  its desktop-only adaptation (`:11-61`) does not run on X55. A translated
  shader needs its own `precision` statement and `varying` declarations. The
  engine’s own shaders include `precision highp float;` and
  `varying vec2 resultCoord1;` (`layer_shader.cpp:38-47`, `:48-60`); a
  translated HLSL shader currently gets neither.

## 3. Minimal general engine-native fix design

The fix should remain a small, self-contained C++ translator in
`src/render/hlsl_glsl.*`; do not add a shader compiler dependency for P1. The
target is the same ABI the pack’s mobile GLSL uses:

```glsl
precision highp float;          // guarded on old fragment hardware
varying vec2 resultCoord0;
varying vec2 resultCoord1;
uniform sampler2D textureFore;
uniform sampler2D textureMask;
uniform float alpha;
uniform vec3 colorMultiply;
uniform float angle;            // etc., from top-level HLSL globals
void main() {
    vec2 texCoord0 = resultCoord0;
    vec2 texCoord1 = resultCoord1;
    vec4 result = vec4(0.0);
    // translated ps body
    gl_FragColor = result;
}
```

The existing wrapper then still applies layer opacity once and premultiplies
for the group blend (`layer_shader.cpp:103`). That is equivalent to the
reference path, which feeds opacity into the shader’s `alpha` uniform; do not
also set `alpha` to the layer opacity or the alpha is applied twice.

### 3.1 Prefer a parser/normalizer with an explicit failure result

The current string-returning API cannot report “unsupported construct”; that is
the main reason a malformed shader reaches the driver. Recommended shape:

```cpp
enum class HlslKind { None, LegacyFx, Dx11 };
bool TranslateHlslToGlsl(const std::string& source, std::string& out,
                         std::string& error);
```

or keep the existing function and add a `bool`/error overload. The normalizer
should:

1. Classify the source: legacy FX (`sampler_state`, `technique`, `void ps`),
   DX11 (`Texture2D`, `SamplerState`, `cbuffer`, `.Sample(`, `SV_TARGET`), or
   non-HLSL.
2. Strip comments while preserving newlines/byte offsets so error line numbers
   can be reported. Do not run identifier replacement over comments or strings.
3. Parse top-level declarations with brace-depth tracking, not whole-source
   regexes:
   - Legacy globals before `void vs`/`void ps`:
     `texture X;` -> record; `sampler S = sampler_state { texture = <X>; ... };`
     -> record `S -> X` and discard; `const ...;` -> translate and keep;
     `float`/`float2`/`float3`/`float4` (including `[N]`) -> emit `uniform`.
   - Strip `void vs(...) {...}` and `technique ... { ... }` with balanced braces.
   - Extract the `ps` body. For `void ps(params)`, identify each parameter’s
     semantic (`TEXCOORD0`, `TEXCOORD1`, `COLOR0`), bind the UV parameters to
     `resultCoord0`/`resultCoord1` (the engine vertex shader sets both to the
     quad UV, so binding the sole UV parameter to `resultCoord1` is compatible
     with the existing return-style test), declare the `out float4` as a local
     `vec4 result`, and append `gl_FragColor = result;`.
   - Keep helper functions and their own `return` statements. Only rewrite
     `return` inside the entry function.
   - Translate HLSL type/intrinsic names in the extracted body only
     (`float4` -> `vec4`, `tex2D` -> `texture2D`, `lerp` -> `mix`, `frac` ->
     `fract`, `saturate` -> `clamp(..., 0.0, 1.0)`, etc.). A token-aware
     replacement is sufficient for this subset (no strings/templates are used).
4. Map sampler aliases to texture declarations: `samplerFore` -> `textureFore`,
   `samplerBack` -> `textureBack`, `samplerMask` -> `textureMask`,
   `samplerUser` -> `textureUser`, and any `samplerX = sampler_state { texture =
   <Y>; }` to `textureY`. Emit `uniform sampler2D` for each referenced texture
   name that is not already declared.
5. Emit the prelude and keep the engine wrapper. For desktop GL builds,
   `ShaderSourceForBackend` already strips `precision` and translates
   `#version 100` to 120 (`shader_compat.h:17-60`), so the same translated
   source can be used on both backends.
6. Run a post-condition check before returning success. Reject (with a line and
   reason) if the output still contains `texture ` as a type, `sampler_state`,
   `technique`, `register(`, `: TEXCOORD`, `: COLOR0`, `void vs(`, `out ` in a
   function parameter, or any unconverted HLSL type. This turns “unknown HLSL”
   into a controlled diagnostic instead of a driver parse error.

### 3.2 DX11 variant (`pc/dx11`)

The 31 `pc/dx11/*.hlsl` files are D3D11 HLSL, not legacy FX: `cbuffer` blocks,
`SamplerState ... : register(s0)`, `Texture2D ... : register(tN)`,
`texture.Sample(sampler, uv)`, a `struct` vertex result, and
`float4 main(...) : SV_TARGET` with `return`. The current pass turns
`SamplerState`/`Texture2D` into invalid `uniform SamplerState`/`uniform
Texture2D` and still fails the wrapper’s no-argument `artc_game_main()` call.

Either extend the same normalizer (flatten `cbuffer` members to uniforms;
`Texture2D` -> `uniform sampler2D`; drop `SamplerState`; rewrite
`texture.Sample(sampler, uv)` -> `texture2D(texture, uv)`; map the known
`SVertexShaderResult.texCoord0/1` fields to `resultCoord0/1`; rewrite
`main`’s `return expr;` to `gl_FragColor = expr;`) or reject this shape with a
clear “DX11 HLSL not yet supported” error. Do not let it reach the compiler
half-converted. The path is selected when the game uses the x64/NIS shader
directory, so it is a P1 follow-up even though the reported run used `pc/`.

### 3.3 Prelude and wrapper details

- `precision highp float;` is required for ESSL 1.00 fragment shaders (the
  fragment language has no default float precision). Prefer the standard
  `#ifdef GL_FRAGMENT_PRECISION_HIGH` fallback to `mediump` for old hardware.
- Declare both `varying vec2 resultCoord0;` and `varying vec2 resultCoord1;`
  because the engine vertex shader declares both (`layer_shader.cpp:28-37`) and
  the normalizer may bind either.
- Keep `#define main artc_game_main` in `Compile` after any `#version` line; the
  generated `void main()` must take no arguments so the appended
  `artc_game_main()` call matches.
- The wrapper’s `gl_FragColor.a *= artc_opacity; gl_FragColor.rgb *=
  gl_FragColor.a;` (`layer_shader.cpp:103`) expects straight-alpha shader
  output. The legacy shaders (`result = fore`) and the mobile GLSL oracle both
  output straight alpha, so this stays correct.
- A hand-normalized `raster`-equivalent fragment with this prelude, wrapper,
  uniforms, and `texture2D` compiled and linked on Mesa GLES 3.2 (ESSL 1.00
  source) in an out-of-tree probe. X55 Mali still needs the real-device rerun.

### 3.4 Uniform binding changes needed in `LayerShaders::End`

Most of the runtime binding already exists and should be kept:

- `glGetActiveUniform` discovery and generic float/vec/int/bool/matrix/array
  upload (`layer_shader.cpp:194-252`) will bind the new uniforms by name.
  Uniform arrays are handled by `length` and `Numbers()` (comma/space list,
  finite check, 256-value cap, zero-fill missing-array elements).
- `alpha` is intentionally skipped from generic binding and forced to `1`
  (`:225`, `:253`); opacity is applied once by the wrapper. `colorMultiply` is
  also skipped and set from the `colormultiply` attribute (`:225`, `:254-255`).
- `textureFore`/`textureBack` are bound to the group surfaces; other samplers
  look up `effect.parameters[<uniform name>]` and resolve that value against
  layer-id textures (`:200-223`). `shadertexture="textureUser"`, `textureUser=
  <layer id>` therefore works for the current corpus (and is covered by
  `tests/compositor_regressions.cpp:943-950`).

What to verify/fix after translation:

- **`textureMask`:** the engine does not bind the layer mask to this sampler; it
  binds white unless a parameter named `textureMask` exists. In the 30/31
  mobile GLSL variants the shader’s internal `mask_a` is already neutralized to
  `1.0`, and the engine’s coverage pass applies the mask after the shader
  (`layer_shader.cpp:257-274`). For the PC shaders, leaving `textureMask` white
  reproduces that behavior (`mask_a = 1`). Keep this invariant: do not also bind
  the coverage mask to `textureMask` or the mask is applied twice. If a future
  shader uses the mask for non-alpha (e.g. mask-transition) semantics, bind the
  mask and skip/replace the coverage alpha pass instead.
- **`colorMultiply`:** all 31 PC, DX11, and mobile shaders declare it but none
  reads it. With a custom shader selected, the built-in shader is bypassed, so
  the `colormultiply` attribute has no visible effect unless the selected shader
  uses the uniform or the wrapper post-multiplies. Verify native ordering before
  adding a post-multiply; a blind post-multiply would double-apply for shaders
  that do read the uniform.
- **`negative`/`grayscale`:** likewise implemented only by the built-in shader
  (`:48-60`, `:253-256`); a custom shader overrides them. The corpus provides
  dedicated `nega`/`gray` shaders and `shader.lua` uses either the shader or the
  built-in attributes, so verify they are never combined rather than changing
  the wrapper blindly.
- **`textureUser` direct paths:** only currently loaded layer IDs resolve.
  A `shadertexture` value naming a pack file directly resolves to white. The
  reference resolves both layer references and direct files. The sample passes
  a layer id and works; add a file fallback if another title needs it.
- **`shaderconstant`/`shadertexture` attributes:** `LayerEffect::Set`
  (`layer_shader.cpp:14-25`) stores every attribute in `parameters`; the
  `shaderconstant`/`shadertexture` strings themselves are inert, and binding
  works by active uniform name. No change is required for P1, but validation of
  declared names would match the reference and catch typos earlier.
- **Unused uniforms:** the PC corpus declares `colorMultiply`,
  `maskTransitionVague`, `maskTransitionStep` in every file but uses none of
  them outside comments. The compiler removes inactive uniforms; the engine’s
  loop only sees active ones. That is fine.
- **Reflection cost:** `glGetActiveUniform` runs for every effect layer in
  `End`. It is correct but wasteful; cache per program after link. P2.

## 4. Tests to add

### 4.1 Pure translator tests (`tests/hlsl_glsl_regressions.cpp`)

The existing test only covers `sampler2D ... : register(s0)` + `float4 ps` +
`return` and checks substrings (`:18-47`); it does not compile GLSL and does not
cover any of the 31 legacy files. Add synthetic fixtures (derived from the
*structure* of the corpus, not copied from a commercial pack):

1. **Legacy FX shape:** `texture textureFore; texture textureMask; sampler
   samplerFore = sampler_state { texture = <textureFore>; ... };` plus a
   `void vs(...)`, `void ps(..., out float4 result : COLOR0)`, globals, and a
   `technique`. Assert:
   - contains `precision`, `varying vec2 resultCoord0;`,
     `varying vec2 resultCoord1;`, `uniform sampler2D textureFore;`,
     `uniform float alpha;`, `uniform vec3 colorMultiply;`, `void main()`;
   - contains no `texture ` type declaration, `sampler_state`, `sampler `,
     `technique`, `void vs(`, `: TEXCOORD`, `: COLOR0`, `out `, or `register(`;
   - the body ends with `gl_FragColor = result;` and `texCoord1` is bound to
     `resultCoord1`.
2. **All sampler aliases:** a body sampling `samplerFore`, `samplerBack`,
   `samplerMask`, and `samplerUser` must emit `texture2D(textureFore/Back/Mask/
   User, ...)` and no stale `sampler*` identifier.
3. **Helper function and `return`:** include `float userFunc(float ax, float bx)
   { return ax + bx; }` and assert the helper retains its `return` while the
   entry’s `out` result is copied to `gl_FragColor`. This catches the current
   global `return` rewrite.
4. **Array and `const`:** `float weights[8]; const float3 graydata =
   float3(...);` -> `uniform float weights[8];` and `const vec3 graydata = ...;`
   (not `uniform`).
5. **Return-style entry compatibility:** keep the existing test, but also
   assert the prelude/varying declarations exist so the output is self-contained
   GLSL.
6. **DX11 shape:** once implemented, assert `cbuffer` fields become uniforms,
   `Texture2D`/`SamplerState` are gone, `.Sample` becomes `texture2D`, and
   `main` becomes a no-argument entry. If the decision is to defer DX11, assert
   the translator returns a clear error for this shape instead of emitting
   half-translated GLSL.
7. **Negative/unsupported cases:** unknown global type, `#include`, unbalanced
   braces, sampler with no texture association, or a shader with no recognized
   entry must return a descriptive error and must not be passed to GL.
8. **Idempotence/classification:** translated output must not be classified as
   HLSL again (accounting for comments). This prevents a second pass from
   mangling emitted GLSL.

### 4.2 Real GLES compile/execute tests (`tests/compositor_regressions.cpp`)

This suite runs with a real EGL/GLES2 context when `ARTC_TEST_GLES=ON`
(`tests/CMakeLists.txt:193-213`) and already compiles/executes a custom GLSL
shader (`:121-143`, `:943-950`). Add a synthetic legacy-FX fixture and call
`LayerShaders::Load` / `lyshader`:

- Assert `Load` succeeds and `End` renders expected pixels (e.g. a sepia-like
  or channel-mix shader) rather than falling back to the built-in shader.
- Drive `shaderconstant` values through `lyprop` and verify `red`, `green`,
  `blue`, `param`, and a `weights[N]` array reach the translated uniforms.
- Verify a `samplerUser`/`textureUser` fixture resolves both a visible and an
  invisible layer id, matching the existing `textureUser` test.
- Verify a layer with `intermediate_render_mask` plus a custom shader applies
  the mask once (shader `textureMask` neutral + coverage) and not twice.
- Verify layer opacity is applied once with the `alpha`/wrapper arrangement.
- Optionally, a DX11 fixture if the translator supports it; otherwise assert
  that load fails before GL compile and logs a clear reason.

These fixtures must be synthetic; do not commit extracted game shader files.

### 4.3 Backend adaptation tests

Extend `tests/shader_backend_regressions.cpp` to check that desktop builds strip
the new prelude’s `precision` statements/convert `#version 100` while GLES
builds keep the ESSL 1.00 prelude. The current test only covers a hand-written
GLSL snippet (`:4-16`).

### 4.4 Validation beyond CI

After the fix, rerun the 21-shader PC sample on X55 and confirm zero
`layer shader compile` errors; capture at least raster/trapezoid, sepia,
blur_k, mosaic, radial, and a `textureUser` add/mul/screen case. A real GL
compile on Mesa is useful for syntax but does not replace Mali ESSL validation.

## 5. P1 gap survey (layer shader / effect path)

| Area | Current evidence | Gap / P1 action |
| --- | --- | --- |
| **HLSL/GLES loading** | `TagLyShader` (`lua_tags_layer.cpp:31-36`) resolves only `id`/`file`; `LoadShader` (`compositor.cpp:43-52`) reads the pack and calls `LayerShaders::Load`; source cap 1 MiB; old program kept on failed replacement; programs recompile lazily after `ReleaseGl` (`layer_shader.cpp:122-136`). | Fix translation (above). Add shader id/file to compile diagnostics. Detection should also recognize legacy constructs, not only `tex2D`. |
| **Mobile GLSL path** | `ShaderSourceForBackend` is pass-through on GLES (`shader_compat.h:65-71`); mobile files carry precision/varyings/uniforms and work. | Do not route PC HLSL through the mobile GLSL source path; do not use `mb` files as a runtime fallback. |
| **Uniform binding** | Generic active-uniform loop supports float/vec/int/bool/matrices/arrays (`layer_shader.cpp:194-252`); `shaderconstant` values are attributes looked up by name; `weights[8]` works via `length` + `Numbers`; `textureUser` resolves layer ids (`:200-223`); invisible layers work (test `:943-950`). | Emit `uniform` globals so binding can find them. Verify custom-shader `colormultiply`/`negative`/`grayscale` behavior (see §3.4); add direct-file `textureUser` fallback if needed; cache reflection (P2). |
| **Masks** | `intermediate_render_mask` is loaded (`compositor.cpp:1419-1431`, `:1823`) and applied by the coverage fragment (`layer_shader.cpp:61-84`); stage masks for E-mote use alpha and stage-space identity (`compositor.cpp:2141-2148`); tests cover local/rotated masks (`compositor_regressions.cpp:967-984`). | `lyc mask=` is not implemented (see below). Shader-internal `textureMask` stays neutral; keep mask applied once. |
| **Clipping/alpha** | Normal-layer `clip` is a source UV crop (`compositor.cpp:1858-1867`); effect-group `clip` is a local rect in coverage only when `intermediate != 0` (`:2130-2134`); group opacity is applied once using `transform.alpha/inherited` (`:2119-2122`, `:2150`; `draw_leaf` relative alpha at `:1996-1997`); wrapper premultiplies (`layer_shader.cpp:103`). | Tests cover nested effects, masks, screen/add/subtract, zero opacity (`compositor_regressions.cpp:943-990`). Note the clip convention differs from core (core ignores `clip` for `intermediate_render`, treating it as target size: `art3m1s-core:src/compositor/props.rs:186-191`); verify which the title expects. |
| **Blending** | `normal`/`add`/`screen`/`multiply`/`subtract` with premultiplied source and separate alpha (`layer_shader.cpp:275-286`); reverse-subtract is native E-mote style. | Core has a broader `BlendMode` set (premultiplied add/alpha, native add/screen/multiply, opaque, product, destination-squared, min/max; `art3m1s-core:crates/art3m1s-render/src/draw.rs:147-174`). Any other `layermode` falls back to normal. Check title usage; add modes only if observed. |
| **Trans** | `TagTrans` reads `time`, `rule`, `vague` only; ignores `type` and `input` (`lua_tags_layer.cpp:140-171`); `BeginTransition`/`DrawTransitionOverlay` implement fade and rule dissolve (`compositor.cpp:1259-1316`); `[uitrans]` always starts a plain fade (`lua_tags_layer.cpp:200-207`). | `type=0` should cut but currently fades when `time>0`; `type` and `input` skip policy are unimplemented. Reference handles type 0/1/2 and input 0/1/2 (`art3m1s-core:src/render_pipeline/transition.rs:11-60`, `:70-94`, `:221-270`). Add parsing and tests; treat type 0 as no transition/no wait. |
| **Blur/color adjustment** | Blur/sepia/rgb/cadd/cmul/mul/add/noise/mosaic/radial/raster/trapezoid are game shaders; they rely on the HLSL path and `intermediate_render` groups. Built-in `negative`/`grayscale`/`colormultiply` work only when no custom shader is selected (`layer_shader.cpp:48-60`, `:180-188`, `:253-256`). | Fixing translation + uniform binding covers these 21 effects. Verify combined custom shader + built-in color attributes; verify `weights`/`offset`/`size` values reach arrays. |
| **`lyedit`** | `TagLyEdit` only reloads an image and re-applies left/top/alpha/clip/scale (`lua_tags_layer.cpp:173-182`); no pixel operation or texture redirect. | Missing `negative`/`gray`/`sepia`/`add`/`multiply`/`blend` CPU pixel edits and persistent texture redirection. Reference: `art3m1s-core:src/compositor/lyedit.rs:1-60` (six modes, queue, `EditedLayer`/override by base file). |
| **`lyc mask=`** | `TagLyCreate` passes only `id`+`file` (`lua_tags_layer.cpp:54-61`); `LoadImage` takes no mask (`compositor.h:102`); `LoadMask` is called only for `intermediate_render_mask` (`compositor.cpp:1419-1431`, `:1823`). | `lyc` source `mask=` is dropped. Reference composes `file` + grayscale `mask` into alpha at texture resolution (`art3m1s-core:crates/art3m1s-render/src/draw.rs:113-120`; `:src/compositor/build.rs:141-145`; `scene.rs:34-38`). Implement a cached masked-texture path or extend `LoadImage`; do not reroute through `intermediate_render_mask` only. |
| **Dynamic E-mote** | `EmoteScene::Render` sets per-part `grayscale`/`colormultiply`/`layermode` each frame (`emote_scene.cpp:1497-1505`), attaches stage masks for stencil bit `0x4` (`:977-986`, `:1588`, `:1658-1669`); `EmotePlayer` exposes variables/timelines/controls (`emote_player.h:50-150`). | No direct dependency on the HLSL translator; E-mote uses built-in effects. Dynamic gaps remain: `mouthControl`/`talkLabel`, `clampControl`, outer-force/rotation physics, other stencil modes, shadow/lighting, some meshCombine domains (`docs/emote-capability-evidence.md:107-129`, `:253-263`). There is no standard time/resolution/dynamic-variable uniform interface into custom shaders; titles must push `shaderconstant` via `lyprop` per frame. |
| **Scaling/aspect** | Renderer computes a letterbox (or SIDECUT cover) viewport from stage vs surface (`renderer.cpp:165-197`), maps input back to stage (`:199-204`), and the compositor/compositor shaders work in stage pixels; effect surfaces are stage-sized and reallocated on stage change (`layer_shader.cpp:137-150`, `compositor.cpp:2119`); stage is `Compositor::Init(stage_w, stage_h)`. | Scaling the window only changes the viewport; stage FBOs and normalized shader UVs are stable. Blur strength is script-computed as `1/game.width`/`1/game.height` (stage dimensions); ensure `game.width/height` equals the actual stage, especially if stage changes between configurations. Effect intermediates at 1920×1080 are large; nested groups cost 4 stage-sized surfaces per depth (perf P2). No custom-shader resolution/time uniforms exist (coverage has `artc_stage` only). |

## 6. Conceptual comparison with art3m1s-core (MPL-2.0, behavior reference only)

No code was copied. The useful ideas are architectural:

1. **Normalize first, then compile.** Core first turns legacy D3D9 FX source
   into a stable HLSL fragment ABI: strips comments, extracts the `void ps`
   body, parses globals into constants/uniforms/samplers, maps `texture` +
   `sampler_state` aliases to fixed texture names, rewrites `alpha`/
   `colorMultiply` into a draw-parameter block, and injects a known fragment
   entry (`art3m1s-core:crates/art3m1s-render/src/hlsl.rs:3-8`, `:643-761`,
   `:770-865`, `:867-945`). That two-stage shape is exactly what compat lacks:
   compat tries to regex-replace directly from arbitrary HLSL to GLES.
2. **Toolchain split is separate from normalization.** Core compiles the
   normalized HLSL with `shaderc` (Apache-2.0) to SPIR-V and cross-compiles with
   `spirv-cross2` (Apache-2.0) for MSL (`hlsl.rs:390-441`;
   `crates/art3m1s-render/Cargo.toml:15-16`, `:76`). That is a large native
   dependency and targets SPIR-V-capable backends; for compat’s GLES2 target it
   is not justified for this subset. Its legacy GL path instead demonstrates the
   smaller approach: extract the `ps` body + globals, emit fixed sampler
   uniforms, wrap in a generated entry
   (`crates/art3m1s-render/src/backend/gl/hlsl.rs:14-50`, `:53-75`). Note that
   core’s GL path targets modern desktop GL (`in/out`, `texture`, no precision);
   compat must emit ESSL 1.00 (`varying`, `texture2D`, `gl_FragColor`,
   precision).
3. **Explicit ABI and reflection.** Core models `ShaderEffect` as
   uniforms + optional `mask_texture`/`user_texture`, with reflection and
   sampler state (`hlsl.rs:50-160`, `:224-290`); compat currently discovers
   uniforms at draw time from GL. Compat’s generic binding is sufficient for
   P1, but an explicit declared-uniform list (from `shaderconstant`/
   `shadertexture`, as core parses at `src/compositor/props.rs:50-55`,
   `:112-118` and resolves at `src/compositor/build.rs:343-392`) would catch
   typos and allow caching.
4. **Backend-neutral draw description.** Core’s `DrawCommand` carries blend,
   color filter, clip/clip bounds, optional shader, mesh and native E-mote
   material (`crates/art3m1s-render/src/draw.rs:242-270`), and `ShaderGroup`
   carries group effect + mask range (`:199-240`). Compat’s ad-hoc
   `LayerEffect`/`LayerCoverage` works but couples mask/clip/shader semantics to
   the GL pass. Not required for P1, but the separation is the right direction
   if more hosts/backends are added.
5. **Effect semantics already documented as gaps:** core has real CPU
   `lyedit` pixel edits (`src/compositor/lyedit.rs:1-60`), resolves `lyc mask=`
   through a masked texture provider (`crates/art3m1s-render/src/draw.rs:113-120`,
   `src/compositor/build.rs:141-145`), and distinguishes transition types/input
   (`src/render_pipeline/transition.rs:44-55`, `:70-94`, `:221-270`). Compat’s
   corresponding gaps are confirmed in `docs/art3m1s-core-diff.md:243-256`.

**License/toolchain note:** `art3m1s-core` is MPL-2.0; this work uses it only
as a behavioral reference and copies no source. Its optional compiler stack is
`shaderc` (Apache-2.0) + `spirv-cross2` (Apache-2.0) per its Cargo manifest;
Slang is Apache-2.0 with an LLVM exception. Any adoption would require a
dependency/license review and build-size assessment for ARM64; the native
translator proposed here adds none. `glslang`/DXC/Slang are not a drop-in
parser for D3D9 FX `technique`/`sampler_state` source, so normalization is
required regardless of toolchain.

## 7. Evidence index

- `docs/verification-20270102.md:102-114` — ART-01 probe, 21 compile errors,
  names and `system/shader/pc/*.hlsl`.
- `src/render/hlsl_glsl.cpp:58-63`, `:65-119` — detection, register rule,
  ps regex/fallback, sampler alias replacement, type/intrinsic/return rules.
- `src/render/layer_shader.cpp:14-25`, `:93-120`, `:122-136`, `:174-288` —
  effect attributes, translation/wrap/compile, load/cache, grouping, uniform
  binding, coverage, blend, error logging.
- `src/render/shader_compat.h:11-61`, `:65-71` — desktop-only adaptation;
  GLES pass-through.
- `src/render/compositor.cpp:43-52`, `:1259-1316`, `:1419-1431`, `:1820-1882`,
  `:1937-2000`, `:2117-2155`, `:2187-2206` — shader loading, transitions,
  masks, props, draw-group alpha, coverage assembly.
- `src/script/lua_tags_layer.cpp:31-36`, `:54-61`, `:63-69`, `:140-171`,
  `:173-182`, `:200-207` — lyshader/lyc/lyprop/trans/lyedit.
- `src/script/lua_tags_nav.cpp:50-107` — wait handling around transitions.
- `src/render/renderer.cpp:165-204` — stage viewport/letterbox and stage
  coordinate mapping.
- `tests/hlsl_glsl_regressions.cpp:18-47`; `tests/shader_backend_regressions.cpp:4-16`;
  `tests/compositor_regressions.cpp:121-143`, `:943-990`;
  `tests/CMakeLists.txt:124-126`, `:193-213` — existing coverage and gaps.
- `docs/compatibility.md:43` — documented “validated HLSL subset” boundary.
- `docs/art3m1s-core-diff.md:237-256` — prior layer/transition/mask/edit gap
  analysis.
- `art3m1s-core:crates/art3m1s-render/src/hlsl.rs:3-8`, `:390-441`,
  `:643-761`, `:770-865`, `:867-945`;
  `art3m1s-core:crates/art3m1s-render/src/backend/gl/hlsl.rs:14-75`;
  `art3m1s-core:crates/art3m1s-render/src/draw.rs:147-270`;
  `art3m1s-core:src/compositor/props.rs:50-55`, `:112-118`, `:186-191`;
  `art3m1s-core:src/compositor/build.rs:120-145`, `:285-392`;
  `art3m1s-core:src/compositor/lyedit.rs:1-60`;
  `art3m1s-core:src/render_pipeline/transition.rs:11-60`, `:70-94`,
  `:221-270`.
