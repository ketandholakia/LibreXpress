// File > Step and repeat: what the window starts with, the new file's name, and opening the result.
// The layout and its check are in core/StepRepeat.cpp.

#include "MainWindow.h"

#include "ColorReplace.h"
#include "Fixups.h"
#include "StepRepeat.h"
#include "ui/dialogs/LabelArea.h"
#include "ui/dialogs/StepRepeatDialog.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

#include <algorithm>

namespace {
std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
}  // namespace

void MainWindow::stepAndRepeat() {
    using Dialog = librexpress::ui::StepRepeatDialog;
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (referenceInTheWay()) return;
    if (busy_ || replaceBusy_ || docBusy_ || fixupBusy_ || inPlaceSaving_ || !havePage_ || !haveGeometry_ || !geometry_.available) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (hasPendingChanges() || showingPreview_) {
        showStatusMessage(tr("Save or remove the pending changes first. The layout is made from the saved file."), 7000);
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, utf8(currentPath_), *replacementSource_)) {
        showStatusMessage(tr("The PDF was changed by another program after it was opened. Open it again first."), 7000);
        return;
    }

    Dialog::Source source;
    source.pageIndex = pageIndex_;
    source.pagePt = {geometry_.cropWidthPt, geometry_.cropHeightPt};
    if (geometry_.hasTrim)
        source.trim = QRectF(QPointF(geometry_.trim[0], geometry_.trim[1]), QPointF(geometry_.trim[2], geometry_.trim[3]));
    if (selected_.size() == 1) {
        const auto object = std::find_if(objects_.objects.begin(), objects_.objects.end(),
                                         [&](const auto& candidate) { return candidate.id == selected_.front(); });
        if (object != objects_.objects.end()) source.selected = librexpress::ui::labelOutlineOf(*object);
        if (source.selected && source.selected->isEmpty()) source.selected.reset();  // a straight line has no area
    }
    // Every ink, also those that are switched off in the Separations panel.
    QImage image(page_.widthPx, page_.heightPx, QImage::Format_RGBA8888);
    if (!image.isNull() &&
        pdffix::compositeRgba(page_, pdffix::makePlateStyles(page_, std::vector<pdffix::PlateState>(page_.planes.size())),
                              compositeOptions(), image.bits(), static_cast<size_t>(image.bytesPerLine())))
        source.page = image;

    const std::string input = utf8(currentPath_);
    source.inputPath = input;
    source.expectedStat = *replacementSource_;
    source.heightFactor = pdffix::recordedHeightFactor(input, pageIndex_);
    source.findInks = [input](const pdffix::StepRepeatOptions& options, const pdffix::CancellationToken& cancel,
                              std::vector<pdffix::LayoutInk>* inks, std::string* error) {
        return pdffix::findLayoutInks(input, options, cancel, inks, error);
    };
    source.findMultiInks = [input](const pdffix::StepRepeatOptions& options, const pdffix::CancellationToken& cancel,
                                   pdffix::LayoutInksReport* report, std::string* error) {
        return pdffix::findMultiLabelInks(input, options, cancel, report, error);
    };
    source.inspectLabel = [this](const std::string& path, int pg, Dialog::Source::LabelFileInfo* out, std::string* err) {
        pdffix::PdfSeparationEngine eng;
        if (!eng.loadDocument(path, err)) return false;
        out->pageCount = eng.pageCount();
        const int idx = std::clamp(pg, 0, std::max(0, out->pageCount - 1));
        pdffix::PageGeometry geom;
        if (eng.pageGeometry(idx, &geom, err) && geom.available) {
            out->pagePt = QSizeF(geom.cropWidthPt, geom.cropHeightPt);
            if (geom.hasTrim)
                out->trimPt = QRectF(QPointF(geom.trim[0], geom.trim[1]), QPointF(geom.trim[2], geom.trim[3]));
        }
        pdffix::PageSeparation sep;
        if (eng.extractPage(idx, 240, &sep, err)) {
            QImage img(sep.widthPx, sep.heightPx, QImage::Format_RGBA8888);
            if (!img.isNull() &&
                pdffix::compositeRgba(sep, pdffix::makePlateStyles(sep, std::vector<pdffix::PlateState>(sep.planes.size())),
                                      compositeOptions(), img.bits(), static_cast<size_t>(img.bytesPerLine())))
                out->thumbnail = img;
        }
        return true;
    };
    source.isTechnical = [profile = activeProfile_](const QString& ink) { return pdffix::isDielineSpot(utf8(ink), profile); };
    Dialog dialog(
        std::move(source),
        [input, stamp = *replacementSource_](const QString& output, const pdffix::StepRepeatOptions& options,
                                             const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                             std::string* error) {
            return pdffix::writeStepRepeat(input, utf8(output), options, &stamp, cancel, progress, nullptr, error);
        },
        [this](const pdffix::StepRepeatOptions& options) {
            const QFileInfo file(currentPath_);
            QString name = QStringLiteral("%1_%2x%3").arg(file.completeBaseName()).arg(options.columns).arg(options.rows);
            if (options.heightFactor < 1) name += QStringLiteral("_d%1").arg(options.heightFactor * 100, 0, 'f', 2);
            QString suggested = file.dir().filePath(name + QStringLiteral(".pdf"));
            for (int i = 2; QFileInfo::exists(suggested); ++i) suggested = file.dir().filePath(QStringLiteral("%1-%2.pdf").arg(name).arg(i));
            QString output = QFileDialog::getSaveFileName(QApplication::activeModalWidget(), tr("Create the Layout as a New PDF"), suggested,
                                                          tr("PDF files (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
            if (output.isEmpty()) return output;
            if (QFileInfo(output).suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) != 0) output += QStringLiteral(".pdf");
            if (!QFileInfo::exists(output)) return output;
            QMessageBox::warning(QApplication::activeModalWidget(), tr("Output exists"),
                                 tr("Choose a new filename; existing files cannot be replaced."));
            return QString();
        },
        this);
    if (dialog.exec() != QDialog::Accepted) return;
    const QString output = dialog.output();
    showStatusMessage(tr("Layout written and checked: %1").arg(QDir::toNativeSeparators(output)), 8000);
    openFiles({output});
}
