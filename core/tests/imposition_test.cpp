// Tests of docs/prepress/IMPOSITION_SPEC.md. Without an argument every part runs; with one, only that part.
#include "Imposition.h"
#include "step_repeat_test_support.h"

#include <functional>

namespace {

const std::string kTrim = "/MediaBox [0 0 200 200] /TrimBox [20 110 120 170]";  // view 20, 30 to 120, 90
/** A square in the middle of the page, with another tint of black on every page. */
std::string own(int page) { return "0 0 0 " + std::to_string(0.2 + 0.1 * page) + " k 65 135 10 10 re f\n"; }
int ownLevel(int page) { return static_cast<int>(std::lround(255 * (0.2 + 0.1 * page))); }

std::string pages(int count, const std::string& boxes = kTrim, const std::string& extra = "", const std::string& before = kSheet) {
    tt::MiniPdf file;
    for (int i = 0; i < count; ++i) file.page(before + kLabel + own(i), kSpaces, boxes, extra);
    return write(file.build());
}
ImpositionOptions sheet(std::vector<int> list, int columns = 2, int rows = 2) {
    ImpositionOptions o;
    o.pages = std::move(list);
    o.columns = columns;
    o.rows = rows;
    o.sheetWidthPt = 400;
    o.sheetHeightPt = 300;
    o.gutterAcrossPt = o.gutterDownPt = 12;
    o.bleedPt = 5;
    o.cropMarks.offsetPt = 6;
    o.cropMarks.lengthPt = 14;
    return o;
}
/** Pages of 100 x 60 pt without a PDF. */
std::vector<ImpositionPage> sizes(int count, double width = 100, double height = 60) {
    ImpositionPage page;
    page.widthPt = page.trimPt[2] = page.mediaPt[2] = width;
    page.heightPt = page.trimPt[3] = page.mediaPt[3] = height;
    return std::vector<ImpositionPage>(static_cast<size_t>(count), page);
}
ImpositionPlan planned(const ImpositionOptions& o, const std::vector<ImpositionPage>& document, int line) {
    ImpositionPlan out;
    std::string error;
    if (!planImposition(o, document, &out, &error)) failed(line, error);
    return out;
}
std::string planRefused(const ImpositionOptions& o, const std::vector<ImpositionPage>& document) {
    ImpositionPlan out;
    std::string error;
    CHECK(!planImposition(o, document, &out, &error) && out.placements.empty());
    return error;
}
std::string impose(const std::string& input, const ImpositionOptions& o, int line, std::string* why = nullptr) {
    const auto before = read(input), output = newPath();
    std::string error;
    PdfPublishResult result;
    const bool ok = writeImposition(input, output, o, nullptr, {}, {}, &result, &error);
    CHECK(read(input) == before);
    CHECK(ok == fs::exists(fs::u8path(output)) && ok == result.committed);
    if (why) *why = error;
    else if (!ok) failed(line, error);
    return ok ? output : std::string();
}
std::string imposeRefused(const std::string& input, const ImpositionOptions& o) {
    std::string error;
    CHECK(impose(input, o, __LINE__, &error).empty() && !error.empty());
    return error;
}
ImpositionPlan planOf(const std::string& input, const ImpositionOptions& o) {
    std::vector<ImpositionPage> document;
    std::string error;
    REQUIRE(readImpositionPages(input, &document, &error));
    return planned(o, document, __LINE__);
}
bool noted(const ImpositionPlan& p, const std::string& part) {
    return std::any_of(p.notes.begin(), p.notes.end(), [&](const std::string& note) { return contains(note, part); });
}

void lists() {
    test = "IM-01";
    std::string error;
    const auto list = [&](const std::string& text, int count = 9) {
        std::vector<int> out{-1};
        error.clear();
        if (!parsePageList(text, count, &out, &error)) CHECK(out == std::vector<int>{-1} && !error.empty());
        return out;
    };
    using L = std::vector<int>;
    CHECK(list("1,3-5") == (L{0, 2, 3, 4}));
    CHECK(list(" 5 - 3 ; 1, 1 ") == (L{4, 3, 2, 0, 0}));
    CHECK(list("", 3) == (L{0, 1, 2}) && list("  ", 2) == (L{0, 1}));
    CHECK(list("9") == (L{8}));
    for (const char* wrong : {"0", "10", "1-10", "a", "1,,2", "1,", ",1", "1-", "-1", "1-2-3", "99999999999", "1.5"}) CHECK(list(wrong) == L{-1});
    CHECK(list("10") == L{-1} && contains(error, "has 9 pages"));
    CHECK(list("", kMaxImposedPages + 1) == L{-1} && list("1-1999,1", 2000).size() == 2000 && list("1-2000,1", 2000) == L{-1});
}

void planning() {
    const auto four = sizes(9);
    test = "IM-02";  // order, sheets and places
    auto p = planned(sheet({0, 1, 2, 3, 4}), four, __LINE__);
    CHECK(p.sheets == 2 && p.placements.size() == 5);
    CHECK(p.placements[1].column == 1 && p.placements[1].row == 0 && p.placements[2].row == 1 && p.placements[2].column == 0);
    CHECK(p.placements[4].sheet == 1 && p.placements[4].page == 4 && p.placements[4].row == 0 && p.placements[4].column == 0);
    CHECK(close(p.placements[0].trimPt[0], 94) && close(p.placements[0].trimPt[1], 84));  // (400 - 212) / 2, (300 - 132) / 2
    CHECK(close(p.placements[3].trimPt[0], 206) && close(p.placements[3].trimPt[1], 156) && close(p.placements[3].trimPt[3], 216));
    auto o = sheet({0});
    o.gripperPt = 40;
    CHECK(close(planned(o, four, __LINE__).placements[0].trimPt[1], 64));
    o.rotation = 90;
    p = planned(o, four, __LINE__);
    CHECK(close(p.cellWidthPt, 60) && close(p.cellHeightPt, 100));
    o = sheet({0, 1, 2, 3});
    o.alternate = ImpositionOptions::Alternate::Rows;
    o.rotation = 270;
    o.sheetHeightPt = 400;
    p = planned(o, four, __LINE__);
    CHECK(p.placements[1].rotation == 270 && p.placements[2].rotation == 90);
    o.alternate = ImpositionOptions::Alternate::Columns;
    p = planned(o, four, __LINE__);
    CHECK(p.placements[1].rotation == 90 && p.placements[2].rotation == 270);

    test = "IM-03";  // bleed never overlaps
    o = sheet({0, 1, 2, 3});
    o.gutterAcrossPt = 6;
    p = planned(o, four, __LINE__);
    CHECK(close(p.placements[0].clipPt[2], p.placements[1].clipPt[0]) && close(p.placements[0].clipPt[2] - p.placements[0].trimPt[2], 3));
    CHECK(close(p.placements[0].trimPt[0] - p.placements[0].clipPt[0], 5) && close(p.placements[0].clipPt[3] - p.placements[0].trimPt[3], 5));
    CHECK(noted(p, "bleed between the columns") && !noted(p, "bleed between the rows"));
    o.gutterAcrossPt = o.gutterDownPt = 0;
    CHECK(noted(planned(o, four, __LINE__), "no room for bleed between the rows"));

    test = "IM-04";  // cell size and scaling
    auto mixed = sizes(3);
    mixed[1] = sizes(1, 50, 50)[0];
    mixed[2] = sizes(1, 200, 60)[0];
    o = sheet({0, 1}, 2, 1);
    p = planned(o, mixed, __LINE__);
    CHECK(close(p.cellWidthPt, 100) && close(p.placements[1].trimPt[0] - p.placements[1].cellPt[0], 25) && p.placements[1].scale == 1);
    o.pages = {0, 2};
    o.cellWidthPt = 100;
    o.cellHeightPt = 60;
    CHECK(contains(planRefused(o, mixed), "Page 3"));
    o.scaling = ImpositionOptions::Scaling::ShrinkToFit;
    p = planned(o, mixed, __LINE__);
    CHECK(p.placements[0].scale == 1 && close(p.placements[1].scale, .5) && noted(p, "50.0%"));
    CHECK(close(p.placements[1].trimPt[2] - p.placements[1].trimPt[0], 100) && close(p.placements[1].trimPt[3] - p.placements[1].trimPt[1], 30));
    o.pages = {1};
    CHECK(planned(o, mixed, __LINE__).placements[0].scale == 1);
    o.scaling = ImpositionOptions::Scaling::Fit;
    CHECK(close(planned(o, mixed, __LINE__).placements[0].scale, 1.2));
    o.cellHeightPt = 0;
    CHECK(contains(planRefused(o, mixed), "both"));

    test = "IM-05";  // the sheet is large enough, also for the marks
    o = sheet({0});
    o.sheetWidthPt = 212 + 40;
    o.sheetHeightPt = 132 + 40;
    planned(o, four, __LINE__);
    o.sheetWidthPt -= 1;
    CHECK(contains(planRefused(o, four), "at least 88.9 x 60.68 mm") || contains(planRefused(o, four), "at least"));
    o.cropMarks.on = false;
    CHECK(planned(o, four, __LINE__).marks.empty());
    o.sheetWidthPt = 212;
    o.sheetHeightPt = 132;
    planned(o, four, __LINE__);
    o.gripperPt = 1;
    CHECK(contains(planRefused(o, four), "do not fit"));

    test = "IM-06";  // crop marks
    o = sheet({0});
    o.gripperPt = 30;
    p = planned(o, four, __LINE__);
    // 4 cut lines each way; outside on two sides. Between the pages there is no room: 12 - 2 * 6 = 0.
    CHECK(p.marks.size() == 16 && noted(p, "crop marks between the columns"));
    const auto apart = [&](const ImpositionPlan& made, double distance) {
        for (const auto& mark : made.marks)
            for (const auto& placed : made.placements) {
                const auto &a = mark.rectPt, &b = placed.trimPt;
                if (a[0] < b[2] + distance - .01 && b[0] < a[2] + distance - .01 && a[1] < b[3] + distance - .01 && b[1] < a[3] + distance - .01)
                    if ((a[0] < b[2] && b[0] < a[2]) || (a[1] < b[3] && b[1] < a[3]) || distance == 0) return false;
        }
        return true;
    };
    o.pages = {0, 1, 2, 3};
    CHECK(apart(planned(o, four, __LINE__), 0));
    for (const auto& mark : p.marks)
        CHECK(mark.kind == LayoutMark::Kind::Crop && mark.rectPt[0] >= 0 && mark.rectPt[1] >= 0 && mark.rectPt[2] <= 400 && mark.rectPt[3] <= 270);
    o.gutterAcrossPt = 24;  // 12 pt between: one line for both pages
    CHECK(planned(o, four, __LINE__).marks.size() == 20);
    o.gutterAcrossPt = 60;  // 48 pt between: a mark for each page
    p = planned(o, four, __LINE__);
    CHECK(p.marks.size() == 24 && apart(p, 0));
    o.gutterAcrossPt = o.gutterDownPt = 0;  // one cut between two pages
    CHECK(planned(o, four, __LINE__).marks.size() == 12);
    o.gutterDownPt = .1;
    CHECK(contains(planRefused(o, four), "gutter"));
    o = sheet({0});
    o.cropMarks.offsetPt = 4;
    CHECK(contains(planRefused(o, four), "on the bleed"));

    test = "IM-07";  // wrong settings
    const auto wrong = [&](const std::function<void(ImpositionOptions&)>& change) {
        auto bad = sheet({0});
        change(bad);
        return planRefused(bad, four);
    };
    CHECK(!wrong([](auto& b) { b.pages.clear(); }).empty());
    CHECK(!wrong([](auto& b) { b.pages = {9}; }).empty());
    CHECK(!wrong([](auto& b) { b.pages = {-1}; }).empty());
    CHECK(!wrong([](auto& b) { b.pages.assign(kMaxImposedPages + 1, 0); }).empty());
    CHECK(!wrong([](auto& b) { b.rows = 0; }).empty());
    CHECK(!wrong([](auto& b) { b.rows = b.columns = 100000; }).empty());
    CHECK(!wrong([](auto& b) { b.rotation = 45; }).empty());
    CHECK(!wrong([](auto& b) { b.gutterDownPt = -1; }).empty());
    CHECK(!wrong([](auto& b) { b.bleedPt = std::nan(""); }).empty());
    CHECK(!wrong([](auto& b) { b.sheetWidthPt = 15000; }).empty());
    CHECK(!wrong([](auto& b) { b.sheetWidthPt = 0; }).empty());
    CHECK(!wrong([](auto& b) { b.cropMarks.linePt = 0; }).empty());
    CHECK(contains(wrong([](auto& b) { b.cellWidthPt = b.cellHeightPt = 15; b.scaling = ImpositionOptions::Scaling::Fit; }), "too small"));
}

using Sides = ImpositionOptions::Sides;
using Placement = ImpositionPlan::Placement;
ImpositionOptions twoSided(std::vector<int> list, Sides sides, int columns = 2, int rows = 2) {
    auto o = sheet(std::move(list), columns, rows);
    o.sides = sides;
    o.sheetWidthPt = 600;
    o.sheetHeightPt = 500;
    o.gripperPt = 20;
    return o;
}
std::vector<int> firstPages(int count) {
    std::vector<int> out;
    for (int i = 0; i < count; ++i) out.push_back(i);
    return out;
}
/** A corner of the page itself, on the sheet: 0 = its top-left, 1 = its top-right, 2 = its bottom-right. */
std::pair<double, double> cornerOnSheet(const Placement& p, int corner) {
    corner = (corner + p.rotation / 90) % 4;
    return {p.trimPt[corner == 1 || corner == 2 ? 2 : 0], p.trimPt[corner >= 2 ? 3 : 1]};
}
/**
 * Turns the paper as a person would, and returns what is behind a placement. The page behind must have its top-right corner
 * behind the top-left one of the front: then a leaf can be turned like in a book, and its back is upright.
 */
const Placement* behind(const ImpositionOptions& o, const ImpositionPlan& p, const Placement& front) {
    const bool twoPages = o.sides == Sides::Turn || o.sides == Sides::Tumble, over = o.sides == Sides::Tumble || o.sides == Sides::WorkAndTumble;
    const auto seen = [&](std::pair<double, double> at) {
        return over ? std::pair{at.first, o.sheetHeightPt - at.second} : std::pair{o.sheetWidthPt - at.first, at.second};
    };
    const auto same = [](std::pair<double, double> a, std::pair<double, double> b) { return close(a.first, b.first) && close(a.second, b.second); };
    for (const auto& back : p.placements)
        if (back.sheet == (twoPages ? front.sheet ^ 1 : front.sheet) && same(seen(cornerOnSheet(front, 0)), cornerOnSheet(back, 1)) &&
            same(seen(cornerOnSheet(front, 1)), cornerOnSheet(back, 0)) && same(seen(cornerOnSheet(front, 2)), cornerOnSheet(back, 3)))
            return &back;
    return nullptr;
}

void sides() {
    const auto document = sizes(40);
    test = "IM-30";  // every back is behind its front
    for (const auto way : {Sides::Turn, Sides::Tumble, Sides::WorkAndTurn, Sides::WorkAndTumble})
        for (const int rotation : {0, 90, 180, 270})
            for (const auto alternate : {ImpositionOptions::Alternate::None, ImpositionOptions::Alternate::Rows, ImpositionOptions::Alternate::Columns}) {
                auto o = twoSided(firstPages(20), way, 4, 2);
                o.rotation = rotation;
                o.alternate = alternate;
                const auto p = planned(o, document, __LINE__);
                const bool two = way == Sides::Turn || way == Sides::Tumble;
                CHECK(p.placements.size() == 20 && p.sheets == (two ? 4 : 3));  // 10 leaves: 8 or 4 on a sheet of paper
                CHECK(hasBackPages(way) == two);
                for (const auto& front : p.placements) {
                    const auto* back = behind(o, p, front);
                    CHECK(back && back->page == (front.page ^ 1));
                    if (two) CHECK(front.sheet % 2 == front.page % 2);
                }
            }
    {
        // Pages of different sizes are still behind each other, and a missing last back is blank.
        auto mixed = sizes(3);
        mixed[0] = mixed[1] = sizes(1, 60, 50)[0];
        auto o = twoSided({0, 1, 2}, Sides::Turn, 2, 1);
        auto p = planned(o, mixed, __LINE__);
        CHECK(p.placements.size() == 3 && p.sheets == 2 && noted(p, "1 blank page"));
        CHECK(behind(o, p, p.placements[0]) && !behind(o, p, p.placements[1]));
        // Order on the paper: the front reads from left to right, its back from right to left.
        CHECK(p.placements[0].page == 0 && p.placements[1].page == 2 && p.placements[2].page == 1 && p.placements[2].column == 1);
        o.columns = 1;
        CHECK(planned(o, mixed, __LINE__).sheets == 4);  // the last page of the PDF is blank, so that front and back alternate
        // The gripper stays at the bottom when the paper is turned, and changes to the other edge when it is tumbled.
        o = twoSided({0, 1}, Sides::Turn, 2, 1);
        CHECK(close(planned(o, document, __LINE__).placements[0].trimPt[1], (480 - 60) / 2.));
        o.sides = Sides::Tumble;
        CHECK(close(planned(o, document, __LINE__).placements[0].trimPt[1], (500 - 60) / 2.));
        o.gripperPt = 201;  // 2 * 201 + 60 + 40 for the marks > 500
        CHECK(contains(planRefused(o, document), "do not fit"));
        CHECK(contains(planRefused(twoSided({0, 1}, Sides::WorkAndTurn, 3, 2), document), "even number of columns"));
        CHECK(contains(planRefused(twoSided({0, 1}, Sides::WorkAndTumble, 2, 3), document), "even number of rows"));
    }

    test = "IM-31";  // fold, nest and read every booklet
    for (const auto way : {Sides::Turn, Sides::Tumble, Sides::WorkAndTurn, Sides::WorkAndTumble})
        for (int count = 1; count <= 33; ++count)
            for (const bool upsideDown : {false, true}) {
                auto o = twoSided(firstPages(count), way, 4, 4);
                o.order = ImpositionOptions::Order::Booklet;
                if (upsideDown) o.alternate = ImpositionOptions::Alternate::Rows;
                const auto p = planned(o, document, __LINE__);
                const int total = (count + 3) / 4 * 4;
                CHECK(int(p.placements.size()) == count && noted(p, "blank page") == (total != count));
                // From each page to the one behind it, and to the one on the other side of the fold.
                std::vector<int> back(total, -1), beside(total, -1);
                for (const auto& a : p.placements) {
                    if (const auto* b = behind(o, p, a)) back[a.page] = b->page;
                    for (const auto& b : p.placements)
                        if (&a != &b && a.sheet == b.sheet && a.row == b.row && a.column / 2 == b.column / 2) {
                            CHECK(a.rotation == b.rotation && close(std::min(a.trimPt[2], b.trimPt[2]), std::max(a.trimPt[0], b.trimPt[0])));
                            // Seen upright, the right page has the lower number on a front and the higher one on a back.
                            const bool aRight = (a.column > b.column) != (a.rotation == 180);
                            CHECK(aRight == ((a.page < b.page) == (std::min(a.page, b.page) % 2 == 0)));
                            beside[a.page] = b.page;
                        }
                }
                for (int page = 0; page < count; ++page) {
                    CHECK(back[page] == ((page ^ 1) < count ? page ^ 1 : -1));
                    CHECK(beside[page] == (total - 1 - page < count ? total - 1 - page : -1));
                }
            }
    {
        // The table of the specification.
        auto o = twoSided(firstPages(8), Sides::Turn, 2, 1);
        o.order = ImpositionOptions::Order::Booklet;
        const auto p = planned(o, document, __LINE__);
        std::vector<int> found;
        for (const auto& placed : p.placements) found.push_back(placed.page + 1);
        CHECK(p.sheets == 4 && found == (std::vector<int>{8, 1, 2, 7, 6, 3, 4, 5}));
    }

    test = "IM-32";  // the fold
    {
        auto o = twoSided(firstPages(8), Sides::Turn, 4, 1);
        o.order = ImpositionOptions::Order::Booklet;
        auto p = planned(o, document, __LINE__);
        CHECK(p.foldsPt.size() == 2 && close(p.foldsPt[0], (600 - 412) / 2. + 100) && close(p.foldsPt[1] - p.foldsPt[0], 212));
        const auto &left = p.placements[0], &right = p.placements[1], &next = p.placements[2];
        CHECK(close(left.trimPt[2], right.trimPt[0]) && close(left.clipPt[2], left.trimPt[2]) && close(right.clipPt[0], right.trimPt[0]));
        CHECK(close(right.clipPt[2] - right.trimPt[2], 5) && close(next.trimPt[0] - right.trimPt[2], 12) && !noted(p, "bleed"));
        for (const auto& mark : p.marks)
            for (const double fold : p.foldsPt) CHECK(mark.rectPt[0] > fold + 1 || mark.rectPt[2] < fold - 1);  // it is not cut
        CHECK(p.marks.size() == 2 * 4 + 2 * 2);
        auto mixed = sizes(4);
        mixed[2] = mixed[3] = sizes(1, 70, 60)[0];
        o = twoSided(firstPages(4), Sides::Turn, 2, 1);
        o.order = ImpositionOptions::Order::Booklet;
        p = planned(o, mixed, __LINE__);
        CHECK(close(p.placements[0].trimPt[2], p.foldsPt[0]) && close(p.placements[1].trimPt[0], p.foldsPt[0]) && noted(p, "at the fold"));
        CHECK(!noted(p, "columns"));  // there is no gutter
        const auto wrong = [&](const std::function<void(ImpositionOptions&)>& change) {
            auto bad = o;
            change(bad);
            return planRefused(bad, document);
        };
        CHECK(contains(wrong([](auto& b) { b.sides = Sides::One; }), "both sides"));
        CHECK(contains(wrong([](auto& b) { b.columns = 3; }), "even number of columns"));
        CHECK(contains(wrong([](auto& b) { b.sides = Sides::WorkAndTurn; }), "4, 8 or 12"));
        CHECK(contains(wrong([](auto& b) { b.rotation = 90; }), "cannot be rotated"));
        CHECK(contains(wrong([](auto& b) { b.alternate = ImpositionOptions::Alternate::Columns; }), "cannot be rotated"));
    }
}

/** The page's red corner (top-left), blue corner (bottom-right) and own tint are where the plan says. */
void checkPlaces(const std::string& output, const ImpositionPlan& p, const std::vector<int>& levels, int line) {
    for (const auto& placed : p.placements) {
        Page page(output, placed.sheet);
        const auto at = [&](double x, double y) {  // from the page's middle, turned clockwise
            x *= placed.scale;
            y *= placed.scale;
            for (int i = 0; i < placed.rotation / 90; ++i) x = std::exchange(y, x) * -1;
            return std::pair{(placed.trimPt[0] + placed.trimPt[2]) / 2 + x, (placed.trimPt[1] + placed.trimPt[3]) / 2 + y};
        };
        const auto red = at(-45, -25), blue = at(45, 25), tint = at(0, 0);
        if (page.ink("Brand Red", red.first, red.second) != 255) failed(line, "red corner of page " + std::to_string(placed.page + 1));
        if (page.ink("Brand Blue", blue.first, blue.second) != 255) failed(line, "blue corner of page " + std::to_string(placed.page + 1));
        if (std::abs(page.ink("Black", tint.first, tint.second) - levels[size_t(placed.page)]) > 2)
            failed(line, "tint of page " + std::to_string(placed.page + 1));
    }
}

void artwork() {
    const auto input = pages(5);
    std::vector<int> levels;
    for (int i = 0; i < 5; ++i) levels.push_back(ownLevel(i));
    test = "IM-10";
    for (const int rotation : {0, 90, 180, 270}) {
        auto o = sheet({4, 0, 1, 2, 3, 0});
        o.sheetHeightPt = 400;
        o.rotation = rotation;
        o.alternate = rotation == 90 ? ImpositionOptions::Alternate::Columns : ImpositionOptions::Alternate::Rows;
        if (const auto output = impose(input, o, __LINE__); !output.empty()) checkPlaces(output, planOf(input, o), levels, __LINE__);
    }
    test = "IM-11";  // scaled down and up
    for (const double cell : {70.0, 137.0}) {
        auto o = sheet({0, 1, 2, 3});
        o.cellWidthPt = cell;
        o.cellHeightPt = cell * .8;
        o.scaling = ImpositionOptions::Scaling::Fit;
        o.rotation = cell > 100 ? 90 : 0;
        o.sheetWidthPt = o.sheetHeightPt = 400;
        if (const auto output = impose(input, o, __LINE__); !output.empty()) checkPlaces(output, planOf(input, o), levels, __LINE__);
    }
    test = "IM-12";  // Rotate, UserUnit, a CropBox, no TrimBox
    for (const char* boxes : {"/MediaBox [0 0 200 200] /TrimBox [20 110 120 170] /Rotate 90", "/MediaBox [0 0 200 200] /TrimBox [20 110 120 170] /UserUnit 1.5",
                              "/MediaBox [-10 -20 200 200] /CropBox [20 110 120 170]", "/MediaBox [0 0 200 200] /CropBox [10 90 150 190] /TrimBox [20 110 120 170] /Rotate 270"}) {
        auto o = sheet({0, 1, 1, 0});
        o.sheetWidthPt = o.sheetHeightPt = 500;
        impose(pages(2, boxes), o, __LINE__);
    }
    test = "IM-13";  // the marks print in every ink of the pages, and in no other
    auto o = sheet({0, 1});
    if (const auto output = impose(input, o, __LINE__); !output.empty()) {
        Page page(output);
        const auto p = planOf(input, o);
        const auto& mark = p.marks.front().rectPt;
        for (const char* ink : {"Black", "Brand Red", "Brand Blue"}) CHECK(page.ink(ink, (mark[0] + mark[2]) / 2, (mark[1] + mark[3]) / 2) > 40);
        for (const char* ink : {"Magenta", "Yellow", "Cyan"}) CHECK(page.isEmpty(ink));  // only on the job sheet around the page
    }
    test = "IM-14";  // a page that is used often is stored once
    o = sheet({}, 2, 2);
    o.pages.assign(40, 0);
    if (const auto output = impose(input, o, __LINE__); !output.empty()) {
        const auto once = impose(input, sheet({0}), __LINE__);
        CHECK(fs::file_size(fs::u8path(output)) < fs::file_size(fs::u8path(once)) + 8000);
    }
}

/** Fronts, backs and booklets in the new PDF. */
void backs() {
    const auto input = pages(7);
    std::vector<int> levels;
    for (int i = 0; i < 7; ++i) levels.push_back(ownLevel(i));
    test = "IM-33";
    for (const auto way : {Sides::Turn, Sides::Tumble, Sides::WorkAndTurn, Sides::WorkAndTumble}) {
        auto o = twoSided(firstPages(7), way, 2, 2);
        o.rotation = way == Sides::Tumble ? 90 : 0;
        if (const auto output = impose(input, o, __LINE__); !output.empty()) checkPlaces(output, planOf(input, o), levels, __LINE__);
        o = twoSided(firstPages(7), way, 4, 2);
        o.order = ImpositionOptions::Order::Booklet;
        o.alternate = way == Sides::Turn ? ImpositionOptions::Alternate::Rows : ImpositionOptions::Alternate::None;
        if (const auto output = impose(input, o, __LINE__); !output.empty()) checkPlaces(output, planOf(input, o), levels, __LINE__);
    }
    test = "IM-34";  // a blank back is an empty page without marks
    auto o = twoSided({0}, Sides::Turn, 2, 1);
    if (const auto output = impose(input, o, __LINE__); !output.empty()) {
        Page back(output, 1);
        for (const char* ink : {"Black", "Brand Red", "Brand Blue"}) CHECK(back.isEmpty(ink));
    }
    test = "IM-35";  // the check names the side
    o = twoSided({0, 1, 2, 3}, Sides::Turn, 2, 1);
    const auto good = impose(input, o, __LINE__);
    REQUIRE(!good.empty());
    const auto swapped = edited(good, [](fz_context* ctx, pdf_document* doc, pdf_obj*) {
        pdf_obj* back = pdf_keep_obj(ctx, pdf_lookup_page_obj(ctx, doc, 1));
        pdf_delete_page(ctx, doc, 1);
        pdf_insert_page(ctx, doc, 0, back);
        pdf_drop_obj(ctx, back);
    });
    std::string error;
    CHECK(checkImposition(input, good, o, {}, {}, &error));
    CHECK(!checkImposition(input, swapped, o, {}, {}, &error) && !error.empty());
    const auto onBack = edited(good, [](fz_context* ctx, pdf_document* doc, pdf_obj*) {
        rewrite(ctx, doc, pdf_dict_get(ctx, pdf_lookup_page_obj(ctx, doc, 1), PDF_NAME(Contents)), [](std::string& t) {
            t.replace(t.find("/P4 Do"), 6, "/P2 Do");
        });
    });
    CHECK(!checkImposition(input, onBack, o, {}, {}, &error) && contains(error, "Page 4 on sheet 1, back, row 1, column 1"));
}

void kinds() {
    const std::string mixed = "/O gs /R cs .6 scn 30 120 50 30 re f 0 1 1 0 k 60 115 40 30 re f /M gs 1 0 0 0 k 50 130 50 25 re f /N gs\n";
    test = "IM-15";  // groups
    const std::string cmyk = "/Group << /S /Transparency /CS /DeviceCMYK >>", rgb = "/Group << /S /Transparency /CS /DeviceRGB /I true >>";
    const auto grouped = [&](const std::string& first, const std::string& second) {
        tt::MiniPdf file;
        file.page(mixed + kLabel, kSpaces, kTrim, first);
        file.page(mixed + kLabel + own(1), kSpaces, kTrim, second);
        return write(file.build());
    };
    auto plain = sheet({0, 1}, 2, 1);
    plain.cropMarks.on = false;
    for (const auto& group : {std::string(), cmyk}) impose(grouped(group, group), sheet({0, 1}, 2, 1), __LINE__);
    impose(grouped(rgb, rgb), plain, __LINE__);
    impose(grouped("", cmyk), sheet({0, 1}, 2, 1), __LINE__);  // usual: only pages with transparency have a group
    CHECK(contains(imposeRefused(grouped(rgb, rgb), sheet({0, 1}, 2, 1)), "crop marks"));
    CHECK(contains(imposeRefused(grouped(cmyk, rgb), plain), "Pages 1 and 2"));
    auto apart = plain;
    apart.columns = 1;  // each on its own sheet
    impose(grouped(cmyk, rgb), apart, __LINE__);

    test = "IM-16";  // real fixtures: images, gradients, soft masks, Type 3 fonts, DeviceN
    const std::string data = std::string(PDFFIX_TESTDATA_DIR) + "/ink_merge/";
    for (const char* name : {"artwork", "source_in_gradient", "source_in_image", "source_in_soft_mask", "source_in_type3", "mix_table",
                             "nchannel", "overlap_multiply", "overlap_opacity", "overlap_knockout"}) {
        std::vector<ImpositionPage> document;
        std::string error;
        REQUIRE(readImpositionPages(data + name + ".pdf", &document, &error));
        ImpositionOptions o = sheet({}, 2, 1);
        for (int i = 0; i < std::min(2, int(document.size())); ++i) o.pages.push_back(i);
        o.cellWidthPt = 150;
        o.cellHeightPt = 170;
        o.scaling = ImpositionOptions::Scaling::Fit;
        o.rotation = 90;
        o.sheetWidthPt = 500;
        if (impose(data + name + ".pdf", o, __LINE__).empty()) std::fprintf(stderr, "  %s\n", name);
    }

    test = "IM-17";  // two pages lend the same form different colours
    {
        tt::MiniPdf file;
        const int form = file.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200]", "/S cs 1 scn 30 120 80 40 re f");
        const auto lending = [&](const std::string& name, const std::string& values) {
            file.page("/X Do", "/ColorSpace << /S " + tt::sepCs(name, values) + " >> /XObject << /X " + std::to_string(form) + " 0 R >>", kTrim);
        };
        lending("Green", "1 0 1 0");
        lending("Orange", "0 .5 1 0");
        const auto input = write(file.build());
        const auto o = sheet({0, 1, 0}, 2, 1);
        if (const auto output = impose(input, o, __LINE__); !output.empty()) {
            const auto p = planOf(input, o);
            Page page(output);
            const auto level = [&](const char* ink, int i) { return page.ink(ink, p.placements[size_t(i)].trimPt[0] + 40, p.placements[size_t(i)].trimPt[1] + 30); };
            CHECK(level("Green", 0) == 255 && level("Green", 1) == 0 && level("Orange", 0) == 0 && level("Orange", 1) == 255);
        }
    }

