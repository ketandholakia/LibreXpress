// Phase 4 diagnostic: print plate pixel values around the bleed-strip boundaries
// of a mirrored page to explain small compare differences.
// Usage: phase4_pixel_probe <pdf> <1-based page>
#include "PdfSeparationEngine.h"
#include "PageGeometry.h"
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const int page1 = std::atoi(argv[2]);
    pdffix::PdfSeparationEngine engine;
    std::string error;
    if (!engine.loadDocument(argv[1], &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    const int page = page1 - 1;
    pdffix::PageGeometry geometry;
    if (!engine.pageGeometry(page, &geometry, &error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    const float scale = 2.f;
    pdffix::PageSeparation render;
    if (!engine.extractRegion(page, 0.f, 0.f, geometry.cropWidthPt, geometry.cropHeightPt,
                              scale, &render, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::printf("render %dx%d planes:", render.widthPx, render.heightPx);
    for (const auto& p : render.planes) std::printf(" %s", p.name.c_str());
    std::printf("\n");
    if (render.planes.empty()) return 1;
    const auto& pixels = render.planes.back().pixels;  // last plane (spot or black)
    const int w = render.widthPx;
    auto at = [&](int x, int y) { return pixels[static_cast<size_t>(y) * w + x]; };
    std::printf("row y=100, x=395..%d:", w - 1);
    for (int x = 395; x < w; ++x) std::printf(" %d", at(x, 100));
    std::printf("\n");
    std::printf("row y=100, x=0..20:");
    for (int x = 0; x <= 20; ++x) std::printf(" %d", at(x, 100));
    std::printf("\n");
    std::printf("col x=100, y=395..%d:", render.heightPx - 1);
    for (int y = 395; y < render.heightPx; ++y) std::printf(" %d", at(100, y));
    std::printf("\n");
    std::printf("col x=100, y=0..20:");
    for (int y = 0; y <= 20; ++y) std::printf(" %d", at(100, y));
    std::printf("\n");
    // First differing column/row pair between the right strip and the flipped
    // inside strip, to locate the mismatch exactly.
    int diffs = 0;
    for (int y = 0; y < 400 && diffs < 8; ++y)
        for (int i = 0; i < 17; ++i) {
            const int srcX = 400 + i, tgtX = 417 + i, flipped = 416 - i + 400;
            if (at(srcX, y) != at(tgtX, y) || at(flipped, y) != at(tgtX, y)) {
                std::printf("right-strip mismatch y=%d i=%d src(x=%d)=%d flip=%d tgt(x=%d)=%d\n",
                            y, i, srcX, at(srcX, y), at(flipped, y), tgtX, at(tgtX, y));
                ++diffs;
                break;
            }
        }
    return 0;
}
