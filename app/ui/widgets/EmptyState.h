#pragma once

#include <QPointer>
#include <QStringList>
#include <QWidget>

class QAction;
class QFrame;
class QLabel;
class QPushButton;
class QToolButton;
class QVBoxLayout;

namespace librexpress::ui {

/**
 * Reusable empty-workspace presentation widget displayed when no PDF is loaded.
 *
 * Renders a compact themed card centered over the parent's independent canvas
 * background, guaranteeing >= 4.5:1 text contrast regardless of custom canvas
 * color. Connects directly to the existing registered Open action, preserves
 * double-click-to-open and drag-and-drop passthrough, and optionally displays
 * a lightweight locally-persisted recent-files list (never auto-opened).
 */
class EmptyState : public QWidget {
    Q_OBJECT
public:
    static constexpr const char* kRecentFilesKey = "files/recent";
    static constexpr int kMaxRecentFiles = 5;

    explicit EmptyState(QWidget* parent = nullptr);

    void setOpenAction(QAction* action);
    QPushButton* openButton() const { return openButton_; }

    void setRecentFiles(const QStringList& paths);
    QStringList recentFiles() const { return recentPaths_; }

    static QStringList loadRecentFiles();
    static void recordRecentFile(const QString& path);
    static void removeRecentFile(const QString& path);
    static void clearRecentFiles();

signals:
    void openRequested();
    void doubleClicked();
    void recentFileRequested(const QString& path);
    void clearRecentRequested();

protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void refreshIcon();
    void rebuildRecentList();

    QPointer<QAction> openAction_;
    QFrame* card_ = nullptr;
    QLabel* iconLabel_ = nullptr;
    QLabel* headingLabel_ = nullptr;
    QLabel* hintLabel_ = nullptr;
    QPushButton* openButton_ = nullptr;
    QLabel* shortcutLabel_ = nullptr;

    QWidget* recentContainer_ = nullptr;
    QVBoxLayout* recentListLayout_ = nullptr;
    QToolButton* clearRecentButton_ = nullptr;
    QStringList recentPaths_;
};

}  // namespace librexpress::ui
