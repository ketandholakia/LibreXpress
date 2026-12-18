#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>

#include <cstdio>

#include "ExportController.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/ExportForPrintDialog.h"
#include "ui/dialogs/ExportQaPresets.h"
#include "ui/theme/ThemeManager.h"

namespace {

int failures = 0;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); ++failures; } } while (0)

template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs = 30000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 25);
        if (predicate()) return true;
    }
    return predicate();
}

}  // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("LibreXpressExportTest"));
    QApplication::setApplicationName(QStringLiteral("ExportDialogTest"));
    QSettings().clear();
    QSettings().setValue(QStringLiteral("printExport/presets/Test preset"),
                         QJsonDocument(QJsonObject{{QStringLiteral("dpi"), 450}}).toJson(QJsonDocument::Compact));

    const QString sourcePath = QDir(QStringLiteral(PDFFIX_TESTDATA_DIR))
                                   .filePath(QStringLiteral("cmyk_spot_test.pdf"));
    pdffix::GenerationCounter generations;
    librexpress::ui::ExportForPrintDialog::Sources sources;
    sources.original.kind = pdffix::pexport::SourceKind::OriginalPdf;
    sources.original.path = sourcePath.toUtf8().toStdString();
    sources.original.generation = generations.current();
    sources.currentPageIndex = 0;

    QTemporaryDir output;
    CHECK(output.isValid());

    {
        pdffix::GenerationCounter staleGeneration;
        ExportController staleController(&staleGeneration);
        auto staleSource = sources.original;
        staleSource.generation = staleGeneration.current();
        bool staleFinished = false;
        ExportController::Inspection staleResult;
        QObject::connect(&staleController, &ExportController::inspectionFinished, &app,
                         [&](const ExportController::Inspection& result) {
            staleResult = result;
            staleFinished = true;
        });
        staleController.inspect(staleSource);
        CHECK(waitFor([&] { return staleFinished; }));
        CHECK(staleResult.ok);
        staleGeneration.bump();
        CHECK(!staleController.inspectionCurrent());
        CHECK(!staleController.startExport(pdffix::pexport::ExportSettings{}));
        staleController.cancelAndWait();
    }

    {
        librexpress::ui::ExportForPrintDialog dialog(sources, &generations);
        for (auto* edit : dialog.findChildren<QLineEdit*>())
            if (edit->accessibleName() == QStringLiteral("Output folder"))
                edit->setText(output.path());
        CHECK(dialog.objectName() == QStringLiteral("exportForPrintDialog"));
        CHECK(dialog.findChild<QComboBox*>(QStringLiteral("exportSource")) != nullptr);
        CHECK(dialog.findChild<QComboBox*>(QStringLiteral("exportSource"))->count() == 1);
        auto* colorMode = dialog.findChild<QComboBox*>(QStringLiteral("exportColorMode"));
        auto* bitDepth = dialog.findChild<QComboBox*>(QStringLiteral("exportBitDepth"));
        CHECK(colorMode && colorMode->count() == 4);
        CHECK(bitDepth && bitDepth->count() == 2);
        for (int i = 0; colorMode && i < colorMode->count(); ++i)
            CHECK(!colorMode->itemText(i).contains(QStringLiteral("EPS"), Qt::CaseInsensitive) &&
                  !colorMode->itemText(i).contains(QStringLiteral("PostScript"), Qt::CaseInsensitive));
        CHECK(dialog.findChild<QSpinBox*>(QStringLiteral("exportThreshold"))->toolTip()
                  .contains(QStringLiteral("No screening")));
        CHECK(dialog.findChild<QComboBox*>(QStringLiteral("exportPreset"))->count() >= 1);
        auto* preset = dialog.findChild<QComboBox*>(QStringLiteral("exportPreset"));
        preset->setCurrentText(QStringLiteral("Test preset"));
        CHECK(dialog.findChild<QSpinBox*>(QStringLiteral("exportDpi"))->value() == 450);
        CHECK(dialog.findChild<QPushButton*>(QStringLiteral("exportSubmit")) != nullptr);
        CHECK(waitFor([&] {
            const auto* controller = dialog.findChild<ExportController*>();
            return controller && controller->inspection() && controller->inspection()->ok;
        }));
        auto* controller = dialog.findChild<ExportController*>();
        CHECK(controller && controller->inspection() && controller->inspection()->facts.pageCount > 0);
        CHECK(dialog.findChild<QComboBox*>(QStringLiteral("exportSource"))->isEnabled());
        CHECK(dialog.findChild<QTableWidget*>(QStringLiteral("exportInkTable"))->rowCount() >= 4);
        CHECK(!dialog.findChild<QLabel*>(QStringLiteral("exportResultHeading"))->isVisible());
        auto* exportSubmit = dialog.findChild<QPushButton*>(QStringLiteral("exportSubmit"));
        CHECK(exportSubmit != nullptr);
        if (exportSubmit && !exportSubmit->isEnabled()) {
            for (const auto* label : dialog.findChildren<QLabel*>())
                std::fprintf(stderr, "export dialog label: %s\n", label->text().toUtf8().constData());
        }
        CHECK(exportSubmit && exportSubmit->isEnabled());

        // Scenario C (QR-5A): Gray 1-bit UI controls, G4 availability, RGB/CMYK reset to Bits8, and preset rejection
        auto* threshold = dialog.findChild<QSpinBox*>(QStringLiteral("exportThreshold"));
        QComboBox* photo = nullptr;
        QComboBox* polarity = nullptr;
        for (auto* cb : dialog.findChildren<QComboBox*>()) {
            if (cb->accessibleName() == QStringLiteral("TIFF photometric interpretation")) photo = cb;
            else if (cb->accessibleName() == QStringLiteral("Plate polarity")) polarity = cb;
        }
        auto* comp = dialog.findChild<QComboBox*>(QStringLiteral("exportCompression"));
        const int grayIdx = colorMode->findData(static_cast<int>(pdffix::pexport::TiffColorMode::Gray));
        const int rgbIdx = colorMode->findData(static_cast<int>(pdffix::pexport::TiffColorMode::CompositeRgb));
        const int cmykIdx = colorMode->findData(static_cast<int>(pdffix::pexport::TiffColorMode::CompositeCmyk));
        const int bits1Idx = bitDepth->findData(static_cast<int>(pdffix::pexport::TiffBitDepth::Bits1));
        CHECK(grayIdx >= 0 && rgbIdx >= 0 && cmykIdx >= 0 && bits1Idx >= 0);

        colorMode->setCurrentIndex(grayIdx);
        CHECK(!bitDepth->isHidden());
        bitDepth->setCurrentIndex(bits1Idx);
        CHECK(threshold && !threshold->isHidden());
        CHECK(photo && !photo->isHidden());
        CHECK(polarity && polarity->isHidden());
        CHECK(comp && comp->findData(static_cast<int>(pdffix::pexport::TiffCompression::CcittG4)) >= 0);

        // Switching to Composite RGB or CMYK resets bitDepth to Bits8 and hides G4
        colorMode->setCurrentIndex(rgbIdx);
        CHECK(static_cast<pdffix::pexport::TiffBitDepth>(bitDepth->currentData().toInt()) ==
              pdffix::pexport::TiffBitDepth::Bits8);
        CHECK(comp->findData(static_cast<int>(pdffix::pexport::TiffCompression::CcittG4)) < 0);
        colorMode->setCurrentIndex(grayIdx);
        bitDepth->setCurrentIndex(bits1Idx);
        colorMode->setCurrentIndex(cmykIdx);
        CHECK(static_cast<pdffix::pexport::TiffBitDepth>(bitDepth->currentData().toInt()) ==
              pdffix::pexport::TiffBitDepth::Bits8);

        // Unsupported preset combinations are explicitly rejected (never silently changed)
        pdffix::pexport::ExportSettings badRgb1;
        badRgb1.source = sources.original;
        badRgb1.colorMode = pdffix::pexport::TiffColorMode::CompositeRgb;
        badRgb1.bitDepth = pdffix::pexport::TiffBitDepth::Bits1;
        badRgb1.destination.folder = output.path().toUtf8().toStdString();
        badRgb1.destination.baseName = "bad-rgb1";
        CHECK(!pdffix::pexport::checkBackendCapabilities(badRgb1).empty());

        // QR-5B: Built-in QA preset catalog, read-only guards, modified indicator, and QA-16 ack reset
        const auto& qaPresets = librexpress::ui::builtInQaExportPresets();
        CHECK(qaPresets.size() == 20);
        QSet<QString> seenIds;
        for (const auto& qa : qaPresets) {
            CHECK(!qa.id.isEmpty() && !seenIds.contains(qa.id));
            seenIds.insert(qa.id);
            CHECK(!qa.name.isEmpty() && !qa.fixture.isEmpty() && !qa.description.isEmpty());
            CHECK(!qa.options.contains(QStringLiteral("acknowledgeTechnicalInkFold")));
            CHECK(!qa.options.contains(QStringLiteral("acknowledgedTechnicalFoldKey")));
            CHECK(librexpress::ui::isBuiltInQaPresetName(qa.id));
            const int idx = preset->findData(QStringLiteral("qa:") + qa.id);
            CHECK(idx > 0);
            preset->setCurrentIndex(idx);
            CHECK(dialog.findChild<QLabel*>(QStringLiteral("exportPresetDescription"))->text().contains(qa.id));
        }
        QPushButton* deleteBtn = nullptr;
        for (auto* btn : dialog.findChildren<QPushButton*>()) {
            if (btn->text() == QStringLiteral("Delete")) deleteBtn = btn;
        }
        CHECK(deleteBtn && !deleteBtn->isEnabled());
        // Verify QA-04 -> QA-01 resets Bits8, QA-09/10/11 mirror, QA-12/13/14 Trim vs Bleed vs 600 DPI
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-04")));
        CHECK(static_cast<pdffix::pexport::TiffColorMode>(colorMode->currentData().toInt()) == pdffix::pexport::TiffColorMode::Gray);
        CHECK(static_cast<pdffix::pexport::TiffBitDepth>(bitDepth->currentData().toInt()) == pdffix::pexport::TiffBitDepth::Bits1);
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-01")));
        CHECK(static_cast<pdffix::pexport::TiffBitDepth>(bitDepth->currentData().toInt()) == pdffix::pexport::TiffBitDepth::Bits8);
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-14")));
        CHECK(dialog.findChild<QSpinBox*>(QStringLiteral("exportDpi"))->value() == 600);
        // Modifying an option marks the preset Modified
        dialog.findChild<QSpinBox*>(QStringLiteral("exportDpi"))->setValue(450);
        CHECK(dialog.findChild<QLabel*>(QStringLiteral("exportPresetDescription"))->text().startsWith(QStringLiteral("Modified")));
        // Reloading QA-16 never restores an acknowledgement
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-16")));
        auto* ackCheck = dialog.findChild<QCheckBox*>(QStringLiteral("exportAcknowledgeTechnicalFold"));
        CHECK(ackCheck && !ackCheck->isChecked());
        ackCheck->setChecked(true);
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-01")));
        preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-16")));
        CHECK(!ackCheck->isChecked());
        const QString shotDir = qEnvironmentVariable("QR5B_SCREENSHOT_DIR");
        if (!shotDir.isEmpty()) {
            preset->setCurrentIndex(preset->findData(QStringLiteral("qa:QA-08")));
            dialog.adjustSize();
            librexpress::ui::ThemeManager::instance().setThemeMode(librexpress::ui::ThemeMode::Light, false);
            QApplication::processEvents();
            dialog.grab().save(shotDir + QStringLiteral("/qa_preset_light.png"));
            librexpress::ui::ThemeManager::instance().setThemeMode(librexpress::ui::ThemeMode::Dark, false);
            QApplication::processEvents();
            dialog.grab().save(shotDir + QStringLiteral("/qa_preset_dark.png"));
        }
    }

    // Exercise the same controller and production job/backend end-to-end. No viewer state or
    // current display raster is supplied; the job must snapshot, plan, render, verify, and publish.
    ExportController controller(&generations);
    bool inspected = false;
    QObject::connect(&controller, &ExportController::inspectionFinished, &app,
                     [&](const ExportController::Inspection& r) { inspected = r.ok; });
    controller.inspect(sources.original);
    CHECK(waitFor([&] { return inspected; }));
    if (inspected && output.isValid()) {
        pdffix::pexport::ExportSettings settings;
        settings.source = sources.original;
        settings.pages.kind = pdffix::pexport::PageScopeKind::CurrentPage;
        settings.pages.currentPageIndex = 0;
        settings.pageBox = pdffix::pexport::PageBoxKind::Crop;
        settings.dpi = 72;
        settings.colorMode = pdffix::pexport::TiffColorMode::Gray;
        settings.layout = pdffix::pexport::TiffLayout::SingleFile;
        settings.destination.folder = output.path().toUtf8().toStdString();
        settings.destination.baseName = "dialog-integration";
        bool finished = false;
        pdffix::pexport::ExportResult result;
        QObject::connect(&controller, &ExportController::exportFinished, &app,
                         [&](const pdffix::pexport::ExportResult& r) { result = r; finished = true; });
        CHECK(controller.startExport(settings));
        CHECK(waitFor([&] { return finished; }, 60000));
        CHECK(result.terminal == pdffix::pexport::ExportState::Completed);
        CHECK(result.published.size() == 1);
        CHECK(QFileInfo::exists(QString::fromUtf8(result.published.front().data(),
                                                   static_cast<int>(result.published.front().size()))));

        finished = false;
        result = {};
        settings.dpi = 1200;
        settings.destination.baseName = "dialog-cancel";
        bool cancelSent = false;
        const auto progressConnection = QObject::connect(
            &controller, &ExportController::progressUpdated, &app,
            [&](const pdffix::pexport::ExportProgress&) {
                if (!cancelSent) {
                    cancelSent = true;
                    controller.cancel();
                }
            });
        CHECK(controller.startExport(settings));
        CHECK(waitFor([&] { return finished; }, 60000));
        QObject::disconnect(progressConnection);
        CHECK(cancelSent);
        CHECK(result.terminal == pdffix::pexport::ExportState::Cancelled);
        CHECK(result.published.empty());
        CHECK(!QFileInfo::exists(output.filePath(QStringLiteral("dialog-cancel.tif"))));
    }

    if (failures) std::fprintf(stderr, "%d export dialog test(s) failed\n", failures);
    else std::puts("export_dialog_test: all passed");
    return failures ? 1 : 0;
}
