#include "ui/panels/ComparePanel.h"

#include "ui/theme/ThemeManager.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

namespace {

using State = pdffix::PageCompareResult::State;
constexpr int kPageRole = Qt::UserRole;      // index within the report
constexpr int kAreaRole = Qt::UserRole + 1;  // -1 = not an area

QString text(const std::string& s) { return QString::fromStdString(s); }

QString percent(int levels) { return QString::number(levels / 2.55, 'f', levels < 26 ? 1 : 0); }

QString millimetres(float pt) { return QString::number(pt * 25.4 / 72.0, 'f', 1); }

/** A button that runs one of the window's actions and follows its state, with a caption that fits the panel. */
void bind(QPushButton* button, QAction* action) {
    const auto follow = [button, action] {
        button->setEnabled(action->isEnabled());
        button->setCheckable(action->isCheckable());
        button->setChecked(action->isChecked());
        button->setToolTip(action->toolTip());
    };
    follow();
    QObject::connect(action, &QAction::changed, button, follow);
    QObject::connect(button, &QPushButton::clicked, action, [follow, action] {
        action->trigger();
        follow();  // the action may have refused
    });
}

/** "Brand Red was removed from page 1." Other pages may still use the ink, so the pages are part of the statement. */
QStringList inkSentences(const pdffix::PdfCompareReport& report, bool removed) {
    std::vector<std::pair<QString, std::vector<int>>> inks;
    for (const auto& page : report.pages)
        for (const auto& name : removed ? page.removedInks : page.addedInks) {
            const auto known = std::find_if(inks.begin(), inks.end(), [&](const auto& ink) { return ink.first == text(name); });
            if (known == inks.end()) inks.push_back({text(name), {page.pageIndex}});
            else known->second.push_back(page.pageIndex);
        }
    if (inks.size() > 3)
        return {removed ? ComparePanel::tr("%1 inks were removed.").arg(inks.size()) : ComparePanel::tr("%1 inks were added.").arg(inks.size())};
    QStringList lines;
    for (const auto& [name, pages] : inks) {
        if (report.pages.size() == 1)
            lines << (removed ? ComparePanel::tr("%1 was removed.") : ComparePanel::tr("%1 was added.")).arg(name);
        else if (pages.size() == 1)
            lines << (removed ? ComparePanel::tr("%1 was removed from page %2.") : ComparePanel::tr("%1 was added on page %2.")).arg(name).arg(pages[0] + 1);
        else
            lines << (removed ? ComparePanel::tr("%1 was removed from %2 pages.") : ComparePanel::tr("%1 was added on %2 pages.")).arg(name).arg(pages.size());
    }
    return lines;
}

QTreeWidgetItem* addRow(QTreeWidgetItem* parent, const QString& label, int page, int area = -1) {
    auto* item = new QTreeWidgetItem(parent, {label});
    item->setToolTip(0, label);
    item->setData(0, kPageRole, page);
    item->setData(0, kAreaRole, area);
    return item;
}

}  // namespace

