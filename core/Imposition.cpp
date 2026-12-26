#include "Imposition.h"

#include "StepRepeat.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <future>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <tuple>
#include <utility>

#if PDFFIX_HAVE_MUPDF
#include "LayoutPdf.h"
#endif

namespace pdffix {
namespace {

constexpr double kSamePt = 0.005;    // typed millimetres and boxes from a PDF are rounded
constexpr double kMinPlacedPt = 20;  // the check needs some pixels
constexpr double kMmPt = 72 / 25.4;
constexpr double kMaxBleedPt = 50 * kMmPt;
constexpr double kMinMarkPt = kMmPt;

std::string mm(double points) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", points / kMmPt);
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out + " mm";
}

/** The cut lines along one direction, the free space between the cells, and what the marks may use of it. */
struct Cuts {
    std::vector<double> at;
    std::vector<std::pair<double, double>> marks;
};

/** The cells along one direction. In a booklet every second space between them is a fold. */
struct Cells {
    int count;
    double cell, gutter;
    bool spreads;
    double start = 0;

    bool foldAfter(int i) const { return spreads && i % 2 == 0; }
    /** Is there a space between two cells that is not a fold? */
    bool hasGutters() const { return count > (spreads ? 2 : 1); }
    double at(int i) const { return start + i * cell + (spreads ? i / 2 : i) * gutter; }
    double end() const { return at(count - 1) + cell; }
    double length() const { return end() - start; }
};

Cuts cutsOf(const Cells& cells, const CropMarkOptions& o) {
    Cuts out;
    for (int i = 0; i < cells.count; ++i) {
        const bool afterFold = i > 0 && cells.foldAfter(i - 1);
        if (i == 0 || (!afterFold && cells.gutter > kSamePt)) out.at.push_back(cells.at(i));
        if (!cells.foldAfter(i)) out.at.push_back(cells.at(i) + cells.cell);  // a fold is not cut
    }
    out.marks.push_back({cells.start - o.offsetPt - o.lengthPt, cells.start - o.offsetPt});
    if (cells.gutter - 2 * o.offsetPt >= kMinMarkPt) {
        for (int i = 1; i < cells.count; ++i) {
            if (cells.foldAfter(i - 1)) continue;
            const double from = cells.at(i) - cells.gutter + o.offsetPt, to = cells.at(i) - o.offsetPt;
            if (to - from > 2 * o.lengthPt + kMinMarkPt) {
                out.marks.push_back({from, from + o.lengthPt});
                out.marks.push_back({to - o.lengthPt, to});
            } else {
                out.marks.push_back({from, to});
            }
        }
    }
    out.marks.push_back({cells.end() + o.offsetPt, cells.end() + o.offsetPt + o.lengthPt});
    return out;
}

/** One piece of paper after cutting, or half of a folded one: positions in the document, -1 = blank. */
struct Leaf {
    int front = -1, back = -1;
};

std::vector<Leaf> leavesOf(const ImpositionOptions& o) {
    const int count = static_cast<int>(o.pages.size());
    const auto page = [&](int i) { return i < count ? o.pages[static_cast<size_t>(i)] : -1; };
    std::vector<Leaf> out;
    if (o.order == ImpositionOptions::Order::Booklet) {
        // Specification 6.2. The left and right leaf of each folded sheet, from the outside to the inside.
        const int total = (count + 3) / 4 * 4;
        for (int k = 0; k < total / 4; ++k) {
            out.push_back({page(total - 2 * k - 1), page(total - 2 * k - 2)});
            out.push_back({page(2 * k), page(2 * k + 1)});
        }
    } else if (o.sides == ImpositionOptions::Sides::One) {
        for (int i = 0; i < count; ++i) out.push_back({page(i), -1});
    } else {
        for (int i = 0; i < count; i += 2) out.push_back({page(i), page(i + 1)});
    }
    return out;
}

LayoutMark cropMark(double x0, double y0, double x1, double y1, double line) {
    LayoutMark mark;
    mark.kind = LayoutMark::Kind::Crop;
    mark.linePt = line;
    mark.path.steps = "ml";
    mark.path.xy = {x0, y0, x1, y1};
    const double half = line / 2, dx = x0 == x1 ? half : 0, dy = y0 == y1 ? half : 0;
    const double rect[4] = {x0 - dx, y0 - dy, x1 + dx, y1 + dy};
    std::copy(rect, rect + 4, mark.rectPt);
    return mark;
}

}  // namespace

bool hasBackPages(ImpositionOptions::Sides sides) {
    return sides == ImpositionOptions::Sides::Turn || sides == ImpositionOptions::Sides::Tumble;
}

bool parsePageList(const std::string& text, int pageCount, std::vector<int>* pages, std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    const auto tooMany = [&] { return fail("At most " + std::to_string(kMaxImposedPages) + " pages can be placed."); };
    std::vector<int> out;
    std::string list;
    for (const char c : text) {
        if (c == ';') list += ',';
        else if (c != ' ' && c != '\t') list += c;
    }
    if (list.empty()) {
        if (pageCount > kMaxImposedPages) return tooMany();
        for (int i = 0; i < pageCount; ++i) out.push_back(i);
    }
    for (size_t at = 0; at < list.size();) {
        const size_t end = std::min(list.find(',', at), list.size());
        const std::string part = list.substr(at, end - at);
        at = end + 1;
        if (part.empty() || end + 1 == list.size()) return fail("Type the pages like this: 1,3-5.");
        int range[2] = {0, 0}, numbers = 0;
        for (size_t i = 0; i <= part.size();) {
            const size_t first = i;
            int value = 0;
            while (i < part.size() && part[i] >= '0' && part[i] <= '9' && i - first < 7) value = value * 10 + (part[i++] - '0');
            if (i == first || numbers == 2 || (i < part.size() && part[i] != '-')) return fail("Type the pages like this: 1,3-5.");
            if (value < 1 || value > pageCount)
                return fail("Page " + std::to_string(value) + " does not exist. The PDF has " + std::to_string(pageCount) +
                            (pageCount == 1 ? " page." : " pages."));
            range[numbers++] = value;
            ++i;
        }
        const int last = numbers == 2 ? range[1] : range[0], step = last < range[0] ? -1 : 1;
        for (int page = range[0];; page += step) {
            if (out.size() >= static_cast<size_t>(kMaxImposedPages)) return tooMany();
            out.push_back(page - 1);
            if (page == last) break;
        }
    }
    *pages = std::move(out);
    if (error) error->clear();
    return true;
}

