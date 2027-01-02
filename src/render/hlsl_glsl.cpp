#include "render/hlsl_glsl.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <vector>

namespace artc {
namespace {

std::string Trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool IdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool StartsWithWord(const std::string &s, size_t pos, const std::string &word) {
    if (pos + word.size() > s.size()) return false;
    if (s.compare(pos, word.size(), word) != 0) return false;
    return pos + word.size() == s.size() || !IdentChar(s[pos + word.size()]);
}

// Remove comments while preserving line breaks so error line numbers remain
// meaningful. Strings do not occur in the supported shader subset.
std::string StripComments(const std::string &src) {
    std::string out;
    out.reserve(src.size());
    for (size_t i = 0; i < src.size();) {
        if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') { out += ' '; ++i; }
        } else if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '*') {
            out += "  ";
            i += 2;
            while (i < src.size() &&
                   !(src[i] == '*' && i + 1 < src.size() && src[i + 1] == '/')) {
                out += (src[i] == '\n') ? '\n' : ' ';
                ++i;
            }
            if (i < src.size()) { out += "  "; i += 2; }
        } else {
            out += src[i++];
        }
    }
    return out;
}

// Replace `name(...)` calls, optionally renaming and appending extra arguments
// before the closing parenthesis. Parentheses are balanced.
std::string ReplaceCall(const std::string &src, const std::string &name,
                        const std::string &replacement,
                        const std::string &extraArgs) {
    std::string out;
    size_t pos = 0;
    while (pos < src.size()) {
        const size_t at = src.find(name, pos);
        if (at == std::string::npos) { out += src.substr(pos); break; }
        if (at > 0 && IdentChar(src[at - 1])) {
            out += src.substr(pos, at - pos + 1);
            pos = at + 1;
            continue;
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
        size_t depth = 0;
        size_t j = i;
        for (; j < src.size(); ++j) {
            if (src[j] == '(') ++depth;
            else if (src[j] == ')') { --depth; if (depth == 0) break; }
        }
        if (j >= src.size()) { out += src.substr(at + name.size()); return out; }
        out += src.substr(i, j - i);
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

std::string TranslateTypes(std::string s) {
    // Longest first so float4x4 is not rewritten through float4.
    static const std::pair<const char *, const char *> kTypes[] = {
        {"float4x4", "mat4"}, {"float3x3", "mat3"}, {"float2x2", "mat2"},
        {"half4x4", "mat4"},  {"half3x3", "mat3"},  {"half2x2", "mat2"},
        {"float4", "vec4"},   {"float3", "vec3"},   {"float2", "vec2"},
        {"half4", "vec4"},    {"half3", "vec3"},    {"half2", "vec2"},
        {"half", "float"},    {"fixed4", "vec4"},   {"fixed3", "vec3"},
        {"fixed2", "vec2"},   {"fixed", "float"},   {"int4", "ivec4"},
        {"int3", "ivec3"},    {"int2", "ivec2"},    {"bool4", "bvec4"},
        {"bool3", "bvec3"},   {"bool2", "bvec2"},
    };
    for (const auto &t : kTypes) s = ReplaceWord(s, t.first, t.second);
    return s;
}

// HLSL implicitly promotes integer literals in float expressions (e.g.
// `(1.0 - steps) / 2`), while ESSL 1.00 rejects mixed float/int arithmetic.
// Convert integer tokens outside array subscripts to float literals. Array
// indices (weights[0]) and identifiers containing digits (float3) stay intact.
std::string FloatifyIntegerLiterals(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 16);
    int bracket = 0;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '[') { ++bracket; out += c; ++i; continue; }
        if (c == ']') { if (bracket > 0) --bracket; out += c; ++i; continue; }
        if (bracket == 0 && std::isdigit(static_cast<unsigned char>(c)) &&
            (i == 0 || (!IdentChar(s[i - 1]) && s[i - 1] != '.'))) {
            size_t j = i;
            while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
            if (j >= s.size() || (!IdentChar(s[j]) && s[j] != '.')) {
                out += s.substr(i, j - i);
                out += ".0";
                i = j;
                continue;
            }
        }
        out += c;
        ++i;
    }
    return out;
}

