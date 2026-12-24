// File > Save: writes pending changes into the open PDF and keeps the original as a backup.
//
// The new PDF is written and checked in a temporary folder next to the original. Only then is the
// document released for a moment, the two files are swapped in one step, and the result is opened.

#include "MainWindow.h"

#include "ImageInventoryController.h"
#include "PdfInPlaceSave.h"
#include "ui/dialogs/ExportForPrintDialog.h"
#include "ui/widgets/StatusInfoBar.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>

namespace {

// Which files this app saved in place, so that the backup beside such a file is known to be its
// original. Any other file gets a new backup, whatever files happen to lie next to it.
constexpr const char* kSavedInPlaceKey = "save/inPlace";
constexpr int kMaxRemembered = 300;

std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }

QString recordKey(const QString& path) { return QDir::cleanPath(path).toCaseFolded(); }

QString stampText(const pdffix::pexport::FileStat& stat) {
    return QStringLiteral("%1/%2/%3/%4").arg(stat.volumeSerial).arg(stat.fileIndex).arg(stat.size).arg(stat.mtime100ns);
}

/** The backup that holds the original of `path`, or "" when the file as it is now has none. */
QString knownBackup(const QString& path, const pdffix::pexport::FileStat& stat) {
    const QVariantMap entry = QSettings().value(kSavedInPlaceKey).toMap().value(recordKey(path)).toMap();
    const QString backup = entry.value(QStringLiteral("backup")).toString();
    return entry.value(QStringLiteral("stamp")).toString() == stampText(stat) && QFileInfo::exists(backup)
               ? backup : QString();
}

void rememberBackup(const QString& path, const pdffix::pexport::FileStat& stat, const QString& backup) {
    QSettings settings;
    QVariantMap all = settings.value(kSavedInPlaceKey).toMap();
    all[recordKey(path)] = QVariantMap{{QStringLiteral("backup"), backup},
                                       {QStringLiteral("stamp"), stampText(stat)},
                                       {QStringLiteral("time"), QDateTime::currentSecsSinceEpoch()}};
    const auto time = [](const QVariant& entry) { return entry.toMap().value(QStringLiteral("time")).toLongLong(); };
    while (all.size() > kMaxRemembered)
        all.erase(std::min_element(all.begin(), all.end(),
                                   [&](const QVariant& a, const QVariant& b) { return time(a) < time(b); }));
    settings.setValue(kSavedInPlaceKey, all);
}

}  // namespace

QString MainWindow::knownOriginal() const {
    return replacementSource_ ? knownBackup(currentPath_, *replacementSource_) : QString();
}

pdffix::FixupSelection MainWindow::pendingFixupSelection(bool* valid) {
    pdffix::FixupSelection selection = currentFixupSelection(valid);
    if (fixupsSaved_) {
        selection.hairlines = selection.blackText = selection.dielines = false;
        selection.spotMapping = selection.bleed = false;
        if (valid) *valid = true;
    }
    return selection;
}

