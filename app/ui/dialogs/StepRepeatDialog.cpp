#include "ui/dialogs/StepRepeatDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

namespace {
constexpr double kPtPerMm = 72.0 / 25.4;
const QColor kLabelOutline(0, 102, 230);  // on artwork, so the same in every theme

QRectF rectOf(const double r[4]) { return {QPointF(r[0], r[1]), QPointF(r[2], r[3])}; }

QLabel* messageLabel(const char* name, QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->hide();
    return label;
}
void setMessage(QLabel* label, const QString& text) {
    label->setText(text);
    label->setVisible(!text.isEmpty());
}
QString millimetres(double points) { return QLocale().toString(points / kPtPerMm, 'f', 1); }
}  // namespace

// ---- preview ----------------------------------------------------------------------------------------------

StepRepeatPreview::StepRepeatPreview(Kind kind, QImage page, QSizeF pagePt, QWidget* parent)
    : QWidget(parent), kind_(kind), page_(std::move(page)), pagePt_(pagePt) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void StepRepeatPreview::show(const QRectF& labelPt, const pdffix::StepRepeatPlan* plan, int rotation, double bleedPt) {
    label_ = labelPt;
    plan_ = plan ? std::optional(*plan) : std::nullopt;
    rotation_ = rotation;
    bleed_ = bleedPt;
    update();
}

void StepRepeatPreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (kind_ == Kind::Page) paintPage(painter);
    else paintLayout(painter);
}

void StepRepeatPreview::paintPage(QPainter& painter) {
    if (pagePt_.isEmpty()) return;
    const double scale = std::min((width() - 8) / pagePt_.width(), (height() - 8) / pagePt_.height());
    const QSizeF size = pagePt_ * scale;
    const QRectF page(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
    painter.fillRect(page, Qt::white);
    painter.drawImage(page, page_);
    if (!label_.isEmpty()) {
        const QRectF label(page.topLeft() + label_.topLeft() * scale, label_.size() * scale);
        QPainterPath rest;
        rest.addRect(page);
        rest.addRect(label);  // odd-even: everything but the label
        painter.fillPath(rest, QColor(40, 40, 40, 130));
        painter.setPen(QPen(kLabelOutline, 2));
        painter.drawRect(label);
    }
    painter.setPen(palette().color(QPalette::Mid));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(page);
}

void StepRepeatPreview::paintLayout(QPainter& painter) {
    if (!plan_) {
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("No layout yet"));
        return;
    }
    constexpr double kArrowRoom = 26;
    const double scale = std::min((width() - 8 - kArrowRoom) / plan_->pageWidthPt, (height() - 8) / plan_->pageHeightPt);
    const QSizeF size = QSizeF(plan_->pageWidthPt, plan_->pageHeightPt) * scale;
    const QPointF origin((width() - kArrowRoom - size.width()) / 2 + kArrowRoom, (height() - size.height()) / 2);
    const QRectF page(origin, size);
    painter.fillRect(page, Qt::white);

    // One picture of the label with its bleed, small enough to be drawn many times.
    const QRectF area = label_.adjusted(-bleed_, -bleed_, bleed_, bleed_);
    const double ratio = devicePixelRatioF();
    QImage picture((area.size() * scale * ratio).toSize().expandedTo({1, 1}), QImage::Format_ARGB32_Premultiplied);
    picture.fill(Qt::transparent);
    if (!pagePt_.isEmpty() && !page_.isNull()) {
        QPainter small(&picture);
        small.setRenderHint(QPainter::SmoothPixmapTransform);
        small.scale(picture.width() / area.width(), picture.height() / area.height());
        small.translate(-area.topLeft());
        small.drawImage(QRectF(QPointF(0, 0), pagePt_), page_);
    }
    const QPen cut(kLabelOutline, 1);
    for (const auto& copy : plan_->copies) {
        const QRectF label = rectOf(copy.labelPt), clip = rectOf(copy.clipPt);
        painter.save();
        painter.setClipRect(QRectF(origin + clip.topLeft() * scale, clip.size() * scale).intersected(page));
        painter.translate(origin + label.center() * scale);
        painter.rotate(rotation_);
        painter.drawImage(QRectF(QPointF(-area.width() / 2, -area.height() / 2) * scale, area.size() * scale), picture);
        painter.restore();
        painter.setPen(cut);
        painter.drawRect(QRectF(origin + label.topLeft() * scale, label.size() * scale));
    }
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(page);

    // The web runs up or down the page; which of the two is up to the press.
    const double x = page.left() - 9, middle = page.center().y();
    const double length = std::min(size.height() / 2, 60.0);
    painter.setPen(QPen(palette().color(QPalette::WindowText), 1.5));
    painter.drawLine(QPointF(x, middle - length), QPointF(x, middle + length));
    for (const int end : {-1, 1})
        for (const int side : {-1, 1})
            painter.drawLine(QPointF(x, middle + end * length), QPointF(x + side * 4, middle + end * (length - 6)));
}

