#include "PdfPublication.h"

#include <filesystem>

#include "export/ExportOutputTransaction.h"

namespace pdffix {

bool sourceIdentityMatches(const pexport::IFileOps& ops, const std::string& path,
                           const pexport::FileStat& expected) {
    pexport::FileStat current;
    auto& mutableOps = const_cast<pexport::IFileOps&>(ops);
    if (!mutableOps.stat(path, &current).ok || current.isDirectory) return false;
    return current.sameFile(expected) && current.mtime100ns == expected.mtime100ns;
}

namespace {

PdfPublishStatus mapTxErrorStatus(const std::string& code) {
    if (code == "tx.exists" || code == "tx.source_identity") return PdfPublishStatus::DestinationCollision;
    if (code == "tx.cancelled") return PdfPublishStatus::CancelledBeforePublish;
    if (code == "tx.permission") return PdfPublishStatus::PermissionDenied;
    if (code == "tx.disk_full" || code == "tx.disk_space") return PdfPublishStatus::DiskFull;
    if (code == "tx.destination" || code == "tx.name") return PdfPublishStatus::InvalidInput;
    return PdfPublishStatus::Failed;
}

}  // namespace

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
    std::string* error) {
    auto finish = [&](PdfPublishStatus status, bool committed, const std::string& message,
                      std::vector<std::string> leftovers = {}) {
        if (result) {
            result->status = status;
            result->committed = committed;
            result->publishedPath = committed ? output : std::string{};
            result->error = message;
            result->leftovers = std::move(leftovers);
        }
        if (error) {
            if (committed && status == PdfPublishStatus::Published) error->clear();
            else *error = message;
        }
        return committed;
    };

    if (input.empty() || output.empty() || !generateFn || !verifyFn) {
        return finish(PdfPublishStatus::InvalidInput, false, "Input, output, and callbacks are required.");
    }
    if (cancel.isCancellationRequested()) {
        return finish(PdfPublishStatus::CancelledBeforePublish, false, "Operation cancelled.");
    }

    const std::shared_ptr<pexport::IFileOps> ops = fileOps ? fileOps : pexport::makeWinFileOps();

    pexport::FileStat currentSource;
    const pexport::FsResult srcStatRes = ops->stat(input, &currentSource);
    if (!srcStatRes.ok) {
        const PdfPublishStatus st = (srcStatRes.code == pexport::kErrAccessDenied)
            ? PdfPublishStatus::PermissionDenied
            : PdfPublishStatus::InvalidInput;
        return finish(st, false, "Input file is not accessible: " + srcStatRes.message);
    }
    if (currentSource.isDirectory) {
        return finish(PdfPublishStatus::InvalidInput, false, "Input path is a directory.");
    }
    if (expectedSource &&
        (!currentSource.sameFile(*expectedSource) || currentSource.mtime100ns != expectedSource->mtime100ns)) {
        return finish(PdfPublishStatus::SourceChanged, false, "The source PDF has changed. Reopen it first.");
    }
    const pexport::FileStat sourceIdentity = expectedSource ? *expectedSource : currentSource;

    const std::filesystem::path destination = std::filesystem::u8path(output);
    const std::string finalName = destination.filename().u8string();
    if (finalName.empty() || !pexport::isSafeFinalName(finalName)) {
        return finish(PdfPublishStatus::InvalidInput, false, "Unsafe output file name.");
    }

    std::error_code ec;
    std::filesystem::path absDest = std::filesystem::absolute(destination, ec);
    const std::string destParent = (ec ? destination.parent_path() : absDest.parent_path()).u8string();
    if (destParent.empty()) {
        return finish(PdfPublishStatus::InvalidInput, false, "Destination folder could not be determined.");
    }

    if (pexport::samePathCaseInsensitive(input, output)) {
        return finish(PdfPublishStatus::DestinationCollision, false,
                      "Choose a new, unused output filename; the output must be a different file and the original is never overwritten.");
    }

    pexport::FileStat existingDest;
    const pexport::FsResult dstStatRes = ops->stat(output, &existingDest);
    if (dstStatRes.ok) {
        if (existingDest.sameFile(sourceIdentity)) {
            return finish(PdfPublishStatus::DestinationCollision, false,
                          "Choose a new, unused output filename; the output resolves to the source file and the original is never overwritten.");
        }
        if (existingDest.isDirectory) {
            return finish(PdfPublishStatus::DestinationCollision, false,
                          "The output path is a directory.");
        }
        return finish(PdfPublishStatus::DestinationCollision, false,
                      "Choose a new, unused output filename; the output file already exists and cannot be replaced.");
    }
    if (dstStatRes.code != pexport::kErrFileNotFound) {
        const PdfPublishStatus st = (dstStatRes.code == pexport::kErrAccessDenied)
            ? PdfPublishStatus::PermissionDenied
            : PdfPublishStatus::InvalidInput;
        return finish(st, false, "Could not inspect output path: " + dstStatRes.message);
    }

    pexport::TxError txError;
    auto tx = pexport::OutputTransaction::begin(ops, {destParent, input, purpose}, &txError);
    if (!tx) {
        return finish(mapTxErrorStatus(txError.code), false, txError.message);
    }

    auto abortWith = [&](PdfPublishStatus status, const std::string& reason) {
        tx->abort();
        const auto& leftovers = tx->tempLeftovers();
        const std::string fullMsg = leftovers.empty()
            ? reason
            : (reason + "\nCould not remove: " + leftovers.front());
        return finish(status, false, fullMsg, leftovers);
    };

    std::string stagedPath;
    if (!tx->stage(finalName, &stagedPath, &txError)) {
        return abortWith(mapTxErrorStatus(txError.code), txError.message);
    }

    std::string stageError;
    if (!generateFn(stagedPath, &stageError)) {
        if (cancel.isCancellationRequested()) {
            return abortWith(PdfPublishStatus::CancelledBeforePublish,
                             stageError.empty() ? "Operation cancelled." : stageError);
        }
        return abortWith(PdfPublishStatus::GenerationFailed,
                         stageError.empty() ? "PDF generation failed." : stageError);
    }
    if (cancel.isCancellationRequested()) {
        return abortWith(PdfPublishStatus::CancelledBeforePublish, "Operation cancelled.");
    }

    std::string verifyError;
    if (!verifyFn(stagedPath, &verifyError)) {
        if (cancel.isCancellationRequested()) {
            return abortWith(PdfPublishStatus::CancelledBeforePublish,
                             verifyError.empty() ? "Operation cancelled." : verifyError);
        }
        return abortWith(PdfPublishStatus::VerificationFailed,
                         verifyError.empty() ? "Staged PDF verification failed." : verifyError);
    }
    if (cancel.isCancellationRequested()) {
        return abortWith(PdfPublishStatus::CancelledBeforePublish, "Operation cancelled.");
    }

    if (!sourceIdentityMatches(*ops, input, sourceIdentity)) {
        return abortWith(PdfPublishStatus::SourceChanged,
                         "The source PDF changed during the operation. Reopen it first.");
    }

    if (!tx->markWritten(finalName, 0, &txError)) {
        return abortWith(PdfPublishStatus::VerificationFailed, txError.message);
    }

    pexport::PublishOutcome outcome = tx->commit(cancel);
    if (!outcome.committed()) {
        tx->abort();
        std::vector<std::string> leftovers = outcome.leftovers;
        for (const auto& l : tx->tempLeftovers()) leftovers.push_back(l);
        const std::string msg = leftovers.empty()
            ? outcome.error.message
            : (outcome.error.message + "\nCould not remove: " + leftovers.front());
        return finish(mapTxErrorStatus(outcome.error.code), false, msg, std::move(leftovers));
    }

    const auto& leftovers = tx->tempLeftovers();
    if (!leftovers.empty()) {
        return finish(PdfPublishStatus::CleanupIncomplete, true,
                      "Could not remove: " + leftovers.front(), leftovers);
    }
    return finish(PdfPublishStatus::Published, true, std::string{});
}

}  // namespace pdffix
