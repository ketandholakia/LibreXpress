#include "PdfCompare.h"

#include "ColorReplace.h"
#include "PageGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <new>
#include <utility>

namespace pdffix {
namespace {

using State = PageCompareResult::State;

constexpr int kCellPx = 16;
constexpr int kTilePx = 2048;      // with the margin; about 100 MB for two tiles of 12 inks
constexpr int kMarginPx = 1;       // the pixel rule looks one pixel further
constexpr int kMinRasterPx = 64;   // extractRegion enlarges anything smaller
constexpr double kSameSizePt = 0.1;
constexpr size_t kNameLimit = 92;  // the engine cuts names at 95 bytes or up to 3 earlier

const char* const kProcessNames[4] = {"Cyan", "Magenta", "Yellow", "Black"};

/** The values of the 3 x 3 pixels around (x, y), widened by `allowed`, contain `value`. */
bool nearRange(const std::uint8_t* pixels, int width, int height, int x, int y, int value, int allowed) {
    int low = 255, high = 0;
    for (int yy = std::max(0, y - 1); yy <= std::min(height - 1, y + 1); ++yy) {
        const std::uint8_t* row = pixels + static_cast<size_t>(yy) * width;
        for (int xx = std::max(0, x - 1); xx <= std::min(width - 1, x + 1); ++xx) {
            low = std::min<int>(low, row[xx]);
            high = std::max<int>(high, row[xx]);
        }
    }
    return value >= low - allowed && value <= high + allowed;
}

std::string millimetres(double widthPt, double heightPt) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.2f x %.2f mm", widthPt * 25.4 / 72.0, heightPt * 25.4 / 72.0);
    return text;
}

bool boxDiffers(bool hasA, const float* a, bool hasB, const float* b) {
    if (hasA != hasB) return true;
    if (!hasA) return false;
    for (int i = 0; i < 4; ++i)
        if (std::abs(static_cast<double>(a[i]) - b[i]) > kSameSizePt) return true;
    return false;
}

/** One of the two files. */
struct Side {
    PdfSeparationEngine engine;
    std::string label;
    PageGeometry geometry;
    PageSeparation tile;
    std::string error;

    bool readPage(int page) {
        geometry = {};
        error.clear();
        if (!engine.pageGeometry(page, &geometry, &error) || !geometry.available) {
            if (error.empty()) error = "The page size could not be read.";
            return false;
        }
        std::vector<std::string> warnings;
        if (!engine.detectUnsupportedVisibility(page, &warnings, &error)) {
            if (error.empty()) error = "The layers could not be checked.";
            return false;
        }
        if (!warnings.empty()) error = warnings.front();
        return warnings.empty();
    }

