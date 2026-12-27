#include "ImpositionDialog.h"

#include "StepRepeat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace librexpress::ui {
namespace {

constexpr double kPtPerMm = 72.0 / 25.4;
using Options = pdffix::ImpositionOptions;

struct SheetSize {
    const char* name;
    double width, height;
};
constexpr SheetSize kSheetSizes[] = {{"SRA3", 320, 450}, {"A3", 297, 420}, {"SRA2", 450, 640}, {"A2", 420, 594},
                                     {"B2", 500, 707},   {"A1", 594, 841}, {"B1", 707, 1000}};

QRectF rectOf(const double r[4]) { return QRectF(QPointF(r[0], r[1]), QPointF(r[2], r[3])); }
QString inMm(double points) { return QString::number(points / kPtPerMm, 'f', 1); }

}  // namespace

// ---- preview ----------------------------------------------------------------------------------------------

ImpositionPreview::ImpositionPreview(const std::vector<pdffix::ImpositionPage>* document, QWidget* parent)
    : QWidget(parent), document_(document) {
    setAccessibleName(tr("Preview of the sheet"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ImpositionPreview::setPlan(const std::optional<pdffix::ImpositionPlan>& plan, const Options& options) {
    plan_ = plan;
    options_ = options;
    update();
}

void ImpositionPreview::setSheet(int sheet) {
    sheet_ = sheet;
    update();
}

void ImpositionPreview::setThumbnail(int page, const QImage& image) {
    thumbnails_[page] = image;
    update();
}

void ImpositionPreview::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF room = QRectF(rect()).adjusted(8, 8, -8, -8);
    if (!plan_ || room.isEmpty() || !(options_.sheetWidthPt > 0) || !(options_.sheetHeightPt > 0)) return;
    const double scale = std::min(room.width() / options_.sheetWidthPt, room.height() / options_.sheetHeightPt);
    const QSizeF size(options_.sheetWidthPt * scale, options_.sheetHeightPt * scale);
    painter.translate(room.center() - QPointF(size.width() / 2, size.height() / 2));
    painter.scale(scale, scale);
    const auto line = [](const QColor& colour, double width = 1) {
        QPen pen(colour, width);
        pen.setCosmetic(true);
        return pen;
    };
    const QRectF sheet(0, 0, options_.sheetWidthPt, options_.sheetHeightPt);
    painter.fillRect(sheet, Qt::white);
    if (options_.gripperPt > 0) {
        painter.setPen(line(QColor(150, 150, 150)));
        const double inner = sheet.height() - options_.gripperPt;
        painter.fillRect(QRectF(0, inner, sheet.width(), options_.gripperPt), QColor(225, 225, 225));
        painter.drawLine(QPointF(0, inner), QPointF(sheet.width(), inner));
        if (options_.sides == Options::Sides::Tumble || options_.sides == Options::Sides::WorkAndTumble) {  // the back is gripped here
            painter.fillRect(QRectF(0, 0, sheet.width(), options_.gripperPt), QColor(225, 225, 225));
            painter.drawLine(QPointF(0, options_.gripperPt), QPointF(sheet.width(), options_.gripperPt));
        }
    }
    for (const auto& placed : plan_->placements) {
        if (placed.sheet != sheet_) continue;
        const QRectF cell = rectOf(placed.cellPt), trim = rectOf(placed.trimPt);
        const auto& page = (*document_)[static_cast<size_t>(placed.page)];
        const QRectF own = rectOf(page.trimPt);
        const auto image = thumbnails_.constFind(placed.page);
        painter.save();
        painter.setClipRect(rectOf(placed.clipPt));
        painter.translate(trim.center());
        painter.rotate(placed.rotation);
        painter.scale(placed.scale, placed.scale);
        painter.translate(-own.center());
        if (image != thumbnails_.constEnd() && !image->isNull()) painter.drawImage(QRectF(0, 0, page.widthPt, page.heightPt), *image);
        else painter.fillRect(own, QColor(240, 244, 250));
        painter.restore();

        painter.setBrush(Qt::NoBrush);
        painter.setPen(line(QColor(170, 170, 170)));
        painter.drawRect(cell);
        painter.setPen(line(QColor(0, 110, 220), 1.5));
        painter.drawRect(trim);

        // The page number, standing like the page.
        painter.save();
        painter.translate(trim.center());
        painter.rotate(placed.rotation);
        QFont font = painter.font();
        const double height = std::clamp(std::min(trim.width(), trim.height()) * .28, 11 / scale, 90 / scale);
        font.setPixelSize(100);
        painter.setFont(font);
        painter.scale(height / 100, height / 100);
        const QString number = QString::number(placed.page + 1);
        QRectF box = painter.fontMetrics().boundingRect(number);
        box.moveCenter(QPointF(0, 0));
        box.adjust(-25, -8, 25, 8);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 215));
        painter.drawRoundedRect(box, 15, 15);
        painter.setPen(QColor(0, 80, 170));
        painter.drawText(box, Qt::AlignCenter, number);
        painter.restore();
    }
    QPen fold = line(QColor(200, 0, 90), 1.5);
    fold.setStyle(Qt::DashLine);
    painter.setPen(fold);
    for (const double x : plan_->foldsPt) painter.drawLine(QPointF(x, 0), QPointF(x, sheet.height()));
    painter.setPen(line(Qt::black));
    for (const auto& mark : plan_->marks) {
        const auto& xy = mark.path.xy;
        painter.drawLine(QPointF(xy[0], xy[1]), QPointF(xy[2], xy[3]));
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(line(palette().mid().color()));
    painter.drawRect(sheet);
}

// ---- dialog -----------------------------------------------------------------------------------------------

QDoubleSpinBox* ImpositionDialog::length(QFormLayout* form, const QString& label, const char* name, double value, double largest,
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
    connect(box, &QDoubleSpinBox::valueChanged, this, &ImpositionDialog::replan);
    return box;
}

ImpositionDialog::ImpositionDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent)
    : QDialog(parent), source_(std::move(source)), writer_(std::move(writer)), chooser_(std::move(chooser)) {
    setWindowTitle(tr("Imposition"));
    resize(1080, 760);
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
    const auto choice = [&](QFormLayout* form, const QString& label, const char* name, const QStringList& texts) {
        auto* box = new QComboBox(settings_);
        box->setObjectName(QString::fromLatin1(name));
        box->setAccessibleName(QString(label).remove(QLatin1Char('&')).remove(QLatin1Char(':')));
        box->addItems(texts);
        form->addRow(label, box);
        return box;
    };
    const auto number = [&](QFormLayout* form, const QString& label, const char* name, int value) {
        auto* box = new QSpinBox(settings_);
        box->setObjectName(QString::fromLatin1(name));
        box->setAccessibleName(QString(label).remove(QLatin1Char('&')).remove(QLatin1Char(':')));
        box->setRange(1, 100);
        box->setValue(value);
        form->addRow(label, box);
        connect(box, &QSpinBox::valueChanged, this, &ImpositionDialog::replan);
        return box;
    };

    auto* pages = group(tr("Pages"));
    pages_ = new QLineEdit(settings_);
    pages_->setObjectName(QStringLiteral("imPages"));
    pages_->setAccessibleName(tr("Pages"));
    pages_->setPlaceholderText(tr("All pages, or for example 1,3-5"));
    pages_->setToolTip(tr("The pages are placed in this order. A page can be there more than once."));
    pages->addRow(tr("&Pages:"), pages_);
    connect(pages_, &QLineEdit::textChanged, this, &ImpositionDialog::replan);
    order_ = choice(pages, tr("Or&der:"), "imOrder", {tr("Row by row"), tr("Booklet, folded and stapled")});
    order_->setToolTip(tr("In a booklet the folded sheets are put into each other and stapled at the fold."));
    sides_ = choice(pages, tr("Prin&t:"), "imSides",
                    {tr("One side"), tr("Both sides, turned left to right"), tr("Both sides, turned top to bottom"),
                     tr("Work-and-turn"), tr("Work-and-tumble")});
    sides_->setItemData(3, tr("The left half holds the fronts and the right half the backs. The same sheet prints on both sides."), Qt::ToolTipRole);
    sides_->setItemData(4, tr("The upper half holds the fronts and the lower half the backs. The same sheet prints on both sides."), Qt::ToolTipRole);
    connect(order_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index == 1 && sides_->currentIndex() == 0) {  // a booklet needs both sides
            const QSignalBlocker blocker(sides_);
            sides_->setCurrentIndex(1);
        }
        replan();
    });
    connect(sides_, &QComboBox::currentIndexChanged, this, &ImpositionDialog::replan);
    scaling_ = choice(pages, tr("Si&ze:"), "imScaling", {tr("Keep the size"), tr("Make larger pages smaller"), tr("Fit every page to its cell")});
    rotation_ = choice(pages, tr("&Rotation:"), "imRotation", {tr("None"), tr("90° clockwise"), tr("180°"), tr("270° clockwise")});
    alternate_ = choice(pages, tr("&Upside down:"), "imAlternate", {tr("No pages"), tr("Every second row"), tr("Every second column")});
    for (auto* box : {scaling_, rotation_, alternate_}) connect(box, &QComboBox::currentIndexChanged, this, &ImpositionDialog::replan);

    auto* sheet = group(tr("Sheet"));
    QStringList names;
    for (const auto& size : kSheetSizes) {
        names << QStringLiteral("%1 (%2 x %3)").arg(QLatin1String(size.name)).arg(size.width).arg(size.height)
              << tr("%1 landscape (%2 x %3)").arg(QLatin1String(size.name)).arg(size.height).arg(size.width);
    }
    names << tr("Other size");
    preset_ = choice(sheet, tr("&Sheet:"), "imPreset", names);
    sheetWidth_ = length(sheet, tr("&Width:"), "imSheetWidth", kSheetSizes[0].height, longest);
    sheetHeight_ = length(sheet, tr("&Height:"), "imSheetHeight", kSheetSizes[0].width, longest);
    margin_ = length(sheet, tr("&Margin:"), "imMargin", 0, 500);
    margin_->setToolTip(tr("Kept free on all four sides, except for bleed and crop marks"));
    gripper_ = length(sheet, tr("&Gripper (bottom edge):"), "imGripper", 0, 500);
    gripper_->setToolTip(tr("Nothing prints here. Ask your printer for the size."));
    connect(preset_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0 || index / 2 >= static_cast<int>(std::size(kSheetSizes))) return;
        const auto& size = kSheetSizes[index / 2];
        {
            const QSignalBlocker one(sheetWidth_), two(sheetHeight_);
            sheetWidth_->setValue(index % 2 ? size.height : size.width);
            sheetHeight_->setValue(index % 2 ? size.width : size.height);
        }
        replan();
    });

    auto* grid = group(tr("Pages on a sheet"));
    columns_ = number(grid, tr("&Columns:"), "imColumns", 2);
    rows_ = number(grid, tr("R&ows:"), "imRows", 1);
    gutterAcross_ = length(grid, tr("Gutter &between columns:"), "imGutterAcross", 0, 500);
    gutterDown_ = length(grid, tr("Gutter between ro&ws:"), "imGutterDown", 0, 500);
    bleed_ = length(grid, tr("B&leed:"), "imBleed", 3, 50, .5);
    bleed_->setToolTip(tr("How much of the artwork outside the page's cut size prints. Imposition does not create bleed."));
    ownCell_ = new QCheckBox(tr("Set the size of the &cells"), settings_);
    ownCell_->setObjectName(QStringLiteral("imOwnCell"));
    ownCell_->setToolTip(tr("Otherwise a cell is as wide and high as the largest page."));
    grid->addRow(ownCell_);
    cellWidth_ = length(grid, tr("Cell width:"), "imCellWidth", 210, longest);
    cellHeight_ = length(grid, tr("Cell height:"), "imCellHeight", 297, longest);
    connect(ownCell_, &QCheckBox::toggled, this, &ImpositionDialog::replan);

    marks_ = new QGroupBox(tr("Crop mar&ks"), settings_);
    marks_->setObjectName(QStringLiteral("imMarks"));
    marks_->setCheckable(true);
    left->addWidget(marks_);
    auto* marks = new QFormLayout(marks_);
    markLength_ = length(marks, tr("Length:"), "imMarkLength", 5, 50);
    markOffset_ = length(marks, tr("Distance from the page:"), "imMarkOffset", 3, 50, .5);
    markLine_ = length(marks, tr("Line width:"), "imMarkLine", .1, 1, .05);
    connect(marks_, &QGroupBox::toggled, this, &ImpositionDialog::replan);
    left->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(settings_);
    scroll->setMinimumWidth(settings_->sizeHint().width() + 30);
    root->addWidget(scroll);

    auto* right = new QVBoxLayout();
    preview_ = new ImpositionPreview(&source_.pages, this);
    preview_->setObjectName(QStringLiteral("imPreview"));
    right->addWidget(preview_, 1);
    auto* turning = new QHBoxLayout();
    previous_ = new QPushButton(tr("Previous"), this);
    previous_->setObjectName(QStringLiteral("imPrevious"));
    next_ = new QPushButton(tr("Next"), this);
    next_->setObjectName(QStringLiteral("imNext"));
    sheetLabel_ = new QLabel(this);
    sheetLabel_->setObjectName(QStringLiteral("imSheetLabel"));
    sheetLabel_->setAlignment(Qt::AlignCenter);
    for (auto* button : {previous_, next_}) button->setAutoDefault(false);
    turning->addWidget(previous_);
    turning->addWidget(sheetLabel_, 1);
    turning->addWidget(next_);
    right->addLayout(turning);
    connect(previous_, &QPushButton::clicked, this, [this] { showSheet(sheet_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { showSheet(sheet_ + 1); });
    const auto label = [&](const char* name) {
        auto* text = new QLabel(this);
        text->setObjectName(QString::fromLatin1(name));
        text->setWordWrap(true);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        right->addWidget(text);
        return text;
    };
    summary_ = label("imSummary");
    printing_ = label("imPrinting");
    notes_ = label("imNotes");
    failure_ = label("imFailure");
    progress_ = new QProgressBar(this);
    progress_->setRange(0, 100);
    progress_->hide();
    right->addWidget(progress_);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    cancelButton_ = new QPushButton(tr("Cancel"), this);
    cancelButton_->setAutoDefault(false);
    create_ = new QPushButton(tr("Create PDF…"), this);
    create_->setObjectName(QStringLiteral("imCreate"));
    create_->setDefault(true);
    buttons->addWidget(cancelButton_);
    buttons->addWidget(create_);
    right->addLayout(buttons);
    root->addLayout(right, 1);

    connect(create_, &QPushButton::clicked, this, &ImpositionDialog::create);
    connect(cancelButton_, &QPushButton::clicked, this, &ImpositionDialog::reject);
    connect(&writeWatcher_, &QFutureWatcher<Written>::finished, this, &ImpositionDialog::writeFinished);
    connect(&thumbnailWatcher_, &QFutureWatcher<QImage>::finished, this, [this] {
        drawing_ = false;
        preview_->setThumbnail(thumbnailPage_, thumbnailWatcher_.result());
        nextThumbnail();
    });
    connect(&progressTimer_, &QTimer::timeout, this, [this] {
        if (done_) progress_->setValue(static_cast<int>(done_->load() * 100));
    });
    loadSettings();
    replan();
}

ImpositionDialog::~ImpositionDialog() {
    cancel_.requestCancel();
    writeWatcher_.disconnect(this);
    thumbnailWatcher_.disconnect(this);
    writeWatcher_.waitForFinished();
    thumbnailWatcher_.waitForFinished();
}

bool ImpositionDialog::readOptions(Options* o, std::string* error) const {
    const auto points = [](const QDoubleSpinBox* box) { return box->value() * kPtPerMm; };
    o->sheetWidthPt = points(sheetWidth_);
    o->sheetHeightPt = points(sheetHeight_);
    o->columns = columns_->value();
    o->rows = rows_->value();
    if (ownCell_->isChecked()) {
        o->cellWidthPt = points(cellWidth_);
        o->cellHeightPt = points(cellHeight_);
        if (!(o->cellWidthPt > 0) || !(o->cellHeightPt > 0)) {
            *error = tr("Type both the width and the height of the cell.").toStdString();
            return false;
        }
    }
    o->gutterAcrossPt = points(gutterAcross_);
    o->gutterDownPt = points(gutterDown_);
    o->marginPt = points(margin_);
    o->gripperPt = points(gripper_);
    o->bleedPt = points(bleed_);
    o->order = static_cast<Options::Order>(order_->currentIndex());
    o->sides = static_cast<Options::Sides>(sides_->currentIndex());
    o->rotation = o->order == Options::Order::Booklet ? 0 : rotation_->currentIndex() * 90;
    o->alternate = static_cast<Options::Alternate>(alternate_->currentIndex());
    o->scaling = static_cast<Options::Scaling>(scaling_->currentIndex());
    o->cropMarks.on = marks_->isChecked();
    o->cropMarks.lengthPt = points(markLength_);
    o->cropMarks.offsetPt = points(markOffset_);
    o->cropMarks.linePt = points(markLine_);
    return pdffix::parsePageList(pages_->text().toStdString(), static_cast<int>(source_.pages.size()), &o->pages, error);
}

void ImpositionDialog::replan() {
    if (!create_) return;  // still being built
    rotation_->setEnabled(order_->currentIndex() == 0);
    cellWidth_->setEnabled(ownCell_->isChecked());
    cellHeight_->setEnabled(ownCell_->isChecked());
    {
        int preset = preset_->count() - 1;
        for (int i = 0; i < preset; ++i) {
            const auto& size = kSheetSizes[i / 2];
            if (std::abs((i % 2 ? size.height : size.width) - sheetWidth_->value()) < .005 &&
                std::abs((i % 2 ? size.width : size.height) - sheetHeight_->value()) < .005)
                preset = i;
        }
        const QSignalBlocker blocker(preset_);
        preset_->setCurrentIndex(preset);
    }
    Options options;
    pdffix::ImpositionPlan plan;
    std::string error;
    const bool ok = readOptions(&options, &error) && pdffix::planImposition(options, source_.pages, &plan, &error);
    plan_.reset();
    if (ok) plan_ = std::move(plan);
    preview_->setPlan(plan_, options);
    failure_->setText(QString::fromStdString(error));
    failure_->setVisible(!ok);
    create_->setEnabled(ok);
    QStringList notes;
    if (ok)
        for (const auto& note : plan_->notes) notes << QString::fromStdString(note);
    notes_->setText(notes.join(QLatin1Char('\n')));
    notes_->setVisible(!notes.isEmpty());
    summary_->setVisible(ok);
    if (ok) {
        const bool turned = options.rotation % 180 != 0;
        const double width = turned ? plan_->cellHeightPt : plan_->cellWidthPt, height = turned ? plan_->cellWidthPt : plan_->cellHeightPt;
        summary_->setText(tr("Pages: %1. Sheets: %2. Cell: %3 x %4 mm.")
                              .arg(plan_->placements.size()).arg(pdffix::hasBackPages(options.sides) ? plan_->sheets / 2 : plan_->sheets).arg(inMm(width), inMm(height)));
    }
    printing_->setText(ok ? printingHint(options) : QString());
    printing_->setVisible(!printing_->text().isEmpty());
    showSheet(sheet_);
}

QString ImpositionDialog::printingHint(const Options& options) const {
    const bool high = options.sheetHeightPt >= options.sheetWidthPt;
    const QString longEdge = tr("Print on both sides and flip on the long edge."), shortEdge = tr("Print on both sides and flip on the short edge.");
    switch (options.sides) {
        case Options::Sides::One: return {};
        case Options::Sides::Turn: return high ? longEdge : shortEdge;
        case Options::Sides::Tumble: return high ? shortEdge : longEdge;
        case Options::Sides::WorkAndTurn:
            return tr("Print each sheet, turn the paper from left to right, and print the same sheet on the back. "
                      "Cut it down the middle: each half has the same pages.");
        case Options::Sides::WorkAndTumble:
            return tr("Print each sheet, turn the paper from top to bottom, and print the same sheet on the back. "
                      "Cut it across the middle: each half has the same pages.");
    }
    return {};
}

void ImpositionDialog::showSheet(int sheet) {
    const int count = plan_ ? plan_->sheets : 0;
    sheet_ = std::clamp(sheet, 0, std::max(0, count - 1));
    previous_->setEnabled(sheet_ > 0);
    next_->setEnabled(sheet_ + 1 < count);
    if (!count) sheetLabel_->clear();
    else if (!pdffix::hasBackPages(static_cast<Options::Sides>(sides_->currentIndex()))) sheetLabel_->setText(tr("Sheet %1 of %2").arg(sheet_ + 1).arg(count));
    else sheetLabel_->setText((sheet_ % 2 ? tr("Sheet %1 of %2, back") : tr("Sheet %1 of %2, front")).arg(sheet_ / 2 + 1).arg(count / 2));
    preview_->setSheet(sheet_);
    nextThumbnail();
}

/** Draws the pages of the sheet that is shown, one after the other. */
void ImpositionDialog::nextThumbnail() {
    if (!source_.thumbnail || !plan_ || closing_ || drawing_ || writing_) return;
    for (const auto& placed : plan_->placements) {
        if (placed.sheet != sheet_ || thumbnailDone_.contains(placed.page)) continue;
        thumbnailPage_ = placed.page;
        thumbnailDone_[placed.page] = true;
        drawing_ = true;
        thumbnailWatcher_.setFuture(QtConcurrent::run([draw = source_.thumbnail, page = placed.page] { return draw(page); }));
        return;
    }
}

void ImpositionDialog::create() {
    if (!plan_ || writing_) return;
    Options options;
    std::string error;
    if (!readOptions(&options, &error)) return;
    const QString output = chooser_(options);
    if (output.isEmpty()) return;
    saveSettings();
    output_ = output;
    settings_->setEnabled(false);
    create_->setEnabled(false);
    failure_->hide();
    progress_->setValue(0);
    progress_->show();
    cancel_ = {};
    done_ = std::make_shared<std::atomic<double>>(0.0);
    progressTimer_.start(100);
    writing_ = true;
    writeWatcher_.setFuture(QtConcurrent::run([write = writer_, output, options, token = cancel_.token(), done = done_] {
        Written result;
        result.ok = write(output, options, token, [done](double part) { done->store(part); }, &result.error);
        return result;
    }));
}

void ImpositionDialog::writeFinished() {
    writing_ = false;
    const Written result = writeWatcher_.result();
    progressTimer_.stop();
    progress_->hide();
    settings_->setEnabled(true);
    create_->setEnabled(plan_.has_value());
    if (result.ok) {
        accept();
    } else if (closing_) {
        QDialog::reject();
    } else {
        failure_->setText(QString::fromStdString(result.error));
        failure_->show();
        // The writing can take a minute, and a line of text at the bottom is easy to miss.
        auto* box = new QMessageBox(QMessageBox::Warning, tr("The PDF was not created"),
                                    tr("No file was saved.") + QStringLiteral("\n\n") + failure_->text(), QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        nextThumbnail();
    }
}

void ImpositionDialog::reject() {
    closing_ = true;
    if (writing_) {
        cancel_.requestCancel();
        cancelButton_->setEnabled(false);
        return;  // writeFinished closes the window
    }
    QDialog::reject();
}

QList<QPair<QString, QDoubleSpinBox*>> ImpositionDialog::storedLengths() const {
    return {{QStringLiteral("sheetWidth"), sheetWidth_},     {QStringLiteral("sheetHeight"), sheetHeight_},
            {QStringLiteral("margin"), margin_},             {QStringLiteral("gripper"), gripper_},
            {QStringLiteral("gutterAcross"), gutterAcross_}, {QStringLiteral("gutterDown"), gutterDown_},
            {QStringLiteral("bleed"), bleed_},               {QStringLiteral("markLength"), markLength_},
            {QStringLiteral("markOffset"), markOffset_},     {QStringLiteral("markLine"), markLine_}};
}

/** The pages, their order, the sides, the cell size, scaling and rotation belong to one job and are not remembered. */
void ImpositionDialog::loadSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("Imposition"));
    for (const auto& [name, box] : storedLengths()) {
        bool ok = false;
        const double value = s.value(name).toDouble(&ok);
        if (ok && std::isfinite(value)) box->setValue(value);
    }
    columns_->setValue(s.value(QStringLiteral("columns"), columns_->value()).toInt());
    rows_->setValue(s.value(QStringLiteral("rows"), rows_->value()).toInt());
    marks_->setChecked(s.value(QStringLiteral("cropMarks"), true).toBool());
}

void ImpositionDialog::saveSettings() const {
    QSettings s;
    s.beginGroup(QStringLiteral("Imposition"));
    for (const auto& [name, box] : storedLengths()) s.setValue(name, box->value());
    s.setValue(QStringLiteral("columns"), columns_->value());
    s.setValue(QStringLiteral("rows"), rows_->value());
    s.setValue(QStringLiteral("cropMarks"), marks_->isChecked());
}

}  // namespace librexpress::ui
