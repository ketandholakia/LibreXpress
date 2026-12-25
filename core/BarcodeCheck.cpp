#include "BarcodeCheck.h"

#include "LayoutMarks.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <future>
#include <optional>
#include <stdexcept>

#ifdef PDFFIX_HAVE_ZXING
#include <ReadBarcode.h>
#endif

namespace pdffix {
namespace {

using Kind = FoundBarcode::Kind;
constexpr double kMmPerPt = 25.4 / 72;
constexpr double kNominalModuleMm = 0.330;

bool allDigits(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// The seven modules of a digit in number set A. Set C is its opposite, and set B is C backwards.
constexpr const char* kSetA[] = {"0001101", "0011001", "0010011", "0111101", "0100011",
                                 "0110001", "0101111", "0111011", "0110111", "0001011"};
// Which of the first six digits use set B, for the first digit of EAN-13.
constexpr const char* kEan13Sets[] = {"AAAAAA", "AABABB", "AABBAB", "AABBBA", "ABAABB",
                                      "ABBAAB", "ABBBAA", "ABABAB", "ABABBA", "ABBABA"};
// The same for UPC-E, for its check digit. A first digit of 1 exchanges A and B.
constexpr const char* kUpcESets[] = {"BBBAAA", "BBABAA", "BBAABA", "BBAAAB", "BABBAA",
                                     "BAABBA", "BAAABB", "BABABA", "BABAAB", "BAABAB"};

std::string digitBars(char digit, char set) {
    std::string bars = kSetA[digit - '0'];
    if (set != 'A') for (char& c : bars) c = c == '1' ? '0' : '1';
    if (set == 'B') std::reverse(bars.begin(), bars.end());
    return bars;
}

/** The number sets of the drawn digits, and the digits themselves; "" if the text is no such number. */
struct DrawnDigits {
    std::string digits, sets;
    size_t firstHalf = 0;  // digits before the middle bars
};
DrawnDigits drawnDigits(Kind kind, std::string text) {
    if (!allDigits(text)) return {};
    if (kind == Kind::UpcA && text.size() == 12) text.insert(text.begin(), '0');
    if ((kind == Kind::Ean13 || kind == Kind::UpcA) && text.size() == 13)
        return {text.substr(1), kEan13Sets[text[0] - '0'] + std::string("CCCCCC"), 6};
    if (kind == Kind::Ean8 && text.size() == 8) return {text, "AAAACCCC", 4};
    if (kind == Kind::UpcE && text.size() == 8 && text[0] <= '1') {
        std::string sets = kUpcESets[text[7] - '0'];
        if (text[0] == '1') for (char& c : sets) c = c == 'A' ? 'B' : 'A';
        return {text.substr(1, 6), sets, 6};
    }
    return {};
}

/** Where the bars begin and end, in modules. With `adjusted`, digits 1, 2, 7 and 8 have the 1/13 module of the standard. */
std::vector<double> barEdges(Kind kind, const std::string& text, bool adjusted) {
    const std::string bars = barcodePattern(kind, text);
    if (bars.empty()) return {};
    std::vector<double> edges;
    char before = '0';
    for (size_t i = 0; i <= bars.size(); ++i) {
        const char now = i < bars.size() ? bars[i] : '0';
        if (now != before) edges.push_back(static_cast<double>(i));
        before = now;
    }
    if (!adjusted) return edges;
    const auto drawn = drawnDigits(kind, text);
    for (size_t i = 0; i < drawn.digits.size(); ++i) {
        const char digit = drawn.digits[i];
        if (digit != '1' && digit != '2' && digit != '7' && digit != '8') continue;
        const double begin = 3 + 7.0 * i + (i >= drawn.firstHalf ? 5 : 0);
        // The first of the four elements is a space in sets A and B, and a bar in set C.
        const bool thinBars = (digit <= '2') == (drawn.sets[i] == 'A');
        const double change = (drawn.sets[i] == 'C') == thinBars ? -1.0 / 13 : 1.0 / 13;
        int inside = 0;
        for (double& edge : edges)
            if (edge > begin + 0.5 && edge < begin + 6.5 && ++inside != 2) edge += change;
    }
    return edges;
}

/** The 14 digits that all EAN and UPC numbers can be written as; "" for anything else. */
std::string gtin(std::string text) {
    text.erase(std::remove_if(text.begin(), text.end(), [](char c) { return c == ' ' || c == '-'; }), text.end());
    if (!allDigits(text) || text.size() > 14) return {};
    return std::string(14 - text.size(), '0') + text;
}
std::string upcEInFull(const std::string& e) {
    const std::string d = e.substr(1, 6);
    std::string middle;
    if (d[5] <= '2') middle = d.substr(0, 2) + d[5] + "0000" + d.substr(2, 3);
    else if (d[5] == '3') middle = d.substr(0, 3) + "00000" + d.substr(3, 2);
    else if (d[5] == '4') middle = d.substr(0, 4) + "00000" + d[4];
    else middle = d.substr(0, 5) + "0000" + d[5];
    return e[0] + middle + e[7];
}

std::string fixed(double value, int decimals) {
    char out[40];
    std::snprintf(out, sizeof(out), "%.*f", decimals, value);
    return out;
}

std::string withoutBrackets(std::string text) {
    text.erase(std::remove_if(text.begin(), text.end(), [](char c) { return c == '(' || c == ')'; }), text.end());
    return text;
}

}  // namespace

const char* barcodeKindName(Kind kind) {
    constexpr const char* names[] = {"EAN-13", "EAN-8", "UPC-A", "UPC-E", "Code 128", "Code 39", "ITF", "QR Code", "Data Matrix"};
    return names[static_cast<int>(kind)];
}

std::string barcodePattern(Kind kind, const std::string& text) {
    const auto drawn = drawnDigits(kind, text);
    if (drawn.digits.empty()) return {};
    std::string bars = "101";
    for (size_t i = 0; i < drawn.digits.size(); ++i) {
        if (i == drawn.firstHalf) bars += "01010";
        bars += digitBars(drawn.digits[i], drawn.sets[i]);
    }
    return bars + (kind == Kind::UpcE ? "010101" : "101");
}

std::vector<BarcodeFinding> judgeBarcode(const FoundBarcode& code, const BarcodeRules& rules) {
    std::vector<BarcodeFinding> errors, warnings;
    const auto error = [&](std::string text) { errors.push_back({BarcodeFinding::Level::Error, std::move(text)}); };
    const auto warning = [&](std::string text) { warnings.push_back({BarcodeFinding::Level::Warning, std::move(text)}); };

    if (!code.checkDigitRight) error("The check digit is wrong.");
    if (code.isEanOrUpc() && !rules.expected.empty()) {
        const std::string expected = gtin(rules.expected);
        const bool same = !expected.empty() &&
                          (gtin(code.text) == expected || (code.kind == Kind::UpcE && gtin(upcEInFull(code.text)) == expected));
        if (!same) error("The number is not the expected one (" + rules.expected + ").");
    } else if (!code.isTwoDimensional() && !rules.expected.empty()) {
        // GS1-128 bars hold no brackets; only the reader adds them around application identifiers.
        const bool same = code.gs1 ? withoutBrackets(code.text) == withoutBrackets(rules.expected)
                                   : code.text == rules.expected;
        // No error: a label can have another code beside the one with the number.
        if (!same) warning("The text is not the expected number (" + rules.expected + ").");
    }
    const bool seenInRed = code.seen == FoundBarcode::Seen::Scanner;
    const std::string found = seenInRed ? "" : code.seen == FoundBarcode::Seen::AllInks ? "by treating every ink as dark." : "on the " + code.plate + " plate.";
    // The measured contrast decides, not the picture: a reader can fail for other reasons than the colour.
    if (code.contrast < rules.leastContrast)
        error(seenInRed ? "The contrast in red light is too low: about " + fixed(code.contrast * 100, 0) + "%."
                        : "A scanner with red light would probably not see this code. It was found only " + found);
    else if (code.contrast < rules.goodContrast)
        warning("The contrast in red light is low: about " + fixed(code.contrast * 100, 0) + "%.");
    if (!seenInRed && code.contrast >= rules.leastContrast)
        warning("The code is hard to read. It is dark enough in red light, but it was read only " + found);
    if (code.inverted) {
        if (code.isEanOrUpc()) error("The bars are lighter than the background.");
        else warning("The code is lighter than the background. Some scanners cannot read that.");
    }
    if (code.widenedMm != 0)
        warning("It could be read only after making the bars " + fixed(std::abs(code.widenedMm), 2) + " mm " +
                (code.widenedMm > 0 ? "wider." : "narrower."));

    if (code.isEanOrUpc() && !code.measured)
        warning("The bar widths are uneven, so size, quiet zones and height were not measured. Check them yourself. A low-resolution image can cause this.");
    if (code.measured) {
        const double size = std::round(code.moduleMm / kNominalModuleMm * 1000) / 10;
        if (size < 80) error("The code is too small: " + fixed(size, 1) + "%. The smallest size is 80%.");
        else if (size > 200) error("The code is too large: " + fixed(size, 1) + "%. The largest size is 200%.");
        else if (size < 100) warning("The code is smaller than 100% (" + fixed(size, 1) + "%). Small codes are harder to print.");

        const bool wideLeft = code.kind == Kind::Ean13;
        const double needLeft = wideLeft ? 11 : code.kind == Kind::Ean8 ? 7 : 9, needRight = code.kind == Kind::UpcA ? 9 : 7;
        const auto quiet = [&](const FoundBarcode::Quiet& zone, double need, const char* side) {
            if (!zone.pageEnds && zone.modules < need - 0.05)
                error(std::string("The quiet zone on the ") + side + " is too narrow: " + fixed(zone.modules, 1) + " modules (" +
                      fixed(zone.modules * code.moduleMm, 2) + " mm). It needs " + fixed(need, 0) + " (" +
                      fixed(need * code.moduleMm, 2) + " mm).");
        };
        quiet(code.left, needLeft, "left");
        quiet(code.right, needRight, "right");

        const double fullHeight = (code.kind == Kind::Ean8 ? 18.23 : 22.85) * code.moduleMm / kNominalModuleMm;
        if (code.heightMm > 0 && code.heightMm < fullHeight - 0.1)
            warning("The bars are low: " + fixed(code.heightMm, 1) + " mm. The full height for this size is " + fixed(fullHeight, 1) + " mm.");
        if (code.reductionMm < -0.005) warning("The bars are " + fixed(-code.reductionMm, 3) + " mm too wide.");
        if (code.reductionMm > code.moduleMm / 3)
            warning("The bars are reduced by " + fixed(code.reductionMm, 3) + " mm, more than a third of a module.");
    }
    const double turned = std::fmod(code.angle, 90);
    if (std::min(turned, 90 - turned) > 0.5) warning("The code is slanted (" + fixed(code.angle, 1) + " degrees).");
    if (!code.isTwoDimensional()) {
        const double fromWeb = std::abs(std::cos((code.angle - (rules.webRunsDown ? 90 : 0)) * 3.14159265358979 / 180));
        if (fromWeb > 0.71) warning("The bars lie across the web, so they get wider when the plate or the ink spreads.");
    }
    if (code.inks.size() > 1) {
        std::string list;
        for (const auto& ink : code.inks) list += (list.empty() ? "" : ", ") + ink;
        warning("The bars print in more than one ink (" + list + "). Register errors make them wider.");
    }
    errors.insert(errors.end(), warnings.begin(), warnings.end());
    if (code.isTwoDimensional() && !rules.expected.empty())
        errors.push_back({BarcodeFinding::Level::Note, "The content was not compared with the expected number."});
    if (code.kind == Kind::Code39 || code.kind == Kind::Itf)
        errors.push_back({BarcodeFinding::Level::Note, "This kind of code can be without a check digit. Compare the text with the printed one."});
    return errors;
}

#ifndef PDFFIX_HAVE_ZXING

bool findBarcodes(const std::string&, const BarcodeSearch&, const CancellationToken&, const std::function<void(double)>&,
                  BarcodeReport*, std::string* error) {
    if (error) *error = "The barcode check requires MuPDF with ZXing.";
    return false;
}

#else

namespace {

constexpr double kSearchPpi = 300, kMeasurePpi = 1200;
constexpr size_t kReadersAtOnce = 4;           // each needs about 100 MB for a full part
constexpr int kTilePx = 4000;                  // extractRegion draws at most 4096
constexpr double kOverlapPt = 110 / kMmPerPt;  // more than the largest code that has to be found
constexpr double kPlateLevel = 2;              // of 255; weaker is nothing

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Point {
    double x = 0, y = 0;
    Point operator+(Point o) const { return {x + o.x, y + o.y}; }
    Point operator-(Point o) const { return {x - o.x, y - o.y}; }
    Point operator*(double f) const { return {x * f, y * f}; }
    double length() const { return std::hypot(x, y); }
};

/** Part of the page as plates. */
struct Tile {
    PageSeparation plates;
    double x0 = 0, y0 = 0, sx = 1, sy = 1;  // top-left in points, pixels per point
};

/** 1 = paper, 0 = as dark as possible. */
struct Picture {
    FoundBarcode::Seen seen = FoundBarcode::Seen::Scanner;
    int plate = -1;
    bool inverted = false;
    /**
     * Inks on each other multiply what they let through. That moves the edges of bars that print in several inks by a part
     * of a pixel. With `added`, the inks are added instead, so half the brightness is exactly half a covered pixel. But then
     * bars in one ink look pale beside a rich black, so reading needs both. And it can show bars that nobody can see, for
     * example black overprinted on a dark green. Such readings are thrown away.
     */
    bool added = false;
};

/** How much of the red light an ink takes away. The red part of its display colour stands for that. */
double takesRed(const InkPlane& plane) { return 1 - std::clamp<double>(plane.rgb.r, 0, 1); }

std::vector<std::uint8_t> drawPicture(const PageSeparation& plates, const Picture& picture) {
    const size_t count = static_cast<size_t>(plates.widthPx) * plates.heightPx;
    std::vector<float> light(count, 1.f);
    for (size_t p = 0; p < plates.planes.size(); ++p) {
        if (picture.plate >= 0 && static_cast<int>(p) != picture.plate) continue;
        const auto& plane = plates.planes[p];
        const float dark = static_cast<float>(picture.seen == FoundBarcode::Seen::Scanner ? takesRed(plane) : 1) / 255.f;
        if (dark <= 0) continue;
        for (size_t i = 0; i < count; ++i) light[i] = picture.added ? light[i] - dark * plane.pixels[i] : light[i] * (1 - dark * plane.pixels[i]);
    }
    if (picture.added) {
        const float darkest = std::min(0.f, *std::min_element(light.begin(), light.end()));
        for (float& value : light) value = (value - darkest) / (1 - darkest);
    }
    std::vector<std::uint8_t> out(count);
    for (size_t i = 0; i < count; ++i)
        out[i] = static_cast<std::uint8_t>(std::lround((picture.inverted ? 1 - light[i] : light[i]) * 255));
    return out;
}

class Search {
public:
    Search(const std::string& input, const BarcodeSearch& search, const CancellationToken& cancel, BarcodeReport* report)
        : page_(search.pageIndex), cancel_(cancel), report_(report) {
        std::string error;
        if (!engine_.loadDocument(input, &error)) throw Failure(error);
        PageSeparation small;
        if (!engine_.extractPage(page_, 64, &small, &error, false)) throw Failure(error);
        width_ = small.pageWidthPt;
        height_ = small.pageHeightPt;
        for (const auto& plane : small.planes) {
            std::string name = plane.name;
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (plane.kind == kInkSpot && name.find("white") != std::string::npos) report_->whiteInk = plane.name;
        }
    }

