// Pixel-exact guard for rasterising and compositing. The UI modernization must never change
// what a page looks like, so fixed PDFs are rasterised and composited in several modes and the
// RGBA bytes are hashed.
//
// Covered: simple CMYK model, CMYK soft proof (deterministic synthetic table standing in for an
// ICC profile), spot plates, solo / hidden plates, the TAC highlight, overprint fixtures
// (the engine renders overprint into the separations; die-line and black-text fixtures), and a
// Before/After pair (original vs. the file produced by a colour-replacement rule, which is what
// the live preview shows).
//
// If MuPDF or the compositor changes on purpose, regenerate the constants with
//   render_golden_test --print
// and review the change like any other behaviour change.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "CmykDisplay.h"
#include "ColorReplace.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"

using namespace pdffix;

namespace {

uint64_t fnv1a(const std::vector<uint8_t>& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

// rgb = (1-0.8c, 1-0.9m, 1-0.1y) * (1-0.9k): a deterministic stand-in for an ICC profile.
std::shared_ptr<const CmykDisplayTransform> syntheticTransform() {
    const int grid = 9;
    std::vector<float> table;
    for (int c = 0; c < grid; ++c)
        for (int m = 0; m < grid; ++m)
            for (int y = 0; y < grid; ++y)
                for (int k = 0; k < grid; ++k) {
                    const float f = 1.f / (grid - 1), kk = 1.f - k * f * 0.9f;
                    table.push_back((1.f - c * f * 0.8f) * kk);
                    table.push_back((1.f - m * f * 0.9f) * kk);
                    table.push_back((1.f - y * f * 0.1f) * kk);
                }
    return CmykDisplayTransform::fromTable(std::move(table), grid, "synthetic");
}

enum class Mode { All, SoloMagenta, NoBlack, NoSpots, TacHighlight };

struct Case {
    const char* name;
    const char* file;      // relative to testdata; empty = use `afterOf`
    bool profiled;
    Mode mode;
    uint64_t expected;
};

bool render(const std::string& path, PageSeparation* page) {
    PdfSeparationEngine engine;
    std::string error;
    if (!engine.loadDocument(path, &error) || !engine.extractPage(0, 800, page, &error)) {
        std::fprintf(stderr, "cannot render %s: %s\n", path.c_str(), error.c_str());
        return false;
    }
    return true;
}

bool compositeHash(const PageSeparation& page, bool profiled, Mode mode,
                   const CmykDisplayTransform* transform, uint64_t* hash) {
    std::vector<PlateState> states(page.planes.size());
    switch (mode) {
        case Mode::SoloMagenta:
            if (states.size() > 1) states[1].solo = true;
            break;
        case Mode::NoBlack:
            if (states.size() > 3) states[3].visible = false;
            break;
        case Mode::NoSpots:
            for (size_t i = 4; i < states.size(); ++i) states[i].visible = false;
            break;
        default:
            break;
    }
    CompositeOptions options;
    if (profiled) options.cmykTransform = transform;
    if (mode == Mode::TacHighlight) {
        options.highlightStrength = 1.f;
        options.tacThresholdPercent = 300.f;
    }
    const auto styles = makePlateStyles(page, states);
    std::vector<uint8_t> out(static_cast<size_t>(page.widthPx) * page.heightPx * 4);
    if (!compositeRgba(page, styles, options, out.data(), static_cast<size_t>(page.widthPx) * 4))
        return false;
    *hash = fnv1a(out);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const bool print = argc > 1 && std::strcmp(argv[1], "--print") == 0;
    const std::string dir = PDFFIX_TESTDATA_DIR;
    const auto transform = syntheticTransform();

    // Fixture + mode matrix. `expected` values are the Phase 0 baseline.
    const Case cases[] = {
        {"spot_simple_all", "cmyk_spot_test.pdf", false, Mode::All, 0x867cf8e54cae162dull},
        {"spot_simple_solo_magenta", "cmyk_spot_test.pdf", false, Mode::SoloMagenta, 0x9eada3841a879694ull},
        {"spot_simple_no_black", "cmyk_spot_test.pdf", false, Mode::NoBlack, 0xe64453b6f707643bull},
        {"spot_simple_tac", "cmyk_spot_test.pdf", false, Mode::TacHighlight, 0x42bfe828f9da1bf4ull},
        {"spot_proof_all", "cmyk_spot_test.pdf", true, Mode::All, 0x4624269cccdcb143ull},
        {"spot_proof_no_spots", "cmyk_spot_test.pdf", true, Mode::NoSpots, 0x56c78b251a4d75c5ull},
        {"spot_proof_solo_magenta", "cmyk_spot_test.pdf", true, Mode::SoloMagenta, 0xb310231d6029a9d5ull},
        // Overprint fixtures (die-line spot overprint, black text knock-out / overprint modes).
        {"overprint_dieline_simple", "diecut_overprint.pdf", false, Mode::All, 0xa151360abd6ca2d5ull},
        {"overprint_dieline_proof", "diecut_overprint.pdf", true, Mode::All, 0xa151360abd6ca2d5ull},
        {"overprint_black_modes_simple", "phase3_black_modes.pdf", false, Mode::All, 0xeb95515db7a08af4ull},
        {"overprint_black_modes_proof", "phase3_black_modes.pdf", true, Mode::All, 0x41ba5b3563e99934ull},
        {"overprint_black_overlap_proof", "phase3_black_overlap.pdf", true, Mode::All, 0x90450a054bc527acull},
        {"spot_mirror_edges_simple", "bleed_fix_mirror_spot.pdf", false, Mode::All, 0x0b7124fbdf11c558ull},
    };

    int failures = 0;
    const auto report = [&](const char* name, uint64_t hash, uint64_t expected) {
        if (print) {
            std::printf("        {\"%s\", ... 0x%016llxull},\n", name, static_cast<unsigned long long>(hash));
        } else if (hash != expected) {
            std::fprintf(stderr, "FAIL %s: hash %016llx, expected %016llx\n", name,
                         static_cast<unsigned long long>(hash), static_cast<unsigned long long>(expected));
            ++failures;
        }
    };

    for (const Case& c : cases) {
        PageSeparation page;
        uint64_t hash = 0;
        if (!render(dir + "/" + c.file, &page) ||
            !compositeHash(page, c.profiled, c.mode, transform.get(), &hash)) {
            std::fprintf(stderr, "FAIL %s: render or composite failed\n", c.name);
            ++failures;
            continue;
        }
        report(c.name, hash, c.expected);
    }

    // Before / After: the "After" file is what the live preview renders for a pending
    // "convert all spots to CMYK" rule. Both sides are hashed, simple and soft-proofed.
    {
        namespace fs = std::filesystem;
        const fs::path out = fs::temp_directory_path() / "librexpress_golden_after.pdf";
        std::error_code ec;
        fs::remove(out, ec);
        ReplaceRule rule;
        rule.mode = ReplaceRule::Mode::ConvertToCmyk;
        rule.anySpot = true;
        ReplaceStats stats;
        std::string error;
        PageSeparation before, after;
        uint64_t hash = 0;
        if (!replaceColorsInFile(dir + "/cmyk_spot_test.pdf", out.string(), {rule}, -1, &stats, &error) ||
            !render(out.string(), &after) || !render(dir + "/cmyk_spot_test.pdf", &before)) {
            std::fprintf(stderr, "FAIL before/after: %s\n", error.c_str());
            ++failures;
        } else {
            struct Pair { const char* name; const PageSeparation* page; bool profiled; uint64_t expected; };
            const Pair pairs[] = {
                {"before_after_before_proof", &before, true, 0x4624269cccdcb143ull},
                {"before_after_after_simple", &after, false, 0x1fc97963b2a13c7aull},
                {"before_after_after_proof", &after, true, 0xb93e28db1fd6641full},
            };
            // After must really differ from Before (spots gone) and have fewer plates.
            if (after.planes.size() >= before.planes.size()) {
                std::fprintf(stderr, "FAIL before/after: After did not drop the spot plates\n");
                ++failures;
            }
            for (const Pair& p : pairs) {
                if (!compositeHash(*p.page, p.profiled, Mode::All, transform.get(), &hash)) {
                    ++failures;
                    continue;
                }
                report(p.name, hash, p.expected);
            }
        }
        fs::remove(out, ec);
    }

    if (!print && failures == 0) std::printf("render_golden_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