void MainWindow::saveInPlace() {
    if (currentPath_.isEmpty()) {
        showStatusMessage(tr("Open a PDF first."), 3000);
        return;
    }
    bool validSpots = true;
    const pdffix::FixupSelection fixups = pendingFixupSelection(&validSpots);
    QStringList changes;
    if (!rules_.empty()) changes << tr("%n colour replacement(s)", nullptr, static_cast<int>(rules_.size()));
    for (const auto& [source, target] : inkMerges_.sourceToTarget)
        changes << QString::fromStdString(pdffix::describeInkMerge(source, target));
    if (fixups.hairlines) changes << tr("Fix-up: hairlines");
    if (fixups.blackText) changes << tr("Fix-up: black text overprint");
    if (fixups.dielines) changes << tr("Fix-up: die-line overprint");
    if (fixups.spotMapping) changes << tr("Fix-up: spot colour mapping");
    if (fixups.bleed) changes << tr("Fix-up: bleed");
    if (changes.isEmpty()) {
        showStatusMessage(tr("Nothing to save: there are no colour replacements or ticked fix-ups."), 6000);
        return;
    }
    if (fixups.spotMapping && !validSpots) {
        QMessageBox::warning(this, tr("Save"), tr("Spot mappings must be exact 'source = destination' pairs "
                                                  "with distinct, nonempty names."));
        return;
    }
    if (!replacementSource_) {
        QMessageBox::warning(this, tr("Save"), tr("The PDF was changed by another program after it was opened. "
                                                  "Open it again first."));
        return;
    }

    InPlaceJob job;
    job.changes = changes;
    job.savesRules = hasPendingColourChanges();
    job.savesFixups = fixups.hairlines || fixups.blackText || fixups.dielines || fixups.spotMapping || fixups.bleed;
    job.write = [rules = rules_, merges = inkMerges_, fixups, profile = activeProfile_, stamp = *replacementSource_, pages = pageCount_,
                 anyFixup = job.savesFixups](const std::string& input, const QString& folder,
                                             const pdffix::CancellationToken& cancel) {
        // The same steps in the same order as the After view.
        InPlaceResult result;
        std::string current = input;
        int changed = 0;
        QStringList notes;
        if (!rules.empty()) {
            const std::string output = utf8(QDir(folder).filePath(QStringLiteral("colours.pdf")));
            pdffix::ReplaceStats stats;
            if (!pdffix::saveVerifiedReplacement(current, output, stamp, pages, rules, cancel,
                                                 pdffix::pexport::makeWinFileOps(), &stats, &result.error))
                return result;
            current = output;
            changed += stats.colorsReplaced;
            if (stats.colorsReplaced == 0) notes << tr("No colour matched the replacements.");
            if (stats.conversionFailures > 0)
                notes << tr("%1 match(es) could not be converted and were left as they were.").arg(stats.conversionFailures);
            if (stats.unreadableColors > 0)
                notes << tr("%1 color(s) could not be read and were left as they were.").arg(stats.unreadableColors);
            if (const QString left = spotsLeftNote(stats); !left.isEmpty()) notes << left;
        }
        if (!merges.sourceToTarget.empty()) {
            const std::string output = utf8(QDir(folder).filePath(QStringLiteral("merged.pdf")));
            if (!applyPendingMerges(merges, current, output, current == input ? &stamp : nullptr, cancel, &notes,
                                    &result.error))
                return result;
            current = output;
            changed += static_cast<int>(merges.sourceToTarget.size());  // at least the plate is gone
        }
        if (anyFixup) {
            const std::string output = utf8(QDir(folder).filePath(QStringLiteral("fixed.pdf")));
            pdffix::FixupReport report;
            if (!pdffix::applyFixups(current, output, profile, fixups, cancel, nullptr, nullptr, &report, nullptr,
                                     &result.error))
                return result;
            current = output;
            int skipped = 0;
            for (const pdffix::FixupCount& fix : report.fixes) {
                changed += fix.changed;
                skipped += fix.skipped;
            }
            if (skipped > 0) notes << tr("The fix-ups left %1 item(s) unchanged; the Fix-ups panel says why.").arg(skipped);
            result.fixups = std::move(report);
        }
        result.ok = true;
        result.nothingChanged = changed == 0;
        result.staged = QString::fromStdString(current);
        result.notes = notes.join('\n');
        return result;
    };
    startInPlaceSave(std::move(job));
}

void MainWindow::startInPlaceSave(InPlaceJob job) {
    if (busy_ || replaceBusy_ || docBusy_ || fixupBusy_) {
        showStatusMessage(tr("Please wait for the current operation to finish."), 3000);
        return;
    }
    if (exportDialog_) {
        QMessageBox::information(this, tr("Save"), tr("Close the Export for Print window first. It is working "
                                                      "with this PDF."));
        return;
    }
    const auto ops = pdffix::pexport::makeWinFileOps();
    if (!replacementSource_ || !pdffix::replacementSourceMatches(*ops, utf8(currentPath_), *replacementSource_)) {
        QMessageBox::warning(this, tr("Save"), tr("The PDF was changed by another program after it was opened. "
                                                  "Open it again first."));
        return;
    }
    const QFileInfo file(currentPath_);
    if (!file.isWritable()) {
        QMessageBox::warning(this, tr("Save"), tr("%1 is read-only, so it cannot be changed. Save a copy instead.")
                                                   .arg(file.fileName()));
        return;
    }

    // The first save asks: afterwards the backup is the only way back.
    if (knownBackup(currentPath_, *replacementSource_).isEmpty()) {
        const QString backup = QFileInfo(QString::fromStdString(pdffix::unusedBackupPath(utf8(currentPath_)))).fileName();
        QMessageBox ask(QMessageBox::Question, tr("Save"),
                        tr("Save these changes in %1?\n\n%2\n\nYour original is kept in the same folder as %3.")
                            .arg(file.fileName(), QStringLiteral("- ") + job.changes.join(QStringLiteral("\n- ")), backup),
                        QMessageBox::Save | QMessageBox::Cancel, this);
        ask.setDefaultButton(QMessageBox::Save);
        if (ask.exec() != QMessageBox::Save) return;
    }

    // Same folder, so the finished file can take the original's place without being copied.
    inPlaceFolder_ = std::make_unique<QTemporaryDir>(file.dir().filePath(QStringLiteral(".librexpress-save-XXXXXX")));
    if (!inPlaceFolder_->isValid()) {
        inPlaceFolder_.reset();
        QMessageBox::warning(this, tr("Save"), tr("Nothing can be written to the folder of %1. Save a copy "
                                                  "somewhere else instead.").arg(file.fileName()));
        return;
    }

    inPlaceSaving_ = true;
    replaceBusy_ = true;
    replaceCancel_ = pdffix::CancellationSource{};
    auto* progress = new QProgressDialog(tr("Writing and checking %1…").arg(file.fileName()), tr("Cancel"), 0, 0, this);
    replaceProgress_ = progress;
    progress->setWindowModality(Qt::WindowModal);
    connect(progress, &QProgressDialog::canceled, this, [this] { replaceCancel_.requestCancel(); });
    progress->show();

    inPlaceJob_ = std::move(job);
    inPlaceWatcher_.setFuture(QtConcurrent::run([write = inPlaceJob_.write, input = utf8(currentPath_),
                                                 folder = inPlaceFolder_->path(), cancel = replaceCancel_.token()] {
        return write(input, folder, cancel);
    }));
}