    void wholePage(const std::function<void(double)>& progress) {
        const double tile = kTilePx * 72 / kSearchPpi, step = tile - kOverlapPt;
        const int across = width_ <= tile ? 1 : 1 + static_cast<int>(std::ceil((width_ - tile) / step));
        const int down = height_ <= tile ? 1 : 1 + static_cast<int>(std::ceil((height_ - tile) / step));
        for (int i = 0; i < across * down; ++i) {
            const double x = (i % across) * step, y = (i / across) * step;
            const auto part = draw(x, y, std::min(width_, x + tile), std::min(height_, y + tile), kSearchPpi);
            read(part, pictures(part), 0, 0);
            if (progress) progress((i + 1.0) / (across * down));
        }
    }

    void area(const double wanted[4]) {
        const double x0 = std::clamp(wanted[0], 0.0, width_), y0 = std::clamp(wanted[1], 0.0, height_);
        const double x1 = std::clamp(wanted[2], 0.0, width_), y1 = std::clamp(wanted[3], 0.0, height_);
        if (x1 - x0 < 1 || y1 - y0 < 1) throw Failure("The marked area is outside the page.");
        // Where the bars fall between the pixels decides about codes that are hard to read. So look at more than one size.
        const double most = kTilePx * 72 / std::max(x1 - x0, y1 - y0);
        std::vector<Tile> parts;
        for (const double ppi : {600.0, 900.0, 300.0})
            if (parts.empty() || ppi <= most) parts.push_back(draw(x0, y0, x1, y1, std::min(ppi, most)));
        const auto all = pictures(parts[0]);
        const auto attempt = [&](const Tile& part, const std::vector<Picture>& pictures, double mm, bool turned) {
            const int white = static_cast<int>(part.sx * 24);  // 8 mm: enough for every quiet zone up to 200%
            for (const bool cutOut : {false, true})
                if (report_->codes.empty()) read(part, pictures, white, mm, cutOut, turned);
        };
        for (const auto& part : parts) attempt(part, all, 0, false);
        // The reader looks along the lines and columns of the picture, and misses codes at about 45 degrees.
        attempt(parts[0], all, 0, true);
        std::vector<Picture> together;
        for (const auto& picture : all)
            if (picture.plate < 0 && picture.added == all[0].added) together.push_back(picture);
        for (const double mm : {0.04, -0.04, 0.08, -0.08, 0.12, -0.12, 0.15, -0.15})
            for (size_t i = 0; i < std::min<size_t>(parts.size(), 2); ++i) attempt(parts[i], together, mm, false);
    }

private:
    void stopIfCancelled() const {
        if (cancel_.isCancellationRequested()) throw Failure("Operation cancelled.");
    }

