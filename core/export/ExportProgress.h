// ExportProgress: state machine vocabulary and structured progress for export jobs (backend-neutral, Qt-free).
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace pdffix::pexport {

/**
 * Pending -> Validating -> PreparingSource -> Planning -> Exporting -> Verifying -> Publishing -> Completed
 * Any non-terminal state may go to Cancelled or Failed. Exactly one terminal state is ever reached and reported.
 */
enum class ExportState { Pending, Validating, PreparingSource, Planning, Exporting, Verifying, Publishing, Completed, Cancelled, Failed };

inline bool isTerminal(ExportState s) { return s == ExportState::Completed || s == ExportState::Cancelled || s == ExportState::Failed; }

inline const char* toString(ExportState s) {
    switch (s) {
        case ExportState::Pending: return "Pending";
        case ExportState::Validating: return "Validating";
        case ExportState::PreparingSource: return "PreparingSource";
        case ExportState::Planning: return "Planning";
        case ExportState::Exporting: return "Exporting";
        case ExportState::Verifying: return "Verifying";
        case ExportState::Publishing: return "Publishing";
        case ExportState::Completed: return "Completed";
        case ExportState::Cancelled: return "Cancelled";
        case ExportState::Failed: return "Failed";
    }
    return "?";
}

struct ExportProgress {
    std::uint64_t jobId = 0;
    ExportState state = ExportState::Pending;
    int fileIndex = 0;          // 0-based file being produced/verified
    int fileCount = 0;
    std::uint64_t unitsDone = 0;   // backend-defined units within the current file (e.g. rows)
    std::uint64_t unitsTotal = 0;
    std::string message;
};

/** Invoked on the job's thread. Never invoked after ExportJob::detachCallbacks() returned. */
using ProgressCallback = std::function<void(const ExportProgress&)>;

}  // namespace pdffix::pexport