    test = "IM-18";  // refusals name the page
    {
        tt::MiniPdf file;
        const int pattern = file.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 5 5] /XStep 5 /YStep 5 /Resources << >>",
                                        "1 0 0 0 k 0 0 3 3 re f");
        const int look = file.stream("/Type /XObject /Subtype /Form /BBox [0 0 10 10]", "0 1 0 0 k 0 0 10 10 re f");
        const auto stamp = [&](int flags) {
            return "/Annots [<< /Type /Annot /Subtype /Stamp /F " + std::to_string(flags) + " /Rect [50 120 60 130] /AP << /N " + std::to_string(look) + " 0 R >> >>]";
        };
        file.page(kLabel, kSpaces, kTrim);
        file.page(kLabel + "/Pattern cs /P scn 40 120 30 20 re f", kSpaces + " /Pattern << /P " + std::to_string(pattern) + " 0 R >>", kTrim);
        file.page(kLabel, kSpaces, kTrim, stamp(4));
        file.page(kLabel, kSpaces, kTrim, stamp(0));  // does not print
        file.page(kLabel + " /Missing Do", kSpaces, kTrim);
        file.page("", "", kTrim);  // an empty page is a page
        const auto input = write(file.build());
        CHECK(contains(imposeRefused(input, sheet({0, 1})), "Page 2 contains a repeating pattern"));
        CHECK(contains(imposeRefused(input, sheet({0, 2})), "Page 3 has an annotation"));
        CHECK(contains(imposeRefused(input, sheet({0, 4})), "damaged"));
        impose(input, sheet({0, 3, 5}), __LINE__);
        impose(input, sheet({5}), __LINE__);
    }

    test = "IM-19";  // layers
    {
        tt::MiniPdf file;
        const int on = file.add("<< /Type /OCG /Name (On) >>"), hidden = file.add("<< /Type /OCG /Name (Hidden) >>");
        const auto ref = [](int n) { return std::to_string(n) + " 0 R "; };
        file.page("/OC /A BDC 1 0 0 0 k 30 120 20 20 re f EMC /OC /B BDC 0 1 0 0 k 60 120 20 20 re f EMC",
                  "/Properties << /A " + ref(on) + "/B " + ref(hidden) + ">>", kTrim);
        file.rootExtra = "/OCProperties << /OCGs [" + ref(on) + ref(hidden) + "] /D << /ON [" + ref(on) + "] /OFF [" + ref(hidden) + "] >> >>";
        if (const auto output = impose(write(file.build()), sheet({0, 0}), __LINE__); !output.empty()) {
            Page page(output);
            CHECK(page.isEmpty("Magenta") && !page.isEmpty("Cyan"));
        }
    }
}

