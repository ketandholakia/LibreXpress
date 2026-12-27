#pragma once

// Shared label helpers used by Step and repeat, White plate and Gang labels.

#include "ObjectModel.h"
#include "PageGeometry.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"

#include <QImage>
#include <QRectF>
#include <QSizeF>

#include <optional>
#include <string>

namespace librexpress::ui {

/** The path outline of a page object (without stroke width, which lies half outside a cut line). */
QRectF labelOutlineOf(const pdffix::PageObject& object);

/** Returns TrimBox only when it is meaningfully smaller than the visible page (STEP_REPEAT_SPEC.md 5.1.2). */
std::optional<QRectF> suggestedTrimBox(const std::optional<QRectF>& trim, const QSizeF& pagePt);

/** What the window needs to know about one page of a label file. */
struct LabelFileInfo {
    int pageCount = 1;
    QSizeF pagePt;
    std::optional<QRectF> trimPt;
    /** The whole page, small, with every ink. */
    QImage thumbnail;
};

/** Reads one page of a label file. `pageIndex` is kept inside the file's pages. */
bool inspectLabelFile(const std::string& path, int pageIndex, const pdffix::CompositeOptions& composite, LabelFileInfo* out,
                      std::string* error);

}  // namespace librexpress::ui
