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

struct HlslStructField {
    std::string name;
    std::string type;
    std::string semantic;
    std::string varying;
    bool position = false;
};

struct HlslStruct {
    std::string name;
    std::vector<HlslStructField> fields;
};

struct RawHelper {
    std::string header;
    std::string body;
};

// Shared scalar/vector declaration check for top-level globals and cbuffer
// members. Matrices and arrays are accepted only in the shapes the GLSL
// backend can declare as uniforms.
bool ParsePlainDeclaration(const std::string &stmt, std::string &glsl,
                           std::string &name, std::string &array,
                           std::string &error, const char *what) {
    static const std::regex decl_re(
        R"(^(float|half|fixed|int|bool|float[234](?:x[234])?|half[234]|fixed[234]|int[234]|bool[234])\s+([A-Za-z_]\w*)\s*(\[[^\]]*\])?$)");
    std::smatch m;
    if (!std::regex_match(stmt, m, decl_re)) {
        error = std::string("unsupported ") + what + ": " + stmt;
        return false;
    }
    glsl = GlslType(m[1].str());
    if (glsl.empty()) {
        error = std::string("unsupported ") + what + " type: " + m[1].str();
        return false;
    }
    name = m[2].str();
    array = m[3].str();
    return true;
}

bool ParseStructDeclaration(const std::string &s, size_t &i,
                            std::map<std::string, HlslStruct> &structs,
                            std::string &error) {
    const size_t b = s.find('{', i);
    if (b == std::string::npos) {
        error = "HLSL struct declaration has no body";
        return false;
    }
    const std::string header = Trim(s.substr(i, b - i));
    std::smatch hm;
    static const std::regex header_re(R"(^struct\s+([A-Za-z_]\w*)$)");
    if (!std::regex_match(header, hm, header_re)) {
        error = "malformed HLSL struct declaration: " + header;
        return false;
    }
    const size_t close = MatchPair(s, b, '{', '}');
    if (close == std::string::npos) {
        error = "unbalanced HLSL struct block";
        return false;
    }
    const std::string body = s.substr(b + 1, close - b - 1);
    HlslStruct info;
    info.name = hm[1].str();
    size_t start = 0;
    for (size_t p = 0; p <= body.size(); ++p) {
        if (p != body.size() && body[p] != ';') continue;
        const std::string member = Trim(body.substr(start, p - start));
        start = p + 1;
        if (member.empty()) continue;
        if (member.find('{') != std::string::npos ||
            member.find('}') != std::string::npos ||
            member.find('(') != std::string::npos) {
            error = "unsupported HLSL struct member: " + member;
            return false;
        }
        std::smatch fm;
        static const std::regex field_re(
            R"(^(float|half|fixed)([234])\s+([A-Za-z_]\w*)\s*:\s*(SV_POSITION|TEXCOORD\d+)$)");
        if (!std::regex_match(member, fm, field_re)) {
            error = "unsupported HLSL struct member: " + member;
            return false;
        }
        HlslStructField field;
        field.name = fm[3].str();
        field.type = fm[1].str() + fm[2].str();
        field.semantic = fm[4].str();
        if (field.semantic == "SV_POSITION") {
            if (field.type != "float4") {
                error = "unsupported SV_POSITION field type: " + field.type;
                return false;
            }
            field.position = true;
        } else if (field.semantic == "TEXCOORD0" || field.semantic == "TEXCOORD1") {
            if (field.type != "float2") {
                error = "unsupported " + field.semantic + " field type: " + field.type;
                return false;
            }
            field.varying = field.semantic == "TEXCOORD0" ? "resultCoord0"
                                                            : "resultCoord1";
        } else {
            error = "unsupported HLSL struct semantic: " + field.semantic;
            return false;
        }
        for (const auto &existing : info.fields) {
            if (existing.name == field.name) {
                error = "duplicate HLSL struct field: " + field.name;
                return false;
            }
        }
        info.fields.push_back(field);
    }
    if (info.fields.empty()) {
        error = "HLSL struct has no supported fields: " + info.name;
        return false;
    }
    if (structs.count(info.name)) {
        error = "duplicate HLSL struct declaration: " + info.name;
        return false;
    }
    structs[info.name] = info;
    i = close + 1;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    if (i < s.size() && s[i] == ';') ++i;
    return true;
}

