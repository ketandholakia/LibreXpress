#include "TrappingDialog.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

TrappingPreview::TrappingPreview(QImage page, QSizeF pagePt, QWidget* parent)
    : QWidget(parent), page_(std::move(page)), pagePt_(pagePt) {
    setAccessibleName(tr("Trapping preview"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void TrappingPreview::setPlan(const pdffix::TrappingPlan* plan) {
    if (plan) plan_ = *plan;
    else plan_.reset();
    update();
}

void TrappingPreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), palette().window());

    const QRectF avail = rect().adjusted(8, 8, -8, -8);
    if (pagePt_.width() <= 0 || pagePt_.height() <= 0 || avail.width() <= 0 || avail.height() <= 0) return;
    const double scale = std::min(avail.width() / pagePt_.width(), avail.height() / pagePt_.height());
    const double dw = pagePt_.width() * scale;
    const double dh = pagePt_.height() * scale;
    const QRectF pageRect(avail.center().x() - dw / 2.0, avail.center().y() - dh / 2.0, dw, dh);

    painter.save();
    painter.setClipRect(pageRect);
    painter.fillRect(pageRect, Qt::white);
    if (!page_.isNull()) painter.drawImage(pageRect, page_);

    const auto toScreen = [&](double px, double py) {
        return QPointF(pageRect.left() + px * scale, pageRect.top() + py * scale);
    };

    if (plan_) {
        // Draw planned trap strips in a strong highlight colour.
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        for (const auto& st : plan_->strips) {
            for (const auto& loop : st.contours) {
                if (loop.points.size() < 3) continue;
                path.moveTo(toScreen(loop.points[0].x, loop.points[0].y));
                for (size_t i = 1; i < loop.points.size(); ++i) path.lineTo(toScreen(loop.points[i].x, loop.points[i].y));
                path.closeSubpath();
            }
        }
        painter.setPen(QPen(QColor(255, 0, 180), 1.5));
        painter.setBrush(QColor(255, 0, 180, 160));
        painter.drawPath(path);

        // Mark skipped thin/small-text edges in orange.
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(230, 120, 0), 1.5, Qt::DashLine));
        for (const auto& r : plan_->skippedThinRects) {
            painter.drawRect(QRectF(toScreen(r[0], r[1]), toScreen(r[2], r[3])).adjusted(-2, -2, 2, 2));
        }
        // Mark skipped gradient/image edges in blue.
        painter.setPen(QPen(QColor(0, 100, 220), 1.5, Qt::DotLine));
        for (const auto& r : plan_->skippedNonFlatRects) {
            painter.drawRect(QRectF(toScreen(r[0], r[1]), toScreen(r[2], r[3])).adjusted(-1, -1, 1, 1));
        }
    }
    painter.restore();
    painter.setPen(QPen(palette().mid().color(), 1.0));
    painter.drawRect(pageRect);
}