// ---- window -----------------------------------------------------------------------------------------------

StepRepeatDialog::StepRepeatDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), writer_(std::move(writer)), chooser_(std::move(chooser)) {
    setObjectName(QStringLiteral("stepRepeatDialog"));
    setWindowTitle(tr("Step and Repeat - Page %1").arg(source_.pageIndex + 1));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* all = new QVBoxLayout(this);
    auto* sides = new QHBoxLayout;
    all->addLayout(sides, 1);

    settings_ = new QWidget(this);
    auto* left = new QVBoxLayout(settings_);
    left->setContentsMargins(0, 0, 0, 0);
    sides->addWidget(settings_);

    const auto lengthField = [this](const char* name, const QString& what, double maximumMm, int decimals) {
        auto* field = new QDoubleSpinBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setAccessibleName(what);
        field->setRange(0, maximumMm);
        field->setDecimals(decimals);
        field->setSuffix(tr(" mm"));
        field->setKeyboardTracking(false);
        return field;
    };
    const auto countField = [this](const char* name, const QString& what) {
        auto* field = new QSpinBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setAccessibleName(what);
        field->setRange(1, pdffix::kMaxLayoutCopies);
        field->setKeyboardTracking(false);
        return field;
    };
    constexpr double kMaxSideMm = pdffix::kMaxLayoutSidePt / kPtPerMm;

    auto* labelGroup = new QGroupBox(tr("Label"), this);
    auto* labelForm = new QFormLayout(labelGroup);
    labelSource_ = new QComboBox(this);
    labelSource_->setObjectName(QStringLiteral("stepRepeatLabelSource"));
    labelSource_->setAccessibleName(tr("Where the label area comes from"));
    labelSource_->addItem(source_.selected ? tr("Selected object") : tr("Selected object (select one on the page first)"));
    labelSource_->addItem(source_.trim ? tr("TrimBox") : tr("TrimBox (this page has none)"));
    labelSource_->addItem(tr("Typed position and size"));
    auto* items = qobject_cast<QStandardItemModel*>(labelSource_->model());
    items->item(Selected)->setEnabled(source_.selected.has_value());
    items->item(Trim)->setEnabled(source_.trim.has_value());
    labelForm->addRow(tr("&Area:"), labelSource_);
    const char* const names[4] = {"stepRepeatLeft", "stepRepeatTop", "stepRepeatWidth", "stepRepeatHeight"};
    const QString captions[4] = {tr("&Left:"), tr("&Top:"), tr("&Width:"), tr("&Height:")};
    const QString spoken[4] = {tr("Left edge of the label"), tr("Top edge of the label"), tr("Label width"), tr("Label height")};
    for (int i = 0; i < 4; ++i) {
        labelFields_[static_cast<size_t>(i)] = lengthField(names[i], spoken[i], kMaxSideMm, 3);
        labelForm->addRow(captions[i], labelFields_[static_cast<size_t>(i)]);
        connect(labelFields_[static_cast<size_t>(i)], &QDoubleSpinBox::valueChanged, this, [this, i](double mm) {
            label_[static_cast<size_t>(i)] = mm * kPtPerMm;
            const QSignalBlocker blocker(labelSource_);
            labelSource_->setCurrentIndex(Typed);
            refresh();
        });
    }
    labelMessage_ = messageLabel("stepRepeatLabelMessage", this);
    labelForm->addRow(labelMessage_);
    left->addWidget(labelGroup);

    auto* layoutGroup = new QGroupBox(tr("Layout"), this);
    auto* form = new QFormLayout(layoutGroup);
    columns_ = countField("stepRepeatColumns", tr("Labels across the web"));
    rows_ = countField("stepRepeatRows", tr("Labels around the cylinder"));
    gapAcross_ = lengthField("stepRepeatGapAcross", tr("Gap across"), kMaxSideMm, 3);
    aroundKind_ = new QComboBox(this);
    aroundKind_->setObjectName(QStringLiteral("stepRepeatAroundKind"));
    aroundKind_->setAccessibleName(tr("Set the gap around or the repeat length"));
    aroundKind_->addItems({tr("Gap around"), tr("Repeat length")});
    around_ = lengthField("stepRepeatAround", tr("Gap around"), kMaxSideMm, 3);
    margin_ = lengthField("stepRepeatMargin", tr("Side margin"), kMaxSideMm, 2);
    bleed_ = lengthField("stepRepeatBleed", tr("Bleed"), 50, 2);
    rotation_ = new QComboBox(this);
    rotation_->setObjectName(QStringLiteral("stepRepeatRotation"));
    rotation_->setAccessibleName(tr("Label rotation"));
    rotation_->addItem(tr("Not turned"), 0);
    rotation_->addItem(tr("90° clockwise"), 90);
    rotation_->addItem(tr("180°"), 180);
    rotation_->addItem(tr("90° counterclockwise"), 270);
    form->addRow(tr("&Columns (across):"), columns_);
    form->addRow(tr("&Rows (around):"), rows_);
    form->addRow(tr("&Gap across:"), gapAcross_);
    form->addRow(aroundKind_, around_);
    form->addRow(tr("&Side margin:"), margin_);
    form->addRow(tr("&Bleed:"), bleed_);
    form->addRow(tr("R&otation:"), rotation_);
    layoutMessage_ = messageLabel("stepRepeatLayoutMessage", this);
    form->addRow(layoutMessage_);
    left->addWidget(layoutGroup);
    left->addStretch(1);
    settings_->setMinimumWidth(330);
    settings_->setMaximumWidth(380);

    auto* previews = new QVBoxLayout;
    sides->addLayout(previews, 1);
    const auto caption = [this](const QString& text) { return new QLabel(text, this); };
    previews->addWidget(caption(tr("Label on the page")));
    pagePreview_ = new StepRepeatPreview(StepRepeatPreview::Kind::Page, source_.page, source_.pagePt, this);
    pagePreview_->setObjectName(QStringLiteral("stepRepeatPagePreview"));
    pagePreview_->setAccessibleName(tr("The page with the label area"));
    previews->addWidget(pagePreview_, 2);
    previews->addWidget(caption(tr("Layout (the arrow shows how the web runs)")));
    layoutPreview_ = new StepRepeatPreview(StepRepeatPreview::Kind::Layout, source_.page, source_.pagePt, this);
    layoutPreview_->setObjectName(QStringLiteral("stepRepeatLayoutPreview"));
    layoutPreview_->setAccessibleName(tr("The layout"));
    previews->addWidget(layoutPreview_, 3);
    summary_ = new QLabel(this);
    summary_->setObjectName(QStringLiteral("stepRepeatSummary"));
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summary_->setWordWrap(true);
    previews->addWidget(summary_);

    auto* hidden = new QLabel(tr("Artwork outside the label area is hidden in the new PDF, not removed."), this);
    hidden->setObjectName(QStringLiteral("stepRepeatHiddenArtwork"));
    hidden->setWordWrap(true);
    all->addWidget(hidden);
    failure_ = messageLabel("stepRepeatFailure", this);
    failure_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    all->addWidget(failure_);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("stepRepeatProgress"));
    progress_->setAccessibleName(tr("Writing and checking the layout"));
    progress_->setRange(0, 1000);
    progress_->hide();
    all->addWidget(progress_);
    auto* buttons = new QDialogButtonBox(this);
    create_ = buttons->addButton(tr("Create &PDF..."), QDialogButtonBox::ActionRole);
    create_->setObjectName(QStringLiteral("stepRepeatCreate"));
    create_->setDefault(true);
    create_->setMinimumWidth(130);
    cancelButton_ = buttons->addButton(QDialogButtonBox::Cancel);
    cancelButton_->setObjectName(QStringLiteral("stepRepeatCancel"));
    all->addWidget(buttons);

    loadSettings();
    connect(labelSource_, &QComboBox::activated, this, &StepRepeatDialog::useLabelSource);
    for (auto* field : {gapAcross_, around_, margin_, bleed_}) connect(field, &QDoubleSpinBox::valueChanged, this, &StepRepeatDialog::refresh);
    for (auto* field : {columns_, rows_}) connect(field, &QSpinBox::valueChanged, this, &StepRepeatDialog::refresh);
    connect(rotation_, &QComboBox::currentIndexChanged, this, &StepRepeatDialog::refresh);
    connect(aroundKind_, &QComboBox::currentIndexChanged, this, [this](int kind) {
        // The same layout, said the other way.
        const double label = aroundPt(), value = around_->value() * kPtPerMm;
        const QSignalBlocker blocker(around_);
        around_->setValue((kind == 1 ? rows_->value() * (label + value) : std::max(0.0, value / rows_->value() - label)) / kPtPerMm);
        around_->setAccessibleName(aroundKind_->currentText());
        refresh();
    });
    connect(create_, &QPushButton::clicked, this, &StepRepeatDialog::create);
    connect(buttons, &QDialogButtonBox::rejected, this, &StepRepeatDialog::reject);
    connect(&watcher_, &QFutureWatcher<Written>::finished, this, &StepRepeatDialog::finished);
    progressTimer_.setInterval(100);
    connect(&progressTimer_, &QTimer::timeout, this, [this] { if (done_) progress_->setValue(static_cast<int>(done_->load() * 1000)); });

    // A TrimBox that is the whole page is often a job sheet and not the label.
    const QRectF whole(QPointF(0, 0), source_.pagePt);
    const bool trimIsPage = source_.trim && std::abs(source_.trim->width() - whole.width()) < 0.5 &&
                            std::abs(source_.trim->height() - whole.height()) < 0.5;
    if (source_.selected) useLabelSource(Selected);
    else if (source_.trim && !trimIsPage) useLabelSource(Trim);
    else useLabelSource(Typed);
    if (!source_.selected && (!source_.trim || trimIsPage))
        setMessage(labelMessage_, (trimIsPage ? tr("The TrimBox is the whole page, so it may contain more than the label.")
                                              : tr("This page has no TrimBox.")) +
                                      QLatin1Char(' ') +
                                      tr("Type the size of the label, or close this window and select its cut line on the page first."));
    resize(980, 720);
}

