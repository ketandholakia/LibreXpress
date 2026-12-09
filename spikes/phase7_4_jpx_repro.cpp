// Phase 7.4 JPX concurrency crash: isolated-process reproduction harness.
//
// Phase 7.3 observed: MuPDF 1.28.7 null-derefs when several threads fail a JPX header at the same
// time, with or without Phase 7 code (ImageDetail::None reproduces). The concurrent metadata test
// excludes the two JPX placeholder pages of phase7_metadata.pdf as a workaround; Phase 7.4 needs a
// verified containment strategy instead.
//
// This executable runs one scenario per process (the driver spikes/phase7_4_jpx_repro.py starts a
// fresh child per run with a timeout, so a crash or hang never disturbs anything else). Every
// concurrent scenario uses only documented application-level entry points: PdfSeparationEngine
// scanObjects (ImageDetail::None unless stated) and extractPage.
//
// Scenarios
//   single            control: 1 thread, 1 engine, scans the JPX pages of the pinned fixture.
//   same-engines      T threads, each its own engine, SAME PDF: the original failure report.
//   diff-engines      T/2 threads on generated malformed-JPX file A, T/2 on file B.
//   wide-engines      T threads, generated wide-window malformed JPX file (only this file).
//   render-vs-scan    engine A renders the wide file while engine B scans it.
//   valid-vs-broken   engine A renders a VALID JPX image (decode churn) while engine B scans the
//                     wide malformed file (header failure): corruption of an innocent thread.
//   shared-engine     T threads, ONE shared engine: the engine mutex serialises (control).
//   cloned-raw        raw MuPDF: one context with REAL mutex-backed locks, 4 fz_clone_context
//                     children scan concurrently (control: real shared locks are MuPDF's contract).
//   text-engines      T engines rendering a text page concurrently (harfbuzz fz_hb_secret exposure).
//
// Exit codes: 0 = scenario finished normally; 2 = usage; 3 = setup failure. A MuPDF crash shows up
// as an abnormal child exit code captured by the driver.
//
// usage: phase7_4_jpx_repro <scenario> <threads> <reps> <testdataDir> <tempDir>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}

using pdffix::PdfSeparationEngine;

namespace {

// ---------------------------------------------------------------- PDF construction ---------

/** Minimal single-object-per-offset PDF writer, same technique as the 7.2 adapter self-test. */
std::string assemblePdf(const std::vector<std::string>& objs) {
    std::string pdf = "%PDF-1.7\n";
    std::vector<size_t> offsets(objs.size(), 0);
    for (size_t i = 1; i < objs.size(); ++i) {
        offsets[i] = pdf.size();
        pdf += std::to_string(i) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefAt = pdf.size();
    pdf += "xref\n0 " + std::to_string(objs.size()) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i < objs.size(); ++i) {
        char line[32];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offsets[i]);
        pdf += line;
    }
    pdf += "trailer\n<< /Size " + std::to_string(objs.size()) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xrefAt) + "\n%%EOF\n";
    return pdf;
}

std::string u32be(unsigned v) {
    std::string s(4, '\0');
    s[0] = static_cast<char>((v >> 24) & 0xFF);
    s[1] = static_cast<char>((v >> 16) & 0xFF);
    s[2] = static_cast<char>((v >> 8) & 0xFF);
    s[3] = static_cast<char>(v & 0xFF);
    return s;
}
std::string u16be(unsigned v) {
    std::string s(2, '\0');
    s[0] = static_cast<char>((v >> 8) & 0xFF);
    s[1] = static_cast<char>(v & 0xFF);
    return s;
}

/** Minimal valid J2K codestream: 64x64, 1 component, 8-bit, 5/3, all packets empty (blank image).
 *  Parses and fully decodes under OpenJPEG; used as the innocent "valid JPX" party. */
