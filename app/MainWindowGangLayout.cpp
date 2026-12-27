// File > Gang labels: what the window starts with, the new file's name, and opening the result.
// The layout and its check are in core/GangLayout.cpp and core/GangLayoutPdf.cpp.

#include "MainWindow.h"

#include "ColorReplace.h"
#include "Fixups.h"
#include "GangLayout.h"
#include "ui/dialogs/GangLayoutDialog.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

#include <algorithm>

namespace {
std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
}  // namespace

void MainWindow::gangLabels() {
    using Dialog = librexpress::ui::GangLayoutDialog;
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
        showStatusMessage(tr("Save or remove the pending changes first. The layout is made from the saved file."), 7000);
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, utf8(currentPath_), *replacementSource_)) {
        showStatusMessage(tr("The PDF was changed by another program after it was opened. Open it again first."), 7000);
        return;
    }

    const std::string input = utf8(currentPath_);
    Dialog::Source source;
    source.inputPath = input;
    source.pageIndex = pageIndex_;
    source.expectedStat = *replacementSource_;
    if (selected_.size() == 1) {
        const auto object = std::find_if(objects_.objects.begin(), objects_.objects.end(),
                                         [&](const auto& candidate) { return candidate.id == selected_.front(); });
        if (object != objects_.objects.end()) source.selected = librexpress::ui::labelOutlineOf(*object);
        if (source.selected && source.selected->isEmpty()) source.selected.reset();  // a straight line has no area
    }
    // Without the display profile, which belongs to this thread. Good enough to recognise a label.
    source.inspect = [composite = compositeOptions()](const std::string& path, int page, librexpress::ui::LabelFileInfo* out,
                                                      std::string* error) {
        return librexpress::ui::inspectLabelFile(path, page, composite, out, error);
    };
    source.findInks = [input](const pdffix::GangOptions& options, const pdffix::CancellationToken& cancel,
                              pdffix::LayoutInksReport* report, std::string* error) {
        pdffix::StepRepeatOptions labels;
        for (const auto& label : options.labels) labels.labels.push_back(label.source);
        labels.bleedPt = options.bleedPt;
        return pdffix::findMultiLabelInks(input, labels, cancel, report, error);
    };
    source.isTechnical = [profile = activeProfile_](const QString& ink) { return pdffix::isDielineSpot(utf8(ink), profile); };
    source.chooseFiles = [this] {
        return QFileDialog::getOpenFileNames(QApplication::activeModalWidget(), tr("Add Labels"),
                                             QFileInfo(currentPath_).absolutePath(), tr("PDF files (*.pdf)"));
    };
    Dialog dialog(
        std::move(source),
        [input, stamp = *replacementSource_](const QString& output, const pdffix::GangOptions& options,
                                             const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                             std::string* error) {
            return pdffix::writeGangLayout(input, utf8(output), options, &stamp, cancel, progress, nullptr, error);
        },
        [this] {
            const QFileInfo file(currentPath_);
            const QString name = file.completeBaseName() + QStringLiteral("_gang");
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
