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
    std::string out, error;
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

// Synthetic DX11 fixture mirroring the common PC-pack shape: struct result,
// flattened cbuffers, Texture2D/SamplerState with register slots and a
// return-style SV_TARGET entry. No game shader text is used.
void TestDx11Translate() {
    const std::string hlsl = R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float2 texCoord0 : TEXCOORD0;
    float2 texCoord1 : TEXCOORD1;
};
cbuffer ConstantBuffer
{
    // comments inside a cbuffer are stripped
    float alpha;
    float3 colorMultiply;
    float4 weights[2];
    float maskTransitionVague;
};
cbuffer ConstantBuffer
{
    float param;
    int mode;
};
cbuffer EmptyBuffer
{
};
SamplerState samplerBack : register(s0);
SamplerState samplerUserState : register(s1);
Texture2D textureBack : register(t0);
Texture2D textureFore : register(t1);
Texture2D textureMask : register(t2);
Texture2D textureUser : register(t3);

float userFuncHelper(float ax, float bx) {
    return ax + bx;
}

float4 tweakColor(float4 c, float k) {
    return c * k;
}

float4 main(SVertexShaderResult vertexShaderResult) : SV_TARGET
{
    // textureBack.Sample(samplerBack, vertexShaderResult.texCoord0);
    float4 back = textureBack.Sample(samplerBack, vertexShaderResult.texCoord0);
    float4 fore = textureFore.Sample(samplerBack, vertexShaderResult.texCoord1);
    float4 mask = textureMask.Sample(samplerBack, vertexShaderResult.texCoord1);
    float4 user = textureUser.Sample(samplerUserState, vertexShaderResult.texCoord1);
    float w = weights[0][0];
    float s = (1.0 - param) / 2;
    float g = userFuncHelper(fore.r, param);
    float4 tinted = tweakColor(fore.rgb * g + float3(1, 0, 0) * w + back.rgb * s, 0.5);
    fore.rgb = tinted.rgb;
    fore.a *= mask.a * alpha * user.a;
    if (param > 0.0) {
        return fore;
    }
    return fore * colorMultiply;
}
)";
    Check(artc::ClassifyHlsl(hlsl) == artc::HlslKind::Dx11,
          "classifies DX11 struct/cbuffer shader");
    Check(artc::LooksLikeHlsl(hlsl), "detects DX11 as HLSL");
    std::string glsl, error;
    Check(artc::TranslateHlslToGlsl(hlsl, glsl, error), "DX11 translation succeeds: " + error);
    Check(Has(glsl, "precision highp float;") && Has(glsl, "#ifdef GL_FRAGMENT_PRECISION_HIGH"),
          "DX11 prelude carries guarded precision");
    Check(Has(glsl, "varying vec2 resultCoord0;") && Has(glsl, "varying vec2 resultCoord1;"),
          "DX11 prelude declares both varyings");
    Check(Has(glsl, "uniform float alpha;") && Has(glsl, "uniform vec3 colorMultiply;") &&
          Has(glsl, "uniform vec4 weights[2];") &&
          Has(glsl, "uniform float maskTransitionVague;") &&
          Has(glsl, "uniform float param;") && Has(glsl, "uniform int mode;"),
          "cbuffer members flatten to uniforms (including arrays and multiple blocks)");
    Check(!Has(glsl, "EmptyBuffer") && !Has(glsl, "cbuffer") && !Has(glsl, "register"),
          "cbuffer and register syntax are removed");
    Check(Has(glsl, "uniform sampler2D textureBack;") &&
          Has(glsl, "uniform sampler2D textureFore;") &&
          Has(glsl, "uniform sampler2D textureMask;") &&
          Has(glsl, "uniform sampler2D textureUser;"),
          "Texture2D declarations become sampler2D uniforms");
    Check(!Has(glsl, "SamplerState") && !Has(glsl, "samplerBack") &&
          !Has(glsl, "samplerUserState"),
          "SamplerState declarations and names are dropped");
    Check(Has(glsl, "float userFuncHelper(float ax, float bx)") && Has(glsl, "return ax + bx;"),
          "DX11 helper function keeps its own return");
    Check(Has(glsl, "vec4 tweakColor(vec4 c, float k)") && Has(glsl, "return c * k;"),
          "DX11 float4 helper is translated and its return preserved");
    Check(Has(glsl, "void main() {") && !Has(glsl, "float4 main") &&
          !Has(glsl, "SVertexShaderResult") && !Has(glsl, "vertexShaderResult"),
          "return-style main becomes no-arg void main with struct fields resolved");
    Check(Has(glsl, "texture2D(textureBack, resultCoord0)") &&
          Has(glsl, "texture2D(textureFore, resultCoord1)") &&
          Has(glsl, "texture2D(textureMask, resultCoord1)") &&
          Has(glsl, "texture2D(textureUser, resultCoord1)"),
          "Sample() calls use receiver textures and mapped result coordinates");
    Check(Has(glsl, "weights[0][0]") && Has(glsl, "vec3(1.0, 0.0, 0.0)") &&
          Has(glsl, "(1.0 - param) / 2.0"),
          "integer literals are promoted but array indices stay integral");
    Check(Has(glsl, "gl_FragColor = fore;") &&
          Has(glsl, "gl_FragColor = fore * colorMultiply;"),
          "return-style entry writes gl_FragColor at every return");
    Check(!Has(glsl, "SV_TARGET") && !Has(glsl, "SV_POSITION") && !Has(glsl, "TEXCOORD") &&
          !Has(glsl, ".Sample") && !Has(glsl, "Texture2D") && !Has(glsl, "float4"),
          "no DX11 HLSL construct or type remains");
    Check(!artc::LooksLikeHlsl(glsl), "DX11 translation is idempotent under HLSL detection");
}