void MainWindow::onInPlaceWritten() {
    inPlaceResult_ = inPlaceWatcher_.future().takeResult();
    const bool cancelled = replaceCancel_.token().isCancellationRequested();
    if (cancelled || !inPlaceResult_.ok || inPlaceResult_.nothingChanged) {
        endInPlaceSave();
        if (cancelled) {
            showStatusMessage(tr("Save cancelled. The PDF was not changed."), 6000);
        } else if (!inPlaceResult_.ok) {
            QMessageBox::warning(this, tr("Save failed"),
                                 tr("The PDF was not changed.\n\n%1").arg(QString::fromStdString(inPlaceResult_.error)));
        } else {
            if (inPlaceResult_.fixups) updateFixupReport(*inPlaceResult_.fixups);
            QMessageBox::information(this, tr("Save"),
                                     tr("There was nothing to change, so the PDF was left as it is.\n\n%1")
                                         .arg(inPlaceResult_.notes).trimmed());
        }
        return;
    }
    if (!inPlaceResult_.question.isEmpty() && replaceProgress_) replaceProgress_->hide();
    if (!inPlaceResult_.question.isEmpty() &&
        QMessageBox::question(this, tr("Save"), inPlaceResult_.question, QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        endInPlaceSave();
        showStatusMessage(tr("The PDF was not changed."), 6000);
        return;
    }
    finishInPlaceSave();
}

void MainWindow::endInPlaceSave() {
    inPlaceSaving_ = false;
    replaceBusy_ = false;
    inPlaceFolder_.reset();
    if (replaceProgress_) {
        replaceProgress_->hide();
        replaceProgress_->deleteLater();
        replaceProgress_ = nullptr;
    }
    schedulePreview();  // it was held back while saving
}

void MainWindow::finishInPlaceSave() {
    // Everything that reads the original has to let go of it before Windows can swap the files.
    previewTimer_.stop();
    previewCancel_.requestCancel();
    if (busy_ || !previewWatcher_.isFinished()) {
        QTimer::singleShot(30, this, [this] { finishInPlaceSave(); });
        return;
    }
    if (imageInventoryController_) imageInventoryController_->cancelAndWait();
    cancelInkMeasurement(true);
    releaseComparedFile(currentPath_);
    engine_.closeDocument();

    const QString path = currentPath_;
    const QString fileName = QFileInfo(path).fileName();
    QString backup = knownBackup(path, *replacementSource_);
    const bool newBackup = backup.isEmpty();
    if (newBackup) backup = QString::fromStdString(pdffix::unusedBackupPath(utf8(path)));
    // With the original already backed up, the version being replaced goes away with the folder.
    const QString previous = newBackup ? backup : inPlaceFolder_->filePath(QStringLiteral("previous.pdf"));

    pdffix::pexport::FileStat written;
    std::string error;
    const bool replaced = pdffix::replaceOriginalPdf(utf8(path), utf8(inPlaceResult_.staged), utf8(previous),
                                                     *replacementSource_, &written, &error);
    if (!replaced) {
        // If Windows could not even undo a half-done swap, the only copy may be in the folder.
        if (QFileInfo::exists(previous)) inPlaceFolder_->setAutoRemove(false);
        std::string reopenError;
        engine_.loadDocument(utf8(path), &reopenError);
        endInPlaceSave();
        if (havePage_) runPreflightChecks();
        startImageScan();
        QMessageBox::warning(this, tr("Save failed"),
                             tr("%1 was not changed. Your edits are still here.\n\n%2")
                                 .arg(fileName, QString::fromStdString(error)));
        return;
    }
    rememberBackup(path, written, backup);

    const std::vector<pdffix::ReplaceRule> rules = rules_;
    const pdffix::InkMergeRequest merges = inkMerges_;
    const bool fixupsWereSaved = fixupsSaved_;
    endInPlaceSave();
    loadPath(path, pageIndex_);
    // Text and box edits leave the colour replacements waiting; a save of the fix-ups is done with them.
    if (!inPlaceJob_.savesRules) {
        rules_ = rules;
        inkMerges_ = merges;
    }
    fixupsSaved_ = inPlaceJob_.savesFixups || (inPlaceJob_.savesRules && fixupsWereSaved);
    refreshRuleList();
    if (inPlaceResult_.fixups) updateFixupReport(*inPlaceResult_.fixups);
    inPlaceJob_ = {};

    const QString saved = newBackup ? tr("Saved %1. Your original is kept as %2.").arg(fileName, QFileInfo(backup).fileName())
                                    : tr("Saved %1.").arg(fileName);
    showStatusMessage(saved, 10000);
    if (!inPlaceResult_.notes.isEmpty())
        QMessageBox::information(this, tr("Save"), saved + QStringLiteral("\n\n") + inPlaceResult_.notes);
}