// Map HLSL sampler aliases to sampler2D uniform names. Explicit
// `sampler S = sampler_state { texture = <T>; }` associations win over the
// conventional samplerFore/Back/Mask/User names.
std::string MapSamplers(std::string s,
                        const std::map<std::string, std::string> &aliases) {
    std::vector<std::pair<std::string, std::string>> list(aliases.begin(), aliases.end());
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
        return a.first.size() > b.first.size();
    });
    for (const auto &a : list) s = ReplaceWord(s, a.first, a.second);
    return s;
}

std::string TranslateCode(const std::string &src,
                          const std::map<std::string, std::string> &aliases) {
    std::string s = MapSamplers(src, aliases);
    s = ReplaceCall(s, "tex2D", "texture2D", "");
    s = TranslateTypes(s);
    s = ReplaceCall(s, "saturate", "clamp", ", 0.0, 1.0");
    s = ReplaceCall(s, "lerp", "mix", "");
    s = ReplaceCall(s, "frac", "fract", "");
    s = ReplaceCall(s, "fmod", "mod", "");
    s = ReplaceCall(s, "atan2", "atan", "");
    s = ReplaceCall(s, "rsqrt", "inversesqrt", "");
    return FloatifyIntegerLiterals(s);
}

size_t MatchPair(const std::string &s, size_t open, char o, char c) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == o) ++depth;
        else if (s[i] == c) { if (--depth == 0) return i; }
    }
    return std::string::npos;
}

std::string GlslType(const std::string &t) {
    if (t == "float" || t == "half" || t == "fixed") return "float";
    if (t == "float2" || t == "half2" || t == "fixed2") return "vec2";
    if (t == "float3" || t == "half3" || t == "fixed3") return "vec3";
    if (t == "float4" || t == "half4" || t == "fixed4") return "vec4";
    if (t == "float2x2" || t == "half2x2") return "mat2";
    if (t == "float3x3" || t == "half3x3") return "mat3";
    if (t == "float4x4" || t == "half4x4") return "mat4";
    if (t == "int") return "int";
    if (t == "int2") return "ivec2";
    if (t == "int3") return "ivec3";
    if (t == "int4") return "ivec4";
    if (t == "bool") return "bool";
    if (t == "bool2") return "bvec2";
    if (t == "bool3") return "bvec3";
    if (t == "bool4") return "bvec4";
    return {};
}

std::vector<std::string> SplitParams(const std::string &params) {
    std::vector<std::string> out;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < params.size(); ++i) {
        if (params[i] == '(') ++depth;
        else if (params[i] == ')') { if (depth > 0) --depth; }
        else if (params[i] == ',' && depth == 0) {
            out.push_back(Trim(params.substr(start, i - start)));
            start = i + 1;
        }
    }
    out.push_back(Trim(params.substr(start)));
    return out;
}

std::string LastIdentifier(const std::string &s, size_t *start = nullptr) {
    size_t i = s.size();
    while (i > 0 && std::isspace(static_cast<unsigned char>(s[i - 1]))) --i;
    size_t end = i;
    while (i > 0 && IdentChar(s[i - 1])) --i;
    if (start) *start = i;
    return s.substr(i, end - i);
}

struct Entry {
    bool found = false;
    std::string return_type;
    std::string params;
    std::string body;
};

struct EntryCode {
    std::string code;
    std::set<std::string> used_textures;
};

