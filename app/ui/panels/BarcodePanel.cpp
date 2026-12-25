#include "ui/panels/BarcodePanel.h"

#include "ui/icons/IconProvider.h"
#include "ui/theme/ThemeManager.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace librexpress::ui {

namespace {

using pdffix::FoundBarcode;
using Level = pdffix::BarcodeFinding::Level;

QString text(const std::string& s) { return QString::fromStdString(s); }
QString number(double value, int decimals) { return QString::number(value, 'f', decimals); }

/** QR codes can hold line breaks and control characters. */
QString oneLine(const std::string& content) {
    QString out = text(content);
    for (QChar& c : out)
        if (!c.isPrint()) c = QChar(0xB7);
    return out;
}

QString counted(int errors, int warnings) {
    QStringList parts;
    if (errors) parts << (errors == 1 ? BarcodePanel::tr("1 error") : BarcodePanel::tr("%1 errors").arg(errors));
    if (warnings) parts << (warnings == 1 ? BarcodePanel::tr("1 warning") : BarcodePanel::tr("%1 warnings").arg(warnings));
    return parts.isEmpty() ? BarcodePanel::tr("No errors or warnings") : parts.join(QStringLiteral(", "));
}

QString quietZone(const FoundBarcode::Quiet& zone, double moduleMm) {
    const QString size = BarcodePanel::tr("%1 modules (%2 mm)").arg(number(zone.modules, 1), number(zone.modules * moduleMm, 2));
    if (zone.pageEnds) return BarcodePanel::tr("%1, the page ends here").arg(size);
    return zone.modules >= FoundBarcode::kMostQuiet ? BarcodePanel::tr("%1 or more").arg(size) : size;
}

QStringList measuredValues(const FoundBarcode& code) {
    using Panel = BarcodePanel;
    QStringList out;
    if (code.measured) {
        out << Panel::tr("Size: %1% (module %2 mm)").arg(number(code.moduleMm / 0.33 * 100, 1), number(code.moduleMm, 3));
        out << (code.reductionMm < -0.0005 ? Panel::tr("Bars too wide by: %1 mm") : Panel::tr("Bar width reduction: %1 mm"))
                   .arg(number(std::abs(code.reductionMm), 3));
        out << Panel::tr("Quiet zone, left: %1").arg(quietZone(code.left, code.moduleMm));
        out << Panel::tr("Quiet zone, right: %1").arg(quietZone(code.right, code.moduleMm));
        if (code.heightMm > 0) out << Panel::tr("Height: %1 mm").arg(number(code.heightMm, 1));
    } else if (!code.isEanOrUpc()) {
        out << Panel::tr("Size and quiet zones are measured for EAN and UPC only.");
    }
    out << Panel::tr("Contrast in red light: about %1% (estimate from the ink colours)").arg(number(code.contrast * 100, 0));
    QStringList inks;
    for (const auto& ink : code.inks) inks << text(ink);
    if (!inks.isEmpty()) out << (code.inverted ? Panel::tr("Inks around the code: %1") : Panel::tr("Inks: %1")).arg(inks.join(QStringLiteral(", ")));
    out << Panel::tr("Turned by: %1 degrees").arg(number(code.angle, 1));
    return out;
}

}  // namespace

