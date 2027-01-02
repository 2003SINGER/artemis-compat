// Headless regressions for the GL-free layer pixel operations used by
// [lyc mask=] and [lyedit]. All images are synthetic RGBA8 buffers.
#include "render/compositor.h"
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {
void Check(bool ok, const char* why) {
    if (!ok) {
        std::cerr << why << '\n';
        std::exit(1);
    }
}
std::vector<uint8_t> Rgba(std::initializer_list<unsigned> values) {
    std::vector<uint8_t> out;
    for (unsigned v : values) out.push_back(static_cast<uint8_t>(v));
    return out;
}
bool Same(const std::vector<uint8_t>& a, std::initializer_list<unsigned> b) {
    if (a.size() != b.size()) return false;
    size_t i = 0;
    for (unsigned v : b) {
        if (a[i++] != static_cast<uint8_t>(v)) return false;
    }
    return true;
}
} // namespace

int main() {
    // ---- [lyc mask=] grayscale alpha-mask composition ----
    {
        std::vector<uint8_t> image = Rgba({
            255, 0, 0, 255,    0, 255, 0, 200,    0, 0, 255, 128,    10, 20, 30, 255});
        // Mask: white=keep, 128=half, 0=hide. Its G/B and alpha channels vary
        // so only the red (grayscale) channel may influence the result.
        const std::vector<uint8_t> mask = Rgba({
            255, 255, 255, 0,    128, 0, 0, 255,    0, 255, 255, 255,    255, 255, 255, 30});
        Check(artc::CompositeLayerMask(image, 4, 1, mask, 4, 1),
              "mask composition succeeds for same-size images");
        Check(Same(image, {255, 0, 0, 255,    0, 255, 0, 100,    0, 0, 255, 0,
                           10, 20, 30, 255}),
              "mask multiplies alpha by the red channel only and keeps RGB");
    }
    {
        std::vector<uint8_t> image = Rgba({1, 2, 3, 4, 5, 6, 7, 8});
        const std::vector<uint8_t> mask = Rgba({255, 255, 255, 255});
        const std::vector<uint8_t> before = image;
        Check(!artc::CompositeLayerMask(image, 2, 1, mask, 1, 1),
              "mask size mismatch is rejected");
        Check(image == before, "rejected mask leaves the image untouched");
        const std::vector<uint8_t> short_mask = Rgba({255, 255, 255});
        Check(!artc::CompositeLayerMask(image, 2, 1, short_mask, 2, 1),
              "malformed mask buffer is rejected");
        Check(image == before, "malformed mask leaves the image untouched");
    }

    // ---- [lyedit] CPU pixel modes ----
    {
        std::vector<uint8_t> p = Rgba({10, 200, 0, 128});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(p, 1, 1, "negative", "", none, 0, 0, 0, 0),
              "negative mode applies");
        Check(Same(p, {245, 55, 255, 128}), "negative inverts RGB and keeps alpha");
    }
    {
        std::vector<uint8_t> p = Rgba({255, 0, 0, 255,    0, 255, 0, 77,    0, 0, 255, 200,
                                       10, 20, 30, 128});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(p, 4, 1, "gray", "", none, 0, 0, 0, 0),
              "gray mode applies");
        Check(Same(p, {76, 76, 76, 255,    150, 150, 150, 77,    29, 29, 29, 200,
                       18, 18, 18, 128}),
              "gray uses the core luminance coefficients and preserves alpha");
    }
    {
        std::vector<uint8_t> white = Rgba({255, 255, 255, 255});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(white, 1, 1, "sepia", "", none, 0, 0, 0, 0),
              "sepia mode applies");
        Check(Same(white, {255, 255, 238, 255}),
              "sepia saturates the warm channels and truncates like the core");
        std::vector<uint8_t> mid = Rgba({200, 180, 160, 255});
        Check(artc::ApplyLayerEdit(mid, 1, 1, "sepia", "", none, 0, 0, 0, 0),
              "sepia applies to mid tones");
        Check(Same(mid, {247, 220, 171, 255}), "sepia mid tone matches the core matrix");
    }
    {
        std::vector<uint8_t> p = Rgba({250, 10, 0, 255});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(p, 1, 1, "add", "141414", none, 0, 0, 0, 0),
              "add mode applies RRGGBB");
        Check(Same(p, {255, 30, 20, 255}), "add saturates and keeps alpha");
        p = Rgba({250, 10, 0, 255});
        Check(artc::ApplyLayerEdit(p, 1, 1, "add", "80141414", none, 0, 0, 0, 0),
              "add mode accepts AARRGGBB");
        Check(Same(p, {255, 30, 20, 255}), "add ignores the color alpha byte");
        p = Rgba({250, 10, 0, 255});
        Check(artc::ApplyLayerEdit(p, 1, 1, "add", "", none, 0, 0, 0, 0),
              "add without a color is a neutral no-op");
        Check(Same(p, {250, 10, 0, 255}), "add default color leaves pixels unchanged");
    }
    {
        std::vector<uint8_t> p = Rgba({255, 128, 0, 255});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(p, 1, 1, "multiply", "80FFFF", none, 0, 0, 0, 0),
              "multiply mode applies");
        Check(Same(p, {128, 128, 0, 255}), "multiply scales each RGB channel by 255");
        p = Rgba({255, 128, 0, 255});
        Check(artc::ApplyLayerEdit(p, 1, 1, "multiply", "", none, 0, 0, 0, 0),
              "multiply without a color is a neutral no-op");
        Check(Same(p, {255, 128, 0, 255}), "multiply default color leaves pixels unchanged");
    }
    {
        std::vector<uint8_t> dst = Rgba({255, 0, 0, 255,    255, 0, 0, 255});
        const std::vector<uint8_t> overlay = Rgba({0, 255, 0, 128});
        Check(artc::ApplyLayerEdit(dst, 2, 1, "blend", "", overlay, 1, 1, 1, 0),
              "blend composites the overlay at its offset");
        Check(Same(dst, {255, 0, 0, 255,    127, 128, 0, 255}),
              "blend uses non-premultiplied src-over and clips to the destination");
        const std::vector<uint8_t> before = dst;
        Check(artc::ApplyLayerEdit(dst, 2, 1, "blend", "", overlay, 1, 1, 5, 5),
              "off-surface blend is an accepted no-op");
        Check(dst == before, "off-surface blend leaves pixels unchanged");
        Check(!artc::ApplyLayerEdit(dst, 2, 1, "blend", "", {}, 0, 0, 0, 0),
              "blend without an overlay is rejected");
        Check(dst == before, "missing overlay leaves pixels unchanged");
    }
    {
        std::vector<uint8_t> p = Rgba({9, 8, 7, 6});
        const std::vector<uint8_t> before = p;
        const std::vector<uint8_t> none;
        Check(!artc::ApplyLayerEdit(p, 1, 1, "sharpen", "", none, 0, 0, 0, 0),
              "unknown lyedit mode is rejected");
        Check(p == before, "unknown mode leaves pixels unchanged");
    }
    {
        // Repeated edits stack on the previous result, as in the core queue.
        std::vector<uint8_t> p = Rgba({255, 0, 0, 255,    0, 255, 0, 255,    0, 0, 255, 255});
        const std::vector<uint8_t> none;
        Check(artc::ApplyLayerEdit(p, 3, 1, "gray", "", none, 0, 0, 0, 0),
              "first stacked edit applies");
        Check(artc::ApplyLayerEdit(p, 3, 1, "negative", "", none, 0, 0, 0, 0),
              "second stacked edit applies");
        Check(Same(p, {179, 179, 179, 255,    105, 105, 105, 255,    226, 226, 226, 255}),
              "edits compose on the previous result");
    }

    std::cout << "layer_image_ops_regressions: ok\n";
    return 0;
}