void TestDx11EntryVariants() {
    const std::string direct = R"(
Texture2D textureFore;
SamplerState samplerBack;
float4 main(float2 texCoord0 : TEXCOORD0, float2 uv1 : TEXCOORD1) : SV_TARGET
{
    float4 c = textureFore.Sample(samplerBack, texCoord0);
    return c + textureFore.Sample(samplerBack, uv1);
}
)";
    Check(artc::ClassifyHlsl(direct) == artc::HlslKind::Dx11,
          "classifies DX11 direct-parameter main");
    std::string glsl, error;
    Check(artc::TranslateHlslToGlsl(direct, glsl, error),
          "DX11 direct-parameter entry translates: " + error);
    Check(Has(glsl, "uniform sampler2D textureFore;") && !Has(glsl, "SamplerState") &&
          !Has(glsl, "register"),
          "unregistered Texture2D/SamplerState declarations are accepted");
    Check(Has(glsl, "vec2 texCoord0 = resultCoord0;") && Has(glsl, "vec2 uv1 = resultCoord1;"),
          "DX11 TEXCOORD0/1 parameters bind to resultCoord0/1");
    Check(Has(glsl, "texture2D(textureFore, texCoord0)") &&
          Has(glsl, "texture2D(textureFore, uv1)"),
          "Sample() arguments use the bound locals");

    const std::string single = R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv);
}
)";
    Check(artc::TranslateHlslToGlsl(single, glsl, error),
          "DX11 single-UV entry translates: " + error);
    Check(Has(glsl, "vec2 uv = resultCoord0;"),
          "DX11 single TEXCOORD0 parameter binds to resultCoord0");

    const std::string registered_cbuffer = R"(
cbuffer Frame : register(b0)
{
    float exposure;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv) * exposure;
}
)";
    Check(artc::TranslateHlslToGlsl(registered_cbuffer, glsl, error),
          "DX11 register(b0) cbuffer translates: " + error);
    Check(Has(glsl, "uniform float exposure;") && !Has(glsl, "register") &&
          !Has(glsl, "cbuffer"),
          "register(b0) cbuffer flattens to a uniform");

    // The engine ABI parameters may be referenced without a cbuffer declaration.
    const std::string abi = R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv) * alpha * float4(colorMultiply, 1.0);
}
)";
    Check(artc::TranslateHlslToGlsl(abi, glsl, error),
          "DX11 ABI fallback translates: " + error);
    Check(Has(glsl, "uniform float alpha;") && Has(glsl, "uniform vec3 colorMultiply;"),
          "undeclared DX11 ABI parameters get the safe uniforms");
}

void TestDx11Failures() {
    std::string glsl, error;
    auto Rejects = [&](const std::string &src, const std::string &needle,
                       const std::string &what) {
        glsl.clear();
        error.clear();
        const bool ok = artc::TranslateHlslToGlsl(src, glsl, error);
        Check(!ok, what + " is rejected");
        Check(Has(error, needle),
              what + " diagnostic mentions '" + needle + "': " + error);
    };
    auto IsDx11 = [&](const std::string &src, const std::string &what) {
        Check(artc::ClassifyHlsl(src) == artc::HlslKind::Dx11,
              what + " classifies as DX11");
        Check(artc::LooksLikeHlsl(src), what + " is recognized as HLSL");
    };

    const std::string sample_level = R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.SampleLevel(samplerBack, uv, 0.0);
}
)";
    IsDx11(sample_level, "SampleLevel shader");
    Rejects(sample_level, "SampleLevel", "SampleLevel");

    const std::string load = R"(