bool planImposition(const ImpositionOptions& o, const std::vector<ImpositionPage>& document, ImpositionPlan* plan,
                    std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    const double lengths[] = {o.sheetWidthPt, o.sheetHeightPt, o.cellWidthPt, o.cellHeightPt, o.gutterAcrossPt, o.gutterDownPt,
                              o.marginPt, o.gripperPt, o.bleedPt, o.cropMarks.lengthPt, o.cropMarks.offsetPt, o.cropMarks.linePt};
    if (!plan || !std::all_of(std::begin(lengths), std::end(lengths), [](double v) { return std::isfinite(v); }) ||
        (o.rotation != 0 && o.rotation != 90 && o.rotation != 180 && o.rotation != 270))
        return fail("Invalid layout settings.");
    if (std::any_of(std::begin(lengths), std::end(lengths), [](double v) { return v < 0; }))
        return fail("Sizes and distances cannot be negative.");
    if (o.pages.empty()) return fail("Choose the pages first.");
    if (o.pages.size() > static_cast<size_t>(kMaxImposedPages))
        return fail("At most " + std::to_string(kMaxImposedPages) + " pages can be placed.");
    for (const int page : o.pages)
        if (page < 0 || static_cast<size_t>(page) >= document.size()) return fail("A chosen page does not exist.");
    if (o.columns < 1 || o.rows < 1) return fail("A sheet needs at least one row and one column.");
    if (o.columns > kMaxLayoutCopies / o.rows)
        return fail("A sheet can have at most " + std::to_string(kMaxLayoutCopies) + " pages.");
    if (!(o.sheetWidthPt > 0) || !(o.sheetHeightPt > 0)) return fail("Type the sheet size.");
    if (o.sheetWidthPt > kMaxLayoutSidePt + kSamePt || o.sheetHeightPt > kMaxLayoutSidePt + kSamePt)
        return fail("A sheet can be at most " + mm(kMaxLayoutSidePt) + " long.");
    if (o.bleedPt > kMaxBleedPt + kSamePt) return fail("The bleed can be at most " + mm(kMaxBleedPt) + ".");
    if ((o.cellWidthPt > 0) != (o.cellHeightPt > 0)) return fail("Type both the width and the height of the cell.");

    using Sides = ImpositionOptions::Sides;
    const bool booklet = o.order == ImpositionOptions::Order::Booklet;
    const bool tumbled = o.sides == Sides::Tumble || o.sides == Sides::WorkAndTumble;
    if (o.sides == Sides::WorkAndTurn && o.columns % 2) return fail("Work-and-turn needs an even number of columns.");
    if (o.sides == Sides::WorkAndTumble && o.rows % 2) return fail("Work-and-tumble needs an even number of rows.");
    if (booklet) {
        if (o.sides == Sides::One) return fail("A booklet is printed on both sides. Choose how the paper is turned.");
        if (o.columns % 2) return fail("A booklet needs an even number of columns: two pages for each fold.");
        if (o.sides == Sides::WorkAndTurn && o.columns % 4)
            return fail("A booklet with work-and-turn needs 4, 8 or 12 columns: whole pairs of pages in each half of the sheet.");
        if (o.rotation != 0 || o.alternate == ImpositionOptions::Alternate::Columns)
            return fail("The pages of a booklet cannot be rotated. Only every second row can be upside down.");
    }

    const auto widthOf = [&](int page) { return document[page].trimPt[2] - document[page].trimPt[0]; };
    const auto heightOf = [&](int page) { return document[page].trimPt[3] - document[page].trimPt[1]; };
    double cellWidth = o.cellWidthPt, cellHeight = o.cellHeightPt;
    if (!(cellWidth > 0))
        for (const int page : o.pages) {
            cellWidth = std::max(cellWidth, widthOf(page));
            cellHeight = std::max(cellHeight, heightOf(page));
        }
    const bool turned = o.rotation % 180 != 0;
    ImpositionPlan out;
    const double w = out.cellWidthPt = turned ? cellHeight : cellWidth, h = out.cellHeightPt = turned ? cellWidth : cellHeight;
    Cells across{o.columns, w, o.gutterAcrossPt, booklet}, down{o.rows, h, o.gutterDownPt, false};
    const double gridWidth = across.length(), gridHeight = down.length();
    // A tumbled sheet is gripped at its other edge for the back.
    const double gripperTop = tumbled ? o.gripperPt : 0;

    // The marks may stand in the margin, but not in the gripper.
    const auto& marks = o.cropMarks;
    const double around = marks.on ? marks.offsetPt + marks.lengthPt : 0, side = std::max(o.marginPt, around);
    const double needWidth = gridWidth + 2 * side, needHeight = gridHeight + 2 * side + o.gripperPt + gripperTop;
    if (needWidth > o.sheetWidthPt + kSamePt || needHeight > o.sheetHeightPt + kSamePt)
        return fail("The pages do not fit on the sheet. It must be at least " + mm(needWidth) + " x " + mm(needHeight) +
                    (around > o.marginPt ? ", with the room for the crop marks." : "."));
    const double left = (o.sheetWidthPt - gridWidth) / 2, room = (o.sheetHeightPt - gripperTop - o.gripperPt - gridHeight) / 2;
    across.start = left;
    down.start = gripperTop + room;
    for (int column = 1; booklet && column < o.columns; column += 2) out.foldsPt.push_back(across.at(column));

    if (marks.on) {
        if (marks.lengthPt < kMinMarkPt - kSamePt) return fail("Crop marks must be at least " + mm(kMinMarkPt) + " long.");
        if (!(marks.linePt > 0) || marks.linePt > kMmPt + kSamePt) return fail("The line of the crop marks can be at most 1 mm wide.");
        if (marks.offsetPt < o.bleedPt - kSamePt)
            return fail("The crop marks would print on the bleed. Their distance must be at least " + mm(o.bleedPt) + ".");
        for (const Cells& cells : {across, down})
            if (cells.hasGutters() && cells.gutter > kSamePt && cells.gutter < 2 * marks.linePt)
                return fail("The gutter is too small for two crop marks next to each other. Use 0 or at least " + mm(2 * marks.linePt) + ".");
        const Cuts x = cutsOf(across, marks), y = cutsOf(down, marks);
        for (const double at : x.at)
            for (const auto& [from, to] : y.marks) out.marks.push_back(cropMark(at, from, at, to, marks.linePt));
        for (const double at : y.at)
            for (const auto& [from, to] : x.marks) out.marks.push_back(cropMark(from, at, to, at, marks.linePt));
        const auto note = [&](const Cells& cells, const char* where) {
            if (cells.hasGutters() && cells.gutter > kSamePt && cells.gutter - 2 * marks.offsetPt < kMinMarkPt)
                out.notes.push_back(std::string("There is no room for crop marks between the ") + where + ". They are only at the outside.");
        };
        note(across, "columns");
        note(down, "rows");
    }

    const double bleedAcross = std::min(o.bleedPt, o.gutterAcrossPt / 2), bleedDown = std::min(o.bleedPt, o.gutterDownPt / 2);
    const double outsideAcross = std::min(o.bleedPt, left), outsideDown = std::min(o.bleedPt, room);
    /** Room for bleed after cell `i`, or before the first one with i = -1. */
    const auto bleedAfter = [](const Cells& cells, int i, double between, double outside) {
        if (i < 0 || i == cells.count - 1) return outside;
        return cells.foldAfter(i) ? 0.0 : between;
    };
    const auto noteBleed = [&](double found, const char* where) {
        if (found >= o.bleedPt - kSamePt) return;
        out.notes.push_back((found < kSamePt ? "There is no room for bleed " : "There is room for only " + mm(found) + " of bleed ") +
                            std::string(where) + ".");
    };
    if (across.hasGutters()) noteBleed(bleedAcross, "between the columns");
    if (down.hasGutters()) noteBleed(bleedDown, "between the rows");
    noteBleed(std::min(outsideAcross, outsideDown), "at the edge of the sheet");

    // Fronts go to all cells, or to the left or upper half of the sheet if the other half holds their backs.
    const int frontColumns = o.sides == Sides::WorkAndTurn ? o.columns / 2 : o.columns;
    const int frontRows = o.sides == Sides::WorkAndTumble ? o.rows / 2 : o.rows, perSheet = frontColumns * frontRows;
    const auto leaves = leavesOf(o);
    const int leafCount = static_cast<int>(leaves.size()), sidesPerSheet = hasBackPages(o.sides) ? 2 : 1;
    out.sheets = (leafCount + perSheet - 1) / perSheet * sidesPerSheet;
    for (int i = 0; i < leafCount; ++i) {
        ImpositionPlan::Placement front;
        front.sheet = i / perSheet * sidesPerSheet;
        front.row = i % perSheet / frontColumns;
        front.column = i % perSheet % frontColumns;
        const bool other = (o.alternate == ImpositionOptions::Alternate::Rows && front.row % 2) ||
                           (o.alternate == ImpositionOptions::Alternate::Columns && front.column % 2);
        front.rotation = (o.rotation + (other ? 180 : 0)) % 360;
        // A pair of booklet pages is turned as a whole: its left leaf is then on the right.
        const Leaf& leaf = leaves[static_cast<size_t>(booklet && other ? i ^ 1 : i)];
        front.page = leaf.front;
        if (front.page >= 0) out.placements.push_back(front);
        if (leaf.back < 0) continue;
        // Behind the front, seen from the other side of the paper, and with the same edge of the page at the top.
        ImpositionPlan::Placement back = front;
        back.page = leaf.back;
        back.sheet += sidesPerSheet - 1;
        if (tumbled) back.row = o.rows - 1 - front.row;
        else back.column = o.columns - 1 - front.column;
        back.rotation = ((tumbled ? 540 : 360) - front.rotation) % 360;
        out.placements.push_back(back);
    }
    std::sort(out.placements.begin(), out.placements.end(), [](const auto& a, const auto& b) {
        return std::tie(a.sheet, a.row, a.column) < std::tie(b.sheet, b.row, b.column);
    });

    std::set<int> smaller;
    double smallest = 1;
    bool sameSize = true;
    for (auto& p : out.placements) {
        const double pageWidth = widthOf(p.page), pageHeight = heightOf(p.page);
        const std::string name = "Page " + std::to_string(p.page + 1);
        if (!(pageWidth > 0) || !(pageHeight > 0)) return fail(name + " has no size.");
        const bool fits = pageWidth <= cellWidth + kSamePt && pageHeight <= cellHeight + kSamePt;
        if (o.scaling == ImpositionOptions::Scaling::Keep) {
            if (!fits)
                return fail(name + " (" + mm(pageWidth) + " x " + mm(pageHeight) + ") is larger than its cell (" + mm(cellWidth) +
                            " x " + mm(cellHeight) + ").");
        } else if (!fits || o.scaling == ImpositionOptions::Scaling::Fit) {
            p.scale = std::min(cellWidth / pageWidth, cellHeight / pageHeight);
            if (std::abs(p.scale - 1) < 1e-5) p.scale = 1;
        }
        if (p.scale < 1) smaller.insert(p.page);
        smallest = std::min(smallest, p.scale);
        const double placedWidth = (turned ? pageHeight : pageWidth) * p.scale, placedHeight = (turned ? pageWidth : pageHeight) * p.scale;
        if (std::min(placedWidth, placedHeight) < kMinPlacedPt)
            return fail(name + " would be too small. Its shorter side must be at least " + mm(kMinPlacedPt) + ".");

        const double x = across.at(p.column), y = down.at(p.row);
        const double cell[4] = {x, y, x + w, y + h};
        std::copy(cell, cell + 4, p.cellPt);
        double cx = x + w / 2;
        const double cy = y + h / 2;
        if (booklet) cx = p.column % 2 ? x + placedWidth / 2 : x + w - placedWidth / 2;  // at the fold
        sameSize = sameSize && std::abs(placedWidth - w) < kSamePt && std::abs(placedHeight - h) < kSamePt;
        const double trim[4] = {cx - placedWidth / 2, cy - placedHeight / 2, cx + placedWidth / 2, cy + placedHeight / 2};
        std::copy(trim, trim + 4, p.trimPt);
        const double free[4] = {bleedAfter(across, p.column - 1, bleedAcross, outsideAcross), bleedAfter(down, p.row - 1, bleedDown, outsideDown),
                                bleedAfter(across, p.column, bleedAcross, outsideAcross), bleedAfter(down, p.row, bleedDown, outsideDown)};
        for (int edge = 0; edge < 2; ++edge) {
            p.clipPt[edge] = std::max(trim[edge] - o.bleedPt, cell[edge] - free[edge]);
            p.clipPt[edge + 2] = std::min(trim[edge + 2] + o.bleedPt, cell[edge + 2] + free[edge + 2]);
        }
    }
    const size_t blank = o.sides == Sides::One ? 0 : leaves.size() * 2 - o.pages.size();
    if (blank) out.notes.push_back(blank == 1 ? "1 blank page is added at the end." : std::to_string(blank) + " blank pages are added at the end.");
    if (booklet && !sameSize) out.notes.push_back("Not every page is as large as its cell. The pages stand at the fold.");
    if (!smaller.empty()) {
        char percent[16];
        std::snprintf(percent, sizeof(percent), "%.1f%%", smallest * 100);
        out.notes.push_back((smaller.size() == 1 ? "1 page is made smaller to fit, to " + std::string(percent)
                                                 : std::to_string(smaller.size()) + " pages are made smaller to fit, the smallest to " + percent) + ".");
    }
    *plan = std::move(out);
    if (error) error->clear();
    return true;
}

