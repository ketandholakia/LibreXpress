// One window per PDF: choosing the window a file opens in, the Window menu, and closing windows.

#include "MainWindow.h"

#include "CompareReferenceView.h"
#include "ImageInventoryController.h"
#include "ui/widgets/StatusInfoBar.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>

#include <algorithm>

namespace {

constexpr int kCascadeStepPx = 30;
// Opening more files than this at once asks first: every window holds its own page image.
constexpr int kConfirmWindowCount = 10;

QList<MainWindow*>& windowRegistry() {
    static QList<MainWindow*> windows;
    return windows;
}

bool sameFile(const QString& a, const QString& b) {
    return QFileInfo(a) == QFileInfo(b);  // follows the file system's own case rules
}

QString menuText(QString text) { return text.replace('&', QStringLiteral("&&")); }

}  // namespace

QList<MainWindow*> MainWindow::openWindows() {
    QList<MainWindow*> open;
    for (MainWindow* window : windowRegistry())
        if (!window->closing_) open << window;
    return open;
}

void MainWindow::registerWindow() { windowRegistry().append(this); }
void MainWindow::unregisterWindow() { windowRegistry().removeOne(this); }

MainWindow* MainWindow::createWindow(const MainWindow* from, const StartupProgress& progress) {
    auto* window = new MainWindow(from, progress);
    window->managed_ = true;
    if (from) window->inheritFrom(*from);
    return window;
}

void MainWindow::deleteAllWindows() {
    while (!windowRegistry().isEmpty()) delete windowRegistry().last();
}