    Tile draw(double x0, double y0, double x1, double y1, double ppi) {
        stopIfCancelled();
        Tile out;
        std::string error;
        int damaged = 0;
        if (!engine_.extractRegionKeepingPage(page_, static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1),
                                              static_cast<float>(y1), static_cast<float>(ppi / 72), &out.plates, &error,
                                              RenderUsage::Print, &damaged))
            throw Failure(error);
        report_->pageDamaged |= damaged > 0;
        out.x0 = x0;
        out.y0 = y0;
        out.sx = out.plates.widthPx / (x1 - x0);
        out.sy = out.plates.heightPx / (y1 - y0);
        return out;
    }

    /** In the order in which they count. A picture that would repeat an earlier one is left out. */
    static std::vector<Picture> pictures(const Tile& tile) {
        std::vector<int> used;
        for (size_t p = 0; p < tile.plates.planes.size(); ++p) {
            const auto& pixels = tile.plates.planes[p].pixels;
            if (std::any_of(pixels.begin(), pixels.end(), [](std::uint8_t v) { return v > kPlateLevel; })) used.push_back(static_cast<int>(p));
        }
        std::vector<Picture> out;
        if (used.empty()) return out;
        using Seen = FoundBarcode::Seen;
        const bool oneInk = used.size() == 1;
        const auto together = [&](Seen seen) {
            for (const bool added : {true, false})
                if (!added || !oneInk)
                    for (const bool inverted : {false, true}) out.push_back({seen, -1, inverted, added});
        };
        together(Seen::Scanner);
        if (oneInk && takesRed(tile.plates.planes[static_cast<size_t>(used[0])]) > 0.95) return out;
        together(Seen::AllInks);
        if (!oneInk)
            for (const int plate : used)
                for (const bool inverted : {false, true}) out.push_back({Seen::OnePlate, plate, inverted});
        return out;
    }

