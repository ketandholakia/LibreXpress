#pragma once

// PDF/X-4 check (docs/prepress/PDFX4_CHECK_SPEC.md). Experimental: the rules are not yet verified against the text of
// ISO 15930-7. Read-only, without Qt.

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace pdffix {

enum class PdfxState { Failed, Warning, NotChecked, Passed };

struct PdfxFinding {
    /** 0-based page, or -1 for the document. */
    int page = -1;
    std::string message;
};

struct PdfxRule {
    std::string id;      // "X01"
    std::string clause;  // clause of ISO 15930-7:2010, from its contents list
    std::string title;   // what a passing file satisfies
    PdfxState state = PdfxState::Passed;
    std::string note;  // what the rule leaves out, or why it was not checked
    std::vector<PdfxFinding> findings;
};

struct PdfxResult {
    std::vector<PdfxRule> rules;
    int pageCount = 0;
    bool repaired = false;    // MuPDF had to repair the file to read it
    bool incomplete = false;  // part of the file could not be read, or a limit was reached
    bool cancelled = false;

    const PdfxRule* rule(const std::string& id) const;
    int count(PdfxState state) const;
};

/** False, with `error`, when the file cannot be opened. The file is never written. */
bool checkPdfx4(const std::string& path, const std::atomic<bool>* cancel,
                const std::function<void(int done, int total)>& progress, PdfxResult* result, std::string* error);

const char* pdfxStateName(PdfxState state);
/** The lines every report starts with. Never says that a file conforms. */
std::string pdfxSummary(const PdfxResult& result);
std::string formatPdfxText(const PdfxResult& result);
std::string formatPdfxHtml(const PdfxResult& result);
std::string formatPdfxCsv(const PdfxResult& result);

}  // namespace pdffix
