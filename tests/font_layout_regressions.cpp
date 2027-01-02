// font_layout_regressions.cpp — font face fallback, atlas face identity and
// message-layer text-metrics accessor (all GL-free; the GL renderer's real
// layout is exercised by the GLES regression builds).
#include "render/compositor.h"
#include "render/glyph_atlas.h"
#include "stb_truetype.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef ARTC_TEST_DATA
#define ARTC_TEST_DATA "data"
#endif

namespace {
int g_failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}
bool SameList(const std::vector<std::string> &got,
              const std::vector<std::string> &want, const std::string &what) {
    if (got == want) return true;
    std::cerr << "FAIL: " << what << " (got";
    for (const auto &s : got) std::cerr << " '" << s << "'";
    std::cerr << ")\n";
    return false;
}
} // namespace

int main() {
    // ---- -medium / _medium fallback candidates -----------------------------
    // Core behavior: only the weight suffix changes; directory, family
    // casing, separator and extension are preserved. The suffix match is
    // case-insensitive.
    Check(SameList(artc::FontFallbackCandidates("font/sourcehansans-medium.otf"),
                   {"font/sourcehansans-regular.otf",
                    "font/sourcehansans-bold.otf"},
                   "dash medium falls back to regular then bold"),
          "dash medium candidates");
    Check(SameList(artc::FontFallbackCandidates("font/ui_medium.ttf"),
                   {"font/ui_regular.ttf", "font/ui_bold.ttf"},
                   "underscore medium falls back with underscore"),
          "underscore medium candidates");
    Check(SameList(artc::FontFallbackCandidates("dir/Foo_Medium.otf"),
                   {"dir/Foo_regular.otf", "dir/Foo_bold.otf"},
                   "mixed-case _Medium keeps family casing and separator"),
          "mixed-case medium candidates");
    Check(SameList(artc::FontFallbackCandidates("dir/Foo-MEDIUM.ttf"),
                   {"dir/Foo-regular.ttf", "dir/Foo-bold.ttf"},
                   "uppercase -MEDIUM matches the suffix case-insensitively"),
          "uppercase medium candidates");
    Check(SameList(artc::FontFallbackCandidates("font/foo-medium"),
                   {"font/foo-regular", "font/foo-bold"},
                   "extensionless medium face keeps no extension"),
          "extensionless medium candidates");
    Check(SameList(artc::FontFallbackCandidates("dir.v2/Foo_Medium.otf"),
                   {"dir.v2/Foo_regular.otf", "dir.v2/Foo_bold.otf"},
                   "a dotted directory name is not mistaken for an extension"),
          "dotted directory candidates");
    Check(SameList(artc::FontFallbackCandidates("font/story.otf"), {},
                   "non-medium face has no fallback"),
          "non-medium has no candidates");
    Check(SameList(artc::FontFallbackCandidates("font/medium.ttf"), {},
                   "bare 'medium' without a separator is not a weight suffix"),
          "bare medium has no candidates");
    Check(SameList(artc::FontFallbackCandidates("font/foo-mediumx.ttf"), {},
                   "non-suffix medium-like stem has no fallback"),
          "mediumx has no candidates");

    // ---- LoadFont candidate order: the primary face always comes first, so
    // an existing primary file never falls back -------------------------------
    Check(SameList(artc::FontLoadCandidates("font/ui_medium.ttf"),
                   {"font/ui_medium.ttf", "font/ui_regular.ttf",
                    "font/ui_bold.ttf"},
                   "load order is requested face then fallbacks"),
          "load candidate order");
    Check(SameList(artc::FontLoadCandidates("font/story.otf"),
                   {"font/story.otf"}, "non-medium load order is just the face"),
          "non-medium load candidate order");

    // ---- resolution probes in that order ------------------------------------
    {
        // Only the regular fallback exists -> it is selected.
        const auto onlyRegular = [](const std::string &p) {
            return p == "font/foo-regular.ttf";
        };
        Check(artc::ResolveFontFacePath("font/foo-medium.ttf", onlyRegular) ==
                  "font/foo-regular.ttf",
              "missing medium resolves to the regular fallback");
        // Only bold exists -> bold is the last resort.
        const auto onlyBold = [](const std::string &p) {
            return p == "font/foo-bold.ttf";
        };
        Check(artc::ResolveFontFacePath("font/foo-medium.ttf", onlyBold) ==
                  "font/foo-bold.ttf",
              "missing medium falls through to bold");
        // The primary file exists -> it wins even though fallbacks exist too.
        const auto all = [](const std::string &p) {
            return p == "font/foo-medium.ttf" || p == "font/foo-regular.ttf" ||
                   p == "font/foo-bold.ttf";
        };
        Check(artc::ResolveFontFacePath("font/foo-medium.ttf", all) ==
                  "font/foo-medium.ttf",
              "an existing primary face never falls back");
        // Nothing exists -> no path; the caller keeps its current face.
        const auto none = [](const std::string &) { return false; };
        Check(artc::ResolveFontFacePath("font/foo-medium.ttf", none).empty(),
              "no existing candidate resolves to empty");
        Check(artc::ResolveFontFacePath("font/story.otf", none).empty(),
              "missing non-medium face resolves to empty");
        // The chosen primary is verified before the fallbacks are probed, so
        // an existing primary stops the search (probe order is observable).
        int probes = 0;
        std::string last;
        artc::ResolveFontFacePath("font/foo-medium.ttf",
                                  [&](const std::string &p) {
                                      ++probes;
                                      last = p;
                                      return p == "font/foo-medium.ttf";
                                  });
        Check(probes == 1 && last == "font/foo-medium.ttf",
              "existing primary is the first and only probe");
    }

    // ---- GlyphAtlas key: face participates in identity, colors do not ------
    {
        artc::GlyphAtlas::Key legacy{7, 0.5f, 2, 0xffffff, 0x000000};
        Check(legacy.face == 0, "5-field key initializes face 0");
        artc::GlyphAtlas::Key a{7, 0.5f, 2, 0xffffff, 0x000000, 3};
        artc::GlyphAtlas::Key b{7, 0.5f, 2, 0x112233, 0x445566, 3};
        Check(!(a < b) && !(b < a),
              "key identity ignores fill and outline colors");
        artc::GlyphAtlas::Key otherFace{7, 0.5f, 2, 0xffffff, 0x000000, 4};
        Check((a < otherFace) != (otherFace < a),
              "key identity distinguishes faces");
        artc::GlyphAtlas::Key otherScale{7, 0.25f, 2, 0xffffff, 0x000000, 3};
        Check((a < otherScale) != (otherScale < a),
              "key identity distinguishes scales");
    }

    // ---- GlyphAtlas face dimension: same glyph under two faces places two
    // cells; recoloring either face still hits its own cell -------------------
    {
        std::ifstream file(std::string(ARTC_TEST_DATA) + "/rectangle.ttf",
                           std::ios::binary);
        Check(bool(file), "open synthetic font");
        if (!file) return 1;
        std::vector<unsigned char> font{std::istreambuf_iterator<char>(file), {}};
        stbtt_fontinfo info;
        const int offset = stbtt_GetFontOffsetForIndex(font.data(), 0);
        Check(offset >= 0, "font offset");
        if (offset < 0 || !stbtt_InitFont(&info, font.data(), offset)) {
            std::cerr << "FAIL: stbtt_InitFont\n";
            return 1;
        }
        const int glyph_a = stbtt_FindGlyphIndex(&info, 'A');
        Check(glyph_a > 0, "glyph index for 'A'");
        const float s32 = stbtt_ScaleForMappingEmToPixels(&info, 32.0f);

        artc::GlyphAtlas atlas;
        const auto *face0 =
            atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 0});
        const auto *face1 =
            atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 1});
        Check(face0 != nullptr && face1 != nullptr, "both faces place cells");
        Check(face0 != face1, "different faces never share an atlas cell");
        Check(atlas.Misses() == 2, "each face's first lookup is a miss");
        Check(atlas.Lookup(&info, {glyph_a, s32, 0, 0xff0000, 0x00ff00, 1}) ==
                  face1,
              "face-1 recolor reuses the face-1 cell");
        Check(atlas.Lookup(&info, {glyph_a, s32, 0, 0xff0000, 0x00ff00, 0}) ==
                  face0,
              "face-0 recolor reuses the face-0 cell");
        Check(atlas.Hits() == 2 && atlas.Misses() == 2,
              "recolors are hits and never add misses");
        // Both cells are on the same page and must not overlap.
        Check(face0->page == face1->page, "face cells share the current page");
        Check(face0->u1 <= face1->u0 || face1->u1 <= face0->u0 ||
                  face0->v1 <= face1->v0 || face1->v1 <= face0->v0,
              "face cells are packed disjointly");
    }

    // ---- TextMetricsForLayer: missing/cleared/text-less layers report
    // invalid and reset the output so callers can fall back ------------------
    {
        artc::Compositor c;
        artc::TextMetrics m;
        m.width = 123; m.height = 456; m.line_width = 789; m.valid = true;
        Check(!c.TextMetricsForLayer("msg", &m), "missing layer is invalid");
        Check(m.valid == false && m.width == 0 && m.height == 0 &&
                  m.line_width == 0,
              "invalid query resets the metrics output");
        Check(!c.TextMetricsForLayer("msg", nullptr),
              "null output is rejected without crashing");
        Check(!c.TextMetricsForLayer("", &m), "empty id is invalid");
        // Real layout metrics require the GL renderer (a headless host mock
        // has no layout and keeps TextMetricsForLayer invalid); this target is
        // deliberately context-free, so only the invalid contract is checked.

        // InvalidateFontCache must be safe with no GL context/initialization
        // (and idempotent): restoreFontCache and test hosts call it directly.
        c.InvalidateFontCache();
        c.InvalidateFontCache();
        Check(!c.FontReady(), "cache invalidation before Init leaves no font");
        Check(!c.TextMetricsForLayer("msg", &m),
              "cache invalidation before Init keeps metrics invalid");
        Check(m.valid == false, "invalid metrics after cache invalidation");
    }

    if (g_failures == 0) std::cout << "font_layout_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
