// File > Crop Pages... and OverlaysSection > Crop Pages...:
// Acrobat DC-style CropBox margin cropping with page range, even/odd filter,
// preview, validation, verification, and background execution with cancellation.

#include "MainWindow.h"

#include "PageBoxes.h"
#include "PdfSeparationEngine.h"
#include "ui/dialogs/CropPagesDialog.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QtConcurrent/QtConcurrent>

#include <vector>

namespace {

bool buildCropChanges(const std::vector<pdffix::PageGeometry>& geometries,
                      const librexpress::ui::CropPagesDialog::Result& req,
                      std::vector<pdffix::BoxChange>* out,
                      QString* error) {
    out->clear();
    if (req.targetPages.empty()) {
        if (error) *error = QObject::tr("The selected page range and even/odd filter match no pages.");
        return false;
    }
    for (int pageIndex : req.targetPages) {
        if (pageIndex < 0 || pageIndex >= static_cast<int>(geometries.size()) ||
            !geometries[pageIndex].available) {
            if (error) *error = QObject::tr("Page geometry is unavailable for page %1.").arg(pageIndex + 1);
            return false;
        }
        const auto& g = geometries[pageIndex];
        pdffix::BoxChange change;
        change.pageIndex = pageIndex;
        change.setCrop = true;
        change.crop[0] = static_cast<float>(req.marginsPt.left);
        change.crop[1] = static_cast<float>(req.marginsPt.top);
        change.crop[2] = static_cast<float>(g.cropWidthPt - req.marginsPt.right);
        change.crop[3] = static_cast<float>(g.cropHeightPt - req.marginsPt.bottom);
        if (!pdffix::validPageBox(change.crop)) {
            if (error) *error = QObject::tr("Crop margins leave no printable page area (page %1).").arg(pageIndex + 1);
            return false;
        }
        constexpr float kEps = 0.025f;
        if (change.crop[0] < g.media[0] - kEps || change.crop[1] < g.media[1] - kEps ||
            change.crop[2] > g.media[2] + kEps || change.crop[3] > g.media[3] + kEps) {
            if (error) *error = QObject::tr("CropBox falls outside the page's MediaBox (page %1).").arg(pageIndex + 1);
            return false;
        }
        out->push_back(change);
    }
    return true;
}

}  // namespace

void MainWindow::cropPagesRequested() { cropPages(); }

