#include "LayoutMarks.h"

#include "MupdfContext.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <optional>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#endif

namespace pdffix {
namespace {

constexpr double kPtPerMm = 72 / 25.4;

std::string mm(double points) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", std::ceil(points / kPtPerMm * 100 - 1e-6) / 100);  // enough room, never less
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out + " mm";
}

void extend(double box[4], double x, double y, bool first) {
    box[0] = first ? x : std::min(box[0], x);
    box[1] = first ? y : std::min(box[1], y);
    box[2] = first ? x : std::max(box[2], x);
    box[3] = first ? y : std::max(box[3], y);
}

/** Text as outlines; capital letters are 1 high, the baseline is y = 0 and y goes down. */
struct Outline {
    LayoutPath path;
    double box[4] = {0, 0, 0, 0};
    std::string missing;  // the first letter that the font does not have
    bool failed = false;
};

#if PDFFIX_HAVE_MUPDF
Outline makeOutline(const std::string& text) {
    Outline out;
    fz_context* ctx = newMupdfContext(1 << 20);
    if (!ctx) {
        out.failed = true;
        return out;
    }
    fz_font* font = nullptr;
    fz_path* glyph = nullptr;
    fz_var(font);
    fz_var(glyph);
    fz_try(ctx) {
        font = fz_new_base14_font(ctx, "Helvetica");
        const fz_rect capital = fz_bound_glyph(ctx, font, fz_encode_character(ctx, font, 'H'), fz_identity);
        const float size = 1 / (capital.y1 - std::max(0.f, capital.y0));
        float x = 0;
        for (const char* at = text.c_str(); *at;) {
            int rune = 0;
            const int length = fz_chartorune(&rune, at);
            const int gid = rune == 0xFFFD ? 0 : fz_encode_character(ctx, font, rune);
            if (gid <= 0) {
                out.missing.assign(at, static_cast<size_t>(length));
                break;
            }
            at += length;
            glyph = fz_outline_glyph(ctx, font, gid, fz_make_matrix(size, 0, 0, -size, x, 0));
            if (glyph) {
                fz_path_walker walker = {};
                walker.moveto = [](fz_context*, void* to, float px, float py) {
                    auto& path = static_cast<Outline*>(to)->path;
                    path.steps += 'm';
                    path.xy.insert(path.xy.end(), {px, py});
                };
                walker.lineto = [](fz_context*, void* to, float px, float py) {
                    auto& path = static_cast<Outline*>(to)->path;
                    path.steps += 'l';
                    path.xy.insert(path.xy.end(), {px, py});
                };
                walker.curveto = [](fz_context*, void* to, float ax, float ay, float bx, float by, float cx, float cy) {
                    auto& path = static_cast<Outline*>(to)->path;
                    path.steps += 'c';
                    path.xy.insert(path.xy.end(), {ax, ay, bx, by, cx, cy});
                };
                walker.closepath = [](fz_context*, void* to) { static_cast<Outline*>(to)->path.steps += 'h'; };
                fz_walk_path(ctx, glyph, &walker, &out);
                fz_drop_path(ctx, glyph);
                glyph = nullptr;
            }
            x += fz_advance_glyph(ctx, font, gid, 0) * size;
        }
    }
    fz_always(ctx) {
        fz_drop_path(ctx, glyph);
        fz_drop_font(ctx, font);
    }
    fz_catch(ctx) out.failed = true;
    fz_drop_context(ctx);
    // A curve never leaves the box around its control points.
    for (size_t i = 0; i + 1 < out.path.xy.size(); i += 2) extend(out.box, out.path.xy[i], out.path.xy[i + 1], i == 0);
    return out;
}
#else
Outline makeOutline(const std::string&) {
    Outline out;
    out.failed = true;
    return out;
}
#endif

/** The preview plans on every change, always with the same few texts. */
Outline outlineOf(const std::string& text) {
    static std::mutex mutex;
    static std::map<std::string, Outline> known;
    std::lock_guard<std::mutex> lock(mutex);
    if (const auto it = known.find(text); it != known.end()) return it->second;
    if (known.size() > 200) known.clear();
    return known.emplace(text, makeOutline(text)).first->second;
}

void step(LayoutPath* path, char what, std::initializer_list<double> xy = {}) {
    path->steps += what;
    path->xy.insert(path->xy.end(), xy);
}

LayoutPath registerPath(double x, double y, double size) {
    LayoutPath path;
    const double half = size / 2, r = size * 0.3, k = r * 0.5522847498;
    step(&path, 'm', {x - half, y});
    step(&path, 'l', {x + half, y});
    step(&path, 'm', {x, y - half});
    step(&path, 'l', {x, y + half});
    step(&path, 'm', {x + r, y});
    step(&path, 'c', {x + r, y + k, x + k, y + r, x, y + r});
    step(&path, 'c', {x - k, y + r, x - r, y + k, x - r, y});
    step(&path, 'c', {x - r, y - k, x - k, y - r, x, y - r});
    step(&path, 'c', {x + k, y - r, x + r, y - k, x + r, y});
    step(&path, 'h');
    return path;
}

/** Something in the column of names, patches and text, with its size across and around. */
struct Item {
    LayoutMark mark;  // its path starts at 0, 0 with the size below
    double width = 0, length = 0;
    int group = -1;  // the ink that it belongs to
};

Item textItem(const Outline& outline, double letterHeight) {
    // Turned clockwise: the text reads down the page, along the web.
    Item item;
    item.width = (outline.box[3] - outline.box[1]) * letterHeight;
    item.length = (outline.box[2] - outline.box[0]) * letterHeight;
    item.mark.path.steps = outline.path.steps;
    for (size_t i = 0; i + 1 < outline.path.xy.size(); i += 2) {
        item.mark.path.xy.push_back((outline.box[3] - outline.path.xy[i + 1]) * letterHeight);
        item.mark.path.xy.push_back((outline.path.xy[i] - outline.box[0]) * letterHeight);
    }
    return item;
}

}  // namespace

