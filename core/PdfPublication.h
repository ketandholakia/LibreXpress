#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Cancellation.h"
#include "export/ExportFileOps.h"

namespace pdffix {

enum class PdfPublishStatus {
    Published,
    NoApplicableChanges,
    InvalidInput,
    DestinationCollision,
    GenerationFailed,
    VerificationFailed,
    SourceChanged,
    CancelledBeforePublish,
    PermissionDenied,
    DiskFull,
    CleanupIncomplete,
    Failed
};

struct PdfPublishResult {
    PdfPublishStatus status = PdfPublishStatus::Failed;
    bool committed = false;
    std::string publishedPath;
    std::string error;
    std::vector<std::string> leftovers;
};

/** True when `path` still exists as a non-directory with the same volume, file index, size, and mtime. */
bool sourceIdentityMatches(const pexport::IFileOps& ops, const std::string& path,
                           const pexport::FileStat& expected);

/**
 * Shared verified-publication lifecycle for persistent PDF writers:
 * validate source/dest -> capture source identity -> refuse collisions ->
 * stage in OwnedTempDir -> generate -> verify -> recheck source & cancel ->
 * markWritten -> no-replace commit -> cleanup.
 */
bool publishVerifiedPdf(
    const std::string& input,
    const std::string& output,
    const std::string& purpose,
    const pexport::FileStat* expectedSource,
    const CancellationToken& cancel,
    const std::shared_ptr<pexport::IFileOps>& fileOps,
    const std::function<bool(const std::string& stagedPath, std::string* error)>& generateFn,
    const std::function<bool(const std::string& stagedPath, std::string* error)>& verifyFn,
    PdfPublishResult* result,
    std::string* error);

}  // namespace pdffix