bool BuildEntry(const Entry &entry, const std::map<std::string, std::string> &aliases,
                EntryCode &result, std::string &error) {
    const std::string ret = Trim(entry.return_type);
    const bool is_void = StartsWithWord(ret, 0, "void");
    if (!is_void) {
        if (TranslateTypes(ret) != "vec4") {
            error = "unsupported ps return type: " + ret;
            return false;
        }
    }
    struct Input { std::string name, semantic; };
    std::vector<Input> inputs;
    std::string outVar;
    for (const auto &p : SplitParams(entry.params)) {
        if (p.empty()) continue;
        std::string decl = p;
        std::string semantic;
        const size_t colon = p.find(':');
        if (colon != std::string::npos) {
            decl = Trim(p.substr(0, colon));
            semantic = Trim(p.substr(colon + 1));
        }
        bool is_out = false;
        if (StartsWithWord(decl, 0, "out")) {
            is_out = true;
            decl = Trim(decl.substr(3));
        } else if (StartsWithWord(decl, 0, "inout")) {
            error = "unsupported ps inout parameter: " + p;
            return false;
        } else if (StartsWithWord(decl, 0, "in")) {
            decl = Trim(decl.substr(2));
        }
        size_t nameStart = 0;
        const std::string name = LastIdentifier(decl, &nameStart);
        if (name.empty()) {
            error = "unsupported ps parameter: " + p;
            return false;
        }
        const std::string hlslType = Trim(decl.substr(0, nameStart));
        const std::string glslType = GlslType(hlslType);
        if (is_out) {
            if (glslType != "vec4") {
                error = "unsupported out parameter type: " + hlslType;
                return false;
            }
            if (!outVar.empty()) {
                error = "multiple out parameters in ps entry";
                return false;
            }
            outVar = name;
        } else if (glslType == "vec2") {
            inputs.push_back({name, semantic});
        } else {
            error = "unsupported ps parameter: " + p;
            return false;
        }
    }
    if (inputs.size() > 2) {
        error = "ps entry has more than two UV inputs";
        return false;
    }
    if (is_void && outVar.empty()) {
        error = "void ps entry has no out COLOR0 parameter";
        return false;
    }
    if (!is_void && entry.body.find("return") == std::string::npos) {
        error = "return-style ps entry has no return statement";
        return false;
    }
    const bool multi = inputs.size() > 1;
    std::string code = "void main() {\n";
    for (size_t i = 0; i < inputs.size(); ++i) {
        std::string varying;
        if (!multi) {
            // Vertex shader sets both varyings to the quad UV; old single-UV
            // shaders were historically bound to resultCoord1.
            varying = "resultCoord1";
        } else if (inputs[i].semantic.find("TEXCOORD1") != std::string::npos) {
            varying = "resultCoord1";
        } else if (inputs[i].semantic.find("TEXCOORD0") != std::string::npos) {
            varying = "resultCoord0";
        } else {
            varying = i == 0 ? "resultCoord0" : "resultCoord1";
        }
        code += "    vec2 " + inputs[i].name + " = " + varying + ";\n";
    }
    if (!outVar.empty()) code += "    vec4 " + outVar + ";\n";
    std::string body = TranslateCode(entry.body, aliases);
    if (!is_void) {
        // Rewrite only the entry's returns, never helper functions.
        body = std::regex_replace(body, std::regex(R"(\breturn\b)"), "gl_FragColor =");
    }
    code += body;
    code += "\n";
    if (is_void) code += "    gl_FragColor = " + outVar + ";\n";
    code += "}\n";
    result.code = code;
    std::regex used_re(R"(texture2D\s*\(\s*([A-Za-z_]\w*))");
    for (std::sregex_iterator it(code.begin(), code.end(), used_re), end;
         it != end; ++it)
        result.used_textures.insert((*it)[1].str());
    return true;
}

bool ValidateGlsl(const std::string &glsl, std::string &error) {
    struct Bad { const char *pattern; const char *why; };
    static const Bad bad[] = {
        {R"(\bsampler_state\b)", "sampler_state"},
        {R"(\btechnique\b)", "technique block"},
        {R"(\btex2D\b)", "tex2D"},
        {R"(\bregister\s*\()", "register(...)"},
        {R"(\b(?:Texture2D|SamplerState|cbuffer|SV_TARGET)\b)", "DX11 HLSL construct"},
        {R"(:\s*(?:TEXCOORD|COLOR|POSITION)\d*\b)", "HLSL semantic"},
        {R"(\b(?:half|fixed)[234]?\b)", "HLSL scalar type"},
        {R"(\bfloat[234](?:x[234])?\b)", "HLSL vector type"},
        {R"(\bsampler\s+[A-Za-z_]\w*)", "HLSL sampler declaration"},
        {R"(\bvoid\s+vs\s*\()", "vertex shader entry"},
        {R"(\bout\s+(?:vec|float|half|fixed|int|bool)\w*\b)", "out parameter"},
    };
    for (const auto &b : bad) {
        if (std::regex_search(glsl, std::regex(b.pattern))) {
            error = std::string("unsupported construct remains after translation: ") + b.why;
            return false;
        }
    }
    int brace = 0, paren = 0, bracket = 0;
    for (char c : glsl) {
        if (c == '{') ++brace;
        else if (c == '}') --brace;
        else if (c == '(') ++paren;
        else if (c == ')') --paren;
        else if (c == '[') ++bracket;
        else if (c == ']') --bracket;
        if (brace < 0 || paren < 0 || bracket < 0) {
            error = "translated shader has unbalanced delimiters";
            return false;
        }
    }
    if (brace != 0 || paren != 0 || bracket != 0) {
        error = "translated shader has unbalanced delimiters";
        return false;
    }
    if (glsl.find("void main()") == std::string::npos) {
        error = "translated shader has no void main() entry";
        return false;
    }
    return true;
}