void safety() {
    test = "IM-20";
    const auto input = pages(3);
    const auto before = read(input);
    const auto o = sheet({0, 1, 2});
    std::string error;
    PdfPublishResult result;
    const auto ops = pexport::makeWinFileOps();
    pexport::FileStat stamp;
    REQUIRE(ops->stat(input, &stamp).ok);
    CHECK(!writeImposition(input, input, o, nullptr, {}, {}, &result, &error) && read(input) == before);
    const auto taken = write("mine");
    CHECK(!writeImposition(input, taken, o, nullptr, {}, {}, &result, &error));
    CHECK(result.status == PdfPublishStatus::DestinationCollision && read(taken) == "mine");
    auto other = stamp;
    ++other.mtime100ns;
    const auto output = newPath();
    CHECK(!writeImposition(input, output, o, &other, {}, {}, &result, &error) && result.status == PdfPublishStatus::SourceChanged);
    CHECK(!writeImposition(input, output, sheet({7}), nullptr, {}, {}, &result, &error) && result.status == PdfPublishStatus::InvalidInput);
    CHECK(!writeImposition(newPath(), output, o, nullptr, {}, {}, &result, &error) && !error.empty());
    const auto files = [] { return std::distance(fs::directory_iterator(folder().path), fs::directory_iterator()); };
    const auto count = files();
    for (const double at : {-1.0, 0.0, 0.1, 0.5, 0.9}) {
        CancellationSource cancel;
        if (at < 0) cancel.requestCancel();
        CHECK(!writeImposition(input, output, o, &stamp, cancel.token(), [&](double done) { if (done >= at) cancel.requestCancel(); }, &result, &error));
        CHECK(result.status == PdfPublishStatus::CancelledBeforePublish && !result.committed);
        CHECK(!fs::exists(fs::u8path(output)) && files() == count);
    }
    double last = 0;
    bool rising = true;
    CHECK(writeImposition(input, output, o, &stamp, {}, [&](double done) { rising &= done >= last - 1e-9 && done <= 1; last = done; }, &result, &error));
    CHECK(rising && close(last, 1) && files() == count + 1 && read(input) == before);
}

