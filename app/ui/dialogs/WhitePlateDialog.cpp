#include "WhitePlateDialog.h"

#include "LabelArea.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {
namespace {

constexpr double kMmPerPt = 25.4 / 72.0;
constexpr double kPtPerMm = 72.0 / 25.4;

bool sameBox(const std::array<double, 4>& a, const std::array<double, 4>& b) {
    return std::abs(a[0] - b[0]) < 0.5 && std::abs(a[1] - b[1]) < 0.5 &&
           std::abs(a[2] - b[2]) < 0.5 && std::abs(a[3] - b[3]) < 0.5;
}

bool hasWhiteWord(const QString& name) {
    const QString l = name.toLower();
    return l.contains(QStringLiteral("white")) || l.contains(QStringLiteral("weiss")) ||
           l.contains(QStringLiteral("blanc"));
}

QDoubleSpinBox* mmSpin(double minVal, double maxVal, double val, double step, int decimals, const QString& name,
                       QWidget* parent) {
    auto* spin = new QDoubleSpinBox(parent);
    spin->setRange(minVal, maxVal);
    spin->setValue(val);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setSuffix(QStringLiteral(" mm"));
    spin->setAccessibleName(name);
    return spin;
}

// Scrolls up and down only: always as wide as the settings need, also when a button text gets longer.
class SettingsScrollArea : public QScrollArea {
public:
    explicit SettingsScrollArea(QWidget* parent) : QScrollArea(parent) {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }
    QSize sizeHint() const override { return {neededWidth(), QScrollArea::sizeHint().height()}; }
    QSize minimumSizeHint() const override { return {neededWidth(), QScrollArea::minimumSizeHint().height()}; }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == widget() && event->type() == QEvent::LayoutRequest) updateGeometry();
        return QScrollArea::eventFilter(object, event);
    }

private:
    int neededWidth() const {
        const int content = widget() ? widget()->minimumSizeHint().width() : 0;
        return content + verticalScrollBar()->sizeHint().width() + 2 * frameWidth();
    }
};

}  // namespace

