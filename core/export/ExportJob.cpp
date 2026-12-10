#include "export/ExportJob.h"

#include <exception>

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
    emit(s, message, fileIndex, fileCount, done, total);
}

void ExportJob::emit(ExportState s, const std::string& message, int fileIndex, int fileCount, std::uint64_t done, std::uint64_t total) {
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
    emit(r.terminal, r.terminal == ExportState::Failed ? r.error.message : std::string(), 0, 0, 0, 0);
    return r;
}

void ExportJob::start() {
    if (started_.load()) return;
    thread_ = std::thread([this] {
        ExportResult r = run();
        (void)r;
    });
}

ExportResult ExportJob::wait() {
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
        for (int i = 0; i < nFiles; ++i) {
            if (cancelled()) return setCancelled("Cancelled between files.");
            const PlannedFile& f = r.plan.files[static_cast<size_t>(i)];
            std::string tmp;
            if (!tx->stage(f.fileName, &tmp, &te)) return setFailed(te.code, te.message);
            bs = cfg_.backend->exportFile(r.plan, static_cast<size_t>(i), tmp, token, [&](std::uint64_t d, std::uint64_t t) {
                ExportProgress p;
                p.jobId = cfg_.jobId; p.state = ExportState::Exporting; p.fileIndex = i; p.fileCount = nFiles; p.unitsDone = d; p.unitsTotal = t;
                std::lock_guard<std::recursive_mutex> l(cbMu_);
                if (cfg_.onProgress && callbacksEnabled_) { try { cfg_.onProgress(p); } catch (...) {} }
            });
            for (auto& w : cfg_.backend->takeWarnings()) r.issues.push_back(std::move(w));  // surfaced even when the file then fails
            if (bs.kind == BackendStatus::Kind::Cancelled) return setCancelled("Cancelled by the backend.");
            if (!bs.isOk()) return setFailed("backend." + bs.code, bs.message);
            if (!tx->markWritten(f.fileName, 0, &te)) return setFailed(te.code, te.message);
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