    struct Reading {
        ZXing::Barcode code;
        Point corners[4];  // pixels of the tile
    };

    /** Reads several pictures at once; what is found is looked at in their order, so the result is always the same. */
    void read(const Tile& tile, const std::vector<Picture>& pictures, int white, double widerMm, bool cutOut = false, bool turned = false) {
        const size_t size = static_cast<size_t>(tile.plates.widthPx) * tile.plates.heightPx;
        const size_t atOnce = size * 4 < static_cast<size_t>(kTilePx) * kTilePx ? 2 * kReadersAtOnce : kReadersAtOnce;
        for (size_t first = 0; first < pictures.size(); first += atOnce) {
            stopIfCancelled();
            std::vector<std::future<std::vector<Reading>>> readers;
            const size_t end = std::min(pictures.size(), first + atOnce);
            for (size_t i = first; i < end; ++i)
                readers.push_back(std::async(std::launch::async, [&, i] { return readPicture(tile, pictures[i], white, widerMm, cutOut, turned); }));
            for (size_t i = first; i < end; ++i)
                for (const auto& result : readers[i - first].get()) {
                    stopIfCancelled();
                    consider(tile, pictures[i], widerMm, result);
                }
        }
    }

    /**
     * Makes everything dark white that is connected with the edge of the picture: neighbours of a code in a marked area.
     * False = there was nothing to change.
     */
    static bool whitenFromEdge(std::vector<std::uint8_t>* pixels, int w, int h) {
        // Mostly dark there: that is the paper of an inverted picture. Without it the picture would be the right way round again.
        const auto isDark = [&](int x, int y) { return (*pixels)[static_cast<size_t>(y) * w + x] < 128; };
        int dark = 0;
        for (int x = 0; x < w; ++x) dark += isDark(x, 0) + isDark(x, h - 1);
        for (int y = 0; y < h; ++y) dark += isDark(0, y) + isDark(w - 1, y);
        if (dark > w + h) return false;
        std::vector<int> open;
        const auto visit = [&](int x, int y) {
            auto& pixel = (*pixels)[static_cast<size_t>(y) * w + x];
            if (pixel >= 128) return;
            pixel = 255;
            open.push_back(y * w + x);
        };
        for (int x = 0; x < w; ++x) visit(x, 0), visit(x, h - 1);
        for (int y = 0; y < h; ++y) visit(0, y), visit(w - 1, y);
        const bool changed = !open.empty();
        while (!open.empty()) {
            const int x = open.back() % w, y = open.back() / w;
            open.pop_back();
            if (x > 0) visit(x - 1, y);
            if (x + 1 < w) visit(x + 1, y);
            if (y > 0) visit(x, y - 1);
            if (y + 1 < h) visit(x, y + 1);
        }
        return changed;
    }