std::string validJ2kCodestream() {
    std::string s;
    s += "\xFF\x4F";                       // SOC
    s += "\xFF\x51" + u16be(41);           // SIZ
    s += u16be(0);                         // Rsiz
    s += u32be(64) + u32be(64);            // Xsiz Ysiz
    s += u32be(0) + u32be(0);              // XOsiz YOsiz
    s += u32be(64) + u32be(64);            // XTsiz YTsiz
    s += u32be(0) + u32be(0);              // XTOsiz YTOsiz
    s += u16be(1);                         // Csiz
    s += "\x07\x01\x01";                   // Ssiz (8-bit unsigned), XRsiz, YRsiz
    s += "\xFF\x52" + u16be(12);           // COD
    s += "\x00";                           // Scod
    s += "\x00" + u16be(1) + "\x00";       // SGcod: LRCP, 1 layer, no MCT
    s += "\x00\x04\x04\x00\x01";           // SPcod: 0 decomp levels, 64x64 cblk, 5/3 reversible
    s += "\xFF\x5C" + u16be(7);            // QCD
    s += "\x40";                           // Sqcd: no quantization, 2 guard bits
    s += "\x80\x80\x80\x80";               // SPqcd: 4 subbands, exponent 16
    const size_t psot = 15;                // SOT marker .. end of tile-part data
    s += "\xFF\x90" + u16be(10) + u16be(0) + u32be(static_cast<unsigned>(psot)) + "\x00\x01";  // SOT
    s += "\xFF\x93";                       // SOD
    s += "\x00";                           // empty packet (all coefficients absent)
    s += "\xFF\xD9";                       // EOC
    return s;
}

/** Malformed JPX payload that keeps OpenJPEG busy before failing: JP2 signature + ftyp + jp2h/ihdr
 *  + jp2c with a SIZ declaring 4096 components (one large allocation) and then truncation before
 *  any SOT, so opj_read_header allocates and frees the image on every failing attempt. */
std::string wideMalformedJpxPayload() {
    std::string s;
    s += u32be(12) + "jP  " + "\x0D\x0A\x87\x0A";          // signature box
    s += u32be(20) + "ftyp" + "jp2 " + u32be(0) + "jp2 ";  // file type box
    s += u32be(22) + "jp2h";                               // jp2h header box
    s += u32be(14) + "ihdr" + u32be(4096) + u32be(4096) + "\x03\x07\x01\x00\x00\x00";  // ihdr
    s += u32be(8 + 2 + 12326 + 14 + 9) + "jp2c";           // jp2c with an over-declared length
    s += "\xFF\x4F";                                       // SOC
    s += "\xFF\x51" + u16be(41 + 3 * 4095);                // SIZ with Csiz = 4096
    s += u16be(0) + u32be(64) + u32be(64) + u32be(0) + u32be(0) + u32be(64) + u32be(64) + u32be(0) +
         u32be(0) + u16be(4096);
    for (int i = 0; i < 4096; ++i) s += "\x07\x01\x01";    // Ssiz/XRsiz/YRsiz per component
    s += "\xFF\x52" + u16be(12);                           // COD
    s += "\x00" + u16be(1) + "\x00" + "\x00\x04\x04\x00\x01";
    s += "\xFF\x5C" + u16be(7) + "\x40\x80\x80\x80\x80";   // QCD
    // truncation: no SOT/SOD -> opj_read_header fails after allocating the 4096-component image
    return s;
}

/** One page (200x200 pt) painting `imageStream` as /Im0 with a 100x100 pt placement. */
std::string oneImagePdf(const std::string& imageDictAndStream) {
    const std::string content = "q 100 0 0 100 50 50 cm /Im0 Do Q";
    std::vector<std::string> objs(6);
    objs[1] = "<< /Type /Catalog /Pages 2 0 R >>";
    objs[2] = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
    objs[3] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
              "/Resources << /XObject << /Im0 5 0 R >> >> /Contents 4 0 R >>";
    objs[4] = "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream";
    objs[5] = imageDictAndStream;
    return assemblePdf(objs);
}

std::string jpxImageXObject(const std::string& payload) {
    return "<< /Type /XObject /Subtype /Image /Width 64 /Height 64 /Filter /JPXDecode /Length " +
           std::to_string(payload.size()) + " >>\nstream\n" + payload + "\nendstream";
}

std::string writeTempFile(const std::string& dir, const char* name, const std::string& bytes) {
    const std::filesystem::path p = std::filesystem::path(dir) / name;
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    f.close();
    return p.string();
}

// ---------------------------------------------------------------- workers -------------------

struct ThreadStats {
    int scans = 0;
    int renders = 0;
    int scanFailures = 0;
};

/** Open + scan the two JPX pages of the pinned metadata fixture, in ImageDetail::None mode
 *  (exactly the production default scan: no Phase 7 observation code). */
