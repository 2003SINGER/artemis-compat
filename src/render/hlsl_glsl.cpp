#include "render/hlsl_glsl.h"

#include <regex>

namespace artc {
namespace {

// Replace every `name(...)` call, optionally renaming it and appending extra
// arguments before the closing parenthesis. Parentheses are balanced.
std::string ReplaceCall(const std::string &src, const std::string &name,
                        const std::string &replacement, const std::string &extraArgs) {
    std::string out;
    size_t pos = 0;
    while (pos < src.size()) {
        const size_t at = src.find(name, pos);
        if (at == std::string::npos) { out += src.substr(pos); break; }
        // Require a non-identifier character before the name.
        if (at > 0) {
            const char prev = src[at - 1];
            if (std::isalnum(static_cast<unsigned char>(prev)) || prev == '_') {
                out += src.substr(pos, at - pos + 1);
                pos = at + 1;
                continue;
            }
        }
        size_t i = at + name.size();
        while (i < src.size() && std::isspace(static_cast<unsigned char>(src[i]))) ++i;
        if (i >= src.size() || src[i] != '(') {
            out += src.substr(pos, at - pos + 1);
            pos = at + 1;
            continue;
        }
        out += src.substr(pos, at - pos);
        out += replacement;
        // Copy the balanced argument list.
        size_t depth = 0;
        size_t j = i;
        for (; j < src.size(); ++j) {
            if (src[j] == '(') ++depth;
            else if (src[j] == ')') { --depth; if (depth == 0) break; }
        }
        if (j >= src.size()) { out += src.substr(at + name.size()); return out; }
        out += src.substr(i, j - i); // "(...args" without the closing paren
        if (!extraArgs.empty()) out += extraArgs;
        out += ')';
        pos = j + 1;
    }
    return out;
}

std::string ReplaceWord(const std::string &src, const std::string &word,
                        const std::string &replacement) {
    return std::regex_replace(src, std::regex("\\b" + word + "\\b"), replacement);
}

} // namespace

bool LooksLikeHlsl(const std::string &source) {
    return source.find("register(") != std::string::npos ||
           source.find(" register ") != std::string::npos ||
           source.find("tex2D") != std::string::npos ||
           std::regex_search(source, std::regex(R"((?:float4|half4)\s+ps\s*\()"));
}

std::string TranslateHlslToGlsl(const std::string &source) {
    std::string s = source;

    // D3D effect files carry a vertex stage and technique as well. The layer
    // renderer supplies its own vertex stage with both UV sets.
    const std::regex effect(R"(\bvoid\s+ps\s*\(\s*float2\s+(\w+)\s*:\s*TEXCOORD0\s*,\s*float2\s+(\w+)\s*:\s*TEXCOORD1\s*,\s*out\s+float4\s+(\w+)\s*:\s*COLOR0?\s*\)\s*\{)");
    std::smatch fx;
    if (std::regex_search(s, fx, effect)) {
        const auto vs = s.find("void vs(");
        const auto technique = s.find("technique", fx.position());
        if (vs < static_cast<size_t>(fx.position()) && technique != std::string::npos) {
            std::string header = s.substr(0, vs);
            header = std::regex_replace(header, std::regex(R"(\btexture\s+(\w+)\s*;)"),
                                        "uniform sampler2D $1;");
            header = std::regex_replace(header, std::regex(R"(\bsampler\s+\w+\s*=\s*sampler_state\s*\{[^}]*\}\s*;)"), "");
            header = std::regex_replace(header, std::regex(R"((^|\n)[ \t]*(float[234]?)\s+(\w+)\s*;)"),
                                        "$1uniform $2 $3;");
            const size_t start = fx.position() + fx.length();
            std::string body = s.substr(start, technique - start);
            body = ReplaceWord(body, fx[3].str(), "gl_FragColor");
            const std::regex binding(R"(\bsampler\s+(\w+)\s*=\s*sampler_state\s*\{\s*texture\s*=\s*<(\w+)>)");
            for (std::sregex_iterator it(s.begin(), s.end(), binding), end; it != end; ++it)
                body = ReplaceWord(body, (*it)[1].str(), (*it)[2].str());
            // GLSL 1.20 requires matching operands in floating-point division.
            body = std::regex_replace(body, std::regex(R"((\bfloat\s+\w+\s*=\s*\([^;]*\)\s*/\s*)([0-9]+)(\s*;))"),
                                      "$1$2.0$3");
            s = "precision mediump float;\nvarying vec2 resultCoord0;\nvarying vec2 resultCoord1;\n" +
                header + "void main(){\nvec2 " + fx[1].str() + " = resultCoord0;\nvec2 " +
                fx[2].str() + " = resultCoord1;\n" + body;
        }
    }

    // 1) `sampler2D name : register(s0);` -> `uniform sampler2D name;`
    s = std::regex_replace(
        s, std::regex(R"((\w+)\s+(\w+)\s*:\s*register\s*\(\s*\w+\s*\)\s*;)"),
        "uniform $1 $2;");
    // Any leftover register annotations.
    s = std::regex_replace(s, std::regex(R"(\s*:\s*register\s*\(\s*\w+\s*\))"), "");

    // 2) ps() entry -> main(), binding the uv parameter to the varying.
    std::string uvName = "uv";
    std::smatch m;
    const std::regex ps_re(
        R"((?:float4|half4|vec4)\s+ps\s*\(\s*\w*\s+(\w+)[^)]*\)[^{]*\{)");
    if (std::regex_search(s, m, ps_re)) {
        uvName = m[1].str();
        s = std::regex_replace(s, ps_re, "void main() {\n    vec2 " + uvName + " = resultCoord1;\n");
    } else {
        // Parameterless or unusual ps() shape: just rename the entry point.
        s = std::regex_replace(s, std::regex(R"(\bps\s*\()"), "main(");
    }

    // 3) texture sampling and sampler aliases.
    s = ReplaceCall(s, "tex2D", "texture2D", "");
    s = ReplaceWord(s, "samplerFore", "textureFore");
    s = ReplaceWord(s, "samplerBack", "textureBack");

    // 4) type keywords (longest first so float4x4 wins over float4).
    s = ReplaceWord(s, "float4x4", "mat4");
    s = ReplaceWord(s, "float3x3", "mat3");
    s = ReplaceWord(s, "float2x2", "mat2");
    s = ReplaceWord(s, "float4", "vec4");
    s = ReplaceWord(s, "float3", "vec3");
    s = ReplaceWord(s, "float2", "vec2");
    s = ReplaceWord(s, "half4", "vec4");
    s = ReplaceWord(s, "half3", "vec3");
    s = ReplaceWord(s, "half2", "vec2");
    s = ReplaceWord(s, "half", "float");
    s = ReplaceWord(s, "fixed4", "vec4");
    s = ReplaceWord(s, "fixed3", "vec3");
    s = ReplaceWord(s, "fixed2", "vec2");
    s = ReplaceWord(s, "fixed", "float");

    // 5) intrinsics.
    s = ReplaceCall(s, "saturate", "clamp", ", 0.0, 1.0");
    s = ReplaceCall(s, "lerp", "mix", "");
    s = ReplaceCall(s, "frac", "fract", "");
    s = ReplaceCall(s, "fmod", "mod", "");
    s = ReplaceCall(s, "atan2", "atan", "");

    // 6) `return expr;` -> `gl_FragColor = expr;` (ps had a float4 return).
    s = std::regex_replace(s, std::regex(R"(\breturn\b)"), "gl_FragColor =");

    return s;
}

} // namespace artc