WhitePlatePreview::WhitePlatePreview(QImage page, QSizeF pagePt, QWidget* parent)
    : QWidget(parent), page_(std::move(page)), pagePt_(pagePt) {
    setAccessibleName(tr("White plate preview"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void WhitePlatePreview::setPlan(const pdffix::WhitePlatePlan* plan, bool whiteOnly,
                                const std::vector<std::array<double, 4>>& boxesPt) {
    if (plan) plan_ = *plan;
    else plan_.reset();
    whiteOnly_ = whiteOnly;
    boxes_ = boxesPt;
    update();
}

void WhitePlatePreview::setDrawingBox(bool on) {
    drawingBox_ = on;
    dragging_ = false;
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    update();
}

QRectF WhitePlatePreview::pageRectOnScreen() const {
    const QRectF avail = rect().adjusted(8, 8, -8, -8);
    if (pagePt_.width() <= 0 || pagePt_.height() <= 0 || avail.width() <= 0 || avail.height() <= 0) return {};
    const double scale = std::min(avail.width() / pagePt_.width(), avail.height() / pagePt_.height());
    const double dw = pagePt_.width() * scale;
    const double dh = pagePt_.height() * scale;
    return QRectF(avail.center().x() - dw / 2.0, avail.center().y() - dh / 2.0, dw, dh);
}

QPointF WhitePlatePreview::screenToPage(const QPointF& p) const {
    const QRectF r = pageRectOnScreen();
    if (r.width() <= 0 || r.height() <= 0) return {};
    const double x = std::clamp((p.x() - r.left()) / r.width() * pagePt_.width(), 0.0, pagePt_.width());
    const double y = std::clamp((p.y() - r.top()) / r.height() * pagePt_.height(), 0.0, pagePt_.height());
    return {x, y};
}

void WhitePlatePreview::mousePressEvent(QMouseEvent* event) {
    if (!drawingBox_ || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    dragging_ = true;
    dragStartPt_ = screenToPage(event->position());
    dragEndPt_ = dragStartPt_;
    update();
}

void WhitePlatePreview::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    dragEndPt_ = screenToPage(event->position());
    update();
}

void WhitePlatePreview::mouseReleaseEvent(QMouseEvent* event) {
    if (!dragging_ || event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    dragging_ = false;
    dragEndPt_ = screenToPage(event->position());
    const QRectF drawn = QRectF(dragStartPt_, dragEndPt_).normalized();
    if (drawn.width() >= 1.0 && drawn.height() >= 1.0) emit boxDrawn(drawn);
    update();
}

void WhitePlatePreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), palette().window());

    const QRectF pageRect = pageRectOnScreen();
    if (pageRect.isEmpty()) return;
    const double scale = pageRect.width() / pagePt_.width();

    painter.save();
    painter.setClipRect(pageRect);
    constexpr int cell = 10;
    const int x0 = static_cast<int>(std::floor(pageRect.left()));
    const int y0 = static_cast<int>(std::floor(pageRect.top()));
    const int x1 = static_cast<int>(std::ceil(pageRect.right()));
    const int y1 = static_cast<int>(std::ceil(pageRect.bottom()));
    for (int y = y0; y < y1; y += cell) {
        for (int x = x0; x < x1; x += cell) {
            const bool dark = (((x - x0) / cell) + ((y - y0) / cell)) % 2 == 1;
            painter.fillRect(QRect(x, y, cell, cell), dark ? QColor(200, 200, 200) : QColor(235, 235, 235));
        }
    }
    if (!whiteOnly_ && !page_.isNull()) painter.drawImage(pageRect, page_);

    const auto toScreen = [&](double px, double py) {
        return QPointF(pageRect.left() + px * scale, pageRect.top() + py * scale);
    };

    if (plan_) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        for (const auto& loop : plan_->contours) {
            if (loop.points.size() < 3) continue;
            path.moveTo(toScreen(loop.points[0].x, loop.points[0].y));
            for (size_t i = 1; i < loop.points.size(); ++i) path.lineTo(toScreen(loop.points[i].x, loop.points[i].y));
            path.closeSubpath();
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(whiteOnly_ ? QColor(255, 255, 255, 255) : QColor(0, 170, 220, 110));
        painter.drawPath(path);

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(220, 40, 40), 1.5));
        for (const auto& lp : plan_->lostParts) {
            painter.drawRect(QRectF(toScreen(lp.rectPt[0], lp.rectPt[1]), toScreen(lp.rectPt[2], lp.rectPt[3])).adjusted(-1, -1, 1, 1));
        }
        painter.setPen(QPen(QColor(0, 90, 200), 1.0, Qt::DashLine));
        for (const auto& wo : plan_->whiteObjects) {
            painter.drawRect(QRectF(toScreen(wo.rectPt[0], wo.rectPt[1]), toScreen(wo.rectPt[2], wo.rectPt[3])));
        }
        painter.setPen(QPen(QColor(40, 140, 40), 1.2));
        painter.drawRect(QRectF(toScreen(plan_->areaPt[0], plan_->areaPt[1]), toScreen(plan_->areaPt[2], plan_->areaPt[3])));
    }

    painter.setPen(QPen(QColor(150, 0, 180), 1.2, Qt::DashDotLine));
    painter.setBrush(Qt::NoBrush);
    for (const auto& b : boxes_) {
        painter.drawRect(QRectF(toScreen(b[0], b[1]), toScreen(b[2], b[3])));
    }
    if (dragging_) {
        const QRectF dragR = QRectF(toScreen(dragStartPt_.x(), dragStartPt_.y()),
                                    toScreen(dragEndPt_.x(), dragEndPt_.y())).normalized();
        painter.setPen(QPen(QColor(180, 0, 180), 1.5, Qt::SolidLine));
        painter.drawRect(dragR);
    }
    painter.restore();
    painter.setPen(QPen(palette().mid().color(), 1.0));
    painter.drawRect(pageRect);
}

