// Phase 8.0 Stage B spike: libtiff 4.7.2 (static, MuPDF zlib) feature matrix writer.
// Writes deterministic TIFFs for every codec / layout and the expected raw pixels next to them.
// Verification is done by phase8_tiff_check.py (independent decoder), NOT by libtiff itself.
// Development spike: not a CTest target, never packaged.
#include <tiffio.h>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>
#include <fstream>
#include <windows.h>

static std::wstring widen(const std::string& u8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
    std::wstring w(n ? n - 1 : 0, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, w.data(), n);
    return w;
}

static uint8_t val(int x, int y, int c, int page) {
    return uint8_t((x * 7 + y * 13 + c * 61 + page * 29 + ((x * y) >> 3)) & 255);
}

struct Case {
    std::string name;
    int spp, bps, photo, compression, predictor;
    bool big;
    int pages;
    bool icc;
    bool inks;
    int w, h;
    int rowsPerStrip;
    bool unicodeName = false;
    bool longPath = false;
};

static std::vector<uint8_t> makeRows(const Case& c, int page) {
    int rowBytes = (c.w * c.spp * c.bps + 7) / 8;
    std::vector<uint8_t> buf(size_t(rowBytes) * c.h, 0);
    for (int y = 0; y < c.h; ++y) {
        uint8_t* row = &buf[size_t(y) * rowBytes];
        if (c.bps == 1) {
            for (int x = 0; x < c.w; ++x)
                if (((x / 3 + y / 5 + page) & 1)) row[x >> 3] |= uint8_t(0x80 >> (x & 7));  // MSB first, pad bits stay 0
        } else {
            for (int x = 0; x < c.w; ++x)
                for (int s = 0; s < c.spp; ++s) row[x * c.spp + s] = val(x, y, s, page);
        }
    }
    return buf;
}

static std::vector<uint8_t> readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

