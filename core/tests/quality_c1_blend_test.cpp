// QR-1A regression (review C1): /BM blend-mode metadata must be inspected
// without recursion. A self-referencing array ("5 0 obj [5 0 R]") used to
// overflow the stack inside nonNormalBlend, which fz_try cannot catch, so
// every hostile case runs in a child process of this same executable and
// the parent asserts the exit code and classification.
//
// No argument: parent mode; spawns one child per case.
// "child <case>": child mode; builds the fixture, runs pageGeometry, prints
//   "<case> ok=<0|1> transparency=<0|1>" and exits 0. Any crash/exit != 0
//   fails the parent.
#include "export_tiff_test_support.h"

#include "PageGeometry.h"
#include "PdfSeparationEngine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace pdffix;
namespace fs = std::filesystem;

struct Case {
    const char* name;
    const char* bm;          // /BM operand inserted into the ExtGState
    bool expectTransparency; // expected transparencyUsed classification
    bool expectIncomplete = false;
};

// "self" and friends are resolved by the builder below.
const Case kCases[] = {
    {"self", "SELF", true, true},      // self-reference using MiniPdf's actual object number
    {"mutual", "MUTUAL", true, true},  // two arrays referring to each other
    {"nested", "NESTED", true, true},  // nested all-Normal arrays, no cycle
    {"malformedref", "SELF", true, true},
    {"flatnormal", "[/Normal /Normal]", false},
    {"flatmultiply", "/Multiply", true},
    {"flatmixed", "[/Normal /Multiply]", true},
    {"flatalias", "[/Normal /Screen]", true},
    {"number", "42", true, true},      // malformed scalar fails closed
    {"missing", nullptr, false},
    {"namednormal", "/Normal", false},
    {"bigflat", "BIGFLAT", true, true},// oversized all-Normal array must fail closed
};

std::string buildFixture(const Case& c, std::string* extra) {
    tt::MiniPdf pdf;
    std::string bm = c.bm ? c.bm : "";
    if (bm == "SELF") {
        const int n = pdf.add("[2 0 R]");
        bm = std::to_string(n) + " 0 R";
    } else if (bm == "MUTUAL") {
        const int five = pdf.add("[3 0 R]");
        const int six = pdf.add("[" + std::to_string(five) + " 0 R]");
        bm = std::to_string(six) + " 0 R";
    } else if (bm == "NESTED") {
        const int five = pdf.add("[/Normal]");
        const int inner = pdf.add("[" + std::to_string(five) + " 0 R]");
        const int outer = pdf.add("[" + std::to_string(inner) + " 0 R]");
        bm = std::to_string(outer) + " 0 R";
    } else if (bm == "BIGFLAT") {
        std::string array = "[";
        for (int i = 0; i < 2000; ++i) array += " /Normal";
        array += "]";
        const int n = pdf.add(array);
        bm = std::to_string(n) + " 0 R";
    }
    const std::string gs = bm.empty() ? "/ca 1" : ("/BM " + bm);  // no key at all when /BM is absent
    const std::string resources = "/ExtGState << /G << " + gs + " >> >>";
    pdf.page("0 0 0 1 k 10 10 50 50 re f", resources);
    *extra = pdf.build();
    return c.name;
}

int runChild(const char* name) {
    const Case* found = nullptr;
    for (const auto& candidate : kCases)
        if (!std::strcmp(candidate.name, name)) found = &candidate;
    CHECK(found);
    std::string bytes;
    const std::string label = buildFixture(*found, &bytes);
    const auto dir = fs::temp_directory_path() /
        ("qr1-c1-" + std::to_string(GetCurrentProcessId()));
    std::error_code ignored;
    fs::create_directories(dir, ignored);
    const auto path = (dir / "case.pdf").u8string();
    {
        std::ofstream f(fs::u8path(path), std::ios::binary);
        f << bytes;
        CHECK(f.good());
    }
    PdfSeparationEngine engine;
    std::string error;
    CHECK(engine.loadDocument(path, &error));
    PageGeometry geometry;
    const bool ok = engine.pageGeometry(0, &geometry, &error);
    std::printf("%s ok=%d transparency=%d\n", label.c_str(), ok ? 1 : 0,
                geometry.transparencyUsed);
    std::fflush(stdout);
    engine.closeDocument();
    fs::remove(fs::u8path(path), ignored);
    fs::remove(dir, ignored);
    CHECK(ok);
    CHECK(geometry.transparencyUsed == (found->expectTransparency ? 1 : 0));
    CHECK(geometry.blendInspectionIncomplete == found->expectIncomplete);
    return 0;
}

std::string selfPath() {
    char buffer[MAX_PATH];
    CHECK(GetModuleFileNameA(nullptr, buffer, MAX_PATH) > 0);
    return buffer;
}

int runParent() {
    int failures = 0;
    for (const auto& candidate : kCases) {
        std::string out;
        STARTUPINFOA si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        std::string command = "\"" + selfPath() + "\" child " + candidate.name;
        CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                             nullptr, &si, &pi));
        CloseHandle(pi.hThread);
        const DWORD wait = WaitForSingleObject(pi.hProcess, 30000);
        if (wait != WAIT_OBJECT_0) {
            TerminateProcess(pi.hProcess, 3);
            WaitForSingleObject(pi.hProcess, INFINITE);
            std::printf("FAIL %s: timeout or wait error\n", candidate.name);
            ++failures;
        } else {
            DWORD code = 0;
            CHECK(GetExitCodeProcess(pi.hProcess, &code));
            if (code != 0) {
                // 0xC00000FD (stack overflow) and other abnormal exits both fail here.
                std::printf("FAIL %s: child exit 0x%08lX\n", candidate.name, code);
                ++failures;
            } else {
                std::printf("PASS %s\n", candidate.name);
            }
        }
        CloseHandle(pi.hProcess);
    }
    std::printf("%d case(s), %d failure(s)\n", static_cast<int>(std::size(kCases)), failures);
    return failures == 0 ? 0 : 1;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && !std::strcmp(argv[1], "child")) return runChild(argv[2]);
    CHECK(argc == 1);
    return runParent();
}