void MainWindow::cropPages() {
    if (referenceInTheWay()) return;
    if (currentPath_.isEmpty() || busy_ || replaceBusy_ || docBusy_ || fixupBusy_ ||
        inPlaceSaving_ || !havePage_ || !haveGeometry_ || !geometry_.available) {
        showStatusMessage(tr("Wait for the PDF page and its boxes to load."), 4000);
        return;
    }

    const std::string inPath = currentPath_.toUtf8().toStdString();
    pdffix::PdfSeparationEngine reader;
    std::string loadError;
    if (!reader.loadDocument(inPath, &loadError)) {
        QMessageBox::warning(this, tr("Crop Pages"),
                             loadError.empty() ? tr("Could not open the PDF for cropping.")
                                               : QString::fromStdString(loadError));
        return;
    }
    const int pageCount = reader.pageCount();
    std::vector<pdffix::PageGeometry> geometries;
    geometries.reserve(pageCount);
    for (int i = 0; i < pageCount; ++i) {
        pdffix::PageGeometry g;
        std::string geomErr;
        if (!reader.pageGeometry(i, &g, &geomErr)) {
            g.available = false;
        }
        geometries.push_back(std::move(g));
    }

    // Preview provider: reuse the currently displayed page image when possible,
    // otherwise render a low-DPI thumbnail on demand from the local reader.
    QImage currentPreviewImage;
    if (page_.widthPx > 0 && page_.heightPx > 0) {
        QImage image(page_.widthPx, page_.heightPx, QImage::Format_RGBA8888);
        if (!image.isNull() &&
            pdffix::compositeRgba(page_,
                                  pdffix::makePlateStyles(page_, std::vector<pdffix::PlateState>(page_.planes.size())),
                                  compositeOptions(), image.bits(), static_cast<size_t>(image.bytesPerLine()))) {
            currentPreviewImage = image;
        }
    }

    auto previewProvider = [&reader, currentPreviewImage, shownPage = pageIndex_,
                            opts = compositeOptions()](int pageIdx) -> QImage {
        if (pageIdx == shownPage && !currentPreviewImage.isNull()) {
            return currentPreviewImage;
        }
        pdffix::PageSeparation rendered;
        std::string err;
        if (!reader.extractPage(pageIdx, 420, &rendered, &err, false, pdffix::RenderUsage::View) ||
            rendered.widthPx <= 0 || rendered.heightPx <= 0) {
            return QImage();
        }
        QImage image(rendered.widthPx, rendered.heightPx, QImage::Format_RGBA8888);
        if (image.isNull()) return QImage();
        if (!pdffix::compositeRgba(rendered,
                                   pdffix::makePlateStyles(rendered, std::vector<pdffix::PlateState>(rendered.planes.size())),
                                   opts, image.bits(), static_cast<size_t>(image.bytesPerLine()))) {
            return QImage();
        }
        return image;
    };

    librexpress::ui::CropPagesDialog dialog(pageCount, pageIndex_, geometries, previewProvider, true, this);
    if (dialog.exec() != QDialog::Accepted) return;

    const auto req = dialog.result();
    std::vector<pdffix::BoxChange> changes;
    QString validationError;
    if (!buildCropChanges(geometries, req, &changes, &validationError)) {
        QMessageBox::warning(this, tr("Invalid crop"), validationError);
        return;
    }

    if (req.updateThisFile) {
        InPlaceJob job;
        job.changes << (changes.size() == 1
                            ? tr("CropBox of page %1").arg(changes.front().pageIndex + 1)
                            : tr("CropBox of %1 pages").arg(static_cast<int>(changes.size())));
        job.write = [changes](const std::string& input, const QString& folder,
                              const pdffix::CancellationToken& cancel) {
            InPlaceResult result;
            result.staged = QDir(folder).filePath(QStringLiteral("cropped.pdf"));
            result.ok = pdffix::writePageBoxes(input, result.staged.toUtf8().toStdString(),
                                               changes, cancel, nullptr, nullptr, nullptr, &result.error);
            return result;
        };
        startInPlaceSave(std::move(job));
        return;
    }

    const QString output = QFileDialog::getSaveFileName(
        this, tr("Save cropped PDF as a new file"),
        QDir(QFileInfo(currentPath_).absolutePath()).filePath(
            QFileInfo(currentPath_).completeBaseName() + QStringLiteral("_cropped.pdf")),
        tr("PDF files (*.pdf)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (output.isEmpty()) return;
    if (QFileInfo::exists(output)) {
        QMessageBox::warning(this, tr("Output exists"),
                             tr("Choose a new filename; existing files cannot be replaced."));
        return;
    }

    // Run crop rewrite off the GUI thread; the progress dialog's Cancel stops it.
    fixupBusy_ = true;
    const std::string outPath = output.toUtf8().toStdString();
    cropCancel_ = pdffix::CancellationSource{};
    auto* progress = new QProgressDialog(tr("Writing and checking %1…").arg(QFileInfo(output).fileName()),
                                         tr("Cancel"), 0, 0, this);
    cropProgress_ = progress;
    progress->setWindowModality(Qt::WindowModal);
    connect(progress, &QProgressDialog::canceled, this, [this] { cropCancel_.requestCancel(); });
    progress->show();
    setCursor(Qt::WaitCursor);
    showStatusMessage(tr("Cropping pages..."), 0);
    fixupWatcher_.setFuture(QtConcurrent::run([inPath, outPath, changes, output, cancel = cropCancel_.token()]() {
        FixupTaskResult res;
        res.kind = FixupTaskResult::Kind::WriteBoxes;
        res.outPath = output;
        res.ok = pdffix::writePageBoxes(inPath, outPath, changes, cancel,
                                        nullptr, nullptr, nullptr, &res.error);
        return res;
    }));
}