int main(int argc, char** argv) {
    std::string out = argc > 1 ? argv[1] : "out";
    std::string iccPath = argc > 2 ? argv[2] : "C:/src/mupdf/resources/icc/cmyk.icc";
    CreateDirectoryA(out.c_str(), nullptr);
    std::vector<uint8_t> icc = readFile(iccPath);
    std::printf("libtiff: %s\n", TIFFGetVersion());
    std::printf("icc profile bytes: %zu\n", icc.size());

    std::vector<Case> cases;
    const int W = 211, H = 157;  // odd sizes on purpose (row padding, partial last strip)
    struct Codec { const char* n; int c; int pred; } codecs[] = {
        {"none", COMPRESSION_NONE, 1}, {"lzw", COMPRESSION_LZW, 1}, {"lzwpred", COMPRESSION_LZW, 2},
        {"deflate", COMPRESSION_ADOBE_DEFLATE, 1}, {"deflatepred", COMPRESSION_ADOBE_DEFLATE, 2},
        {"packbits", COMPRESSION_PACKBITS, 1}};
    struct Mode { const char* n; int spp, photo; } modes[] = {
        {"gray", 1, PHOTOMETRIC_MINISBLACK}, {"rgb", 3, PHOTOMETRIC_RGB}, {"cmyk", 4, PHOTOMETRIC_SEPARATED}};
    for (auto& m : modes)
        for (auto& k : codecs)
            for (int big = 0; big < 2; ++big)
                cases.push_back({std::string(m.n) + "_" + k.n + (big ? "_big" : "_classic"), m.spp, 8, m.photo, k.c, k.pred,
                                 bool(big), 1, m.spp == 4, m.spp == 4, W, H, 16});
    // plates: both photometrics
    cases.push_back({"plate_minisblack_lzw", 1, 8, PHOTOMETRIC_MINISBLACK, COMPRESSION_LZW, 1, false, 1, false, false, W, H, 16});
    cases.push_back({"plate_miniswhite_lzw", 1, 8, PHOTOMETRIC_MINISWHITE, COMPRESSION_LZW, 1, false, 1, false, false, W, H, 16});
    // 1-bit
    cases.push_back({"bit1_g4_miniswhite", 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_CCITTFAX4, 1, false, 1, false, false, W, H, 32});
    cases.push_back({"bit1_g4_minisblack", 1, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_CCITTFAX4, 1, false, 1, false, false, W, H, 32});
    cases.push_back({"bit1_lzw_miniswhite", 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_LZW, 1, false, 1, false, false, W, H, 32});
    cases.push_back({"bit1_packbits_miniswhite", 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_PACKBITS, 1, false, 1, false, false, W, H, 32});
    cases.push_back({"bit1_none_big", 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_NONE, 1, true, 1, false, false, W, H, 32});
    // multipage, ICC tagged
    cases.push_back({"cmyk_multipage3_lzw_icc", 4, 8, PHOTOMETRIC_SEPARATED, COMPRESSION_LZW, 1, false, 3, true, true, W, H, 16});
    cases.push_back({"cmyk_multipage3_deflate_big_icc", 4, 8, PHOTOMETRIC_SEPARATED, COMPRESSION_ADOBE_DEFLATE, 1, true, 3, true, true, W, H, 16});
    cases.push_back({"rgb_icc_lzw", 3, 8, PHOTOMETRIC_RGB, COMPRESSION_LZW, 1, false, 1, true, false, W, H, 16});  // profile is CMYK here: only checks the tag mechanics
    cases.push_back({"unicode_name_gray", 1, 8, PHOTOMETRIC_MINISBLACK, COMPRESSION_LZW, 1, false, 1, false, false, W, H, 16, true, false});
    cases.push_back({"longpath_gray", 1, 8, PHOTOMETRIC_MINISBLACK, COMPRESSION_LZW, 1, false, 1, false, false, W, H, 16, false, true});

    int fails = 0;
    for (auto& c : cases) {
        std::string dir = out;
        std::string file = c.name;
        if (c.unicodeName) file = u8"t\u00e9st_\u65e5\u672c\u8a9e_\u00fcber";
        std::string rel = dir + "/" + file + ".tif";
        std::wstring wpath;
        if (c.longPath) {
            // > 260 chars total: nested directories, opened with the \\?\ prefix
            char full[MAX_PATH]; GetFullPathNameA(dir.c_str(), MAX_PATH, full, nullptr);
            std::string p = std::string("\\\\?\\") + full;
            for (int i = 0; i < 6; ++i) { p += "\\segment_directory_number_" + std::to_string(i) + "_padding_padding_padding_padding"; CreateDirectoryW(widen(p).c_str(), nullptr); }
            p += "\\" + file + ".tif";
            rel = p;
            wpath = widen(p);
            std::printf("longpath length=%zu\n", p.size());
        } else {
            wchar_t full[MAX_PATH]; GetFullPathNameW(widen(rel).c_str(), MAX_PATH, full, nullptr);
            wpath = full;
            { int n = WideCharToMultiByte(CP_UTF8, 0, full, -1, nullptr, 0, nullptr, nullptr); std::string u(n - 1, 0);
              WideCharToMultiByte(CP_UTF8, 0, full, -1, u.data(), n, nullptr, nullptr); rel = u; }
        }
        TIFF* tif = TIFFOpenW(wpath.c_str(), c.big ? "w8" : "w");
        if (!tif) { std::printf("FAIL open %s\n", c.name.c_str()); ++fails; continue; }
        std::vector<uint8_t> expected;
        bool ok = true;
        for (int pg = 0; pg < c.pages && ok; ++pg) {
            TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, uint32_t(c.w));
            TIFFSetField(tif, TIFFTAG_IMAGELENGTH, uint32_t(c.h));
            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, uint16_t(c.bps));
            TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, uint16_t(c.spp));
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, uint16_t(c.photo));
            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
            TIFFSetField(tif, TIFFTAG_COMPRESSION, uint16_t(c.compression));
            if (c.predictor == 2 && c.bps == 8) TIFFSetField(tif, TIFFTAG_PREDICTOR, uint16_t(2));
            TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, uint32_t(c.rowsPerStrip));
            TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);
            TIFFSetField(tif, TIFFTAG_XRESOLUTION, 2540.0f);
            TIFFSetField(tif, TIFFTAG_YRESOLUTION, 2540.0f);
            TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, uint16_t(RESUNIT_INCH));
            TIFFSetField(tif, TIFFTAG_ORIENTATION, uint16_t(ORIENTATION_TOPLEFT));
            TIFFSetField(tif, TIFFTAG_SOFTWARE, "LibreXpress phase8 spike");
            if (c.inks) {
                TIFFSetField(tif, TIFFTAG_INKSET, uint16_t(INKSET_CMYK));
            }
            if (c.icc && !icc.empty()) TIFFSetField(tif, TIFFTAG_ICCPROFILE, uint32_t(icc.size()), icc.data());
            if (c.pages > 1) {
                TIFFSetField(tif, TIFFTAG_SUBFILETYPE, uint32_t(FILETYPE_PAGE));
                TIFFSetField(tif, TIFFTAG_PAGENUMBER, uint16_t(pg), uint16_t(c.pages));
            }
            auto rows = makeRows(c, pg);
            int rowBytes = (c.w * c.spp * c.bps + 7) / 8;
            // write strip by strip (what the banded exporter will do)
            for (int y0 = 0, s = 0; y0 < c.h; y0 += c.rowsPerStrip, ++s) {
                int n = std::min(c.rowsPerStrip, c.h - y0);
                tmsize_t r = TIFFWriteEncodedStrip(tif, s, &rows[size_t(y0) * rowBytes], tmsize_t(n) * rowBytes);
                if (r < 0) { ok = false; break; }
            }
            expected.insert(expected.end(), rows.begin(), rows.end());
            if (ok && !TIFFWriteDirectory(tif)) ok = false;
        }
        if (!ok) { ++fails; std::printf("FAIL write %s\n", c.name.c_str()); }
        TIFFClose(tif);
        // expected pixels + metadata sidecar for the independent checker
        std::ofstream(out + "/" + c.name + ".raw", std::ios::binary).write((const char*)expected.data(), expected.size());
        std::ofstream meta(out + "/" + c.name + ".json");
        std::string actual = rel;
        for (auto& ch : actual) if (ch == '\\') ch = '/';
        meta << "{\"name\":\"" << c.name << "\",\"path\":\"";
        for (char ch : actual) { if (ch == '"') meta << "\\\""; else meta << ch; }
        meta << "\",\"w\":" << c.w << ",\"h\":" << c.h << ",\"spp\":" << c.spp << ",\"bps\":" << c.bps << ",\"photo\":" << c.photo
             << ",\"compression\":" << c.compression << ",\"pages\":" << c.pages << ",\"big\":" << (c.big ? 1 : 0)
             << ",\"icc\":" << (c.icc ? int(icc.size()) : 0) << ",\"predictor\":" << c.predictor << "}\n";
    }
    if (argc > 3 && std::string(argv[3]) == "nohuge") { std::printf("cases=%zu failures=%d (huge skipped)\n", cases.size(), fails); return fails ? 1 : 0; }
    // Large-dimension BigTIFF with highly compressible content: proves strip tables / offsets for a >4 GiB uncompressed image
    {
        std::wstring wp = widen(out + "/huge_deflate_big.tif");
        TIFF* tif = TIFFOpenW(wp.c_str(), "w8");
        const uint32_t W2 = 60000, H2 = 80000;  // 4.8 GB uncompressed gray
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, W2); TIFFSetField(tif, TIFFTAG_IMAGELENGTH, H2);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8); TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK); TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE); TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 64u);
        std::vector<uint8_t> strip(size_t(W2) * 64, 0);
        bool ok = true;
        for (uint32_t y = 0, s = 0; y < H2 && ok; y += 64, ++s) ok = TIFFWriteEncodedStrip(tif, s, strip.data(), tmsize_t(strip.size())) >= 0;
        TIFFClose(tif);
        std::printf("huge bigtiff (%ux%u, %.2f GB raw): %s\n", W2, H2, double(W2) * H2 / 1e9, ok ? "ok" : "FAIL");
        if (!ok) ++fails;
    }
    std::printf("cases=%zu failures=%d\n", cases.size(), fails);
    return fails ? 1 : 0;
}