void damaged() {
    test = "mutations";
    const auto input = pages(4);
    const auto o = sheet({0, 1, 2, 3, 0});
    const auto good = impose(input, o, __LINE__);
    REQUIRE(!good.empty());
    const auto problem = [&](const std::string& output) {
        std::string error;
        return checkImposition(input, output, o, {}, {}, &error) ? std::string() : error.empty() ? "?" : error;
    };
    CHECK(problem(good).empty());
    const auto drawn = [&](const std::function<void(std::string&)>& change) {
        return problem(edited(good, [&](fz_context* ctx, pdf_document* doc, pdf_obj* page) { rewrite(ctx, doc, pdf_dict_get(ctx, page, PDF_NAME(Contents)), change); }));
    };
    const auto inForm = [&](const std::string& form, const std::function<void(std::string&)>& change) {
        return problem(edited(good, [&](fz_context* ctx, pdf_document* doc, pdf_obj* page) {
            rewrite(ctx, doc, pdf_dict_gets(ctx, pdf_dict_getp(ctx, page, "Resources/XObject"), form.c_str()), change);
        }));
    };
    const auto swapText = [](std::string& text, const std::string& from, const std::string& to) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    };
    CHECK(contains(drawn([&](std::string& t) { swapText(t, "/P2 Do", "/P1 Do"); }), "Page 2 on sheet 1, row 1, column 2"));  // a wrong page
    CHECK(contains(drawn([&](std::string& t) { t = t.substr(t.find("Do\nQ\n") + 5); }), "Page 1"));                          // a missing page
    CHECK(contains(drawn([&](std::string& t) { swapText(t, "/P1 Do", "1 0 0 1 1 0 cm /P1 Do"); }), "Page 1"));                // moved
    CHECK(contains(drawn([&](std::string& t) { t = "0 0 0 1 k 5 5 9 9 re f\n" + t; }), "wrong place"));                       // something more
    CHECK(contains(drawn([&](std::string& t) { t += "0 0 0 1 k 5 5 9 9 re f\n"; }), "crop marks"));
    CHECK(contains(drawn([&](std::string& t) { t.resize(t.rfind("q /MarkOverprint")); }), "crop marks"));                      // a mark less
    // The artwork itself.
    CHECK(contains(inForm("P1", [&](std::string& t) { t += "0 0 0 1 k 90 150 3 3 re f\n"; }), "Page 1 on sheet"));
    CHECK(contains(inForm("P3", [&](std::string& t) { t += "0 1 0 0 k 90 150 3 3 re f\n"; }), "Magenta"));
    CHECK(contains(inForm("P4", [&](std::string& t) { t += "0 0 0 1 k 15 108 3 60 re f\n"; }), "Page 4"));  // only in the bleed
    CHECK(contains(inForm("P1", [&](std::string& t) { t += "0 0 0 .2 K .15 w 60 145.3 m 100 145.3 l S\n"; }), "Page 1 on sheet"));  // a faint thin line
    CHECK(contains(problem(edited(good, [&](fz_context* ctx, pdf_document* doc, pdf_obj*) { pdf_delete_page(ctx, doc, 1); })), "number of sheets"));
    // Another spot ink in the marks of one sheet.
    CHECK(!problem(edited(good, [&](fz_context* ctx, pdf_document*, pdf_obj* page) {
        pdf_obj* spaces = pdf_dict_getp(ctx, page, "Resources/ColorSpace");
        pdf_dict_put(ctx, spaces, pdf_dict_get_key(ctx, spaces, 0), pdf_dict_get_val(ctx, spaces, 1));
    })).empty());
}