bool ParseCbufferDeclaration(const std::string &s, size_t &i,
                             std::vector<std::string> &uniform_lines,
                             std::set<std::string> &declared_names,
                             std::string &error) {
    const size_t b = s.find('{', i);
    const size_t semi = s.find(';', i);
    if (b == std::string::npos) {
        error = "cbuffer block has no body";
        return false;
    }
    if (semi != std::string::npos && semi < b) {
        error = "malformed cbuffer declaration";
        return false;
    }
    const std::string header = Trim(s.substr(i, b - i));
    static const std::regex header_re(
        R"(^cbuffer\s+[A-Za-z_]\w*(?:\s*:\s*register\s*\(\s*b\d+\s*(?:,\s*space\d+\s*)?\))?$)");
    if (!std::regex_match(header, header_re)) {
        error = "malformed cbuffer declaration: " + header;
        return false;
    }
    const size_t close = MatchPair(s, b, '{', '}');
    if (close == std::string::npos) {
        error = "unbalanced cbuffer block";
        return false;
    }
    const std::string body = s.substr(b + 1, close - b - 1);
    size_t start = 0;
    for (size_t p = 0; p <= body.size(); ++p) {
        if (p != body.size() && body[p] != ';') continue;
        const std::string member = Trim(body.substr(start, p - start));
        start = p + 1;
        if (member.empty()) continue;
        if (member.find('{') != std::string::npos ||
            member.find('}') != std::string::npos ||
            member.find('(') != std::string::npos) {
            error = "unsupported cbuffer member: " + member;
            return false;
        }
        std::string glsl, name, array;
        if (!ParsePlainDeclaration(member, glsl, name, array, error, "cbuffer member"))
            return false;
        if (!declared_names.insert(name).second) {
            error = "duplicate uniform name: " + name;
            return false;
        }
        uniform_lines.push_back("uniform " + glsl + " " + name + array + ";");
    }
    i = close + 1;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    if (i < s.size() && s[i] == ';') ++i;
    return true;
}

// DX11 `texture.Sample(sampler, uv)` -> `texture2D(texture, uv)`. The receiver
// must be a declared Texture2D and the first argument a declared SamplerState;
// each texture must be used solely as the first argument of texture2D().
bool RewriteSamples(const std::string &src,
                    const std::set<std::string> &textures,
                    const std::set<std::string> &samplers, std::string &out,
                    std::string &error) {
    out.clear();
    size_t pos = 0;
    while (pos < src.size()) {
        const size_t dot = src.find('.', pos);
        if (dot == std::string::npos) {
            out += src.substr(pos);
            break;
        }
        size_t rs = dot;
        while (rs > pos && std::isspace(static_cast<unsigned char>(src[rs - 1]))) --rs;
        const size_t re = rs;
        while (rs > pos && IdentChar(src[rs - 1])) --rs;
        const std::string recv = src.substr(rs, re - rs);
        size_t m = dot + 1;
        while (m < src.size() && std::isspace(static_cast<unsigned char>(src[m]))) ++m;
        size_t me = m;
        while (me < src.size() && IdentChar(src[me])) ++me;
        const std::string method = src.substr(m, me - m);
        if (method == "Sample") {
            if (recv.empty() || !textures.count(recv)) {
                error = "Sample() receiver is not a declared Texture2D: " +
                        (recv.empty() ? std::string("?") : recv);
                return false;
            }
            size_t lp = me;
            while (lp < src.size() && std::isspace(static_cast<unsigned char>(src[lp]))) ++lp;
            if (lp >= src.size() || src[lp] != '(') {
                error = "malformed Sample() call on " + recv;
                return false;
            }
            const size_t rp = MatchPair(src, lp, '(', ')');
            if (rp == std::string::npos) {
                error = "unbalanced Sample() call on " + recv;
                return false;
            }
            const auto args = SplitParams(src.substr(lp + 1, rp - lp - 1));
            if (args.size() != 2) {
                error = "Sample() expects a sampler and a coordinate";
                return false;
            }
            const std::string samplerName = Trim(args[0]);
            if (!samplers.count(samplerName)) {
                error = "Sample() uses an undeclared SamplerState: " + samplerName;
                return false;
            }
            out += src.substr(pos, rs - pos);
            out += "texture2D(" + recv + ", " + args[1] + ")";
            pos = rp + 1;
            continue;
        }
        if (!recv.empty() && textures.count(recv)) {
            error = "unsupported DX11 texture method: " +
                    (method.empty() ? std::string("?") : method);
            return false;
        }
        out += src.substr(pos, dot + 1 - pos);
        pos = dot + 1;
    }
    return true;
}