    /** `white` pixels of paper are put around the picture, and the bars are made `widerMm` wider. */
    static std::vector<Reading> readPicture(const Tile& tile, const Picture& picture, int white, double widerMm, bool cutOut, bool turned) {
        std::vector<Reading> found;
        const int w = tile.plates.widthPx, h = tile.plates.heightPx, fullW = w + 2 * white, fullH = h + 2 * white;
        auto drawn = drawPicture(tile.plates, picture);
        if (cutOut && !whitenFromEdge(&drawn, w, h)) return found;  // the same picture was read before
        const int grow = static_cast<int>(std::lround(std::abs(widerMm) / kMmPerPt * tile.sx));  // both sides together
        // Bars can stand or lie. Both ways are tried only when their width is changed.
        for (const bool lying : {false, true}) {
            if (lying && widerMm == 0) break;
            std::vector<std::uint8_t> pixels(static_cast<size_t>(fullW) * fullH, 255);
            int sentW = fullW, sentH = fullH;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    std::uint8_t value = drawn[static_cast<size_t>(y) * w + x];
                    for (int d = -(grow / 2); d <= grow - grow / 2 && grow > 0; ++d) {
                        const int qx = lying ? x : std::clamp(x + d, 0, w - 1), qy = lying ? std::clamp(y + d, 0, h - 1) : y;
                        const std::uint8_t near = drawn[static_cast<size_t>(qy) * w + qx];
                        value = widerMm > 0 ? std::min(value, near) : std::max(value, near);
                    }
                    pixels[static_cast<size_t>(y + white) * fullW + x + white] = value;
                }
            // Turned by 45 degrees around the middle, in a square that holds all of it.
            const double half = std::sqrt(0.5);
            const auto untilt = [&](double x, double y) {
                const double dx = x - sentW / 2.0, dy = y - sentH / 2.0;
                return Point{(dx - dy) * half + fullW / 2.0, (dx + dy) * half + fullH / 2.0};
            };
            if (turned) {
                sentW = sentH = static_cast<int>(std::ceil((fullW + fullH) * half));
                std::vector<std::uint8_t> square(static_cast<size_t>(sentW) * sentH, 255);
                for (int y = 0; y < sentH; ++y)
                    for (int x = 0; x < sentW; ++x) {
                        const Point p = untilt(x + 0.5, y + 0.5);
                        if (p.x >= 0 && p.y >= 0 && p.x < fullW && p.y < fullH)
                            square[static_cast<size_t>(y) * sentW + x] = pixels[static_cast<size_t>(p.y) * fullW + static_cast<size_t>(p.x)];
                    }
                pixels = std::move(square);
            }
            using Format = ZXing::BarcodeFormat;
            const auto withBars = Format::EAN13 | Format::EAN8 | Format::UPCA | Format::UPCE | Format::Code128 | Format::Code39 | Format::ITF;
            const auto options = ZXing::ReaderOptions()
                                     .setFormats(widerMm == 0 ? withBars | Format::QRCode | Format::DataMatrix : withBars)
                                     .setTryHarder(true)
                                     .setReturnErrors(true)
                                     .setMaxNumberOfSymbols(255);
            for (auto& result : ZXing::ReadBarcodes(ZXing::ImageView(pixels.data(), sentW, sentH, ZXing::ImageFormat::Lum), options)) {
                Reading reading;
                for (int i = 0; i < 4; ++i) {
                    const auto corner = result.position()[static_cast<size_t>(i)];
                    const Point p = turned ? untilt(corner.x + 0.5, corner.y + 0.5) : Point{corner.x + 0.5, corner.y + 0.5};
                    reading.corners[i] = p - Point{static_cast<double>(white), static_cast<double>(white)};
                }
                reading.code = std::move(result);
                found.push_back(std::move(reading));
            }
        }
        return found;
    }

    static std::optional<Kind> kindOf(ZXing::BarcodeFormat format) {
        switch (format) {
            case ZXing::BarcodeFormat::EAN13: return Kind::Ean13;
            case ZXing::BarcodeFormat::EAN8: return Kind::Ean8;
            case ZXing::BarcodeFormat::UPCA: return Kind::UpcA;
            case ZXing::BarcodeFormat::UPCE: return Kind::UpcE;
            case ZXing::BarcodeFormat::Code128: return Kind::Code128;
            case ZXing::BarcodeFormat::Code39: return Kind::Code39;
            case ZXing::BarcodeFormat::ITF: return Kind::Itf;
            case ZXing::BarcodeFormat::QRCode: return Kind::QrCode;
            case ZXing::BarcodeFormat::DataMatrix: return Kind::DataMatrix;
            default: return {};
        }
    }

    static bool samePlace(const FoundBarcode& a, const FoundBarcode& b) {
        const auto box = [](const FoundBarcode& code, int axis) {
            const double* c = code.cornersPt + axis;
            const auto [low, high] = std::minmax({c[0], c[2], c[4], c[6]});
            return std::pair(low, high);
        };
        for (const int axis : {0, 1}) {
            const auto [a0, a1] = box(a, axis);
            const auto [b0, b1] = box(b, axis);
            if (a1 < b0 || b1 < a0) return false;
        }
        return true;
    }

    void consider(const Tile& tile, const Picture& picture, double widerMm, const Reading& reading) {
        const auto& result = reading.code;
        const auto kind = kindOf(result.format());
        if (!kind) return;
        FoundBarcode code;
        code.kind = *kind;
        code.text = result.text();
        code.checkDigitRight = result.isValid();
        code.gs1 = result.symbologyIdentifier() == "]C1";
        // Failed readings are common in ordinary artwork. Only a number whose bars are all there is worth more.
        if (!result.isValid() && (!code.isEanOrUpc() || result.error().type() != ZXing::Error::Checksum)) return;
        for (int i = 0; i < 4; ++i) {
            code.cornersPt[2 * i] = tile.x0 + reading.corners[i].x / tile.sx;
            code.cornersPt[2 * i + 1] = tile.y0 + reading.corners[i].y / tile.sy;
        }
        const Point along = middle(code, 1, 2) - middle(code, 0, 3);
        code.angle = degrees(along);
        code.seen = picture.seen;
        if (picture.plate >= 0) code.plate = title(tile.plates.planes[static_cast<size_t>(picture.plate)]);
        const auto lines = brightnessOf(tile, picture, code);
        if (picture.added && lines.high - lines.low < 0.1) return;  // only the sum shows it: not as printed
        code.inverted = lines.isLighterThanAround().value_or(picture.inverted != result.isInverted());
        code.widenedMm = widerMm;

        auto& codes = report_->codes;
        const auto length = [](const FoundBarcode& c) { return barcodePattern(c.kind, c.text).size(); };
        for (const auto& known : codes)
            if (samePlace(known, code) && ((known.measured && length(known) >= length(code)) ||
                                           (known.kind == code.kind && known.text == code.text)))
                return;
        Picture shown = picture;
        shown.inverted = code.inverted;
        for (const bool added : {true, false}) {
            shown.added = added;
            if (code.isEanOrUpc() && !code.measured) measure(shown, &code);
        }
        if (!code.measured) {
            if (code.isEanOrUpc() && (!code.checkDigitRight || code.seen != FoundBarcode::Seen::Scanner)) return;
            // A linear reading inside another code, for example across a QR code, is an accident.
            for (const auto& known : codes)
                if (samePlace(known, code) && !code.isTwoDimensional()) return;
            inksOfBox(tile, shown, &code);
        }
        if (code.measured || code.isTwoDimensional())
            codes.erase(std::remove_if(codes.begin(), codes.end(), [&](const FoundBarcode& known) {
                // The left half of an EAN-13 with its middle bars is a perfect UPC-E: the longer code is the real one.
                return !known.isTwoDimensional() && samePlace(known, code) && (!known.measured || length(known) < length(code));
            }), codes.end());
        codes.push_back(std::move(code));
    }