void scanJpxPagesWorker(const std::string& file, int reps, ThreadStats* out) {
    PdfSeparationEngine engine;
    for (int i = 0; i < reps; ++i) {
        std::string err;
        if (!engine.loadDocument(file, &err)) { ++out->scanFailures; continue; }
        pdffix::PageObjects po;
        for (int p : {7, 8}) {
            std::string e;
            if (!engine.scanObjects(p, pdffix::ScanOptions{}, &po, nullptr, &e)) ++out->scanFailures;
            ++out->scans;
        }
    }
}

/** Open + scan every page of a generated one-page file. */
void scanWholeFileWorker(const std::string& file, int reps, ThreadStats* out) {
    PdfSeparationEngine engine;
    for (int i = 0; i < reps; ++i) {
        std::string err;
        if (!engine.loadDocument(file, &err)) { ++out->scanFailures; continue; }
        pdffix::PageObjects po;
        std::string e;
        if (!engine.scanObjects(0, pdffix::ScanOptions{}, &po, nullptr, &e)) ++out->scanFailures;
        ++out->scans;
    }
}

/** Render (extractPage) one page repeatedly: the draw device fully decodes JPX images. */
void renderWorker(const std::string& file, int page, int reps, ThreadStats* out) {
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(file, &err)) { ++out->scanFailures; return; }
    for (int i = 0; i < reps; ++i) {
        pdffix::PageSeparation sep;
        std::string e;
        if (!engine.extractPage(page, 300, &sep, &e)) ++out->scanFailures;
        ++out->renders;
    }
}

void renderWholeDocWorker(const std::string& file, int reps, ThreadStats* out) {
    PdfSeparationEngine engine;
    for (int i = 0; i < reps; ++i) {
        std::string err;
        if (!engine.loadDocument(file, &err)) { ++out->scanFailures; continue; }
        for (int p = 0; p < engine.pageCount(); ++p) {
            pdffix::PageSeparation sep;
            std::string e;
            if (!engine.extractPage(p, 200, &sep, &e)) ++out->scanFailures;
            ++out->renders;
        }
    }
}

/** Preflight (None-mode scans of all pages) on one engine while another thread scans. */
void preflightWorker(const std::string& file, int reps, ThreadStats* out) {
    PdfSeparationEngine engine;
    for (int i = 0; i < reps; ++i) {
        std::string err;
        if (!engine.loadDocument(file, &err)) { ++out->scanFailures; continue; }
        for (int p = 0; p < engine.pageCount(); ++p) {
            pdffix::PageObjects po;
            std::string e;
            if (!engine.scanObjects(p, pdffix::ScanOptions{}, &po, nullptr, &e)) ++out->scanFailures;
            ++out->scans;
        }
    }
}

// Barriers: every thread spins until the controller opens the gate, so all engines enter the
// affected decoder as simultaneously as std::thread allows.
class Gate {
public:
    void arriveAndOpen(int n) {
        --n;
        while (arrivals_.fetch_add(1) < n) std::this_thread::yield();
        open_.store(1, std::memory_order_release);
    }
    void wait() {
        arrivals_.fetch_add(1);
        while (!open_.load(std::memory_order_acquire)) std::this_thread::yield();
    }

private:
    std::atomic<int> arrivals_{0};
    std::atomic<int> open_{0};
};

/** Two-party scenarios: thread 0 drives one engine continuously while threads 1..n-1 scan the
 *  malformed-JPX file on independent engines. */
int runConcurrentPair(const std::string& scenario, int threads, int reps, const std::string& pinnedFixture,
                      const std::string& wideA, const std::string& validJpx, std::vector<ThreadStats>* statsP, Gate* gateP) {
    auto& stats = *statsP;
    Gate& gate = *gateP;
    std::thread a;
    std::vector<std::thread> ts;
    if (scenario == "render-vs-scan") {
        a = std::thread([&, threads] { gate.wait(); renderWorker(wideA, 0, reps * threads, &stats[0]); });
    } else if (scenario == "valid-vs-broken") {
        a = std::thread([&] { gate.wait(); renderWorker(validJpx, 0, reps * threads, &stats[0]); });
    } else {
        a = std::thread([&] { gate.wait(); preflightWorker(pinnedFixture, reps / 4 + 1, &stats[0]); });
    }
    for (int t = 1; t < threads; ++t)
        ts.emplace_back([&, t] { gate.wait(); scanWholeFileWorker(wideA, reps, &stats[static_cast<size_t>(t)]); });
    gate.arriveAndOpen(threads);
    a.join();
    for (auto& th : ts) th.join();
    if (scenario == "render-vs-scan")
        std::printf("render-vs-scan: renders=%d scans=%d failures=%d\n", stats[0].renders,
                    stats[1].scans + stats[static_cast<size_t>(threads - 1)].scans, stats[0].scanFailures);
    else if (scenario == "valid-vs-broken")
        std::printf("valid-vs-broken: validRenders=%d brokenScans=%d failures=%d\n", stats[0].renders, stats[1].scans,
                    stats[0].scanFailures + stats[1].scanFailures);
    else
        std::printf("preflight-vs-scan: preflightScans=%d scanScans=%d failures=%d\n", stats[0].scans, stats[1].scans,
                    stats[0].scanFailures + stats[1].scanFailures);
    return 0;
}