ComparePanel::ComparePanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(t.spaceSm);

    const auto label = [this](const char* name, const char* style) {
        auto* result = new QLabel(this);
        result->setObjectName(QString::fromLatin1(name));
        result->setTextFormat(Qt::PlainText);  // ink and file names come from outside
        result->setWordWrap(true);
        if (style) result->setProperty(style, true);
        return result;
    };
    intro_ = label("compareIntro", "lxPanelEmptyState");
    intro_->setText(tr("Compare the open PDF with another version. The differences that would print are listed ink by "
                       "ink. Neither PDF is changed."));
    layout->addWidget(intro_);
    reference_ = label("compareReference", nullptr);
    layout->addWidget(reference_);

    chooseButton_ = new QPushButton(this);
    chooseButton_->setObjectName(QStringLiteral("compareChoose"));
    layout->addWidget(chooseButton_);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    pagesCombo_ = new QComboBox(this);
    pagesCombo_->setObjectName(QStringLiteral("comparePages"));
    pagesCombo_->addItems({tr("All pages"), tr("Current page")});
    form->addRow(tr("&Pages:"), pagesCombo_);
    levelsCombo_ = new QComboBox(this);
    levelsCombo_->setObjectName(QStringLiteral("compareLevels"));
    levelsCombo_->addItem(tr("Fine (from about 1% ink)"), 2);
    levelsCombo_->addItem(tr("Normal (from about 2.5% ink)"), 5);
    levelsCombo_->addItem(tr("Coarse (from about 5.5% ink)"), 13);
    levelsCombo_->setToolTip(tr("Smaller tint changes are not listed"));
    form->addRow(tr("&Sensitivity:"), levelsCombo_);
    layout->addLayout(form);

    auto* buttons = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& caption) {
        auto* result = new QPushButton(caption, this);
        result->setObjectName(QString::fromLatin1(name));
        buttons->addWidget(result);
        return result;
    };
    againButton_ = button("compareAgain", tr("Compare &again"));
    closeButton_ = button("compareClose", tr("&Close comparison"));
    layout->addLayout(buttons);

    auto* running = new QHBoxLayout;
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("compareProgress"));
    progress_->setAccessibleName(tr("Comparison progress"));
    progress_->setRange(0, 1000);
    progress_->setTextVisible(false);
    running->addWidget(progress_, 1);
    cancelButton_ = new QPushButton(tr("Cancel"), this);
    cancelButton_->setObjectName(QStringLiteral("compareCancel"));
    running->addWidget(cancelButton_);
    layout->addLayout(running);

    summary_ = label("compareSummary", "lxInfoCard");
    summary_->setAccessibleName(tr("Comparison result"));
    layout->addWidget(summary_);
    details_ = label("compareDetails", "lxPanelMuted");
    layout->addWidget(details_);

    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("compareTree"));
    tree_->setAccessibleName(tr("Pages and differences"));
    tree_->setColumnCount(1);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setTextElideMode(Qt::ElideRight);
    layout->addWidget(tree_, 1);
    filler_ = new QWidget(this);  // keeps the rest at the top while there is no list
    layout->addWidget(filler_, 1);

    auto* steps = new QHBoxLayout;
    const auto step = [&](const char* name, const QString& caption) {
        auto* result = new QPushButton(caption, this);
        result->setObjectName(QString::fromLatin1(name));
        result->setProperty("lxPanelAction", true);
        steps->addWidget(result);
        return result;
    };
    showButton_ = step("compareShowReference", tr("Show reference"));
    steps->addStretch(1);
    previousButton_ = step("comparePrevious", tr("Previous"));
    position_ = label("comparePosition", "lxPanelMuted");
    position_->setWordWrap(false);
    steps->addWidget(position_);
    nextButton_ = step("compareNext", tr("Next"));
    layout->addLayout(steps);

    connect(againButton_, &QPushButton::clicked, this, &ComparePanel::compareAgainRequested);
    connect(closeButton_, &QPushButton::clicked, this, &ComparePanel::closeRequested);
    connect(cancelButton_, &QPushButton::clicked, this, &ComparePanel::cancelRequested);
    connect(tree_, &QTreeWidget::itemExpanded, this, &ComparePanel::fillPage);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) { onItemSelected(item); });
    // A click on the row that is already current goes there again, for example after moving the page.
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) { onItemSelected(item); });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { onItemSelected(item); });
    updateState();
}

void ComparePanel::setActions(QAction* choose, QAction* showReference, QAction* previous, QAction* next) {
    bind(chooseButton_, choose);
    bind(showButton_, showReference);
    bind(previousButton_, previous);
    bind(nextButton_, next);
    previousButton_->setAccessibleName(tr("Previous difference"));
    nextButton_->setAccessibleName(tr("Next difference"));
}

bool ComparePanel::allPages() const { return pagesCombo_->currentIndex() == 0; }
int ComparePanel::allowedLevels() const { return levelsCombo_->currentData().toInt(); }
QString ComparePanel::summary() const { return summary_->text(); }

void ComparePanel::setReference(const QString& path) {
    referencePath_ = path;
    updateState();
}

void ComparePanel::setRunning(bool running) {
    running_ = running;
    if (running) progress_->setValue(0);
    updateState();
}