// Replace `entryInstance.field` with the engine varying for TEXCOORD0/1.
// Using the SV_POSITION field, passing the struct as a value or writing to an
// input field is rejected instead of yielding invalid GLSL.
bool RewriteStructAccesses(const std::string &body, const std::string &instance,
                           const HlslStruct &info, std::string &out,
                           std::string &error) {
    out.clear();
    if (instance.empty()) {
        out = body;
        return true;
    }
    const size_t n = body.size();
    size_t pos = 0;
    while (pos < n) {
        size_t at = body.find(instance, pos);
        while (at != std::string::npos &&
               ((at > 0 && IdentChar(body[at - 1])) ||
                (at + instance.size() < n && IdentChar(body[at + instance.size()])))) {
            at = body.find(instance, at + 1);
        }
        if (at == std::string::npos) {
            out += body.substr(pos);
            break;
        }
        out += body.substr(pos, at - pos);
        size_t i = at + instance.size();
        while (i < n && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
        if (i >= n || body[i] != '.') {
            error = "entry uses struct parameter '" + instance + "' as a value";
            return false;
        }
        ++i;
        while (i < n && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
        const size_t fs = i;
        while (i < n && IdentChar(body[i])) ++i;
        const std::string field = body.substr(fs, i - fs);
        const HlslStructField *found = nullptr;
        for (const auto &f : info.fields) {
            if (f.name == field) { found = &f; break; }
        }
        if (!found) {
            error = "unknown field '" + field + "' on struct " + info.name;
            return false;
        }
        if (found->position || found->varying.empty()) {
            error = "SV_POSITION field '" + field + "' cannot be used by the fragment entry";
            return false;
        }
        size_t k = i;
        while (k < n && std::isspace(static_cast<unsigned char>(body[k]))) ++k;
        bool assignment = false;
        if (k < n) {
            if (body[k] == '=' && (k + 1 >= n || body[k + 1] != '=')) assignment = true;
            if ((body[k] == '+' || body[k] == '-' || body[k] == '*' || body[k] == '/' ||
                 body[k] == '%' || body[k] == '&' || body[k] == '|' || body[k] == '^') &&
                k + 1 < n && body[k + 1] == '=') assignment = true;
            if (body[k] == '+' && k + 1 < n && body[k + 1] == '+') assignment = true;
            if (body[k] == '-' && k + 1 < n && body[k + 1] == '-') assignment = true;
        }
        if (!assignment) {
            size_t b = at;
            while (b > 0 && std::isspace(static_cast<unsigned char>(body[b - 1]))) --b;
            if (b >= 2 && ((body[b - 1] == '+' && body[b - 2] == '+') ||
                           (body[b - 1] == '-' && body[b - 2] == '-')))
                assignment = true;
        }
        if (assignment) {
            error = "entry writes to input field '" + field + "'";
            return false;
        }
        out += found->varying;
        pos = i;
    }
    return true;
}

// Rewrite the entry's `return <expr>;` into `gl_FragColor = <expr>;`. Helper
// functions keep their own returns because only the entry body is passed here.
bool RewriteEntryReturns(const std::string &body, std::string &out,
                         std::string &error) {
    out.clear();
    const size_t n = body.size();
    size_t pos = 0;
    int returns = 0;
    while (pos < n) {
        size_t at = body.find("return", pos);
        while (at != std::string::npos &&
               ((at > 0 && IdentChar(body[at - 1])) ||
                (at + 6 < n && IdentChar(body[at + 6])))) {
            at = body.find("return", at + 1);
        }
        if (at == std::string::npos) {
            out += body.substr(pos);
            break;
        }
        out += body.substr(pos, at - pos);
        size_t i = at + 6;
        while (i < n && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
        if (i >= n) {
            error = "entry return statement is unterminated";
            return false;
        }
        if (body[i] == ';') {
            error = "return-style ps entry has a bare return without a value";
            return false;
        }
        int paren = 0, bracket = 0, brace = 0;
        size_t j = i;
        for (; j < n; ++j) {
            const char c = body[j];
            if (c == '(') ++paren;
            else if (c == ')') { if (paren > 0) --paren; }
            else if (c == '[') ++bracket;
            else if (c == ']') { if (bracket > 0) --bracket; }
            else if (c == '{') ++brace;
            else if (c == '}') {
                if (brace == 0) {
                    error = "entry return statement is missing ';'";
                    return false;
                }
                --brace;
            } else if (c == ';' && paren == 0 && bracket == 0 && brace == 0) {
                break;
            }
        }
        if (j >= n) {
            error = "entry return statement is missing ';'";
            return false;
        }
        const std::string expr = Trim(body.substr(i, j - i));
        if (expr.empty()) {
            error = "entry return has no value";
            return false;
        }
        out += "gl_FragColor = " + expr;
        ++returns;
        pos = j;
    }
    if (returns == 0) {
        error = "return-style ps entry has no return statement";
        return false;
    }
    return true;
}

bool BuildEntry(const Entry &entry, const std::map<std::string, std::string> &aliases,
                const std::map<std::string, HlslStruct> &structs,
                const std::set<std::string> &dx11_textures,
                const std::set<std::string> &dx11_samplers, bool dx11,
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
    std::string structInstance;
    const HlslStruct *structInfo = nullptr;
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
        if (!is_out && dx11) {
            const auto sit = structs.find(hlslType);
            if (sit != structs.end()) {
                if (!structInstance.empty()) {
                    error = "entry has more than one struct parameter";
                    return false;
                }
                structInstance = name;
                structInfo = &sit->second;
                continue;
            }
        }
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
            if (dx11 && semantic.find("TEXCOORD0") == std::string::npos &&
                semantic.find("TEXCOORD1") == std::string::npos) {
                error = "unsupported DX11 entry parameter semantic: " +
                        (semantic.empty() ? std::string("(none)") : semantic);
                return false;
            }
            inputs.push_back({name, semantic});
        } else {
            error = "unsupported ps parameter: " + p;
            return false;
        }
    }
    if (!structInstance.empty() && !inputs.empty()) {
        error = "entry mixes a struct parameter with direct parameters";
        return false;
    }
    if (inputs.size() > 2) {
        error = "ps entry has more than two UV inputs";
        return false;
    }
    if (is_void && outVar.empty()) {
        error = "void ps entry has no out COLOR0 parameter";
        return false;
    }
    const bool multi = inputs.size() > 1;
    std::string code = "void main() {\n";
    for (size_t i = 0; i < inputs.size(); ++i) {
        std::string varying;
        const bool has0 = inputs[i].semantic.find("TEXCOORD0") != std::string::npos;
        const bool has1 = inputs[i].semantic.find("TEXCOORD1") != std::string::npos;
        if (dx11) {
            varying = has0 ? "resultCoord0" : "resultCoord1";
        } else if (!multi) {
            // Vertex shader sets both varyings to the quad UV; old single-UV
            // shaders were historically bound to resultCoord1.
            varying = "resultCoord1";
        } else if (has1) {
            varying = "resultCoord1";
        } else if (has0) {
            varying = "resultCoord0";
        } else {
            varying = i == 0 ? "resultCoord0" : "resultCoord1";
        }
        code += "    vec2 " + inputs[i].name + " = " + varying + ";\n";
    }
    if (!outVar.empty()) code += "    vec4 " + outVar + ";\n";
    std::string body = entry.body;
    if (!structInstance.empty() && structInfo) {
        std::string mapped;
        if (!RewriteStructAccesses(body, structInstance, *structInfo, mapped, error))
            return false;
        body = mapped;
    }
    if (dx11) {
        std::string rewritten;
        if (!RewriteSamples(body, dx11_textures, dx11_samplers, rewritten, error))
            return false;
        body = rewritten;
    }
    body = TranslateCode(body, aliases);
    if (!is_void) {
        // Rewrite only the entry's returns, never helper functions.
        std::string rewritten;
        if (!RewriteEntryReturns(body, rewritten, error)) return false;
        body = rewritten;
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

bool ValidateGlsl(const std::string &glsl,
                  const std::set<std::string> &struct_names,
                  const std::set<std::string> &dx11_samplers,
                  const std::set<std::string> &dx11_textures,
                  std::string &error) {
    struct Bad { const char *pattern; const char *why; };
    static const Bad bad[] = {
        {R"(\bsampler_state\b)", "sampler_state"},
        {R"(\btechnique\b)", "technique block"},
        {R"(\b(?:tex2D|tex2Dlod|tex2Dbias|texCUBE|tex3D|tex1D)\w*\b)", "HLSL texture function"},
        {R"(\bmul\s*\()", "mul()"},
        {R"(\bregister\s*\()", "register(...)"},
        {R"(\b(?:Texture2D|Texture3D|TextureCube|Texture1D|SamplerState|SamplerComparisonState|cbuffer|tbuffer|StructuredBuffer|ByteAddressBuffer|RWTexture\w*)\b)", "DX11 HLSL construct"},
        {R"(\bSV_[A-Za-z_]\w*\b)", "HLSL system-value semantic"},
        {R"(:\s*(?:TEXCOORD|COLOR|POSITION)\d*\b)", "HLSL semantic"},
        {R"(\.\s*texCoord[01]\b)", "HLSL struct coordinate access"},
        {R"(\.\s*Sample\w*\s*\()", "DX11 Sample() method"},
        {R"(\b(?:half|fixed)[234]?\b)", "HLSL scalar type"},
        {R"(\bfloat[234](?:x[234])?\b)", "HLSL vector type"},
        {R"(\bsampler\s+[A-Za-z_]\w*)", "HLSL sampler declaration"},
        {R"(\bvoid\s+vs\s*\()", "vertex shader entry"},
        {R"(\bout\s+(?:vec|float|half|fixed|int|bool)\w*\b)", "out parameter"},
        {R"(#\s*(?:include|define|undef|pragma)\b)", "preprocessor directive"},
        {R"(\bstruct\b)", "struct declaration"},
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
    if (glsl.find("gl_FragColor") == std::string::npos) {
        error = "translated shader never writes gl_FragColor";
        return false;
    }
    for (const auto &name : struct_names) {
        if (std::regex_search(glsl, std::regex("\\b" + name + "\\b"))) {
            error = "HLSL struct type remains after translation: " + name;
            return false;
        }
    }
    for (const auto &name : dx11_samplers) {
        if (std::regex_search(glsl, std::regex("\\b" + name + "\\b"))) {
            error = "DX11 SamplerState is used outside Sample(): " + name;
            return false;
        }
    }
    for (const auto &name : dx11_textures) {
        const std::regex re("\\b" + name + "\\b");
        for (std::sregex_iterator it(glsl.begin(), glsl.end(), re), end;
             it != end; ++it) {
            size_t k = static_cast<size_t>(it->position());
            size_t t = k;
            while (t > 0 && std::isspace(static_cast<unsigned char>(glsl[t - 1]))) --t;
            size_t e = t;
            bool call = false;
            if (t > 0 && glsl[t - 1] == '(') {
                e = t - 1;
                call = true;
            }
            while (e > 0 && std::isspace(static_cast<unsigned char>(glsl[e - 1]))) --e;
            size_t b = e;
            while (b > 0 && IdentChar(glsl[b - 1])) --b;
            const std::string prev = glsl.substr(b, e - b);
            if ((call && prev != "texture2D") ||
                (!call && prev != "sampler2D")) {
                error = "DX11 texture is used outside Sample(): " + name;
                return false;
            }
        }
    }
    return true;
}

bool TranslateParsed(const std::string &source, HlslKind kind, std::string &out,
                     std::string &error) {
    std::string s = StripComments(source);
    std::map<std::string, std::string> aliases;
    if (kind != HlslKind::Dx11) {
        aliases = {
            {"samplerFore", "textureFore"},
            {"samplerBack", "textureBack"},
            {"samplerMask", "textureMask"},
            {"samplerUser", "textureUser"},
        };
    }
    if (kind == HlslKind::RegisterFx) {
        // `sampler2D name : register(sN);` -> `uniform sampler2D name;`
        s = std::regex_replace(
            s, std::regex(R"((\w+)\s+(\w+)\s*:\s*register\s*\(\s*\w+\s*\)\s*;)"),
            "uniform $1 $2;");
        s = std::regex_replace(s, std::regex(R"(\s*:\s*register\s*\(\s*\w+\s*\))"), "");
    }

    std::vector<std::string> uniform_lines, const_lines, helpers;
    std::vector<RawHelper> raw_helpers;
    std::set<std::string> declared_names;
    std::set<std::string> declared_samplers;
    std::set<std::string> legacy_textures;
    std::set<std::string> dx11_textures, dx11_samplers;
    std::map<std::string, HlslStruct> structs;
    Entry entry;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i >= n) break;
        if (s[i] == ';') { ++i; continue; }

        if (kind == HlslKind::Dx11) {
            if (StartsWithWord(s, i, "cbuffer")) {
                if (!ParseCbufferDeclaration(s, i, uniform_lines, declared_names, error))
                    return false;
                continue;
            }
            if (StartsWithWord(s, i, "SamplerState")) {
                const size_t semi = s.find(';', i);
                const size_t b = s.find('{', i);
                if (semi == std::string::npos ||
                    (b != std::string::npos && b < semi)) {
                    error = "malformed SamplerState declaration";
                    return false;
                }
                const std::string stmt = Trim(s.substr(i, semi - i));
                static const std::regex sampler_re(
                    R"(^SamplerState\s+([A-Za-z_]\w*)(?:\s*:\s*register\s*\(\s*s\d+\s*(?:,\s*space\d+\s*)?\))?$)");
                std::smatch m;
                if (!std::regex_match(stmt, m, sampler_re)) {
                    error = "malformed SamplerState declaration: " + stmt;
                    return false;
                }
                const std::string name = m[1].str();
                if (!dx11_samplers.insert(name).second || declared_names.count(name)) {
                    error = "duplicate DX11 sampler name: " + name;
                    return false;
                }
                // Sampler states are consumed by Sample() rewriting; ESSL 1.00
                // selects filtering from texture parameters, so no uniform is
                // emitted for the state object itself.
                i = semi + 1;
                continue;
            }
            if (StartsWithWord(s, i, "Texture2D")) {
                const size_t semi = s.find(';', i);
                const size_t b = s.find('{', i);
                if (semi == std::string::npos ||
                    (b != std::string::npos && b < semi)) {
                    error = "malformed Texture2D declaration";
                    return false;
                }
                const std::string stmt = Trim(s.substr(i, semi - i));
                static const std::regex texture_re(
                    R"(^Texture2D\s+([A-Za-z_]\w*)(?:\s*:\s*register\s*\(\s*t\d+\s*(?:,\s*space\d+\s*)?\))?$)");
                std::smatch m;
                if (!std::regex_match(stmt, m, texture_re)) {
                    error = "malformed Texture2D declaration: " + stmt;
                    return false;
                }
                const std::string name = m[1].str();
                if (!dx11_textures.insert(name).second || dx11_samplers.count(name) ||
                    !declared_names.insert(name).second) {
                    error = "duplicate DX11 texture name: " + name;
                    return false;
                }
                uniform_lines.push_back("uniform sampler2D " + name + ";");
                declared_samplers.insert(name);
                i = semi + 1;
                continue;
            }
            if (StartsWithWord(s, i, "struct")) {
                if (!ParseStructDeclaration(s, i, structs, error)) return false;
                continue;
            }
        }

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
            std::string glsl, name, array;
            if (!ParsePlainDeclaration(stmt, glsl, name, array, error,
                                       "top-level declaration"))
                return false;
            if (kind == HlslKind::Dx11 && declared_names.count(name)) {
                error = "duplicate uniform name: " + name;
                return false;
            }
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
        if (fname == "ps" || (kind == HlslKind::Dx11 && fname == "main")) {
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
            raw_helpers.push_back({header.substr(0, rp + 1), body});
        }
        i = close + 1;
    }

    if (!entry.found) {
        error = kind == HlslKind::Dx11 ? "no ps/main entry point found"
                                       : "no ps entry point found";
        return false;
    }
    // Function bodies are translated after the whole translation unit has
    // been scanned so DX11 Sample() calls can see every Texture2D/SamplerState
    // declaration regardless of declaration order.
    for (const auto &raw : raw_helpers) {
        std::string helperBody = raw.body;
        if (kind == HlslKind::Dx11) {
            std::string rewritten;
            if (!RewriteSamples(helperBody, dx11_textures, dx11_samplers, rewritten, error))
                return false;
            helperBody = rewritten;
        }
        const std::string helperHeader = TranslateCode(raw.header, aliases);
        helpers.push_back(helperHeader + " {" + TranslateCode(helperBody, aliases) + "}\n");
    }
    EntryCode ec;
    if (!BuildEntry(entry, aliases, structs, dx11_textures, dx11_samplers,
                    kind == HlslKind::Dx11, ec, error))
        return false;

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
    std::set<std::string> struct_names;
    for (const auto &s : structs) struct_names.insert(s.first);
    if (!ValidateGlsl(result, struct_names, dx11_samplers, dx11_textures, error))
        return false;
    out = std::move(result);
    return true;
}

} // namespace

HlslKind ClassifyHlsl(const std::string &source) {
    const std::string s = StripComments(source);
    if (std::regex_search(s, std::regex(R"(\b(?:Texture2D|Texture3D|TextureCube|Texture1D|SamplerState|SamplerComparisonState|cbuffer|tbuffer|StructuredBuffer|ByteAddressBuffer|RWTexture\w*|SV_[A-Za-z_]\w*)\b)")) ||
        std::regex_search(s, std::regex(R"(\.\s*Sample\w*\s*\()")))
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
