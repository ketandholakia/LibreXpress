#include "PdfInPlaceSave.h"

#include <filesystem>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pdffix {

std::string unusedBackupPath(const std::string& original) {
    const auto path = std::filesystem::u8path(original);
    const std::string stem = path.stem().u8string() + "_original";
    const std::string extension = path.extension().u8string();
    for (int number = 1;; ++number) {
        const std::string name = stem + (number == 1 ? std::string{} : "-" + std::to_string(number)) + extension;
        const std::string candidate = (path.parent_path() / std::filesystem::u8path(name)).u8string();
        if (!pexport::pathExists(candidate)) return candidate;
    }
}

#ifdef _WIN32
namespace {

std::string replaceErrorText(DWORD code) {
    switch (code) {
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_UNABLE_TO_REMOVE_REPLACED:
        case ERROR_USER_MAPPED_FILE:
            return "The PDF is open in another program. Close it there and save again.";
        case ERROR_ACCESS_DENIED:
        case ERROR_WRITE_PROTECT:
            return "The PDF cannot be changed: it is read-only, open in another program, or you do not have "
                   "permission to change it.";
        default:
            return "The PDF could not be replaced (Windows error " + std::to_string(code) + ").";
    }
}

/** The bytes must be on the disk before the original gives up its name. */
bool flushToDisk(const std::string& path) {
    const HANDLE file = CreateFileW(pexport::winLongPath(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = FlushFileBuffers(file) != 0;
    CloseHandle(file);
    return ok;
}

}  // namespace
#endif

bool replaceOriginalPdf(const std::string& original, const std::string& staged, const std::string& backup,
                        const pexport::FileStat& expected, pexport::FileStat* written, std::string* error) {
    const auto fail = [error](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
#ifdef _WIN32
    constexpr const char* kChanged = "The PDF was changed by another program after it was opened. Open it again first.";
    const auto ops = pexport::makeWinFileOps();
    const auto isExpected = [&](const std::string& path) {
        pexport::FileStat now;
        return ops->stat(path, &now).ok && !now.isDirectory && now.sameFile(expected) &&
               now.mtime100ns == expected.mtime100ns;
    };
    if (!isExpected(original)) return fail(kChanged);

    const std::wstring target = pexport::winLongPath(original);
    const std::wstring source = pexport::winLongPath(staged);
    const std::wstring previous = pexport::winLongPath(backup);
    const DWORD attributes = GetFileAttributesW(target.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
        return fail("The PDF is read-only.");
    if (pexport::pathExists(backup)) return fail("The backup file name is already in use.");

    // Virus scanners and indexers open new files for a moment, so a sharing error is tried again.
    constexpr int kAttempts = 10;
    bool flushed = false;
    for (int attempt = 0; attempt < kAttempts && !(flushed = flushToDisk(staged)); ++attempt) {
        if (GetLastError() != ERROR_SHARING_VIOLATION) break;
        Sleep(100);
    }
    if (!flushed) return fail("The new PDF could not be finished on the disk. Save again.");

    DWORD code = ERROR_SUCCESS;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        if (attempt) Sleep(100);
        code = ReplaceFileW(target.c_str(), source.c_str(), previous.c_str(),
                            REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr)
                   ? ERROR_SUCCESS
                   : GetLastError();
        if (code == ERROR_SUCCESS) break;
        // Windows can stop halfway, with the original already renamed: give it its name back.
        if (!pexport::pathExists(original) && pexport::pathExists(backup) &&
            !MoveFileExW(previous.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH))
            return fail(replaceErrorText(code) + " Your original is safe; it is now named " + backup);
        if (code != ERROR_SHARING_VIOLATION && code != ERROR_UNABLE_TO_REMOVE_REPLACED) break;
    }
    if (code != ERROR_SUCCESS) return fail(replaceErrorText(code));

    // Another program may have written the file between the check above and the swap.
    if (!isExpected(backup)) {
        if (!ReplaceFileW(target.c_str(), previous.c_str(), nullptr,
                          REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr))
            return fail(std::string(kChanged) + " That newer version is now named " + backup);
        return fail(kChanged);
    }
    if (written && !ops->stat(original, written).ok) *written = {};
    if (error) error->clear();
    return true;
#else
    (void)original, (void)staged, (void)backup, (void)expected, (void)written;
    return fail("Saving into the open file is only available on Windows.");
#endif
}

}  // namespace pdffix
