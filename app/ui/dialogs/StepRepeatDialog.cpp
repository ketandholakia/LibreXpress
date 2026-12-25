#include "ui/dialogs/StepRepeatDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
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

void StepRepeatPreview::show(const QRectF& labelPt, const pdffix::StepRepeatPlan* plan, int rotation, double bleedPt,
                             const std::vector<pdffix::LayoutInk>& inks) {
    label_ = labelPt;
    plan_ = plan ? std::optional(*plan) : std::nullopt;
    rotation_ = rotation;
    bleed_ = bleedPt;
    inks_ = inks;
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
    for (const auto& mark : plan_->marks) {
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        const auto point = [&, at = size_t{0}]() mutable {
            const QPointF p(mark.path.xy[at], mark.path.xy[at + 1]);
            at += 2;
            return origin + p * scale;
        };
        auto next = point;
        for (const char what : mark.path.steps) {
            if (what == 'm') path.moveTo(next());
            else if (what == 'l') path.lineTo(next());
            else if (what == 'h') path.closeSubpath();
            else {
                const QPointF a = next(), b = next(), c = next();
                path.cubicTo(a, b, c);
            }
        }
        QColor colour(Qt::black);  // register marks print in all inks
        if (mark.kind != pdffix::LayoutMark::Kind::Register && !mark.inks.empty() && static_cast<size_t>(mark.inks[0]) < inks_.size()) {
            const auto& rgb = inks_[static_cast<size_t>(mark.inks[0])].rgb;
            const auto tint = [&](float c) { return std::clamp(1 - (1 - c) * mark.tintPercent / 100.f, 0.f, 1.f); };
            colour = QColor::fromRgbF(tint(rgb.r), tint(rgb.g), tint(rgb.b));
        }
        if (mark.linePt > 0) painter.strokePath(path, QPen(colour, std::max(1.0, mark.linePt * scale)));
        else painter.fillPath(path, colour);
    }
    painter.setBrush(Qt::NoBrush);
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
    auto* groups = new QHBoxLayout(settings_);
    groups->setContentsMargins(0, 0, 0, 0);
    auto* left = new QVBoxLayout;
    groups->addLayout(left);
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
    labelGroup->setFixedWidth(330);
    layoutGroup->setFixedWidth(330);
    groups->addWidget(createExtras());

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
    inkTimer_.setSingleShot(true);
    inkTimer_.setInterval(250);
    connect(&inkTimer_, &QTimer::timeout, this, &StepRepeatDialog::findInks);
    connect(&inkWatcher_, &QFutureWatcher<FoundInks>::finished, this, &StepRepeatDialog::inksFound);
    for (auto* group : {marks_, distortion_}) connect(group, &QGroupBox::toggled, this, &StepRepeatDialog::refresh);
    for (auto* box : {registers_, names_, patches_}) connect(box, &QCheckBox::toggled, this, &StepRepeatDialog::refresh);
    for (auto* field : {registerSize_, registerLine_, letterHeight_, patchSize_, percent_, k_, thickness_, base_})
        connect(field, &QDoubleSpinBox::valueChanged, this, &StepRepeatDialog::refresh);
    for (auto* box : {registerCount_, textInk_, distortionKind_}) connect(box, &QComboBox::currentIndexChanged, this, &StepRepeatDialog::refresh);
    for (auto* line : {tints_, text_}) connect(line, &QLineEdit::textChanged, this, &StepRepeatDialog::refresh);
    connect(inkList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        inkChoices_[item->text()] = item->checkState() == Qt::Checked;
        refresh();
    });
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
    resize(1280, 740);
}

StepRepeatDialog::~StepRepeatDialog() {
    cancel_.requestCancel();
    disconnect(&watcher_, nullptr, this, nullptr);
    watcher_.waitForFinished();
    inkCancel_.requestCancel();
    disconnect(&inkWatcher_, nullptr, this, nullptr);
    inkWatcher_.waitForFinished();
}