void MainWindow::inheritFrom(const MainWindow& from) {
    // The preflight profile with its unsaved edits, so both files are judged by the same rules.
    {
        const QSignalBlocker blocker(profileCombo_);
        profileCombo_->clear();
        for (int i = 0; i < from.profileCombo_->count(); ++i) {
            if (from.profileCombo_->itemData(i, Qt::AccessibleDescriptionRole).toString() ==
                QLatin1String("separator"))
                profileCombo_->insertSeparator(i);
            else
                profileCombo_->addItem(from.profileCombo_->itemText(i), from.profileCombo_->itemData(i));
        }
        profileCombo_->setCurrentIndex(from.profileCombo_->currentIndex());
    }
    activeProfile_ = from.activeProfile_;
    activeProfilePath_ = from.activeProfilePath_;
    applyProfileToControls();

    resolutionCombo_->setCurrentIndex(from.resolutionCombo_->currentIndex());
    setRenderUsage(from.viewerUsage_);
    adoptCmykDisplay(from);
    for (int i = 0; i < 5; ++i)
        if (boxChecks_[i] && from.boxChecks_[i]) boxChecks_[i]->setChecked(from.boxChecks_[i]->isChecked());
    for (QCheckBox* MainWindow::*check :
         {&MainWindow::safeCheck_, &MainWindow::dielineCheck_, &MainWindow::wireframeCheck_})
        if (this->*check && from.*check) (this->*check)->setChecked((from.*check)->isChecked());

    // Same size, one step down and to the right so the window below stays visible.
    restoreGeometry(from.saveGeometry());
    if (from.isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    if (!isMaximized() && !isFullScreen()) {
        QPoint next = from.pos() + QPoint(kCascadeStepPx, kCascadeStepPx);
        if (const QScreen* screen = from.screen()) {
            const QRect area = screen->availableGeometry();
            if (next.x() + frameGeometry().width() > area.right() ||
                next.y() + frameGeometry().height() > area.bottom())
                next = area.topLeft();
        }
        move(next);
    }
}

void MainWindow::adoptCmykDisplay(const MainWindow& from) {
    cmykDisplay_ = from.cmykDisplay_;
    cmykProfilePath_ = from.cmykProfilePath_;
    const QSignalBlocker blocker(simpleCmykAction_);
    simpleCmykAction_->setChecked(!cmykDisplay_);
    updateCmykLabel();
}

void MainWindow::shareCmykDisplay() {
    // Two PDFs side by side must not look different because of a different display profile.
    for (MainWindow* window : openWindows()) {
        if (window == this) continue;
        window->adoptCmykDisplay(*this);
        window->updateObjectProperties();
        window->recomposite();
    }
}

bool MainWindow::fileChangedOnDisk() const {
    const QFileInfo info(currentPath_);
    return info.exists() && (info.size() != openedSize_ || info.lastModified() != openedModified_);
}

void MainWindow::bringToFront() {
    if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::openFiles(const QStringList& paths) {
    MainWindow* front = nullptr;
    QStringList toOpen;
    for (const QString& path : paths) {
        const auto windows = openWindows();
        const auto open = std::find_if(windows.begin(), windows.end(), [&](const MainWindow* w) {
            return !w->currentPath_.isEmpty() && sameFile(w->currentPath_, path);
        });
        if (open == windows.end()) {
            const bool listed = std::any_of(toOpen.begin(), toOpen.end(),
                                            [&](const QString& other) { return sameFile(other, path); });
            if (!listed) toOpen << path;
            continue;
        }
        front = *open;
        if (!front->fileChangedOnDisk()) continue;
        if (front->hasPendingColourChanges() &&
            QMessageBox::question(this, tr("File changed"),
                                  tr("%1 has changed on disk. Reload it? Its unsaved colour replacements "
                                     "will be lost.").arg(QFileInfo(path).fileName())) != QMessageBox::Yes)
            continue;
        front->openPath(path);
    }

    if (toOpen.size() > kConfirmWindowCount &&
        QMessageBox::question(this, tr("Open PDFs"),
                              tr("Open %1 PDFs, each in its own window?").arg(toOpen.size())) !=
            QMessageBox::Yes)
        toOpen.clear();

    QStringList failed;
    MainWindow* newest = this;
    for (const QString& path : toOpen) {
        // Checked before a window is made, so a broken file does not leave an empty one behind.
        std::string error;
        if (!canOpen(path, &error)) {
            failed << (paths.size() == 1 ? QString::fromStdString(error)
                                         : tr("%1: %2").arg(QFileInfo(path).fileName(),
                                                            QString::fromStdString(error)));
            continue;
        }
        const auto unused = [](const MainWindow* w) { return w->currentPath_.isEmpty() && !w->busy_; };
        MainWindow* target = unused(this) ? this : nullptr;
        if (!target) {
            const auto windows = openWindows();
            const auto empty = std::find_if(windows.begin(), windows.end(), unused);
            if (empty != windows.end()) target = *empty;
        }
        if (!target) {
            target = createWindow(newest);
            target->show();
            newest = target;
        }
        target->loadPath(path);
        front = target;
    }
    if (front) front->bringToFront();
    if (!failed.isEmpty()) {
        const QString text = paths.size() == 1
                                 ? failed.first()
                                 : tr("These files could not be opened:\n\n%1").arg(failed.join('\n'));
        QMessageBox::warning(front ? front : this, tr("Cannot open PDF"), text);
    }
}

void MainWindow::rebuildWindowMenu() {
    windowMenu_->clear();
    const auto windows = openWindows();
    int number = 0;
    for (MainWindow* window : windows) {
        const QFileInfo info(window->currentPath_);
        QString label = window->currentPath_.isEmpty() ? tr("(No document)") : info.fileName();
        const bool repeatedName = std::any_of(windows.begin(), windows.end(), [&](const MainWindow* other) {
            return other != window && !other->currentPath_.isEmpty() &&
                   QFileInfo(other->currentPath_).fileName().compare(info.fileName(), Qt::CaseInsensitive) == 0;
        });
        if (repeatedName) label += tr(" - %1").arg(QDir::toNativeSeparators(info.absolutePath()));
        ++number;
        const QString prefix = number <= 9 ? QStringLiteral("&%1 ").arg(number) : QStringLiteral("%1 ").arg(number);
        QAction* action = windowMenu_->addAction(prefix + menuText(label));
        action->setCheckable(true);
        action->setChecked(window == this);
        connect(action, &QAction::triggered, window, &MainWindow::bringToFront);
    }
}

void MainWindow::quitApplication() {
    const auto windows = openWindows();
    for (MainWindow* window : windows) {
        if (!window->inPlaceSaving_ && !window->printJob_) continue;
        window->bringToFront();
        window->showStatusMessage(window->printJob_ ? tr("Wait until this PDF is printed, or cancel printing, then quit.")
                                                    : tr("Wait until this PDF is saved, then quit."), 6000);
        return;
    }
    QStringList unsaved;
    for (const MainWindow* window : windows)
        if (window != this && window->hasPendingColourChanges()) unsaved << QFileInfo(window->currentPath_).fileName();
    if (!unsaved.isEmpty() &&
        QMessageBox::question(this, tr("Quit LibreXpress"),
                              tr("These other windows have unsaved colour replacements:\n\n%1\n\n"
                                 "Quit and lose them?").arg(unsaved.join('\n')),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    // This window last: its size and panel layout are the ones kept for the next start.
    for (MainWindow* window : windows)
        if (window != this) window->close();
    close();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (inPlaceSaving_ || printJob_) {  // closing now would quietly drop the save or the rest of the pages
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
    if (!event->isAccepted() || !managed_ || closing_) return;
    closing_ = true;
    saveWindowSettings();
    // Its reports, export window and floating panels are windows of their own.
    for (QWidget* child : findChildren<QWidget*>())
        if (child->isWindow() && child->isVisible()) child->hide();
    stopBackgroundWork();
    // Waiting for the workers here would freeze the other windows, so this one stays hidden until
    // they have let go of its document. A file being saved is finished first.
    auto* poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this, poll] {
        if (backgroundWorkRunning()) return;
        poll->stop();
        deleteLater();
    });
    poll->start(50);
}

void MainWindow::stopBackgroundWork() {
    for (QTimer* timer : {&previewTimer_, &previewSwapTimer_, &detailTimer_}) timer->stop();
    // Nothing may start the next job or show a message for a window that is gone.
    disconnect(&watcher_, nullptr, this, nullptr);
    disconnect(&docWatcher_, nullptr, this, nullptr);
    disconnect(&inkWatcher_, nullptr, this, nullptr);
    disconnect(&previewWatcher_, nullptr, this, nullptr);
    disconnect(&detailWatcher_, nullptr, this, nullptr);
    disconnect(&replaceWatcher_, nullptr, this, nullptr);
    disconnect(&outlineWatcher_, nullptr, this, nullptr);
    disconnect(&fixupWatcher_, nullptr, this, nullptr);
    disconnect(&barcodeWatcher_, nullptr, this, nullptr);
    barcodeProgressTimer_.stop();
    barcodeCancel_.requestCancel();
    disconnect(&compareWatcher_, nullptr, this, nullptr);
    compareProgressTimer_.stop();
    compareCancel_.requestCancel();
    if (referenceView_) referenceView_->hide();
    docCancel_.store(true);
    previewCancel_.requestCancel();
    replaceCancel_.requestCancel();
    cancelInkMeasurement(false);
    if (imageInventoryController_) imageInventoryController_->cancel();
}

bool MainWindow::backgroundWorkRunning() const {
    return !watcher_.isFinished() || !docWatcher_.isFinished() || !inkWatcher_.isFinished() ||
           !previewWatcher_.isFinished() || !detailWatcher_.isFinished() || !replaceWatcher_.isFinished() ||
           !outlineWatcher_.isFinished() || !fixupWatcher_.isFinished() || !compareWatcher_.isFinished() ||
           !barcodeWatcher_.isFinished() ||
           (referenceView_ && !referenceView_->isIdle()) ||
           (imageInventoryController_ && imageInventoryController_->isRunning());
}