#if !PDFFIX_HAVE_MUPDF

bool readImpositionPages(const std::string&, std::vector<ImpositionPage>*, std::string* error) {
    if (error) *error = "Imposition requires MuPDF.";
    return false;
}

bool writeImposition(const std::string&, const std::string&, const ImpositionOptions&, const pexport::FileStat*,
                     const CancellationToken&, const std::function<void(double)>&, PdfPublishResult* result,
                     std::string* error, const std::shared_ptr<pexport::IFileOps>&) {
    if (result) *result = {};
    if (error) *error = "Imposition requires MuPDF.";
    return false;
}

bool checkImposition(const std::string&, const std::string&, const ImpositionOptions&, const CancellationToken&,
                     const std::function<void(double)>&, std::string* error) {
    if (error) *error = "Imposition requires MuPDF.";
    return false;
}

#else

namespace {

using namespace layoutpdf;
using Placement = ImpositionPlan::Placement;

std::string pageName(int page) { return "Page " + std::to_string(page + 1); }

void stopIfCancelled(const CancellationToken& cancel) {
    if (cancel.isCancellationRequested()) throw Failure("Operation cancelled.");
}

void toRect(const fz_rect& from, double to[4]) {
    to[0] = from.x0;
    to[1] = from.y0;
    to[2] = from.x1;
    to[3] = from.y1;
}

std::vector<ImpositionPage> pagesOf(const std::string& input) {
    OpenPdf pdf(input, 0);
    int count = 0;
    guarded(pdf.ctx, [&] { count = pdf_count_pages(pdf.ctx, pdf.doc); });
    std::vector<ImpositionPage> out(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        pdf.show(i);
        auto& page = out[static_cast<size_t>(i)];
        page.widthPt = pdf.widthPt;
        page.heightPt = pdf.heightPt;
        const fz_matrix view = fz_make_matrix(float(pdf.toView.a), float(pdf.toView.b), float(pdf.toView.c), float(pdf.toView.d),
                                              float(pdf.toView.e), float(pdf.toView.f));
        guarded(pdf.ctx, [&] {
            pdf_obj* object = pdf.page->obj;
            toRect(fz_transform_rect(pdf_to_rect(pdf.ctx, pdf_dict_get_inheritable(pdf.ctx, object, PDF_NAME(MediaBox))), view), page.mediaPt);
            const fz_rect visible = fz_make_rect(0, 0, float(pdf.widthPt), float(pdf.heightPt));
            fz_rect trim = fz_empty_rect;
            if (pdf_obj* box = pdf_dict_get(pdf.ctx, object, PDF_NAME(TrimBox)))
                trim = fz_intersect_rect(fz_transform_rect(pdf_to_rect(pdf.ctx, box), view), visible);
            page.hasTrim = trim.x1 - trim.x0 >= 3 && trim.y1 - trim.y0 >= 3;
            toRect(page.hasTrim ? trim : visible, page.trimPt);
        });
    }
    return out;
}

/** The page at its cut size with the bleed that can print, in source points, as far as the page has any. */
void areaOf(const ImpositionPage& page, double bleedPt, double scale, double out[4]) {
    grow(page.trimPt, bleedPt / scale, out);
    for (int i = 0; i < 2; ++i) {
        out[i] = std::max(out[i], page.mediaPt[i]);
        out[i + 2] = std::min(out[i + 2], page.mediaPt[i + 2]);
    }
}

/** The largest bleed that any placement needs from a page, in source points. */
std::map<int, double> bleedOfPages(const ImpositionOptions& o, const ImpositionPlan& plan) {
    std::map<int, double> out;
    for (const auto& p : plan.placements) {
        auto& bleed = out[p.page];
        bleed = std::max(bleed, o.bleedPt / p.scale);
    }
    return out;
}

/** From the source page's own coordinates to the sheet's (y up). */
Matrix matrixOf(const Matrix& toView, const ImpositionPage& page, const Placement& p, double sheetHeightPt) {
    const double s = p.scale;
    Matrix turn = {s, 0, 0, s, 0, 0};  // clockwise with y down
    if (p.rotation == 90) turn = {0, s, -s, 0, 0, 0};
    if (p.rotation == 180) turn = {-s, 0, 0, -s, 0, 0};
    if (p.rotation == 270) turn = {0, -s, s, 0, 0, 0};
    return toView.then({1, 0, 0, 1, -(page.trimPt[0] + page.trimPt[2]) / 2, -(page.trimPt[1] + page.trimPt[3]) / 2})
        .then(turn)
        .then({1, 0, 0, 1, (p.trimPt[0] + p.trimPt[2]) / 2, (p.trimPt[1] + p.trimPt[3]) / 2})
        .then({1, 0, 0, -1, 0, sheetHeightPt});
}

/** Calls `f(worker, i)` for every i. The first exception stops all. `done` is called on this thread. */
template <class F, class D>
void inParallel(size_t count, size_t workers, F f, D done) {
    std::atomic<size_t> next{0}, finished{0};
    const auto work = [&](size_t worker) {
        for (size_t i = next++; i < count; i = next++) {
            try {
                f(worker, i);
            } catch (...) {
                next = count;
                throw;
            }
            ++finished;
            if (worker == 0) done(static_cast<double>(finished) / static_cast<double>(count));
        }
    };
    std::vector<std::future<void>> others;
    for (size_t i = 1; i < workers && i < count; ++i) others.push_back(std::async(std::launch::async, work, i));
    work(0);
    for (auto& other : others) other.get();
}

size_t workersFor(size_t count) {
    return count < 4 ? 1 : std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 4);
}

