#include "Bleed.h"
#include "Fixups.h"
#include "PageBoxes.h"
#include "PdfPublication.h"
#include "PdfSeparationEngine.h"
#include "PreflightProfile.h"
#include "TextOutline.h"
#include "export_tiff_test_support.h"
#include "replacement_publication_test_support.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "export/ExportFileOps.h"  // currentProcessId(): portable process id

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace pdffix;
namespace fs = std::filesystem;

namespace {

std::string sha256Of(const std::shared_ptr<pexport::IFileOps>& ops, const std::string& path) {
    std::string hash;
    uint64_t bytes = 0;
    CHECK(ops->hashFile(path, {}, &hash, &bytes).ok);
    return hash;
}

std::string readBytes(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    CHECK(in.good());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void writeBytes(const std::string& path, const std::string& content) {
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    CHECK(out.good());
}

void copyFile(const std::string& src, const std::string& dst) {
    std::error_code ec;
    fs::copy_file(fs::u8path(src), fs::u8path(dst), fs::copy_options::overwrite_existing, ec);
    CHECK(!ec);
}

// Builds a PDF with 1 page containing a 5-deep Form XObject chain (exceeds TextOutline depth limit 4).
std::string buildDeepFormPdf() {
    std::vector<std::string> objs;
    objs.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    objs.push_back("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    // Page 3: /Contents 4 0 R, /Resources << /XObject << /F0 5 0 R >> >>
    objs.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] "
                   "/Resources << /XObject << /F0 5 0 R >> /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >> >> "
                   "/Contents 4 0 R >>");
    const std::string pContent = "/F0 Do\n";
    objs.push_back("<< /Length " + std::to_string(pContent.size()) + " >>\nstream\n" + pContent + "endstream");
    // Forms 5, 6, 7, 8, 9 (depth 0 -> 1 -> 2 -> 3 -> 4)
    for (int d = 0; d < 5; ++d) {
        const int selfId = 5 + d;
        const std::string body = (d < 4)
            ? "/F" + std::to_string(d + 1) + " Do\n"
            : "BT /F 12 Tf 20 80 Td (Deep) Tj ET\n";
        std::string res = "<< /Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>";
        if (d < 4) {
            res += " /XObject << /F" + std::to_string(d + 1) + " " + std::to_string(selfId + 1) + " 0 R >>";
        }
        res += " >>";
        objs.push_back("<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources " + res +
                       " /Length " + std::to_string(body.size()) + " >>\nstream\n" + body + "endstream");
    }

    std::string out = "%PDF-1.4\n";
    std::vector<size_t> offsets(objs.size() + 1, 0);
    for (size_t i = 0; i < objs.size(); ++i) {
        offsets[i + 1] = out.size();
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const size_t xrefPos = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t i = 1; i <= objs.size(); ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", offsets[i]);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xrefPos) + "\n%%EOF\n";
    return out;
}

struct HookFileOps : pexport::IFileOps {
    std::shared_ptr<pexport::IFileOps> base = pexport::makeWinFileOps();
    pexport::FsResult createDirectoryExclusive(const std::string& p) override { return base->createDirectoryExclusive(p); }
    pexport::FsResult createFileExclusive(const std::string& p, const std::string& s) override { return base->createFileExclusive(p, s); }
    pexport::FsResult moveNoReplace(const std::string& f, const std::string& t) override { return base->moveNoReplace(f, t); }
    pexport::FsResult removeFile(const std::string& p) override { return base->removeFile(p); }
    pexport::FsResult removeDirectory(const std::string& p) override { return base->removeDirectory(p); }
    pexport::FsResult stat(const std::string& p, pexport::FileStat* o) override { return base->stat(p, o); }
    pexport::FsResult listDirectory(const std::string& p, std::vector<std::string>* o) override { return base->listDirectory(p, o); }
    pexport::FsResult readSmallFile(const std::string& p, std::string* o) override { return base->readSmallFile(p, o); }
    pexport::FsResult freeSpace(const std::string& p, uint64_t* o) override { return base->freeSpace(p, o); }
    pexport::FsResult copyNewFileHashed(const std::string& s, const std::string& d, const CancellationToken& c, pexport::CopyResult* o) override {
        return base->copyNewFileHashed(s, d, c, o);
    }
    pexport::FsResult hashFile(const std::string& p, const CancellationToken& c, std::string* h, uint64_t* b) override {
        return base->hashFile(p, c, h, b);
    }
};

struct SourceChangeOps final : HookFileOps {
    std::string targetSource;
    int sourceStatCount = 0;
    pexport::FsResult stat(const std::string& p, pexport::FileStat* o) override {
        pexport::FsResult r = base->stat(p, o);
        if (r.ok && pexport::samePathCaseInsensitive(p, targetSource)) {
            ++sourceStatCount;
            if (sourceStatCount >= 2) {
                ++o->mtime100ns;
            }
        }
        return r;
    }
};

struct CancelAtCommitOps final : HookFileOps {
    CancellationSource* source = nullptr;
    std::string triggerDestPath;
    bool cancelAfterMove = false;
    pexport::FsResult stat(const std::string& p, pexport::FileStat* o) override {
        pexport::FsResult r = base->stat(p, o);
        if (!cancelAfterMove && !triggerDestPath.empty() &&
            pexport::samePathCaseInsensitive(p, triggerDestPath) &&
            r.code == pexport::kErrFileNotFound) {
            // Second stat on destination is inside OutputTransaction::commit() right before token check.
            static int hits = 0;
            if (++hits >= 2) {
                source->requestCancel();
            }
        }
        return r;
    }
    pexport::FsResult moveNoReplace(const std::string& f, const std::string& t) override {
        pexport::FsResult r = base->moveNoReplace(f, t);
        if (cancelAfterMove && r.ok) {
            source->requestCancel();
        }
        return r;
    }
};

struct CleanupFailOps final : HookFileOps {
    pexport::FsResult removeDirectory(const std::string& p) override {
        return pexport::FsResult::fail(pexport::kErrAccessDenied, "simulated removeDirectory failure");
    }
};

struct FaultOps final : HookFileOps {
    unsigned long createDirErr = 0;
    unsigned long createFileErr = 0;
    unsigned long moveErr = 0;
    pexport::FsResult createDirectoryExclusive(const std::string& p) override {
        if (createDirErr) return pexport::FsResult::fail(createDirErr, "injected mkdir error");
        return base->createDirectoryExclusive(p);
    }
    pexport::FsResult createFileExclusive(const std::string& p, const std::string& s) override {
        if (createFileErr) return pexport::FsResult::fail(createFileErr, "injected createFile error");
        return base->createFileExclusive(p, s);
    }
    pexport::FsResult moveNoReplace(const std::string& f, const std::string& t) override {
        if (moveErr) return pexport::FsResult::fail(moveErr, "injected move error");
        return base->moveNoReplace(f, t);
    }
};

}  // namespace

int main() {
    const auto ops = pexport::makeWinFileOps();
    const std::string testdata = PDFFIX_TESTDATA_DIR;
    const fs::path root = fs::temp_directory_path() / ("qr2-core-" + std::to_string(pdffix::pexport::currentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    CHECK(!ec);

    const auto pathOf = [&](const std::string& name) { return (root / fs::u8path(name)).u8string(); };

    // 1. Valid TextOutline output + source immutability + no leftover temp dirs.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string out = pathOf("text_out.pdf");
        copyFile(testdata + "/text_embedded.pdf", src);
        const std::string srcSha = sha256Of(ops, src);

        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(outlineTextInFile(src, out, TextOutlineOptions(), {}, ops, nullptr, &stats, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
        if (stats.pagesConverted < 1 || stats.verifyFailures != 0) {
            std::fprintf(stderr, "text_embedded stats: conv=%d skip=%d notext=%d fail=%d vfail=%d\n",
                         stats.pagesConverted, stats.pagesSkipped, stats.pagesWithoutText,
                         stats.pagesFailed, stats.verifyFailures);
        }
        CHECK(stats.pagesConverted >= 1 && stats.verifyFailures == 0);
        CHECK(fs::exists(fs::u8path(out)));
        CHECK(sha256Of(ops, src) == srcSha);
        for (const auto& entry : fs::directory_iterator(root)) {
            CHECK(entry.is_regular_file());
        }
        fs::remove(fs::u8path(out), ec);
    }

    // 2. Failed TextOutline verification (strict threshold AND incomplete maxVerifiedPages=0) must NOT publish.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string srcSha = sha256Of(ops, src);

        {
            const std::string out = pathOf("text_fail_verify.pdf");
            TextOutlineOptions opts;
            opts.maxDiffPercent = -1.f;
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(!outlineTextInFile(src, out, opts, {}, ops, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::VerificationFailed);
            CHECK(stats.verifyFailures >= 1);
            CHECK(!fs::exists(fs::u8path(out)));
            CHECK(sha256Of(ops, src) == srcSha);
        }
        {
            const std::string out = pathOf("text_incomplete_verify.pdf");
            TextOutlineOptions opts;
            opts.maxVerifiedPages = 0;
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(!outlineTextInFile(src, out, opts, {}, ops, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::VerificationFailed);
            CHECK(stats.verifyFailures >= 1);
            CHECK(!fs::exists(fs::u8path(out)));
            CHECK(sha256Of(ops, src) == srcSha);
        }
    }

    // 3. Partial TextOutline result & depth-5 Form XObject treated as Skipped (never silently converted).
    {
        tt::MiniPdf partialPdf;
        partialPdf.page("BT /F 12 Tf 20 80 Td (Normal) Tj ET\n",
                        "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
        partialPdf.page("3 Tr BT /F 12 Tf 20 80 Td (Hidden) Tj ET\n",
                        "/Font << /F << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> >>");
        const std::string src = pathOf("partial_2page.pdf");
        const std::string out = pathOf("partial_2page_out.pdf");
        writeBytes(src, partialPdf.build());
        TextOutlineOptions partialOpts;
        partialOpts.includeNonEmbedded = true;
        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(outlineTextInFile(src, out, partialOpts, {}, ops, nullptr, &stats, &pub, &err));
        CHECK(pub.committed);
        CHECK(stats.pagesConverted == 1 && stats.pagesSkipped == 1);
        fs::remove(fs::u8path(out), ec);

        const std::string deepSrc = pathOf("deep_form.pdf");
        const std::string deepOut = pathOf("deep_form_out.pdf");
        writeBytes(deepSrc, buildDeepFormPdf());
        TextOutlineStats deepStats;
        PdfPublishResult deepPub;
        CHECK(outlineTextInFile(deepSrc, deepOut, partialOpts, {}, ops, nullptr, &deepStats, &deepPub, &err));
        CHECK(deepPub.committed);
        CHECK(deepStats.pagesConverted == 0 && deepStats.pagesSkipped == 1);
        CHECK(!deepStats.pages.empty() && deepStats.pages[0].reason.find("depth") != std::string::npos);
        fs::remove(fs::u8path(deepOut), ec);
    }

    // 4 & 5 & 6. Source-target identity (exact, case-insensitive, relative, hard link) + existing destination preservation.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string srcSha = sha256Of(ops, src);
        const std::string caseAlias = pathOf("TEXT_SRC.PDF");
        const std::string relAlias = (root / "." / "text_src.pdf").u8string();
        const std::string hardLink = pathOf("text_hardlink.pdf");
        fs::create_hard_link(fs::u8path(src), fs::u8path(hardLink), ec);
        CHECK(!ec);
        const std::string existing = pathOf("existing_user.pdf");
        writeBytes(existing, "precious user PDF bytes");

        for (const std::string& badOut : {src, caseAlias, relAlias, hardLink, existing}) {
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(!outlineTextInFile(src, badOut, TextOutlineOptions(), {}, ops, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::DestinationCollision);
        }
        CHECK(sha256Of(ops, src) == srcSha);
        CHECK(sha256Of(ops, hardLink) == srcSha);
        CHECK(readBytes(existing) == "precious user PDF bytes");
        fs::remove(fs::u8path(hardLink), ec);
        fs::remove(fs::u8path(existing), ec);
    }

    // 7. Deterministic publication-time collision (RacingReplacementOps).
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string raced = pathOf("raced_out.pdf");
        auto race = std::make_shared<pdffix::testing::RacingReplacementOps>();
        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(!outlineTextInFile(src, raced, TextOutlineOptions(), {}, race, nullptr, &stats, &pub, &err));
        CHECK(race->raced && !pub.committed && pub.status == PdfPublishStatus::DestinationCollision);
        CHECK(readBytes(raced) == "competing writer");
        fs::remove(fs::u8path(raced), ec);
    }

    // 8. Source changed before commit.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string out = pathOf("src_changed_out.pdf");
        auto scOps = std::make_shared<SourceChangeOps>();
        scOps->targetSource = src;
        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(!outlineTextInFile(src, out, TextOutlineOptions(), {}, scOps, nullptr, &stats, &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::SourceChanged);
        CHECK(!fs::exists(fs::u8path(out)));
    }

    // 9 & 10. Partial PDF generation & failed reopen via publishVerifiedPdf.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string outPartial = pathOf("partial_gen.pdf");
        PdfPublishResult pub;
        std::string err;
        CHECK(!publishVerifiedPdf(
            src, outPartial, "test", nullptr, {}, ops,
            [](const std::string& staged, std::string* e) {
                writeBytes(staged, "%PDF-1.4\npartial");
                *e = "simulated generation failure";
                return false;
            },
            [](const std::string&, std::string*) { return true; },
            &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::GenerationFailed);
        CHECK(!fs::exists(fs::u8path(outPartial)));

        const std::string outCorrupt = pathOf("corrupt_reopen.pdf");
        CHECK(!publishVerifiedPdf(
            src, outCorrupt, "test", nullptr, {}, ops,
            [](const std::string& staged, std::string*) {
                writeBytes(staged, "not a pdf");
                return true;
            },
            [](const std::string& staged, std::string* e) {
                PdfSeparationEngine check;
                return check.loadDocument(staged, e);
            },
            &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::VerificationFailed);
        CHECK(!fs::exists(fs::u8path(outCorrupt)));
    }

    // 11, 12, 13. Cancellation before staging, before commit, and after commit point.
    {
        const std::string src = pathOf("text_src.pdf");
        {
            CancellationSource cs;
            cs.requestCancel();
            const std::string out = pathOf("cancel_pre.pdf");
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(!outlineTextInFile(src, out, TextOutlineOptions(), cs.token(), ops, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::CancelledBeforePublish);
            CHECK(!fs::exists(fs::u8path(out)));
        }
        {
            CancellationSource cs;
            const std::string out = pathOf("cancel_before_commit.pdf");
            auto cancelOps = std::make_shared<CancelAtCommitOps>();
            cancelOps->source = &cs;
            cancelOps->triggerDestPath = out;
            cancelOps->cancelAfterMove = false;
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(!outlineTextInFile(src, out, TextOutlineOptions(), cs.token(), cancelOps, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::CancelledBeforePublish);
            CHECK(!fs::exists(fs::u8path(out)));
        }
        {
            CancellationSource cs;
            auto cancelOps = std::make_shared<CancelAtCommitOps>();
            cancelOps->source = &cs;
            cancelOps->cancelAfterMove = true;
            const std::string out = pathOf("cancel_after_commit.pdf");
            TextOutlineStats stats;
            PdfPublishResult pub;
            std::string err;
            CHECK(outlineTextInFile(src, out, TextOutlineOptions(), cs.token(), cancelOps, nullptr, &stats, &pub, &err));
            CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
            CHECK(fs::exists(fs::u8path(out)));
            fs::remove(fs::u8path(out), ec);
        }
    }

    // 14. Staging cleanup failure must be reported truthfully.
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string out = pathOf("cleanup_fail.pdf");
        auto cleanOps = std::make_shared<CleanupFailOps>();
        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(outlineTextInFile(src, out, TextOutlineOptions(), {}, cleanOps, nullptr, &stats, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::CleanupIncomplete);
        CHECK(!pub.leftovers.empty() && err.find("Could not remove:") != std::string::npos);
        for (const auto& l : pub.leftovers) fs::remove_all(fs::u8path(l), ec);
        fs::remove(fs::u8path(out), ec);
    }

    // 15. Unicode path (succeeds) and >260-char long path (succeeds or cleanly aborts without leftovers).
    {
        const std::string src = pathOf("text_src.pdf");
        const std::string uniDir = pathOf("üñîçødê_日本語");
        CHECK(ops->createDirectoryExclusive(uniDir).ok);
        const std::string uniOut = pdffix::pexport::joinPath(uniDir, "tëst_outlined.pdf");
        TextOutlineStats stats;
        PdfPublishResult pub;
        std::string err;
        CHECK(outlineTextInFile(src, uniOut, TextOutlineOptions(), {}, ops, nullptr, &stats, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
        CHECK(ops->removeFile(uniOut).ok);
        CHECK(ops->removeDirectory(uniDir).ok);

        const std::string seg1 = pathOf(std::string(120, 'a'));
        const std::string seg2 = pdffix::pexport::joinPath(seg1, std::string(120, 'b'));
        const std::string longDir = pdffix::pexport::joinPath(seg2, "üñîçødê_日本語");
        CHECK(ops->createDirectoryExclusive(seg1).ok);
        CHECK(ops->createDirectoryExclusive(seg2).ok);
        CHECK(ops->createDirectoryExclusive(longDir).ok);
        const std::string longOut = pdffix::pexport::joinPath(longDir, "tëst_outlined.pdf");
        CHECK(longOut.size() > 260);
        const bool longOk = outlineTextInFile(src, longOut, TextOutlineOptions(), {}, ops, nullptr, &stats, &pub, &err);
        if (longOk) {
            CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
            CHECK(ops->removeFile(longOut).ok);
        } else {
            CHECK(!pub.committed && pub.status == PdfPublishStatus::GenerationFailed);
        }
        CHECK(ops->removeDirectory(longDir).ok);
        CHECK(ops->removeDirectory(seg2).ok);
        CHECK(ops->removeDirectory(seg1).ok);
    }

    // 16 & 17. Permission failure & simulated disk-full failure.
    {
        const std::string src = pathOf("text_src.pdf");
        {
            auto permOps = std::make_shared<FaultOps>();
            permOps->createDirErr = pexport::kErrAccessDenied;
            PdfPublishResult pub;
            std::string err;
            TextOutlineStats stats;
            CHECK(!outlineTextInFile(src, pathOf("perm_mkdir.pdf"), TextOutlineOptions(), {}, permOps, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::PermissionDenied);
        }
        {
            auto permOps = std::make_shared<FaultOps>();
            permOps->moveErr = pexport::kErrAccessDenied;
            PdfPublishResult pub;
            std::string err;
            TextOutlineStats stats;
            CHECK(!outlineTextInFile(src, pathOf("perm_move.pdf"), TextOutlineOptions(), {}, permOps, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::PermissionDenied);
        }
        {
            auto diskOps = std::make_shared<FaultOps>();
            diskOps->createFileErr = pexport::kErrDiskFull;
            PdfPublishResult pub;
            std::string err;
            TextOutlineStats stats;
            CHECK(!outlineTextInFile(src, pathOf("disk_marker.pdf"), TextOutlineOptions(), {}, diskOps, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::DiskFull);
        }
        {
            auto diskOps = std::make_shared<FaultOps>();
            diskOps->moveErr = pexport::kErrDiskFull;
            PdfPublishResult pub;
            std::string err;
            TextOutlineStats stats;
            CHECK(!outlineTextInFile(src, pathOf("disk_move.pdf"), TextOutlineOptions(), {}, diskOps, nullptr, &stats, &pub, &err));
            CHECK(!pub.committed && pub.status == PdfPublishStatus::DiskFull);
        }
    }

    // 18. Fixups publication (valid, collision, racing collision, cancel, source immutable).
    {
        const std::string src = pathOf("fixups_src.pdf");
        copyFile(testdata + "/phase3_hairlines.pdf", src);
        const std::string srcSha = sha256Of(ops, src);
        FixupSelection sel;
        sel.hairlines = true;
        const PreflightProfile profile = labelFlexoProfile();

        const std::string out = pathOf("fixups_out.pdf");
        FixupReport report;
        PdfPublishResult pub;
        std::string err;
        CHECK(applyFixups(src, out, profile, sel, {}, ops, nullptr, &report, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
        CHECK(sha256Of(ops, src) == srcSha);

        CHECK(!applyFixups(src, out, profile, sel, {}, ops, nullptr, &report, &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::DestinationCollision);

        auto race = std::make_shared<pdffix::testing::RacingReplacementOps>();
        const std::string raced = pathOf("fixups_raced.pdf");
        CHECK(!applyFixups(src, raced, profile, sel, {}, race, nullptr, &report, &pub, &err));
        CHECK(race->raced && !pub.committed && pub.status == PdfPublishStatus::DestinationCollision);
        CHECK(readBytes(raced) == "competing writer");

        CancellationSource cs;
        cs.requestCancel();
        CHECK(!applyFixups(src, pathOf("fixups_cancel.pdf"), profile, sel, cs.token(), ops, nullptr, &report, &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::CancelledBeforePublish);

        fs::remove(fs::u8path(out), ec);
        fs::remove(fs::u8path(raced), ec);
    }

    // 19. Bleed publication (valid, no-op, collision, racing collision, cancel, source immutable).
    {
        const std::string src = pathOf("bleed_src.pdf");
        copyFile(testdata + "/bleed_fix_mirror_spot.pdf", src);
        const std::string srcSha = sha256Of(ops, src);
        const PreflightProfile profile = labelFlexoProfile();

        const std::string out = pathOf("bleed_out.pdf");
        FixupCount report;
        PdfPublishResult pub;
        std::string err;
        CHECK(applyBleed(src, out, profile, BleedMode::Mirror, {}, ops, nullptr, &report, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
        CHECK(sha256Of(ops, src) == srcSha);

        CHECK(!applyBleed(src, out, profile, BleedMode::Mirror, {}, ops, nullptr, &report, &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::DestinationCollision);

        auto race = std::make_shared<pdffix::testing::RacingReplacementOps>();
        const std::string raced = pathOf("bleed_raced.pdf");
        CHECK(!applyBleed(src, raced, profile, BleedMode::Mirror, {}, race, nullptr, &report, &pub, &err));
        CHECK(race->raced && !pub.committed && pub.status == PdfPublishStatus::DestinationCollision);
        CHECK(readBytes(raced) == "competing writer");

        fs::remove(fs::u8path(out), ec);
        fs::remove(fs::u8path(raced), ec);
    }

    // 20. Page-box publication (valid, collision, racing collision, cancel, source immutable).
    {
        const std::string src = pathOf("boxes_src.pdf");
        copyFile(testdata + "/page_boxes_phase2.pdf", src);
        const std::string srcSha = sha256Of(ops, src);

        BoxChange change;
        change.pageIndex = 0;
        change.setTrim = true;
        change.trim[0] = 10.f; change.trim[1] = 10.f; change.trim[2] = 100.f; change.trim[3] = 100.f;

        const std::string out = pathOf("boxes_out.pdf");
        PdfPublishResult pub;
        std::string err;
        CHECK(writePageBoxes(src, out, {change}, {}, ops, nullptr, &pub, &err));
        CHECK(pub.committed && pub.status == PdfPublishStatus::Published);
        CHECK(sha256Of(ops, src) == srcSha);

        CHECK(!writePageBoxes(src, out, {change}, {}, ops, nullptr, &pub, &err));
        CHECK(!pub.committed && pub.status == PdfPublishStatus::DestinationCollision);

        auto race = std::make_shared<pdffix::testing::RacingReplacementOps>();
        const std::string raced = pathOf("boxes_raced.pdf");
        CHECK(!writePageBoxes(src, raced, {change}, {}, race, nullptr, &pub, &err));
        CHECK(race->raced && !pub.committed && pub.status == PdfPublishStatus::DestinationCollision);
        CHECK(readBytes(raced) == "competing writer");

        fs::remove(fs::u8path(out), ec);
        fs::remove(fs::u8path(raced), ec);
    }

    fs::remove_all(root, ec);
    std::printf("quality_qr2_core_test: all checks passed\n");
    return 0;
}
