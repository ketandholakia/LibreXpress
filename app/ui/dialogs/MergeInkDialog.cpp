#include "ui/dialogs/MergeInkDialog.h"

#include "ui/widgets/InkPresentation.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>

namespace librexpress::ui {

namespace {
QLabel* wrappedLabel(const char* name, QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);  // ink names come from the PDF
    label->setWordWrap(true);
    return label;
}
}  // namespace

MergeInkDialog::MergeInkDialog(Ink source, std::vector<Ink> targets, Checker checker, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), targets_(std::move(targets)), checker_(std::move(checker)) {
    setObjectName(QStringLiteral("mergeInkDialog"));
    setWindowTitle(tr("Merge into Another Ink"));
    auto* layout = new QVBoxLayout(this);
    auto* grid = new QGridLayout;
    grid->setColumnStretch(2, 1);
    layout->addLayout(grid);

    grid->addWidget(new QLabel(tr("Remove:"), this), 0, 0);
    auto* swatch = new QLabel(this);
    swatch->setObjectName(QStringLiteral("mergeInkSourceSwatch"));
    swatch->setPixmap(inkSwatch(swatch, source_.colour.isValid(), source_.colour));
    swatch->setAccessibleName(tr("Colour of %1").arg(source_.name));
    grid->addWidget(swatch, 0, 1);
    auto* sourceName = wrappedLabel("mergeInkSource", this);
    sourceName->setText(source_.name);
    sourceName->setAccessibleName(tr("Ink to remove: %1").arg(source_.name));
    grid->addWidget(sourceName, 0, 2);

    auto* targetLabel = new QLabel(tr("&Merge into:"), this);
    grid->addWidget(targetLabel, 1, 0);
    targetCombo_ = new QComboBox(this);
    targetCombo_->setObjectName(QStringLiteral("mergeInkTarget"));
    targetCombo_->setAccessibleName(tr("Ink that receives the artwork"));
    targetCombo_->setPlaceholderText(tr("Choose an ink"));
    targetLabel->setBuddy(targetCombo_);
    for (const auto& ink : targets_)
        targetCombo_->addItem(QIcon(inkSwatch(targetCombo_, ink.colour.isValid(), ink.colour)), ink.name);
    targetCombo_->setCurrentIndex(targets_.size() == 1 ? 0 : -1);  // with a choice to make, nobody makes it silently
    grid->addWidget(targetCombo_, 1, 1, 1, 2);

    sentence_ = wrappedLabel("mergeInkSentence", this);
    layout->addWidget(sentence_);
    status_ = wrappedLabel("mergeInkStatus", this);
    layout->addWidget(status_);
    blockers_ = new QListWidget(this);
    blockers_->setObjectName(QStringLiteral("mergeInkBlockers"));
    blockers_->setAccessibleName(tr("Why these inks cannot be merged"));
    blockers_->setWordWrap(true);
    blockers_->setTextElideMode(Qt::ElideNone);
    blockers_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    blockers_->hide();
    layout->addWidget(blockers_, 1);
    layout->addStretch(0);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    merge_ = buttons->addButton(tr("M&erge"), QDialogButtonBox::AcceptRole);
    merge_->setObjectName(QStringLiteral("mergeInkApply"));
    merge_->setAccessibleName(tr("Merge"));
    merge_->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(targetCombo_, &QComboBox::currentIndexChanged, this, &MergeInkDialog::startCheck);

    targetCombo_->setFocus();
    startCheck();
    resize(480, 0);
    fitHeight();
}

MergeInkDialog::~MergeInkDialog() {
    cancel_.requestCancel();
    for (auto& check : running_) check.waitForFinished();
}

QString MergeInkDialog::target() const { return targetCombo_->currentText(); }

void MergeInkDialog::fitHeight() {
    // Wrapped labels report their real height only for a given width.
    layout()->activate();
    const int needed = blockers_->isHidden() ? 0 : 340;
    resize(width(), std::max({height(), needed, layout()->totalHeightForWidth(width())}));
}

void MergeInkDialog::startCheck() {
    cancel_.requestCancel();
    cancel_ = {};
    const int generation = ++generation_;
    merge_->setEnabled(false);
    blockers_->clear();
    blockers_->hide();
    if (targetCombo_->currentIndex() < 0) {
        sentence_->setText(tr("Every %1 object on all pages will print in the ink you choose.").arg(source_.name));
        status_->clear();
        return;
    }
    sentence_->setText(tr("Every %1 object on all pages will print in %2 at the same tint. %1 will be removed.")
                           .arg(source_.name, target()));
    status_->setText(tr("Checking all pages…"));
    fitHeight();

    auto* watcher = new QFutureWatcher<Check>(this);
    connect(watcher, &QFutureWatcher<Check>::finished, this, [this, watcher, generation] {
        if (generation == generation_) showCheck(watcher->result());
        watcher->deleteLater();
    });
    running_.erase(std::remove_if(running_.begin(), running_.end(), [](const auto& f) { return f.isFinished(); }),
                   running_.end());
    running_.push_back(QtConcurrent::run([checker = checker_, ink = target().toUtf8().toStdString(),
                                          token = cancel_.token()] { return checker(ink, token); }));
    watcher->setFuture(running_.back());
}

void MergeInkDialog::showCheck(const Check& check) {
    const auto& report = check.report;
    if (!check.ok) {
        status_->setText(QString::fromStdString(check.error));
        fitHeight();
        return;
    }
    if (!report.blockers.empty()) {
        status_->setText(tr("These inks cannot be merged:"));
        for (const auto& blocker : report.blockers) blockers_->addItem(QString::fromStdString(blocker));
        blockers_->setCurrentRow(0);
        blockers_->show();
        fitHeight();
        return;
    }
    QStringList lines;
    if (report.plainColours + report.mixedColours == 0) {
        lines << tr("Nothing is painted with %1. Only its empty plate will be removed.").arg(source_.name);
    } else {
        if (report.plainColours) lines << tr("%1 plain colour setting(s) will move.").arg(report.plainColours);
        if (report.mixedColours)
            lines << tr("%1 mixed colour setting(s) will be rewritten. Tints combined in %2 of them.")
                         .arg(report.mixedColours).arg(report.combined);
    }
    for (const auto& warning : report.warnings) lines << QString::fromStdString(warning);
    status_->setText(lines.join('\n'));
    fitHeight();
    merge_->setEnabled(true);
}

}  // namespace librexpress::ui