bool TranslateParsed(const std::string &source, HlslKind kind, std::string &out,
                     std::string &error) {
    std::string s = StripComments(source);
    std::map<std::string, std::string> aliases = {
        {"samplerFore", "textureFore"},
        {"samplerBack", "textureBack"},
        {"samplerMask", "textureMask"},
        {"samplerUser", "textureUser"},
    };
    if (kind == HlslKind::RegisterFx) {
        // `sampler2D name : register(sN);` -> `uniform sampler2D name;`
        s = std::regex_replace(
            s, std::regex(R"((\w+)\s+(\w+)\s*:\s*register\s*\(\s*\w+\s*\)\s*;)"),
            "uniform $1 $2;");
        s = std::regex_replace(s, std::regex(R"(\s*:\s*register\s*\(\s*\w+\s*\))"), "");
    }

    std::vector<std::string> uniform_lines, const_lines, helpers;
    std::set<std::string> declared_names;
    std::set<std::string> declared_samplers;
    std::set<std::string> legacy_textures;
    Entry entry;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i >= n) break;
        if (s[i] == ';') { ++i; continue; }

        // `sampler name = sampler_state { texture = <textureName>; ... };`
        if (StartsWithWord(s, i, "sampler")) {
            const size_t b = s.find('{', i);
            const size_t semi = s.find(';', i);
            const size_t state = s.find("sampler_state", i);
            if (b != std::string::npos && state != std::string::npos &&
                state < b && (semi == std::string::npos || b < semi)) {
                size_t p = i + 7;
                while (p < n && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
                size_t a = p;
                while (p < n && IdentChar(s[p])) ++p;
                const std::string alias = s.substr(a, p - a);
                if (alias.empty()) {
                    error = "malformed sampler_state declaration";
                    return false;
                }
                const size_t close = MatchPair(s, b, '{', '}');
                if (close == std::string::npos) {
                    error = "unbalanced sampler_state block";
                    return false;
                }
                const std::string body = s.substr(b + 1, close - b - 1);
                std::smatch m;
                static const std::regex assoc(
                    R"(texture\s*=\s*<\s*([A-Za-z_]\w*)\s*>)");
                if (!std::regex_search(body, m, assoc)) {
                    error = "sampler_state has no texture = <name> association: " + alias;
                    return false;
                }
                aliases[alias] = m[1].str();
                i = close + 1;
                while (i < n && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
                if (i < n && s[i] == ';') ++i;
                continue;
            }
        }
        if (StartsWithWord(s, i, "technique")) {
            const size_t b = s.find('{', i);
            if (b == std::string::npos) {
                error = "technique block has no body";
                return false;
            }
            const size_t close = MatchPair(s, b, '{', '}');
            if (close == std::string::npos) {
                error = "unbalanced technique block";
                return false;
            }
            i = close + 1;
            if (i < n && s[i] == ';') ++i;
            continue;
        }
        if (StartsWithWord(s, i, "struct")) {
            error = "HLSL struct declarations are not supported";
            return false;
        }

        // Find the top-level `;` or `{` that ends this statement/header.
        size_t j = i;
        int pdepth = 0;
        size_t semi = std::string::npos, brace = std::string::npos;
        for (; j < n; ++j) {
            const char c = s[j];
            if (c == '(') ++pdepth;
            else if (c == ')') { if (pdepth > 0) --pdepth; }
            else if (pdepth == 0 && c == ';') { semi = j; break; }
            else if (pdepth == 0 && c == '{') { brace = j; break; }
        }
        if (semi == std::string::npos && brace == std::string::npos) {
            error = "unterminated top-level declaration";
            return false;
        }
        if (semi != std::string::npos) {
            const std::string stmt = Trim(s.substr(i, semi - i));
            i = semi + 1;
            if (stmt.empty()) continue;
            if (StartsWithWord(stmt, 0, "texture")) {
                std::smatch m;
                static const std::regex tex_re(R"(^texture\s+([A-Za-z_]\w*)\s*$)");
                if (!std::regex_match(stmt, m, tex_re)) {
                    error = "malformed texture declaration: " + stmt;
                    return false;
                }
                legacy_textures.insert(m[1].str());
                continue;
            }
            if (StartsWithWord(stmt, 0, "uniform")) {
                const std::string line = TranslateCode(stmt, aliases);
                uniform_lines.push_back(line + ";");
                std::smatch m;
                static const std::regex name_re(
                    R"(\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*$)");
                if (std::regex_search(line, m, name_re)) {
                    declared_names.insert(m[1].str());
                    if (line.find("sampler2D") != std::string::npos)
                        declared_samplers.insert(m[1].str());
                }
                continue;
            }
            if (StartsWithWord(stmt, 0, "const")) {
                const std::string line = TranslateCode(stmt, aliases);
                const_lines.push_back(line + ";");
                std::smatch m;
                static const std::regex cname_re(
                    R"(\bconst\s+\w+\s+([A-Za-z_]\w*))");
                if (std::regex_search(line, m, cname_re)) declared_names.insert(m[1].str());
                continue;
            }
            std::smatch m;
            static const std::regex global_re(
                R"(^(float|half|fixed|int|bool|float[234](?:x[234])?|half[234]|fixed[234]|int[234]|bool[234])\s+([A-Za-z_]\w*)\s*(\[[^\]]*\])?$)");
            if (!std::regex_match(stmt, m, global_re)) {
                error = "unsupported top-level declaration: " + stmt;
                return false;
            }
            const std::string glsl = GlslType(m[1].str());
            if (glsl.empty()) {
                error = "unsupported global type: " + m[1].str();
                return false;
            }
            const std::string name = m[2].str();
            const std::string array = m[3].str();
            uniform_lines.push_back("uniform " + glsl + " " + name + array + ";");
            declared_names.insert(name);
            continue;
        }

        // Function or other brace block.
        const std::string header = Trim(s.substr(i, brace - i));
        const size_t close = MatchPair(s, brace, '{', '}');
        if (close == std::string::npos) {
            error = "unbalanced brace block";
            return false;
        }
        const std::string body = s.substr(brace + 1, close - brace - 1);
        const size_t lp = header.find('(');
        if (lp == std::string::npos) {
            error = "unsupported top-level block: " + header.substr(0, 48);
            return false;
        }
        size_t ne = lp;
        while (ne > 0 && std::isspace(static_cast<unsigned char>(header[ne - 1]))) --ne;
        size_t ns = ne;
        while (ns > 0 && IdentChar(header[ns - 1])) --ns;
        const std::string fname = header.substr(ns, ne - ns);
        const size_t rp = MatchPair(header, lp, '(', ')');
        if (rp == std::string::npos) {
            error = "unbalanced parameter list in " + fname;
            return false;
        }
        if (fname == "ps") {
            if (entry.found) {
                error = "multiple ps entry points";
                return false;
            }
            entry.found = true;
            entry.return_type = Trim(header.substr(0, ns));
            entry.params = header.substr(lp + 1, rp - lp - 1);
            entry.body = body;
        } else if (fname == "vs") {
            // The engine supplies its own vertex shader; drop the D3D9 wrapper.
        } else {
            const std::string helperHeader = TranslateCode(header.substr(0, rp + 1), aliases);
            helpers.push_back(helperHeader + " {" + TranslateCode(body, aliases) + "}\n");
        }
        i = close + 1;
    }

    if (!entry.found) {
        error = "no ps entry point found";
        return false;
    }
    EntryCode ec;
    if (!BuildEntry(entry, aliases, ec, error)) return false;

    std::set<std::string> used = ec.used_textures;
    for (const auto &h : helpers) {
        static const std::regex used_re(R"(texture2D\s*\(\s*([A-Za-z_]\w*))");
        for (std::sregex_iterator it(h.begin(), h.end(), used_re), end;
             it != end; ++it)
            used.insert((*it)[1].str());
    }
    std::set<std::string> sampler_names = legacy_textures;
    for (const auto &t : used) sampler_names.insert(t);
    for (const auto &name : sampler_names) {
        if (!declared_samplers.count(name)) {
            uniform_lines.push_back("uniform sampler2D " + name + ";");
            declared_samplers.insert(name);
        }
    }

    // Older register-style sources sometimes reference the engine's standard
    // parameters without declaring them. Add the two safe ABI fallbacks; any
    // other undeclared identifier is left for a clear GLSL compile diagnostic.
    std::string all_code = ec.code;
    for (const auto &h : helpers) all_code += h;
    const auto uses = [&](const char *word) {
        return std::regex_search(all_code, std::regex(std::string("\\b") + word + "\\b"));
    };
    if (uses("colorMultiply") && !declared_names.count("colorMultiply")) {
        uniform_lines.push_back("uniform vec3 colorMultiply;");
        declared_names.insert("colorMultiply");
    }
    if (uses("alpha") && !declared_names.count("alpha")) {
        uniform_lines.push_back("uniform float alpha;");
        declared_names.insert("alpha");
    }

    std::string result;
    result += "#ifdef GL_FRAGMENT_PRECISION_HIGH\n";
    result += "precision highp float;\n";
    result += "#else\n";
    result += "precision mediump float;\n";
    result += "#endif\n";
    result += "varying vec2 resultCoord0;\n";
    result += "varying vec2 resultCoord1;\n";
    for (const auto &u : uniform_lines) result += u + "\n";
    for (const auto &c : const_lines) result += c + "\n";
    for (const auto &h : helpers) result += h;
    result += ec.code;
    if (!ValidateGlsl(result, error)) return false;
    out = std::move(result);
    return true;
}

} // namespace

