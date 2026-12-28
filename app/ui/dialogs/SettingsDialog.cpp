#include "SettingsDialog.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>

namespace librexpress::ui {

namespace {
// Menu texts carry mnemonics and ellipses that do not belong in a list.
QString plainText(const QAction* action) {
    QString text = action->text();
    text.remove(QLatin1Char('&'));
    if (text.endsWith(QStringLiteral("..."))) text.chop(3);
    return text;
}
}  // namespace

SettingsDialog::SettingsDialog(const Actions& actions, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("settingsDialog"));
    setWindowTitle(tr("Settings"));
    auto* layout = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    layout->addWidget(tabs_);

    QFormLayout* general = addPage(tr("General"));
    auto* splash = new QCheckBox(tr("Show the splash screen at startup"), this);
    splash->setObjectName(QStringLiteral("settingsSplash"));
    const bool showSplash = QSettings().value(kShowSplashKey, true).toBool();
    splash->setChecked(showSplash);
    general->addRow(splash);
    apply_.push_back([splash, showSplash] {
        if (splash->isChecked() != showSplash) QSettings().setValue(kShowSplashKey, splash->isChecked());
    });

    QFormLayout* appearance = addPage(tr("Appearance"));
    addChoice(appearance, tr("Theme:"), QStringLiteral("settingsTheme"), actions.theme);
    addChoice(appearance, tr("Canvas background:"), QStringLiteral("settingsCanvas"), actions.canvas);
    addChoice(appearance, tr("Toolbar:"), QStringLiteral("settingsToolbar"), actions.toolbar);
    addToggle(appearance, tr("Show the hover inspector"), QStringLiteral("settingsHover"),
              actions.hoverInspector);

    QFormLayout* colour = addPage(tr("Colour"));
    addToggle(colour, tr("Simple CMYK display (no ICC profile)"), QStringLiteral("settingsSimpleCmyk"),
              actions.simpleCmyk);
    if (QAction* choose = actions.chooseCmykProfile) {
        auto* button = new QPushButton(tr("Choose CMYK display profile..."), this);
        button->setObjectName(QStringLiteral("settingsCmykProfile"));
        button->setAutoDefault(false);
        button->setEnabled(choose->isEnabled());
        connect(button, &QPushButton::clicked, choose, &QAction::trigger);  // a file dialog; immediate
        colour->addRow(button);
        // Choosing a profile turns simple display off behind the action's signals; show that.
        if (auto* box = findChild<QCheckBox*>(QStringLiteral("settingsSimpleCmyk"))) {
            QAction* simple = actions.simpleCmyk;
            connect(choose, &QAction::triggered, box, [box, simple] { box->setChecked(simple->isChecked()); });
        }
    }
    addToggle(colour, tr("Allow replacing spot colours with CMYK"), QStringLiteral("settingsSpotToCmyk"),
              actions.spotToCmyk);

    QFormLayout* preview = addPage(tr("Preview"));
    addToggle(preview, tr("Update the After view automatically (live preview)"),
              QStringLiteral("settingsLivePreview"), actions.livePreview);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    layout->addWidget(buttons);
    resize(460, sizeHint().height());
}

void SettingsDialog::accept() {
    for (const auto& apply : apply_) apply();
    QDialog::accept();
}

QFormLayout* SettingsDialog::addPage(const QString& title) {
    auto* page = new QWidget(tabs_);
    auto* form = new QFormLayout(page);
    tabs_->addTab(page, title);
    return form;
}

void SettingsDialog::addChoice(QFormLayout* form, const QString& label, const QString& objectName,
                               const QList<QAction*>& choices) {
    auto* box = new QComboBox(this);
    box->setObjectName(objectName);
    for (QAction* action : choices) {
        if (!action) continue;
        box->addItem(plainText(action), QVariant::fromValue<QObject*>(action));
        if (action->isChecked()) box->setCurrentIndex(box->count() - 1);
    }
    const int initial = box->currentIndex();
    form->addRow(label, box);
    apply_.push_back([box, initial] {
        if (box->currentIndex() == initial) return;
        if (auto* action = qobject_cast<QAction*>(box->currentData().value<QObject*>())) action->trigger();
    });
}

void SettingsDialog::addToggle(QFormLayout* form, const QString& text, const QString& objectName,
                               QAction* action) {
    if (!action) return;
    auto* box = new QCheckBox(text, this);
    box->setObjectName(objectName);
    box->setChecked(action->isChecked());
    box->setEnabled(action->isEnabled());
    form->addRow(box);
    // Another control (choosing a profile) may change the action while the window is open.
    connect(action, &QAction::changed, box, [box, action] { box->setEnabled(action->isEnabled()); });
    const bool initial = action->isChecked();
    apply_.push_back([box, action, initial] {
        if (box->isChecked() != initial && box->isChecked() != action->isChecked()) action->trigger();
    });
}

}  // namespace librexpress::ui
