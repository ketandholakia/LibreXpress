#pragma once

#include <QDialog>
#include <QList>

#include <functional>
#include <vector>

class QAction;
class QFormLayout;
class QTabWidget;

namespace librexpress::ui {

/**
 * Application settings in one window. Most settings are the menus' own checkable actions, so the
 * window and the menus cannot disagree. Changes take effect on OK; Cancel leaves everything as it was.
 */
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    static constexpr const char* kShowSplashKey = "ui/showSplash";

    struct Actions {
        QList<QAction*> theme, canvas, toolbar;  // exclusive choices
        QAction* hoverInspector = nullptr;
        QAction* chooseCmykProfile = nullptr;
        QAction* simpleCmyk = nullptr;
        QAction* spotToCmyk = nullptr;
        QAction* livePreview = nullptr;
    };

    explicit SettingsDialog(const Actions& actions, QWidget* parent = nullptr);

    void accept() override;

private:
    QFormLayout* addPage(const QString& title);
    void addChoice(QFormLayout* form, const QString& label, const QString& objectName,
                   const QList<QAction*>& choices);
    void addToggle(QFormLayout* form, const QString& text, const QString& objectName, QAction* action);

    QTabWidget* tabs_ = nullptr;
    std::vector<std::function<void()>> apply_;  // only settings the user changed are applied
};

}  // namespace librexpress::ui
