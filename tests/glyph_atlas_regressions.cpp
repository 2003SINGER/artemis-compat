// glyph_atlas_regressions.cpp — persistent glyph coverage cache behavior.
//
// Uses the synthetic rectangle-glyph font fixture (tests/data/rectangle.ttf,
// see generate_font.py): 'A' is a solid 600×700 box, so coverage and pixel
// placement are exactly predictable. No commercial font data.
//
// Cells are color-free: page pixels carry coverage only (R = fill, G =
// outline/edge, A = fill + edge, B = 0). Fill/outline colors are a draw-time
// property, so recoloring the same face/glyph/scale/outline must hit the same
// cell while a different face must place a new one.

#include "render/glyph_atlas.h"
#include "stb_truetype.h"

#include <cmath>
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
} // namespace

int main() {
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

    // Key.scale is the stbtt font-unit → pixel scale (what SetText gets from
    // stbtt_ScaleForMappingEmToPixels), not the point size.
    const float s32 = stbtt_ScaleForMappingEmToPixels(&info, 32.0f);
    const float s48 = stbtt_ScaleForMappingEmToPixels(&info, 48.0f);

    artc::GlyphAtlas atlas;

    // ---- miss then hit: the same key resolves the same entry, no re-raster ----
    const size_t m0 = atlas.Misses(), h0 = atlas.Hits();
    const artc::GlyphAtlas::Entry *e1 =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0});
    Check(e1 != nullptr, "first lookup places a cell");
    if (!e1) return 1;
    Check(atlas.Misses() == m0 + 1, "first lookup is a miss");
    const artc::GlyphAtlas::Entry *e1b =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0});
    Check(e1b == e1, "repeat lookup returns the same entry");
    Check(atlas.Hits() == h0 + 1, "repeat lookup is a hit");
    Check(atlas.Misses() == m0 + 1, "repeat lookup adds no miss");
    Check(e1->w > 0 && e1->h > 0, "'A' cell has extent");

    // ---- color is not part of cell identity: a recolor hits the same cell and
    // only asks the draw-time shader to use different colors ----
    {
        const size_t hits = atlas.Hits(), misses = atlas.Misses();
        const artc::GlyphAtlas::Entry *recolor =
            atlas.Lookup(&info, {glyph_a, s32, 0, 0xff0000, 0});
        Check(recolor == e1, "fill recoloring hits the same cell");
        Check(atlas.Hits() == hits + 1, "recolor lookup counts as a hit");
        Check(atlas.Misses() == misses, "recolor lookup adds no miss");
        const auto *recolor2 =
            atlas.Lookup(&info, {glyph_a, s32, 0, 0x00ff00, 0x0000ff});
        Check(recolor2 == e1, "fill + outline recoloring hits the same cell");
        Check(atlas.Hits() == hits + 2, "second recolor is a hit");
        Check(atlas.Misses() == misses, "second recolor adds no miss");
    }

    // ---- page pixels hold coverage, not color: R = fill, G = outline/edge,
    // A = fill + edge, B = 0 ----
    const int kPageW = artc::GlyphAtlas::Page::kWidth;
    const int kPageH = artc::GlyphAtlas::Page::kHeight;
    auto cellOrigin = [](const artc::GlyphAtlas::Entry *e) {
        return std::pair<int, int>{
            static_cast<int>(std::lround(e->u0 * kPageW)),
            static_cast<int>(std::lround(e->v0 * kPageH))};
    };
    struct Coverage {
        size_t rCovered = 0;    // R > 0
        size_t rSolid = 0;      // R > 250
        size_t aCovered = 0;    // A > 0
        size_t aSolid = 0;      // A > 250
        size_t gCovered = 0;    // G > 0
        size_t gStrong = 0;     // G > 200
        size_t bNonZero = 0;
        size_t aNotSum = 0;     // A != R + G
        size_t edgeRing = 0;    // R == 0 && G > 200 && A > 200
        size_t solidFill = 0;   // R > 250 && G == 0 && A > 250
    };
    auto coverage = [&](const artc::GlyphAtlas::Entry *e) {
        Coverage cov;
        const auto &page = atlas.Pages()[e->page];
        const auto [px, py] = cellOrigin(e);
        for (int y = 0; y < e->h; ++y)
            for (int x = 0; x < e->w; ++x) {
                const size_t off =
                    (static_cast<size_t>(py + y) * kPageW + px + x) * 4;
                const unsigned r = page.pixels[off + 0];
                const unsigned g = page.pixels[off + 1];
                const unsigned b = page.pixels[off + 2];
                const unsigned a = page.pixels[off + 3];
                if (r > 0) ++cov.rCovered;
                if (r > 250) ++cov.rSolid;
                if (a > 0) ++cov.aCovered;
                if (a > 250) ++cov.aSolid;
                if (g > 0) ++cov.gCovered;
                if (g > 200) ++cov.gStrong;
                if (b != 0) ++cov.bNonZero;
                if (a != r + g) ++cov.aNotSum;
                if (r == 0 && g > 200 && a > 200) ++cov.edgeRing;
                if (r > 250 && g == 0 && a > 250) ++cov.solidFill;
            }
        return cov;
    };

    {
        const Coverage cov = coverage(e1);
        Check(cov.rSolid > 0, "fill coverage is stored in R (solid box → R > 250)");
        Check(cov.aSolid > 0, "alpha coverage is stored in A (solid box → A > 250)");
        Check(cov.gCovered == 0, "a no-outline cell has no G coverage");
        Check(cov.bNonZero == 0, "atlas cells store no color in B");
        Check(cov.aNotSum == 0, "A equals R + G for every cell pixel");
        Check(cov.solidFill > 0, "solid interior is fill-only coverage (G == 0)");
        Check(cov.aCovered == cov.rCovered,
              "without an outline, alpha coverage matches fill coverage");
    }

    // ---- outline variation is still a distinct cell, and its ring is stored
    // as edge coverage in G (no black pixels baked into the page) ----
    const size_t missesBeforeOutline = atlas.Misses();
    const artc::GlyphAtlas::Entry *outline =
        atlas.Lookup(&info, {glyph_a, s32, 2, 0xffffff, 0x000000});
    Check(outline != nullptr && outline != e1, "outline variant is a new cell");
    Check(atlas.Misses() == missesBeforeOutline + 1,
          "outline variant is a real miss");
    if (outline) {
        Check(outline->w == e1->w + 4 && outline->h == e1->h + 4,
              "outline padding widens the cell");
        const Coverage cov = coverage(outline);
        Check(cov.gCovered > 0, "outline ring is stored as G coverage");
        Check(cov.gStrong > 0, "outline ring has strong edge coverage");
        Check(cov.edgeRing > 0,
              "outline-only pixels carry R == 0, strong G and strong A");
        Check(cov.rSolid > 0 && cov.aSolid > 0,
              "outline cell still carries solid fill coverage");
        Check(cov.bNonZero == 0, "outline cell stores no color in B");
        Check(cov.aNotSum == 0, "outline cell A equals R + G");
    }
    {
        // Recoloring the outlined glyph (different fill and outline colors)
        // must hit the existing outlined cell, not place a colored copy.
        const size_t hits = atlas.Hits(), misses = atlas.Misses();
        const auto *outlineRecolor =
            atlas.Lookup(&info, {glyph_a, s32, 2, 0x123456, 0xabcdef});
        Check(outlineRecolor == outline,
              "outline + fill recoloring hits the outlined cell");
        Check(atlas.Hits() == hits + 1, "outline recolor counts as a hit");
        Check(atlas.Misses() == misses, "outline recolor adds no miss");
    }

    // ---- scale is part of cell identity ----
    const size_t missesBeforeScale = atlas.Misses();
    const artc::GlyphAtlas::Entry *bigger =
        atlas.Lookup(&info, {glyph_a, s48, 0, 0xffffff, 0});
    Check(bigger != nullptr && bigger != e1 && bigger->w > e1->w,
          "scale variant is a new, larger cell");
    Check(atlas.Misses() == missesBeforeScale + 1, "scale variant is a miss");

    // ---- face is part of cell identity (appended field; old 5-field keys
    // keep compiling and mean face 0) ----
    const size_t hitsBeforeFace = atlas.Hits(), missesBeforeFace = atlas.Misses();
    const artc::GlyphAtlas::Entry *face1 =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 1});
    Check(face1 != nullptr && face1 != e1,
          "a different face places a different cell");
    Check(atlas.Misses() == missesBeforeFace + 1, "face variant is a miss");
    const auto *face1Again =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0x00ff00, 0x0000ff, 1});
    Check(face1Again == face1,
          "the same face + recolor hits its own cell");
    Check(atlas.Hits() == hitsBeforeFace + 1, "face recolor counts as a hit");
    Check(atlas.Misses() == missesBeforeFace + 1, "face recolor adds no miss");

    // ---- cells on the same page do not overlap ----
    auto disjoint = [](const artc::GlyphAtlas::Entry *a,
                       const artc::GlyphAtlas::Entry *b) {
        return a->u1 <= b->u0 || b->u1 <= a->u0 || a->v1 <= b->v0 ||
               b->v1 <= a->v0;
    };
    Check(disjoint(e1, outline) && disjoint(e1, bigger) && disjoint(e1, face1) &&
              disjoint(outline, bigger) && disjoint(outline, face1) &&
              disjoint(bigger, face1),
          "packed cells are pairwise disjoint");

    // ---- page generation advances on placement only (hits, including
    // recolors, do not touch the page) ----
    {
        const uint64_t gen = atlas.Pages()[e1->page].generation;
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0}); // hit
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xff8800, 0x0044ff}); // recolor hit
        Check(atlas.Pages()[e1->page].generation == gen,
              "hit (and recolor hit) does not touch the page");
        atlas.Lookup(&info, {glyph_a, s32, 1, 0xffffff, 0}); // new placement
        Check(atlas.Pages()[e1->page].generation == gen + 1,
              "placement bumps the page generation");
    }

    // ---- invalidate drops everything; the next lookup re-rasterizes ----
    atlas.Invalidate();
    Check(atlas.Pages().empty(), "invalidate clears pages");
    Check(atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0}) != nullptr,
          "lookup after invalidate re-places");
    // Misses: e1, outline(2), bigger(48), face1, outline(1), post-invalidate.
    Check(atlas.Misses() == m0 + 6, "post-invalidate lookup is a miss");
    Check(!atlas.WasReset(), "manual invalidate is not an eviction");

    if (g_failures == 0) std::cout << "glyph_atlas_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
