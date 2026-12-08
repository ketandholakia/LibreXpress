// Phase 4 regression gate: print the Label flexo preflight report of every
// page of every PDF in a directory, deterministically, so a before/after diff
// proves which fixtures a preflight rule change touches.
// Usage: phase4_regression_dump <directory>
#include "ObjectModel.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(argv[1]))
        if (entry.is_regular_file() && entry.path().extension() == ".pdf")
            files.push_back(entry.path().string());
    std::sort(files.begin(), files.end());
    std::string error;
    for (const std::string& file : files) {
        pdffix::PdfSeparationEngine engine;
        if (!engine.loadDocument(file, &error)) {
            std::printf("file=%s LOAD-FAILED %s\n", file.c_str(), error.c_str());
            continue;
        }
        const int pages = engine.pageCount();
        std::printf("file=%s pages=%d\n", file.c_str(), pages);
        for (int page = 0; page < pages; ++page) {
            pdffix::PageGeometry geometry;
            pdffix::PageObjects objects;
            if (!engine.pageGeometry(page, &geometry, &error) ||
                !engine.scanObjects(page, &objects, &error)) {
                std::printf("  page=%d SCAN-FAILED %s\n", page + 1, error.c_str());
                continue;
            }
            const std::vector<pdffix::PreflightFinding> findings =
                pdffix::runPreflight(objects, pdffix::labelFlexoProfile(), &geometry);
            if (findings.empty()) std::printf("  page=%d no-findings\n", page + 1);
            for (const pdffix::PreflightFinding& f : findings) {
                std::printf("  page=%d [%s] %s ids=[", page + 1,
                    pdffix::severityName(f.severity), f.code.c_str());
                for (size_t i = 0; i < f.objectIds.size(); ++i)
                    std::printf("%s%d", i ? "," : "", f.objectIds[i]);
                std::printf("] %s\n", f.message.c_str());
            }
        }
    }
    return 0;
}
