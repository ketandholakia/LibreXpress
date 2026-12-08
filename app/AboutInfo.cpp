#include "AboutInfo.h"

#include <QFile>
#include <QStringList>

namespace librexpress {

QList<Credit> thirdPartyCredits() {
    return {
        {"MuPDF", "PDF parsing, rendering, separations, color filters, barcode support (Artifex Software, Inc.)",
         "AGPL-3.0-or-later", "https://mupdf.com", false},
        {"Qt 6", "User interface (Widgets, Concurrent, PrintSupport, Core, Gui, Network, Svg)",
         "LGPL-3.0", "https://www.qt.io", false},
        {"Lucide Icons", "Embedded toolbar and menu SVG icons (v0.469.0)",
         "ISC (portions MIT)", "https://lucide.dev", false},
        {"zxing-cpp", "Barcode decoding and encoding", "Apache-2.0",
         "https://github.com/zxing-cpp/zxing-cpp", true},
        {"zint", "Barcode symbol encoder", "BSD-style (relicensed from GPL)", "https://zint.org.uk", true},
        {"HarfBuzz", "Text shaping", "Old MIT", "https://harfbuzz.github.io", true},
        {"FreeType", "Font rendering", "FreeType License", "https://freetype.org", true},
        {"Little CMS (lcms2mt)", "Color management", "MIT", "https://www.littlecms.com", true},
        {"Tesseract OCR", "Text recognition", "Apache-2.0", "https://github.com/tesseract-ocr/tesseract", true},
        {"Leptonica", "Image processing", "BSD-style", "http://www.leptonica.org", true},
        {"OpenJPEG, JBIG2Dec, libjpeg, zlib, Brotli, Gumbo, cmark-gfm, extract, MuJS",
         "Image, compression and document formats", "permissive (see the MuPDF source tree)",
         "https://mupdf.com", true},
    };
}

QString creditsHtml(const QList<Credit>& credits) {
    QString html = QStringLiteral(
        "<p>LibreXpress is built on these open-source components. "
        "Entries marked <i>bundled</i> are libraries that ship inside MuPDF.</p>"
        "<table cellspacing='0' cellpadding='4' width='100%'>"
        "<tr><th align='left'>Component</th><th align='left'>Used for</th>"
        "<th align='left'>License</th></tr>");
    for (const Credit& c : credits) {
        const QString name = c.name.toHtmlEscaped();
        html += QStringLiteral("<tr><td valign='top'><a href=\"%1\">%2</a>%3</td><td valign='top'>%4</td>"
                               "<td valign='top'>%5</td></tr>")
                    .arg(c.url.toHtmlEscaped(), name,
                         c.bundledInMuPdf ? QStringLiteral(" <i>(bundled)</i>") : QString(),
                         c.role.toHtmlEscaped(), c.license.toHtmlEscaped());
    }
    html += QStringLiteral("</table>");
    return html;
}

QString licenseText() {
    QFile file(QStringLiteral(":/librexpress/LICENSE.txt"));
    if (!file.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(file.readAll());
}

QString copyrightLine() { return QStringLiteral("Copyright © 2026 Ketan Dholakia"); }

QString projectUrl() { return QStringLiteral("https://github.com/ketandholakia/LibreXpress"); }

}  // namespace librexpress