QWidget* StepRepeatDialog::createExtras() {
    auto* extras = new QWidget(this);
    extras->setFixedWidth(340);
    auto* column = new QVBoxLayout(extras);
    column->setContentsMargins(0, 0, 0, 0);
    const auto number = [this](const char* name, const QString& what, double low, double high, int decimals, const QString& unit) {
        auto* field = new QDoubleSpinBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setAccessibleName(what);
        field->setRange(low, high);
        field->setDecimals(decimals);
        field->setSingleStep(decimals > 1 ? 0.05 : 0.5);
        field->setSuffix(unit);
        field->setKeyboardTracking(false);
        return field;
    };
    const auto check = [this](const char* name, const QString& text) {
        auto* box = new QCheckBox(text, this);
        box->setObjectName(QString::fromLatin1(name));
        return box;
    };
    const auto choice = [this](const char* name, const QString& what, const QStringList& items) {
        auto* box = new QComboBox(this);
        box->setObjectName(QString::fromLatin1(name));
        box->setAccessibleName(what);
        box->addItems(items);
        return box;
    };
    const auto line = [this](const char* name, const QString& what) {
        auto* field = new QLineEdit(this);
        field->setObjectName(QString::fromLatin1(name));
        field->setAccessibleName(what);
        return field;
    };
    const QString mm = tr(" mm");

    marks_ = new QGroupBox(tr("&Marks in the side margins"), this);
    marks_->setObjectName(QStringLiteral("stepRepeatMarks"));
    marks_->setCheckable(true);
    marks_->setChecked(false);
    auto* form = new QFormLayout(marks_);
    registers_ = check("stepRepeatRegisters", tr("Register marks:"));
    registerSize_ = number("stepRepeatRegisterSize", tr("Size of the register marks"), 2, 20, 1, mm);
    registerLine_ = number("stepRepeatRegisterLine", tr("Line width of the register marks"), 0.02, 1, 2, mm);
    registerCount_ = choice("stepRepeatRegisterCount", tr("Register marks on each side"), {tr("1 on each side"), tr("2 on each side")});
    names_ = check("stepRepeatNames", tr("Ink names:"));
    letterHeight_ = number("stepRepeatLetterHeight", tr("Height of the letters"), 0.5, 10, 1, mm);
    patches_ = check("stepRepeatPatches", tr("Ink patches:"));
    patchSize_ = number("stepRepeatPatchSize", tr("Size of the ink patches"), 1, 20, 1, mm);
    tints_ = line("stepRepeatTints", tr("Tints of the ink patches in percent"));
    text_ = line("stepRepeatText", tr("Text line"));
    text_->setMaxLength(200);
    text_->setPlaceholderText(tr("None"));
    textInk_ = choice("stepRepeatTextInk", tr("Ink of the text line"), {});
    inkList_ = new QListWidget(this);
    inkList_->setObjectName(QStringLiteral("stepRepeatInks"));
    inkList_->setAccessibleName(tr("Inks that get marks"));
    inkList_->setMaximumHeight(96);
    form->addRow(registers_, registerSize_);
    form->addRow(tr("Line width:"), registerLine_);
    form->addRow(tr("How many:"), registerCount_);
    form->addRow(names_, letterHeight_);
    form->addRow(patches_, patchSize_);
    form->addRow(tr("Tints (%):"), tints_);
    form->addRow(tr("Text line:"), text_);
    form->addRow(tr("Text ink:"), textInk_);
    form->addRow(tr("Inks:"), inkList_);
    marksMessage_ = messageLabel("stepRepeatMarksMessage", this);
    form->addRow(marksMessage_);
    column->addWidget(marks_);

    distortion_ = new QGroupBox(tr("&Distortion for a flexo plate"), this);
    distortion_->setObjectName(QStringLiteral("stepRepeatDistortion"));
    distortion_->setCheckable(true);
    distortion_->setChecked(false);
    auto* plate = new QFormLayout(distortion_);
    distortionKind_ = choice("stepRepeatDistortionKind", tr("How the distortion is given"),
                             {tr("Percentage"), tr("K of the plate"), tr("Plate thickness")});
    percent_ = number("stepRepeatPercent", tr("Distortion in percent"), 0, 99, 4, tr(" %"));
    k_ = number("stepRepeatK", tr("K of the plate"), 0, 100, 3, mm);
    thickness_ = number("stepRepeatThickness", tr("Thickness of the plate"), 0, 20, 3, mm);
    base_ = number("stepRepeatBase", tr("Thickness of the plate's base film"), 0, 20, 3, mm);
    for (auto* field : {percent_, k_, thickness_, base_}) field->setSpecialValueText(tr("Type a value"));
    plate->addRow(tr("From:"), distortionKind_);
    plate->addRow(tr("Percentage:"), percent_);
    plate->addRow(tr("K:"), k_);
    plate->addRow(tr("Plate:"), thickness_);
    plate->addRow(tr("Base film:"), base_);
    distortionMessage_ = messageLabel("stepRepeatDistortionMessage", this);
    plate->addRow(distortionMessage_);
    column->addWidget(distortion_);
    column->addStretch(1);
    if (source_.heightFactor < 1) {
        // Off for good: plates that are shortened twice are useless.
        distortion_->setEnabled(false);
        distortion_->setTitle(tr("Distortion: this layout is already distorted (%1%)").arg(QLocale().toString(source_.heightFactor * 100, 'f', 2)));
    }
    return extras;
}