using PageInks = std::map<int, std::vector<LayoutInk>>;

/** The inks that print in each placed page and its bleed. */
PageInks inksOfPages(const std::string& input, const ImpositionOptions& o, const std::vector<ImpositionPage>& document,
                     const ImpositionPlan& plan, const CancellationToken& cancel, const std::function<void(double)>& progress) {
    PageInks out;
    const auto bleeds = bleedOfPages(o, plan);
    const std::vector<std::pair<int, double>> pages(bleeds.begin(), bleeds.end());
    for (const auto& page : pages) out[page.first];
    inParallel(pages.size(), workersFor(pages.size()), [&](size_t, size_t i) {
        StepRepeatOptions one;
        one.pageIndex = pages[i].first;
        std::copy(document[pages[i].first].trimPt, document[pages[i].first].trimPt + 4, one.labelPt);
        one.bleedPt = pages[i].second;
        std::string error;
        if (!findLayoutInks(input, one, cancel, &out.at(pages[i].first), &error)) throw Failure(error);
    }, [&](double part) { if (progress) progress(part); });
    return out;
}

/** What one sheet draws. */
struct Sheet {
    std::vector<const Placement*> placements;
    std::vector<int> pages;  // each once
    std::vector<LayoutInk> inks;
    std::vector<LayoutMark> marks;
};

std::vector<Sheet> sheetsOf(const ImpositionPlan& plan, const PageInks& inks) {
    std::vector<Sheet> out(static_cast<size_t>(plan.sheets));
    for (const auto& p : plan.placements) {
        auto& sheet = out[static_cast<size_t>(p.sheet)];
        sheet.placements.push_back(&p);
        if (std::find(sheet.pages.begin(), sheet.pages.end(), p.page) != sheet.pages.end()) continue;
        sheet.pages.push_back(p.page);
        const auto found = inks.find(p.page);
        if (found == inks.end()) continue;
        for (const auto& ink : found->second)
            if (std::find(sheet.inks.begin(), sheet.inks.end(), ink) == sheet.inks.end()) sheet.inks.push_back(ink);
    }
    for (auto& sheet : out) {
        if (sheet.inks.empty()) continue;  // nothing prints on this sheet, so no plate needs marks
        sheet.marks = plan.marks;
        for (auto& mark : sheet.marks)
            for (size_t i = 0; i < sheet.inks.size(); ++i) mark.inks.push_back(static_cast<int>(i));
    }
    return out;
}

std::string formName(int page) { return "P" + std::to_string(page + 1); }

// ---- writing (specification 5.4) --------------------------------------------------------------------------