    static Point middle(const FoundBarcode& code, int a, int b) {
        return {(code.cornersPt[2 * a] + code.cornersPt[2 * b]) / 2, (code.cornersPt[2 * a + 1] + code.cornersPt[2 * b + 1]) / 2};
    }
    static double degrees(Point direction) {
        const double angle = std::atan2(direction.y, direction.x) * 180 / 3.14159265358979;
        const double positive = angle < -1e-6 ? angle + 360 : std::max(0.0, angle);
        return positive > 359.95 ? 0 : positive;
    }
    static std::string title(const InkPlane& plane) { return layoutInkTitle({plane.kind, plane.name, plane.rgb}); }

    /** How light the plates are at one pixel, in the colours of a picture. Never inverted. */
    static double brightness(const Tile& tile, const Picture& picture, size_t at) {
        double light = 1;
        for (size_t p = 0; p < tile.plates.planes.size(); ++p) {
            const auto& plane = tile.plates.planes[p];
            if (picture.plate >= 0 && static_cast<int>(p) != picture.plate) continue;
            light *= 1 - (picture.seen == FoundBarcode::Seen::Scanner ? takesRed(plane) : 1) * plane.pixels[at] / 255.0;
        }
        return light;
    }

    /** The brightness on lines through a code, as the plates print. */
    struct Brightness {
        double low = 1, high = 0;     // inside the code
        std::vector<double> outside;  // just outside its ends: that is background

        /** What the reader says cannot be used, because the picture may have been changed for it. Empty = not clear. */
        std::optional<bool> isLighterThanAround() const {
            if (outside.empty() || high - low < 0.05) return {};
            const auto paper = std::count_if(outside.begin(), outside.end(), [&](double value) { return value > (low + high) / 2; });
            const double share = static_cast<double>(paper) / outside.size();
            if (share > 0.3 && share < 0.7) return {};
            return share <= 0.3;
        }
    };
    static Brightness brightnessOf(const Tile& tile, const Picture& picture, const FoundBarcode& code) {
        const Point start = middle(code, 0, 3), end = middle(code, 1, 2);
        const Point down = (middle(code, 3, 2) - middle(code, 0, 1)) * 0.25;
        const auto light = [&](Point p) -> std::optional<double> {
            const double x = std::floor((p.x - tile.x0) * tile.sx), y = std::floor((p.y - tile.y0) * tile.sy);
            if (x < 0 || y < 0 || x >= tile.plates.widthPx || y >= tile.plates.heightPx) return {};
            return brightness(tile, picture, static_cast<size_t>(y) * tile.plates.widthPx + static_cast<size_t>(x));
        };
        Brightness out;
        for (const double across : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            for (double t = 0; t <= 1; t += 0.001)
                if (const auto value = light(start + (end - start) * t + down * across)) {
                    out.low = std::min(out.low, *value);
                    out.high = std::max(out.high, *value);
                }
            // The reader's ends are right to a pixel or two. The narrowest quiet zones are a few modules.
            for (double t = 0.004; t <= 0.02; t += 0.002)
                for (const Point p : {start - (end - start) * t, end + (end - start) * t})
                    if (const auto value = light(p + down * across)) out.outside.push_back(*value);
        }
        return out;
    }

    /** For codes that are not measured: what differs between the light and the dark parts of the code's box. */
    static void inksOfBox(const Tile& tile, const Picture& picture, FoundBarcode* code) {
        const double* c = code->cornersPt;
        const auto [left, right] = std::minmax({c[0], c[2], c[4], c[6]});
        const auto [top, bottom] = std::minmax({c[1], c[3], c[5], c[7]});
        const int w = tile.plates.widthPx, h = tile.plates.heightPx;
        const int x0 = std::clamp(static_cast<int>((left - tile.x0) * tile.sx), 0, w - 1), x1 = std::clamp(static_cast<int>((right - tile.x0) * tile.sx), x0, w - 1);
        const int y0 = std::clamp(static_cast<int>((top - tile.y0) * tile.sy), 0, h - 1), y1 = std::clamp(static_cast<int>((bottom - tile.y0) * tile.sy), y0, h - 1);
        // Light and dark parts are told apart in the picture in which the code was found.
        const Picture red;
        double low = 1, high = 0;
        const auto each = [&](auto visit) {
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) visit(static_cast<size_t>(y) * w + x);
        };
        each([&](size_t at) {
            const double light = brightness(tile, picture, at);
            low = std::min(low, light);
            high = std::max(high, light);
        });
        std::vector<double> dark(tile.plates.planes.size()), paper(tile.plates.planes.size());
        double darkCount = 0, paperCount = 0, darkRed = 0, paperRed = 0;
        each([&](size_t at) {
            const double light = (brightness(tile, picture, at) - low) / std::max(1e-9, high - low);
            if (light > 0.2 && light < 0.8) return;  // an edge
            const bool isDark = (light <= 0.2) != code->inverted;
            for (size_t p = 0; p < dark.size(); ++p) (isDark ? dark : paper)[p] += tile.plates.planes[p].pixels[at] / 255.0;
            (isDark ? darkRed : paperRed) += brightness(tile, red, at);
            ++(isDark ? darkCount : paperCount);
        });
        if (darkCount == 0 || paperCount == 0) return;
        code->contrast = std::max(0.0, (paperRed / paperCount - darkRed / darkCount) * (code->inverted ? -1 : 1));
        for (size_t p = 0; p < dark.size(); ++p)
            if (dark[p] / darkCount - paper[p] / paperCount > 0.1) code->inks.push_back(title(tile.plates.planes[p]));
    }

    // ---- measuring EAN and UPC (specification 5.5) -----------------------------------------------------------

    /** One line across the bars. */
    struct Line {
        bool fits = false;
        double module = 0, reduction = 0, begin = 0, end = 0;  // points; begin and end from the line's start
        double paper = 0, contrast = 0;
        std::vector<double> edges;
    };

