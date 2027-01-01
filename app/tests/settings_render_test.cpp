// Renders the Settings window with the real application theme to PNG files so the
// dialog buttons can be inspected by eye: one capture with OK unfocused, one focused.
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QWidget>

#include <cstdio>

#include "ui/dialogs/SettingsDialog.h"
#include "ui/theme/ThemeManager.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("settings_render_test");

    librexpress::ui::ThemeManager::instance().initialize(&app);

    using librexpress::ui::SettingsDialog;
    QActionGroup group(&app);
    QAction light(QStringLiteral("&Light"), &group), dark(QStringLiteral("&Dark"), &group);
    light.setCheckable(true);
    dark.setCheckable(true);
    light.setChecked(true);
    SettingsDialog::Actions actions;
    actions.theme = {&light, &dark};

    SettingsDialog dialog(actions);
    dialog.show();
    app.processEvents();

    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    QPushButton* ok = buttons ? buttons->button(QDialogButtonBox::Ok) : nullptr;
    if (!ok) {
        std::printf("FAIL: OK button not found\n");
        return 1;
    }

    const QString outDir = QStringLiteral(".");
    dialog.clearFocus();
    dialog.setFocus();
    ok->clearFocus();
    app.processEvents();
    const QPixmap unfocused = dialog.grab();
    unfocused.save(outDir + QStringLiteral("/settings_ok_unfocused.png"));

    dialog.setFocus();
    ok->setFocus();
    app.processEvents();
    const QPixmap focused = dialog.grab();
    focused.save(outDir + QStringLiteral("/settings_ok_focused.png"));

    QPushButton* cancel = buttons->button(QDialogButtonBox::Cancel);
    if (cancel) {
        cancel->setFocus();
        app.processEvents();
        dialog.grab().save(outDir + QStringLiteral("/settings_cancel_focused.png"));
        std::printf("cancel: size %dx%d, sizeHint %dx%d, hasFocus=%d, default=%d\n", cancel->width(),
                    cancel->height(), cancel->sizeHint().width(), cancel->sizeHint().height(),
                    cancel->hasFocus() ? 1 : 0, cancel->isDefault() ? 1 : 0);
    }
    std::printf("dialog: size %dx%d, sizeHint %dx%d\n", dialog.width(), dialog.height(),
                dialog.sizeHint().width(), dialog.sizeHint().height());
    std::printf("button box: size %dx%d, sizeHint %dx%d\n", buttons->width(), buttons->height(),
                buttons->sizeHint().width(), buttons->sizeHint().height());
    std::printf("OK button: size %dx%d, sizeHint %dx%d, minimumSizeHint %dx%d, hasFocus=%d, default=%d\n",
                ok->width(), ok->height(), ok->sizeHint().width(), ok->sizeHint().height(),
                ok->minimumSizeHint().width(), ok->minimumSizeHint().height(),
                ok->hasFocus() ? 1 : 0, ok->isDefault() ? 1 : 0);
    std::printf("settings_render_test: wrote settings_ok_unfocused.png and settings_ok_focused.png\n");
    return (unfocused.isNull() || focused.isNull()) ? 1 : 0;
}