/** Drops a MuPDF object at the end of the block. */
template <class T, void (*drop)(fz_context*, T*)>
struct Owned {
    fz_context* ctx;
    T* value = nullptr;
    explicit Owned(fz_context* context) : ctx(context) {}
    ~Owned() { drop(ctx, value); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
};
using OwnedObj = Owned<pdf_obj, pdf_drop_obj>;
using OwnedBuffer = Owned<fz_buffer, fz_drop_buffer>;
using OwnedMap = Owned<pdf_graft_map, pdf_drop_graft_map>;
void dropPdf(fz_context* ctx, pdf_document* doc) { if (doc) fz_drop_document(ctx, &doc->super); }

/** A source page as it is in the new PDF. */
struct PlacedPage {
    explicit PlacedPage(fz_context* ctx) : form(ctx), resources(ctx), group(ctx) {}
    OwnedObj form, resources, group;
    Matrix toView;
    std::string groupText;  // "" = the page has no group
    bool cmyk = true;
};

void buildSheets(const std::string& input, const std::string& staged, const ImpositionOptions& o,
                 const std::vector<ImpositionPage>& document, const std::vector<Sheet>& sheets,
                 const std::map<int, double>& bleeds, const CancellationToken& cancel) {
    OpenPdf shared(input, bleeds.begin()->first);
    fz_context* ctx = shared.ctx;
    Owned<pdf_document, dropPdf> made(ctx);
    OwnedMap map(ctx);
    guarded(ctx, [&] {
        made.value = pdf_create_document(ctx);
        map.value = pdf_new_graft_map(ctx, made.value);
    });
    // First every page is prepared, because that can add objects to the PDF, and a graft map keeps the number of objects
    // that there were when it was used first.
    LentResources lent;
    std::set<int> alone;  // nested artwork of these pages borrows from another page as well
    for (const auto& [index, bleed] : bleeds) {
        stopIfCancelled(cancel);
        shared.show(index);
        double area[4];
        areaOf(document[static_cast<size_t>(index)], bleed, 1, area);
        const auto [annotation, pattern, damaged] = findObstacles(shared, area);
        if (damaged) throw Failure(pageName(index) + " is damaged and could not be drawn completely.");
        if (annotation)
            throw Failure(pageName(index) + " has an annotation or form field that prints. It is not part of the page content and would be lost.");
        if (pattern) throw Failure(pageName(index) + " contains a repeating pattern. Imposition cannot check patterns yet.");
        if (recordedFactor(ctx, shared.page->obj) < 1)
            throw Failure(pageName(index) + " is already distorted for a flexo plate and cannot be placed on a sheet.");

        try {
            if (!ResourceWalk(shared, &lent).run()) alone.insert(index);
        } catch (const Failure& failure) {
            throw Failure(pageName(index) + ": " + failure.what());
        }
    }

    std::map<int, std::unique_ptr<PlacedPage>> placed;
    for (const auto& [index, bleed] : bleeds) {
        stopIfCancelled(cancel);
        double area[4];
        areaOf(document[static_cast<size_t>(index)], bleed, 1, area);
        std::unique_ptr<OpenPdf> separate;
        OwnedMap separateMap(ctx);
        if (alone.count(index)) {
            separate = std::make_unique<OpenPdf>(input, index, ctx);
            ResourceWalk(*separate).run();
            guarded(ctx, [&] { separateMap.value = pdf_new_graft_map(ctx, made.value); });
        } else {
            shared.show(index);
        }
        OpenPdf& source = separate ? *separate : shared;
        pdf_graft_map* graft = separate ? separateMap.value : map.value;

        auto page = std::make_unique<PlacedPage>(ctx);
        page->toView = source.toView;
        page->cmyk = blendsInCmyk(ctx, source.page->obj);
        OwnedBuffer artwork(ctx), part(ctx);
        const Matrix back = source.toView.inverse();
        const auto p = back.apply(area[0], area[1]), q = back.apply(area[2], area[3]);
        char* groupText = nullptr;
        guarded(ctx, [&] {
            pdf_obj* object = source.page->obj;
            artwork.value = fz_new_buffer(ctx, 4096);
            pdf_obj* contents = pdf_dict_get(ctx, object, PDF_NAME(Contents));
            const bool several = pdf_is_array(ctx, contents) != 0;
            for (int i = 0, n = several ? pdf_array_len(ctx, contents) : 1; contents && i < n; ++i) {
                part.value = pdf_load_stream(ctx, several ? pdf_array_get(ctx, contents, i) : contents);
                fz_append_buffer(ctx, artwork.value, part.value);
                fz_append_byte(ctx, artwork.value, '\n');  // an operator never continues in the next stream
                fz_drop_buffer(ctx, part.value);
                part.value = nullptr;
            }
            if (pdf_obj* from = pdf_dict_get_inheritable(ctx, object, PDF_NAME(Resources)))
                page->resources.value = pdf_graft_mapped_object(ctx, graft, from);
            const fz_rect box = fz_make_rect(static_cast<float>(std::min(p.first, q.first)), static_cast<float>(std::min(p.second, q.second)),
                                             static_cast<float>(std::max(p.first, q.first)), static_cast<float>(std::max(p.second, q.second)));
            page->form.value = pdf_new_xobject(ctx, made.value, box, fz_identity, page->resources.value, artwork.value);
            if (pdf_obj* group = pdf_dict_get(ctx, object, PDF_NAME(Group))) {
                size_t length = 0;
                groupText = pdf_sprint_obj(ctx, nullptr, 0, &length, pdf_resolve_indirect(ctx, group), 1, 1);
                page->group.value = pdf_graft_mapped_object(ctx, graft, group);
            }
        });
        if (groupText) page->groupText = groupText;
        fz_free(ctx, groupText);
        placed[index] = std::move(page);
    }

    std::set<int> visited;
    for (const auto& sheet : sheets) {
        stopIfCancelled(cancel);
        // The group belongs to the sheet and not to the forms: overprint and blending then work as on the original page.
        const PlacedPage* first = sheet.pages.empty() ? nullptr : placed.at(sheet.pages.front()).get();  // null: a blank back
        pdf_obj* group = first ? first->group.value : nullptr;
        for (const int index : sheet.pages) {
            const PlacedPage& page = *placed.at(index);
            if (!sheet.marks.empty() && !page.cmyk)
                throw Failure(pageName(index) + " does not blend its colours in CMYK, so crop marks could be lost on some plates. Switch them off.");
            if (page.groupText == first->groupText) continue;
            if (!page.cmyk || !first->cmyk)
                throw Failure("Pages " + std::to_string(sheet.pages.front() + 1) + " and " + std::to_string(index + 1) +
                              " blend their colours in different colour spaces and cannot be on one sheet.");
            if (!group) group = page.group.value;
        }

        std::string drawing;
        for (const Placement* p : sheet.placements) {
            const Matrix m = matrixOf(placed.at(p->page)->toView, document[static_cast<size_t>(p->page)], *p, o.sheetHeightPt);
            drawing += "q\n";
            for (const double v : {p->clipPt[0], o.sheetHeightPt - p->clipPt[3], p->clipPt[2] - p->clipPt[0], p->clipPt[3] - p->clipPt[1]})
                appendPdfNumber(&drawing, v);
            drawing += "re W n\n";
            for (const double v : {m.a, m.b, m.c, m.d, m.e, m.f}) appendPdfNumber(&drawing, v);
            drawing += "cm\n/" + formName(p->page) + " Do\nQ\n";
        }
        drawing += layoutMarksDrawing(sheet.marks, sheet.inks, o.sheetHeightPt);
        if (drawing.empty()) drawing = "\n";

        std::vector<std::pair<std::string, pdf_obj*>> forms;
        std::vector<pdf_obj*> artwork;
        for (const int index : sheet.pages) {
            forms.push_back({formName(index), placed.at(index)->form.value});
            artwork.push_back(placed.at(index)->resources.value);
        }
        OwnedObj own(ctx), page(ctx);
        OwnedBuffer content(ctx);
        guarded(ctx, [&] {
            own.value = pdf_new_dict(ctx, made.value, 3);
            pdf_obj* objects = pdf_dict_put_dict(ctx, own.value, PDF_NAME(XObject), static_cast<int>(forms.size()));
            for (size_t i = 0; i < forms.size(); ++i) pdf_dict_puts(ctx, objects, forms[i].first.c_str(), forms[i].second);
            if (!sheet.marks.empty()) addMarkResources(ctx, made.value, own.value, artwork, sheet.inks, &visited);
            content.value = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char*>(drawing.data()), drawing.size());
            const fz_rect box = fz_make_rect(0, 0, static_cast<float>(o.sheetWidthPt), static_cast<float>(o.sheetHeightPt));
            page.value = pdf_add_page(ctx, made.value, box, 0, own.value, content.value);
            pdf_dict_put_rect(ctx, page.value, PDF_NAME(TrimBox), box);
            if (group) pdf_dict_put(ctx, page.value, PDF_NAME(Group), group);
            pdf_insert_page(ctx, made.value, -1, page.value);
        });
    }
    guarded(ctx, [&] {
        pdf_obj* fromRoot = pdf_dict_get(ctx, pdf_trailer(ctx, shared.doc), PDF_NAME(Root));
        pdf_obj* toRoot = pdf_dict_get(ctx, pdf_trailer(ctx, made.value), PDF_NAME(Root));
        pdf_obj* const kept[] = {PDF_NAME(OCProperties), PDF_NAME(OutputIntents)};
        for (pdf_obj* key : kept)
            if (pdf_obj* value = pdf_dict_get(ctx, fromRoot, key))
                pdf_dict_put_drop(ctx, toRoot, key, pdf_graft_mapped_object(ctx, map.value, value));
        pdf_write_options options = pdf_default_write_options;
        options.do_garbage = 3;
        options.do_compress = 1;
        pdf_save_document(ctx, made.value, staged.c_str(), &options);
    });
}

