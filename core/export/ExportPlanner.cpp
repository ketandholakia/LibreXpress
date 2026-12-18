#include "export/ExportPlanner.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include "export/ExportFileOps.h"  // samePathCaseInsensitive
#include "export/ExportManifest.h"
#include "export/ExportValidation.h"
#include "export/Sha256.h"

namespace pdffix::pexport {
namespace {

constexpr std::uint64_t kStripTargetBytes = 262144;  // rows-per-strip target (planning constant; the writer may differ in 8.2)
constexpr std::uint64_t kIfdAllowance = 4096;        // tags, resolution, ink names, software string, alignment padding
constexpr std::uint64_t kHeaderClassic = 8, kHeaderBig = 16;

void err(ExportPlan& p, const char* code, const std::string& msg) { p.issues.push_back({IssueSeverity::Error, code, msg}); }
void warn(ExportPlan& p, const char* code, const std::string& msg) { p.issues.push_back({IssueSeverity::Warning, code, msg}); }

bool mulAdd(std::uint64_t* acc, std::uint64_t a, std::uint64_t b) {
    std::uint64_t t = 0;
    return checkedMul(a, b, &t) && checkedAdd(*acc, t, acc);
}

std::uint64_t deflateBound(std::uint64_t n) { return n + (n >> 12) + (n >> 14) + (n >> 25) + 13; }          // zlib compressBound
std::uint64_t lzwBound(std::uint64_t n) { return 3 * (n + n / 3838 + 4) / 2 + 16; }                         // 12-bit codes + clear codes

std::string describeScope(const PageScope& s) {
    switch (s.kind) {
        case PageScopeKind::AllPages: return "all pages";
        case PageScopeKind::CurrentPage: return "current page " + std::to_string(s.currentPageIndex + 1);
        case PageScopeKind::SinglePage: return "page " + std::to_string(s.singlePageIndex + 1);
        case PageScopeKind::CustomRange: return "pages " + s.rangeText;
    }
    return "?";
}

int digits(int n) { int d = 1; while (n >= 10) { n /= 10; ++d; } return d; }
std::string pad(int n, int w) { std::string s = std::to_string(n); while (static_cast<int>(s.size()) < w) s = "0" + s; return s; }

// number of UTF-16 code units, which is what MAX_PATH counts
size_t utf16Len(const std::string& u) {
    size_t n = 0;
    for (size_t i = 0; i < u.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(u[i]);
        if ((c & 0xC0) == 0x80) continue;
        n += (c >= 0xF0) ? 2 : 1;
    }
    return n;
}

}  // namespace

std::uint64_t planePayloadBytes(std::uint32_t w, std::uint32_t h, int samples, int bits, bool* overflow) {
    std::uint64_t bitsPerRow = 0, rowBytes = 0, total = 0;
    if (!checkedMul(w, static_cast<std::uint64_t>(samples) * static_cast<std::uint64_t>(bits), &bitsPerRow)) { *overflow = true; return 0; }
    rowBytes = (bitsPerRow + 7) / 8;
    if (!checkedMul(rowBytes, h, &total)) { *overflow = true; return 0; }
    return total;
}

std::string computeTechnicalInkFoldKey(const ExportSettings& settings, const SourceIdentity& source,
                                       const std::vector<int>& pageIndices,
                                       const std::vector<std::string>& technicalInks) {
    std::vector<int> sortedPages = pageIndices;
    std::sort(sortedPages.begin(), sortedPages.end());
    sortedPages.erase(std::unique(sortedPages.begin(), sortedPages.end()), sortedPages.end());

    std::vector<std::string> sortedInks = technicalInks;
    std::sort(sortedInks.begin(), sortedInks.end());
    sortedInks.erase(std::unique(sortedInks.begin(), sortedInks.end()), sortedInks.end());

    std::ostringstream o;
    o << "qr5a.techfold.v1\n"
      << source.sha256 << "\n"
      << static_cast<int>(source.kind) << "\n"
      << source.generation << "\n"
      << source.previewRevision << "\n"
      << static_cast<int>(settings.colorMode) << "\n"
      << static_cast<int>(settings.compositeInks.technicalInks) << "\n";
    for (int p : sortedPages) o << "p:" << p << "\n";
    for (const auto& ink : sortedInks) o << "i:" << ink << "\n";
    const std::string payload = o.str();
    return Sha256::hashHex(payload.data(), payload.size());
}

SizeBound planeSizeBound(std::uint32_t w, std::uint32_t h, int samples, int bits, TiffCompression c, TiffContainer container, bool* overflow) {
    SizeBound b;
    const std::uint64_t rowBytes = (static_cast<std::uint64_t>(w) * samples * bits + 7) / 8;  // w<2^32, samples<=4, bits<=8: < 2^37
    bool of = false;
    const std::uint64_t payload = planePayloadBytes(w, h, samples, bits, &of);
    if (of || rowBytes == 0 || h == 0) { *overflow = true; return b; }
    const std::uint64_t rps = rowBytes >= kStripTargetBytes ? 1 : std::min<std::uint64_t>(h, kStripTargetBytes / rowBytes);
    const std::uint64_t strips = (h + rps - 1) / rps;
    std::uint64_t tables = 0;
    if (!checkedMul(strips, 2 * (container == TiffContainer::BigTiff ? 8 : 4), &tables)) { *overflow = true; return b; }

    std::uint64_t data = 0;
    bool proven = true;
    const std::uint64_t fullStrips = h / rps, rem = h % rps;
    auto perStrip = [&](auto bound) {
        std::uint64_t t = 0;
        bool ok = mulAdd(&t, fullStrips, bound(rps * rowBytes)) && (rem == 0 || mulAdd(&t, 1, bound(rem * rowBytes)));
        if (!ok) *overflow = true;
        return t;
    };
    switch (c) {
        case TiffCompression::None: data = payload; break;
        case TiffCompression::PackBits: {
            // worst case: literal runs of 128 bytes cost one header byte; libtiff encodes row by row
            std::uint64_t perRow = rowBytes + (rowBytes + 127) / 128, t = 0;
            if (!checkedMul(perRow, h, &t)) *overflow = true;
            data = t;
            break;
        }
        case TiffCompression::Deflate:
        case TiffCompression::DeflatePredictor: data = perStrip(deflateBound); break;
        case TiffCompression::Lzw:
        case TiffCompression::LzwPredictor: data = perStrip(lzwBound); break;
        case TiffCompression::CcittG4:
            data = payload;  // heuristic only: G4 can expand on pathological input and no proof is attempted
            proven = false;
            break;
    }
    std::uint64_t total = 0;
    if (!checkedAdd(data, tables, &total) || !checkedAdd(total, kIfdAllowance, &total)) *overflow = true;
    b.bytes = total;
    b.proven = proven;
    return b;
}

ExportPlan planExport(const ExportSettings& s, const SourceIdentity& source, const DocumentFacts& facts) {
    ExportPlan plan;
    plan.source = source;
    plan.format = s.format;
    plan.requestedScope = describeScope(s.pages);

    // 1. settings validation (pure)
    for (auto& i : validateSettings(s)) plan.issues.push_back(i);
    if (source.sha256.empty() || source.path.empty()) err(plan, "source.identity_missing", "The source identity (path and checksum) is incomplete.");
    if (source.generation != s.source.generation) err(plan, "source.generation_mismatch", "The snapshot was taken for a different document generation than the request.");
    if (source.kind != s.source.kind) err(plan, "source.kind_mismatch", "The snapshot kind differs from the requested source kind.");
    if (s.source.kind == SourceKind::AcceptedAfterPreview && source.previewRevision != s.source.previewRevision)
        err(plan, "source.revision_mismatch", "The snapshot was taken at a different preview revision than the request.");
    if (hasErrors(plan.issues)) return plan;  // nothing below is meaningful with invalid settings

    // 2. pages
    if (facts.pageCount <= 0 || static_cast<int>(facts.pages.size()) != facts.pageCount) {
        err(plan, "doc.facts", "The document facts are inconsistent (page count vs page data).");
        return plan;
    }
    std::vector<int> pages;
    if (!resolvePages(s.pages, facts.pageCount, s.limits, &pages, &plan.issues)) return plan;
    for (int pg : pages) {
        PlannedPage pp;
        pp.pageIndex = pg;
        std::vector<ExportIssue> local;
        bool ok = selectPageBox(facts.pages[static_cast<size_t>(pg)], s.pageBox, &pp.box, &local);
        for (auto& i : local) {
            i.message = "Page " + std::to_string(pg + 1) + ": " + i.message;
            plan.issues.push_back(i);
        }
        if (!ok) continue;
        local.clear();
        if (!computeRasterSize(pp.box.widthPt, pp.box.heightPt, s.dpi, s.limits, &pp.raster, &local)) {
            for (auto& i : local) { i.message = "Page " + std::to_string(pg + 1) + ": " + i.message; plan.issues.push_back(i); }
            continue;
        }
        if (pp.box.requiresAdjustedCropBox) plan.needsAdjustedPdf = true;
        plan.pages.push_back(pp);
    }
    if (hasErrors(plan.issues)) return plan;
    if (plan.needsAdjustedPdf) {
        plan.adjustedPdfCopyBytes = source.sizeBytes;
        warn(plan, "geometry.adjusted_pdf_required",
             "The selected box extends beyond the CropBox on at least one page; a temporary adjusted copy of the PDF is needed for rendering (the original is never changed).");
    }

    // 3. inks
    plan.inventory = buildInkInventory(pages, facts.pageInks);
    const bool plates = s.colorMode == TiffColorMode::Plates && s.format == ExportFormat::Tiff;
    if (facts.pageInks.empty() && plates) {
        err(plan, "ink.inventory_unavailable", "Plate export needs an ink inventory of the document; none was supplied.");
        return plan;
    }
    if (plates) {
        // Phase 8.3 identity gates. Unknown PRESENCE stays a warning (the 8.1 rule: never skipped silently; plate pixels
        // are still rendered faithfully from MuPDF's own separation metadata). Broken IDENTITY or content is a refusal:
        // damaged measurement, colorants MuPDF folds into the process plates, and names that cannot be preserved.
        for (int pg : pages) {
            const PageInkReport* r = nullptr;
            for (const auto& rr : facts.pageInks) if (rr.pageIndex == pg) { r = &rr; break; }
            if (r && r->measurementErrors > 0)
                err(plan, "ink.measurement_errors", "Page " + std::to_string(pg + 1) + ": MuPDF reported " + std::to_string(r->measurementErrors) +
                        " content-affecting error(s) while measuring ink coverage; the page content is damaged and is not exported.");
            if (r)
                for (const auto& issue : r->issues) {
                    if (issue.code == "ink.folded_by_renderer" || issue.code == "ink.name_too_long")
                        err(plan, issue.code.c_str(), issue.message);
                    else
                        warn(plan, issue.code.c_str(), issue.message);
                }
        }
        if (hasErrors(plan.issues)) return plan;
    }
    bool anyUnavailable = false;
    for (const auto& e : plan.inventory.inks)
        for (auto p : e.presence)
            if (p == InkPresence::Unavailable) anyUnavailable = true;
    if (anyUnavailable) warn(plan, "ink.unavailable", "Ink presence could not be determined on some pages; affected plates are written, not skipped.");

    // output inks (plates) in inventory order; explicit but missing inks follow in the order given
    std::vector<InkInventoryEntry> outInv;
    if (plates) {
        for (const auto& e : plan.inventory.inks)
            if (inkSelected(s.inks, e.ink)) outInv.push_back(e);
        if (s.inks.mode == InkSelectionMode::Explicit) {
            for (const auto& want : s.inks.explicitInks) {
                bool found = false;
                for (const auto& e : outInv) if (e.ink.sameInk(want)) found = true;
                if (found) continue;
                InkInventoryEntry m;
                m.ink = want;
                if (m.ink.category == InkCategory::Spot && !m.ink.isProcess()) m.ink.category = classifyInk(m.ink.name);
                m.pages = pages;
                m.presence.assign(pages.size(), InkPresence::Absent);
                outInv.push_back(m);
                warn(plan, "ink.explicit_not_found", "Selected ink '" + want.name + "' does not occur in the document; it is treated as absent on every page.");
            }
        }
        if (outInv.empty()) {
            err(plan, "ink.none_selected", "The ink selection matches no ink in the document.");
            return plan;
        }
        for (const auto& e : outInv) plan.outputInks.push_back(e.ink);
    } else {
        std::vector<std::string> visibleTechFold;
        std::vector<std::string> visibleTechOmit;
        bool anyUnknownIdentity = false;
        for (const auto& pi : facts.pageInks) {
            for (const auto& pp : plan.pages) {
                if (pi.pageIndex == pp.pageIndex && !pi.identityAvailable) { anyUnknownIdentity = true; break; }
            }
        }
        for (const auto& e : plan.inventory.inks) {
            if (e.ink.isProcess()) { plan.compositeFolded.push_back(e.ink.name); continue; }
            const bool ordinary = e.ink.category == InkCategory::Spot;
            const SpotFoldPolicy pol = ordinary ? s.compositeInks.ordinarySpots : s.compositeInks.technicalInks;
            (pol == SpotFoldPolicy::FoldIntoComposite ? plan.compositeFolded : plan.compositeOmitted).push_back(e.ink.name);
            if (!ordinary) {
                bool anyVisibleOrUnknown = false;
                for (InkPresence pr : e.presence) {
                    if (pr != InkPresence::Absent) { anyVisibleOrUnknown = true; break; }
                }
                if (anyVisibleOrUnknown) {
                    if (pol == SpotFoldPolicy::FoldIntoComposite) visibleTechFold.push_back(e.ink.name);
                    else visibleTechOmit.push_back(e.ink.name);
                }
            }
        }
        auto joinNames = [](const std::vector<std::string>& names) {
            std::string out;
            for (size_t i = 0; i < names.size(); ++i) {
                if (i > 0) out += ", ";
                out += names[i];
            }
            return out;
        };
        if (s.compositeInks.technicalInks == SpotFoldPolicy::FoldIntoComposite) {
            if (anyUnknownIdentity && !visibleTechFold.empty()) {
                err(plan, "ink.technical_identity_unknown",
                    "Technical ink identity could not be verified on all selected pages (" + joinNames(visibleTechFold) +
                        "); composite folding is refused.");
            } else if (!visibleTechFold.empty()) {
                std::vector<int> pageIndices;
                pageIndices.reserve(plan.pages.size());
                for (const auto& pp : plan.pages) pageIndices.push_back(pp.pageIndex);
                plan.technicalFoldKey = computeTechnicalInkFoldKey(s, source, pageIndices, visibleTechFold);
                const std::string msg =
                    "Composite output will convert the following technical inks into composite channels: " +
                    joinNames(visibleTechFold) +
                    ". Use separation TIFF if these inks must remain independent printing plates.";
                if (!s.compositeInks.acknowledgeTechnicalInkFold ||
                    s.compositeInks.acknowledgedTechnicalFoldKey != plan.technicalFoldKey) {
                    err(plan, "ink.technical_fold_unacknowledged", msg);
                } else {
                    warn(plan, "ink.technical_fold_acknowledged", msg);
                }
            }
        } else if (!visibleTechOmit.empty()) {
            warn(plan, "ink.technical_omitted",
                 "The following Print-visible technical inks are omitted from composite output: " +
                     joinNames(visibleTechOmit) +
                     ". Use separation TIFF if these inks must remain independent printing plates.");
        }
    }

    // 4. planned files
    const int bits = s.bitDepth == TiffBitDepth::Bits1 ? 1 : 8;
    const int samples = s.bitDepth == TiffBitDepth::Bits1 ? 1 : samplesPerPixel(s.colorMode);
    const int pageNumWidth = std::max(3, digits(facts.pageCount));
    const std::string base = sanitizeFileComponent(s.destination.baseName, 80);

    struct Draft { std::string stem; std::vector<PlannedPlane> planes; };
    std::vector<Draft> drafts;
    auto pageName = [&](int pg) { return "_p" + pad(pg + 1, pageNumWidth); };
    // Process inks always get their one-letter printing convention; spot/technical inks keep their (sanitised) name.
    auto inkName = [&](const InkIdentity& i) {
        switch (i.channel) {
            case ProcessChannel::Cyan: return std::string("_C");
            case ProcessChannel::Magenta: return std::string("_M");
            case ProcessChannel::Yellow: return std::string("_Y");
            case ProcessChannel::Black: return std::string("_K");
            case ProcessChannel::None: break;
        }
        return "_" + sanitizeFileComponent(i.name, 40);
    };

    if (!plates) {
        if (s.layout == TiffLayout::SingleFile) {
            Draft d; d.stem = base;
            for (auto& pp : plan.pages) d.planes.push_back({pp.pageIndex, -1, false});
            drafts.push_back(d);
        } else {
            for (auto& pp : plan.pages) drafts.push_back({base + pageName(pp.pageIndex), {{pp.pageIndex, -1, false}}});
        }
    } else if (s.layout == TiffLayout::FilePerInk) {
        for (size_t k = 0; k < outInv.size(); ++k) {
            Draft d; d.stem = base + inkName(outInv[k].ink);
            bool anyNotAbsent = false;
            for (size_t j = 0; j < plan.pages.size(); ++j) {
                const bool absent = outInv[k].presence[j] == InkPresence::Absent;
                if (!absent) anyNotAbsent = true;
                d.planes.push_back({plan.pages[j].pageIndex, static_cast<int>(k), absent});  // page correspondence preserved
            }
            if (!anyNotAbsent && s.missingInk == MissingInkPolicy::SkipAbsentPlates) continue;
            drafts.push_back(d);
        }
    } else {  // FilePerInkPerPage
        for (size_t k = 0; k < outInv.size(); ++k)
            for (size_t j = 0; j < plan.pages.size(); ++j) {
                const bool absent = outInv[k].presence[j] == InkPresence::Absent;
                if (absent && s.missingInk == MissingInkPolicy::SkipAbsentPlates) continue;
                drafts.push_back({base + pageName(plan.pages[j].pageIndex) + inkName(outInv[k].ink), {{plan.pages[j].pageIndex, static_cast<int>(k), absent}}});
            }
    }
    if (drafts.empty()) {
        err(plan, "plan.no_output", "Under the current absent-ink policy nothing would be written.");
        return plan;
    }
    if (static_cast<int>(drafts.size()) > s.limits.maxOutputFiles) {
        err(plan, "plan.too_many_files", "The job would create " + std::to_string(drafts.size()) + " files; the limit is " + std::to_string(s.limits.maxOutputFiles) + ".");
        return plan;
    }

    std::vector<std::string> stems;
    for (auto& d : drafts) stems.push_back(d.stem);
    makeUniqueCaseInsensitive(&stems);

    if (plates) plan.manifestFileName = manifestFileNameFor(base);

    std::string folder = s.destination.folder;
    while (folder.size() > 3 && (folder.back() == '\\' || folder.back() == '/')) folder.pop_back();
    const bool folderEndsWithSep = !folder.empty() && (folder.back() == '\\' || folder.back() == '/');

    std::uint64_t classicLimit = s.limits.classicTiffLimitBytes;
    bool overflow = false;

    for (size_t i = 0; i < drafts.size(); ++i) {
        PlannedFile f;
        f.fileName = stems[i] + ".tif";
        f.fullPath = folder + (folderEndsWithSep ? "" : "\\") + f.fileName;
        f.planes = drafts[i].planes;
        // compare against the snapshot path and the viewer's original file (slash- and case-insensitive)
        if (samePathCaseInsensitive(f.fullPath, source.path) || samePathCaseInsensitive(f.fullPath, s.source.path)) err(plan, "dest.overwrites_source", "Output '" + f.fileName + "' would be the source file itself.");
        const size_t plen = utf16Len(f.fullPath);
        if (plen > 32000) err(plan, "dest.path_too_long", "The output path for '" + f.fileName + "' is longer than 32000 characters.");
        else if (plen > 259) warn(plan, "dest.path_long", "The output path for '" + f.fileName + "' exceeds 259 characters; it is written with long-path support but some applications cannot open it.");

        // sizes: classic tables first, then re-evaluate if BigTIFF is needed
        auto sizeFor = [&](TiffContainer c, std::uint64_t* payloadOut) {
            SizeBound sum;
            sum.proven = true;
            std::uint64_t payload = 0;
            std::uint64_t total = c == TiffContainer::BigTiff ? kHeaderBig : kHeaderClassic;
            for (const auto& pl : f.planes) {
                const PlannedPage* pg = nullptr;
                for (auto& pp : plan.pages) if (pp.pageIndex == pl.pageIndex) pg = &pp;
                bool of = false;
                SizeBound b = planeSizeBound(pg->raster.widthPx, pg->raster.heightPx, samples, bits, s.compression, c, &of);
                std::uint64_t pay = planePayloadBytes(pg->raster.widthPx, pg->raster.heightPx, samples, bits, &of);
                std::uint64_t icc = (s.color.embedding == IccEmbeddingPolicy::EmbedIfValidated) ? facts.iccProfileBytes : 0;
                if (of || !checkedAdd(total, b.bytes, &total) || !checkedAdd(total, icc, &total) || !checkedAdd(payload, pay, &payload)) {
                    overflow = true;
                    break;
                }
                sum.proven = sum.proven && b.proven;
            }
            sum.bytes = total;
            *payloadOut = payload;
            return sum;
        };
        std::uint64_t payload = 0;
        SizeBound sz = sizeFor(TiffContainer::Classic, &payload);
        if (overflow) { err(plan, "plan.size_overflow", "The planned size of '" + f.fileName + "' overflows 64-bit arithmetic."); return plan; }

        const std::uint64_t unprovenThreshold = classicLimit / 6;  // G4 worst-case expansion factor assumption (documented, heuristic)
        const bool needBig = sz.proven ? sz.bytes > classicLimit : payload > unprovenThreshold;
        TiffContainer chosen = s.container;
        if (chosen == TiffContainer::Auto) chosen = needBig ? TiffContainer::BigTiff : TiffContainer::Classic;
        else if (chosen == TiffContainer::Classic && needBig) {
            if (sz.proven) { err(plan, "tiff.classic_too_large", "'" + f.fileName + "' could exceed the classic TIFF limit (bound " + std::to_string(sz.bytes) + " bytes); choose BigTIFF."); }
            else warn(plan, "tiff.classic_unbounded", "'" + f.fileName + "' uses a compression with no proven size bound and may exceed the classic TIFF limit.");
        }
        if (chosen == TiffContainer::BigTiff) { sz = sizeFor(TiffContainer::BigTiff, &payload); if (overflow) { err(plan, "plan.size_overflow", "Size overflow in BigTIFF planning."); return plan; } }
        f.container = chosen;
        f.uncompressedPayloadBytes = payload;
        f.outputBound = sz;
        plan.files.push_back(std::move(f));
    }
    if (hasErrors(plan.issues)) return plan;

    // 5. totals and temp disk
    std::uint64_t unc = 0, disk = plan.adjustedPdfCopyBytes;
    bool proven = true;
    for (const auto& f : plan.files) {
        if (!checkedAdd(unc, f.uncompressedPayloadBytes, &unc) || !checkedAdd(disk, f.outputBound.bytes, &disk)) {
            err(plan, "plan.size_overflow", "Total planned size overflows 64-bit arithmetic.");
            return plan;
        }
        proven = proven && f.outputBound.proven;
    }
    plan.uncompressedTotalBytes = unc;
    plan.tempDisk = {disk, proven};
    if (s.limits.maxTempDiskBytes != 0 && disk > s.limits.maxTempDiskBytes) {
        if (proven) err(plan, "plan.temp_disk", "The staged files could need " + std::to_string(disk) + " bytes, above the limit " + std::to_string(s.limits.maxTempDiskBytes) + ".");
        else warn(plan, "plan.temp_disk_heuristic", "The staged files may need more than the temporary-disk limit; no proven bound exists for this compression.");
    }
    if (!proven) warn(plan, "plan.disk_unbounded", "Required disk space cannot be bounded for this compression; the free-space check uses the uncompressed size as a heuristic.");

    // 6. adaptive rasterization strategy & decomposed memory estimate
    plan.requestedStrategy = s.renderStrategy;
    std::uint32_t maxW = 0, maxH = 0;
    for (auto& p : plan.pages) { maxW = std::max(maxW, p.raster.widthPx); maxH = std::max(maxH, p.raster.heightPx); }
    int comps = 4;
    if (!plates) {
        comps = s.colorMode == TiffColorMode::CompositeRgb ? 3 : (s.colorMode == TiffColorMode::Gray ? 1 : 4);
    } else {
        // The rendered pixmap carries 4 + EVERY separation the page declares (all spots render as planes; the selection
        // is applied afterwards, by channel), so the band memory must count declared separations, not selected ones.
        int maxSeps = 0;
        for (int pg : pages) {
            const PageInkReport* r = nullptr;
            for (const auto& rr : facts.pageInks) if (rr.pageIndex == pg) { r = &rr; break; }
            int seps = 0;
            if (r)
                for (const auto& pi : r->inks)
                    if (!pi.ink.isProcess()) ++seps;  // count by identity; origin is informational
            maxSeps = std::max(maxSeps, seps);
        }
        comps = 4 + maxSeps;
    }
    plan.renderedComponents = comps;
    std::uint64_t bytesPerRow = 0;
    if (!checkedMul(maxW, static_cast<std::uint64_t>(comps), &bytesPerRow)) {
        err(plan, "plan.size_overflow", "Row size overflows 64-bit arithmetic.");
        return plan;
    }

    auto buildMemEstimate = [&](std::uint64_t renderedRows, MemoryEstimate* out) -> bool {
        MemoryEstimate m;
        if (!checkedMul(renderedRows, bytesPerRow, &m.rawRasterBytes)) return false;
        // MuPDF draw/color-conversion intermediate buffers: at least 2x raw raster, and when comps < 4 (RGB/Gray)
        // MuPDF converts CMYK/spot sources through a 4-component intermediate buffer of at least renderedRows * maxW * 4.
        std::uint64_t twiceRaw = 0, twiceFourComp = 0, row4 = 0;
        if (!checkedMul(m.rawRasterBytes, 2ULL, &twiceRaw) ||
            !checkedMul(maxW, 4ULL, &row4) ||
            !checkedMul(renderedRows, row4, &twiceFourComp) ||
            !checkedMul(twiceFourComp, 2ULL, &twiceFourComp)) return false;
        constexpr std::uint64_t kDisplayListAllowance = 16ULL << 20;  // 16 MiB display list & path/font buffers
        const std::uint64_t interBase = std::max(twiceRaw, twiceFourComp);
        if (!checkedAdd(interBase, kDisplayListAllowance, &m.intermediateAllocBytes)) return false;
        m.mupdfCacheBytes = s.limits.mupdfStoreBytes;
        const std::uint64_t stripBytes = std::max<std::uint64_t>(kStripTargetBytes, bytesPerRow);
        // Plate export streams one rendered band into several open TIFF writers at once (one per output file, bounded by
        // maxOpenWriters); each writer owns its strip buffer plus compression state.
        const int maxOpenWriters = s.limits.maxOpenWriters > 0 ? s.limits.maxOpenWriters : 1;
        const int nWriters = std::clamp<int>(static_cast<int>(drafts.size()), 1, maxOpenWriters);
        m.encoderBufferBytes = stripBytes * 2 + bytesPerRow + (2ULL << 20) +                 // strip + row flip + LZW/Deflate state
                              static_cast<std::uint64_t>(nWriters) * (stripBytes + (64ULL << 10));
        m.verificationBufferBytes = stripBytes + (1ULL << 20);
        m.baselineProcessBytes = 48ULL << 20;  // executable, DLLs, PDF handles
        std::uint64_t sum = 0;
        if (!checkedAdd(m.rawRasterBytes, m.intermediateAllocBytes, &sum) ||
            !checkedAdd(sum, m.mupdfCacheBytes, &sum) ||
            !checkedAdd(sum, m.encoderBufferBytes, &sum) ||
            !checkedAdd(sum, m.verificationBufferBytes, &sum) ||
            !checkedAdd(sum, m.baselineProcessBytes, &sum)) return false;
        m.totalWorkingSetBytes = sum;
        *out = m;
        return true;
    };

    // Full-page estimate (always computed so Automatic and diagnostics know if FullPage fits)
    MemoryEstimate fullMem;
    const bool fullMemOk = (maxH <= 2000000000ULL) && buildMemEstimate(maxH, &fullMem);
    if (fullMemOk) plan.fullPageMemory = fullMem;

    auto planBanded = [&](int* outBandRows, int* outOverlap, std::uint64_t* outBandBytes, MemoryEstimate* outMem) -> bool {
        if (bytesPerRow > s.limits.maxBandBytes) {
            err(plan, "band.row_too_large", "One rendered row (" + std::to_string(bytesPerRow) + " bytes) exceeds the band budget; lower the DPI or raise the band limit.");
            return false;
        }
        const std::uint64_t rows = std::min<std::uint64_t>(maxH, s.limits.maxBandBytes / bytesPerRow);
        *outBandRows = static_cast<int>(std::max<std::uint64_t>(1, std::min<std::uint64_t>(rows, 2000000000ULL)));
        *outOverlap = std::max(16, s.limits.overlapMarginPx);
        std::uint64_t renderedRows = static_cast<std::uint64_t>(*outBandRows) + 2ULL * static_cast<std::uint64_t>(*outOverlap);
        if (!checkedMul(renderedRows, bytesPerRow, outBandBytes) || !buildMemEstimate(renderedRows, outMem)) {
            err(plan, "plan.size_overflow", "Band memory estimate overflow.");
            return false;
        }
        return true;
    };

    const std::uint64_t memLimit = s.limits.maxMemoryBytes;
    const bool fullFits = fullMemOk && (memLimit == 0 || fullMem.totalWorkingSetBytes <= memLimit);

    if (s.renderStrategy == RenderStrategy::FullPage) {
        if (!fullMemOk) { err(plan, "plan.size_overflow", "Full-page memory estimate overflow."); return plan; }
        plan.selectedStrategy = RenderStrategy::FullPage;
        plan.bandRows = static_cast<int>(maxH);
        plan.overlapRows = 0;
        plan.bandBytes = fullMem.rawRasterBytes;
        plan.memory = fullMem;
        plan.estimatedPeakMemoryBytes = fullMem.totalWorkingSetBytes;
        if (!fullFits)
            err(plan, "plan.memory", "Full-page estimated working set (" + std::to_string(plan.estimatedPeakMemoryBytes) + " bytes) exceeds the limit (" + std::to_string(memLimit) + " bytes).");
    } else if (s.renderStrategy == RenderStrategy::VerifiedBanded) {
        plan.selectedStrategy = RenderStrategy::VerifiedBanded;
        if (!planBanded(&plan.bandRows, &plan.overlapRows, &plan.bandBytes, &plan.memory)) return plan;
        plan.estimatedPeakMemoryBytes = plan.memory.totalWorkingSetBytes;
        if (memLimit != 0 && plan.estimatedPeakMemoryBytes > memLimit)
            err(plan, "plan.memory", "Banded estimated working set (" + std::to_string(plan.estimatedPeakMemoryBytes) + " bytes) exceeds the limit (" + std::to_string(memLimit) + " bytes).");
    } else {
        // Automatic: prefer faithful FullPage whenever resource limits permit; otherwise fall back to VerifiedBanded
        // (which will verify at page-inspection time that every page is within the safe operating envelope).
        if (fullFits) {
            plan.selectedStrategy = RenderStrategy::FullPage;
            plan.bandRows = static_cast<int>(maxH);
            plan.overlapRows = 0;
            plan.bandBytes = fullMem.rawRasterBytes;
            plan.memory = fullMem;
            plan.estimatedPeakMemoryBytes = fullMem.totalWorkingSetBytes;
        } else {
            plan.selectedStrategy = RenderStrategy::VerifiedBanded;
            if (!planBanded(&plan.bandRows, &plan.overlapRows, &plan.bandBytes, &plan.memory)) return plan;
            plan.estimatedPeakMemoryBytes = plan.memory.totalWorkingSetBytes;
            if (memLimit != 0 && plan.estimatedPeakMemoryBytes > memLimit)
                err(plan, "plan.memory", "Neither full-page nor banded rendering fits the memory limit (" + std::to_string(memLimit) + " bytes).");
        }
    }
    // Phase 8.3: thresholded output has no partial tolerance. A banded 1-bit render equals a full-page 1-bit render only
    // for flat fills, and binary output has no 2/255 slack to fall back on, so 1-bit output requires full-page rendering.
    if (s.bitDepth == TiffBitDepth::Bits1 && plan.selectedStrategy == RenderStrategy::VerifiedBanded)
        err(plan, "plan.banded_one_bit",
            "1-bit output needs a single full-page render per page: band seams can flip individual binary pixels in ways the "
            "8-bit tolerance does not cover. Raise the memory limit (or the band budget) so full-page rendering fits.");

    // 7. advisory warnings
    if (s.bitDepth == TiffBitDepth::Bits1 && s.compositeAntialias == Antialias::On && s.separationAntialias == Antialias::On)
        warn(plan, "threshold.antialias", "Thresholding antialiased data makes edge pixels depend on band seams; banded 1-bit output is evaluated separately and may differ from a full-page render.");
    if (s.color.embedding == IccEmbeddingPolicy::EmbedIfValidated)
        warn(plan, "color.embed_unavailable", "ICC embedding requires a validated profile and redistribution terms (decision D10); nothing is embedded in Phase 8.1.");
    return plan;
}

std::string ExportPlan::describe() const {
    std::ostringstream o;
    o << "source " << source.path << " sha256=" << source.sha256 << " size=" << source.sizeBytes << " gen=" << source.generation
      << " rev=" << source.previewRevision << "\n";
    o << "scope " << requestedScope << " pages=" << pages.size() << "\n";
    for (auto& p : pages)
        o << "page " << p.pageIndex << " box=" << toString(p.box.actual) << (p.box.fellBack ? "(fallback)" : "") << " rot=" << p.box.rotation
          << " pt=" << p.box.widthPt << "x" << p.box.heightPt << " px=" << p.raster.widthPx << "x" << p.raster.heightPx
          << (p.box.requiresAdjustedCropBox ? " adjusted" : "") << "\n";
    for (auto& e : inventory.inks) {
        o << "ink " << e.ink.name << " [" << toString(e.ink.category) << "]";
        for (auto pr : e.presence) o << " " << toString(pr);
        o << "\n";
    }
    for (auto& n : compositeFolded) o << "fold " << n << "\n";
    for (auto& n : compositeOmitted) o << "omit " << n << "\n";
    for (auto& f : files) {
        o << "file " << f.fileName << " container=" << (f.container == TiffContainer::BigTiff ? "BigTIFF" : "Classic")
          << " payload=" << f.uncompressedPayloadBytes << " bound=" << f.outputBound.bytes << (f.outputBound.proven ? "(proven)" : "(heuristic)") << " planes=";
        for (auto& pl : f.planes) o << pl.pageIndex << ":" << pl.inkIndex << (pl.blank ? "b" : "") << " ";
        o << "\n";
    }
    o << "strategy req=" << toString(requestedStrategy) << " sel=" << toString(selectedStrategy)
      << " band rows=" << bandRows << " overlap=" << overlapRows << " comps=" << renderedComponents << " bytes=" << bandBytes
      << " peak_est=" << estimatedPeakMemoryBytes
      << " (raw=" << memory.rawRasterBytes << " inter=" << memory.intermediateAllocBytes
      << " cache=" << memory.mupdfCacheBytes << " enc=" << memory.encoderBufferBytes
      << " ver=" << memory.verificationBufferBytes << " base=" << memory.baselineProcessBytes << ")\n";
    o << "disk bytes=" << tempDisk.bytes << (tempDisk.proven ? "(proven)" : "(heuristic)") << " uncompressed=" << uncompressedTotalBytes << "\n";
    for (auto& i : issues) o << (i.severity == IssueSeverity::Error ? "ERROR " : "WARN ") << i.code << ": " << i.message << "\n";
    return o.str();
}

}  // namespace pdffix::pexport