HlslKind ClassifyHlsl(const std::string &source) {
    const std::string s = StripComments(source);
    if (std::regex_search(s, std::regex(R"(\b(?:Texture2D|SamplerState|cbuffer|SV_TARGET)\b)")) ||
        s.find(".Sample(") != std::string::npos)
        return HlslKind::Dx11;
    if (s.find("sampler_state") != std::string::npos ||
        std::regex_search(s, std::regex(R"(\btechnique\b)")) ||
        std::regex_search(s, std::regex(R"(\bvoid\s+ps\s*\()")) ||
        std::regex_search(s, std::regex(R"(\btexture\s+[A-Za-z_]\w*\s*;)")))
        return HlslKind::LegacyFx;
    if (s.find("register(") != std::string::npos ||
        s.find(" register ") != std::string::npos ||
        std::regex_search(s, std::regex(R"(\b(?:float4|half4|vec4)\s+ps\s*\()")))
        return HlslKind::RegisterFx;
    return HlslKind::None;
}

bool LooksLikeHlsl(const std::string &source) {
    return ClassifyHlsl(source) != HlslKind::None;
}

bool TranslateHlslToGlsl(const std::string &source, std::string &out,
                         std::string &error) {
    const HlslKind kind = ClassifyHlsl(source);
    if (kind == HlslKind::None) {
        error = "source is not a recognized HLSL shader";
        return false;
    }
    if (kind == HlslKind::Dx11) {
        error = "DX11 HLSL (Texture2D/SamplerState/cbuffer) is not supported; "
                "legacy D3D9 FX or register-style shaders are expected";
        return false;
    }
    out.clear();
    error.clear();
    return TranslateParsed(source, kind, out, error);
}

std::string TranslateHlslToGlsl(const std::string &source) {
    std::string out, error;
    if (!TranslateHlslToGlsl(source, out, error)) return {};
    return out;
}

} // namespace artc
