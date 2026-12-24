#include "ui/dialogs/ExportQaPresets.h"

#include "export/ExportTypes.h"

namespace librexpress::ui {
namespace {

using namespace pdffix::pexport;

QJsonObject makeOptions(TiffColorMode mode, TiffLayout layout, TiffBitDepth depth,
                        TiffCompression comp, int dpi, PageBoxKind box,
                        Polarity pol = Polarity::Positive,
                        Photometric photo = Photometric::MinIsWhite,
                        bool mirrorH = false, bool mirrorV = false,
                        SpotFoldPolicy techPolicy = SpotFoldPolicy::OmitFromComposite,
                        MissingInkPolicy missingInk = MissingInkPolicy::WriteBlankPlates,
                        bool allPages = true) {
    QJsonObject o;
    o.insert(QStringLiteral("dpi"), dpi);
    o.insert(QStringLiteral("pageBox"), static_cast<int>(box));
    o.insert(QStringLiteral("colorMode"), static_cast<int>(mode));
    o.insert(QStringLiteral("layout"), static_cast<int>(layout));
    o.insert(QStringLiteral("bitDepth"), static_cast<int>(depth));
    o.insert(QStringLiteral("threshold"), 50);
    o.insert(QStringLiteral("compression"), static_cast<int>(comp));
    o.insert(QStringLiteral("container"), static_cast<int>(TiffContainer::Auto));
    o.insert(QStringLiteral("strategy"), static_cast<int>(RenderStrategy::Automatic));
    o.insert(QStringLiteral("photometric"), static_cast<int>(photo));
    o.insert(QStringLiteral("polarity"), static_cast<int>(pol));
    o.insert(QStringLiteral("mirrorH"), mirrorH);
    o.insert(QStringLiteral("mirrorV"), mirrorV);
    o.insert(QStringLiteral("antialias"), true);
    o.insert(QStringLiteral("missingInk"), static_cast<int>(missingInk));
    o.insert(QStringLiteral("technicalInks"), static_cast<int>(techPolicy));
    o.insert(QStringLiteral("allPages"), allPages);
    return o;
}

}  // namespace

const std::vector<QaExportPreset>& builtInQaExportPresets() {
    static const std::vector<QaExportPreset> presets = {
        {QStringLiteral("QA-01"), QStringLiteral("CMYK 8-bit LZW"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI. Compare composite CMYK appearance against the viewer."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop)},
        {QStringLiteral("QA-02"), QStringLiteral("RGB 8-bit LZW"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite RGB 8-bit LZW at 300 DPI (direct render, not soft proof). Verify RGB dimensions and colours."),
         makeOptions(TiffColorMode::CompositeRgb, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop)},
        {QStringLiteral("QA-03"), QStringLiteral("Gray 8-bit LZW"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite Grayscale 8-bit LZW at 300 DPI. Verify 1-channel 8-bit grayscale TIFF."),
         makeOptions(TiffColorMode::Gray, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop)},
        {QStringLiteral("QA-04"), QStringLiteral("Gray 1-bit Group 4"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite Grayscale 1-bit thresholded (50%, not screened) CCITT G4 with FillOrder=1."),
         makeOptions(TiffColorMode::Gray, TiffLayout::SingleFile, TiffBitDepth::Bits1, TiffCompression::CcittG4, 300, PageBoxKind::Crop)},
        {QStringLiteral("QA-05"), QStringLiteral("Process and Spot Plates"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Separation 8-bit LZW positive plates. Compare each process and spot plate against viewer separations."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop, Polarity::Positive)},
        {QStringLiteral("QA-06"), QStringLiteral("Separation G4 Positive"),
         QStringLiteral("phase8/p8_cmyk_steps.pdf"),
         QStringLiteral("Separation 1-bit thresholded (50%, not screened) CCITT G4 positive plates with FillOrder=1."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits1, TiffCompression::CcittG4, 300, PageBoxKind::Crop, Polarity::Positive)},
        {QStringLiteral("QA-07"), QStringLiteral("Separation 8-bit Negative"),
         QStringLiteral("phase8/p8_cmyk_steps.pdf"),
         QStringLiteral("Separation 8-bit LZW negative plates. Verify inverted ink coverage (0% ink -> 255 solid)."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop, Polarity::Negative)},
        {QStringLiteral("QA-08"), QStringLiteral("Separation G4 Negative"),
         QStringLiteral("phase8/p8_cmyk_steps.pdf"),
         QStringLiteral("Verify thresholded 1-bit negative plates (FillOrder=1), including uniform inverted blank output for missing inks."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits1, TiffCompression::CcittG4, 300, PageBoxKind::Crop, Polarity::Negative)},
        {QStringLiteral("QA-09"), QStringLiteral("Horizontal Mirror"),
         QStringLiteral("phase8/p8_text.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI (TrimBox) with horizontal mirror. Verify text is mirrored left-to-right."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Trim, Polarity::Positive, Photometric::MinIsWhite, true, false)},
        {QStringLiteral("QA-10"), QStringLiteral("Vertical Mirror"),
         QStringLiteral("phase8/p8_text.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI (TrimBox) with vertical mirror. Verify text is mirrored top-to-bottom."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Trim, Polarity::Positive, Photometric::MinIsWhite, false, true)},
        {QStringLiteral("QA-11"), QStringLiteral("Both Mirrors"),
         QStringLiteral("phase8/p8_text.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI (TrimBox) with both horizontal and vertical mirror (180-deg flip)."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Trim, Polarity::Positive, Photometric::MinIsWhite, true, true)},
        {QStringLiteral("QA-12"), QStringLiteral("TrimBox Reference"),
         QStringLiteral("page_boxes_phase2.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI using TrimBox. Compare dimensions against QA-13 BleedBox."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Trim)},
        {QStringLiteral("QA-13"), QStringLiteral("BleedBox Reference"),
         QStringLiteral("page_boxes_phase2.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI using BleedBox. Verify larger bleed dimensions than QA-12 TrimBox."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Bleed)},
        {QStringLiteral("QA-14"), QStringLiteral("High Resolution Reference"),
         QStringLiteral("page_boxes_phase2.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 600 DPI using TrimBox. Verify 2x pixel dimensions vs QA-12."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 600, PageBoxKind::Trim)},
        {QStringLiteral("QA-15"), QStringLiteral("Technical Ink Omission"),
         QStringLiteral("phase8/p8_spot.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW omitting technical inks (White/Varnish/DieCut). Verify technical_omitted warning and clean composite."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop, Polarity::Positive, Photometric::MinIsWhite, false, false, SpotFoldPolicy::OmitFromComposite)},
        {QStringLiteral("QA-16"), QStringLiteral("Technical Ink Folding"),
         QStringLiteral("phase8/p8_spot.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW folding technical inks. Owner must explicitly acknowledge the technical-ink warning before export."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop, Polarity::Positive, Photometric::MinIsWhite, false, false, SpotFoldPolicy::FoldIntoComposite)},
        {QStringLiteral("QA-17"), QStringLiteral("Technical Spot Plates"),
         QStringLiteral("phase8/p8_spot.pdf"),
         QStringLiteral("Separation 8-bit LZW. Manually select only the technical inks (White/Varnish/DieCut) in the ink table to verify independent plates."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop, Polarity::Positive)},
        {QStringLiteral("QA-18"), QStringLiteral("Cancellation Stress Test"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 1200 DPI (subject to planner limits). Click Cancel during rendering; verify Cancelled status and zero published files."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 1200, PageBoxKind::Crop)},
        {QStringLiteral("QA-19"), QStringLiteral("Missing Plate Negative"),
         QStringLiteral("qr5b_missing_plate_2page.pdf"),
         QStringLiteral("Separation 1-bit G4 Negative with WriteBlankPlates. On a 2-page PDF where DieCut is absent on page 2, verify page 2 blank plate is solid negative."),
         makeOptions(TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits1, TiffCompression::CcittG4, 300, PageBoxKind::Crop, Polarity::Negative, Photometric::MinIsWhite, false, false, SpotFoldPolicy::OmitFromComposite, MissingInkPolicy::WriteBlankPlates)},
        {QStringLiteral("QA-20"), QStringLiteral("Destination Collision Test"),
         QStringLiteral("cmyk_spot_test.pdf"),
         QStringLiteral("Composite CMYK 8-bit LZW at 300 DPI. Export once, then repeat to the exact same destination; verify existing file is never overwritten."),
         makeOptions(TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, 300, PageBoxKind::Crop)},
    };
    return presets;
}

const QaExportPreset* findBuiltInQaExportPreset(const QString& id) {
    for (const auto& p : builtInQaExportPresets()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

bool isBuiltInQaPresetName(const QString& name) {
    const QString trimmed = name.trimmed();
    for (const auto& p : builtInQaExportPresets()) {
        if (trimmed.compare(p.id, Qt::CaseInsensitive) == 0 ||
            trimmed.startsWith(p.id + QStringLiteral(" "), Qt::CaseInsensitive) ||
            trimmed.startsWith(p.id + QStringLiteral("—"), Qt::CaseInsensitive)) {
            return true;
        }
    }
    return trimmed.compare(QStringLiteral("Built-in QA Presets (Read-Only)"), Qt::CaseInsensitive) == 0;
}

}  // namespace librexpress::ui