    /** Renders `width` x `height` pixels of a grid with (sx, sy), both nearly `scale`, pixels per point. */
    bool render(int page, int x, int y, int width, int height, double sx, double sy, double scale) {
        int contentErrors = 0;
        error.clear();
        if (!engine.extractRegion(page, static_cast<float>(x / sx), static_cast<float>(y / sy),
                                  static_cast<float>((x + width) / sx), static_cast<float>((y + height) / sy),
                                  static_cast<float>(scale), &tile, &error, RenderUsage::Print, false, &contentErrors)) {
            if (error.empty()) error = "The page could not be drawn.";
            return false;
        }
        if (contentErrors > 0) {
            error = "Part of the page content is damaged and could not be drawn.";
            return false;
        }
        if (tile.widthPx != width || tile.heightPx != height) {
            error = "The page was not drawn at the requested resolution.";
            return false;
        }
        return true;
    }
};

std::string failure(const Side& side) { return side.label + ": " + side.error; }

void compareBoxes(const PageGeometry& a, const PageGeometry& b, std::vector<std::string>* notes) {
    if (boxDiffers(a.hasTrim, a.trim, b.hasTrim, b.trim)) notes->push_back("The trim boxes differ.");
    if (boxDiffers(a.hasBleed, a.bleed, b.hasBleed, b.bleed)) notes->push_back("The bleed boxes differ.");
    if (boxDiffers(a.hasArt, a.art, b.hasArt, b.art)) notes->push_back("The art boxes differ.");
}

PageCompareResult comparePage(Side& current, Side& reference, int page, const PdfCompareOptions& options,
                              const CancellationToken& cancel, const std::function<void(double)>& progress) {
    PageCompareResult result;
    result.pageIndex = page;
    const auto notCompared = [&](std::string reason) {
        PageCompareResult failed;
        failed.pageIndex = page;
        failed.reason = std::move(reason);
        return failed;
    };
    if (!current.readPage(page)) return notCompared(failure(current));
    if (!reference.readPage(page)) return notCompared(failure(reference));
    const PageGeometry &a = current.geometry, &b = reference.geometry;
    if (std::abs(a.cropWidthPt - b.cropWidthPt) > kSameSizePt || std::abs(a.cropHeightPt - b.cropHeightPt) > kSameSizePt)
        return notCompared("The page sizes differ: " + millimetres(a.cropWidthPt, a.cropHeightPt) +
                           " in this PDF, " + millimetres(b.cropWidthPt, b.cropHeightPt) + " in the reference.");
    compareBoxes(a, b, &result.notes);

    // One whole-pixel grid for both files. A tile edge that is not on a whole pixel would change the scale.
    const double widthPt = std::min(a.cropWidthPt, b.cropWidthPt), heightPt = std::min(a.cropHeightPt, b.cropHeightPt);
    if (!(widthPt > 0) || !(heightPt > 0)) return notCompared("The page size could not be read.");
    double scale = std::max(options.ppi / 72.0, kMinRasterPx / std::min(widthPt, heightPt));
    if (widthPt * heightPt * scale * scale > options.maxPagePixels) {
        scale = std::sqrt(options.maxPagePixels / (widthPt * heightPt));
        result.notes.push_back("The page is very large and was compared at " +
                               std::to_string(static_cast<int>(std::lround(scale * 72.0))) + " ppi.");
    }
    // A side of exactly 2480.5 pixels could be rounded one way here and the other way in extractRegion.
    const auto halfway = [&](double lengthPt) {
        const double pixels = lengthPt * scale;
        return std::abs(pixels - std::floor(pixels) - 0.5) < 0.02;
    };
    for (int i = 0; i < 1000 && (halfway(widthPt) || halfway(heightPt)); ++i) scale *= 1.00001;
    const int width = static_cast<int>(std::lround(widthPt * scale));
    const int height = static_cast<int>(std::lround(heightPt * scale));
    if (width < kMinRasterPx || height < kMinRasterPx) return notCompared("The page is too narrow to compare.");
    const double sx = width / widthPt, sy = height / heightPt;
    result.ppi = scale * 72.0;

    PlateComparer comparer(width, height, options.allowedLevels);
    constexpr int kCorePx = kTilePx - 2 * kMarginPx;
    const int columns = (width - 1) / kCorePx + 1, rows = (height - 1) / kCorePx + 1;
    const auto edge = [](int index, int count, int pixels) {
        return static_cast<int>(static_cast<long long>(pixels) * index / count);
    };
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            if (cancel.isCancellationRequested()) return notCompared("Cancelled.");
            const PlateComparer::Rect core{edge(column, columns, width), edge(row, rows, height),
                                           edge(column + 1, columns, width), edge(row + 1, rows, height)};
            const int x0 = std::max(0, core.x0 - kMarginPx), y0 = std::max(0, core.y0 - kMarginPx);
            const int x1 = std::min(width, core.x1 + kMarginPx), y1 = std::min(height, core.y1 + kMarginPx);
            auto other = std::async(std::launch::async, [&] {
                return reference.render(page, x0, y0, x1 - x0, y1 - y0, sx, sy, scale);
            });
            const bool currentDrawn = current.render(page, x0, y0, x1 - x0, y1 - y0, sx, sy, scale);
            const bool referenceDrawn = other.get();
            if (!currentDrawn) return notCompared(failure(current));
            if (!referenceDrawn) return notCompared(failure(reference));
            std::string error;
            if (!comparer.addTile(current.tile, reference.tile, x0, y0, core, &error)) return notCompared(error);
            if (progress) progress(static_cast<double>(row * columns + column + 1) / (rows * columns));
        }
    }
    comparer.finish(static_cast<float>(widthPt), static_cast<float>(heightPt), &result);
    return result;
}

}  // namespace

PlateComparer::PlateComparer(int widthPx, int heightPx, int allowedLevels)
    : width_(widthPx), height_(heightPx), columns_((widthPx + kCellPx - 1) / kCellPx),
      rows_((heightPx + kCellPx - 1) / kCellPx), allowed_(std::clamp(allowedLevels, 0, 254)),
      cellAt_(static_cast<size_t>(columns_) * rows_, -1) {}