void ComparePanel::setProgress(double done) { progress_->setValue(static_cast<int>(done * 1000)); }

void ComparePanel::setStale(bool stale) {
    stale_ = stale;
    updateState();
}

void ComparePanel::setReport(const pdffix::PdfCompareReport* report, const QString& message) {
    const QSignalBlocker blocker(tree_);
    report_ = report;
    message_ = message;
    stale_ = false;
    areaCount_ = 0;
    tree_->clear();
    if (report) {
        for (const auto& note : report->notes) addRow(tree_->invisibleRootItem(), tr("Note: %1").arg(text(note)), -1);
        QTreeWidgetItem* first = nullptr;
        for (size_t i = 0; i < report->pages.size(); ++i) {
            const auto& page = report->pages[i];
            areaCount_ += static_cast<int>(page.areas.size());
            QString what;
            if (page.onlyInCurrent) what = tr("only in this PDF");
            else if (page.onlyInReference) what = tr("only in the reference");
            else if (page.state == State::NoDifferenceFound) what = tr("no differences found");
            else if (page.state == State::NotCompared) what = tr("not compared. %1").arg(text(page.reason));
            else if (page.moreAreas) what = tr("more than %1 areas differ").arg(page.areas.size());
            else if (page.areas.size() == 1) what = tr("1 area differs");
            else if (page.areas.empty()) what = tr("inks differ");
            else what = tr("%1 areas differ").arg(page.areas.size());
            auto* item = addRow(tree_->invisibleRootItem(), tr("Page %1: %2").arg(page.pageIndex + 1).arg(what), static_cast<int>(i));
            const bool hasRows = !page.areas.empty() || !page.addedInks.empty() || !page.removedInks.empty() || !page.notes.empty();
            // The rows are made when the page is opened: there can be a thousand on every page.
            if (hasRows) item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            if (page.state != State::NoDifferenceFound) {
                QFont font = item->font(0);
                font.setBold(true);
                item->setFont(0, font);
                if (!first && hasRows) first = item;
            }
        }
        if (first) {
            fillPage(first);
            first->setExpanded(true);
        }
    }
    position_->clear();
    updateState();
}

void ComparePanel::fillPage(QTreeWidgetItem* item) {
    const int index = item->data(0, kPageRole).toInt();
    if (!report_ || item->parent() || item->childCount() > 0 || index < 0) return;
    const auto& page = report_->pages[static_cast<size_t>(index)];
    for (const auto& ink : page.removedInks) addRow(item, tr("Ink removed: %1").arg(text(ink)), index);
    for (const auto& ink : page.addedInks) addRow(item, tr("Ink added: %1").arg(text(ink)), index);
    for (const auto& ink : page.changedInks)
        addRow(item, tr("Ink changed: %1 (by up to %2%)").arg(text(ink.ink), percent(ink.largestLevels)), index);
    for (const auto& note : page.notes) addRow(item, tr("Note: %1").arg(text(note)), index);
    for (size_t i = 0; i < page.areas.size(); ++i) {
        const auto& area = page.areas[i];
        QStringList inks, amounts;
        for (const auto& ink : area.inks) {
            inks << text(ink.ink);
            amounts << tr("%1 by up to %2%").arg(text(ink.ink), percent(ink.largestLevels));
        }
        auto* row = addRow(item, tr("%1.  x %2  y %3 mm: %4").arg(i + 1).arg(millimetres(area.x0Pt), millimetres(area.y0Pt),
                                                                       inks.join(QStringLiteral(", "))),
                           index, static_cast<int>(i));
        row->setToolTip(0, tr("%1 x %2 mm, %3 mm from the left and %4 mm from the top\n%5")
                               .arg(millimetres(area.x1Pt - area.x0Pt), millimetres(area.y1Pt - area.y0Pt),
                                    millimetres(area.x0Pt), millimetres(area.y0Pt), amounts.join('\n')));
    }
    if (page.moreAreas) addRow(item, tr("More areas differ and are not listed."), index);
}

void ComparePanel::onItemSelected(QTreeWidgetItem* item) {
    if (!item || selecting_) return;
    const int page = item->data(0, kPageRole).toInt(), area = item->data(0, kAreaRole).toInt();
    if (area >= 0) emit areaActivated(page, area);
    else if (page >= 0) emit pageActivated(page);
}