/** The default: marks begin where the bleed ends. Wherever the pixels fall, that is not a mistake. */
void touching() {
    test = "IM-23";
    tt::MiniPdf file;
    file.page(".3 .9 .2 .1 k -20 -20 400 400 re f", "", "/MediaBox [0 0 200 200] /TrimBox [20 110 120 170]");
    const auto input = write(file.build());
    ImpositionOptions o;
    o.pages = {0, 0};
    o.bleedPt = o.cropMarks.offsetPt;
    for (int i = 0; i < 16; ++i) {
        o.sheetWidthPt = 300 + .37 * i;
        o.sheetHeightPt = 200 + .53 * i;
        impose(input, o, __LINE__);
    }
}

/** Pages full of small letters and thin lines: rounding to parts of a pixel is not a mistake. */
void busy() {
    test = "IM-24";
    tt::MiniPdf file;
    unsigned seed = 12345;
    const auto random = [&](double from, double to) {
        seed = seed * 1103515245u + 12345u;
        return from + (to - from) * ((seed >> 8) & 0xffff) / 65535.0;
    };
    const auto point = [&](double x, double y) { return std::to_string(x) + " " + std::to_string(y) + " "; };
    for (int page = 0; page < 4; ++page) {
        std::string text = "0 0 0 1 k 0 0 0 1 K\n";
        for (int i = 0; i < 9000; ++i) {  // like small letters and drawings that were converted to paths
            const double x = random(10, 400), y = random(10, 580);
            text += std::to_string(random(.03, .4)) + " w " + point(x, y) + "m " + point(x + random(-3, 3), y + random(-3, 3)) +
                    point(x + random(-3, 3), y + random(-3, 3)) + point(x + random(-3, 3), y + random(-3, 3)) + (i % 2 ? "c S\n" : "c f\n");
        }
        file.page(text, "", "/MediaBox [0 0 419.53 595.28]");
    }
    ImpositionOptions o;
    o.pages = {0, 1, 2, 3};
    o.sheetWidthPt = 907.09;
    o.sheetHeightPt = 680.3;
    impose(write(file.build()), o, __LINE__);
}