StepRepeatDialog::~StepRepeatDialog() {
    cancel_.requestCancel();
    disconnect(&watcher_, nullptr, this, nullptr);
    watcher_.waitForFinished();
}

void StepRepeatDialog::useLabelSource(int from) {
    const auto& area = from == Selected ? source_.selected : source_.trim;
    {
        const QSignalBlocker blocker(labelSource_);
        labelSource_->setCurrentIndex(from);
    }
    if (from != Typed && area) {
        label_ = {area->x(), area->y(), area->width(), area->height()};
        for (size_t i = 0; i < 4; ++i) {
            const QSignalBlocker blocker(labelFields_[i]);
            labelFields_[i]->setValue(label_[i] / kPtPerMm);
        }
    }
    refresh();
}

double StepRepeatDialog::aroundPt() const { return rotation_->currentData().toInt() % 180 ? label_[2] : label_[3]; }

pdffix::StepRepeatOptions StepRepeatDialog::options() const {
    pdffix::StepRepeatOptions o;
    o.pageIndex = source_.pageIndex;
    o.labelPt[0] = label_[0];
    o.labelPt[1] = label_[1];
    o.labelPt[2] = label_[0] + label_[2];
    o.labelPt[3] = label_[1] + label_[3];
    o.columns = columns_->value();
    o.rows = rows_->value();
    o.gapAcrossPt = gapAcross_->value() * kPtPerMm;
    (aroundKind_->currentIndex() == 1 ? o.repeatPt : o.gapAroundPt) = around_->value() * kPtPerMm;
    o.sideMarginPt = margin_->value() * kPtPerMm;
    o.bleedPt = bleed_->value() * kPtPerMm;
    o.rotation = rotation_->currentData().toInt();
    return o;
}