TrappingDialog::TrappingDialog(Source source, Planner planner, Writer writer, NameChooser chooser, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), planner_(std::move(planner)), writer_(std::move(writer)),
      chooser_(std::move(chooser)) {
    setWindowTitle(tr("Trapping"));
    resize(1180, 740);

    auto* root = new QHBoxLayout(this);
    settings_ = new QWidget(this);
    auto* left = new QVBoxLayout(settings_);
    left->setContentsMargins(0, 0, 0, 0);

    auto* optGroup = new QGroupBox(tr("Trap settings"), settings_);
    auto* optForm = new QFormLayout(optGroup);
    width_ = new QDoubleSpinBox(optGroup);
    width_->setObjectName(QStringLiteral("trWidth"));
    width_->setAccessibleName(tr("Trap width"));
    width_->setRange(0.01, 1.0);
    width_->setSingleStep(0.05);
    width_->setDecimals(2);
    width_->setValue(0.15);
    width_->setSuffix(QStringLiteral(" mm"));
    optForm->addRow(tr("Width:"), width_);
    left->addWidget(optGroup);

    auto* inksGroup = new QGroupBox(tr("Inks to trap"), settings_);
    auto* inksLayout = new QVBoxLayout(inksGroup);
    inkList_ = new QListWidget(inksGroup);
    inkList_->setObjectName(QStringLiteral("trInkList"));
    inkList_->setAccessibleName(tr("Inks to trap"));
    inkList_->setMaximumHeight(110);
    for (const auto& ink : source_.inks) {
        const QString title = QString::fromStdString(pdffix::layoutInkTitle(ink));
        auto* item = new QListWidgetItem(title, inkList_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool excl = pdffix::isTrapExcludedInkName(title.toUtf8().toStdString()) ||
                          (source_.isTechnical && source_.isTechnical(title));
        item->setCheckState(excl ? Qt::Unchecked : Qt::Checked);
    }
    inksLayout->addWidget(inkList_);
    left->addWidget(inksGroup);

    auto* pairsGroup = new QGroupBox(tr("Colour pairs"), settings_);
    auto* pairsLayout = new QVBoxLayout(pairsGroup);
    pairsTable_ = new QTableWidget(0, 3, pairsGroup);
    pairsTable_->setObjectName(QStringLiteral("trPairsTable"));
    pairsTable_->setAccessibleName(tr("Colour pairs"));
    pairsTable_->setHorizontalHeaderLabels({tr("Colour A"), tr("Colour B"), tr("Direction")});
    pairsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    pairsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    pairsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    pairsTable_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pairsTable_->verticalHeader()->setVisible(false);
    pairsTable_->setSelectionMode(QAbstractItemView::NoSelection);
    pairsLayout->addWidget(pairsTable_);
    left->addWidget(pairsGroup, 1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(settings_);
    scroll->setMinimumWidth(500);
    scroll->setMaximumWidth(580);
    root->addWidget(scroll);

    auto* right = new QVBoxLayout();
    preview_ = new TrappingPreview(source_.page, source_.pagePt, this);
    preview_->setObjectName(QStringLiteral("trPreview"));
    right->addWidget(preview_, 1);

    summary_ = new QLabel(tr("Finding flat colour areas..."), this);
    summary_->setObjectName(QStringLiteral("trSummary"));
    summary_->setWordWrap(true);
    right->addWidget(summary_);
    warnings_ = new QLabel(this);
    warnings_->setObjectName(QStringLiteral("trWarnings"));
    warnings_->setWordWrap(true);
    right->addWidget(warnings_);
    auto* note = new QLabel(tr("Do not use this if your RIP or plate maker already traps. Two sets of traps make wrong plates."), this);
    note->setWordWrap(true);
    right->addWidget(note);
    failure_ = new QLabel(this);
    failure_->setObjectName(QStringLiteral("trFailure"));
    failure_->setWordWrap(true);
    failure_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    right->addWidget(failure_);

    progress_ = new QProgressBar(this);
    progress_->setRange(0, 100);
    progress_->setVisible(false);
    right->addWidget(progress_);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    cancelButton_ = new QPushButton(tr("Cancel"), this);
    create_ = new QPushButton(tr("Create PDF..."), this);
    create_->setObjectName(QStringLiteral("trCreate"));
    create_->setDefault(true);
    create_->setEnabled(false);
    buttons->addWidget(cancelButton_);
    buttons->addWidget(create_);
    right->addLayout(buttons);
    root->addLayout(right, 1);

    loadSettings();

    planTimer_.setSingleShot(true);
    planTimer_.setInterval(250);
    connect(&planTimer_, &QTimer::timeout, this, &TrappingDialog::startPlan);
    connect(&planWatcher_, &QFutureWatcher<Planned>::finished, this, &TrappingDialog::planFinished);
    connect(&writeWatcher_, &QFutureWatcher<Written>::finished, this, &TrappingDialog::writeFinished);
    connect(&progressTimer_, &QTimer::timeout, this, [this] {
        if (done_) progress_->setValue(static_cast<int>(done_->load() * 100));
    });

    connect(width_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &TrappingDialog::schedulePlan);
    connect(inkList_, &QListWidget::itemChanged, this, &TrappingDialog::schedulePlan);
    connect(create_, &QPushButton::clicked, this, &TrappingDialog::create);
    connect(cancelButton_, &QPushButton::clicked, this, &TrappingDialog::reject);

    startPlan();
}

TrappingDialog::~TrappingDialog() {
    planCancel_.requestCancel();
    writeCancel_.requestCancel();
    if (planWatcher_.isRunning()) planWatcher_.waitForFinished();
    if (writeWatcher_.isRunning()) writeWatcher_.waitForFinished();
}

pdffix::TrappingOptions TrappingDialog::options() const {
    pdffix::TrappingOptions o;
    o.pageIndex = source_.pageIndex;
    o.widthMm = width_->value();
    o.pairOverrides = pairOverrides_;
    o.useExplicitInkSelection = true;
    for (int i = 0; i < inkList_->count(); ++i) {
        const auto* item = inkList_->item(i);
        const std::string name = item->text().toUtf8().toStdString();
        if (item->checkState() == Qt::Checked) o.enabledInks.push_back(name);
        else o.disabledInks.push_back(name);
    }
    return o;
}

void TrappingDialog::schedulePlan() {
    create_->setEnabled(false);
    if (planWatcher_.isRunning()) {
        planPending_ = true;
        planCancel_.requestCancel();
        return;
    }
    planTimer_.start();
}

void TrappingDialog::startPlan() {
    if (!planner_ || writeWatcher_.isRunning()) return;
    planPending_ = false;
    planCancel_ = {};
    failure_->clear();
    summary_->setText(tr("Calculating traps..."));
    const auto opts = options();
    const auto cancel = planCancel_.token();
    const auto fn = planner_;
    planWatcher_.setFuture(QtConcurrent::run([fn, opts, cancel] {
        Planned r;
        r.ok = fn(opts, cancel, {}, &r.plan, &r.error);
        return r;
    }));
}

void TrappingDialog::planFinished() {
    const Planned r = planWatcher_.result();
    if (planPending_) {
        startPlan();
        return;
    }
    if (!r.ok) {
        plan_.reset();
        preview_->setPlan(nullptr);
        failure_->setText(QString::fromStdString(r.error));
        summary_->clear();
        warnings_->clear();
        create_->setEnabled(false);
        return;
    }
    plan_ = r.plan;
    preview_->setPlan(&*plan_);
    updatePairsTable();
    updateSummary();
    create_->setEnabled(!plan_->strips.empty());
}

void TrappingDialog::updatePairsTable() {
    pairsTable_->setRowCount(0);
    if (!plan_) return;
    const auto swatch = [](const pdffix::TrapColor& c) {
        QPixmap pm(14, 14);
        pm.fill(QColor(c.rgb[0], c.rgb[1], c.rgb[2]));
        return QIcon(pm);
    };
    const auto formatColor = [&](const pdffix::TrapColor& c) {
        QStringList parts;
        const size_t n = std::min(c.tints.size(), plan_->inks.size());
        for (size_t i = 0; i < n; ++i) {
            if (c.tints[i] == 0) continue;
            const int pct = static_cast<int>(std::lround(c.tints[i] * 100.0 / 255.0));
            if (pct <= 0) continue;
            parts.push_back(QStringLiteral("%1 %2%").arg(QString::fromStdString(pdffix::layoutInkTitle(plan_->inks[i]))).arg(pct));
        }
        return parts.isEmpty() ? tr("Paper") : parts.join(QStringLiteral(" + "));
    };
    pairsTable_->setRowCount(static_cast<int>(plan_->pairs.size()));
    for (int i = 0; i < static_cast<int>(plan_->pairs.size()); ++i) {
        const auto& pair = plan_->pairs[i];
        auto* itemA = new QTableWidgetItem(swatch(pair.colorA), formatColor(pair.colorA));
        auto* itemB = new QTableWidgetItem(swatch(pair.colorB), formatColor(pair.colorB));
        itemA->setToolTip(tr("ND %1").arg(pair.colorA.density, 0, 'f', 2));
        itemB->setToolTip(tr("ND %1").arg(pair.colorB.density, 0, 'f', 2));
        pairsTable_->setItem(i, 0, itemA);
        pairsTable_->setItem(i, 1, itemB);

        auto* combo = new QComboBox(pairsTable_);
        combo->setObjectName(QStringLiteral("trPairDir%1").arg(i));
        combo->addItem(pair.equalDensity ? tr("Undecided") : tr("Auto"),
                       static_cast<int>(pdffix::TrapDirection::Auto));
        combo->setItemData(0,
                           pair.equalDensity ? tr("Equal density: choose a direction to trap this pair")
                                             : tr("Lighter colour spreads into darker colour"),
                           Qt::ToolTipRole);
        combo->setToolTip(pair.equalDensity ? tr("Equal density: choose a direction to trap this pair")
                                            : tr("Auto: lighter colour spreads into darker colour"));
        combo->addItem(tr("A -> B"), static_cast<int>(pdffix::TrapDirection::AToB));
        combo->addItem(tr("B -> A"), static_cast<int>(pdffix::TrapDirection::BToA));
        combo->addItem(tr("Off"), static_cast<int>(pdffix::TrapDirection::Off));

        auto ovIt = pairOverrides_.find(pair.key);
        const pdffix::TrapDirection cur = (ovIt != pairOverrides_.end()) ? ovIt->second : pdffix::TrapDirection::Auto;
        const int idx = combo->findData(static_cast<int>(cur));
        combo->setCurrentIndex(idx >= 0 ? idx : 0);

        const std::string key = pair.key;
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, combo, key](int ci) {
            const auto dir = static_cast<pdffix::TrapDirection>(combo->itemData(ci).toInt());
            if (dir == pdffix::TrapDirection::Auto) pairOverrides_.erase(key);
            else pairOverrides_[key] = dir;
            schedulePlan();
        });
        pairsTable_->setCellWidget(i, 2, combo);
    }
    pairsTable_->resizeColumnsToContents();
}