int run(int argc, char** argv) {
    if (argc != 6) { std::fprintf(stderr, "usage: %s <scenario> <threads> <reps> <testdataDir> <tempDir>\n", argv[0]); return 2; }
    const std::string scenario = argv[1];
    const int threads = std::atoi(argv[2]);
    const int reps = std::atoi(argv[3]);
    const std::string testdata = argv[4];
    const std::string tempDir = argv[5];
    if (threads <= 0 || reps <= 0) return 2;

    const std::string pinnedFixture = testdata + "/phase7_metadata.pdf";
    const std::string wideA = writeTempFile(tempDir, "phase7_4_jpx_wide_a.pdf", oneImagePdf(jpxImageXObject(wideMalformedJpxPayload())));
    const std::string wideB = writeTempFile(tempDir, "phase7_4_jpx_wide_b.pdf", oneImagePdf(jpxImageXObject(wideMalformedJpxPayload() + "\x00\x00\x00\x00")));
    const std::string validJpx = writeTempFile(tempDir, "phase7_4_jpx_valid.pdf", oneImagePdf(jpxImageXObject(validJ2kCodestream())));

    std::vector<ThreadStats> stats(static_cast<size_t>(threads) > 0 ? static_cast<size_t>(threads) : 1);
    Gate gate;

    // ---- controls that must not crash -------------------------------------------------------
    if (scenario == "single") {
        scanJpxPagesWorker(pinnedFixture, reps, &stats[0]);
        std::printf("single: scans=%d failures=%d\n", stats[0].scans, stats[0].scanFailures);
    } else if (scenario == "shared-engine") {
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(pinnedFixture, &err)) { std::fprintf(stderr, "open failed: %s\n", err.c_str()); return 3; }
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t)
            ts.emplace_back([&, t] {
                gate.wait();
                for (int i = 0; i < reps; ++i) {
                    pdffix::PageObjects po;
                    for (int p : {7, 8}) {
                        std::string e;
                        if (!engine.scanObjects(p, pdffix::ScanOptions{}, &po, nullptr, &e)) ++stats[static_cast<size_t>(t)].scanFailures;
                        ++stats[static_cast<size_t>(t)].scans;
                    }
                }
            });
        gate.arriveAndOpen(threads);
        for (auto& th : ts) th.join();
        int scans = 0, failures = 0;
        for (const auto& s : stats) { scans += s.scans; failures += s.scanFailures; }
        std::printf("shared-engine: threads=%d scans=%d failures=%d\n", threads, scans, failures);
    } else if (scenario == "cloned-raw") {
        // Raw MuPDF only: one parent context with REAL mutex-backed locks; every thread works on an
        // fz_clone_context of it (clones share the parent's lock set) and runs the JPX pages of the
        // pinned fixture through a draw device. Control scenario: real shared locks are the contract
        // the JPX/harfbuzz shims rely on, so this must complete without a crash.
        fz_locks_context locks;
        auto* mutexes = new std::mutex[3];
        locks.user = mutexes;
        locks.lock = [](void* user, int l) { static_cast<std::mutex*>(user)[l].lock(); };
        locks.unlock = [](void* user, int l) { static_cast<std::mutex*>(user)[l].unlock(); };
        fz_context* parent = fz_new_context(nullptr, &locks, FZ_STORE_DEFAULT);
        if (!parent) { delete[] mutexes; return 3; }
        fz_register_document_handlers(parent);
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t)
            ts.emplace_back([&, t] {
                fz_context* ctx = fz_clone_context(parent);
                if (!ctx) { ++stats[static_cast<size_t>(t)].scanFailures; return; }
                fz_document* d = nullptr;
                fz_var(d);
                fz_try(ctx) {
                    fz_disable_icc(ctx);
                    d = fz_open_document(ctx, pinnedFixture.c_str());
                    for (int i = 0; i < reps; ++i)
                        for (int p : {7, 8}) {
                            fz_page* page = fz_load_page(ctx, d, p);
                            fz_rect tb = fz_bound_page(ctx, page);
                            fz_pixmap* pix = fz_new_pixmap_with_bbox(ctx, fz_device_rgb(ctx), fz_round_rect(tb), nullptr, 0);
                            fz_device* dev = fz_new_draw_device(ctx, fz_identity, pix);
                            fz_run_page(ctx, page, dev, fz_identity, nullptr);
                            fz_close_device(ctx, dev);
                            fz_drop_device(ctx, dev);
                            fz_drop_pixmap(ctx, pix);
                            fz_drop_page(ctx, page);
                            ++stats[static_cast<size_t>(t)].scans;
                        }
                }
                fz_always(ctx) { fz_drop_document(ctx, d); }
                fz_catch(ctx) { fz_report_error(ctx); ++stats[static_cast<size_t>(t)].scanFailures; }
                fz_drop_context(ctx);
            });
        for (auto& th : ts) th.join();
        fz_drop_context(parent);
        delete[] mutexes;
        int scans = 0, failures = 0;
        for (const auto& s : stats) { scans += s.scans; failures += s.scanFailures; }
        std::printf("cloned-raw: threads=%d runs=%d failures=%d (shared-lock clone control)\n", threads, scans, failures);
    }

    // ---- concurrent scenarios (the crash candidates) ----------------------------------------
    else if (scenario == "render-vs-scan" || scenario == "valid-vs-broken" || scenario == "preflight-vs-scan") {
        if (threads < 2) { std::fprintf(stderr, "%s needs threads >= 2\n", scenario.c_str()); return 2; }
        return runConcurrentPair(scenario, threads, reps, pinnedFixture, wideA, validJpx, &stats, &gate);
    } else if (scenario == "same-engines" || scenario == "wide-engines") {
        const std::string file = scenario == "same-engines" ? pinnedFixture : wideA;
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t) {
            if (scenario == "same-engines")
                ts.emplace_back([&, t] { gate.wait(); scanJpxPagesWorker(file, reps, &stats[static_cast<size_t>(t)]); });
            else
                ts.emplace_back([&, t] { gate.wait(); scanWholeFileWorker(file, reps, &stats[static_cast<size_t>(t)]); });
        }
        gate.arriveAndOpen(threads);
        for (auto& th : ts) th.join();
        int scans = 0, failures = 0;
        for (const auto& s : stats) { scans += s.scans; failures += s.scanFailures; }
        std::printf("%s: threads=%d reps=%d scans=%d failures=%d\n", scenario.c_str(), threads, reps, scans, failures);
    } else if (scenario == "diff-engines") {
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t)
            ts.emplace_back([&, t] {
                gate.wait();
                scanWholeFileWorker((t % 2 == 0) ? wideA : wideB, reps, &stats[static_cast<size_t>(t)]);
            });
        gate.arriveAndOpen(threads);
        for (auto& th : ts) th.join();
        int scans = 0, failures = 0;
        for (const auto& s : stats) { scans += s.scans; failures += s.scanFailures; }
        std::printf("diff-engines: threads=%d scans=%d failures=%d\n", threads, scans, failures);
    } else if (scenario == "text-engines") {
        const std::string textPdf = testdata + "/text_embedded.pdf";
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t)
            ts.emplace_back([&, t] { gate.wait(); renderWholeDocWorker(textPdf, reps, &stats[static_cast<size_t>(t)]); });
        gate.arriveAndOpen(threads);
        for (auto& th : ts) th.join();
        int renders = 0, failures = 0;
        for (const auto& s : stats) { renders += s.renders; failures += s.scanFailures; }
        std::printf("text-engines: threads=%d renders=%d failures=%d\n", threads, renders, failures);
    } else {
        std::fprintf(stderr, "unknown scenario: %s\n", scenario.c_str());
        return 2;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) { return run(argc, argv); }
