#pragma once

#include <string>

#include "export/ExportFileOps.h"

namespace pdffix {

/** `<name>_original.pdf` next to `original`, or `<name>_original-2.pdf` and so on when that is taken. */
std::string unusedBackupPath(const std::string& original);

/**
 * Puts the finished PDF `staged` in the place of `original` in one step. The previous file becomes
 * `backup`, a path that must be unused. All three must be on the same volume, and nothing may have
 * `original` open.
 *
 * On failure `original` is what it was before and `error` says why. That includes `original` not being
 * the file described by `expected` any more. On success `written` describes the new file.
 */
bool replaceOriginalPdf(const std::string& original, const std::string& staged, const std::string& backup,
                        const pexport::FileStat& expected, pexport::FileStat* written, std::string* error);

}  // namespace pdffix
