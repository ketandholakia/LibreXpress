#include "export/ExportJob.h"

#include <exception>

#include "export/ExportManifest.h"
#include "export/ExportValidation.h"

namespace pdffix::pexport {

ExportJob::ExportJob(ExportJobConfig config) : cfg_(std::move(config)) {
    if (!cfg_.fileOps) cfg_.fileOps = makeWinFileOps();
}

ExportJob::~ExportJob() {
    cancel();
    detachCallbacks();
    if (thread_.joinable()) thread_.join();
}

ExportState ExportJob::state() const {
    std::lock_guard<std::mutex> l(mu_);
    return state_;
}

void ExportJob::detachCallbacks() {
    std::lock_guard<std::recursive_mutex> l(cbMu_);  // waits for a running callback; afterwards none may run
    callbacksEnabled_ = false;
}

void ExportJob::enter(ExportState s, const std::string& message, int fileIndex, int fileCount, std::uint64_t done, std::uint64_t total) {
    {
        std::lock_guard<std::mutex> l(mu_);
        state_ = s;
        history_.push_back(s);
    }
    emitProgress(s, message, fileIndex, fileCount, done, total);
}

void ExportJob::emitProgress(ExportState s, const std::string& message, int fileIndex, int fileCount, std::uint64_t done, std::uint64_t total) {
    ExportProgress p;
    p.jobId = cfg_.jobId;
    p.state = s;
    p.message = message;
    p.fileIndex = fileIndex;
    p.fileCount = fileCount;
    p.unitsDone = done;
    p.unitsTotal = total;
    std::lock_guard<std::recursive_mutex> l(cbMu_);
    if (cfg_.onProgress && callbacksEnabled_) {
        try { cfg_.onProgress(p); } catch (...) {}  // a throwing observer must not corrupt the job
    }
}

ExportResult ExportJob::run() {
    if (started_.exchange(true)) {
        ExportResult r;
        r.terminal = ExportState::Failed;
        r.error = {"internal.reuse", "An ExportJob can only run once."};
        return r;
    }
    return runClaimed();
}

ExportResult ExportJob::runClaimed() {
    ExportResult r = execute();
    // Cleanup is complete here. Record and publish the terminal state exactly once.
    {
        std::lock_guard<std::mutex> l(mu_);
        state_ = r.terminal;
        history_.push_back(r.terminal);
        r.history = history_;
        result_ = r;
    }
    finished_.store(true, std::memory_order_release);
    emitProgress(r.terminal, r.terminal == ExportState::Failed ? r.error.message : std::string(), 0, 0, 0, 0);
    return r;
}

void ExportJob::start() {
    if (started_.load()) return;  // also safe for a reentrant progress observer
    std::lock_guard<std::mutex> lock(threadMu_);
    if (started_.exchange(true)) return;
    try {
        thread_ = std::thread([this] { (void)runClaimed(); });
    } catch (...) {
        started_.store(false);  // no worker was created; a later retry is safe
        throw;
    }
}

ExportResult ExportJob::wait() {
    std::lock_guard<std::mutex> lock(threadMu_);
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> l(mu_);
    return result_;
}

ExportResult ExportJob::execute() {
    ExportResult r;
    r.generation = cfg_.settings.source.generation;
    const CancellationToken token = cancelSource_.token();
    std::unique_ptr<SourceSnapshot> snap;
    std::unique_ptr<OutputTransaction> tx;
    auto cancelled = [&] { return token.isCancellationRequested(); };
    auto setCancelled = [&](const std::string& m) { r.terminal = ExportState::Cancelled; r.error = {"cancelled", m}; };
    auto setFailed = [&](const std::string& c, const std::string& m) { r.terminal = ExportState::Failed; r.error = {c, m}; };

    auto body = [&]() {
        // ---- Validating ----
        enter(ExportState::Validating);
        if (cancelled()) return setCancelled("Cancelled while validating.");
        if (!cfg_.backend || cfg_.tempRoot.empty()) return setFailed("internal.config", "The job has no backend or temporary folder.");
        r.issues = validateSettings(cfg_.settings);
        if (hasErrors(r.issues)) {
            for (auto& i : r.issues) if (i.severity == IssueSeverity::Error) return setFailed("validation", i.message);
        }

        // ---- PreparingSource ----
        enter(ExportState::PreparingSource);
        if (cancelled()) return setCancelled("Cancelled before the source snapshot.");
        std::string serr;
        SnapshotStatus ss = acquireSnapshot(cfg_.fileOps, cfg_.settings.source, cfg_.tempRoot, cfg_.generations, token, &snap, &serr);
        if (ss == SnapshotStatus::Cancelled) return setCancelled("Cancelled during the source snapshot.");
        if (ss != SnapshotStatus::Ok) return setFailed(std::string("source.") + toString(ss), serr);

        // ---- Planning ----
        enter(ExportState::Planning);
        if (cancelled()) return setCancelled("Cancelled before planning.");
        DocumentFacts facts;
        BackendStatus bs = cfg_.backend->inspect(snap->path(), cfg_.settings, &facts, token);
        if (bs.kind == BackendStatus::Kind::Cancelled) return setCancelled("Cancelled while inspecting the document.");
        if (!bs.isOk()) return setFailed("backend." + bs.code, bs.message);
        r.plan = planExport(cfg_.settings, snap->identity(), facts);
        r.issues = r.plan.issues;
        if (!r.plan.ok()) {
            for (auto& i : r.plan.issues) if (i.severity == IssueSeverity::Error) return setFailed("plan.invalid", i.code + ": " + i.message);
        }

        // ---- Exporting ----
        enter(ExportState::Exporting, {}, 0, static_cast<int>(r.plan.files.size()));
        if (cancelled()) return setCancelled("Cancelled before writing.");
        TxError te;
        tx = OutputTransaction::begin(cfg_.fileOps, {cfg_.settings.destination.folder, cfg_.settings.source.path, "export"}, &te);
        if (!tx) return setFailed(te.code, te.message);
        if (!tx->checkFreeSpace(r.plan.tempDisk.bytes, &te)) return setFailed(te.code, te.message);
        const int nFiles = static_cast<int>(r.plan.files.size());
        // Reserve every output name (and the manifest) before any writing starts, then produce all files in ONE backend
        // call: plate export renders each page once and streams the bands to several open writers, which is only possible
        // as a batch. Backends that do not implement batching fall back to per-file export internally.
        std::vector<StagedOutput> staged;
        for (int i = 0; i < nFiles; ++i) {
            const PlannedFile& f = r.plan.files[static_cast<size_t>(i)];
            std::string tmp;
            if (!tx->stage(f.fileName, &tmp, &te)) return setFailed(te.code, te.message);
            staged.push_back({static_cast<size_t>(i), f.fileName, tmp});
        }
        std::string manifestTmp;
        if (!r.plan.manifestFileName.empty()) {
            if (!tx->stage(r.plan.manifestFileName, &manifestTmp, &te)) return setFailed(te.code, te.message);
        }
        bs = cfg_.backend->exportFiles(r.plan, staged, token, [&](size_t fileIndex, std::uint64_t d, std::uint64_t t) {
            ExportProgress p;
            p.jobId = cfg_.jobId; p.state = ExportState::Exporting; p.fileIndex = static_cast<int>(fileIndex); p.fileCount = nFiles; p.unitsDone = d; p.unitsTotal = t;
            std::lock_guard<std::recursive_mutex> l(cbMu_);
            if (cfg_.onProgress && callbacksEnabled_) { try { cfg_.onProgress(p); } catch (...) {} }
        });
        for (auto& w : cfg_.backend->takeWarnings()) r.issues.push_back(std::move(w));  // surfaced even when the batch then fails
        if (bs.kind == BackendStatus::Kind::Cancelled) return setCancelled("Cancelled by the backend.");
        if (!bs.isOk()) return setFailed("backend." + bs.code, bs.message);
        for (const auto& sOut : staged) {
            if (!tx->markWritten(sOut.finalName, 0, &te)) return setFailed(te.code, te.message);
        }

        // ---- Verifying ----
        enter(ExportState::Verifying, {}, 0, nFiles);
        if (cancelled()) return setCancelled("Cancelled before verification.");
        std::string verr;
        if (!snap->verify(token, &verr)) {
            if (cancelled()) return setCancelled("Cancelled during verification.");
            return setFailed("verify.source_changed", "The source snapshot no longer matches its checksum: " + verr);
        }
        for (int i = 0; i < nFiles; ++i) {
            if (cancelled()) return setCancelled("Cancelled during verification.");
            const PlannedFile& f = r.plan.files[static_cast<size_t>(i)];
            const std::string tmp = tx->stagedPath(f.fileName);
            bs = cfg_.backend->verifyFile(r.plan, static_cast<size_t>(i), tmp, token);
            if (bs.kind == BackendStatus::Kind::Cancelled) return setCancelled("Cancelled during verification.");
            if (!bs.isOk()) return setFailed("verify.failed", f.fileName + ": " + bs.message);
        }

        // ---- manifest (plates only): written only after EVERY file was exported and verified, so a published manifest
        // never describes a failed or cancelled run. It is staged with the files and published by the same commit.
        if (!r.plan.manifestFileName.empty()) {
            ExportManifest mf;
            mf.source = r.plan.source;
            mf.requestedScope = r.plan.requestedScope;
            mf.dpi = cfg_.settings.dpi;
            mf.pageBox = toString(cfg_.settings.pageBox);
            mf.antialias = cfg_.settings.compositeAntialias == Antialias::On;
            mf.separationAntialias = cfg_.settings.separationAntialias == Antialias::On;
            mf.renderingStrategy = toString(r.plan.selectedStrategy);
            mf.missingInkPolicy = toString(cfg_.settings.missingInk);
            auto plannedPage = [&](int idx) -> const PlannedPage* {
                for (const auto& p : r.plan.pages) if (p.pageIndex == idx) return &p;
                return nullptr;
            };
            for (const auto& e : r.plan.inventory.inks) {
                ManifestInk k;
                k.name = e.ink.name;
                k.channel = e.ink.isProcess() ? e.ink.name : std::string();
                k.category = toString(e.ink.category);
                bool exported = false;
                for (const auto& oi : r.plan.outputInks) if (oi.sameInk(e.ink)) exported = true;
                k.selection = exported ? "exported" : "not selected";
                for (size_t j = 0; j < e.pages.size(); ++j)
                    k.pagePresence.push_back("p" + std::to_string(e.pages[j] + 1) + ":" + toString(e.presence[j]));
                mf.inks.push_back(std::move(k));
            }
            for (size_t i = 0; i < r.plan.files.size(); ++i) {
                const PlannedFile& f = r.plan.files[i];
                const std::string tmp = tx->stagedPath(f.fileName);
                ManifestFile out;
                out.fileName = f.fileName;
                out.container = toString(f.container);
                out.compression = toString(cfg_.settings.compression);
                out.bitsPerSample = cfg_.settings.bitDepth == TiffBitDepth::Bits1 ? 1 : 8;
                out.photometric = toString(cfg_.settings.photometric);
                out.polarity = toString(cfg_.settings.polarity);
                out.mirrorHorizontal = cfg_.settings.mirror.horizontal;
                out.mirrorVertical = cfg_.settings.mirror.vertical;
                out.thresholdPercent = cfg_.settings.thresholdPercent;
                out.renderingStrategy = toString(r.plan.selectedStrategy);
                if (!f.planes.empty() && f.planes.front().inkIndex >= 0 && static_cast<size_t>(f.planes.front().inkIndex) < r.plan.outputInks.size()) {
                    const InkIdentity& ink = r.plan.outputInks[static_cast<size_t>(f.planes.front().inkIndex)];
                    out.inkName = ink.name;
                    out.inkKind = ink.isProcess() ? "Process" : toString(ink.category);
                    out.processChannel = ink.isProcess() ? std::string(1, "CMYK"[static_cast<int>(ink.channel) - 1]) : std::string();
                }
                std::string sha;
                std::uint64_t bytes = 0;
                FsResult hr = cfg_.fileOps->hashFile(tmp, token, &sha, &bytes);
                if (!hr.ok) return setFailed("manifest.hash", "Could not hash the staged output " + f.fileName + ": " + hr.message);
                out.sizeBytes = bytes;
                out.sha256 = sha;
                for (const auto& pl : f.planes) {
                    ManifestPage mp;
                    mp.pageIndex = pl.pageIndex;
                    mp.originalPageNumber = pl.pageIndex + 1;
                    mp.blank = pl.blank;
                    if (const PlannedPage* pp = plannedPage(pl.pageIndex)) {
                        mp.effectiveBox = std::string(toString(pp->box.actual)) + (pp->box.fellBack ? " (fallback)" : "");
                        mp.widthPt = pp->box.widthPt;
                        mp.heightPt = pp->box.heightPt;
                        mp.widthPx = pp->raster.widthPx;
                        mp.heightPx = pp->raster.heightPx;
                    }
                    out.pages.push_back(std::move(mp));
                }
                mf.files.push_back(std::move(out));
            }
            for (const auto& issue : r.issues)
                mf.warnings.push_back(std::string(issue.severity == IssueSeverity::Warning ? "warning " : "error ") + issue.code + ": " + issue.message);
            mf.limitations.push_back("Plate TIFFs carry raw ink coverage: no ICC profile is attached (coverage is not colorimetric).");
            mf.limitations.push_back("Ink categories are advisory name patterns and never change pixel values.");
            mf.limitations.push_back("PresentZeroCoverage is based on preliminary reduced-resolution measurement; it does not prove zero coverage at export resolution.");
            if (cfg_.settings.bitDepth == TiffBitDepth::Bits1)
                mf.limitations.push_back("1-bit output is a fixed threshold, not screened halftone output; it is not a calibrated RIP result.");
            if (r.plan.selectedStrategy == RenderStrategy::VerifiedBanded)
                mf.limitations.push_back("Banded rendering is restricted to verified content; see the phase 8.2A fidelity report.");
            FsResult wr = cfg_.fileOps->createFileExclusive(manifestTmp, manifestJson(mf));
            if (!wr.ok) return setFailed("manifest.write", "Could not write the export manifest: " + wr.message);
            if (!tx->markWritten(r.plan.manifestFileName, 0, &te)) return setFailed(te.code, te.message);
        }

        // ---- Publishing ----
        enter(ExportState::Publishing, {}, 0, nFiles);
        PublishOutcome po = tx->commit(token);
        switch (po.status) {
            case PublishStatus::Published:
                r.terminal = ExportState::Completed;
                r.published = po.published;
                r.cancelTooLate = cancelled();  // a cancel after the commit point cannot undo published output
                break;
            case PublishStatus::CancelledRolledBack: setCancelled("Cancelled before the commit point; nothing was published."); break;
            case PublishStatus::CancelledRollbackIncomplete:
                setCancelled("Cancelled before the commit point, but some published files could not be moved back.");
                r.leftovers = po.leftovers;
                r.cleanupComplete = false;
                break;
            case PublishStatus::RolledBack: setFailed(po.error.code, po.error.message); break;
            case PublishStatus::RollbackIncomplete:
                setFailed(po.error.code, po.error.message + " (rollback incomplete)");
                r.leftovers = po.leftovers;
                r.cleanupComplete = false;
                break;
        }
    };

    try {
        body();
    } catch (const std::exception& e) {
        setFailed("internal.exception", e.what());
    } catch (...) {
        setFailed("internal.exception", "unknown exception");
    }
    if (r.terminal == ExportState::Pending) setFailed("internal.state", "The job ended without an outcome.");

    // deterministic cleanup before the terminal state becomes visible
    try {
        if (tx) {
            tx->abort();
            for (auto& l : tx->tempLeftovers()) { r.leftovers.push_back(l); r.cleanupComplete = false; }
            tx.reset();
        }
        if (snap) {
            std::vector<std::string> left;
            if (!snap->release(&left)) { r.cleanupComplete = false; for (auto& l : left) r.leftovers.push_back(l); }
            snap.reset();
        }
    } catch (...) {
        r.cleanupComplete = false;
    }
    return r;
}

}  // namespace pdffix::pexport