BarcodePanel::BarcodePanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(t.spaceSm);

    const auto label = [this](const char* name) {
        auto* result = new QLabel(this);
        result->setObjectName(QString::fromLatin1(name));
        result->setTextFormat(Qt::PlainText);  // the content of a barcode comes from outside
        result->setWordWrap(true);
        return result;
    };
    const auto button = [this](const char* name, const QString& caption, const QString& tip) {
        auto* result = new QPushButton(caption, this);
        result->setObjectName(QString::fromLatin1(name));
        result->setToolTip(tip);
        return result;
    };
    auto* buttons = new QHBoxLayout;
    checkButton_ = button("barcodeCheck", tr("Check this &page"), tr("Find the barcodes of the page on screen and check them"));
    markButton_ = button("barcodeMark", tr("Mark an &area"), tr("Drag a frame around a barcode that was not found"));
    markButton_->setCheckable(true);
    buttons->addWidget(checkButton_);
    buttons->addWidget(markButton_);
    layout->addLayout(buttons);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    expected_ = new QLineEdit(this);
    expected_->setObjectName(QStringLiteral("barcodeExpected"));
    expected_->setPlaceholderText(tr("Not checked"));
    expected_->setToolTip(tr("The number that the barcodes on this page must have. QR Code and Data Matrix are not compared."));
    expected_->setClearButtonEnabled(true);
    form->addRow(tr("&Expected number:"), expected_);
    web_ = new QComboBox(this);
    web_->setObjectName(QStringLiteral("barcodeWeb"));
    web_->addItems({tr("From top to bottom"), tr("From left to right")});
    web_->setToolTip(tr("The direction in which the web runs through the press, seen on this page"));
    form->addRow(tr("&Web runs:"), web_);
    layout->addLayout(form);

    auto* running = new QHBoxLayout;
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("barcodeProgress"));
    progress_->setAccessibleName(tr("Barcode check progress"));
    progress_->setRange(0, 1000);
    cancelButton_ = button("barcodeCancel", tr("&Cancel"), tr("Stop the barcode check"));
    running->addWidget(progress_, 1);
    running->addWidget(cancelButton_);
    layout->addLayout(running);

    auto* result = new QHBoxLayout;
    summaryIcon_ = new QLabel(this);
    summary_ = label("barcodeSummary");
    result->addWidget(summaryIcon_, 0, Qt::AlignTop);
    result->addWidget(summary_, 1);
    layout->addLayout(result);

    const auto list = [this](const char* name, const QString& accessibleName) {
        auto* out = new QListWidget(this);
        out->setObjectName(QString::fromLatin1(name));
        out->setAccessibleName(accessibleName);
        out->setWordWrap(true);
        out->setTextElideMode(Qt::ElideNone);
        out->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        out->setResizeMode(QListView::Adjust);
        return out;
    };
    codes_ = list("barcodeList", tr("Barcodes on the page"));
    layout->addWidget(codes_, 2);
    detailsCaption_ = label("barcodeDetailsCaption");
    layout->addWidget(detailsCaption_);
    details_ = list("barcodeDetails", tr("Errors, warnings and measured values"));
    layout->addWidget(details_, 3);
    layout->addStretch();

    auto* limits = label("barcodeLimits");
    limits->setText(tr("This checks the artwork. It does not replace a scan of the printed label."));
    layout->addWidget(limits);

    connect(checkButton_, &QPushButton::clicked, this, &BarcodePanel::checkRequested);
    connect(cancelButton_, &QPushButton::clicked, this, &BarcodePanel::cancelRequested);
    connect(markButton_, &QPushButton::toggled, this, &BarcodePanel::markAreaRequested);
    connect(expected_, &QLineEdit::textChanged, this, [this] { refill(currentCode()); });
    connect(web_, &QComboBox::currentIndexChanged, this, [this](int index) {
        refill(currentCode());
        emit webDirectionChanged(index == 0);
    });
    connect(codes_, &QListWidget::currentRowChanged, this, [this](int row) {
        showDetails();
        emit currentCodeChanged(row, true);
    });
    connect(codes_, &QListWidget::itemClicked, this, [this] { emit currentCodeChanged(currentCode(), true); });
    clearReport();
    setRunning(false);
}

pdffix::BarcodeRules BarcodePanel::rules() const {
    pdffix::BarcodeRules rules;
    rules.expected = expected_->text().trimmed().toStdString();
    rules.webRunsDown = web_->currentIndex() == 0;
    return rules;
}

void BarcodePanel::setWebRunsDown(bool down) {
    const QSignalBlocker block(web_);
    web_->setCurrentIndex(down ? 0 : 1);
    refill(currentCode());
}

void BarcodePanel::clearExpected() { expected_->clear(); }
int BarcodePanel::currentCode() const { return codes_->currentRow(); }
QString BarcodePanel::summary() const { return summary_->text(); }

void BarcodePanel::setSummary(const QString& text, const char* icon) {
    summary_->setText(text);
    summaryIcon_->setVisible(icon != nullptr);
    if (icon) summaryIcon_->setPixmap(IconProvider::instance().icon(QString::fromLatin1(icon)).pixmap(16, 16));
}

void BarcodePanel::clearReport(const QString& message, bool isError) {
    report_ = {};
    haveReport_ = false;
    setSummary(message.isEmpty() ? tr("Find the barcodes of a page and see what could stop a scanner. The PDF is not changed.") : message,
               isError ? "circle-x" : nullptr);
    refill(-1);
}

