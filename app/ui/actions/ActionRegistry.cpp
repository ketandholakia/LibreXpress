#include "ui/actions/ActionRegistry.h"

#include "ui/icons/IconProvider.h"

#include <QSet>
#include <QWidget>

namespace librexpress::ui {

namespace {

QString stripMnemonic(QString text) {
    text.replace(QLatin1String("&&"), QLatin1String("\x01"));
    text.remove(QLatin1Char('&'));
    text.replace(QLatin1Char('\x01'), QLatin1Char('&'));
    return text.trimmed();
}

QString formatToolTip(const QString& baseTip, const QString& fallbackText,
                      const QKeySequence& shortcut) {
    QString tip = baseTip.isEmpty() ? stripMnemonic(fallbackText) : baseTip;
    if (!shortcut.isEmpty()) {
        const QString keyText = shortcut.toString(QKeySequence::NativeText);
        if (!keyText.isEmpty() && !tip.contains(keyText)) {
            tip += QStringLiteral(" (%1)").arg(keyText);
        }
    }
    return tip;
}

constexpr const char* kPropShownShortcut = "lxShownShortcut";

/** Rewrites the key at the end of the tooltip after the action's shortcut changed. */
void syncShortcutText(QAction* act) {
    const QString shown = act->property(kPropShownShortcut).toString();
    const QString key = act->shortcut().toString(QKeySequence::NativeText);
    if (key == shown) return;
    act->setProperty(kPropShownShortcut, key);  // first: the setters below emit changed() again

    const QString oldTip = act->toolTip();
    QString tip = oldTip;
    const QString suffix = QStringLiteral(" (%1)").arg(shown);
    if (!shown.isEmpty() && tip.endsWith(suffix)) tip.chop(suffix.size());
    if (!key.isEmpty()) tip += QStringLiteral(" (%1)").arg(key);

    if (act->statusTip() == oldTip) act->setStatusTip(tip);
    if (act->property(ActionRegistry::kPropAccessibleDescription).toString() == oldTip) {
        act->setProperty(ActionRegistry::kPropAccessibleDescription, tip);
    }
    act->setToolTip(tip);
}

}  // namespace

ActionRegistry::ActionRegistry(QObject* parent) : QObject(parent) {}

QAction* ActionRegistry::registerAction(const ActionSpec& spec) {
    if (spec.id.isEmpty() || actions_.contains(spec.id)) {
        return nullptr;
    }

    auto* act = new QAction(spec.text, this);
    const QString objName = spec.objectName.isEmpty() ? spec.id : spec.objectName;
    act->setObjectName(objName);

    if (!spec.iconText.isEmpty()) {
        act->setIconText(spec.iconText);
    } else {
        act->setIconText(stripMnemonic(spec.text));
    }

    if (!spec.iconName.isEmpty()) {
        act->setIcon(IconProvider::instance().icon(spec.iconName));
    }

    if (!spec.shortcut.isEmpty()) {
        act->setShortcut(spec.shortcut);
    }

    const QString tip = formatToolTip(spec.toolTip, spec.text, spec.shortcut);
    act->setToolTip(tip);
    act->setStatusTip(spec.accessibleDescription.isEmpty() ? tip : spec.accessibleDescription);

    act->setCheckable(spec.checkable);
    if (spec.checkable) {
        act->setChecked(spec.checked);
    }
    act->setEnabled(spec.enabled);

    const QString accName =
        spec.accessibleName.isEmpty() ? stripMnemonic(spec.text) : spec.accessibleName;
    const QString accDesc = spec.accessibleDescription.isEmpty() ? tip : spec.accessibleDescription;

    act->setProperty(kPropActionId, spec.id);
    act->setProperty(kPropAccessibleName, accName);
    act->setProperty(kPropAccessibleDescription, accDesc);
    act->setProperty(kPropKeepLabelVisible, spec.keepLabelVisible);

    act->setProperty(kPropShownShortcut, spec.shortcut.toString(QKeySequence::NativeText));
    connect(act, &QAction::changed, act, [act] { syncShortcutText(act); });

    order_.append(spec.id);
    actions_.insert(spec.id, act);
    specs_.insert(spec.id, spec);
    return act;
}

QAction* ActionRegistry::action(const QString& id) const { return actions_.value(id, nullptr); }

const ActionSpec* ActionRegistry::spec(const QString& id) const {
    const auto it = specs_.constFind(id);
    return it == specs_.constEnd() ? nullptr : &it.value();
}

bool ActionRegistry::contains(const QString& id) const { return actions_.contains(id); }

QList<QAction*> ActionRegistry::allActions() const {
    QList<QAction*> out;
    out.reserve(order_.size());
    for (const QString& id : order_) {
        if (QAction* act = actions_.value(id, nullptr)) {
            out.append(act);
        }
    }
    return out;
}

QStringList ActionRegistry::conflictingShortcuts() const {
    QSet<QString> seen;
    QStringList conflicts;
    for (const QString& id : order_) {
        const QAction* act = actions_.value(id, nullptr);
        if (!act || act->shortcut().isEmpty()) continue;
        const QString seq = act->shortcut().toString(QKeySequence::PortableText);
        if (seen.contains(seq)) {
            conflicts.append(seq);
        } else {
            seen.insert(seq);
        }
    }
    return conflicts;
}

void ActionRegistry::applyAccessibility(QWidget* target, const QAction* action) {
    if (!target || !action) return;
    const QString name = action->property(kPropAccessibleName).toString();
    const QString desc = action->property(kPropAccessibleDescription).toString();
    if (!name.isEmpty()) target->setAccessibleName(name);
    if (!desc.isEmpty()) target->setAccessibleDescription(desc);
    if (!action->toolTip().isEmpty()) target->setToolTip(action->toolTip());
}

void ActionRegistry::followShortcut(QWidget* widget, QAction* action, const QString& text) {
    if (!widget || !action) return;
    const auto show = [widget, action, text] {
        const QString key = action->shortcut().toString(QKeySequence::NativeText);
        widget->setToolTip(key.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(text, key));
    };
    connect(action, &QAction::changed, widget, show);
    show();
}

}  // namespace librexpress::ui