bool PlateComparer::matchInks(const PageSeparation& current, const PageSeparation& reference, std::string* error) {
    // Process inks by kind, spot inks by exact name; never by position.
    std::vector<Ink> inks;
    const auto add = [&](const PageSeparation& page, int Ink::*plane, const char* file) {
        for (size_t i = 0; i < page.planes.size(); ++i) {
            const InkPlane& p = page.planes[i];
            if (p.pixels.size() != static_cast<size_t>(page.widthPx) * page.heightPx) {
                *error = std::string(file) + ": an ink could not be drawn.";
                return false;
            }
            const auto same = std::find_if(inks.begin(), inks.end(), [&](const Ink& ink) {
                return ink.kind == p.kind && (p.kind != kInkSpot || ink.name == p.name);
            });
            Ink* ink = same == inks.end() ? nullptr : &*same;
            if (!ink) {
                inks.push_back({});
                ink = &inks.back();
                ink->kind = p.kind;
                ink->name = p.kind == kInkSpot ? p.name : kProcessNames[p.kind];
            }
            if (ink->*plane >= 0) {
                *error = std::string(file) + ": two inks have the same name: " + ink->name;
                return false;
            }
            ink->*plane = static_cast<int>(i);
        }
        return true;
    };
    if (!add(current, &Ink::currentPlane, "This PDF") || !add(reference, &Ink::referencePlane, "Reference"))
        return false;
    if (inks_.empty()) {
        for (Ink& ink : inks) {
            if (ink.kind != kInkSpot || ink.currentPlane < 0 || ink.referencePlane < 0) continue;
            const RgbF &a = current.planes[ink.currentPlane].rgb, &b = reference.planes[ink.referencePlane].rgb;
            ink.otherPreviewColour = std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}) > 0.01f;
        }
        inks_ = std::move(inks);
        return true;
    }
    const bool unchanged = std::equal(inks_.begin(), inks_.end(), inks.begin(), inks.end(), [](const Ink& a, const Ink& b) {
        return a.kind == b.kind && a.name == b.name && a.currentPlane == b.currentPlane && a.referencePlane == b.referencePlane;
    });
    if (!unchanged) *error = "The inks of the page could not be read reliably.";
    return unchanged;
}

void PlateComparer::mark(int x, int y, size_t ink, int difference) {
    std::int32_t& index = cellAt_[static_cast<size_t>(y / kCellPx) * columns_ + x / kCellPx];
    if (index < 0) {
        index = static_cast<std::int32_t>(cells_.size());
        cells_.push_back({x, y, x, y});
        largest_.resize(cells_.size() * inks_.size(), 0);
    }
    Cell& cell = cells_[static_cast<size_t>(index)];
    cell.x0 = std::min(cell.x0, x);
    cell.y0 = std::min(cell.y0, y);
    cell.x1 = std::max(cell.x1, x);
    cell.y1 = std::max(cell.y1, y);
    std::uint8_t& largest = largest_[static_cast<size_t>(index) * inks_.size() + ink];
    largest = static_cast<std::uint8_t>(std::max<int>(largest, difference));
    inks_[ink].largest = std::max(inks_[ink].largest, difference);
}

bool PlateComparer::addTile(const PageSeparation& current, const PageSeparation& reference, int originX, int originY,
                            const Rect& core, std::string* error) {
    std::string ignored;
    if (!error) error = &ignored;
    const int w = current.widthPx, h = current.heightPx;
    if (w <= 0 || h <= 0 || w != reference.widthPx || h != reference.heightPx || core.x0 < originX || core.y0 < originY ||
        core.x1 > originX + w || core.y1 > originY + h || core.x0 < 0 || core.y0 < 0 || core.x1 > width_ || core.y1 > height_) {
        *error = "The two pages were not drawn at the same size.";
        return false;
    }
    if (!matchInks(current, reference, error)) return false;

    const std::vector<std::uint8_t> blank(static_cast<size_t>(w) * h, 0);
    const size_t x0 = static_cast<size_t>(core.x0 - originX), length = static_cast<size_t>(core.x1 - core.x0);
    const auto hasInk = [&](const std::uint8_t* pixels) {
        for (int y = core.y0 - originY; y < core.y1 - originY; ++y) {
            const std::uint8_t* row = pixels + static_cast<size_t>(y) * w + x0;
            if (std::any_of(row, row + length, [](std::uint8_t v) { return v != 0; })) return true;
        }
        return false;
    };
    for (size_t i = 0; i < inks_.size(); ++i) {
        Ink& ink = inks_[i];
        const std::uint8_t* c = ink.currentPlane < 0 ? blank.data() : current.planes[ink.currentPlane].pixels.data();
        const std::uint8_t* r = ink.referencePlane < 0 ? blank.data() : reference.planes[ink.referencePlane].pixels.data();
        if (!ink.inkInCurrent && ink.currentPlane >= 0) ink.inkInCurrent = hasInk(c);
        if (!ink.inkInReference && ink.referencePlane >= 0) ink.inkInReference = hasInk(r);
        for (int y = core.y0 - originY; y < core.y1 - originY; ++y) {
            const std::uint8_t *rowC = c + static_cast<size_t>(y) * w, *rowR = r + static_cast<size_t>(y) * w;
            if (std::memcmp(rowC + x0, rowR + x0, length) == 0) continue;
            for (int x = static_cast<int>(x0); x < static_cast<int>(x0 + length); ++x) {
                const int difference = std::abs(static_cast<int>(rowC[x]) - rowR[x]);
                if (difference <= allowed_) continue;
                // Artwork that was written again gets slightly different edges. Both directions are needed:
                // with one, a thin line that was added or removed goes unnoticed.
                if (nearRange(r, w, h, x, y, rowC[x], allowed_) && nearRange(c, w, h, x, y, rowR[x], allowed_)) continue;
                mark(originX + x, originY + y, i, difference);
            }
        }
    }
    return true;
}