void BarcodePanel::setReport(pdffix::BarcodeReport report, const QString& searched, bool markedArea) {
    report_ = std::move(report);
    haveReport_ = true;
    QStringList lines;
    const int count = static_cast<int>(report_.codes.size());
    const char* icon = nullptr;
    if (report_.cancelled) lines << tr("The check was cancelled. The list is not complete.");
    if (count == 0 && !report_.cancelled) {
        // Never a success: codes with the worst faults are the ones that are not found.
        icon = markedArea ? "circle-x" : "triangle-alert";
        lines << (markedArea ? tr("Error: no barcode could be read in this area. A scanner would probably fail too.")
                             : tr("No barcode was found on %1. If there is one, mark its area and check again.").arg(searched));
    } else if (count > 0) {
        const QString sentence = markedArea ? (count == 1 ? tr("%1 barcode was found in the marked area of %2.") : tr("%1 barcodes were found in the marked area of %2."))
                                            : (count == 1 ? tr("%1 barcode was found on %2. Count them on the label.") : tr("%1 barcodes were found on %2. Count them on the label."));
        lines << sentence.arg(QString::number(count), searched);
    }
    if (report_.pageDamaged) lines << tr("Part of the page could not be drawn, so barcodes may be missing.");
    if (!report_.whiteInk.empty())
        lines << tr("The page has the ink %1. The contrast on clear or metallic material is not known.").arg(text(report_.whiteInk));
    if ((report_.cancelled || report_.pageDamaged) && !icon) icon = "triangle-alert";
    setSummary(lines.join(QLatin1Char('\n')), icon);
    refill(count > 0 ? 0 : -1);
    emit currentCodeChanged(currentCode(), false);
}

void BarcodePanel::refill(int current) {
    {
        const QSignalBlocker block(codes_);
        codes_->clear();
        for (const auto& code : report_.codes) {
            int errors = 0, warnings = 0;
            for (const auto& finding : judgeBarcode(code, rules())) {
                errors += finding.level == Level::Error;
                warnings += finding.level == Level::Warning;
            }
            const QString content = oneLine(code.text);
            auto* item = new QListWidgetItem(QStringLiteral("%1  %2\n%3").arg(text(barcodeKindName(code.kind)),
                                                                             content.size() > 60 ? content.left(59) + QChar(0x2026) : content,
                                                                             counted(errors, warnings)), codes_);
            item->setToolTip(content);
            if (errors || warnings)
                item->setIcon(IconProvider::instance().icon(errors ? QStringLiteral("circle-x") : QStringLiteral("triangle-alert")));
        }
        codes_->setCurrentRow(std::min(current, codes_->count() - 1));
    }
    codes_->setVisible(codes_->count() > 0);
    showDetails();
}

void BarcodePanel::showDetails() {
    details_->clear();
    const int row = currentCode();
    const bool any = row >= 0 && row < static_cast<int>(report_.codes.size());
    details_->setVisible(any);
    detailsCaption_->setVisible(any);
    if (!any) return;
    const auto& code = report_.codes[static_cast<size_t>(row)];
    detailsCaption_->setText(tr("%1  %2").arg(text(barcodeKindName(code.kind)), oneLine(code.text)));
    for (const auto& finding : judgeBarcode(code, rules())) {
        const bool error = finding.level == Level::Error, note = finding.level == Level::Note;
        auto* item = new QListWidgetItem((error ? tr("Error: %1") : note ? tr("Note: %1") : tr("Warning: %1")).arg(text(finding.text)), details_);
        if (!note) item->setIcon(IconProvider::instance().icon(error ? QStringLiteral("circle-x") : QStringLiteral("triangle-alert")));
    }
    for (const auto& line : measuredValues(code)) new QListWidgetItem(line, details_);
}

void BarcodePanel::setRunning(bool running) {
    checkButton_->setEnabled(!running);
    markButton_->setEnabled(!running);
    progress_->setVisible(running);
    progress_->setRange(0, 0);  // busy, until the first part is done
    cancelButton_->setVisible(running);
    cancelButton_->setEnabled(running);
}

void BarcodePanel::setProgress(double done) {
    if (done <= 0) return;
    progress_->setRange(0, 1000);
    progress_->setValue(static_cast<int>(done * 1000));
}

void BarcodePanel::setMarking(bool marking) {
    const QSignalBlocker block(markButton_);
    markButton_->setChecked(marking);
}

}  // namespace librexpress::ui