// ---- checking (specification 5.6) -------------------------------------------------------------------------

/** "sheet 2", or "sheet 1, back" for the same page of a PDF with fronts and backs. */
std::string sheetName(const ImpositionOptions& o, int index) {
    if (!hasBackPages(o.sides)) return "sheet " + std::to_string(index + 1);
    return "sheet " + std::to_string(index / 2 + 1) + (index % 2 ? ", back" : ", front");
}

std::string where(const ImpositionOptions& o, const Placement& p) {
    return "Page " + std::to_string(p.page + 1) + " on " + sheetName(o, p.sheet) + ", row " + std::to_string(p.row + 1) +
           ", column " + std::to_string(p.column + 1) + ",";
}

/** Every sheet draws the planned pages at the planned places, the marks, and nothing else. */
void checkStructure(const std::string& input, const std::string& output, const ImpositionOptions& o,
                    const std::vector<ImpositionPage>& document, const std::vector<Sheet>& sheets) {
    OpenPdf source(input, sheets.front().pages.front()), made(output, 0);
    std::map<int, Matrix> fromView;
    for (const auto& sheet : sheets)
        for (const int page : sheet.pages) {
            if (fromView.count(page)) continue;
            source.show(page);
            fromView[page] = source.toView.inverse();
        }
    fz_context* ctx = made.ctx;
    int count = 0;
    guarded(ctx, [&] { count = pdf_count_pages(ctx, made.doc); });
    if (count != static_cast<int>(sheets.size())) throw Failure("The new PDF does not have the planned number of sheets.");
    const auto near = [](double a, double b) { return std::abs(a - b) < 0.01; };
    for (size_t s = 0; s < sheets.size(); ++s) {
        const Sheet& sheet = sheets[s];
        const std::string name = sheetName(o, static_cast<int>(s));
        made.show(static_cast<int>(s));
        const bool marked = !sheet.marks.empty();
        const auto spots = std::count_if(sheet.inks.begin(), sheet.inks.end(), [](const LayoutInk& ink) { return ink.kind == kInkSpot; });
        bool sound = false;
        OwnedBuffer data(ctx);
        unsigned char* bytes = nullptr;
        size_t length = 0;
        guarded(ctx, [&] {
            pdf_obj* page = made.page->obj;
            pdf_obj* resources = pdf_dict_get(ctx, page, PDF_NAME(Resources));
            pdf_obj* objects = pdf_dict_get(ctx, resources, PDF_NAME(XObject));
            sound = pdf_dict_len(ctx, resources) == (marked ? (spots ? 3 : 2) : 1) &&
                    pdf_dict_len(ctx, objects) == static_cast<int>(sheet.pages.size()) &&
                    pdf_dict_get_inheritable_int(ctx, page, PDF_NAME(Rotate)) == 0 && !pdf_dict_get(ctx, page, PDF_NAME(UserUnit)) &&
                    !pdf_dict_get(ctx, page, PDF_NAME(Annots));
            if (marked) {
                pdf_obj* state = pdf_dict_getp(ctx, resources, "ExtGState/MarkOverprint");
                sound = sound && pdf_dict_get_bool(ctx, state, PDF_NAME(OP)) && pdf_dict_get_bool(ctx, state, PDF_NAME(op)) &&
                        pdf_dict_get_int(ctx, state, PDF_NAME(OPM)) == 1;
            }
            data.value = pdf_load_stream(ctx, pdf_dict_get(ctx, page, PDF_NAME(Contents)));
            length = fz_buffer_storage(ctx, data.value, &bytes);
        });
        if (!sound || !near(made.widthPt, o.sheetWidthPt) || !near(made.heightPt, o.sheetHeightPt))
            throw Failure("The new PDF is not built as planned: " + name + ".");
        std::string drawing(reinterpret_cast<const char*>(bytes), length);
        const std::string marks = layoutMarksDrawing(sheet.marks, sheet.inks, o.sheetHeightPt);
        while (!drawing.empty() && drawing.back() != '\n') drawing.pop_back();
        if (drawing.size() < marks.size() || drawing.compare(drawing.size() - marks.size(), marks.size(), marks) != 0)
            throw Failure("The crop marks are not drawn as planned: " + name + ".");
        drawing.resize(drawing.size() - marks.size());

        std::istringstream in(drawing);
        in.imbue(std::locale::classic());
        const auto word = [&](const std::string& expected) {
            std::string found;
            in >> found;
            return found == expected;
        };
        for (const Placement* p : sheet.placements) {
            double clip[4] = {}, m[6] = {};
            bool ok = word("q");
            for (double& v : clip) in >> v;
            ok = ok && word("re") && word("W") && word("n");
            for (double& v : m) in >> v;
            ok = ok && word("cm") && word("/" + formName(p->page)) && word("Do") && word("Q") && in.good();
            ok = ok && near(clip[0], p->clipPt[0]) && near(o.sheetHeightPt - clip[1], p->clipPt[3]) &&
                 near(clip[0] + clip[2], p->clipPt[2]) && near(o.sheetHeightPt - clip[1] - clip[3], p->clipPt[1]);
            // Three corners of the original page fix the place, size, direction and handedness.
            for (int corner = 0; corner < 3 && ok; ++corner) {
                const auto view = cornerOf(document[static_cast<size_t>(p->page)].trimPt, corner);
                const auto own = fromView.at(p->page).apply(view.first, view.second);
                const auto at = Matrix{m[0], m[1], m[2], m[3], m[4], m[5]}.apply(own.first, own.second);
                const auto expected = cornerOf(p->trimPt, corner + p->rotation / 90);
                ok = near(at.first, expected.first) && near(o.sheetHeightPt - at.second, expected.second);
            }
            if (!ok) throw Failure(where(o, *p) + " is missing or in the wrong place.");
        }
        std::string rest;
        if (in >> rest) throw Failure("There is more than the planned pages on " + name + ".");
    }
}