void PlateComparer::finish(float pageWidthPt, float pageHeightPt, PageCompareResult* result) const {
    for (const Ink& ink : inks_) {
        if (ink.inkInCurrent && !ink.inkInReference) {
            result->addedInks.push_back(ink.name);
        } else if (!ink.inkInCurrent && ink.inkInReference) {
            result->removedInks.push_back(ink.name);
        } else {
            if (ink.largest > 0) result->changedInks.push_back({ink.name, ink.largest});
            if (ink.currentPlane < 0)
                result->notes.push_back(ink.name + " is defined only in the reference. It prints nothing.");
            else if (ink.referencePlane < 0)
                result->notes.push_back(ink.name + " is defined only in this PDF. It prints nothing.");
        }
        if (ink.otherPreviewColour) result->notes.push_back(ink.name + " has another preview colour.");
        if (ink.kind == kInkSpot && ink.name.size() >= kNameLimit)
            result->notes.push_back("An ink name is very long and was compared only up to: " + ink.name);
    }

    struct Area {
        Cell pixels;
        std::vector<std::uint8_t> largest;
    };
    std::vector<Area> areas;
    std::vector<bool> joined(cells_.size(), false);
    std::vector<std::int32_t> open;
    for (size_t first = 0; first < cells_.size(); ++first) {
        if (joined[first]) continue;
        Area area{cells_[first], std::vector<std::uint8_t>(inks_.size(), 0)};
        joined[first] = true;
        open.push_back(static_cast<std::int32_t>(first));
        while (!open.empty()) {
            const size_t index = static_cast<size_t>(open.back());
            open.pop_back();
            const Cell& cell = cells_[index];
            area.pixels.x0 = std::min(area.pixels.x0, cell.x0);
            area.pixels.y0 = std::min(area.pixels.y0, cell.y0);
            area.pixels.x1 = std::max(area.pixels.x1, cell.x1);
            area.pixels.y1 = std::max(area.pixels.y1, cell.y1);
            for (size_t i = 0; i < inks_.size(); ++i)
                area.largest[i] = std::max(area.largest[i], largest_[index * inks_.size() + i]);
            const int column = cell.x0 / kCellPx, row = cell.y0 / kCellPx;
            for (int y = std::max(0, row - 1); y <= std::min(rows_ - 1, row + 1); ++y) {
                for (int x = std::max(0, column - 1); x <= std::min(columns_ - 1, column + 1); ++x) {
                    const std::int32_t next = cellAt_[static_cast<size_t>(y) * columns_ + x];
                    if (next < 0 || joined[static_cast<size_t>(next)]) continue;
                    joined[static_cast<size_t>(next)] = true;
                    open.push_back(next);
                }
            }
        }
        areas.push_back(std::move(area));
    }
    std::sort(areas.begin(), areas.end(), [](const Area& a, const Area& b) {
        return std::pair(a.pixels.y0, a.pixels.x0) < std::pair(b.pixels.y0, b.pixels.x0);
    });
    result->moreAreas = areas.size() > static_cast<size_t>(kMaxCompareAreas);
    if (result->moreAreas) areas.resize(static_cast<size_t>(kMaxCompareAreas));
    const double ptX = static_cast<double>(pageWidthPt) / width_, ptY = static_cast<double>(pageHeightPt) / height_;
    for (const Area& area : areas) {
        CompareArea out;
        out.x0Pt = static_cast<float>(area.pixels.x0 * ptX);
        out.y0Pt = static_cast<float>(area.pixels.y0 * ptY);
        out.x1Pt = static_cast<float>((area.pixels.x1 + 1) * ptX);
        out.y1Pt = static_cast<float>((area.pixels.y1 + 1) * ptY);
        for (size_t i = 0; i < inks_.size(); ++i)
            if (area.largest[i] > 0) out.inks.push_back({inks_[i].name, area.largest[i]});
        result->areas.push_back(std::move(out));
    }
    const bool different = !result->areas.empty() || !result->addedInks.empty() || !result->removedInks.empty();
    result->state = different ? State::Different : State::NoDifferenceFound;
}