Texture2D textureFore : register(t0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Load(float3(0, 0, 0));
}
)";
    IsDx11(load, "Load shader");
    Rejects(load, "Load", "texture Load");

    Rejects(R"(
Texture2D textureFore : register(t0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv);
}
)", "SamplerState", "Sample with an undeclared sampler");

    Rejects(R"(
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureMissing.Sample(samplerBack, uv);
}
)", "Texture2D", "Sample on an undeclared texture");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack);
}
)", "expects", "Sample with one argument");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore;
}
)", "outside Sample", "texture used as a value");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return samplerBack;
}
)", "SamplerState", "SamplerState used as a value");

    Rejects(R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
    float2 texCoord0 : TEXCOORD0;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v) : SV_TARGET
{
    return textureFore.Sample(samplerBack, v.texCoord0);
}
)", "NORMAL", "unsupported struct semantic");

    Rejects(R"(
struct SVertexShaderResult
{
    float2 texCoord0 : TEXCOORD0;
    float2 texCoord2 : TEXCOORD2;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v) : SV_TARGET
{
    return textureFore.Sample(samplerBack, v.texCoord0);
}
)", "TEXCOORD2", "third TEXCOORD field");

    Rejects(R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float2 texCoord0 : TEXCOORD0;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v) : SV_TARGET
{
    float4 p = v.position;
    return textureFore.Sample(samplerBack, v.texCoord0) + p;
}
)", "SV_POSITION", "SV_POSITION field read");

    Rejects(R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float2 texCoord0 : TEXCOORD0;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v) : SV_TARGET
{
    return textureFore.Sample(samplerBack, v.texCoord0) * v;
}
)", "as a value", "struct parameter used as a value");

    Rejects(R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float2 texCoord0 : TEXCOORD0;
    float2 texCoord1 : TEXCOORD1;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v) : SV_TARGET
{
    v.texCoord0 = v.texCoord1;
    return textureFore.Sample(samplerBack, v.texCoord0);
}
)", "writes to input field", "assignment to a struct input field");

    Rejects(R"(
cbuffer ConstantBuffer
{
    float alpha;
    float4 userFunc(float ax) {
        return ax;
    };
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv);
}
)", "unbalanced cbuffer", "cbuffer with an embedded helper and missing close");

    Rejects(R"(
cbuffer ConstantBuffer
{
    double exposure;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv);
}
)", "cbuffer member", "unsupported cbuffer member type");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    if (uv.x > 0.5) { return; }
    return textureFore.Sample(samplerBack, uv);
}
)", "bare return", "entry return without a value");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    float4 c = textureFore.Sample(samplerBack, uv);
}
)", "no return", "return-style entry without a return");

    const std::string texture3d = R"(
Texture3D volume : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return volume.Sample(samplerBack, float3(uv, 0.0));
}
)";
    IsDx11(texture3d, "Texture3D shader");
    Rejects(texture3d, "Texture3D", "Texture3D resource");

    Rejects(R"(
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(float2 uv) : SV_TARGET
{
    return textureFore.Sample(samplerBack, uv);
}
)", "semantic", "entry parameter without a TEXCOORD semantic");

    Rejects(R"(
struct SVertexShaderResult
{
    float4 position : SV_POSITION;
    float2 texCoord0 : TEXCOORD0;
};
Texture2D textureFore : register(t0);
SamplerState samplerBack : register(s0);
float4 main(SVertexShaderResult v, float2 uv : TEXCOORD0) : SV_TARGET
{
    return textureFore.Sample(samplerBack, v.texCoord0) +
           textureFore.Sample(samplerBack, uv);
}
)", "mixes", "struct and direct entry parameters");

    // Legacy D3D9 FX structs remain unsupported: the DX11 struct parser is
    // gated on classification so older shaders keep their previous behavior.
    Rejects(R"(
struct LegacyThing { float x; };
texture textureFore;
sampler samplerFore = sampler_state { texture = <textureFore>; };
void ps(float2 uv : TEXCOORD0, out float4 result : COLOR0)
{
    result = tex2D(samplerFore, uv);
}
)", "struct", "legacy D3D9 FX struct declaration");
}

void TestNonHlslUntouched() {
    const std::string glsl = "precision highp float;\nvoid main(){gl_FragColor=vec4(1.0);}";
    Check(!artc::LooksLikeHlsl(glsl), "GLSL not detected as HLSL");
}

} // namespace

int main() {
    TestTranslate();
    TestLegacyFx();
    TestDx11Translate();
    TestDx11EntryVariants();
    TestDx11Failures();
    TestTranslationFailures();
    TestNonHlslUntouched();
    const auto effect = artc::TranslateHlslToGlsl(R"(
texture textureUser;
sampler brush = sampler_state { texture = <textureUser>; };
float intensity;
void vs() {}
void ps(float2 a : TEXCOORD0, float2 b : TEXCOORD1, out float4 col : COLOR0) {
    float gain = (intensity + 1.0) / 2;
    col = tex2D(brush, b) * gain;
}
technique example { pass paint {} }
)");
    Check(Has(effect, "uniform float intensity;"), "effect constant");
    Check(Has(effect, "vec2 b = resultCoord1;"), "effect varying");
    Check(Has(effect, "col = texture2D(textureUser, b) * gain;"),
          "sampler state and out expression");
    Check(Has(effect, "gl_FragColor = col;"), "out parameter assigned to gl_FragColor");
    Check(Has(effect, "/ 2.0;"), "float division");
    Check(!Has(effect, "sampler_state") && !Has(effect, "technique") &&
          !Has(effect, "void vs("), "remove non-fragment declarations");
    if (g_failures == 0) std::cout << "hlsl_glsl_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
