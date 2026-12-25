#pragma once

#include <QColor>
#include <QString>

namespace librexpress::ui::overlay_colors {

// Semantic prepress overlay colors. These are intentionally fixed and
// independent of the application UI theme so page-box, die-line, wireframe,
// and selection indicators remain consistent across Light and Dark themes.

// Page box outlines (Media, Crop, Bleed, Trim, Art)
inline const QColor kMediaBox(QStringLiteral("#ed6a5a"));
inline const QColor kCropBox(QStringLiteral("#ffa62b"));
inline const QColor kBleedBox(QStringLiteral("#199ae0"));
inline const QColor kTrimBox(QStringLiteral("#1aa864"));
inline const QColor kArtBox(QStringLiteral("#9b58bf"));

// Prepress guides
inline const QColor kSafeMargin(QStringLiteral("#e0608e"));
inline const QColor kTechnicalSpot(QStringLiteral("#ec2990"));

// Differences between the open PDF and a reference
inline const QColor kCompareArea(QStringLiteral("#e4002b"));

// Barcodes that were found, and the marked area
inline const QColor kBarcode(QStringLiteral("#7a3ff2"));

// Wireframe object kind outlines
inline const QColor kWireframePath(QStringLiteral("#188b54"));
inline const QColor kWireframeText(QStringLiteral("#2c70cf"));
inline const QColor kWireframeShading(QStringLiteral("#993399"));

// Interactive page highlights
inline const QColor kHoverOutline(0xff, 0xd5, 0x4a);
inline const QColor kSelectionOutline(0x1e, 0x90, 0xff);
inline const QColor kSelectionFill(0x1e, 0x90, 0xff, 40);
inline const QColor kImageHighlightOutline(0x00, 0xb4, 0xd8);
inline const QColor kImageHighlightFill(0x00, 0xb4, 0xd8, 36);
inline const QColor kPageShadow(0, 0, 0, 90);

// Bleed preview viewer dialog
inline const QColor kBleedPreviewTrim(0xd5, 0x2a, 0x1e);
inline const QColor kBleedPreviewBleed(0x1e, 0x90, 0xff);

}  // namespace librexpress::ui::overlay_colors
