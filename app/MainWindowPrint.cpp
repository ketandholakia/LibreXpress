// File > Print...: sends pages of the shown version (Before or After) to a printer.

#include "MainWindow.h"

#include "PrintJob.h"

#include <QFileInfo>
#include <QMessageBox>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrinterInfo>
#include <QProgressDialog>
#include <QPushButton>

void MainWindow::printDocument() {
    if (!readyToPrint()) return;
    if (QPrinterInfo::availablePrinterNames().isEmpty()) {
        QMessageBox::information(this, tr("Print"), tr("No printer is installed on this computer."));
        return;
    }
    auto printer = std::make_unique<QPrinter>(QPrinter::HighResolution);
    QPrintDialog dialog(printer.get(), this);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange);
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage);
    dialog.setMinMax(1, pageCount_);
    dialog.setFromTo(1, pageCount_);
    dialog.setPrintRange(QAbstractPrintDialog::AllPages);
    if (dialog.exec() != QDialog::Accepted) return;
    startPrinting(std::move(printer));
}

bool MainWindow::readyToPrint() {
    if (printJob_ || referenceInTheWay()) return false;
    if (!haveDocument() || busy_ || replaceBusy_ || docBusy_ || fixupBusy_ || inPlaceSaving_ || !havePage_) {
        showStatusMessage(tr("Wait for document processing to finish before printing."), 4000);
        return false;
    }
    if (showingPreview_ && (previewStale_ || previewRunning_ || haveSwap_ || previewPath_.isEmpty())) {
        showStatusMessage(tr("Wait until the After view is up to date, then print."), 4000);
        return false;
    }
    return true;
}

void MainWindow::startPrinting(std::unique_ptr<QPrinter> printer) {
    if (!readyToPrint()) return;  // things may have moved on while the print dialog was open

    const QString name = QFileInfo(currentPath_).fileName();
    printer->setDocName(name);
    printer->setCreator(QStringLiteral("LibreXpress"));

    auto* progress = new QProgressDialog(tr("Preparing %1…").arg(name), tr("Cancel"), 0, 0, this);
    progress->setObjectName(QStringLiteral("printProgress"));
    progress->setWindowTitle(tr("Print"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);

    PrintJob::Source source;
    source.path = showingPreview_ ? previewPath_ : currentPath_;
    source.pages = PrintJob::chosenPages(*printer, pageCount_, pageIndex_);
    source.cmyk = cmykDisplay_;
    source.askTooLarge = [progress](int pages) {
        QMessageBox ask(QMessageBox::Question, tr("Print"),
                        pages == 1 ? tr("1 page is larger than the paper. Shrink it to fit?")
                                   : tr("%1 pages are larger than the paper. Shrink them to fit?").arg(pages),
                        QMessageBox::Cancel, progress);
        ask.setInformativeText(tr("At actual size, the parts outside the paper are cut off."));
        auto* shrink = ask.addButton(tr("Shrink to fit"), QMessageBox::AcceptRole);
        auto* actual = ask.addButton(tr("Actual size"), QMessageBox::AcceptRole);
        ask.setDefaultButton(shrink);
        ask.exec();
        if (ask.clickedButton() == shrink) return PrintJob::TooLarge::Shrink;
        if (ask.clickedButton() == actual) return PrintJob::TooLarge::ActualSize;
        return PrintJob::TooLarge::Cancel;
    };

    auto* job = new PrintJob(std::move(source), std::move(printer), this);
    printJob_ = job;
    connect(progress, &QProgressDialog::canceled, job, &PrintJob::cancel);
    connect(job, &PrintJob::progress, progress, [progress, name](int page, int total) {
        progress->setLabelText(tr("Printing %1: page %2 of %3…").arg(name).arg(page).arg(total));
        progress->setMaximum(total);
        progress->setValue(page - 1);
    });
    connect(job, &PrintJob::finished, this,
            [this, job, progress, name](PrintJob::Outcome outcome, const QString& error, const QStringList& incomplete) {
        progress->hide();
        progress->deleteLater();
        printJob_ = nullptr;
        job->deleteLater();
        if (outcome == PrintJob::Outcome::Cancelled) {
            showStatusMessage(tr("Printing cancelled."), 5000);
        } else if (outcome == PrintJob::Outcome::Failed) {
            QMessageBox::warning(this, tr("Print"), tr("%1 was not printed completely.\n\n%2").arg(name, error));
        } else if (!incomplete.isEmpty()) {
            QMessageBox::warning(this, tr("Print"),
                                 tr("%1 was sent to the printer, but some content could not be read and is missing.\n\n"
                                    "Pages: %2").arg(name, incomplete.join(QStringLiteral(", "))));
        } else {
            showStatusMessage(tr("%1 was sent to the printer.").arg(name), 6000);
        }
    });
    progress->show();
    job->start();
}