void StepRepeatDialog::refresh() {
    const auto o = options();
    const QRectF label = rectOf(o.labelPt);
    const bool hasLabel = label_[2] > 0 && label_[3] > 0;
    // The start-up hint stays until there is a label area.
    const bool inside = label.left() > -0.05 && label.top() > -0.05 && label.right() < source_.pagePt.width() + 0.05 &&
                        label.bottom() < source_.pagePt.height() + 0.05;
    if (hasLabel) setMessage(labelMessage_, inside ? QString() : tr("The label area is not completely on the page."));

    pdffix::StepRepeatPlan plan;
    std::string error;
    const bool zeroRepeat = aroundKind_->currentIndex() == 1 && around_->value() <= 0;
    const bool ok = hasLabel && inside && !zeroRepeat && pdffix::planStepRepeat(o, &plan, &error);
    if (zeroRepeat) error = tr("Type the repeat length.").toStdString();
    QStringList notes;
    if (hasLabel && inside && !ok) notes << QString::fromStdString(error);
    for (const auto& note : plan.notes) notes << QString::fromStdString(note);
    setMessage(layoutMessage_, notes.join(QLatin1Char('\n')));
    summary_->setText(!ok ? QString()
                          : tr("%1, page %2 x %3 mm, repeat %4 mm (%5 in), gap around %6 mm")
                                .arg(plan.copies.size() == 1 ? tr("1 label") : tr("%1 labels").arg(plan.copies.size()),
                                     millimetres(plan.pageWidthPt), millimetres(plan.pageHeightPt),
                                     QLocale().toString(plan.pageHeightPt / kPtPerMm, 'f', 2), QLocale().toString(plan.pageHeightPt / 72, 'f', 3),
                                     QLocale().toString(plan.gapAroundPt / kPtPerMm, 'f', 2)));
    layoutPreview_->setAccessibleDescription(summary_->text());
    pagePreview_->show(hasLabel ? label : QRectF(), nullptr, 0, 0);
    layoutPreview_->show(label, ok ? &plan : nullptr, o.rotation, o.bleedPt);
    create_->setEnabled(ok && !watcher_.isRunning());
}

