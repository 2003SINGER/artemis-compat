// hlsl_glsl_regressions.cpp — Artemis HLSL-subset -> GLSL translation.

#include "render/hlsl_glsl.h"

#include <iostream>
#include <string>

namespace {

int g_failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) { ++g_failures; std::cerr << "FAIL: " << what << "\n"; }
}
bool Has(const std::string &s, const std::string &needle) {
    return s.find(needle) != std::string::npos;
}

void TestTranslate() {
    const std::string hlsl = R"(
sampler2D samplerFore : register(s0);
sampler2D samplerMask : register(s1);

float4 ps(float2 uv : TEXCOORD0) : COLOR
{
    float4 c = tex2D(samplerFore, uv);
    float3 g = lerp(c.rgb, dot(c.rgb, float3(0.3, 0.6, 0.1)), 0.5);
    return saturate(float4(g, c.a) * colorMultiply);
}
)";
    Check(artc::LooksLikeHlsl(hlsl), "detects HLSL");
    const std::string glsl = artc::TranslateHlslToGlsl(hlsl);
    Check(Has(glsl, "uniform sampler2D textureFore;"), "register sampler -> uniform + alias");
    Check(!Has(glsl, "register"), "no register left");
    Check(Has(glsl, "void main()"), "ps -> main");
    Check(Has(glsl, "vec2 uv = resultCoord1;"), "uv bound to varying");
    Check(Has(glsl, "texture2D(textureFore"), "tex2D -> texture2D");
    Check(Has(glsl, "vec4 c"), "float4 -> vec4");
    Check(Has(glsl, "mix(c.rgb"), "lerp -> mix");
    Check(Has(glsl, "vec3(0.3, 0.6, 0.1)"), "float3 -> vec3");
    Check(Has(glsl, "clamp(") && Has(glsl, ", 0.0, 1.0)"), "saturate -> clamp");
    Check(Has(glsl, "gl_FragColor ="), "return -> gl_FragColor");
    Check(Has(glsl, "precision highp float;"), "prelude supplies float precision");
    Check(Has(glsl, "varying vec2 resultCoord0;") && Has(glsl, "varying vec2 resultCoord1;"),
          "prelude declares both engine varyings");
    Check(Has(glsl, "uniform vec3 colorMultiply;"), "undeclared ABI parameter gets a uniform");
    Check(!artc::LooksLikeHlsl(glsl), "translated GLSL is not classified as HLSL");
}

void TestLegacyFx() {
    const std::string hlsl = R"(
// synthetic legacy D3D9 FX fixture (all four sampler aliases, arrays, const,
// a helper with its own return, and an out COLOR0 entry)
texture textureBack;
texture textureFore;
texture textureMask;
texture textureUser;

sampler samplerBack = sampler_state { texture = <textureBack>; MinFilter = LINEAR; };
sampler samplerFore = sampler_state { texture = <textureFore>; MinFilter = LINEAR; };
sampler samplerMask = sampler_state { texture = <textureMask>; MinFilter = LINEAR; };
sampler samplerUser = sampler_state { texture = <textureUser>; MinFilter = LINEAR; };

float  alpha;
float3 colorMultiply;
float  param;
float  steps;
float  weights[8];
const float3 graydata = float3(0.298912, 0.586611, 0.114478);

float userFuncHelper(float ax, float bx) {
    return ax + bx;
}

void vs(float4 position : POSITION, float2 texCoord0 : TEXCOORD0, out float4 resultPosition : POSITION)
{
    resultPosition = position;
}

void ps(float2 texCoord0 : TEXCOORD0, float2 texCoord1 : TEXCOORD1, out float4 result : COLOR0)
{
    float4 fore = tex2D(samplerFore, texCoord1);
    float4 back = tex2D(samplerBack, texCoord0);
    float4 mask = tex2D(samplerMask, texCoord1);
    float4 user = tex2D(samplerUser, texCoord1);
    float w = weights[0];
    float g = userFuncHelper(fore.r, param);
    float s = (1.0 - steps) / 2;
    float2 pair = float2(1, 0);
    float3 c = float3(fore.rgb) * graydata;
    if (fore.a > 0.0) {
        result = fore;
    } else {
        result = back;
    }
    result.a *= mask.a * alpha;
    result.rgb += user.rgb * w * g + c * s + float3(pair, 0.0);
}

technique technique0
{
    pass p0
    {
        VertexShader = compile vs_2_0 vs();
        PixelShader  = compile ps_3_0 ps();
    }
}
)";
    Check(artc::ClassifyHlsl(hlsl) == artc::HlslKind::LegacyFx, "classifies legacy FX");
    Check(artc::LooksLikeHlsl(hlsl), "detects legacy FX as HLSL");
    std::string glsl, error;
    Check(artc::TranslateHlslToGlsl(hlsl, glsl, error), "legacy FX translation succeeds: " + error);
    Check(Has(glsl, "precision highp float;") && Has(glsl, "#ifdef GL_FRAGMENT_PRECISION_HIGH"),
          "legacy prelude carries guarded precision");
    Check(Has(glsl, "varying vec2 resultCoord0;") && Has(glsl, "varying vec2 resultCoord1;"),
          "legacy prelude declares both varyings");
    Check(Has(glsl, "uniform sampler2D textureFore;") && Has(glsl, "uniform sampler2D textureBack;") &&
          Has(glsl, "uniform sampler2D textureMask;") && Has(glsl, "uniform sampler2D textureUser;"),
          "all sampler aliases map to texture uniforms");
    Check(Has(glsl, "uniform float alpha;") && Has(glsl, "uniform vec3 colorMultiply;") &&
          Has(glsl, "uniform float param;") && Has(glsl, "uniform float steps;") &&
          Has(glsl, "uniform float weights[8];"),
          "top-level globals become uniforms (including arrays)");
    Check(Has(glsl, "const vec3 graydata = vec3("), "const globals stay const and keep their initializer");
    Check(Has(glsl, "float userFuncHelper(float ax, float bx)") && Has(glsl, "return ax + bx;"),
          "helper function and its return are preserved");
    Check(Has(glsl, "void main() {") && Has(glsl, "vec2 texCoord0 = resultCoord0;") &&
          Has(glsl, "vec2 texCoord1 = resultCoord1;") && Has(glsl, "vec4 result;"),
          "legacy entry becomes a no-argument main with bound coordinates and out local");
    Check(Has(glsl, "gl_FragColor = result;"), "void entry writes the out local to gl_FragColor");
    Check(Has(glsl, "/ 2.0;") && Has(glsl, "vec2(1.0, 0.0)") && Has(glsl, "weights[0]"),
          "integer literals in float expressions become floats while array indices stay ints");
    Check(Has(glsl, "texture2D(textureFore, texCoord1)") &&
          Has(glsl, "texture2D(textureBack, texCoord0)") &&
          Has(glsl, "texture2D(textureMask, texCoord1)") &&
          Has(glsl, "texture2D(textureUser, texCoord1)"),
          "tex2D calls use the mapped texture uniforms");
    Check(!Has(glsl, "texture textureBack;") && !Has(glsl, "sampler_state") &&
          !Has(glsl, "technique") && !Has(glsl, "void vs(") && !Has(glsl, "tex2D") &&
          !Has(glsl, "float4") && !Has(glsl, ": TEXCOORD") && !Has(glsl, ": COLOR0") &&
          !Has(glsl, "out float4") && !Has(glsl, "samplerFore") &&
          !Has(glsl, "samplerBack") && !Has(glsl, "samplerMask") && !Has(glsl, "samplerUser"),
          "no legacy HLSL construct or stale alias remains");
    Check(!artc::LooksLikeHlsl(glsl), "legacy translation is idempotent under HLSL detection");
}

