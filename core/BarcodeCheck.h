#pragma once

// Reads the barcodes of a page from its printing plates and says what could stop a scanner. Read-only.
// Specification: docs/prepress/BARCODE_CHECK_SPEC.md.

#include "Cancellation.h"
#include "PdfSeparationEngine.h"

#include <functional>
#include <string>
#include <vector>

namespace pdffix {

struct BarcodeSearch {
    int pageIndex = 0;
    /** Only this part of the page (x0, y0, x1, y1 in points from the visible page's top-left). */
    bool hasArea = false;
    double areaPt[4] = {};
};

struct FoundBarcode {
    enum class Kind { Ean13, Ean8, UpcA, UpcE, Code128, Code39, Itf, QrCode, DataMatrix };
    enum class Seen { Scanner, AllInks, OnePlate };
    /** The space beside the bars, up to kMostQuiet modules. */
    struct Quiet {
        double modules = 0;
        bool pageEnds = false;
    };
    static constexpr double kMostQuiet = 14;

    Kind kind = Kind::Ean13;
    std::string text;
    /** In reading direction: top left, top right, bottom right, bottom left. Points from the page's top-left. */
    double cornersPt[8] = {};
    /** Reading direction, clockwise from left to right, 0 to 360. */
    double angle = 0;
    /** The first picture in which it could be read: as a red scanner sees it, all inks as dark, or one plate. */
    Seen seen = Seen::Scanner;
    std::string plate;
    bool inverted = false;
    bool checkDigitRight = true;
    /** Symbology identifier "]C1" (GS1-128). Brackets in `text` are added by the reader, not stored in the bars. */
    bool gs1 = false;
    /** The bars had to be made wider (or narrower, below 0) by this much before it could be read. */
    double widenedMm = 0;
    /** The inks of the bars, and what a red scanner sees between bars and paper (0 to 1). An estimate. */
    std::vector<std::string> inks;
    double contrast = 0;

    /** EAN and UPC only: the bars were found where the number needs them. The values below need that. */
    bool measured = false;
    double moduleMm = 0;
    double reductionMm = 0;  // below 0: the bars are too wide
    double heightMm = 0;     // 0 = not known
    Quiet left, right;

    bool isEanOrUpc() const { return kind <= Kind::UpcE; }
    bool isTwoDimensional() const { return kind >= Kind::QrCode; }
};

struct BarcodeReport {
    std::vector<FoundBarcode> codes;
    /** Part of the page could not be drawn, so codes may be missing. */
    bool pageDamaged = false;
    bool cancelled = false;
    /** A white ink of the page, "" = none: what is under it reflects the light, and the plates do not show that. */
    std::string whiteInk;
};

/** `progress` (0 to 1) is called on this thread. False, with `error`, when the page cannot be read at all. */
bool findBarcodes(const std::string& input, const BarcodeSearch& search, const CancellationToken& cancel,
                  const std::function<void(double)>& progress, BarcodeReport* report, std::string* error);

struct BarcodeRules {
    /** Empty = none. Compared with EAN and UPC codes. */
    std::string expected;
    /** False: the web runs from left to right. */
    bool webRunsDown = true;
    double leastContrast = 0.40;
    double goodContrast = 0.60;
};

struct BarcodeFinding {
    enum class Level { Error, Warning, Note };
    Level level = Level::Error;
    std::string text;
};

/** Errors first, notes last. No errors and warnings means that nothing was found to complain about, not that a scanner will read the print. */
std::vector<BarcodeFinding> judgeBarcode(const FoundBarcode& code, const BarcodeRules& rules);

/** "EAN-13", "QR Code", ... */
const char* barcodeKindName(FoundBarcode::Kind kind);

/** The bars of an EAN or UPC number, one character for each module, '1' = bar. "" if the text cannot be one. */
std::string barcodePattern(FoundBarcode::Kind kind, const std::string& digits);

}  // namespace pdffix