/** A usual job: 32 pages of A5 with text, 4 on a sheet. Measured, and still correct. */
void speed() {
    test = "IM-21";
    std::string text = "/B cs 1 scn 0 560 420 35 re f 0 0 0 1 k BT /F 7 Tf 30 540 Td 9 TL\n";
    for (int i = 0; i < 55; ++i) text += "(Small letters in many lines, as in the text of a book, number " + std::to_string(i) + ") Tj T*\n";
    tt::MiniPdf file;
    for (int i = 0; i < 32; ++i) file.page(text + "ET " + own(i % 7), kSpaces, "/MediaBox [0 0 419.53 595.28]");
    const auto input = write(file.build());
    ImpositionOptions o;
    for (int i = 0; i < 32; ++i) o.pages.push_back(i);
    o.rows = 2;
    o.sheetWidthPt = 907.09;
    o.sheetHeightPt = 1275.59;
    o.bleedPt = 0;
    const auto start = std::chrono::steady_clock::now();
    impose(input, o, __LINE__);
    std::printf("32 pages of A5 on 8 sheets of SRA3: %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

const std::map<std::string, void (*)()> kParts = {{"lists", lists},   {"planning", planning}, {"sides", sides}, {"artwork", artwork}, {"backs", backs}, {"kinds", kinds},
                                                  {"safety", safety}, {"damaged", damaged},   {"speed", speed}, {"touching", touching}, {"busy", busy}};
}  // namespace

int main(int argc, char** argv) {
#ifdef IMPOSITION_MUTANT
    (void)argc;
    (void)argv;
    IMPOSITION_PART();
    const int noticed = failuresOf[IMPOSITION_MUTANT];
    std::printf("%s noticed the mistake %d time(s)\n", IMPOSITION_MUTANT, noticed);
    return noticed > 0 ? 0 : 1;
#else
    if (argc > 1) {
        const auto part = kParts.find(argv[1]);
        REQUIRE(part != kParts.end());
        part->second();
    } else {
        for (const auto& part : kParts) part.second();
    }
    std::printf(failures ? "%d checks failed\n" : "All imposition checks passed\n", failures);
    return failures ? 1 : 0;
#endif
}
