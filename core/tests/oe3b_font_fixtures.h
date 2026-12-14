// OE-3B fixtures: ordinary-font documents with a direct spot tint to replace.
//
// Shared by the development feasibility probe and the production OE-3B test so
// both exercise exactly the same authored PDFs. Each case is a single
// 128 x 128 page with one direct Separation fill (tint 1 -> 0.65 when
// `expected`), one process rectangle, and text as described by the case.
// Expected PDFs are authored independently from the same rectangles; the
// only authored differences are the replaced tint operands.
#pragma once

#include "export_tiff_test_support.h"

#include <string>

namespace oe3b {

enum class Case {
    UnusedFont,       // /Font resource present, no text painted
    Type1Process,     // base-14 Type1 text painted in process CMYK
    TrueTypeProcess,  // embedded TrueType text painted in process CMYK
    Type0Process,     // Type0/CIDFontType2 (Identity-H) text, process CMYK
    SpotText,         // Type1 text painted with the same Separation fill tint
    RenderModes,      // Tr 0/1/2/3 text: fill tint matched, stroke tint not
    ClipModes,        // Tr 4/5/6/7 clipping text, in separate q/Q scopes
    TextState,        // inherited font/resources, TJ, quotes and text positioning
    Type3Inherited,   // Type3 glyph program paints with the inherited tint
    Type3Explicit,    // Type3 glyph program sets its own process colour
    MissingFont       // Tf names a font that is not in the resources
    ,UnusedType3, UnknownSubtype, MalformedTrueType
};

const char* caseName(Case c) {
    switch (c) {
        case Case::UnusedFont: return "unused font resource";
        case Case::Type1Process: return "Type1 process text";
        case Case::TrueTypeProcess: return "embedded TrueType process text";
        case Case::Type0Process: return "Type0/CID process text";
        case Case::SpotText: return "spot-coloured text";
        case Case::RenderModes: return "text rendering modes";
        case Case::ClipModes: return "text clipping modes";
        case Case::TextState: return "inherited resources and text state";
        case Case::Type3Inherited: return "Type3 glyph with inherited tint";
        case Case::Type3Explicit: return "Type3 glyph with own colour";
        case Case::MissingFont: return "missing font reference";
        case Case::UnusedType3: return "unused Type3 resource";
        case Case::UnknownSubtype: return "unknown font subtype";
        case Case::MalformedTrueType: return "missing embedded TrueType program";
    }
    return "?";
}

bool paintsText(Case c) {
    return c != Case::UnusedFont && c != Case::MissingFont && c != Case::UnusedType3 &&
           c != Case::UnknownSubtype && c != Case::MalformedTrueType;
}

// Candidate admission: ordinary fonts are admissible; Type3 glyph programs
// and unresolvable fonts are not.
bool expectAdmitted(Case c) {
    return c != Case::Type3Inherited && c != Case::Type3Explicit && c != Case::MissingFont &&
           c != Case::UnusedType3 && c != Case::UnknownSubtype && c != Case::MalformedTrueType;
}

struct FontFixture {
    std::string source;
    std::string expected;  // authored result of the fill-tint rule (1 -> 0.65)
};

// `ttf` carries the raw bytes of a real TrueType font used for the embedded
// cases; it may be empty when no embedded font is needed.
inline FontFixture makeFontFixture(Case c, const std::string& ttf, bool expected) {
    tt::MiniPdf pdf;
    std::string fonts;
    std::string text;

    const auto descriptor = [&](const std::string& extra) {
        return std::string("<< /Type /FontDescriptor /FontName /ArialMT /Flags 32 "
                           "/FontBBox [0 0 1000 1000] /ItalicAngle 0 /Ascent 900 "
                           "/Descent -100 /CapHeight 700 /StemV 80 ") + extra + " >>";
    };

    switch (c) {
        case Case::UnusedFont:
        case Case::Type1Process:
        case Case::SpotText:
        case Case::RenderModes:
        case Case::ClipModes:
        case Case::TextState:
            fonts = "/F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>";
            break;
        case Case::TrueTypeProcess: {
            const auto file = std::to_string(pdf.stream("", ttf)) + " 0 R";
            std::string widths;
            for (int i = 0; i < 95; ++i) widths += i ? " 600" : "600";
            fonts = "/F2 << /Type /Font /Subtype /TrueType /BaseFont /ArialMT "
                    "/FirstChar 32 /LastChar 126 /Widths [" + widths +
                    "] /Encoding /WinAnsiEncoding /FontDescriptor " + descriptor("/FontFile2 " + file) + " >>";
            break;
        }
        case Case::Type0Process: {
            const auto file = std::to_string(pdf.stream("", ttf)) + " 0 R";
            fonts = "/F3 << /Type /Font /Subtype /Type0 /BaseFont /ArialMT "
                    "/Encoding /Identity-H /DescendantFonts [ << /Type /Font "
                    "/Subtype /CIDFontType2 /BaseFont /ArialMT /DW 600 "
                    "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> "
                    "/CIDToGIDMap /Identity /FontDescriptor " + descriptor("/FontFile2 " + file) +
                    " >> ] >>";
            break;
        }
        case Case::Type3Inherited:
        case Case::Type3Explicit:
        case Case::UnusedType3: {
            // MuPDF 1.28 executes d1 glyph programs in mask mode: colour
            // operators inside them are ignored and the ink follows the
            // caller's colour state. d0 glyph programs run coloured and do
            // honour their own operators. Both variants keep the glyph
            // content invisible to a page-stream audit.
            const std::string glyph = c == Case::Type3Inherited
                ? "1000 0 0 0 100 100 d1 0 0 100 100 re f"
                : "1000 0 d0 0 0 0 1 k 0 0 100 100 re f";
            const auto proc = std::to_string(pdf.stream("", glyph)) + " 0 R";
            fonts = "/F4 << /Type /Font /Subtype /Type3 /FontBBox [0 0 100 100] "
                    "/FontMatrix [0.01 0 0 0.01 0 0] /CharProcs << /G1 " + proc +
                    " >> /Encoding << /Type /Encoding /Differences [65 /G1] >> "
                    "/FirstChar 65 /LastChar 65 /Widths [1000] /Resources << >> >>";
            break;
        }
        case Case::MissingFont:
            fonts = "/F1 << /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>";
            break;
        case Case::UnknownSubtype:
            fonts = "/Odd << /Type /Font /Subtype /Unknown /BaseFont /Helvetica >>";
            break;
        case Case::MalformedTrueType:
            fonts = "/Broken << /Type /Font /Subtype /TrueType /BaseFont /ArialMT >>";
            break;
    }

    const std::string tint = expected ? ".65 scn" : "1 scn";
    const std::string spotRect = "q /Over gs /W cs " + tint + " 8 8 24 16 re f Q\n";
    const std::string process = "0 .4 0 0 k 8 104 24 16 re f\n";
    const std::string strokeTint = ".8 SCN";

    switch (c) {
        case Case::UnusedFont:
        case Case::UnusedType3:
        case Case::UnknownSubtype:
        case Case::MalformedTrueType:
            text = "";
            break;
        case Case::Type1Process:
        case Case::TrueTypeProcess:
        case Case::Type0Process:
            text = "0 0 0 1 k BT /F" + std::string(c == Case::Type1Process ? "1" :
                                        c == Case::TrueTypeProcess ? "2" : "3") +
                   " 12 Tf 12 60 Td " +
                   (c == Case::Type0Process ? std::string("<0024002500260027> Tj") : std::string("(Text) Tj")) +
                   " ET\n";
            break;
        case Case::SpotText:
            text = "/W cs " + tint + " BT /F1 12 Tf 12 60 Td (Text) Tj ET\n";
            break;
        case Case::RenderModes:
            text = "/W cs " + tint + " /W CS " + strokeTint + " 2 w\n" +
                   "BT /F1 12 Tf 12 88 Td 0 Tr (Fill) Tj ET\n" +
                   "BT /F1 12 Tf 12 72 Td 1 Tr (Stroke) Tj ET\n" +
                   "BT /F1 12 Tf 12 56 Td 2 Tr (Both) Tj ET\n" +
                   "BT /F1 12 Tf 12 40 Td 3 Tr (Hide) Tj ET\n";
            break;
        case Case::ClipModes:
            for (int mode = 4; mode <= 7; ++mode) {
                text += "q /W cs " + tint + " /W CS .8 SCN 1 w BT /F1 12 Tf " +
                    std::to_string(mode) + " Tr 12 " + std::to_string(120 - mode * 12) +
                    " Td (Clip) Tj ET 0 0 0 .3 k 0 0 128 128 re f Q\n";
            }
            break;
        case Case::TextState:
            text = "q /W cs " + tint + " /W CS .8 SCN 1 w BT /F1 10 Tf "
                "2 Tr 1 Tc 2 Tw 90 Tz 12 TL 1 Ts 1 0 0 1 8 92 Tm "
                "[(A) -20 (B)] TJ (C) ' 2 1 (D) \" 0 -12 TD (E) Tj T* (F) Tj ET Q\n";
            break;
        case Case::Type3Inherited:
        case Case::Type3Explicit:
            text = "/W cs " + tint + " BT /F4 60 Tf 12 60 Td (A) Tj ET\n";
            break;
        case Case::MissingFont:
            text = "/W cs " + tint + " BT /Nope 12 Tf 12 60 Td (A) Tj ET\n";
            break;
    }

    const std::string content = spotRect + process + text;
    const std::string resources = "/ColorSpace << /W " + tt::sepCs("PANTONE 485 C", "0 .9 .8 0") +
        " >> /Font << " + fonts + " >> /ExtGState << /Over << /OP true /op true /OPM 1 /ca .9 /CA .9 >> >>";
    pdf.page(content, resources, "/MediaBox [0 0 128 128]");
    if (c == Case::TextState) {
        // Move resources to /Pages and keep the page's content unchanged.
        auto& page = pdf.objs[pdf.kids.front() - 1];
        const auto pos = page.find("/Resources");
        page.replace(pos, std::string("/Resources << " + resources + " >>").size(), "");
        // MiniPdf writes /Pages on build; put resources on that node afterward
        // by reserving an inherited intermediate /Pages with one child.
        const int parent = pdf.add("<< /Type /Pages /Parent 1 0 R /Resources << " + resources +
                                   " >> /Kids [" + std::to_string(pdf.kids.front()) + " 0 R] /Count 1 >>");
        auto& actualPage = pdf.objs[pdf.kids.front() - 1];
        actualPage.replace(actualPage.find("/Parent 1 0 R"), 13, "/Parent " + std::to_string(parent) + " 0 R");
        pdf.kids.front() = parent;
    }
    return {pdf.build(), std::string()};
}

// Convenience: both source and authored-expected in one call.
inline FontFixture makeFontFixture(Case c, const std::string& ttf) {
    auto source = makeFontFixture(c, ttf, false);
    auto expected = makeFontFixture(c, ttf, true);
    return {source.source, expected.source};
}

} // namespace oe3b
