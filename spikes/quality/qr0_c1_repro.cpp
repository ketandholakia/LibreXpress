// QR-0 reproduction harness: drives PageGeometry::nonNormalBlend (via
// pageGeometry) against hostile /BM values in an ISOLATED child process.
// The parent only records the child's exit code; a stack overflow cannot be
// caught in-process by fz_try.
//
// Build/run (development probe only; not a CTest target):
//   cl /nologo /EHsc /std:c++17 /I core /I core/tests /I C:\src\mupdf\include ^
//      /DPDFFIX_HAVE_MUPDF=1 spikes/quality/qr0_c1_repro.cpp /link ^
//      D:\...\libmupdf.lib ...   (see qr0 scripts; it links pdffix_core)
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>
#include <windows.h>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(2); } } while (0)

#if PDFFIX_HAVE_MUPDF
namespace {
namespace fs = std::filesystem;

const char* kCases[] = {
    "self",        // 5 0 obj [5 0 R]  — the review's crasher
    "mutual",      // [6 0 R] and 6 = [5 0 R]
    "nested",      // [ [ [ 5 0 R ] ] ] via indirection
    "bigflat",     // 100k-element flat name array
    "normalname",  // /BM /Normal
    "multiplyname",// /BM /Multiply
    "missing",     // no /BM
    "badtype",     // /BM 42 (number)
};

std::string build(const char* name) {
    std::string bm;
    if (!std::strcmp(name, "self")) bm = "/BM 5 0 R";
    else if (!std::strcmp(name, "mutual")) bm = "/BM 6 0 R";
    else if (!std::strcmp(name, "nested")) bm = "/BM 5 0 R";
    else if (!std::strcmp(name, "bigflat")) bm = "/BM 7 0 R";
    else if (!std::strcmp(name, "normalname")) bm = "/BM /Normal";
    else if (!std::strcmp(name, "multiplyname")) bm = "/BM /Multiply";
    else if (!std::strcmp(name, "missing")) bm = "";
    else if (!std::strcmp(name, "badtype")) bm = "/BM 42";
    std::string big;
    if (!std::strcmp(name, "bigflat")) {
        big = "7 0 obj\n[";
        for (int i = 0; i < 100000; ++i) big += i ? " /Multiply" : "/Multiply";
        big += "]\nendobj\n";
    }
    std::string pdf = "%PDF-1.7\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
        "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n"
        "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R "
        "/Resources << /ExtGState << /G << " + bm + " >> >> >> >>\nendobj\n"
        "4 0 obj\n<< /Length 24 >>\nstream\n0 0 0 1 k 10 10 50 50 re f\nendstream\nendobj\n"
        "5 0 obj\n[5 0 R]\nendobj\n6 0 obj\n[5 0 R]\nendobj\n" + big +
        "trailer\n<< /Size 8 /Root 1 0 R >>\n%%EOF\n";
    return pdf;
}

int runCase(const char* name) {
    std::fprintf(stderr, "[%s] start\n", name);
    const auto dir = fs::temp_directory_path() / ("qr0-c1-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const auto path = (dir / (std::string(name) + ".pdf")).u8string();
    {
        std::ofstream f(fs::u8path(path), std::ios::binary);
        f << build(name);
        CHECK(f.good());
    }
    std::fprintf(stderr, "[%s] fixture written\n", name);
    pdffix::PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    std::fprintf(stderr, "[%s] loaded\n", name);
    pdffix::PageGeometry geometry;
    const bool ok = engine.pageGeometry(0, &geometry, &error);
    std::fprintf(stderr, "[%s] geometry ok=%d\n", name, ok);
    std::printf("%s: ok=%d transparency=%d%s\n", name, ok, geometry.transparencyUsed,
                ok ? "" : (std::string(" error=") + error).c_str());
    std::fflush(stdout);
    engine.closeDocument();  // release the file before deleting the fixture
    std::error_code ignored;
    fs::remove(fs::u8path(path), ignored);
    fs::remove(dir, ignored);
    std::fprintf(stderr, "[%s] done\n", name);
    return 0;
}
} // namespace
#endif

int main(int argc, char** argv) {
#if PDFFIX_HAVE_MUPDF
    if (argc != 2) { std::fprintf(stderr, "usage: qr0_c1_repro <case>\n"); return 2; }
    return runCase(argv[1]);
#else
    std::puts("MuPDF not linked; nothing to reproduce.");
    return 0;
#endif
}
