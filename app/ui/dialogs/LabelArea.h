#pragma once

// Shared label-area helpers used by Step and repeat and White plate.

#include "ObjectModel.h"

#include <QRectF>
#include <QSizeF>

#include <optional>

namespace librexpress::ui {

/** The path outline of a page object (without stroke width, which lies half outside a cut line). */
QRectF labelOutlineOf(const pdffix::PageObject& object);

/** Returns TrimBox only when it is meaningfully smaller than the visible page (STEP_REPEAT_SPEC.md 5.1.2). */
std::optional<QRectF> suggestedTrimBox(const std::optional<QRectF>& trim, const QSizeF& pagePt);

}  // namespace librexpress::ui