    /** The value at a point, between the centres of the four pixels around it. */
    static double at(const Tile& tile, const std::vector<std::uint8_t>& pixels, Point p) {
        const int w = tile.plates.widthPx, h = tile.plates.heightPx;
        const double x = std::clamp((p.x - tile.x0) * tile.sx - 0.5, 0.0, w - 1.0), y = std::clamp((p.y - tile.y0) * tile.sy - 0.5, 0.0, h - 1.0);
        const int x0 = std::min(static_cast<int>(x), w - 1), y0 = std::min(static_cast<int>(y), h - 1);
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const double fx = x - x0, fy = y - y0;
        const auto value = [&](int px, int py) { return pixels[static_cast<size_t>(py) * w + px] / 255.0; };
        return (value(x0, y0) * (1 - fx) + value(x1, y0) * fx) * (1 - fy) + (value(x0, y1) * (1 - fx) + value(x1, y1) * fx) * fy;
    }

    /** `start` and `end` lie about at the first and the last bar. */
    static Line lineAcross(const Tile& tile, const std::vector<std::uint8_t>& pixels, Point start, Point end,
                           const std::vector<std::vector<double>>& patterns, int modules) {
        Line best;
        const double length = (end - start).length(), about = length / modules, step = 0.5 / std::max(tile.sx, tile.sy);
        const Point u = (end - start) * (1 / length);
        const double from = -2 * about, to = length + 2 * about;
        std::vector<double> values;
        for (double t = from; t <= to; t += step) values.push_back(at(tile, pixels, start + u * t));
        double dark = 1, light = 0;
        for (size_t i = 0; i < values.size(); ++i) {
            const double t = from + i * step;
            if (t < 0 || t > length) continue;
            dark = std::min(dark, values[i]);
            light = std::max(light, values[i]);
        }
        if (light - dark < 0.05) return best;
        const double half = (light + dark) / 2;
        std::vector<double> edges;
        std::vector<bool> toDark;
        for (size_t i = 1; i < values.size(); ++i) {
            if ((values[i - 1] > half) == (values[i] > half)) continue;
            edges.push_back(from + (i - 1 + (values[i - 1] - half) / (values[i - 1] - values[i])) * step);
            toDark.push_back(values[i - 1] > half);
        }
        double smallest = 0.25;  // of a module: a larger error means that the bars belong to another number
        for (const auto& pattern : patterns) {
            const size_t n = pattern.size();
            for (size_t first = 0; first + n <= edges.size(); ++first) {
                if (!toDark[first]) continue;
                // edge = origin + module * place, and bars that are narrower by `reduction` begin later and end earlier.
                double a[3][4] = {};
                for (size_t i = 0; i < n; ++i) {
                    const double row[3] = {1, pattern[i], i % 2 ? -0.5 : 0.5};
                    for (int j = 0; j < 3; ++j) {
                        for (int k = 0; k < 3; ++k) a[j][k] += row[j] * row[k];
                        a[j][3] += row[j] * edges[first + i];
                    }
                }
                for (int j = 0; j < 3; ++j)
                    for (int k = 0; k < 3; ++k) {
                        if (k == j) continue;
                        const double f = a[k][j] / a[j][j];
                        for (int l = 0; l < 4; ++l) a[k][l] -= f * a[j][l];
                    }
                const double origin = a[0][3] / a[0][0], module = a[1][3] / a[1][1], reduction = a[2][3] / a[2][2];
                if (!(module > about * 0.8) || !(module < about * 1.2)) continue;
                double worst = 0;
                for (size_t i = 0; i < n; ++i)
                    worst = std::max(worst, std::abs(edges[first + i] - origin - module * pattern[i] - (i % 2 ? -0.5 : 0.5) * reduction));
                if (worst / module >= smallest) continue;
                smallest = worst / module;
                best = {true, module, reduction, edges[first], edges[first + n - 1], light, light - dark,
                        std::vector<double>(edges.begin() + static_cast<ptrdiff_t>(first), edges.begin() + static_cast<ptrdiff_t>(first + n))};
            }
        }
        return best;
    }

