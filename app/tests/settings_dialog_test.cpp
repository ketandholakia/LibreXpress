// The Settings window applies only what the user changed, and only on OK.
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdio>

#include "ui/dialogs/SettingsDialog.h"

static int g_failures = 0;
#define CHECK(cond)                                             \
    do {                                                        \
        if (!(cond)) {                                          \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
            ++g_failures;                                       \
        }                                                       \
    } while (0)

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication::setOrganizationName("LibreXpressTest");
    QApplication::setApplicationName("settings_dialog_test");

    using librexpress::ui::SettingsDialog;
    QActionGroup group(&app);
    QAction light(QStringLiteral("&Light"), &group), dark(QStringLiteral("&Dark"), &group);
    light.setCheckable(true);
    dark.setCheckable(true);
    light.setChecked(true);
    QAction live(QStringLiteral("Live"), &app);
    live.setCheckable(true);
    live.setChecked(true);
    SettingsDialog::Actions actions;
    actions.theme = {&light, &dark};
    actions.livePreview = &live;

    const auto change = [](SettingsDialog& dialog) {
        dialog.findChild<QComboBox*>(QStringLiteral("settingsTheme"))->setCurrentIndex(1);
        dialog.findChild<QCheckBox*>(QStringLiteral("settingsLivePreview"))->setChecked(false);
        dialog.findChild<QCheckBox*>(QStringLiteral("settingsSplash"))->setChecked(false);
    };
    {
        SettingsDialog dialog(actions);
        CHECK(dialog.findChild<QComboBox*>(QStringLiteral("settingsTheme"))->currentText() == "Light");
        change(dialog);
        dialog.reject();
        CHECK(light.isChecked() && live.isChecked());
        CHECK(QSettings().value(SettingsDialog::kShowSplashKey, true).toBool());
    }
    {
        SettingsDialog dialog(actions);
        change(dialog);
        dialog.accept();
        CHECK(dark.isChecked() && !live.isChecked());
        CHECK(!QSettings().value(SettingsDialog::kShowSplashKey, true).toBool());
    }
    {
        // An action changed elsewhere while the window is open is not put back.
        SettingsDialog dialog(actions);
        live.setChecked(true);
        dialog.accept();
        CHECK(live.isChecked());
    }
    if (g_failures == 0) std::puts("settings_dialog_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
