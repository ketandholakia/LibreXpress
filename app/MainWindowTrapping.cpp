// File > Trapping...: prepares the dialog from the open page and opens the verified output PDF.
// Planning, writing, and checking live in core/Trapping.cpp.

#include "MainWindow.h"

#include "ColorReplace.h"
#include "Fixups.h"
#include "Trapping.h"
#include "ui/dialogs/TrappingDialog.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace {
std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
}  // namespace

void MainWindow::trapping() {
    using Dialog = librexpress::ui::TrappingDialog;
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
        showStatusMessage(tr("Save or remove the pending changes first. Trapping is made from the saved file."), 7000);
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
    for (const auto& plane : page_.planes) {
        source.inks.push_back({plane.kind, plane.name, plane.rgb});
    }
    source.isTechnical = [profile = activeProfile_](const QString& ink) { return pdffix::isDielineSpot(utf8(ink), profile); };

    QImage image(page_.widthPx, page_.heightPx, QImage::Format_RGBA8888);
    if (!image.isNull() &&
        pdffix::compositeRgba(page_, pdffix::makePlateStyles(page_, std::vector<pdffix::PlateState>(page_.planes.size())),
                              compositeOptions(), image.bits(), static_cast<size_t>(image.bytesPerLine())))
        source.page = image;

    const std::string input = utf8(currentPath_);
    Dialog dialog(
        std::move(source),
        [input](const pdffix::TrappingOptions& options, const pdffix::CancellationToken& cancel,
                const std::function<void(double)>& progress, pdffix::TrappingPlan* plan, std::string* error) {
            return pdffix::planTrapping(input, options, cancel, progress, plan, error);
        },
        [input, stamp = *replacementSource_](const QString& output, const pdffix::TrappingOptions& options,
                                             const pdffix::TrappingPlan& plan, const pdffix::CancellationToken& cancel,
                                             const std::function<void(double)>& progress, std::string* error) {
            return pdffix::writeTrapping(input, utf8(output), options, plan, &stamp, cancel, progress, nullptr, error);
        },
        [this](const pdffix::TrappingOptions&) {
            const QFileInfo file(currentPath_);
            const QString base = file.completeBaseName() + QStringLiteral("_trapped");
            QString suggested = file.dir().filePath(base + QStringLiteral(".pdf"));
            for (int i = 2; QFileInfo::exists(suggested); ++i)
                suggested = file.dir().filePath(QStringLiteral("%1-%2.pdf").arg(base).arg(i));
            QString output = QFileDialog::getSaveFileName(QApplication::activeModalWidget(),
                                                          tr("Create the Trapped PDF"), suggested,
                                                          tr("PDF files (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
            if (output.isEmpty()) return output;
            if (QFileInfo(output).suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) != 0)
                output += QStringLiteral(".pdf");
            if (!QFileInfo::exists(output)) return output;
            QMessageBox::warning(QApplication::activeModalWidget(), tr("Output exists"),
                                 tr("Choose a new filename; existing files cannot be replaced."));
            return QString();
        },
        this);
    if (dialog.exec() != QDialog::Accepted) return;
    const QString output = dialog.output();
    showStatusMessage(tr("Trapping written and checked: %1").arg(QDir::toNativeSeparators(output)), 8000);
    openFiles({output});
}