// ---- marks and distortion ---------------------------------------------------------------------------------

/** Looks for the inks of the label again when the label or its bleed has changed. */
void StepRepeatDialog::findInks() {
    if (inkWatcher_.isRunning()) {
        inkCancel_.requestCancel();  // inksFound() starts again
        return;
    }
    inkCancel_ = pdffix::CancellationSource{};
    const auto o = layoutOptions();
    inkWatcher_.setFuture(QtConcurrent::run([find = source_.findInks, o, cancel = inkCancel_.token()] {
        FoundInks result;
        result.area = {o.labelPt[0], o.labelPt[1], o.labelPt[2], o.labelPt[3], o.bleedPt};
        if (!find || !find(o, cancel, &result.inks, &result.error)) {
            result.inks.clear();
            if (result.error.empty()) result.error = "The inks could not be read.";
        }
        return result;
    }));
}

void StepRepeatDialog::inksFound() {
    if (inkCancel_.isCancellationRequested()) {
        refresh();
        return;
    }
    found_ = inkWatcher_.result();
    const QString textInk = textInk_->currentText();
    const QSignalBlocker noItems(inkList_), noText(textInk_);
    inkList_->clear();
    textInk_->clear();
    int black = 0;
    for (const auto& ink : found_->inks) {
        const QString title = QString::fromStdString(pdffix::layoutInkTitle(ink));
        auto* item = new QListWidgetItem(title, inkList_);
        QPixmap colour(12, 12);
        colour.fill(QColor::fromRgbF(std::clamp(ink.rgb.r, 0.f, 1.f), std::clamp(ink.rgb.g, 0.f, 1.f), std::clamp(ink.rgb.b, 0.f, 1.f)));
        item->setIcon(colour);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        const bool technical = ink.kind == pdffix::kInkSpot && source_.isTechnical && source_.isTechnical(title);
        item->setCheckState(inkChoices_.value(title, !technical) ? Qt::Checked : Qt::Unchecked);
        if (ink.kind == pdffix::kInkBlack) black = textInk_->count();
        textInk_->addItem(title);
    }
    const int same = textInk_->findText(textInk);
    textInk_->setCurrentIndex(textInk_->count() == 0 ? -1 : same >= 0 ? same : black);
    refresh();
}

