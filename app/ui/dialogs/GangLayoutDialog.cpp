#include "GangLayoutDialog.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {
namespace {

constexpr double kPtPerMm = 72.0 / 25.4;
constexpr int kMostLabels = 24;
enum Column { FileColumn, SizeColumn, QuantityColumn, RotationColumn, TurnColumn, CopiesColumn, ProducedColumn, OverrunColumn, ColumnCount };

std::string utf8(const QString& text) { return text.toUtf8().toStdString(); }
QString inMm(double points) { return QString::number(points / kPtPerMm, 'f', 1); }
QRectF rectOf(const double r[4]) { return QRectF(QPointF(r[0], r[1]), QPointF(r[2], r[3])); }

std::optional<pdffix::pexport::FileStat> statOf(const std::string& path) {
    pdffix::pexport::FileStat stat;
    if (!pdffix::pexport::makeWinFileOps()->stat(path, &stat).ok) return std::nullopt;
    return stat;
}

}  // namespace

// ---- preview ----------------------------------------------------------------------------------------------

GangLayoutPreview::GangLayoutPreview(QWidget* parent) : QWidget(parent) {
    setAccessibleName(tr("Preview of the layout"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QColor GangLayoutPreview::colourOf(int label) { return QColor::fromHsv((210 + label * 137) % 360, 190, 200); }

void GangLayoutPreview::setPlan(const std::optional<pdffix::GangPlan>& plan, std::vector<Art> art, double bleedPt) {
    plan_ = plan;
    art_ = std::move(art);
    bleed_ = bleedPt;
    update();
}

void GangLayoutPreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF room = QRectF(rect()).adjusted(8, 8, -8, -8);
    if (!plan_ || room.isEmpty() || !(plan_->pageWidthPt > 0) || !(plan_->pageHeightPt > 0)) return;
    const double scale = std::min(room.width() / plan_->pageWidthPt, room.height() / plan_->pageHeightPt);
    const QSizeF size(plan_->pageWidthPt * scale, plan_->pageHeightPt * scale);
    painter.translate(room.center() - QPointF(size.width() / 2, size.height() / 2));
    painter.scale(scale, scale);
    const auto line = [](const QColor& colour, double width = 1) {
        QPen pen(colour, width);
        pen.setCosmetic(true);
        return pen;
    };
    const QRectF sheet(0, 0, plan_->pageWidthPt, plan_->pageHeightPt);
    painter.fillRect(sheet, Qt::white);
    for (const auto& copy : plan_->copies) {
        const QRectF label = rectOf(copy.labelPt);
        const QColor colour = colourOf(copy.labelIndex);
        const Art* art = static_cast<size_t>(copy.labelIndex) < art_.size() ? &art_[static_cast<size_t>(copy.labelIndex)] : nullptr;
        QColor tint = colour;
        tint.setAlpha(40);
        if (art && !art->page.isNull() && art->pagePt.width() > 0 && art->pagePt.height() > 0) {
            const QRectF area = art->labelPt.adjusted(-bleed_, -bleed_, bleed_, bleed_);
            const double sx = art->page.width() / art->pagePt.width(), sy = art->page.height() / art->pagePt.height();
            painter.save();
            painter.setClipRect(rectOf(copy.clipPt));
            painter.translate(label.center());
            painter.rotate(copy.rotation);
            painter.drawImage(QRectF(-area.width() / 2, -area.height() / 2, area.width(), area.height()), art->page,
                              QRectF(area.x() * sx, area.y() * sy, area.width() * sx, area.height() * sy));
            painter.restore();
        }
        painter.fillRect(label, tint);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(line(colour, 2));
        painter.drawRect(label);

        // The label's number, standing like the label.
        painter.save();
        painter.translate(label.center());
        painter.rotate(copy.rotation);
        const double height = std::min(std::min(label.width(), label.height()) * .4, 22 / scale);
        QFont font = painter.font();
        font.setPixelSize(100);
        painter.setFont(font);
        painter.scale(height / 100, height / 100);
        const QString number = QString::number(copy.labelIndex + 1);
        QRectF box = painter.fontMetrics().boundingRect(number);
        box.moveCenter(QPointF(0, 0));
        box.adjust(-25, -8, 25, 8);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 220));
        painter.drawRoundedRect(box, 15, 15);
        painter.setPen(colour.darker(160));
        painter.drawText(box, Qt::AlignCenter, number);
        painter.restore();
    }
    painter.setPen(line(Qt::black));
    for (const auto& mark : plan_->cutMarks) {
        const auto& xy = mark.path.xy;
        painter.drawLine(QPointF(xy[0], xy[1]), QPointF(xy[2], xy[3]));
    }
    for (const auto& mark : plan_->marks) painter.fillRect(rectOf(mark.rectPt), QColor(120, 120, 120));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(line(palette().mid().color()));
    painter.drawRect(sheet);
}

// ---- dialog -----------------------------------------------------------------------------------------------