void TestTranslationFailures() {
    const std::string dx11 = R"(
Texture2D textureFore : register(t0);
SamplerState samplerFore : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET {
    return textureFore.Sample(samplerFore, uv);
}
)";
    Check(artc::ClassifyHlsl(dx11) == artc::HlslKind::Dx11, "classifies DX11 separately");
    Check(artc::LooksLikeHlsl(dx11), "DX11 is recognized so the caller can reject it explicitly");
    std::string out, error;
    Check(!artc::TranslateHlslToGlsl(dx11, out, error) && Has(error, "DX11"),
          "DX11 HLSL is rejected with a specific diagnostic");

    const std::string not_hlsl = "precision highp float;\nvoid main(){gl_FragColor=vec4(1.0);}";
    Check(artc::ClassifyHlsl(not_hlsl) == artc::HlslKind::None, "GLSL classifies as non-HLSL");
    Check(!artc::TranslateHlslToGlsl(not_hlsl, out, error), "non-HLSL is rejected");

    const std::string no_out = R"(
texture textureFore;
void ps(float2 uv : TEXCOORD0) {
    float4 c = tex2D(samplerFore, uv);
}
)";
    Check(!artc::TranslateHlslToGlsl(no_out, out, error) && Has(error, "out"),
          "void ps without an out COLOR0 parameter is rejected");

    const std::string unknown_type = R"(
texture textureFore;
pixel p;
void ps(float2 uv : TEXCOORD0, out float4 result : COLOR0) {
    result = tex2D(samplerFore, uv);
}
)";
    Check(!artc::TranslateHlslToGlsl(unknown_type, out, error) && Has(error, "top-level"),
          "unknown top-level global type is rejected with a reason");

    const std::string missing_assoc = R"(
sampler samplerFore = sampler_state { MinFilter = LINEAR; };
void ps(float2 uv : TEXCOORD0, out float4 result : COLOR0) {
    result = tex2D(samplerFore, uv);
}
)";
    Check(!artc::TranslateHlslToGlsl(missing_assoc, out, error) && Has(error, "texture"),
          "sampler_state without a texture association is rejected");

    const std::string unbalanced = R"(
texture textureFore;
void ps(float2 uv : TEXCOORD0, out float4 result : COLOR0) {
    result = tex2D(samplerFore, uv);
)";
    Check(!artc::TranslateHlslToGlsl(unbalanced, out, error) && Has(error, "unbalanced"),
          "unbalanced braces are rejected");
}

void TestNonHlslUntouched() {
    const std::string glsl = "precision highp float;\nvoid main(){gl_FragColor=vec4(1.0);}";
    Check(!artc::LooksLikeHlsl(glsl), "GLSL not detected as HLSL");
}

} // namespace

int main() {
    TestTranslate();
    TestLegacyFx();
    TestTranslationFailures();
    TestNonHlslUntouched();
    if (g_failures == 0) std::cout << "hlsl_glsl_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
