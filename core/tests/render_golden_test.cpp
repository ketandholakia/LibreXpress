// Pixel-exact guard for rasterising, colour management and compositing.
//
// Fixed PDFs are rasterised and composited in several modes and the RGBA bytes are hashed. The
// expected hashes live in testdata/golden/render_hashes.txt (data, not code) and are NEVER
// written by this program: `--print` only prints a candidate list and exits non-zero. See
// testdata/golden/README.md for the update policy.
//
// Covered: simple CMYK model; CMYK soft proof through a deterministic synthetic table AND through
// a real ICC profile (testdata/icc/artifex_cmyk_swop.icc, checksum-verified); spot plates; solo /
// hidden plates; TAC highlight; overprint fixtures; Before/After (the file a colour-replacement
// rule produces, i.e. what the live preview shows).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "CmykDisplay.h"
#include "ColorReplace.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"

using namespace pdffix;

namespace {

// --- SHA-256 (public-domain style reference implementation) ----------------
struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t length = 0;
    uint8_t buffer[64];
    size_t used = 0;
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) |
                   (uint32_t(p[4 * i + 2]) << 8) | uint32_t(p[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const uint8_t* p, size_t n) {
        length += n;
        while (n) {
            const size_t take = std::min(n, sizeof(buffer) - used);
            std::memcpy(buffer + used, p, take);
            used += take; p += take; n -= take;
            if (used == 64) { block(buffer); used = 0; }
        }
    }
    std::string hex() {
        const uint64_t bits = length * 8;
        const uint8_t pad = 0x80;
        update(&pad, 1);
        const uint8_t zero = 0;
        while (used != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (56 - 8 * i));
        update(len, 8);
        char out[65];
        for (int i = 0; i < 8; ++i) std::snprintf(out + 8 * i, 9, "%08x", h[i]);
        return out;
    }
};

bool readFile(const std::string& path, std::vector<uint8_t>* bytes) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    bytes->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

std::string sha256Of(const std::vector<uint8_t>& bytes) {
    Sha256 s;
    s.update(bytes.data(), bytes.size());
    return s.hex();
}