WhitePlateDialog::WhitePlateDialog(Source source, Planner planner, Writer writer, NameChooser chooser, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), planner_(std::move(planner)), writer_(std::move(writer)),
      chooser_(std::move(chooser)) {
    setWindowTitle(tr("White plate"));
    resize(1040, 720);

    auto* root = new QHBoxLayout(this);
    settings_ = new QWidget(this);
    auto* left = new QVBoxLayout(settings_);
    left->setContentsMargins(0, 0, 0, 0);

    auto* areaGroup = new QGroupBox(tr("Label area"), settings_);
    auto* areaForm = new QFormLayout(areaGroup);
    labelSource_ = new QComboBox(areaGroup);
    labelSource_->setObjectName(QStringLiteral("wpLabelSource"));
    labelSource_->setAccessibleName(tr("Label area source"));
    labelSource_->addItem(tr("Selected object"), Selected);
    labelSource_->addItem(tr("TrimBox"), Trim);
    labelSource_->addItem(tr("Typed size"), Typed);
    areaForm->addRow(tr("Source:"), labelSource_);
    const QString fieldNames[4] = {tr("Left"), tr("Top"), tr("Width"), tr("Height")};
    for (int i = 0; i < 4; ++i) {
        labelFields_[i] = mmSpin(0, 1000, 0, 0.5, 2, fieldNames[i], areaGroup);
        labelFields_[i]->setObjectName(QStringLiteral("wpLabel%1").arg(i));
        areaForm->addRow(fieldNames[i] + QStringLiteral(":"), labelFields_[i]);
    }
    bleed_ = mmSpin(0, 50, 0, 0.5, 2, tr("Bleed"), areaGroup);
    bleed_->setObjectName(QStringLiteral("wpBleed"));
    areaForm->addRow(tr("Bleed:"), bleed_);
    labelMessage_ = new QLabel(areaGroup);
    labelMessage_->setObjectName(QStringLiteral("wpLabelMessage"));
    labelMessage_->setWordWrap(true);
    areaForm->addRow(labelMessage_);
    left->addWidget(areaGroup);

    auto* wpGroup = new QGroupBox(tr("White underprint"), settings_);
    auto* wpForm = new QFormLayout(wpGroup);
    mode_ = new QComboBox(wpGroup);
    mode_->setObjectName(QStringLiteral("wpMode"));
    mode_->setAccessibleName(tr("White plate mode"));
    mode_->addItem(tr("Under the artwork"), static_cast<int>(pdffix::WhitePlateOptions::Mode::UnderArtwork));
    mode_->addItem(tr("Whole label area"), static_cast<int>(pdffix::WhitePlateOptions::Mode::WholeLabelArea));
    wpForm->addRow(tr("Mode:"), mode_);
    inkName_ = new QLineEdit(QStringLiteral("White"), wpGroup);
    inkName_->setObjectName(QStringLiteral("wpInkName"));
    inkName_->setAccessibleName(tr("White ink name"));
    wpForm->addRow(tr("Ink name:"), inkName_);
    shrink_ = mmSpin(0, 1, 0.1, 0.05, 2, tr("Shrink"), wpGroup);
    shrink_->setObjectName(QStringLiteral("wpShrink"));
    shrink_->setToolTip(tr("Distance the white stays inside the artwork edge. Depends on the press."));
    wpForm->addRow(tr("Shrink:"), shrink_);
    smallParts_ = new QComboBox(wpGroup);
    smallParts_->setObjectName(QStringLiteral("wpSmallParts"));
    smallParts_->setAccessibleName(tr("Small parts handling"));
    smallParts_->addItem(tr("No white (suggested)"), static_cast<int>(pdffix::WhitePlateOptions::SmallParts::NoWhite));
    smallParts_->addItem(tr("White without shrink"), static_cast<int>(pdffix::WhitePlateOptions::SmallParts::KeepWithoutShrink));
    wpForm->addRow(tr("Small parts:"), smallParts_);
    includeWhite_ = new QCheckBox(tr("Give white objects white"), wpGroup);
    includeWhite_->setObjectName(QStringLiteral("wpIncludeWhite"));
    includeWhite_->setChecked(true);
    wpForm->addRow(includeWhite_);
    includeEdgeWhite_ = new QCheckBox(tr("Include white touching label edge (background)"), wpGroup);
    includeEdgeWhite_->setObjectName(QStringLiteral("wpIncludeEdgeWhite"));
    includeEdgeWhite_->setChecked(false);
    wpForm->addRow(includeEdgeWhite_);
    confirmOtherWhite_ = new QCheckBox(tr("Confirm another white-named ink is not a white plate"), wpGroup);
    confirmOtherWhite_->setObjectName(QStringLiteral("wpConfirmOtherWhite"));
    confirmOtherWhite_->setChecked(false);
    wpForm->addRow(confirmOtherWhite_);
    left->addWidget(wpGroup);

    auto* inksGroup = new QGroupBox(tr("Inks that get white"), settings_);
    auto* inksLayout = new QVBoxLayout(inksGroup);
    inkList_ = new QListWidget(inksGroup);
    inkList_->setObjectName(QStringLiteral("wpInkList"));
    inkList_->setAccessibleName(tr("Inks that get white"));
    inkList_->setMaximumHeight(100);
    bool anyOtherWhite = false;
    for (const auto& ink : source_.inks) {
        const QString title = QString::fromStdString(pdffix::layoutInkTitle(ink));
        if (hasWhiteWord(title)) anyOtherWhite = true;
        auto* item = new QListWidgetItem(title, inkList_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool tech = source_.isTechnical && source_.isTechnical(title);
        item->setCheckState(tech ? Qt::Unchecked : Qt::Checked);
    }
    confirmOtherWhite_->setVisible(anyOtherWhite);
    inksLayout->addWidget(inkList_);
    left->addWidget(inksGroup);

    auto* boxGroup = new QGroupBox(tr("Solid white boxes"), settings_);
    auto* boxLayout = new QVBoxLayout(boxGroup);
    boxList_ = new QListWidget(boxGroup);
    boxList_->setObjectName(QStringLiteral("wpBoxList"));
    boxList_->setAccessibleName(tr("Solid white boxes"));
    boxList_->setMaximumHeight(75);
    boxLayout->addWidget(boxList_);
    auto* boxRow = new QHBoxLayout();
    drawBox_ = new QPushButton(tr("Draw box"), boxGroup);
    drawBox_->setObjectName(QStringLiteral("wpDrawBox"));
    drawBox_->setCheckable(true);
    addBarcodeBoxes_ = new QPushButton(tr("Confirm barcode box"), boxGroup);
    addBarcodeBoxes_->setObjectName(QStringLiteral("wpAddBarcodeBox"));
    addBarcodeBoxes_->setEnabled(false);
    boxRow->addWidget(drawBox_);
    boxRow->addWidget(addBarcodeBoxes_);
    boxLayout->addLayout(boxRow);
    auto* typedRow = new QFormLayout();
    const QString boxNames[4] = {tr("Box X"), tr("Box Y"), tr("Box W"), tr("Box H")};
    for (int i = 0; i < 4; ++i) {
        boxFields_[i] = mmSpin(0, 1000, i >= 2 ? 10.0 : 0.0, 0.5, 2, boxNames[i], boxGroup);
        boxFields_[i]->setObjectName(QStringLiteral("wpBox%1").arg(i));
    }
    auto* xyRow = new QHBoxLayout();
    xyRow->addWidget(boxFields_[0]);
    xyRow->addWidget(boxFields_[1]);
    typedRow->addRow(tr("X / Y:"), xyRow);
    auto* whRow = new QHBoxLayout();
    whRow->addWidget(boxFields_[2]);
    whRow->addWidget(boxFields_[3]);
    typedRow->addRow(tr("W / H:"), whRow);
    addTypedBox_ = new QPushButton(tr("Add box"), boxGroup);
    addTypedBox_->setObjectName(QStringLiteral("wpAddTypedBox"));
    typedRow->addRow(addTypedBox_);
    boxLayout->addLayout(typedRow);
    auto* boxRow2 = new QHBoxLayout();
    removeBox_ = new QPushButton(tr("Remove selected"), boxGroup);
    removeBox_->setObjectName(QStringLiteral("wpRemoveBox"));
    removeBox_->setEnabled(false);
    clearBoxes_ = new QPushButton(tr("Clear all"), boxGroup);
    clearBoxes_->setObjectName(QStringLiteral("wpClearBoxes"));
    clearBoxes_->setEnabled(false);
    boxRow2->addWidget(removeBox_);
    boxRow2->addWidget(clearBoxes_);
    boxLayout->addLayout(boxRow2);
    auto* bcNote = new QLabel(tr("A barcode that could not be read gets no suggestion."), boxGroup);
    bcNote->setWordWrap(true);
    boxLayout->addWidget(bcNote);
    left->addWidget(boxGroup);

    left->addStretch(1);
    auto* scroll = new SettingsScrollArea(this);
    scroll->setObjectName(QStringLiteral("wpSettingsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setWidget(settings_);
    root->addWidget(scroll);

    auto* right = new QVBoxLayout();
    whiteOnly_ = new QCheckBox(tr("Show white plate alone"), this);
    whiteOnly_->setObjectName(QStringLiteral("wpWhiteOnly"));
    right->addWidget(whiteOnly_);
    preview_ = new WhitePlatePreview(source_.page, source_.pagePt, this);
    preview_->setObjectName(QStringLiteral("wpPreview"));
    right->addWidget(preview_, 1);

    summary_ = new QLabel(tr("Choose a label area to preview the white plate."), this);
    summary_->setObjectName(QStringLiteral("wpSummary"));
    summary_->setWordWrap(true);
    right->addWidget(summary_);
    warnings_ = new QLabel(this);
    warnings_->setObjectName(QStringLiteral("wpWarnings"));
    warnings_->setWordWrap(true);
    right->addWidget(warnings_);
    auto* note = new QLabel(tr("A viewer that does not show overprint will show the white on top of the artwork. The right shrink depends on the press."), this);
    note->setWordWrap(true);
    right->addWidget(note);
    failure_ = new QLabel(this);
    failure_->setObjectName(QStringLiteral("whitePlateFailure"));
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
    create_->setObjectName(QStringLiteral("wpCreate"));
    create_->setDefault(true);
    create_->setEnabled(false);
    buttons->addWidget(cancelButton_);
    buttons->addWidget(create_);
    right->addLayout(buttons);
    root->addLayout(right, 1);

    loadSettings();

    // Spec 5.1 / Step and repeat 5.1: suggest Selected or smaller TrimBox; otherwise suggest NOTHING and say why.
    const auto trim = suggestedTrimBox(source_.trim, source_.pagePt);
    if (source_.selected) {
        useLabelSource(Selected);
    } else if (trim) {
        useLabelSource(Trim);
    } else {
        label_ = {0, 0, 0, 0};
        useLabelSource(Typed);
        labelMessage_->setText(source_.trim
                                   ? tr("The TrimBox is the whole page, so no label area was suggested. Select the cut line or type the size.")
                                   : tr("No object is selected and there is no TrimBox. Select the cut line or type the size."));
    }

    planTimer_.setSingleShot(true);
    planTimer_.setInterval(250);
    connect(&planTimer_, &QTimer::timeout, this, &WhitePlateDialog::startPlan);
    connect(&planWatcher_, &QFutureWatcher<Planned>::finished, this, &WhitePlateDialog::planFinished);
    connect(&writeWatcher_, &QFutureWatcher<Written>::finished, this, &WhitePlateDialog::writeFinished);
    connect(&progressTimer_, &QTimer::timeout, this, [this] {
        if (done_) progress_->setValue(static_cast<int>(done_->load() * 100));
    });

    connect(labelSource_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        useLabelSource(labelSource_->itemData(idx).toInt());
        schedulePlan();
    });
    for (int i = 0; i < 4; ++i) {
        connect(labelFields_[i], QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) {
            label_ = {labelFields_[0]->value() * kPtPerMm, labelFields_[1]->value() * kPtPerMm,
                      labelFields_[2]->value() * kPtPerMm, labelFields_[3]->value() * kPtPerMm};
            if (label_[2] > 0 && label_[3] > 0) labelMessage_->clear();
            schedulePlan();
        });
    }
    connect(bleed_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &WhitePlateDialog::schedulePlan);
    connect(mode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &WhitePlateDialog::schedulePlan);
    connect(inkName_, &QLineEdit::textChanged, this, &WhitePlateDialog::schedulePlan);
    connect(shrink_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &WhitePlateDialog::schedulePlan);
    connect(smallParts_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &WhitePlateDialog::schedulePlan);
    connect(includeWhite_, &QCheckBox::toggled, this, &WhitePlateDialog::schedulePlan);
    connect(includeEdgeWhite_, &QCheckBox::toggled, this, &WhitePlateDialog::schedulePlan);
    connect(confirmOtherWhite_, &QCheckBox::toggled, this, &WhitePlateDialog::schedulePlan);
    connect(inkList_, &QListWidget::itemChanged, this, &WhitePlateDialog::schedulePlan);
    connect(whiteOnly_, &QCheckBox::toggled, this, [this](bool on) {
        preview_->setPlan(plan_ ? &*plan_ : nullptr, on, boxesPt_);
    });
    connect(drawBox_, &QPushButton::toggled, this, [this](bool on) { preview_->setDrawingBox(on); });
    connect(preview_, &WhitePlatePreview::boxDrawn, this, [this](const QRectF& r) {
        drawBox_->setChecked(false);
        addBox({r.left(), r.top(), r.right(), r.bottom()});
    });
    connect(addBarcodeBoxes_, &QPushButton::clicked, this, &WhitePlateDialog::addNextBarcodeBox);
    connect(addTypedBox_, &QPushButton::clicked, this, [this] {
        const double x = boxFields_[0]->value() * kPtPerMm;
        const double y = boxFields_[1]->value() * kPtPerMm;
        const double w = boxFields_[2]->value() * kPtPerMm;
        const double h = boxFields_[3]->value() * kPtPerMm;
        if (w > 0.5 && h > 0.5) addBox({x, y, x + w, y + h});
    });
    connect(removeBox_, &QPushButton::clicked, this, &WhitePlateDialog::removeSelectedBox);
    connect(boxList_, &QListWidget::currentRowChanged, this, [this](int row) { removeBox_->setEnabled(row >= 0); });
    connect(clearBoxes_, &QPushButton::clicked, this, [this] {
        boxesPt_.clear();
        refreshBoxList();
        schedulePlan();
    });
    connect(create_, &QPushButton::clicked, this, &WhitePlateDialog::create);
    connect(cancelButton_, &QPushButton::clicked, this, &WhitePlateDialog::reject);

    if (label_[2] > 0 && label_[3] > 0) startPlan();
}

WhitePlateDialog::~WhitePlateDialog() {
    planCancel_.requestCancel();
    writeCancel_.requestCancel();
    if (planWatcher_.isRunning()) planWatcher_.waitForFinished();
    if (writeWatcher_.isRunning()) writeWatcher_.waitForFinished();
}

void WhitePlateDialog::useLabelSource(int source) {
    const auto trim = suggestedTrimBox(source_.trim, source_.pagePt);
    QRectF chosen(0, 0, 0, 0);
    if (source == Selected && source_.selected) {
        chosen = *source_.selected;
        labelMessage_->clear();
    } else if (source == Trim && trim) {
        chosen = *trim;
        labelMessage_->clear();
    } else if (source == Typed) {
        chosen = QRectF(label_[0], label_[1], label_[2], label_[3]);
    }
    label_ = {chosen.left(), chosen.top(), chosen.width(), chosen.height()};
    const int idx = labelSource_->findData(source);
    if (idx >= 0) {
        labelSource_->blockSignals(true);
        labelSource_->setCurrentIndex(idx);
        labelSource_->blockSignals(false);
    }
    const bool editable = (source == Typed);
    for (int i = 0; i < 4; ++i) {
        labelFields_[i]->blockSignals(true);
        labelFields_[i]->setValue(label_[i] * kMmPerPt);
        labelFields_[i]->setReadOnly(!editable);
        labelFields_[i]->blockSignals(false);
    }
}

pdffix::WhitePlateOptions WhitePlateDialog::options() const {
    pdffix::WhitePlateOptions o;
    o.pageIndex = source_.pageIndex;
    o.labelPt[0] = label_[0];
    o.labelPt[1] = label_[1];
    o.labelPt[2] = label_[0] + label_[2];
    o.labelPt[3] = label_[1] + label_[3];
    o.bleedPt = bleed_->value() * kPtPerMm;
    o.mode = static_cast<pdffix::WhitePlateOptions::Mode>(mode_->currentData().toInt());
    o.inkName = inkName_->text().trimmed().toUtf8().toStdString();
    o.shrinkMm = shrink_->value();
    o.smallParts = static_cast<pdffix::WhitePlateOptions::SmallParts>(smallParts_->currentData().toInt());
    o.includeWhiteObjects = includeWhite_->isChecked();
    o.includeEdgeWhiteObjects = includeEdgeWhite_->isChecked();
    o.confirmOtherWhiteInk = confirmOtherWhite_->isChecked();
    o.boxesPt = boxesPt_;
    for (int i = 0; i < inkList_->count(); ++i) {
        const auto* item = inkList_->item(i);
        if (item->checkState() == Qt::Unchecked) o.disabledInks.push_back(item->text().toUtf8().toStdString());
    }
    return o;
}

void WhitePlateDialog::schedulePlan() {
    create_->setEnabled(false);
    if (label_[2] <= 0 || label_[3] <= 0) {
        plan_.reset();
        preview_->setPlan(nullptr, whiteOnly_->isChecked(), boxesPt_);
        summary_->setText(tr("Choose a label area to preview the white plate."));
        return;
    }
    if (planWatcher_.isRunning()) {
        planPending_ = true;
        planCancel_.requestCancel();
        return;
    }
    planTimer_.start();
}

void WhitePlateDialog::startPlan() {
    if (!planner_ || writeWatcher_.isRunning()) return;
    if (label_[2] <= 0 || label_[3] <= 0) return;
    planPending_ = false;
    planCancel_ = {};
    failure_->clear();
    summary_->setText(tr("Calculating..."));
    const auto opts = options();
    const auto cancel = planCancel_.token();
    const auto fn = planner_;
    planWatcher_.setFuture(QtConcurrent::run([fn, opts, cancel] {
        Planned r;
        r.ok = fn(opts, cancel, {}, &r.plan, &r.error);
        return r;
    }));
}

void WhitePlateDialog::planFinished() {
    const Planned r = planWatcher_.result();
    if (planPending_) {
        startPlan();
        return;
    }
    if (!r.ok) {
        plan_.reset();
        preview_->setPlan(nullptr, whiteOnly_->isChecked(), boxesPt_);
        failure_->setText(QString::fromStdString(r.error));
        summary_->clear();
        warnings_->clear();
        create_->setEnabled(false);
        addBarcodeBoxes_->setEnabled(false);
        return;
    }
    plan_ = r.plan;
    preview_->setPlan(&*plan_, whiteOnly_->isChecked(), boxesPt_);
    updateSummary();
    create_->setEnabled(true);
}

void WhitePlateDialog::updateSummary() {
    if (!plan_) return;
    const bool keepsSmallParts = smallParts_->currentData().toInt() ==
                                 static_cast<int>(pdffix::WhitePlateOptions::SmallParts::KeepWithoutShrink);
    const QString text = keepsSmallParts
                             ? tr("White coverage: %1% | Small parts with white, not shrunk: %2 | White objects: %3")
                             : tr("White coverage: %1% | Small parts without white: %2 | White objects: %3");
    summary_->setText(text.arg(plan_->coveragePercent, 0, 'f', 1)
                          .arg(plan_->lostParts.size())
                          .arg(plan_->whiteObjects.size()));
    QStringList lines;
    for (const auto& w : plan_->warnings) lines.push_back(QString::fromStdString(w));
    warnings_->setText(lines.join(QStringLiteral("\n")));

    int unconfirmed = 0;
    for (const auto& s : plan_->suggestedBarcodeBoxes) {
        bool exists = false;
        for (const auto& b : boxesPt_) if (sameBox(b, s)) exists = true;
        if (!exists) ++unconfirmed;
    }
    addBarcodeBoxes_->setEnabled(unconfirmed > 0);
    addBarcodeBoxes_->setText(unconfirmed > 0
                                  ? tr("Confirm barcode box (%1 left)").arg(unconfirmed)
                                  : tr("Confirm barcode box"));
}

void WhitePlateDialog::addBox(const std::array<double, 4>& box) {
    for (const auto& existing : boxesPt_) {
        if (sameBox(existing, box)) return;  // never add duplicates
    }
    boxesPt_.push_back(box);
    refreshBoxList();
    schedulePlan();
}

void WhitePlateDialog::addNextBarcodeBox() {
    if (!plan_) return;
    for (const auto& s : plan_->suggestedBarcodeBoxes) {
        bool exists = false;
        for (const auto& b : boxesPt_) if (sameBox(b, s)) exists = true;
        if (!exists) {
            addBox(s);
            return;
        }
    }
}

void WhitePlateDialog::removeSelectedBox() {
    const int row = boxList_->currentRow();
    if (row < 0 || row >= static_cast<int>(boxesPt_.size())) return;
    boxesPt_.erase(boxesPt_.begin() + row);
    refreshBoxList();
    schedulePlan();
}

void WhitePlateDialog::refreshBoxList() {
    boxList_->clear();
    for (const auto& b : boxesPt_) {
        const QString text = tr("%1, %2 mm  (%3 x %4 mm)")
                                 .arg(b[0] * kMmPerPt, 0, 'f', 1)
                                 .arg(b[1] * kMmPerPt, 0, 'f', 1)
                                 .arg((b[2] - b[0]) * kMmPerPt, 0, 'f', 1)
                                 .arg((b[3] - b[1]) * kMmPerPt, 0, 'f', 1);
        boxList_->addItem(text);
    }
    clearBoxes_->setEnabled(!boxesPt_.empty());
    removeBox_->setEnabled(boxList_->currentRow() >= 0);
    preview_->setPlan(plan_ ? &*plan_ : nullptr, whiteOnly_->isChecked(), boxesPt_);
}

void WhitePlateDialog::create() {
    if (!plan_ || !writer_ || !chooser_) return;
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

void WhitePlateDialog::writeFinished() {
    progressTimer_.stop();
    progress_->setVisible(false);
    settings_->setEnabled(true);
    const Written r = writeWatcher_.result();
    if (!r.ok) {
        failure_->setText(QString::fromStdString(r.error));
        create_->setEnabled(plan_.has_value());
        if (closing_) QDialog::reject();
        return;
    }
    accept();
}

void WhitePlateDialog::reject() {
    if (writeWatcher_.isRunning()) {
        closing_ = true;
        writeCancel_.requestCancel();
        return;
    }
    planCancel_.requestCancel();
    QDialog::reject();
}

void WhitePlateDialog::loadSettings() {
    // Remembers settings EXCEPT label area and boxes (spec section 9).
    QSettings s;
    s.beginGroup(QStringLiteral("WhitePlate"));
    inkName_->setText(s.value(QStringLiteral("inkName"), QStringLiteral("White")).toString());
    shrink_->setValue(s.value(QStringLiteral("shrinkMm"), 0.1).toDouble());
    bleed_->setValue(s.value(QStringLiteral("bleedMm"), 0.0).toDouble());
    const int m = s.value(QStringLiteral("mode"), 0).toInt();
    mode_->setCurrentIndex(std::clamp(m, 0, mode_->count() - 1));
    const int sp = s.value(QStringLiteral("smallParts"), 0).toInt();
    smallParts_->setCurrentIndex(std::clamp(sp, 0, smallParts_->count() - 1));
    includeWhite_->setChecked(s.value(QStringLiteral("includeWhiteObjects"), true).toBool());
    includeEdgeWhite_->setChecked(s.value(QStringLiteral("includeEdgeWhiteObjects"), false).toBool());
    s.endGroup();
}

void WhitePlateDialog::saveSettings() const {
    QSettings s;
    s.beginGroup(QStringLiteral("WhitePlate"));
    s.setValue(QStringLiteral("inkName"), inkName_->text().trimmed());
    s.setValue(QStringLiteral("shrinkMm"), shrink_->value());
    s.setValue(QStringLiteral("bleedMm"), bleed_->value());
    s.setValue(QStringLiteral("mode"), mode_->currentIndex());
    s.setValue(QStringLiteral("smallParts"), smallParts_->currentIndex());
    s.setValue(QStringLiteral("includeWhiteObjects"), includeWhite_->isChecked());
    s.setValue(QStringLiteral("includeEdgeWhiteObjects"), includeEdgeWhite_->isChecked());
    s.endGroup();
}

}  // namespace librexpress::ui
