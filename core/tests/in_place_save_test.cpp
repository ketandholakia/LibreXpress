// Replacing a PDF by its edited version: the original must survive every kind of failure.

#include "PdfInPlaceSave.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
using pdffix::pexport::FileStat;

#define CHECK(x)                                                                  \
    do {                                                                          \
        if (!(x)) {                                                               \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);     \
            std::exit(1);                                                         \
        }                                                                         \
    } while (0)

static void write(const fs::path& p, const std::string& text) {
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
    CHECK(fs::exists(p));
}
static std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
static FileStat statOf(const fs::path& p) {
    FileStat s;
    CHECK(pdffix::pexport::makeWinFileOps()->stat(p.u8string(), &s).ok);
    return s;
}

int main() {
    const fs::path dir = fs::temp_directory_path() / fs::u8path(u8"lx in place \u00e9 " + std::to_string(GetCurrentProcessId()));
    fs::remove_all(dir);
    CHECK(fs::create_directories(dir));
    const fs::path original = dir / fs::u8path(u8"label \u0939.pdf");
    const fs::path staged = dir / "staged.pdf";
    const fs::path backup = fs::u8path(pdffix::unusedBackupPath(original.u8string()));
    CHECK(backup.filename() == fs::u8path(u8"label \u0939_original.pdf"));

    std::string error;
    const auto replace = [&](const FileStat& expected, FileStat* written = nullptr) {
        error.clear();
        return pdffix::replaceOriginalPdf(original.u8string(), staged.u8string(), backup.u8string(), expected,
                                          written, &error);
    };
    const auto untouched = [&](const std::string& content) {
        return read(original) == content && !fs::exists(backup) && !error.empty();
    };

    // The normal case: new content under the old name, the old file as the backup.
    write(original, "old");
    write(staged, "new!");
    FileStat before = statOf(original), written;
    CHECK(replace(before, &written) && error.empty());
    CHECK(read(original) == "new!" && read(backup) == "old" && !fs::exists(staged));
    const FileStat after = statOf(original);
    CHECK(written.sameFile(after) && written.mtime100ns == after.mtime100ns);

    // A taken backup name is refused and the next free one is offered.
    write(staged, "newer");
    CHECK(!replace(after));
    CHECK(read(original) == "new!" && read(backup) == "old" && read(staged) == "newer");
    CHECK(fs::u8path(pdffix::unusedBackupPath(original.u8string())).filename() ==
          fs::u8path(u8"label \u0939_original-2.pdf"));
    fs::remove(backup);

    // Changed by another program since it was opened.
    before = statOf(original);
    write(original, "edited elsewhere");
    CHECK(!replace(before) && untouched("edited elsewhere"));

    // Open in a program that does not let it be renamed, as most PDF programs do.
    before = statOf(original);
    HANDLE lock = CreateFileW(original.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    const bool replacedWhileOpen = replace(before);
    CloseHandle(lock);
    CHECK(!replacedWhileOpen && untouched("edited elsewhere"));
    CHECK(error.find("open in another program") != std::string::npos);

    // Read-only.
    CHECK(SetFileAttributesW(original.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(!replace(statOf(original)) && untouched("edited elsewhere"));
    CHECK(SetFileAttributesW(original.c_str(), FILE_ATTRIBUTE_NORMAL));

    // The new file is missing, or still held by something.
    before = statOf(original);
    lock = CreateFileW(staged.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    const bool replacedByLocked = replace(before);
    CloseHandle(lock);
    CHECK(!replacedByLocked && untouched("edited elsewhere"));
    fs::remove(staged);
    CHECK(!replace(before) && untouched("edited elsewhere"));

    fs::remove_all(dir);
    std::printf("in_place_save_test: all passed\n");
    return 0;
}