/** Compares one placed page with the original, ink by ink. */
void checkPlacement(PdfSeparationEngine& made, const std::string& input, const ImpositionOptions& o,
                    const ImpositionPage& page, const Placement& p, const CancellationToken& cancel) {
    std::string error;
    // The original with only its CropBox and Rotate changed, so that MuPDF draws it turned the same way.
    PdfSeparationEngine original;
    if (!original.loadDocument(input, &error)) throw Failure(error);
    double area[4];
    areaOf(page, o.bleedPt, p.scale, area);
    const float shown[4] = {static_cast<float>(area[0]), static_cast<float>(area[1]), static_cast<float>(area[2]), static_cast<float>(area[3])};
    if (!original.showOnlyArea(p.page, shown, p.rotation, &error)) throw Failure(error);

    // How far the area reaches beyond the page on each side of the placed page: left, top, right, bottom.
    const double beyond[4] = {page.trimPt[0] - area[0], page.trimPt[1] - area[1], area[2] - page.trimPt[2], area[3] - page.trimPt[3]};
    double around[4];
    for (int side = 0; side < 4; ++side) around[(side + p.rotation / 90) % 4] = beyond[side] * p.scale;
    const double left = p.trimPt[0] - around[0], top = p.trimPt[1] - around[1];
    const double widthPt = p.trimPt[2] + around[2] - left, heightPt = p.trimPt[3] + around[3] - top;

    double scale = std::max(kCheckPpi / 72, (kMinRasterPx + 6) / std::min(p.trimPt[2] - p.trimPt[0], p.trimPt[3] - p.trimPt[1]));
    // Half a pixel could be rounded one way here and the other way in extractRegion.
    const auto halfway = [&](double lengthPt) {
        const double pixels = lengthPt * scale;
        return std::abs(pixels - std::floor(pixels) - 0.5) < 0.05;
    };
    for (int i = 0; i < 2000 && (halfway(widthPt) || halfway(heightPt)); ++i) scale *= 1.0001;
    const int width = static_cast<int>(std::lround(widthPt * scale)), height = static_cast<int>(std::lround(heightPt * scale));
    const double sx = width / widthPt, sy = height / heightPt;

    const auto draw = [&](PdfSeparationEngine& engine, int index, double x, double y, double w, double h, double factor, int wPx, int hPx,
                          PageSeparation* out) {
        stopIfCancelled(cancel);
        int contentErrors = 0;
        if (!engine.extractRegionKeepingPage(index, static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + w),
                                             static_cast<float>(y + h), static_cast<float>(factor), out, &error, RenderUsage::Print,
                                             &contentErrors))
            throw Failure(error);
        if (contentErrors > 0) throw Failure(pageName(p.page) + " is damaged and could not be drawn completely.");
        if (out->widthPx != wPx || out->heightPx != hPx) throw Failure(where(o, p) + " could not be drawn at the requested resolution.");
    };
    /** On a pixel grid that starts `shift` pixels further. */
    const auto compare = [&](double shift) {
        // The part of the area that can print, in whole pixels.
        const int x0 = std::max(0, static_cast<int>(std::ceil((p.clipPt[0] - left) * sx - shift - 1e-3)));
        const int y0 = std::max(0, static_cast<int>(std::ceil((p.clipPt[1] - top) * sy - shift - 1e-3)));
        const int x1 = std::min(width - (shift > 0), static_cast<int>(std::floor((p.clipPt[2] - left) * sx - shift + 1e-3)));
        const int y1 = std::min(height - (shift > 0), static_cast<int>(std::floor((p.clipPt[3] - top) * sy - shift + 1e-3)));
        const int w = x1 - x0, h = y1 - y0;
        const int across = (w - 1) / (kTilePx - 2) + 1, down = (h - 1) / (kTilePx - 2) + 1;
        PlateComparer comparer(width, height, kAllowedLevels);
        PageSeparation found, expected;
        for (int row = 0; row < down; ++row)
            for (int column = 0; column < across; ++column) {
                const auto edge = [](int from, int length, int index, int count) {
                    return from + static_cast<int>(static_cast<long long>(length) * index / count);
                };
                PlateComparer::Rect core{edge(x0, w, column, across), edge(y0, h, row, down), edge(x0, w, column + 1, across),
                                         edge(y0, h, row + 1, down)};
                const int fromX = std::max(x0, core.x0 - 1), fromY = std::max(y0, core.y0 - 1);  // the pixel rule looks one pixel further
                const int wPx = std::min(x1, core.x1 + 1) - fromX, hPx = std::min(y1, core.y1 + 1) - fromY;
                core = {std::max(core.x0, x0 + kEdgePx), std::max(core.y0, y0 + kEdgePx), std::min(core.x1, x1 - kEdgePx),
                        std::min(core.y1, y1 - kEdgePx)};
                const double x = (fromX + shift) / sx, y = (fromY + shift) / sy;
                draw(original, p.page, x / p.scale, y / p.scale, wPx / sx / p.scale, hPx / sy / p.scale, scale * p.scale, wPx, hPx, &expected);
                draw(made, p.sheet, left + x, top + y, wPx / sx, hPx / sy, scale, wPx, hPx, &found);
                if (!comparer.addTile(found, expected, fromX, fromY, core, &error)) throw Failure(error);
            }
        PageCompareResult result;
        comparer.finish(static_cast<float>(width / sx), static_cast<float>(height / sy), &result);
        return result;
    };
    const auto a = compare(0);
    if (a.state == PageCompareResult::State::NoDifferenceFound) return;
    // Small letters and thin lines are rounded to parts of a pixel, in one PDF sometimes to the other side. Such specks are
    // somewhere else on every grid. A real difference is at the same place on all of them (STEP_REPEAT_SPEC.md 5.6.4).
    bool real = !a.addedInks.empty() || !a.removedInks.empty() || a.moreAreas;
    if (!real) {
        const double close = 3 / scale;
        auto remaining = a.areas;
        for (const double shift : {0.4, 0.7, 0.2, 0.55, 0.85, 0.1}) {
            const auto b = compare(shift);
            if (!b.moreAreas)
                remaining.erase(std::remove_if(remaining.begin(), remaining.end(), [&](const auto& one) {
                    return std::none_of(b.areas.begin(), b.areas.end(), [&](const auto& other) {
                        return one.x0Pt < other.x1Pt + close && other.x0Pt < one.x1Pt + close && one.y0Pt < other.y1Pt + close &&
                               other.y0Pt < one.y1Pt + close;
                    });
                }), remaining.end());
            if (remaining.empty()) break;
        }
        real = !remaining.empty();
    }
    if (!real) return;
    std::string list;
    const auto add = [&](const std::string& ink) { list += (list.empty() ? "" : ", ") + ink; };
    for (const auto& ink : a.addedInks) add(ink);
    for (const auto& ink : a.removedInks) add(ink);
    for (const auto& ink : a.changedInks) add(ink.ink);
    throw Failure(where(o, p) + " would not print like the original (" + list + ").");
}