void ComparePanel::setCurrentArea(int page, int area) {
    if (!report_ || area < 0) {
        position_->clear();
        return;
    }
    int number = area + 1;
    for (int i = 0; i < page; ++i) number += static_cast<int>(report_->pages[static_cast<size_t>(i)].areas.size());
    position_->setText(tr("%1 of %2").arg(number).arg(areaCount_));

    selecting_ = true;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = tree_->topLevelItem(i);
        if (item->data(0, kPageRole).toInt() != page) continue;
        fillPage(item);
        item->setExpanded(true);
        for (int j = 0; j < item->childCount(); ++j) {
            if (item->child(j)->data(0, kAreaRole).toInt() != area) continue;
            tree_->setCurrentItem(item->child(j));
            break;
        }
        break;
    }
    selecting_ = false;
}

QString ComparePanel::summaryText() const {
    if (!report_) return message_;
    const auto pages = [](int count) { return count == 1 ? tr("1 page") : tr("%1 pages").arg(count); };
    const int total = static_cast<int>(report_->pages.size());
    const int different = report_->count(State::Different), skipped = report_->count(State::NotCompared);
    QStringList lines;
    if (report_->cancelled) lines << tr("Cancelled: %1 of %2 compared.").arg(total - skipped).arg(pages(total));
    if (different > 0) lines << (total == 1 ? tr("Page %1 differs.").arg(report_->pages[0].pageIndex + 1)
                                            : different == 1 ? tr("1 of %1 pages differs.").arg(total)
                                                             : tr("%1 of %2 pages differ.").arg(different).arg(total));
    else if (skipped < total) lines << (skipped ? tr("No differences found on the other pages.") : tr("No differences found."));

    lines << inkSentences(*report_, true) << inkSentences(*report_, false);
    if (skipped > 0 && !report_->cancelled)
        lines << (skipped == 1 ? tr("1 page was not compared, so this result is incomplete.")
                               : tr("%1 pages were not compared, so this result is incomplete.").arg(skipped));
    return lines.join(' ');
}

void ComparePanel::updateState() {
    const bool open = !referencePath_.isEmpty();
    const QFileInfo file(referencePath_);
    intro_->setVisible(!open);
    chooseButton_->setText(open ? tr("Choose another PDF...") : tr("Choose a PDF..."));
    reference_->setVisible(open);
    reference_->setText(tr("Reference: %1").arg(file.fileName()) + '\n' + QDir::toNativeSeparators(file.absolutePath()));
    reference_->setToolTip(QDir::toNativeSeparators(referencePath_));
    againButton_->setVisible(open && !running_);
    closeButton_->setVisible(open && !running_);
    pagesCombo_->setEnabled(!running_);
    levelsCombo_->setEnabled(!running_);
    progress_->setVisible(running_);
    cancelButton_->setVisible(running_);

    QString summary = summaryText();
    if (stale_) summary.prepend(tr("Out of date: one of the two PDFs was saved after the comparison. Compare again.") + '\n');
    summary_->setText(summary);
    summary_->setVisible(open && !running_ && !summary.isEmpty());
    QString details;
    if (report_) {
        double ppi = 0;
        for (const auto& page : report_->pages)
            if (page.ppi > 0) ppi = ppi > 0 ? std::min(ppi, page.ppi) : page.ppi;
        if (ppi > 0)
            details = tr("Compared at %1 ppi. Tint differences under %2% ink are not listed. Unsaved changes are not included.")
                          .arg(std::lround(ppi)).arg(percent(report_->allowedLevels + 1));
    }
    details_->setText(details);
    details_->setVisible(open && !running_ && !details.isEmpty());
    tree_->setVisible(open);
    tree_->setEnabled(!running_);
    for (QWidget* widget : {static_cast<QWidget*>(showButton_), static_cast<QWidget*>(previousButton_),
                            static_cast<QWidget*>(nextButton_), static_cast<QWidget*>(position_)})
        widget->setVisible(open);
    filler_->setVisible(!open);
}

}  // namespace librexpress::ui
