#include "PreflightReport.h"

#include <sstream>

namespace pdffix {
namespace {

std::string htmlEscape(const std::string& input) {
    std::string output;
    output.reserve(input.size());
    for (char c : input) {
        switch (c) {
            case '&': output += "&amp;"; break;
            case '<': output += "&lt;"; break;
            case '>': output += "&gt;"; break;
            case '"': output += "&quot;"; break;
            case '\'': output += "&#39;"; break;
            default: output.push_back(c); break;
        }
    }
    return output;
}

const char* severityClass(Severity severity) {
    switch (severity) {
        case Severity::Error: return "error";
        case Severity::Warning: return "warning";
        case Severity::Info: return "info";
    }
    return "info";
}

std::string csvQuote(const std::string& input) {
    std::string output = "\"";
    for (char c : input) {
        if (c == '"') output.push_back('"');
        output.push_back(c);
    }
    output.push_back('"');
    return output;
}

}  // namespace

std::string formatHtmlReport(const std::string& profileName, const std::string& generatedAt,
                             const std::vector<PageReport>& pages) {
    size_t errors = 0, warnings = 0, infos = 0, failedPages = 0;
    for (const PageReport& page : pages) {
        if (!page.scanned) { ++failedPages; continue; }
        for (const PreflightFinding& finding : page.findings) {
            if (finding.severity == Severity::Error) ++errors;
            else if (finding.severity == Severity::Warning) ++warnings;
            else ++infos;
        }
    }
    std::ostringstream out;
    out << "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
           "<title>Preflight report</title><style>"
           "body{font:15px Segoe UI,Arial,sans-serif;margin:2rem;color:#222}"
           "h1{margin-bottom:.2rem}.meta{color:#555;margin:.2rem 0 1.5rem}"
           ".summary{padding:1rem;background:#f4f5f7;border-radius:6px}"
           ".error{color:#a31621}.warning{color:#875200}.info{color:#145b96}"
           "li{margin:.45rem 0}.code{font-family:Consolas,monospace;color:#555}"
           "</style></head><body><h1>Preflight report</h1><p class=\"meta\">Profile: <strong>"
        << htmlEscape(profileName) << "</strong><br>Generated: " << htmlEscape(generatedAt)
        << "</p><div class=\"summary\"><strong>Summary</strong><br>" << pages.size()
        << " page(s); " << errors << " error(s), " << warnings << " warning(s), " << infos
        << " info item(s); " << failedPages << " page(s) failed to scan.</div>";
    for (const PageReport& page : pages) {
        out << "<section><h2>Page " << page.pageIndex + 1 << "</h2>";
        if (!page.scanned) {
            out << "<p class=\"error\">Could not be checked: " << htmlEscape(page.error) << "</p></section>";
            continue;
        }
        if (page.findings.empty()) {
            out << "<p>No findings.</p></section>";
            continue;
        }
        out << "<ul>";
        for (const PreflightFinding& finding : page.findings) {
            out << "<li class=\"" << severityClass(finding.severity) << "\"><strong>"
                << severityName(finding.severity) << "</strong> <span class=\"code\">["
                << htmlEscape(finding.code) << "]</span> " << htmlEscape(finding.message)
                << " <small>(" << finding.objectIds.size() << " object(s))</small></li>";
        }
        out << "</ul></section>";
    }
    out << "</body></html>\n";
    return out.str();
}

std::string formatCsvReport(const std::vector<PageReport>& pages) {
    std::ostringstream out;
    out << "page,severity,code,message,object count\r\n";
    for (const PageReport& page : pages) {
        if (!page.scanned) {
            out << page.pageIndex + 1 << ",\"ERROR\",\"scan-failed\"," << csvQuote(page.error) << ",0\r\n";
            continue;
        }
        for (const PreflightFinding& finding : page.findings) {
            out << page.pageIndex + 1 << ',' << csvQuote(severityName(finding.severity)) << ','
                << csvQuote(finding.code) << ',' << csvQuote(finding.message) << ','
                << finding.objectIds.size() << "\r\n";
        }
    }
    return out.str();
}

}  // namespace pdffix