pdffix::LayoutMarkOptions StepRepeatDialog::markOptions() const {
    pdffix::LayoutMarkOptions m;
    if (!marks_->isChecked()) return m;
    m.registerMarks = registers_->isChecked();
    m.registerSizePt = registerSize_->value() * kPtPerMm;
    m.registerLinePt = registerLine_->value() * kPtPerMm;
    m.registerMarksPerSide = registerCount_->currentIndex() + 1;
    m.inkNames = names_->isChecked();
    m.letterHeightPt = letterHeight_->value() * kPtPerMm;
    m.patches = patches_->isChecked();
    m.patchSizePt = patchSize_->value() * kPtPerMm;
    m.tintsPercent.clear();
    for (const auto& part : tints_->text().split(QRegularExpression(QStringLiteral("[,;\\s%]+")), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int tint = part.toInt(&ok);
        m.tintsPercent.push_back(ok ? tint : 0);  // 0 is refused with a message
    }
    m.text = text_->text().trimmed().toStdString();
    if (!found_) return m;
    for (int i = 0; i < inkList_->count() && static_cast<size_t>(i) < found_->inks.size(); ++i) {
        const bool forText = i == textInk_->currentIndex();
        if (inkList_->item(i)->checkState() != Qt::Checked) continue;
        if (forText) m.textInk = static_cast<int>(m.inks.size());
        m.inks.push_back(found_->inks[static_cast<size_t>(i)]);
    }
    const int text = textInk_->currentIndex();
    if (text >= 0 && inkList_->item(text)->checkState() != Qt::Checked) m.textInk = -1;  // refused with a message
    return m;
}

/** 0 while a value is missing. */
double StepRepeatDialog::heightFactor() const {
    if (!distortion_->isChecked() || !distortion_->isEnabled()) return 1;
    pdffix::StepRepeatPlan plan;
    std::string ignored;
    if (!pdffix::planStepRepeat(layoutOptions(), &plan, &ignored)) return 1;  // that has its own message
    const double repeatMm = plan.pageHeightPt / kPtPerMm;
    double factor = 0;
    if (distortionKind_->currentIndex() == 0 && percent_->value() > 0) factor = pdffix::heightFactorFromPercent(percent_->value());
    if (distortionKind_->currentIndex() == 1 && k_->value() > 0) factor = pdffix::heightFactorFromK(k_->value(), repeatMm);
    if (distortionKind_->currentIndex() == 2 && base_->value() > 0 && thickness_->value() > base_->value())
        factor = pdffix::heightFactorFromK(pdffix::plateK(thickness_->value(), base_->value()), repeatMm);
    return factor > 0 && factor < 1 ? factor : 0;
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
    auto o = layoutOptions();
    o.marks = markOptions();
    o.heightFactor = heightFactor();
    return o;
}

pdffix::StepRepeatOptions StepRepeatDialog::layoutOptions() const {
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
    const auto o = layoutOptions();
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

    // Marks and distortion say what is wrong next to their own settings.
    const std::array<double, 5> area{o.labelPt[0], o.labelPt[1], o.labelPt[2], o.labelPt[3], o.bleedPt};
    bool ready = ok;
    QStringList aboutMarks;
    auto withMarks = o;
    if (marks_->isChecked() && hasLabel && inside) {
        if (!found_ || found_->area != area) {
            aboutMarks << tr("Looking for the inks of the label...");
            ready = false;
            inkTimer_.start();
        } else if (!found_->error.empty()) {
            aboutMarks << QString::fromStdString(found_->error);
            ready = false;
        } else if (ok) {
            withMarks.marks = markOptions();
            const size_t before = plan.notes.size();
            pdffix::StepRepeatPlan marked;
            if (!withMarks.marks.any()) {
                aboutMarks << tr("Choose at least one kind of mark.");
                ready = false;
            } else if (pdffix::planStepRepeat(withMarks, &marked, &error)) {
                plan = std::move(marked);
                for (size_t i = before; i < plan.notes.size(); ++i) aboutMarks << QString::fromStdString(plan.notes[i]);
            } else {
                aboutMarks << QString::fromStdString(error);
                ready = false;
            }
        }
    }
    setMessage(marksMessage_, aboutMarks.join(QLatin1Char('\n')));

    const int kind = distortionKind_->currentIndex();
    auto* plate = static_cast<QFormLayout*>(distortion_->layout());
    plate->setRowVisible(percent_, kind == 0);
    plate->setRowVisible(k_, kind == 1);
    plate->setRowVisible(thickness_, kind == 2);
    plate->setRowVisible(base_, kind == 2);
    const double factor = ok ? heightFactor() : 1;
    QString aboutPlate;
    if (source_.heightFactor < 1) aboutPlate = tr("Start from the original label to distort it.");
    if (ok && distortion_->isChecked() && distortion_->isEnabled()) {
        auto distorted = o;
        distorted.heightFactor = factor;
        pdffix::StepRepeatPlan ignored;
        if (pdffix::planStepRepeat(distorted, &ignored, &error)) {
            const auto text = [](double value, int decimals) { return QLocale().toString(value, 'f', decimals); };
            const double printed = plan.pageHeightPt / kPtPerMm;
            aboutPlate = tr("Factor %1 (%2% shorter, K = %3 mm)\nPrinted repeat %4 mm, in the PDF %5 mm\nDo not also switch on distortion in the RIP.")
                             .arg(text(factor, 4), text((1 - factor) * 100, 2), text((1 - factor) * printed, 3), text(printed, 2),
                                  text(printed * factor, 2));
        } else {
            aboutPlate = QString::fromStdString(error);
            ready = false;
        }
    }
    setMessage(distortionMessage_, aboutPlate);
    summary_->setText(!ok ? QString()
                          : tr("%1, page %2 x %3 mm, repeat %4 mm (%5 in), gap around %6 mm")
                                .arg(plan.copies.size() == 1 ? tr("1 label") : tr("%1 labels").arg(plan.copies.size()),
                                     millimetres(plan.pageWidthPt), millimetres(plan.pageHeightPt),
                                     QLocale().toString(plan.pageHeightPt / kPtPerMm, 'f', 2), QLocale().toString(plan.pageHeightPt / 72, 'f', 3),
                                     QLocale().toString(plan.gapAroundPt / kPtPerMm, 'f', 2)));
    layoutPreview_->setAccessibleDescription(summary_->text());
    pagePreview_->show(hasLabel ? label : QRectF(), nullptr, 0, 0);
    layoutPreview_->show(label, ok ? &plan : nullptr, o.rotation, o.bleedPt, withMarks.marks.inks);
    create_->setEnabled(ready && !watcher_.isRunning());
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
    marks_->setChecked(settings.value(QStringLiteral("marks"), false).toBool());
    registers_->setChecked(settings.value(QStringLiteral("registers"), true).toBool());
    registerSize_->setValue(settings.value(QStringLiteral("registerSizeMm"), 5.0).toDouble());
    registerLine_->setValue(settings.value(QStringLiteral("registerLineMm"), 0.1).toDouble());
    registerCount_->setCurrentIndex(settings.value(QStringLiteral("registersEachSide"), 1).toInt() == 2 ? 1 : 0);
    names_->setChecked(settings.value(QStringLiteral("inkNames"), true).toBool());
    letterHeight_->setValue(settings.value(QStringLiteral("letterHeightMm"), 2.0).toDouble());
    patches_->setChecked(settings.value(QStringLiteral("patches"), true).toBool());
    patchSize_->setValue(settings.value(QStringLiteral("patchSizeMm"), 4.0).toDouble());
    tints_->setText(settings.value(QStringLiteral("tints"), QStringLiteral("100, 50")).toString());
    // The last values, but never switched on by themselves.
    distortionKind_->setCurrentIndex(std::clamp(settings.value(QStringLiteral("distortionKind"), 0).toInt(), 0, 2));
    percent_->setValue(settings.value(QStringLiteral("distortionPercent"), 0.0).toDouble());
    k_->setValue(settings.value(QStringLiteral("plateKMm"), 0.0).toDouble());
    thickness_->setValue(settings.value(QStringLiteral("plateMm"), 0.0).toDouble());
    base_->setValue(settings.value(QStringLiteral("plateBaseMm"), 0.0).toDouble());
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
    settings.setValue(QStringLiteral("marks"), marks_->isChecked());
    settings.setValue(QStringLiteral("registers"), registers_->isChecked());
    settings.setValue(QStringLiteral("registerSizeMm"), registerSize_->value());
    settings.setValue(QStringLiteral("registerLineMm"), registerLine_->value());
    settings.setValue(QStringLiteral("registersEachSide"), registerCount_->currentIndex() + 1);
    settings.setValue(QStringLiteral("inkNames"), names_->isChecked());
    settings.setValue(QStringLiteral("letterHeightMm"), letterHeight_->value());
    settings.setValue(QStringLiteral("patches"), patches_->isChecked());
    settings.setValue(QStringLiteral("patchSizeMm"), patchSize_->value());
    settings.setValue(QStringLiteral("tints"), tints_->text());
    settings.setValue(QStringLiteral("distortionKind"), distortionKind_->currentIndex());
    settings.setValue(QStringLiteral("distortionPercent"), percent_->value());
    settings.setValue(QStringLiteral("plateKMm"), k_->value());
    settings.setValue(QStringLiteral("plateMm"), thickness_->value());
    settings.setValue(QStringLiteral("plateBaseMm"), base_->value());
}

}  // namespace librexpress::ui