void StepRepeatDialog::create() {
    const auto o = options();
    const QString output = chooser_(o);
    if (output.isEmpty()) return;
    saveSettings();
    output_ = output;
    setMessage(failure_, {});
    settings_->setEnabled(false);
    create_->setEnabled(false);
    progress_->setValue(0);
    progress_->show();
    cancelButton_->setFocus();
    cancel_ = pdffix::CancellationSource{};
    done_ = std::make_shared<std::atomic<double>>(0.0);
    progressTimer_.start();
    watcher_.setFuture(QtConcurrent::run([writer = writer_, output, o, cancel = cancel_.token(), done = done_] {
        Written result;
        result.ok = writer(output, o, cancel, [done](double value) { done->store(value); }, &result.error);
        return result;
    }));
}

void StepRepeatDialog::finished() {
    progressTimer_.stop();
    progress_->hide();
    settings_->setEnabled(true);
    cancelButton_->setEnabled(true);
    const Written result = watcher_.result();
    if (result.ok) {  // also when Cancel came too late: the file is there
        accept();
        return;
    }
    output_.clear();
    if (closing_) {
        QDialog::reject();
        return;
    }
    refresh();
    create_->setFocus();
    setMessage(failure_, cancel_.isCancellationRequested() ? tr("Cancelled. No file was written.")
                                                           : tr("No file was written. %1").arg(QString::fromStdString(result.error)));
}

void StepRepeatDialog::reject() {
    if (!watcher_.isRunning()) {
        QDialog::reject();
        return;
    }
    // The first Cancel stops the work and keeps the settings; closing the window does both.
    closing_ = sender() != cancelButton_->parent();
    cancel_.requestCancel();
    cancelButton_->setEnabled(false);
}

void StepRepeatDialog::loadSettings() {
    QSettings settings;
    settings.beginGroup(QStringLiteral("stepRepeat"));
    columns_->setValue(settings.value(QStringLiteral("columns"), 2).toInt());
    rows_->setValue(settings.value(QStringLiteral("rows"), 3).toInt());
    gapAcross_->setValue(settings.value(QStringLiteral("gapAcrossMm"), 3.0).toDouble());
    aroundKind_->setCurrentIndex(settings.value(QStringLiteral("useRepeat"), false).toBool() ? 1 : 0);
    around_->setValue(settings.value(QStringLiteral("aroundMm"), 3.0).toDouble());
    around_->setAccessibleName(aroundKind_->currentText());
    margin_->setValue(settings.value(QStringLiteral("marginMm"), 5.0).toDouble());
    bleed_->setValue(settings.value(QStringLiteral("bleedMm"), 1.5).toDouble());
    rotation_->setCurrentIndex(std::max(0, rotation_->findData(settings.value(QStringLiteral("rotation"), 0).toInt())));
}

void StepRepeatDialog::saveSettings() const {
    QSettings settings;
    settings.beginGroup(QStringLiteral("stepRepeat"));
    settings.setValue(QStringLiteral("columns"), columns_->value());
    settings.setValue(QStringLiteral("rows"), rows_->value());
    settings.setValue(QStringLiteral("gapAcrossMm"), gapAcross_->value());
    settings.setValue(QStringLiteral("useRepeat"), aroundKind_->currentIndex() == 1);
    settings.setValue(QStringLiteral("aroundMm"), around_->value());
    settings.setValue(QStringLiteral("marginMm"), margin_->value());
    settings.setValue(QStringLiteral("bleedMm"), bleed_->value());
    settings.setValue(QStringLiteral("rotation"), rotation_->currentData().toInt());
}

}  // namespace librexpress::ui