void appendPdfNumber(std::string* text, double value) {
    char digits[40];
    const auto end = std::to_chars(digits, digits + sizeof(digits), std::abs(value) < 5e-8 ? 0.0 : value,
                                   std::chars_format::fixed, 7).ptr;
    text->append(digits, end);
    text->push_back(' ');
}

std::string layoutInkTitle(const LayoutInk& ink) {
    static const char* const process[4] = {"Cyan", "Magenta", "Yellow", "Black"};
    return ink.kind == kInkSpot ? ink.name : process[ink.kind];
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

bool planLayoutMarks(const LayoutMarkOptions& o, double pageWidth, double pageHeight, double margin, double bleed,
                     std::vector<LayoutMark>* marks, std::vector<std::string>* notes, std::string* error) {
    const auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    marks->clear();
    if (!o.any()) return true;
    if (o.inks.empty()) return fail("Choose at least one ink for the marks.");
    const auto within = [](double value, double low, double high) {
        return std::isfinite(value) && value >= low * kPtPerMm - 1e-6 && value <= high * kPtPerMm + 1e-6;
    };
    if (o.registerMarks && (!within(o.registerSizePt, 2, 20) || !within(o.registerLinePt, 0.02, 1) ||
                            o.registerMarksPerSide < 1 || o.registerMarksPerSide > 2))
        return fail("A register mark must be 2 to 20 mm large, with a line of 0.02 to 1 mm.");
    if ((o.inkNames || !o.text.empty()) && !within(o.letterHeightPt, 0.5, 10)) return fail("The letters must be 0.5 to 10 mm high.");
    if (o.patches) {
        if (!within(o.patchSizePt, 1, 20)) return fail("A patch must be 1 to 20 mm large.");
        if (o.tintsPercent.empty() || o.tintsPercent.size() > 10 ||
            std::any_of(o.tintsPercent.begin(), o.tintsPercent.end(), [](int t) { return t < 1 || t > 100; }))
            return fail("Type 1 to 10 tints from 1 to 100%.");
    }

    // The column, in the order of the plates.
    std::vector<Item> column;
    for (int i = 0; i < static_cast<int>(o.inks.size()); ++i) {
        const auto& ink = o.inks[static_cast<size_t>(i)];
        if (o.inkNames) {
            const std::string title = layoutInkTitle(ink), number = "Ink " + std::to_string(i + 1);
            auto outline = outlineOf(title);
            if (!outline.failed && (!outline.missing.empty() || outline.path.steps.empty())) {
                if (notes) notes->push_back("The name of ink " + std::to_string(i + 1) + " (" + title +
                                            ") cannot be drawn. It is marked as \"" + number + "\".");
                outline = outlineOf(number);
            }
            if (outline.failed) return fail("The ink names could not be drawn.");
            auto item = textItem(outline, o.letterHeightPt);
            item.group = i;
            item.mark.kind = LayoutMark::Kind::InkName;
            item.mark.inks = {i};
            column.push_back(std::move(item));
        }
        for (size_t t = 0; o.patches && t < o.tintsPercent.size(); ++t) {
            Item item;
            const double s = o.patchSizePt;
            item.width = item.length = s;
            item.group = i;
            item.mark.kind = LayoutMark::Kind::Patch;
            item.mark.inks = {i};
            item.mark.tintPercent = o.tintsPercent[t];
            step(&item.mark.path, 'm', {0, 0});
            step(&item.mark.path, 'l', {s, 0});
            step(&item.mark.path, 'l', {s, s});
            step(&item.mark.path, 'l', {0, s});
            step(&item.mark.path, 'h');
            column.push_back(std::move(item));
        }
    }
    if (!o.text.empty()) {
        if (o.textInk < 0 || o.textInk >= static_cast<int>(o.inks.size())) return fail("Choose the ink of the text line.");
        const auto outline = outlineOf(o.text);
        if (outline.failed) return fail("The text line could not be drawn.");
        if (!outline.missing.empty()) return fail("The text contains a letter that cannot be drawn: \"" + outline.missing + "\".");
        if (outline.path.steps.empty()) return fail("The text line contains no letters.");
        auto item = textItem(outline, o.letterHeightPt);
        item.mark.kind = LayoutMark::Kind::Text;
        item.mark.inks = {o.textInk};
        column.push_back(std::move(item));
    }

    double widest = o.registerMarks ? o.registerSizePt : 0;
    for (const auto& item : column) widest = std::max(widest, item.width);
    const double needed = bleed + 2 * kLayoutMarkClearPt + widest;
    if (margin < needed - 0.005) return fail("The marks need a side margin of at least " + mm(needed) + ".");
    // In the middle between the page edge and the bleed.
    const double middle[2] = {pageWidth - (margin - bleed) / 2, (margin - bleed) / 2};  // right, then left

    std::vector<double> registers;
    if (o.registerMarks) {
        if (o.registerMarksPerSide == 1) registers = {pageHeight / 2};
        else registers = {pageHeight / 4, pageHeight * 3 / 4};
        const double room = o.registerSizePt + 2 * kLayoutMarkClearPt;
        if (pageHeight < room * o.registerMarksPerSide) return fail("The repeat is too short for the register marks.");
    }
    for (const double x : middle) {
        for (const double y : registers) {
            LayoutMark mark;
            mark.path = registerPath(x, y, o.registerSizePt);
            mark.linePt = o.registerLinePt;
            const double half = o.registerSizePt / 2;
            const double rect[4] = {x - half, y - half, x + half, y + half};
            std::copy(rect, rect + 4, mark.rectPt);
            for (int i = 0; i < static_cast<int>(o.inks.size()); ++i) mark.inks.push_back(i);
            marks->push_back(std::move(mark));
        }
    }

    // The name and the patches of an ink stay together, unless the margins are too short for that.
    const auto place = [&](bool together, bool draw) {
        size_t next = 0;
        for (const double x : middle) {
            double y = kLayoutMarkClearPt;
            for (size_t part = 0; part <= registers.size(); ++part) {
                const bool last = part == registers.size();
                const double end = last ? pageHeight - kLayoutMarkClearPt
                                        : registers[part] - o.registerSizePt / 2 - kLayoutMarkClearPt;
                while (next < column.size()) {
                    size_t after = next + 1;
                    double length = column[next].length;
                    for (; together && after < column.size() && column[after].group == column[next].group; ++after)
                        length += kLayoutMarkClearPt + column[after].length;
                    if (y + length > end + 1e-6) break;
                    for (; next < after; ++next) {
                        const auto& item = column[next];
                        const double left = x - item.width / 2;
                        if (draw) {
                            auto mark = item.mark;
                            for (size_t i = 0; i + 1 < mark.path.xy.size(); i += 2) {
                                mark.path.xy[i] += left;
                                mark.path.xy[i + 1] += y;
                            }
                            const double rect[4] = {left, y, left + item.width, y + item.length};
                            std::copy(rect, rect + 4, mark.rectPt);
                            marks->push_back(std::move(mark));
                        }
                        y += item.length + kLayoutMarkClearPt;
                    }
                }
                if (!last) y = registers[part] + o.registerSizePt / 2 + kLayoutMarkClearPt;
            }
        }
        return next;
    };
    const bool together = place(true, false) == column.size();
    const size_t placed = together ? column.size() : place(false, false);
    if (placed < column.size()) {
        double missing = 0;
        for (size_t i = placed; i < column.size(); ++i) missing += column[i].length + kLayoutMarkClearPt;
        marks->clear();
        return fail("The marks do not fit into the side margins. About " + mm(missing) + " more length is needed.");
    }
    place(together, true);
    return true;
}

std::string layoutMarksDrawing(const std::vector<LayoutMark>& marks, const std::vector<LayoutInk>& inks, double pageHeight) {
    std::string out;
    for (const auto& mark : marks) {
        std::string path;
        size_t at = 0;
        for (const char what : mark.path.steps) {
            for (int points = what == 'c' ? 3 : what == 'h' ? 0 : 1; points > 0; --points, at += 2) {
                appendPdfNumber(&path, mark.path.xy[at]);
                appendPdfNumber(&path, pageHeight - mark.path.xy[at + 1]);
            }
            path += what;
            path += '\n';
        }
        const bool line = mark.linePt > 0;
        path += line ? "S\n" : "f\n";
        out += "q /MarkOverprint gs\n";
        if (line) {
            appendPdfNumber(&out, mark.linePt);
            out += "w\n";
        }
        const double tint = mark.tintPercent / 100.0;
        double process[4] = {0, 0, 0, 0};
        bool anyProcess = false;
        for (const int i : mark.inks) {
            const auto& ink = inks[static_cast<size_t>(i)];
            if (ink.kind == kInkSpot) continue;
            process[ink.kind] = tint;
            anyProcess = true;
        }
        if (anyProcess) {
            for (const double v : process) appendPdfNumber(&out, v);
            out += (line ? "K\n" : "k\n") + path;
        }
        for (const int i : mark.inks) {
            if (inks[static_cast<size_t>(i)].kind != kInkSpot) continue;
            out += "/MarkInk" + std::to_string(i) + (line ? " CS " : " cs ");
            appendPdfNumber(&out, tint);
            out += (line ? "SCN\n" : "scn\n") + path;
        }
        out += "Q\n";
    }
    return out;
}

}  // namespace pdffix
