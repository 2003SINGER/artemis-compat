// hlsl_glsl.h — translate the Artemis runtime-effect HLSL subset to GLSL ES.
//
// Artemis PC titles ship layer effects in a few HLSL shapes:
//   * legacy D3D9 FX: `texture` globals, `sampler ... = sampler_state`,
//     `void vs(...)`, `void ps(..., out float4 result : COLOR0)` and a
//     `technique` block;
//   * older register-style: `sampler2D name : register(sN)` plus a
//     `float4 ps(...) : COLOR0` entry.
//   * DX11 HLSL: `struct SVertexShaderResult`, flattened `cbuffer` blocks,
//     `Texture2D`/`SamplerState` declarations with `register(tN/sN)`,
//     `texture.Sample(sampler, uv)` and a `float4 main(...) : SV_TARGET`
//     return-style entry.
// The compat engine's GLES2 shader backend consumes GLSL, so this adapter
// normalizes those shapes to a self-contained ESSL 1.00 fragment shader.
//
// Translation is strict: unknown constructs return an error before anything
// reaches the GL driver. DX11 support covers the structurally common corpus
// shape (flattened constant buffers, 2D textures sampled through a declared
// SamplerState, the two engine UV fields, helper functions and scalar/vector
// returns); sample levels, comparison samplers, other resource types and
// declarations outside that shape are rejected with a diagnostic.
#pragma once
#include <string>

namespace artc {

enum class HlslKind { None, LegacyFx, RegisterFx, Dx11 };

// Classify the source (comments are ignored). Dx11 is reported as HLSL so the
// caller can emit a precise "not supported" diagnostic instead of passing it
// to the GLSL compiler.
HlslKind ClassifyHlsl(const std::string &source);

// True when the source is any recognized HLSL shape, including Dx11.
bool LooksLikeHlsl(const std::string &source);

// Translate a recognized HLSL shape. Returns false with a human-readable
// reason for unsupported/malformed input; `out` is unspecified on failure.
bool TranslateHlslToGlsl(const std::string &source, std::string &out,
                         std::string &error);

// Compatibility wrapper: translated GLSL, or an empty string on failure.
std::string TranslateHlslToGlsl(const std::string &source);

} // namespace artc