    /** Fills the measured values if the bars fit the number that was read. */
    void measure(const Picture& picture, FoundBarcode* code) {
        const std::vector<std::vector<double>> patterns = {barEdges(code->kind, code->text, false), barEdges(code->kind, code->text, true)};
        const int modules = static_cast<int>(barcodePattern(code->kind, code->text).size());
        if (modules == 0) return;
        Point start = middle(*code, 0, 3), end = middle(*code, 1, 2);
        double length = (end - start).length();
        const double about = length / modules;
        if (about < 0.1) return;
        const Point centre = (start + end) * 0.5;
        // The reader's box can be lower than the bars, above all when the code is slanted.
        double box[4] = {1e9, 1e9, -1e9, -1e9};
        for (int i = 0; i < 4; ++i)
            for (const int axis : {0, 1}) {
                box[axis] = std::min(box[axis], code->cornersPt[2 * i + axis]);
                box[axis + 2] = std::max(box[axis + 2], code->cornersPt[2 * i + axis]);
            }
        const bool lying = std::abs(end.y - start.y) > std::abs(end.x - start.x);
        const double beside = (FoundBarcode::kMostQuiet + 2) * about, above = 40 * about;
        const double growX = lying ? above : beside, growY = lying ? beside : above;
        const double x0 = std::max(0.0, box[0] - growX), y0 = std::max(0.0, box[1] - growY);
        const double x1 = std::min(width_, box[2] + growX), y1 = std::min(height_, box[3] + growY);
        const Tile tile = draw(x0, y0, x1, y1, std::min(kMeasurePpi, kTilePx * 72 / std::max(x1 - x0, y1 - y0)));
        const auto pixels = drawPicture(tile.plates, picture);
        const auto inside = [&](Point p) { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; };

        // The line must be at a right angle to the bars: turn it until the first bar begins at the same place everywhere.
        Point u = (end - start) * (1 / length), bars{-u.y, u.x};
        Line line;
        double apart = 0.5 * about;  // a slanted code is left soon: begin with lines close together
        for (int turn = 0; turn < 5; ++turn) {
            const auto across = [&](double offset) {
                const Point from = centre + bars * offset - u * (length / 2);
                return lineAcross(tile, pixels, from, from + u * length, patterns, modules);
            };
            line = across(0);
            const Line one = across(-apart), other = across(apart);
            if (!line.fits) return;
            if (!one.fits || !other.fits) {
                apart /= 3;  // low bars
                continue;
            }
            const double drift = (other.begin - one.begin) / (2 * apart);
            length = line.module * modules;
            apart *= 3;
            const Point along = bars + u * drift;
            bars = along * (1 / along.length());
            u = {bars.y, -bars.x};
        }
        {
            const Point from = centre - u * (length / 2);
            line = lineAcross(tile, pixels, from, from + u * length, patterns, modules);
            if (!line.fits) return;
        }

        // How far the bars go, up and down.
        const auto fits = [&](double offset) {
            const Point from = centre + bars * offset - u * (length / 2);
            return inside(from) && inside(from + u * length) ? std::optional(lineAcross(tile, pixels, from, from + u * length, patterns, modules).fits)
                                                             : std::nullopt;
        };
        double reach[2] = {};
        bool known = true;
        for (const int side : {0, 1}) {
            const double sign = side ? 1 : -1, step = about / 2;
            double low = 0;
            for (;; low += step) {
                const auto next = fits(sign * (low + step));
                if (!next) known = false;
                if (!next || !*next) break;
            }
            double high = low + step;
            for (int i = 0; i < 6 && known; ++i) {
                const double half = (low + high) / 2;
                (fits(sign * half).value_or(false) ? low : high) = half;
            }
            reach[side] = low;
        }
        // A number with a wrong check digit in the corner of some artwork is an accident, not a code.
        if (!code->checkDigitRight && (reach[0] + reach[1]) * kMmPerPt < 2) return;

        code->measured = true;
        code->angle = degrees(u);
        code->heightMm = known ? (reach[0] + reach[1]) * kMmPerPt : 0;
        code->moduleMm = 1e9;
        code->left.modules = code->right.modules = FoundBarcode::kMostQuiet;
        std::vector<double> dark(tile.plates.planes.size()), paper(tile.plates.planes.size());
        double darkRed = 0, paperRed = 0, darkCount = 0, paperCount = 0;
        for (const double part : {0.1, 0.5, 0.9}) {
            const double offset = -reach[0] + part * (reach[0] + reach[1]);
            const Point from = centre + bars * offset - u * (length / 2);
            const Line here = lineAcross(tile, pixels, from, from + u * length, patterns, modules);
            if (!here.fits) continue;
            code->moduleMm = std::min(code->moduleMm, here.module * kMmPerPt);
            if (std::abs(here.reduction * kMmPerPt) > std::abs(code->reductionMm)) code->reductionMm = here.reduction * kMmPerPt;
            for (const bool right : {false, true}) {
                FoundBarcode::Quiet zone;
                const double sign = right ? 1 : -1, bar = right ? here.end : here.begin, step = 0.5 / tile.sx;
                double t = 0.5 * here.module;
                for (; t < FoundBarcode::kMostQuiet * here.module; t += step) {
                    const Point p = from + u * (bar + sign * t);
                    zone.pageEnds = p.x <= 0 || p.y <= 0 || p.x >= width_ || p.y >= height_;
                    if (zone.pageEnds || std::abs(at(tile, pixels, p) - here.paper) > 0.1 * here.contrast + 0.02) break;
                }
                zone.modules = std::min(FoundBarcode::kMostQuiet, t / here.module);
                auto& worst = right ? code->right : code->left;
                if (zone.modules < worst.modules) worst = zone;
            }
            // Which inks are in the bars and not between them.
            for (size_t i = 0; i + 1 < here.edges.size(); ++i) {
                const Point p = from + u * ((here.edges[i] + here.edges[i + 1]) / 2);
                const int px = std::clamp(static_cast<int>((p.x - tile.x0) * tile.sx), 0, tile.plates.widthPx - 1);
                const int py = std::clamp(static_cast<int>((p.y - tile.y0) * tile.sy), 0, tile.plates.heightPx - 1);
                const size_t index = static_cast<size_t>(py) * tile.plates.widthPx + px;
                double light = 1;
                for (size_t plane = 0; plane < dark.size(); ++plane) {
                    const double ink = tile.plates.planes[plane].pixels[index] / 255.0;
                    (i % 2 ? paper : dark)[plane] += ink;
                    light *= 1 - takesRed(tile.plates.planes[plane]) * ink;
                }
                (i % 2 ? paperRed : darkRed) += light;
                ++(i % 2 ? paperCount : darkCount);
            }
        }
        code->contrast = std::max(0.0, (paperRed / paperCount - darkRed / darkCount) * (picture.inverted ? -1 : 1));
        for (size_t p = 0; p < dark.size(); ++p)
            if (std::abs(dark[p] / darkCount - paper[p] / paperCount) > 0.1 &&
                (dark[p] / darkCount > paper[p] / paperCount) != picture.inverted)
                code->inks.push_back(title(tile.plates.planes[p]));
        // The frame on the page: exactly around the bars.
        const Point corners[4] = {centre - bars * reach[0], centre - bars * reach[0], centre + bars * reach[1], centre + bars * reach[1]};
        for (int i = 0; i < 4; ++i) {
            const double t = (i == 0 || i == 3 ? line.begin : line.end) - length / 2;
            code->cornersPt[2 * i] = corners[i].x + u.x * t;
            code->cornersPt[2 * i + 1] = corners[i].y + u.y * t;
        }
    }

    PdfSeparationEngine engine_;
    int page_ = 0;
    double width_ = 0, height_ = 0;
    CancellationToken cancel_;
    BarcodeReport* report_;
};

}  // namespace

bool findBarcodes(const std::string& input, const BarcodeSearch& search, const CancellationToken& cancel,
                  const std::function<void(double)>& progress, BarcodeReport* report, std::string* error) {
    *report = {};
    try {
        Search run(input, search, cancel, report);
        if (search.hasArea) run.area(search.areaPt);
        else run.wholePage(progress);
    } catch (const std::exception& problem) {  // also what ZXing throws
        report->cancelled = cancel.isCancellationRequested();
        if (!report->cancelled) {
            if (error) *error = problem.what();
            return false;
        }
    }
    std::stable_sort(report->codes.begin(), report->codes.end(), [](const FoundBarcode& a, const FoundBarcode& b) {
        return std::pair(std::min(a.cornersPt[1], a.cornersPt[5]), std::min(a.cornersPt[0], a.cornersPt[4])) <
               std::pair(std::min(b.cornersPt[1], b.cornersPt[5]), std::min(b.cornersPt[0], b.cornersPt[4]));
    });
    return true;
}

#endif

}  // namespace pdffix