uint64_t fnv1a(const uint8_t* data, size_t size) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < size; ++i) {
        h ^= data[i];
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
enum class Proof { Simple, Synthetic, Icc };

struct Case {
    const char* name;
    const char* file;
    Proof proof;
    Mode mode;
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

bool compositeHash(const PageSeparation& page, const CmykDisplayTransform* transform, Mode mode,
                   uint64_t* hash) {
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
    options.cmykTransform = transform;
    if (mode == Mode::TacHighlight) {
        options.highlightStrength = 1.f;
        options.tacThresholdPercent = 300.f;
    }
    const auto styles = makePlateStyles(page, states);
    std::vector<uint8_t> out(static_cast<size_t>(page.widthPx) * page.heightPx * 4);
    if (!compositeRgba(page, styles, options, out.data(), static_cast<size_t>(page.widthPx) * 4))
        return false;
    *hash = fnv1a(out.data(), out.size());
    return true;
}

// Samples the transform on a fixed 5x5x5x5 lattice and hashes the 16-bit results: a
// deterministic fingerprint of the whole profile -> CLUT -> interpolation pipeline.
uint64_t transformFingerprint(const CmykDisplayTransform& t) {
    std::vector<uint8_t> bytes;
    for (int c = 0; c <= 4; ++c)
        for (int m = 0; m <= 4; ++m)
            for (int y = 0; y <= 4; ++y)
                for (int k = 0; k <= 4; ++k) {
                    float rgb[3];
                    t.toRgb(c / 4.f, m / 4.f, y / 4.f, k / 4.f, rgb);
                    for (float v : rgb) {
                        const uint16_t q = static_cast<uint16_t>(v * 65535.f + 0.5f);
                        bytes.push_back(uint8_t(q >> 8));
                        bytes.push_back(uint8_t(q & 0xff));
                    }
                }
    return fnv1a(bytes.data(), bytes.size());
}

}  // namespace

int main(int argc, char** argv) {
    const bool print = argc > 1 && std::strcmp(argv[1], "--print") == 0;
    const std::string dir = PDFFIX_TESTDATA_DIR;
    int failures = 0;
    const auto fail = [&](const std::string& message) {
        std::fprintf(stderr, "FAIL %s\n", message.c_str());
        ++failures;
    };

    // --- expected hashes (data file) and its tripwire ---------------------------------
    std::map<std::string, uint64_t> expected;
    {
        std::vector<uint8_t> bytes;
        if (!readFile(dir + "/golden/render_hashes.txt", &bytes)) {
            std::fprintf(stderr, "cannot read testdata/golden/render_hashes.txt\n");
            return 1;
        }
        // Tripwire: the file's SHA-256 is also pinned here, so changing a hash needs two
        // deliberate edits (data + this constant) that both show up in review. It is a speed
        // bump against blind regeneration, not a security boundary; see golden/README.md.
        static const char* kHashFileSha256 = "d4eeab9f8df6b301823cc0890c012653c332677684ddc45ca52a44c32b443854";
        if (!print && sha256Of(bytes) != kHashFileSha256)
            fail("render_hashes.txt does not match the pinned checksum in render_golden_test.cpp "
                 "(hashes were edited without the reviewed update procedure)");
        std::istringstream lines(std::string(bytes.begin(), bytes.end()));
        std::string line;
        while (std::getline(lines, line)) {
            if (line.empty() || line[0] == '#') continue;  // comments
            std::istringstream fields(line);
            std::string name, hex;
            if (fields >> name >> hex) expected[name] = std::stoull(hex, nullptr, 16);
        }
    }

    // --- ICC fixture integrity ---------------------------------------------------------
    static const char* kIccSha256 = "8472fa1493a024b800b67dee9424835ec0c41ab79490200ae8ec4a689fd1b9a9";
    const std::string iccPath = dir + "/icc/artifex_cmyk_swop.icc";
    std::vector<uint8_t> iccBytes;
    if (!readFile(iccPath, &iccBytes) || sha256Of(iccBytes) != kIccSha256) {
        fail("ICC fixture missing or checksum differs from testdata/icc/README.md");
    }
    std::string error;
    const auto iccTransform = CmykDisplayTransform::fromIccFile(iccPath, &error);
    if (!iccTransform) fail("ICC profile failed to load: " + error);
    const auto syntheticTable = syntheticTransform();

    // --- ICC pipeline: semantic assertions + fingerprint ---------------------------------
    std::vector<std::pair<std::string, uint64_t>> measured;
    if (iccTransform) {
        float paper[3], c[3], m[3], y[3], k[3], k50[3], rich[3];
        iccTransform->toRgb(0, 0, 0, 0, paper);
        iccTransform->toRgb(1, 0, 0, 0, c);
        iccTransform->toRgb(0, 1, 0, 0, m);
        iccTransform->toRgb(0, 0, 1, 0, y);
        iccTransform->toRgb(0, 0, 0, 1, k);
        iccTransform->toRgb(0, 0, 0, .5f, k50);
        iccTransform->toRgb(1, 1, 1, 1, rich);
        const auto lum = [](const float* v) { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; };
        if (!(paper[0] > 0.97f && paper[1] > 0.97f && paper[2] > 0.97f)) fail("ICC: paper is not white");
        if (!(c[0] < 0.2f && c[2] > c[0] + 0.4f)) fail("ICC: 100% cyan is not a cyan hue");
        if (!(m[0] > m[1] + 0.4f && m[2] > m[1])) fail("ICC: 100% magenta is not a magenta hue");
        if (!(y[0] > 0.85f && y[2] < y[0] - 0.5f)) fail("ICC: 100% yellow is not a yellow hue");
        if (!(lum(k) < 0.15f && lum(rich) < lum(k) + 0.001f)) fail("ICC: black / rich black too light");
        if (!(lum(k) < lum(k50) && lum(k50) < lum(paper))) fail("ICC: K ramp is not monotonic");
        // A real cyan ink is NOT the pure sRGB (0,1,1) that the simple model used.
        if (!(c[1] < 0.9f)) fail("ICC: cyan still looks like pure RGB cyan");
        measured.push_back({"icc_transform_lattice", transformFingerprint(*iccTransform)});
    }

    // --- composite cases -----------------------------------------------------------------
    const Case cases[] = {
        {"spot_simple_all", "cmyk_spot_test.pdf", Proof::Simple, Mode::All},
        {"spot_simple_solo_magenta", "cmyk_spot_test.pdf", Proof::Simple, Mode::SoloMagenta},
        {"spot_simple_no_black", "cmyk_spot_test.pdf", Proof::Simple, Mode::NoBlack},
        {"spot_simple_tac", "cmyk_spot_test.pdf", Proof::Simple, Mode::TacHighlight},
        {"spot_proof_all", "cmyk_spot_test.pdf", Proof::Synthetic, Mode::All},
        {"spot_proof_no_spots", "cmyk_spot_test.pdf", Proof::Synthetic, Mode::NoSpots},
        {"spot_proof_solo_magenta", "cmyk_spot_test.pdf", Proof::Synthetic, Mode::SoloMagenta},
        {"icc_proof_all", "cmyk_spot_test.pdf", Proof::Icc, Mode::All},
        {"icc_proof_no_spots", "cmyk_spot_test.pdf", Proof::Icc, Mode::NoSpots},
        {"icc_proof_solo_magenta", "cmyk_spot_test.pdf", Proof::Icc, Mode::SoloMagenta},
        {"icc_proof_tac", "cmyk_spot_test.pdf", Proof::Icc, Mode::TacHighlight},
        {"overprint_dieline_simple", "diecut_overprint.pdf", Proof::Simple, Mode::All},
        {"overprint_dieline_proof", "diecut_overprint.pdf", Proof::Synthetic, Mode::All},
        {"overprint_black_modes_simple", "phase3_black_modes.pdf", Proof::Simple, Mode::All},
        {"overprint_black_modes_proof", "phase3_black_modes.pdf", Proof::Synthetic, Mode::All},
        {"overprint_black_overlap_proof", "phase3_black_overlap.pdf", Proof::Synthetic, Mode::All},
        {"overprint_black_overlap_icc", "phase3_black_overlap.pdf", Proof::Icc, Mode::All},
        {"spot_mirror_edges_simple", "bleed_fix_mirror_spot.pdf", Proof::Simple, Mode::All},
    };
    const auto transformFor = [&](Proof p) -> const CmykDisplayTransform* {
        return p == Proof::Icc ? iccTransform.get() : p == Proof::Synthetic ? syntheticTable.get() : nullptr;
    };
    for (const Case& c : cases) {
        PageSeparation page;
        uint64_t hash = 0;
        if (c.proof == Proof::Icc && !iccTransform) continue;  // already reported above
        if (!render(dir + "/" + c.file, &page) || !compositeHash(page, transformFor(c.proof), c.mode, &hash)) {
            fail(std::string(c.name) + ": render or composite failed");
            continue;
        }
        measured.push_back({c.name, hash});
    }

    // --- Before / After -------------------------------------------------------------------
    {
        namespace fs = std::filesystem;
        const fs::path out = fs::temp_directory_path() / "librexpress_golden_after.pdf";
        std::error_code ec;
        fs::remove(out, ec);
        ReplaceRule rule;
        rule.mode = ReplaceRule::Mode::ConvertToCmyk;
        rule.anySpot = true;
        ReplaceStats stats;
        PageSeparation before, after;
        if (!replaceColorsInFile(dir + "/cmyk_spot_test.pdf", out.string(), {rule}, -1, &stats, &error) ||
            !render(out.string(), &after) || !render(dir + "/cmyk_spot_test.pdf", &before)) {
            fail("before/after: " + error);
        } else {
            if (after.planes.size() >= before.planes.size()) fail("before/after: After did not drop the spot plates");
            struct Item { const char* name; const PageSeparation* page; Proof proof; };
            for (const Item& it : {Item{"before_after_before_icc", &before, Proof::Icc},
                                   Item{"before_after_after_simple", &after, Proof::Simple},
                                   Item{"before_after_after_proof", &after, Proof::Synthetic},
                                   Item{"before_after_after_icc", &after, Proof::Icc}}) {
                uint64_t hash = 0;
                if (it.proof == Proof::Icc && !iccTransform) continue;
                if (!compositeHash(*it.page, transformFor(it.proof), Mode::All, &hash)) { fail(it.name); continue; }
                measured.push_back({it.name, hash});
            }
        }
        fs::remove(out, ec);
    }

    if (print) {
        // Candidate list only. Nothing is written, and the exit code is non-zero on purpose so
        // `render_golden_test --print` can never be chained into an automatic update.
        for (const auto& item : measured)
            std::printf("%s 0x%016llx\n", item.first.c_str(), static_cast<unsigned long long>(item.second));
        std::fprintf(stderr, "--print: review by hand; hashes are never updated automatically.\n");
        return 3;
    }

    for (const auto& item : measured) {
        const auto it = expected.find(item.first);
        if (it == expected.end() || it->second == 0) {
            fail(item.first + ": no expected hash in render_hashes.txt");
        } else if (it->second != item.second) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s: hash %016llx, expected %016llx", item.first.c_str(),
                          static_cast<unsigned long long>(item.second), static_cast<unsigned long long>(it->second));
            fail(buf);
        }
    }
    for (const auto& item : expected) {
        bool seen = false;
        for (const auto& m : measured) seen = seen || m.first == item.first;
        if (!seen && (item.first.rfind("icc_", 0) != 0 || iccTransform)) fail(item.first + ": expected hash has no test case");
    }
    if (failures == 0) std::printf("render_golden_test: all passed (%zu cases)\n", measured.size());
    return failures == 0 ? 0 : 1;
}
