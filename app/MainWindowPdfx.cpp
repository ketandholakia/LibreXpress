// Preflight panel > Check PDF/X-4... (docs/prepress/PDFX4_CHECK_SPEC.md, section 9).

#include "MainWindow.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <memory>

#include "PdfxCheck.h"

namespace {

struct PdfxRun {
    std::atomic<bool> cancel{false};
    std::atomic<int> done{0};
    std::atomic<int> total{0};
    pdffix::PdfxResult result;
    std::string error;
    bool ok = false;
};

}  // namespace

void MainWindow::startPdfxCheck() {
    if (pageCount_ <= 0 || currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    auto run = std::make_shared<PdfxRun>();
    auto* progress = new QProgressDialog(tr("Checking PDF/X-4..."), tr("Cancel"), 0, pageCount_, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    progress->setValue(0);
    connect(progress, &QProgressDialog::canceled, this, [run] { run->cancel = true; });
    auto* timer = new QTimer(progress);
    connect(timer, &QTimer::timeout, progress, [progress, run] {
        if (!run->cancel) progress->setValue(run->done);
    });
    timer->start(50);

    // The task owns everything it touches, so closing the window while it runs is safe.
    auto* watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher, progress, run, path = currentPath_] {
        watcher->deleteLater();
        progress->disconnect(this);
        progress->deleteLater();
        if (path != currentPath_) return;
        if (!run->ok) {
            QMessageBox::warning(this, tr("PDF/X-4 check"), QString::fromStdString(run->error));
            return;
        }
        showPdfxResult(run->result);
    });
    watcher->setFuture(QtConcurrent::run([run, path = currentPath_.toUtf8().toStdString()] {
        run->ok = pdffix::checkPdfx4(
            path, &run->cancel, [run = run.get()](int done, int) { run->done = done; }, &run->result, &run->error);
    }));
}

void MainWindow::showPdfxResult(const pdffix::PdfxResult& result) {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("pdfxResultDialog"));
    dialog->setWindowTitle(tr("PDF/X-4 check (experimental)"));
    dialog->resize(760, 520);
    auto* layout = new QVBoxLayout(dialog);

    QString text = QString::fromStdString(pdffix::pdfxSummary(result)).trimmed();
    if (hasPendingChanges()) text += QLatin1Char('\n') + tr("The saved file was checked. Pending changes are not included.");
    auto* summary = new QLabel(text, dialog);
    summary->setObjectName(QStringLiteral("pdfxSummary"));
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto* tree = new QTreeWidget(dialog);
    tree->setObjectName(QStringLiteral("pdfxTree"));
    tree->setHeaderLabels({tr("Result"), tr("Rule")});
    tree->setAccessibleName(tr("PDF/X-4 rules"));
    using State = pdffix::PdfxState;
    for (State state : {State::Failed, State::Warning, State::NotChecked, State::Passed}) {
        for (const pdffix::PdfxRule& rule : result.rules) {
            if (rule.state != state) continue;
            const QString mark = state == State::Failed       ? QStringLiteral("\u2717 ")
                                 : state == State::Warning    ? QStringLiteral("\u26A0 ")
                                 : state == State::NotChecked ? QStringLiteral("\u2013 ")
                                                              : QStringLiteral("\u2713 ");
            auto* item = new QTreeWidgetItem(
                tree, {mark + QString::fromLatin1(pdffix::pdfxStateName(state)),
                       QString::fromStdString(rule.id + "  " + rule.title)});
            item->setData(0, Qt::UserRole, -1);
            if (!rule.note.empty()) {
                auto* note = new QTreeWidgetItem(item, {tr("Note"), QString::fromStdString(rule.note)});
                note->setData(0, Qt::UserRole, -1);
                note->setToolTip(1, note->text(1));
            }
            for (const pdffix::PdfxFinding& finding : rule.findings) {
                auto* child = new QTreeWidgetItem(
                    item, {finding.page < 0 ? tr("Document") : tr("Page %1").arg(finding.page + 1),
                           QString::fromStdString(finding.message)});
                child->setData(0, Qt::UserRole, finding.page);
                child->setToolTip(1, child->text(1));
            }
            item->setExpanded(state == State::Failed || state == State::Warning);
        }
    }
    tree->resizeColumnToContents(0);
    connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        const int page = item->data(0, Qt::UserRole).toInt();
        if (page >= 0 && page < pageCount_) pageSpin_->setValue(page + 1);
    });
    layout->addWidget(tree, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto* copy = buttons->addButton(tr("Copy report"), QDialogButtonBox::ActionRole);
    auto* save = buttons->addButton(tr("Export report..."), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, dialog, [result] {
        QApplication::clipboard()->setText(QString::fromStdString(pdffix::formatPdfxText(result)));
    });
    connect(save, &QPushButton::clicked, dialog,
            [this, dialog, result, base = QFileInfo(currentPath_).completeBaseName()] {
                const QString path = QFileDialog::getSaveFileName(dialog, tr("Export PDF/X-4 report"),
                                                                  base + QStringLiteral("_pdfx4.html"),
                                                                  tr("HTML report (*.html);;CSV report (*.csv)"));
                if (path.isEmpty()) return;
                if (QFileInfo::exists(path)) {
                    QMessageBox::warning(dialog, tr("Choose another filename"),
                                         tr("Reports are written to a new file. The selected file already exists."));
                    return;
                }
                const std::string report = path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive)
                                               ? pdffix::formatPdfxCsv(result)
                                               : pdffix::formatPdfxHtml(result);
                QFile file(path);
                if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
                    file.write(report.data(), static_cast<qint64>(report.size())) != static_cast<qint64>(report.size()))
                    QMessageBox::warning(dialog, tr("Export failed"), tr("Could not write the report."));
            });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(buttons);
    dialog->show();
}