/** Nothing prints beside the pages and the marks. */
void checkRest(PdfSeparationEngine& made, int index, const ImpositionOptions& o, const Sheet& sheet, const CancellationToken& cancel) {
    constexpr double kScale = 150.0 / 72, kStep = 1500 / kScale, kInset = kEdgePx / kScale;
    const auto pieces = [](double length) { return std::max(1, static_cast<int>(std::ceil(length / kStep))); };
    const int across = pieces(o.sheetWidthPt), down = pieces(o.sheetHeightPt);
    const double w = o.sheetWidthPt / across, h = o.sheetHeightPt / down;
    PageSeparation found;
    std::string error;
    std::vector<bool> planned;
    for (int row = 0; row < down; ++row)
        for (int column = 0; column < across; ++column) {
            stopIfCancelled(cancel);
            const double x0 = column * w, y0 = row * h;
            int contentErrors = 0;
            if (!made.extractRegionKeepingPage(index, static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x0 + w),
                                               static_cast<float>(y0 + h), static_cast<float>(kScale), &found, &error, RenderUsage::Print,
                                               &contentErrors))
                throw Failure(error);
            const double sx = found.widthPx / w, sy = found.heightPx / h;
            planned.assign(static_cast<size_t>(found.widthPx) * found.heightPx, false);
            const auto allow = [&](const double rect[4]) {
                const int left = std::max(0, static_cast<int>(std::floor((rect[0] - kInset - x0) * sx)));
                const int right = std::min(found.widthPx, static_cast<int>(std::ceil((rect[2] + kInset - x0) * sx)));
                const int top = std::max(0, static_cast<int>(std::floor((rect[1] - kInset - y0) * sy)));
                const int bottom = std::min(found.heightPx, static_cast<int>(std::ceil((rect[3] + kInset - y0) * sy)));
                for (int y = top; y < bottom; ++y)
                    for (int x = left; x < right; ++x) planned[static_cast<size_t>(y) * found.widthPx + x] = true;
            };
            for (const Placement* p : sheet.placements) allow(p->clipPt);
            for (const auto& mark : sheet.marks) allow(mark.rectPt);
            for (const auto& plane : found.planes)
                for (size_t i = 0; i < plane.pixels.size(); ++i)
                    if (plane.pixels[i] > kAllowedLevels && !planned[i])
                        throw Failure("Artwork would print beside the pages on " + sheetName(o, index) + ".");
        }
}

void checkSheets(const std::string& input, const std::string& output, const ImpositionOptions& o,
                 const std::vector<ImpositionPage>& document, const ImpositionPlan& plan, const std::vector<Sheet>& sheets,
                 const CancellationToken& cancel, const std::function<void(double)>& progress) {
    checkStructure(input, output, o, document, sheets);
    const size_t workers = workersFor(plan.placements.size());
    std::vector<std::unique_ptr<PdfSeparationEngine>> made;  // one per thread
    std::string error;
    for (size_t i = 0; i < workers; ++i) {
        made.push_back(std::make_unique<PdfSeparationEngine>());
        if (!made.back()->loadDocument(output, &error)) throw Failure("The new PDF cannot be opened: " + error);
    }
    const auto part = [&](double from, double to) {
        return [&progress, from, to](double done) { if (progress) progress(from + (to - from) * done); };
    };
    inParallel(plan.placements.size(), workers, [&](size_t worker, size_t i) {
        const auto& p = plan.placements[i];
        checkPlacement(*made[worker], input, o, document[static_cast<size_t>(p.page)], p, cancel);
    }, part(0, 0.8));
    inParallel(sheets.size(), workers, [&](size_t worker, size_t i) {
        checkLayoutMarks(*made[worker], static_cast<int>(i), sheets[i].marks, sheets[i].inks, 1, cancel);
        checkRest(*made[worker], static_cast<int>(i), o, sheets[i], cancel);
    }, part(0.8, 1));
}

}  // namespace

bool readImpositionPages(const std::string& input, std::vector<ImpositionPage>* pages, std::string* error) {
    return attempt(error, [&] { *pages = pagesOf(input); });
}

bool checkImposition(const std::string& input, const std::string& output, const ImpositionOptions& options,
                     const CancellationToken& cancel, const std::function<void(double)>& progress, std::string* error) {
    return attempt(error, [&] {
        const auto document = pagesOf(input);
        ImpositionPlan plan;
        std::string reason;
        if (!planImposition(options, document, &plan, &reason)) throw Failure(reason);
        PageInks inks;
        if (!plan.marks.empty()) inks = inksOfPages(input, options, document, plan, cancel, {});
        checkSheets(input, output, options, document, plan, sheetsOf(plan, inks), cancel, progress);
    });
}

bool writeImposition(const std::string& input, const std::string& output, const ImpositionOptions& options,
                     const pexport::FileStat* expectedSource, const CancellationToken& cancel,
                     const std::function<void(double)>& progress, PdfPublishResult* result, std::string* error,
                     const std::shared_ptr<pexport::IFileOps>& fileOps) {
    if (result) *result = {};
    std::vector<ImpositionPage> document;
    ImpositionPlan plan;
    std::string message;
    if (!readImpositionPages(input, &document, &message) || !planImposition(options, document, &plan, &message)) {
        if (result) {
            result->status = PdfPublishStatus::InvalidInput;
            result->error = message;
        }
        if (error) *error = message;
        return false;
    }
    std::vector<Sheet> sheets;
    return publishVerifiedPdf(
        input, output, "imposition", expectedSource, cancel, fileOps,
        [&](const std::string& staged, std::string* reason) {
            return attempt(reason, [&] {
                const auto bleeds = bleedOfPages(options, plan);
                {
                    PdfSeparationEngine engine;
                    std::string problem;
                    if (!engine.loadDocument(input, &problem)) throw Failure(problem);
                    for (const auto& page : bleeds) {
                        stopIfCancelled(cancel);
                        std::vector<std::string> warnings;
                        if (!engine.detectUnsupportedVisibility(page.first, &warnings, &problem))
                            throw Failure(problem.empty() ? "The layers could not be checked." : problem);
                        if (!warnings.empty()) throw Failure(warnings.front());
                    }
                }
                PageInks inks;
                if (!plan.marks.empty())
                    inks = inksOfPages(input, options, document, plan, cancel, [&](double done) { if (progress) progress(0.2 * done); });
                sheets = sheetsOf(plan, inks);
                buildSheets(input, staged, options, document, sheets, bleeds, cancel);
            });
        },
        [&](const std::string& staged, std::string* reason) {
            return attempt(reason, [&] {
                checkSheets(input, staged, options, document, plan, sheets, cancel,
                            [&](double done) { if (progress) progress(0.2 + 0.8 * done); });
            });
        },
        result, error);
}

#endif

}  // namespace pdffix
