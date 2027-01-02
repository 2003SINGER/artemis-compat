// glyph_atlas.h — persistent glyph coverage cache (GL-free).
//
// SetText's per-glyph rasterization (stbtt coverage → fill/outline coverage)
// is deterministic in (face id, glyph index, pixel scale, outline width), so
// cells are rasterized once and packed into fixed-size atlas pages that
// survive SetText calls. Repeat text — typewriter re-sets, message page
// flips, repeated UI strings — then costs no stbtt rasterization, no CPU
// compositing and (see the compositor) no GPU upload at all.
//
// Cells are deliberately *not* colored: the fill and outline colors are a
// draw-time property applied by the compositor's coverage shader, so the same
// glyph at the same scale/outline shares one cell across every color variant.
// Page pixels hold coverage only:
//   R = fill coverage, G = outline/edge coverage, A = fill + edge, B = 0.
// A therefore equals the alpha of the former pre-colored cells, and the
// compositor reconstructs straight-alpha RGB from the per-glyph colors.
//
// The GL side stays in the compositor: it uploads page pixels (a full-page
// glTexSubImage2D only when a page's generation advanced) and binds
// per-page textures at draw. Keeping this unit GL-free lets the cache be
// regression-tested without a context.
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

struct stbtt_fontinfo;

namespace artc {

class GlyphAtlas {
public:
    struct Key {
        int glyph = 0;             // font glyph index (face changes switch cells)
        float scale = 0;           // stbtt pixel scale (main or ruby)
        int outline = 0;           // outline radius in pixels
        // Kept so existing 5-field callers still compile and so a key records
        // the colors it was requested with; identity ignores both fields.
        uint32_t color = 0;        // fill 0xRRGGBB
        uint32_t outline_color = 0;
        // Face cache dimension. Added last so {glyph, scale, outline, color,
        // outline_color} keeps compiling unchanged; distinct faces never share
        // cells (glyph indices are face-local).
        int face = 0;
        // Identity = face + glyph + scale + outline only. Colors are applied
        // by the coverage shader at draw time, so a recolor is a cache hit.
        bool operator<(const Key &o) const {
            if (face != o.face) return face < o.face;
            if (glyph != o.glyph) return glyph < o.glyph;
            if (scale != o.scale) return scale < o.scale;
            if (outline != o.outline) return outline < o.outline;
            return false;
        }
    };
    struct Entry {
        size_t page = 0;           // index into Pages()
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        int w = 0, h = 0;          // cell size incl. outline padding
        int xoff = 0, yoff = 0;    // stbtt glyph offset within the cell
    };
    struct Page {
        static constexpr int kWidth = 1024, kHeight = 1024;
        std::vector<uint8_t> pixels;   // kWidth*kHeight*4 RGBA, CPU copy
        uint64_t generation = 0;       // bumped on every placement
        int cursor_x = 1, cursor_y = 1, row_h = 0;
    };

    // Returns the cell for the key, rasterizing + packing on a miss. Only the
    // identity fields (face/glyph/scale/outline) select a cell; color and
    // outline_color do not affect hit/miss or the stored pixels.
    // nullptr only when the cell cannot fit a page at all (the legacy
    // degenerate-width failure). A watermark eviction may have rebuilt the
    // cache first — the caller must re-resolve when WasReset() reports it.
    const Entry *Lookup(const stbtt_fontinfo *info, const Key &key);

    const std::vector<Page> &Pages() const { return pages_; }
    // True when the last Lookup triggered the page-watermark eviction.
    // Entry copies held before it (layer glyphs, uploaded textures) are
    // stale: callers must drop them and re-resolve.
    bool WasReset() const { return reset_; }
    void ClearReset() { reset_ = false; }
    // Font change / GL loss: drop entries and pages completely.
    void Invalidate();

    size_t Hits() const { return hits_; }
    size_t Misses() const { return misses_; }

private:
    void NewPage();

    // ~170 cells per 1024^2 page at typical 64x80 glyph boxes; six pages
    // keep pathological style diversity bounded while normal dialogue never
    // comes close. Reaching the watermark evicts everything and rebuilds.
    static constexpr size_t kMaxPages = 6;

    std::map<Key, Entry> cache_;
    std::vector<Page> pages_;
    size_t hits_ = 0, misses_ = 0;
    bool reset_ = false;
};

} // namespace artc
