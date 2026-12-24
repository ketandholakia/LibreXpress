// Development-only MuPDF 1.28.7 path event/device-callback correlation probe.
// NOT production-safe hooks: one process-local run at a time; no PDF rewriting.
#include <mupdf/pdf.h>
#include "PdfSeparationEngine.h"
#include "ObjectModel.h"
#include "export/Sha256.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>
#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif
static_assert(FZ_VERSION_MAJOR == 1 && FZ_VERSION_MINOR == 28 && FZ_VERSION_PATCH == 7,
              "M1A prototype is qualified only against MuPDF 1.28.7");

using pdffix::pexport::Sha256;

struct Frame {
    int xref = 0;
    int invocation = 0;
    int nextEvent = 0;
};
struct Event {
    std::string locator;
    char kind = '?';
    int fill = 0;
    int stroke = 0;
    int callbackStart = 0;
    int callbackEnd = 0;
};
struct Probe {
    std::string fingerprint;
    int generation = 1;
    int page = 0;
    int callbacks = 0;
    int stray = 0;
    int formSerial = 0;
    int active = -1;
    bool failed = false;
    std::vector<Frame> frames;
    std::vector<Event> events;
    std::vector<char> pathChannels;
};
struct ProbeDevice { fz_device super; Probe* probe; };
// Single-threaded executable only; process-global hooks make concurrent scans unsafe.
static Probe* activeProbe = nullptr;
static void (*originalS)(fz_context*, pdf_processor*) = nullptr;
static void (*originalF)(fz_context*, pdf_processor*) = nullptr;
static void (*originalB)(fz_context*, pdf_processor*) = nullptr;
static void (*originalTj)(fz_context*, pdf_processor*, char*, size_t) = nullptr;
static void (*originalTJ)(fz_context*, pdf_processor*, pdf_obj*) = nullptr;
static void (*originalDoForm)(fz_context*, pdf_processor*, const char*, pdf_obj*) = nullptr;