void TrappingDialog::updateSummary() {
    if (!plan_) return;
    int activePairs = 0;
    for (const auto& p : plan_->pairs)
        if (p.active) ++activePairs;
    summary_->setText(tr("Pairs: %1 | Active traps: %2 | Skipped thin: %3 | Skipped gradient/image: %4")
                          .arg(plan_->pairs.size())
                          .arg(activePairs)
                          .arg(plan_->skippedThinCount)
                          .arg(plan_->skippedNonFlatCount));
    QStringList lines;
    for (const auto& w : plan_->warnings) lines.push_back(QString::fromStdString(w));
    warnings_->setText(lines.join(QStringLiteral("\n")));
}

void TrappingDialog::create() {
    if (!plan_ || plan_->strips.empty() || !writer_ || !chooser_) return;
    const auto opts = options();
    const QString out = chooser_(opts);
    if (out.isEmpty()) return;
    saveSettings();
    output_ = out;
    settings_->setEnabled(false);
    create_->setEnabled(false);
    progress_->setValue(0);
    progress_->setVisible(true);
    failure_->clear();
    writeCancel_ = {};
    done_ = std::make_shared<std::atomic<double>>(0.0);
    progressTimer_.start(100);
    const auto planCopy = *plan_;
    const auto cancel = writeCancel_.token();
    const auto done = done_;
    const auto fn = writer_;
    writeWatcher_.setFuture(QtConcurrent::run([fn, out, opts, planCopy, cancel, done] {
        Written r;
        r.ok = fn(out, opts, planCopy, cancel, [done](double p) { done->store(p); }, &r.error);
        return r;
    }));
}

void TrappingDialog::writeFinished() {
    progressTimer_.stop();
    progress_->setVisible(false);
    settings_->setEnabled(true);
    const Written r = writeWatcher_.result();
    if (!r.ok) {
        failure_->setText(QString::fromStdString(r.error));
        create_->setEnabled(plan_ && !plan_->strips.empty());
        if (closing_) QDialog::reject();
        return;
    }
    accept();
}

void TrappingDialog::reject() {
    if (writeWatcher_.isRunning()) {
        closing_ = true;
        writeCancel_.requestCancel();
        return;
    }
    planCancel_.requestCancel();
    QDialog::reject();
}

void TrappingDialog::loadSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("Trapping"));
    width_->setValue(s.value(QStringLiteral("widthMm"), 0.15).toDouble());
    s.endGroup();
}

void TrappingDialog::saveSettings() const {
    QSettings s;
    s.beginGroup(QStringLiteral("Trapping"));
    s.setValue(QStringLiteral("widthMm"), width_->value());
    s.endGroup();
}

}  // namespace librexpress::ui