QDoubleSpinBox* GangLayoutDialog::length(QFormLayout* form, const QString& label, const char* name, double value, double largest,
                                         double step) {
    auto* box = new QDoubleSpinBox(settings_);
    box->setObjectName(QString::fromLatin1(name));
    box->setAccessibleName(QString(label).remove(QLatin1Char('&')).remove(QLatin1Char(':')));
    box->setDecimals(2);
    box->setRange(0, largest);
    box->setSingleStep(step);
    box->setSuffix(tr(" mm"));
    box->setKeyboardTracking(false);
    box->setValue(value);
    form->addRow(label, box);
    connect(box, &QDoubleSpinBox::valueChanged, this, &GangLayoutDialog::changed);
    return box;
}

GangLayoutDialog::GangLayoutDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), writer_(std::move(writer)), chooser_(std::move(chooser)) {
    setWindowTitle(tr("Gang labels"));
    resize(1180, 820);
    const double longest = pdffix::kMaxLayoutSidePt / kPtPerMm;

    auto* root = new QHBoxLayout(this);
    settings_ = new QWidget(this);
    auto* left = new QVBoxLayout(settings_);
    left->setContentsMargins(0, 0, 0, 0);
    const auto group = [&](const QString& title) {
        auto* box = new QGroupBox(title, settings_);
        left->addWidget(box);
        return new QFormLayout(box);
    };

    auto* material = group(tr("Cutting and material"));
    cutting_ = new QComboBox(settings_);
    cutting_->setObjectName(QStringLiteral("glCutting"));
    cutting_->setAccessibleName(tr("Cutting"));
    cutting_->addItems({tr("Slit lanes (roll)"), tr("Guillotine (sheets)"), tr("Free positions (laser or plotter)")});
    material->addRow(tr("&Cutting:"), cutting_);
    material_ = new QComboBox(settings_);
    material_->setObjectName(QStringLiteral("glMaterial"));
    material_->setAccessibleName(tr("Material"));
    material_->addItems({tr("Roll"), tr("Sheets")});
    material->addRow(tr("Mate&rial:"), material_);
    media_ = new QPlainTextEdit(QStringLiteral("330 x 508"), settings_);
    media_->setObjectName(QStringLiteral("glMedia"));
    media_->setAccessibleName(tr("Sizes in millimetres, width x height"));
    media_->setTabChangesFocus(true);
    media_->setMaximumHeight(80);
    material->addRow(tr("Si&zes (mm):"), media_);
    auto* hint = new QLabel(tr("One size on each line: width x height. On a roll the height is the repeat."), settings_);
    hint->setWordWrap(true);
    material->addRow(hint);
    connect(cutting_, &QComboBox::currentIndexChanged, this, &GangLayoutDialog::changed);
    connect(material_, &QComboBox::currentIndexChanged, this, &GangLayoutDialog::changed);
    connect(media_, &QPlainTextEdit::textChanged, this, &GangLayoutDialog::changed);

    auto* spacing = group(tr("Spacing"));
    gapAcross_ = length(spacing, tr("Gap a&cross:"), "glGapAcross", 3, 500, .5);
    gapAround_ = length(spacing, tr("Gap ar&ound:"), "glGapAround", 3, 500, .5);
    side_ = length(spacing, tr("&Side margins:"), "glSideMargin", 5, 500);
    end_ = length(spacing, tr("&Top and bottom margin:"), "glEndMargin", 5, 500);
    gripper_ = length(spacing, tr("&Gripper (bottom edge):"), "glGripper", 10, 500);
    bleed_ = length(spacing, tr("B&leed:"), "glBleed", 1.5, 50, .5);
    height_ = new QDoubleSpinBox(settings_);
    height_->setObjectName(QStringLiteral("glHeight"));
    height_->setAccessibleName(tr("Print height"));
    height_->setDecimals(2);
    height_->setRange(80, 100);
    height_->setSingleStep(.1);
    height_->setSuffix(tr(" %"));
    height_->setKeyboardTracking(false);
    height_->setValue(100);
    spacing->addRow(tr("Print &height:"), height_);
    connect(height_, &QDoubleSpinBox::valueChanged, this, &GangLayoutDialog::changed);

    marks_ = new QGroupBox(tr("Mar&ks in the side margins"), settings_);
    marks_->setObjectName(QStringLiteral("glMarks"));
    marks_->setCheckable(true);
    marks_->setChecked(false);
    left->addWidget(marks_);
    auto* marks = new QVBoxLayout(marks_);
    const auto check = [&](const QString& text, const char* name) {
        auto* box = new QCheckBox(text, marks_);
        box->setObjectName(QString::fromLatin1(name));
        box->setChecked(true);
        marks->addWidget(box);
        connect(box, &QCheckBox::toggled, this, &GangLayoutDialog::changed);
        return box;
    };
    registers_ = check(tr("Register marks"), "glRegisters");
    names_ = check(tr("Ink names"), "glNames");
    patches_ = check(tr("Tint patches"), "glPatches");
    connect(marks_, &QGroupBox::toggled, this, &GangLayoutDialog::changed);

    cropMarks_ = new QGroupBox(tr("Crop marks"), settings_);
    cropMarks_->setObjectName(QStringLiteral("glCropMarks"));
    cropMarks_->setCheckable(true);
    left->addWidget(cropMarks_);
    auto* crop = new QFormLayout(cropMarks_);
    cropLength_ = length(crop, tr("Length:"), "glCropLength", 5, 50);
    cropOffset_ = length(crop, tr("Distance from the label:"), "glCropOffset", 3, 50, .5);
    cropLine_ = length(crop, tr("Line width:"), "glCropLine", .1, 1, .05);
    connect(cropMarks_, &QGroupBox::toggled, this, &GangLayoutDialog::changed);
    left->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(settings_);
    scroll->setMinimumWidth(settings_->sizeHint().width() + 30);
    root->addWidget(scroll);

    auto* right = new QVBoxLayout();
    labels_ = new QWidget(this);
    auto* list = new QVBoxLayout(labels_);
    list->setContentsMargins(0, 0, 0, 0);
    table_ = new QTableWidget(0, ColumnCount, labels_);
    table_->setObjectName(QStringLiteral("glLabels"));
    table_->setAccessibleName(tr("Labels"));
    table_->setHorizontalHeaderLabels({tr("Label"), tr("Size (mm)"), tr("Quantity"), tr("Rotation"), tr("May turn"), tr("Per impression"),
                                       tr("Made"), tr("Extra")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(FileColumn, QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();  // the names carry the numbers
    table_->setMinimumHeight(150);
    list->addWidget(table_);
    auto* editing = new QHBoxLayout();
    const auto button = [&](const QString& text, const char* name) {
        auto* made = new QPushButton(text, labels_);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        editing->addWidget(made);
        return made;
    };
    add_ = button(tr("&Add labels…"), "glAdd");
    duplicate_ = button(tr("Add ne&xt page"), "glDuplicate");
    remove_ = button(tr("Remo&ve"), "glRemove");
    editing->addStretch(1);
    list->addLayout(editing);
    auto* detail = new QHBoxLayout();
    const auto caption = [&](const QString& text, QWidget* field) {
        auto* made = new QLabel(text, labels_);
        made->setBuddy(field);
        detail->addWidget(made);
        detail->addWidget(field);
    };
    page_ = new QSpinBox(labels_);
    page_->setObjectName(QStringLiteral("glPage"));
    page_->setKeyboardTracking(false);
    caption(tr("&Page:"), page_);
    area_ = new QComboBox(labels_);
    area_->setObjectName(QStringLiteral("glArea"));
    area_->addItems({tr("Whole page"), tr("TrimBox"), tr("Selected object"), tr("Typed")});
    caption(tr("Are&a:"), area_);
    const char* const names[] = {"glX", "glY", "glWidth", "glAreaHeight"};
    const QString captions[] = {tr("Left:"), tr("Top:"), tr("Width:"), tr("Height:")};
    for (int i = 0; i < 4; ++i) {
        auto* box = new QDoubleSpinBox(labels_);
        box->setObjectName(QString::fromLatin1(names[i]));
        box->setDecimals(2);
        box->setRange(0, longest);
        box->setSuffix(tr(" mm"));
        box->setKeyboardTracking(false);
        fields_[static_cast<size_t>(i)] = box;
        caption(captions[i], box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] {
            const int at = table_->currentRow();
            if (at < 0 || rows_[static_cast<size_t>(at)].mode != Typed) return;
            rows_[static_cast<size_t>(at)].typed = QRectF(fields_[0]->value() * kPtPerMm, fields_[1]->value() * kPtPerMm,
                                                          fields_[2]->value() * kPtPerMm, fields_[3]->value() * kPtPerMm);
            fillTable();
            changed();
        });
    }
    detail->addStretch(1);
    list->addLayout(detail);
    right->addWidget(labels_);

    connect(add_, &QPushButton::clicked, this, [this] {
        if (source_.chooseFiles)
            for (const auto& path : source_.chooseFiles()) addFile(path);
    });
    connect(duplicate_, &QPushButton::clicked, this, &GangLayoutDialog::duplicateRow);
    connect(remove_, &QPushButton::clicked, this, &GangLayoutDialog::removeRow);
    connect(table_, &QTableWidget::itemSelectionChanged, this, &GangLayoutDialog::syncEditor);
    connect(page_, &QSpinBox::valueChanged, this, [this](int value) {
        const int at = table_->currentRow();
        if (at < 0) return;
        Row& row = rows_[static_cast<size_t>(at)];
        LabelFileInfo info;
        std::string error;
        if (!source_.inspect || !source_.inspect(row.path, value - 1, &info, &error)) return;
        row.pageIndex = value - 1;
        row.info = info;
        if (row.mode == TrimBox && !suggestedTrimBox(info.trimPt, info.pagePt)) row.mode = WholePage;
        if (row.mode == Selected) row.mode = WholePage;
        fillTable();
        syncEditor();
        changed();
    });
    connect(area_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const int at = table_->currentRow();
        if (at < 0) return;
        Row& row = rows_[static_cast<size_t>(at)];
        if (index == Typed && row.mode != Typed) row.typed = areaOf(row);
        row.mode = static_cast<AreaMode>(index);
        fillTable();
        syncEditor();
        changed();
    });

    preview_ = new GangLayoutPreview(this);
    preview_->setObjectName(QStringLiteral("glPreview"));
    right->addWidget(preview_, 1);
    const auto text = [&](const char* name) {
        auto* made = new QLabel(this);
        made->setObjectName(QString::fromLatin1(name));
        made->setWordWrap(true);
        made->setTextInteractionFlags(Qt::TextSelectableByMouse);
        right->addWidget(made);
        return made;
    };
    summary_ = text("glSummary");
    notes_ = text("glNotes");
    failure_ = text("glFailure");
    progress_ = new QProgressBar(this);
    progress_->setRange(0, 100);
    progress_->hide();
    right->addWidget(progress_);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    cancelButton_ = new QPushButton(tr("Cancel"), this);
    cancelButton_->setAutoDefault(false);
    create_ = new QPushButton(tr("Create PDF…"), this);
    create_->setObjectName(QStringLiteral("glCreate"));
    create_->setDefault(true);
    create_->setEnabled(false);
    buttons->addWidget(cancelButton_);
    buttons->addWidget(create_);
    right->addLayout(buttons);
    root->addLayout(right, 1);

    connect(create_, &QPushButton::clicked, this, &GangLayoutDialog::create);
    connect(cancelButton_, &QPushButton::clicked, this, &GangLayoutDialog::reject);
    connect(&planWatcher_, &QFutureWatcher<Planned>::finished, this, &GangLayoutDialog::planFinished);
    connect(&writeWatcher_, &QFutureWatcher<Written>::finished, this, &GangLayoutDialog::writeFinished);
    planTimer_.setSingleShot(true);
    planTimer_.setInterval(250);
    connect(&planTimer_, &QTimer::timeout, this, &GangLayoutDialog::startPlan);
    connect(&progressTimer_, &QTimer::timeout, this, [this] {
        if (done_) progress_->setValue(static_cast<int>(done_->load() * 100));
    });
    loadSettings();

    // The page that is open is the first label.
    Row first;
    first.path = source_.inputPath;
    first.pageIndex = source_.pageIndex;
    first.stat = source_.expectedStat;
    std::string error;
    if (source_.inspect && source_.inspect(first.path, first.pageIndex, &first.info, &error)) {
        first.mode = source_.selected ? Selected : suggestedTrimBox(first.info.trimPt, first.info.pagePt) ? TrimBox : WholePage;
        addRow(std::move(first));
    } else {
        failure_->setText(QString::fromStdString(error));
    }
    changed();
}

GangLayoutDialog::~GangLayoutDialog() {
    planCancel_.requestCancel();
    cancel_.requestCancel();
    planWatcher_.disconnect(this);
    writeWatcher_.disconnect(this);
    planWatcher_.waitForFinished();
    writeWatcher_.waitForFinished();
}

QRectF GangLayoutDialog::areaOf(const Row& row) const {
    switch (row.mode) {
        case WholePage: break;
        case TrimBox:
            if (const auto trim = suggestedTrimBox(row.info.trimPt, row.info.pagePt)) return *trim;
            break;
        case Selected:
            if (source_.selected) return *source_.selected;
            break;
        case Typed: return row.typed;
    }
    return QRectF(QPointF(0, 0), row.info.pagePt);
}

void GangLayoutDialog::addFile(const QString& path) {
    if (static_cast<int>(rows_.size()) >= kMostLabels) return;
    Row row;
    row.path = utf8(path);
    row.stat = statOf(row.path);
    std::string error;
    if (!source_.inspect || !source_.inspect(row.path, 0, &row.info, &error)) {
        QMessageBox::warning(this, tr("The label was not added"),
                             QFileInfo(path).fileName() + QStringLiteral("\n\n") + QString::fromStdString(error));
        return;
    }
    row.mode = suggestedTrimBox(row.info.trimPt, row.info.pagePt) ? TrimBox : WholePage;
    addRow(std::move(row));
    changed();
}

void GangLayoutDialog::addRow(Row row) {
    rows_.push_back(std::move(row));
    const int at = table_->rowCount();
    table_->insertRow(at);
    for (const int column : {FileColumn, SizeColumn, CopiesColumn, ProducedColumn, OverrunColumn})
        table_->setItem(at, column, new QTableWidgetItem());
    const Row& added = rows_.back();
    auto* quantity = new QSpinBox();
    quantity->setObjectName(QStringLiteral("glQuantity"));
    quantity->setAccessibleName(tr("Quantity"));
    quantity->setRange(1, static_cast<int>(pdffix::kMaxGangQuantity));
    quantity->setValue(static_cast<int>(added.quantity));
    quantity->setKeyboardTracking(false);
    auto* rotation = new QComboBox();
    rotation->setObjectName(QStringLiteral("glRotation"));
    rotation->setAccessibleName(tr("Rotation"));
    rotation->addItems({tr("None"), tr("90°"), tr("180°"), tr("270°")});
    rotation->setCurrentIndex(added.rotation / 90);
    auto* turn = new QCheckBox();
    turn->setObjectName(QStringLiteral("glTurn"));
    turn->setAccessibleName(tr("May turn by 90 degrees"));
    turn->setChecked(added.mayTurn);
    table_->setCellWidget(at, QuantityColumn, quantity);
    table_->setCellWidget(at, RotationColumn, rotation);
    table_->setCellWidget(at, TurnColumn, turn);
    // The rows move when one is removed, so each control finds its own.
    const auto rowOf = [this](QWidget* control, int column) {
        for (int i = 0; i < table_->rowCount(); ++i)
            if (table_->cellWidget(i, column) == control) return i;
        return -1;
    };
    connect(quantity, &QSpinBox::valueChanged, this, [this, quantity, rowOf](int value) {
        const int i = rowOf(quantity, QuantityColumn);
        if (i < 0) return;
        rows_[static_cast<size_t>(i)].quantity = value;
        changed();
    });
    connect(rotation, &QComboBox::currentIndexChanged, this, [this, rotation, rowOf](int index) {
        const int i = rowOf(rotation, RotationColumn);
        if (i < 0) return;
        rows_[static_cast<size_t>(i)].rotation = index * 90;
        changed();
    });
    connect(turn, &QCheckBox::toggled, this, [this, turn, rowOf](bool on) {
        const int i = rowOf(turn, TurnColumn);
        if (i < 0) return;
        rows_[static_cast<size_t>(i)].mayTurn = on;
        changed();
    });
    fillTable();
    table_->selectRow(at);
    syncEditor();
}

void GangLayoutDialog::fillTable() {
    for (size_t i = 0; i < rows_.size(); ++i) {
        const Row& row = rows_[i];
        const int at = static_cast<int>(i);
        auto* name = table_->item(at, FileColumn);
        const QString path = QString::fromStdString(row.path);
        QString title = QStringLiteral("%1. %2").arg(i + 1).arg(QFileInfo(path).fileName());
        if (row.info.pageCount > 1) title += tr(", page %1").arg(row.pageIndex + 1);
        name->setText(title);
        name->setToolTip(path);
        name->setForeground(GangLayoutPreview::colourOf(at).darker(130));
        const QRectF area = areaOf(row);
        table_->item(at, SizeColumn)->setText(tr("%1 x %2").arg(inMm(area.width()), inMm(area.height())));
    }
}

void GangLayoutDialog::showResults() {
    const bool shown = plan_ && plan_->results.size() == rows_.size();
    for (size_t i = 0; i < rows_.size(); ++i) {
        const int at = static_cast<int>(i);
        table_->item(at, CopiesColumn)->setText(shown ? QString::number(plan_->results[i].copies) : QString());
        table_->item(at, ProducedColumn)->setText(shown ? QString::number(plan_->results[i].produced) : QString());
        table_->item(at, OverrunColumn)->setText(shown ? QString::number(plan_->results[i].overrun) : QString());
    }
}

void GangLayoutDialog::syncEditor() {
    const int at = table_->currentRow();
    const bool has = at >= 0 && static_cast<size_t>(at) < rows_.size();
    remove_->setEnabled(has);
    duplicate_->setEnabled(has && static_cast<int>(rows_.size()) < kMostLabels &&
                           rows_[static_cast<size_t>(at)].pageIndex + 1 < rows_[static_cast<size_t>(at)].info.pageCount);
    add_->setEnabled(static_cast<int>(rows_.size()) < kMostLabels);
    page_->setEnabled(has && rows_[static_cast<size_t>(at)].info.pageCount > 1);
    area_->setEnabled(has);
    for (auto* box : fields_) box->setEnabled(has && rows_[static_cast<size_t>(at)].mode == Typed);
    if (!has) return;
    const Row& row = rows_[static_cast<size_t>(at)];
    const QSignalBlocker one(page_), two(area_);
    page_->setRange(1, std::max(1, row.info.pageCount));
    page_->setValue(row.pageIndex + 1);
    auto* model = static_cast<QStandardItemModel*>(area_->model());
    model->item(TrimBox)->setEnabled(suggestedTrimBox(row.info.trimPt, row.info.pagePt).has_value());
    model->item(Selected)->setEnabled(source_.selected && row.path == source_.inputPath && row.pageIndex == source_.pageIndex);
    area_->setCurrentIndex(row.mode);
    const QRectF area = areaOf(row);
    const double values[4] = {area.x(), area.y(), area.width(), area.height()};
    for (size_t i = 0; i < 4; ++i) {
        const QSignalBlocker blocker(fields_[i]);
        fields_[i]->setValue(values[i] / kPtPerMm);
    }
}

void GangLayoutDialog::removeRow() {
    const int at = table_->currentRow();
    if (at < 0) return;
    rows_.erase(rows_.begin() + at);
    table_->removeRow(at);
    fillTable();
    syncEditor();
    changed();
}

void GangLayoutDialog::duplicateRow() {
    const int at = table_->currentRow();
    if (at < 0 || static_cast<int>(rows_.size()) >= kMostLabels) return;
    Row row = rows_[static_cast<size_t>(at)];
    std::string error;
    LabelFileInfo info;
    if (row.pageIndex + 1 >= row.info.pageCount || !source_.inspect || !source_.inspect(row.path, row.pageIndex + 1, &info, &error))
        return;
    ++row.pageIndex;
    row.info = info;
    if (row.mode == Selected) row.mode = WholePage;
    if (row.mode == TrimBox && !suggestedTrimBox(info.trimPt, info.pagePt)) row.mode = WholePage;
    addRow(std::move(row));
    changed();
}

bool GangLayoutDialog::readOptions(pdffix::GangOptions* o, std::string* error) const {
    const auto points = [](const QDoubleSpinBox* box) { return box->value() * kPtPerMm; };
    o->cutting = static_cast<pdffix::GangCutting>(cutting_->currentIndex());
    o->roll = material_->currentIndex() == 0;
    static const QRegularExpression size(QStringLiteral("^\\s*(\\d+(?:[.,]\\d+)?)\\s*[x×*]\\s*(\\d+(?:[.,]\\d+)?)\\s*(?:mm)?\\s*$"),
                                         QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = media_->toPlainText().split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        if (line.trimmed().isEmpty()) continue;
        const auto match = size.match(line);
        const auto number = [&](int group) { return match.captured(group).replace(QLatin1Char(','), QLatin1Char('.')).toDouble() * kPtPerMm; };
        if (!match.hasMatch()) {
            *error = utf8(tr("\"%1\" is not a size. Type width x height in millimetres, for example 330 x 508.").arg(line.trimmed()));
            return false;
        }
        o->media.push_back({number(1), number(2)});
    }
    o->gapAcrossPt = points(gapAcross_);
    o->gapAroundPt = points(gapAround_);
    o->sideMarginPt = points(side_);
    o->bleedPt = points(bleed_);
    if (!o->onRoll()) {
        o->endMarginPt = points(end_);
        o->gripperPt = points(gripper_);
    } else {
        o->heightFactor = height_->value() / 100;
    }
    if (marks_->isChecked()) {
        o->marks.registerMarks = registers_->isChecked();
        o->marks.inkNames = names_->isChecked();
        o->marks.patches = patches_->isChecked();
    }
    o->cropMarks.on = o->cutting == pdffix::GangCutting::Guillotine && cropMarks_->isChecked();
    o->cropMarks.lengthPt = points(cropLength_);
    o->cropMarks.offsetPt = points(cropOffset_);
    o->cropMarks.linePt = points(cropLine_);
    for (const Row& row : rows_) {
        pdffix::GangLabel label;
        label.source.path = row.path;
        label.source.pageIndex = row.pageIndex;
        const QRectF area = areaOf(row);
        const double rect[4] = {area.left(), area.top(), area.right(), area.bottom()};
        std::copy(rect, rect + 4, label.source.labelPt);
        label.source.expectedStat = row.stat;
        label.quantity = row.quantity;
        label.rotation = row.rotation;
        label.mayTurn = row.mayTurn;
        o->labels.push_back(std::move(label));
    }
    return true;
}

void GangLayoutDialog::updateAvailability() {
    const auto cutting = static_cast<pdffix::GangCutting>(cutting_->currentIndex());
    if (cutting != pdffix::GangCutting::Free) {
        const QSignalBlocker blocker(material_);
        material_->setCurrentIndex(cutting == pdffix::GangCutting::Lanes ? 0 : 1);
    }
    const bool roll = material_->currentIndex() == 0;
    const auto available = [](QWidget* field, bool on, const QString& reason) {
        field->setEnabled(on);
        field->setToolTip(on ? QString() : reason);
    };
    available(material_, cutting == pdffix::GangCutting::Free,
              cutting == pdffix::GangCutting::Lanes ? tr("Lanes are slit from a roll.") : tr("A guillotine cuts sheets."));
    available(end_, !roll, tr("A roll has no top and bottom edge."));
    available(gripper_, !roll, tr("A roll has no gripper edge."));
    available(height_, roll, tr("Only a plate around a cylinder is distorted."));
    available(cropMarks_, cutting == pdffix::GangCutting::Guillotine, tr("Crop marks are for the guillotine."));
}

void GangLayoutDialog::changed() {
    if (!create_) return;  // still being built
    updateAvailability();
    ++generation_;
    planCancel_.requestCancel();
    plan_.reset();
    create_->setEnabled(false);
    showResults();
    preview_->setPlan(std::nullopt, {}, 0);
    notes_->hide();
    failure_->hide();
    summary_->setText(tr("Planning the layout…"));
    planTimer_.start();
}

void GangLayoutDialog::startPlan() {
    if (planning_) return;  // planFinished starts again
    Planned job;
    job.generation = generation_;
    job.inksKey = inksKey_;
    job.inks = inks_;
    if (!readOptions(&job.options, &job.error)) {
        summary_->clear();
        failure_->setText(QString::fromStdString(job.error));
        failure_->show();
        return;
    }
    planCancel_ = {};
    planning_ = true;
    planWatcher_.setFuture(QtConcurrent::run([job, find = source_.findInks, technical = source_.isTechnical,
                                              token = planCancel_.token()]() mutable {
        auto& o = job.options;
        if (o.marks.any() && find && !o.labels.empty()) {
            std::string key = std::to_string(o.bleedPt);
            for (const auto& label : o.labels) {
                key += '\n' + label.source.path + '#' + std::to_string(label.source.pageIndex);
                for (const double v : label.source.labelPt) key += ' ' + std::to_string(v);
            }
            if (key != job.inksKey) {
                pdffix::LayoutInksReport report;
                if (!find(o, token, &report, &job.error)) return job;
                job.inks.clear();
                for (const auto& info : report.inks)
                    if (info.ink.kind != pdffix::kInkSpot || !technical || !technical(QString::fromStdString(info.ink.name)))
                        job.inks.push_back(info.ink);
                job.warnings = report.warnings;
                job.inksKey = key;
            }
            o.marks.inks = job.inks;
        }
        job.ok = pdffix::planGangLayout(o, token, &job.plan, &job.error);
        return job;
    }));
}

void GangLayoutDialog::planFinished() {
    planning_ = false;
    Planned job = planWatcher_.result();
    if (job.generation != generation_) {
        if (!planTimer_.isActive()) startPlan();
        return;
    }
    inksKey_ = job.inksKey;
    inks_ = job.inks;
    if (!job.ok) {
        summary_->clear();
        failure_->setText(QString::fromStdString(job.error));
        failure_->show();
        return;
    }
    plan_ = std::move(job.plan);
    planned_ = std::move(job.options);
    std::vector<GangLayoutPreview::Art> art;
    for (const Row& row : rows_) art.push_back({row.info.thumbnail, row.info.pagePt, areaOf(row)});
    preview_->setPlan(plan_, std::move(art), planned_.bleedPt);
    showResults();
    summary_->setText(summaryText());
    QStringList notes;
    for (const auto& note : plan_->notes) notes << QString::fromStdString(note);
    for (const auto& note : job.warnings) notes << QString::fromStdString(note);
    notes_->setText(notes.join(QLatin1Char('\n')));
    notes_->setVisible(!notes.isEmpty());
    create_->setEnabled(!writing_);
}

QString GangLayoutDialog::summaryText() const {
    if (!plan_) return {};
    const bool roll = planned_.onRoll();
    QString text = tr("Size %1 x %2 mm. Impressions: %3.").arg(inMm(plan_->pageWidthPt), inMm(plan_->pageHeightPt)).arg(plan_->impressions);
    const double impressions = static_cast<double>(plan_->impressions);
    if (roll) text += tr(" Web length: %1 m.").arg(impressions * plan_->pageHeightPt / kPtPerMm / 1000, 0, 'f', 1);
    else text += tr(" Sheets: %1.").arg(plan_->impressions);
    text += tr(" Used area: %1 %.").arg(plan_->usedPercent, 0, 'f', 1);
    for (size_t i = 0; i < plan_->results.size() && i < planned_.labels.size(); ++i) {
        const auto& result = plan_->results[i];
        const auto& label = planned_.labels[i];
        text += QLatin1Char('\n') + tr("%1. %2, page %3: %4 ordered, %5 on the layout, %6 made (%7 extra)")
                                        .arg(i + 1)
                                        .arg(QFileInfo(QString::fromStdString(label.source.path)).fileName())
                                        .arg(label.source.pageIndex + 1)
                                        .arg(label.quantity)
                                        .arg(result.copies)
                                        .arg(result.produced)
                                        .arg(result.overrun);
    }
    return text;
}

void GangLayoutDialog::create() {
    if (!plan_ || writing_) return;
    const QString output = chooser_();
    if (output.isEmpty() || !plan_) return;
    saveSettings();
    output_ = output;
    settings_->setEnabled(false);
    labels_->setEnabled(false);
    create_->setEnabled(false);
    failure_->hide();
    progress_->setValue(0);
    progress_->show();
    cancel_ = {};
    done_ = std::make_shared<std::atomic<double>>(0.0);
    progressTimer_.start(100);
    writing_ = true;
    writeWatcher_.setFuture(QtConcurrent::run([write = writer_, output, options = planned_, token = cancel_.token(), done = done_] {
        Written result;
        result.ok = write(output, options, token, [done](double part) { done->store(part); }, &result.error);
        return result;
    }));
}

void GangLayoutDialog::writeFinished() {
    writing_ = false;
    const Written result = writeWatcher_.result();
    progressTimer_.stop();
    progress_->hide();
    if (result.ok) {
        // The press needs the number of impressions, and the file does not hold it.
        auto* box = new QMessageBox(QMessageBox::Information, tr("The layout was written and checked"), summaryText(),
                                    QMessageBox::Close, this);
        box->setObjectName(QStringLiteral("glDone"));
        auto* copy = box->addButton(tr("Copy and close"), QMessageBox::AcceptRole);
        box->setDefaultButton(copy);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QMessageBox::finished, this, [this, box, copy] {
            if (box->clickedButton() == copy) QApplication::clipboard()->setText(summaryText());
            accept();
        });
        box->open();
        return;
    }
    settings_->setEnabled(true);
    labels_->setEnabled(true);
    create_->setEnabled(plan_.has_value());
    if (closing_) {
        QDialog::reject();
        return;
    }
    failure_->setText(QString::fromStdString(result.error));
    failure_->show();
    // The writing can take a minute, and a line of text at the bottom is easy to miss.
    auto* box = new QMessageBox(QMessageBox::Warning, tr("The PDF was not created"),
                                tr("No file was saved.") + QStringLiteral("\n\n") + failure_->text(), QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void GangLayoutDialog::reject() {
    closing_ = true;
    if (writing_) {
        cancel_.requestCancel();
        cancelButton_->setEnabled(false);
        return;  // writeFinished closes the window
    }
    // After a file was written, closing the window still opens it.
    if (!output_.isEmpty() && findChild<QMessageBox*>(QStringLiteral("glDone"))) QDialog::accept();
    else QDialog::reject();
}

QList<QPair<QString, QDoubleSpinBox*>> GangLayoutDialog::storedLengths() const {
    return {{QStringLiteral("gapAcross"), gapAcross_},   {QStringLiteral("gapAround"), gapAround_},
            {QStringLiteral("sideMargin"), side_},       {QStringLiteral("endMargin"), end_},
            {QStringLiteral("gripper"), gripper_},       {QStringLiteral("bleed"), bleed_},
            {QStringLiteral("cropLength"), cropLength_}, {QStringLiteral("cropOffset"), cropOffset_},
            {QStringLiteral("cropLine"), cropLine_}};
}

/** The labels, their quantities and the print height belong to one job and are not remembered. */
void GangLayoutDialog::loadSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("GangLabels"));
    for (const auto& [name, box] : storedLengths()) {
        bool ok = false;
        const double value = s.value(name).toDouble(&ok);
        if (ok && std::isfinite(value)) box->setValue(value);
    }
    cutting_->setCurrentIndex(std::clamp(s.value(QStringLiteral("cutting"), 0).toInt(), 0, 2));
    material_->setCurrentIndex(std::clamp(s.value(QStringLiteral("material"), 0).toInt(), 0, 1));
    media_->setPlainText(s.value(QStringLiteral("sizes"), media_->toPlainText()).toString());
    marks_->setChecked(s.value(QStringLiteral("marks"), false).toBool());
    registers_->setChecked(s.value(QStringLiteral("registers"), true).toBool());
    names_->setChecked(s.value(QStringLiteral("inkNames"), true).toBool());
    patches_->setChecked(s.value(QStringLiteral("patches"), true).toBool());
    cropMarks_->setChecked(s.value(QStringLiteral("cropMarks"), true).toBool());
}

void GangLayoutDialog::saveSettings() const {
    QSettings s;
    s.beginGroup(QStringLiteral("GangLabels"));
    for (const auto& [name, box] : storedLengths()) s.setValue(name, box->value());
    s.setValue(QStringLiteral("cutting"), cutting_->currentIndex());
    s.setValue(QStringLiteral("material"), material_->currentIndex());
    s.setValue(QStringLiteral("sizes"), media_->toPlainText());
    s.setValue(QStringLiteral("marks"), marks_->isChecked());
    s.setValue(QStringLiteral("registers"), registers_->isChecked());
    s.setValue(QStringLiteral("inkNames"), names_->isChecked());
    s.setValue(QStringLiteral("patches"), patches_->isChecked());
    s.setValue(QStringLiteral("cropMarks"), cropMarks_->isChecked());
}

}  // namespace librexpress::ui