// Deliberately conservative, fixture-subset *decoded* stream validator.
// Unknown PDF syntax is rejected. This is NOT a general PDF lexer/parser.
static bool simplePathSyntax(const std::string& source) {
    std::istringstream in(source);
    std::vector<char> stack;
    std::string token;
    int saves = 0;
    auto consume = [&](int n, char type) {
        if (static_cast<int>(stack.size()) < n) return false;
        for (int i = 0; i < n; ++i) {
            if (stack.back() != type) return false;
            stack.pop_back();
        }
        return true;
    };
    while (in >> token) {
        if (token[0] == '/') { stack.push_back('n'); continue; }
        char* end = nullptr;
        std::strtod(token.c_str(), &end);
        if (end && *end == '\0' && end != token.c_str()) {
            stack.push_back('v');
            continue;
        }
        if (token == "q") { if (!stack.empty()) return false; ++saves; }
        else if (token == "Q") { if (!stack.empty() || --saves < 0) return false; }
        else if (token == "k" || token == "K" || token == "re") {
            if (!consume(4, 'v')) return false;
        } else if (token == "cm") {
            if (!consume(6, 'v')) return false;
        } else if (token == "m" || token == "l") {
            if (!consume(2, 'v')) return false;
        } else if (token == "Do") {
            if (!consume(1, 'n')) return false;
        } else if (token == "f" || token == "F" || token == "S" ||
                   token == "B" || token == "h" || token == "W" ||
                   token == "n") {
            if (!stack.empty()) return false;
        } else {
            return false; // text, pattern, unknown/complex PDF lexemes
        }
    }
    return saves == 0 && stack.empty();
}
static bool verifiedSimpleStream(fz_context* ctx, pdf_obj* stream) {
    fz_buffer* buffer = nullptr;
    unsigned char* data = nullptr;
    size_t size = 0;
    bool loaded = false;
    fz_var(buffer);
    fz_try(ctx) {
        buffer = pdf_load_stream(ctx, stream);
        size = fz_buffer_storage(ctx, buffer, &data);
        loaded = size <= 1024 * 1024;
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    bool valid = false;
    if (loaded && data) {
        try { valid = simplePathSyntax(std::string(reinterpret_cast<char*>(data), size)); }
        catch (...) { valid = false; }
    }
    fz_drop_buffer(ctx, buffer);
    return valid;
}
static void record(fz_device* d, bool fill) noexcept {
    auto* s = reinterpret_cast<ProbeDevice*>(d)->probe;
    if (!s) return;
    const int id = s->active;
    ++s->callbacks;
    try { s->pathChannels.push_back(fill ? 'f' : 's'); }
    catch (...) { s->failed = true; }
    if (id < 0 || id >= static_cast<int>(s->events.size())) { ++s->stray; return; }
    Event& e = s->events[static_cast<size_t>(id)];
    if (fill) ++e.fill; else ++e.stroke;
    e.callbackEnd = s->callbacks;
}
static void fillPath(fz_context*, fz_device* d, const fz_path*, int, fz_matrix,
                     fz_colorspace*, const float*, float, fz_color_params) { record(d, true); }
static void strokePath(fz_context*, fz_device* d, const fz_path*, const fz_stroke_state*,
                       fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    record(d, false);
}
static void textFill(fz_context*, fz_device* d, const fz_text*, fz_matrix,
                     fz_colorspace*, const float*, float, fz_color_params) {
    // Text can flush during later path operators: do not misattribute it as a path.
    auto* s = reinterpret_cast<ProbeDevice*>(d)->probe;
    if (s) ++s->stray;
}
static void textStroke(fz_context*, fz_device* d, const fz_text*, const fz_stroke_state*,
                       fz_matrix, fz_colorspace*, const float*, float, fz_color_params) {
    auto* s = reinterpret_cast<ProbeDevice*>(d)->probe;
    if (s) ++s->stray;
}
static int startEvent(char kind) noexcept {
    Probe* s = activeProbe;
    if (!s || s->frames.empty()) return -1;
    try {
        Frame& f = s->frames.back();
        std::string key = "g" + std::to_string(s->generation) + "/" +
                          s->fingerprint + "/p" + std::to_string(s->page);
        for (size_t i = 1; i < s->frames.size(); ++i)
            key += "/form" + std::to_string(s->frames[i].xref) + "#" +
                   std::to_string(s->frames[i].invocation);
        // Only instrumented paint/Do events count here, not all PDF operators.
        // This cannot be used as a source token offset or full operator index.
        key += "/stream" + std::to_string(f.xref) + "/paintEvent" +
               std::to_string(++f.nextEvent) + ":" + kind;
        s->events.push_back({key, kind, 0, 0, s->callbacks, s->callbacks});
        s->active = static_cast<int>(s->events.size()) - 1;
        return s->active;
    } catch (...) {
        s->failed = true;
        return -1;
    }
}
static void endEvent(int id) noexcept {
    if (activeProbe && activeProbe->active == id) activeProbe->active = -1;
    else if (activeProbe) activeProbe->failed = true;
}
static void wrappedS(fz_context* ctx, pdf_processor* proc) {
    const int id = startEvent('S');
    fz_try(ctx) { originalS(ctx, proc); }
    fz_always(ctx) { endEvent(id); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void wrappedF(fz_context* ctx, pdf_processor* proc) {
    const int id = startEvent('f');
    fz_try(ctx) { originalF(ctx, proc); }
    fz_always(ctx) { endEvent(id); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void wrappedB(fz_context* ctx, pdf_processor* proc) {
    const int id = startEvent('B');
    fz_try(ctx) { originalB(ctx, proc); }
    fz_always(ctx) { endEvent(id); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void wrappedTj(fz_context* ctx, pdf_processor* proc, char* text, size_t n) {
    // Observe source event only; deferred text callbacks are not assigned.
    const int id = startEvent('t');
    fz_try(ctx) { originalTj(ctx, proc, text, n); }
    fz_always(ctx) { endEvent(id); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void wrappedTJ(fz_context* ctx, pdf_processor* proc, pdf_obj* text) {
    const int id = startEvent('T');
    fz_try(ctx) { originalTJ(ctx, proc, text); }
    fz_always(ctx) { endEvent(id); }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void wrappedForm(fz_context* ctx, pdf_processor* proc, const char* name, pdf_obj* form) {
    Probe* s = activeProbe;
    int xref = 0;
    int invocation = 0;
    if (s) {
        if (!verifiedSimpleStream(ctx, form)) s->failed = true;
        // Keep MuPDF error handling and C++ vector mutation in separate frames.
        fz_try(ctx) { if (pdf_is_indirect(ctx, form)) xref = pdf_to_num(ctx, form); }
        fz_catch(ctx) { fz_report_error(ctx); s->failed = true; }
        try {
            if (!xref || s->frames.empty()) s->failed = true;
            else {
                ++s->frames.back().nextEvent; // count the Do in the parent container
                invocation = ++s->formSerial;
                s->frames.push_back({xref, invocation, 0});
            }
        } catch (...) { s->failed = true; }
    }
    fz_try(ctx) { originalDoForm(ctx, proc, name, form); }
    fz_always(ctx) {
        if (s && invocation && !s->frames.empty()) s->frames.pop_back();
    }
    fz_catch(ctx) { fz_rethrow(ctx); }
}
static void attach(pdf_processor* p) {
    originalS = p->op_S; originalF = p->op_f; originalB = p->op_B;
    originalTj = p->op_Tj; originalTJ = p->op_TJ; originalDoForm = p->op_Do_form;
    p->op_S = wrappedS; p->op_f = wrappedF; p->op_B = wrappedB;
    p->op_Tj = wrappedTj; p->op_TJ = wrappedTJ; p->op_Do_form = wrappedForm;
}
static size_t workingSet() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters = {};
    counters.cb = sizeof(counters);
    return GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))
        ? static_cast<size_t>(counters.WorkingSetSize) : 0;
#else
    return 0;
#endif
}
static void detach(pdf_processor* p) {
    if (!p) return;
    p->op_S = originalS; p->op_f = originalF; p->op_B = originalB;
    p->op_Tj = originalTj; p->op_TJ = originalTJ; p->op_Do_form = originalDoForm;
}
static bool runPage(fz_context* ctx, pdf_document* doc, int index, Probe* s) {
    pdf_page* page = nullptr;
    fz_device* dev = nullptr;
    pdf_processor* proc = nullptr;
    bool ok = false;
    fz_cookie cookie = {};
    fz_var(page); fz_var(dev); fz_var(proc);
    try { s->frames.push_back({0, 0, 0}); }
    catch (...) { return false; }
    fz_try(ctx) {
        page = pdf_load_page(ctx, doc, index);
        auto* pd = fz_new_derived_device(ctx, ProbeDevice);
        dev = &pd->super; pd->probe = s;
        dev->fill_path = fillPath;
        dev->stroke_path = strokePath;
        dev->fill_text = textFill;
        dev->stroke_text = textStroke;
        fz_rect box;
        fz_matrix matrix;
        pdf_page_transform(ctx, page, &box, &matrix);
        proc = pdf_new_run_processor(ctx, doc, dev, matrix, -1, "View",
                                     nullptr, nullptr, nullptr, nullptr, nullptr);
        pdf_obj* contents = pdf_page_contents(ctx, page);
        int xref = pdf_is_indirect(ctx, contents) ? pdf_to_num(ctx, contents) : -1;
        s->page = index;
        s->frames.front().xref = xref;
        if (xref <= 0) s->failed = true; // array /Contents has no proven member-stream locator
        else if (!verifiedSimpleStream(ctx, contents)) s->failed = true;
        attach(proc);
        activeProbe = s;
        pdf_process_contents(ctx, proc, doc, pdf_page_resources(ctx, page),
                             contents, &cookie, nullptr);
        if (cookie.errors || cookie.incomplete || cookie.abort) s->failed = true;
        pdf_close_processor(ctx, proc);
        fz_close_device(ctx, dev);
        ok = true;
    }
    fz_always(ctx) {
        activeProbe = nullptr;
        detach(proc);
        pdf_drop_processor(ctx, proc);
        fz_drop_device(ctx, dev);
        if (page) fz_drop_page(ctx, &page->super);
    }
    fz_catch(ctx) { fz_report_error(ctx); ok = false; }
    return ok && !s->failed;
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 4) {
        std::cerr << "usage: object_editing_m1a_probe file.pdf [expected-source-sha256] [generation]\n";
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) return 2;
    std::string bytes((std::istreambuf_iterator<char>(input)), {});
    const std::string fingerprint = Sha256::hashHex(bytes.data(), bytes.size());
    if (argc >= 3 && fingerprint != argv[2]) {
        std::cerr << "REJECT: stale locator / source fingerprint mismatch\n";
        return 1;
    }
    const int generation = argc == 4 ? std::atoi(argv[3]) : 1;
    if (generation <= 0) { std::cerr << "REJECT: invalid generation\n"; return 1; }
    pdffix::PdfSeparationEngine engine;
    std::string problem;
    if (!engine.loadDocument(argv[1], &problem)) {
        std::cerr << problem << '\n'; return 2;
    }
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 2;
    fz_register_document_handlers(ctx);
    pdf_document* doc = nullptr;
    bool passed = true;
    fz_try(ctx) { doc = pdf_open_document(ctx, argv[1]); }
    fz_catch(ctx) { fz_report_error(ctx); }
    if (!doc) { fz_drop_context(ctx); return 2; }
    for (int p = 0; p < engine.pageCount(); ++p) {
        Probe s; s.fingerprint = fingerprint; s.generation = generation;
        const size_t memBefore = workingSet();
        const auto startProbe = std::chrono::steady_clock::now();
        const bool ok = runPage(ctx, doc, p, &s);
        const auto endProbe = std::chrono::steady_clock::now();
        pdffix::PageObjects scanned;
        const bool scanOk = engine.scanObjects(p, &scanned, &problem);
        const auto endScan = std::chrono::steady_clock::now();
        int pathCallbacks = 0;
        for (const auto& e : s.events) {
            pathCallbacks += e.fill + e.stroke;
            std::cout << e.locator << " fill=" << e.fill << " stroke=" << e.stroke
                      << " callbacks=" << e.callbackStart << ".." << e.callbackEnd << '\n';
        }
        int paths = 0;
        std::vector<char> scannerChannels;
        std::vector<int> scannerIds;
        for (const auto& o : scanned.objects)
            if (o.kind == pdffix::ObjKind::Path) {
                ++paths;
                scannerChannels.push_back(o.fill.present ? 'f' : 's');
                scannerIds.push_back(o.id);
            }
        const bool comparable = ok && scanOk && !scanned.truncated && !s.stray &&
                                pathCallbacks == paths && s.pathChannels == scannerChannels;
        std::cout << "page=" << p << " processor_path_callbacks=" << pathCallbacks
                  << " scanner_paths=" << paths << " stray=" << s.stray
                  << " mapping=" << (comparable ? "candidate" : "REJECT")
                  << " probe_ms=" << std::chrono::duration<double, std::milli>(endProbe-startProbe).count()
                  << " scanner_ms=" << std::chrono::duration<double, std::milli>(endScan-endProbe).count()
                  << " working_set_delta_bytes=" << static_cast<long long>(workingSet()) -
                                                      static_cast<long long>(memBefore) << '\n';
        if (comparable)
            for (const auto& e : s.events) {
                std::cout << "  " << e.locator << " scanner_ids=";
                for (int i = e.callbackStart; i < e.callbackEnd; ++i)
                    std::cout << (i == e.callbackStart ? "" : ",")
                              << scannerIds[static_cast<size_t>(i)];
                std::cout << '\n';
            }
        passed &= comparable;
    }
    fz_drop_document(ctx, &doc->super);
    fz_drop_context(ctx);
    std::ifstream verify(argv[1], std::ios::binary);
    const std::string after((std::istreambuf_iterator<char>(verify)), {});
    if (Sha256::hashHex(after.data(), after.size()) != fingerprint) {
        std::cerr << "REJECT: source changed during read-only probe\n";
        passed = false;
    }
    return passed ? 0 : 1;
}
