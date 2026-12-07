#pragma once

#include <string>
#include <vector>

#include "Preflight.h"

namespace pdffix {

/** Self-contained HTML report, with a summary and a section for every reported page. */
std::string formatHtmlReport(const std::string& profileName, const std::string& generatedAt,
                             const std::vector<PageReport>& pages);

/** RFC-4180-style CSV with the stable columns page,severity,code,message,object count. */
std::string formatCsvReport(const std::vector<PageReport>& pages);

}  // namespace pdffix
