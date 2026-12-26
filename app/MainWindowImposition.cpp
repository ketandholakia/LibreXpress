// File > Imposition: what the window starts with, the new file's name, and opening the result.
// The layout and its check are in core/Imposition.cpp.

#include "MainWindow.h"

#include "ColorReplace.h"
#include "Imposition.h"
#include "ui/dialogs/ImpositionDialog.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace {
std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
}  // namespace

void MainWindow::imposition() {
    using Dialog = librexpress::ui::ImpositionDialog;
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    if (referenceInTheWay()) return;
    if (busy_ || replaceBusy_ || docBusy_ || fixupBusy_ || inPlaceSaving_ || !havePage_) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (hasPendingChanges() || showingPreview_) {
        showStatusMessage(tr("Save or remove the pending changes first. The sheets are made from the saved file."), 7000);
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, utf8(currentPath_), *replacementSource_)) {
        showStatusMessage(tr("The PDF was changed by another program after it was opened. Open it again first."), 7000);
        return;
    }

    const std::string input = utf8(currentPath_);
    Dialog::Source source;
    std::string problem;
    if (!pdffix::readImpositionPages(input, &source.pages, &problem)) {
        showStatusMessage(QString::fromStdString(problem), 7000);
        return;
    }
    // Without the display profile, which belongs to this thread. Good enough to recognise a page.
    source.thumbnail = [input](int page) {
        pdffix::PdfSeparationEngine engine;
        pdffix::PageSeparation drawn;
        std::string error;
        if (!engine.loadDocument(input, &error) || !engine.extractPage(page, 400, &drawn, &error, false, pdffix::RenderUsage::Print))
            return QImage();
        QImage image(drawn.widthPx, drawn.heightPx, QImage::Format_RGBA8888);
        if (image.isNull() ||
            !pdffix::compositeRgba(drawn, pdffix::makePlateStyles(drawn, std::vector<pdffix::PlateState>(drawn.planes.size())), {},
                                   image.bits(), static_cast<size_t>(image.bytesPerLine())))
            return QImage();
        return image;
    };
    Dialog dialog(
        std::move(source),
        [input, stamp = *replacementSource_](const QString& output, const pdffix::ImpositionOptions& options,
                                             const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                             std::string* error) {
            return pdffix::writeImposition(input, utf8(output), options, &stamp, cancel, progress, nullptr, error);
        },
        [this](const pdffix::ImpositionOptions& options) {
            const QFileInfo file(currentPath_);
            const bool booklet = options.order == pdffix::ImpositionOptions::Order::Booklet;
            const QString name = booklet ? file.completeBaseName() + QStringLiteral("_booklet")
                                         : QStringLiteral("%1_imposed_%2x%3").arg(file.completeBaseName()).arg(options.columns).arg(options.rows);
            QString suggested = file.dir().filePath(name + QStringLiteral(".pdf"));
            for (int i = 2; QFileInfo::exists(suggested); ++i) suggested = file.dir().filePath(QStringLiteral("%1-%2.pdf").arg(name).arg(i));
            QString output = QFileDialog::getSaveFileName(QApplication::activeModalWidget(), tr("Create the Sheets as a New PDF"), suggested,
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
    showStatusMessage(tr("Sheets written and checked: %1").arg(QDir::toNativeSeparators(output)), 8000);
    openFiles({output});
}