int PdfCompareReport::count(PageCompareResult::State state) const {
    return static_cast<int>(std::count_if(pages.begin(), pages.end(),
                                          [&](const PageCompareResult& page) { return page.state == state; }));
}

bool comparePdfs(const std::string& current, const std::string& reference, const PdfCompareOptions& options,
                 PdfCompareReport* report, std::string* error, const CancellationToken& cancel,
                 const std::function<void(double)>& progress) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!report || !std::isfinite(options.ppi) || options.ppi <= 0 || !(options.maxPagePixels >= 1))
        return fail("Invalid comparison settings.");
    try {
        PdfCompareReport out;
        out.allowedLevels = options.allowedLevels;
        const auto ops = pexport::makeWinFileOps();
        if (!ops->stat(current, &out.currentStat).ok) return fail("This PDF cannot be read from disk.");
        if (!ops->stat(reference, &out.referenceStat).ok) return fail("The reference cannot be read from disk.");
        if (out.currentStat.sameFile(out.referenceStat)) return fail("The reference is the open PDF itself. Choose another file.");

        Side a, b;
        a.label = "This PDF";
        b.label = "Reference";
        std::string reason;
        if (!a.engine.loadDocument(current, &reason)) return fail("This PDF cannot be opened: " + reason);
        if (!b.engine.loadDocument(reference, &reason)) return fail("The reference cannot be opened: " + reason);
        PdfFileFacts factsA, factsB;
        if (!a.engine.fileFacts(&factsA, &reason) || !b.engine.fileFacts(&factsB, &reason)) return fail(reason);
        if (!factsA.isPdf) return fail("The open file is not a PDF.");
        if (!factsB.isPdf) return fail("The reference is not a PDF.");
        if (factsA.outputIntent != factsB.outputIntent)
            out.notes.push_back("The output intents differ. RGB and Lab artwork can differ on the process plates although nobody edited it.");

        out.currentPageCount = a.engine.pageCount();
        out.referencePageCount = b.engine.pageCount();
        const int pages = std::max(out.currentPageCount, out.referencePageCount);
        const int first = options.pageIndex < 0 ? 0 : options.pageIndex;
        const int last = options.pageIndex < 0 ? pages : options.pageIndex + 1;
        if (first >= pages) return fail("Neither PDF has this page.");
        if (out.currentPageCount != out.referencePageCount)
            out.notes.push_back("This PDF has " + std::to_string(out.currentPageCount) + " pages and the reference has " +
                                std::to_string(out.referencePageCount) +
                                ". Pages are compared by number, so an inserted page makes every later page look different.");

        for (int page = first; page < last; ++page) {
            PageCompareResult result;
            result.pageIndex = page;
            if (cancel.isCancellationRequested()) {
                result.reason = "Cancelled.";
            } else if (page >= out.currentPageCount || page >= out.referencePageCount) {
                result.state = State::Different;
                result.onlyInCurrent = page < out.currentPageCount;
                result.onlyInReference = !result.onlyInCurrent;
            } else {
                try {
                    result = comparePage(a, b, page, options, cancel, [&](double done) {
                        if (progress) progress((page - first + done) / (last - first));
                    });
                } catch (const std::bad_alloc&) {
                    result = {};
                    result.pageIndex = page;
                    result.reason = "Not enough memory.";
                }
                a.tile = {};
                b.tile = {};
            }
            out.pages.push_back(std::move(result));
        }
        out.cancelled = cancel.isCancellationRequested() && !out.complete();

        // MuPDF may notice damage only while it reads the pages.
        if (a.engine.fileFacts(&factsA, &reason) && factsA.repaired)
            out.notes.push_back("This PDF is damaged and had to be repaired to be read.");
        if (b.engine.fileFacts(&factsB, &reason) && factsB.repaired)
            out.notes.push_back("The reference is damaged and had to be repaired to be read.");
        if (!replacementSourceMatches(*ops, current, out.currentStat)) return fail("This PDF changed on disk during the comparison.");
        if (!replacementSourceMatches(*ops, reference, out.referenceStat)) return fail("The reference changed on disk during the comparison.");
        *report = std::move(out);
        if (error) error->clear();
        return true;
    } catch (const std::bad_alloc&) {
        return fail("Not enough memory.");
    }
}

}  // namespace pdffix
