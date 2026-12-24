#include "ui/dialogs/ExportForPrintDialog.h"
#include "ui/dialogs/ExportQaPresets.h"

#include <algorithm>
#include <limits>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSaveFile>
#include <QSpinBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStringList>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include "export/ExportGeometry.h"
#include "export/ExportInk.h"
#include "export/ExportPlanner.h"
#include "export/TiffWriter.h"
#include "ui/widgets/CollapsibleSection.h"
#include "ui/widgets/SectionHeader.h"

using namespace pdffix::pexport;

namespace librexpress::ui {
namespace {

template <typename T>
void addEnum(QComboBox* combo, const QString& text, T value) {
    combo->addItem(text, static_cast<int>(value));
}

template <typename T>
T enumValue(const QComboBox* combo) {
    return static_cast<T>(combo->currentData().toInt());
}

QWidget* labeledRow(const QString& label, QWidget* control) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* caption = new QLabel(label, row);
    caption->setMinimumWidth(130);
    layout->addWidget(caption);
    layout->addWidget(control, 1);
    return row;
}

QString humanBytes(std::uint64_t value) {
    const double mib = static_cast<double>(value) / (1024.0 * 1024.0);
    if (mib < 1024.0) return QStringLiteral("%1 MiB").arg(mib, 0, 'f', 1);
    return QStringLiteral("%1 GiB").arg(mib / 1024.0, 0, 'f', 2);
}

QString presenceSummary(const InkInventoryEntry& entry) {
    bool absent = false, unknown = false, previewZero = false, previewNonzero = false;
    for (InkPresence p : entry.presence) {
        absent |= p == InkPresence::Absent;
        unknown |= p == InkPresence::Unavailable;
        previewZero |= p == InkPresence::PresentZeroCoverage;
        previewNonzero |= p == InkPresence::Present;
    }
    QStringList states;
    if (previewNonzero) states << QObject::tr("Preliminary preview has coverage");
    if (previewZero) states << QObject::tr("Declared; preview measured 0 (not authoritative)");
    if (absent) states << QObject::tr("Absent on some selected pages");
    if (unknown) states << QObject::tr("Unknown on some selected pages");
    if (states.isEmpty()) states << QObject::tr("Declared; not measured");
    return states.join(QStringLiteral("; "));
}

}  // namespace

ExportForPrintDialog::ExportForPrintDialog(const Sources& sources,
                                           const pdffix::GenerationCounter* generations,
                                           QWidget* parent)
    : QDialog(parent), sources_(sources) {
    setObjectName(QStringLiteral("exportForPrintDialog"));
    setWindowTitle(tr("Export for Print"));
    setAccessibleName(tr("Export for Print dialog"));
    setMinimumSize(880, 640);
    resize(1000, 740);
    controller_ = new ExportController(generations, this);
    connect(controller_, &ExportController::inspectionFinished,
            this, &ExportForPrintDialog::onInspectionFinished);
    connect(controller_, &ExportController::progressUpdated, this, &ExportForPrintDialog::onProgress);
    connect(controller_, &ExportController::exportFinished, this, &ExportForPrintDialog::onExportFinished);
    auto* sourceFreshnessTimer = new QTimer(this);
    sourceFreshnessTimer->setInterval(250);
    connect(sourceFreshnessTimer, &QTimer::timeout, this, [this]() {
        if (controller_->inspection() && !controller_->inspectionCurrent()) updatePlan();
    });
    sourceFreshnessTimer->start();

    auto* root = new QVBoxLayout(this);
    pages_ = new QStackedWidget(this);
    root->addWidget(pages_, 1);

    settingsPage_ = new QWidget(pages_);
    auto* settingsLayout = new QVBoxLayout(settingsPage_);
    settingsLayout->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(settingsPage_);
    scroll->setWidgetResizable(true);
    auto* content = new QWidget(scroll);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(12, 12, 12, 12);
    contentLayout->setSpacing(8);

    auto* heading = new SectionHeader(tr("Export TIFF for professional print"));
    contentLayout->addWidget(heading);
    presetCombo_ = new QComboBox(content);
    presetCombo_->setObjectName(QStringLiteral("exportPreset"));
    presetCombo_->setAccessibleName(tr("Saved print-export preset"));
    presetCombo_->addItem(tr("Choose preset…"));
    auto* presetButtons = new QWidget(content);
    auto* presetLayout = new QHBoxLayout(presetButtons);
    presetLayout->setContentsMargins(0, 0, 0, 0);
    presetLayout->addWidget(presetCombo_, 1);
    const auto addPresetButton = [&](const QString& text, const QString& accessible) {
        auto* button = new QPushButton(text, presetButtons);
        button->setAccessibleName(accessible);
        presetLayout->addWidget(button);
        return button;
    };
    auto* savePresetButton = addPresetButton(tr("Save preset…"), tr("Save current TIFF options as a named preset"));
    deletePresetButton_ = addPresetButton(tr("Delete"), tr("Delete selected export preset"));
    deletePresetButton_->setEnabled(false);
    auto* importPresetButton = addPresetButton(tr("Import…"), tr("Import export preset JSON"));
    auto* exportPresetButton = addPresetButton(tr("Export…"), tr("Export selected preset as JSON"));
    contentLayout->addWidget(presetButtons);
    presetDescriptionLabel_ = new QLabel(content);
    presetDescriptionLabel_->setObjectName(QStringLiteral("exportPresetDescription"));
    presetDescriptionLabel_->setWordWrap(true);
    presetDescriptionLabel_->setVisible(false);
    contentLayout->addWidget(presetDescriptionLabel_);
    auto* sourceForm = new QFormLayout;
    sourceCombo_ = new QComboBox(content);
    sourceCombo_->setObjectName(QStringLiteral("exportSource"));
    sourceCombo_->addItem(tr("Original document"), static_cast<int>(SourceKind::OriginalPdf));
    sourceCombo_->setAccessibleName(tr("Document version to export"));
    sourceCombo_->setToolTip(tr("The export uses a private immutable snapshot of the selected source."));
    if (sources_.previewAvailable) {
        sourceCombo_->addItem(tr("Accepted After preview (revision %1)")
                                  .arg(sources_.acceptedPreview.previewRevision),
                              static_cast<int>(SourceKind::AcceptedAfterPreview));
    }
    sourceForm->addRow(tr("Source"), sourceCombo_);
    contentLayout->addLayout(sourceForm);
    const QString documentName = QFileInfo(QString::fromUtf8(sources_.original.path.data(),
        static_cast<int>(sources_.original.path.size()))).fileName();
    auto* sourceNote = new QLabel(tr("Document: %1. Source and current-page scope are captured when this dialog opens; viewer selection, hover, proof profile, theme, and later page navigation do not change this export. Uses PDF Print rendering usage (print-enabled annotations and print layers).")
                                      .arg(documentName),
                                  content);
    sourceNote->setWordWrap(true);
    contentLayout->addWidget(sourceNote);

    auto* pageSection = new CollapsibleSection(tr("Pages and page box"), QString(), true, content);
    auto* scopeRow = new QWidget(pageSection);
    auto* scopeLayout = new QHBoxLayout(scopeRow);
    scopeLayout->setContentsMargins(0, 0, 0, 0);
    currentPage_ = new QRadioButton(tr("Current page"), scopeRow);
    currentPage_->setText(tr("Current page (%1 at dialog open)").arg(sources_.currentPageIndex + 1));
    allPages_ = new QRadioButton(tr("All pages"), scopeRow);
    rangePages_ = new QRadioButton(tr("Page range"), scopeRow);
    currentPage_->setChecked(true);
    for (auto* b : {currentPage_, allPages_, rangePages_}) b->setAccessibleName(b->text());
    scopeLayout->addWidget(currentPage_);
    scopeLayout->addWidget(allPages_);
    scopeLayout->addWidget(rangePages_);
    rangeEdit_ = new QLineEdit(QStringLiteral("1-"), scopeRow);
    rangeEdit_->setPlaceholderText(tr("e.g. 1-3,5,8-"));
    rangeEdit_->setAccessibleName(tr("Page range"));
    rangeEdit_->setEnabled(false);
    scopeLayout->addWidget(rangeEdit_, 1);
    pageSection->contentLayout()->addWidget(scopeRow);
    pageSummary_ = new QLabel(tr("Page count and geometry will be inspected asynchronously."), pageSection);
    pageSummary_->setWordWrap(true);
    pageSection->contentLayout()->addWidget(pageSummary_);
    boxCombo_ = new QComboBox(pageSection);
    addEnum(boxCombo_, tr("MediaBox"), PageBoxKind::Media);
    addEnum(boxCombo_, tr("CropBox"), PageBoxKind::Crop);
    addEnum(boxCombo_, tr("TrimBox"), PageBoxKind::Trim);
    addEnum(boxCombo_, tr("BleedBox"), PageBoxKind::Bleed);
    addEnum(boxCombo_, tr("ArtBox"), PageBoxKind::Art);
    boxCombo_->setCurrentIndex(1);
    boxCombo_->setAccessibleName(tr("Page box"));
    pageSection->contentLayout()->addWidget(labeledRow(tr("Effective box"), boxCombo_));
    contentLayout->addWidget(pageSection);

    auto* colorSection = new CollapsibleSection(tr("Colour and output"), QString(), true, content);
    colorCombo_ = new QComboBox(colorSection);
    colorCombo_->setObjectName(QStringLiteral("exportColorMode"));
    addEnum(colorCombo_, tr("Composite CMYK — preserve document CMYK"), TiffColorMode::CompositeCmyk);
    addEnum(colorCombo_, tr("Composite RGB — direct render (not a soft proof)"), TiffColorMode::CompositeRgb);
    addEnum(colorCombo_, tr("Composite grayscale"), TiffColorMode::Gray);
    addEnum(colorCombo_, tr("Separation plates"), TiffColorMode::Plates);
    colorCombo_->setAccessibleName(tr("TIFF colour mode"));
    colorSection->contentLayout()->addWidget(labeledRow(tr("Output"), colorCombo_));

    layoutCombo_ = new QComboBox(colorSection);
    layoutCombo_->setObjectName(QStringLiteral("exportLayout"));
    addEnum(layoutCombo_, tr("One multi-page TIFF"), TiffLayout::SingleFile);
    addEnum(layoutCombo_, tr("One TIFF per page"), TiffLayout::FilePerPage);
    addEnum(layoutCombo_, tr("One multi-page TIFF per ink"), TiffLayout::FilePerInk);
    addEnum(layoutCombo_, tr("One TIFF per ink per page"), TiffLayout::FilePerInkPerPage);
    layoutCombo_->setAccessibleName(tr("Output file layout"));
    colorSection->contentLayout()->addWidget(labeledRow(tr("Layout"), layoutCombo_));

    auto* inkSection = new CollapsibleSection(tr("Ink selection"), QString(), true, colorSection);
    inkTable_ = new QTableWidget(inkSection);
    inkTable_->setObjectName(QStringLiteral("exportInkTable"));
    inkTable_->setColumnCount(4);
    inkTable_->setHorizontalHeaderLabels({tr("Export"), tr("Ink name (exact)"), tr("Category"), tr("Presence / preview coverage")});
    inkTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    inkTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    inkTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    inkTable_->setAccessibleName(tr("Independent export ink selection"));
    inkTable_->setToolTip(tr("Swatches and preliminary preview coverage are informational only; exported values come from the export-resolution render."));
    inkTable_->setMinimumHeight(150);
    connect(inkTable_, &QTableWidget::cellChanged, this, [this](int, int) { updatePlan(); });
    inkSection->contentLayout()->addWidget(inkTable_);
    auto* inkButtons = new QWidget(inkSection);
    auto* inkButtonLayout = new QHBoxLayout(inkButtons);
    inkButtonLayout->setContentsMargins(0, 0, 0, 0);
    const auto addInkButton = [&](const QString& text, const QString& name, auto handler) {
        auto* button = new QPushButton(text, inkButtons);
        button->setAccessibleName(name);
        inkButtonLayout->addWidget(button);
        connect(button, &QPushButton::clicked, this, handler);
    };
    addInkButton(tr("Select all"), tr("Select all export inks"), [this]() {
        for (int r = 0; r < inkTable_->rowCount(); ++r) inkTable_->item(r, 0)->setCheckState(Qt::Checked);
        updatePlan();
    });
    addInkButton(tr("Select none"), tr("Select no export inks"), [this]() {
        for (int r = 0; r < inkTable_->rowCount(); ++r) inkTable_->item(r, 0)->setCheckState(Qt::Unchecked);
        updatePlan();
    });
    addInkButton(tr("Select CMYK"), tr("Select process inks"), [this]() {
        for (int r = 0; r < inkTable_->rowCount(); ++r)
            inkTable_->item(r, 0)->setCheckState(inkTable_->item(r, 0)->data(Qt::UserRole + 1).toBool() ? Qt::Checked : Qt::Unchecked);
        updatePlan();
    });
    addInkButton(tr("Select spots"), tr("Select spot and technical inks"), [this]() {
        for (int r = 0; r < inkTable_->rowCount(); ++r)
            inkTable_->item(r, 0)->setCheckState(inkTable_->item(r, 0)->data(Qt::UserRole + 1).toBool() ? Qt::Unchecked : Qt::Checked);
        updatePlan();
    });
    addInkButton(tr("Copy visible viewer inks"), tr("Copy currently visible viewer inks into export selection"),
                 [this]() {
        for (int r = 0; r < inkTable_->rowCount(); ++r) {
            const auto* e = controller_->inspection();
            const QString name = inkTable_->item(r, 1)->text();
            const bool isProcess = inkTable_->item(r, 0)->data(Qt::UserRole + 1).toBool();
            bool visible = false;
            for (const auto& v : viewerInks_)
                if (QString::fromUtf8(v.name.data(), static_cast<int>(v.name.size())) == name &&
                    v.isProcess() == isProcess) visible = true;
            (void)e;
            inkTable_->item(r, 0)->setCheckState(visible ? Qt::Checked : Qt::Unchecked);
        }
        updatePlan();
    });
    inkButtonLayout->addStretch(1);
    inkSection->contentLayout()->addWidget(inkButtons);
    colorSection->contentLayout()->addWidget(inkSection);
    depthCombo_ = new QComboBox(colorSection);
    depthCombo_->setObjectName(QStringLiteral("exportBitDepth"));
    addEnum(depthCombo_, tr("8-bit continuous tone"), TiffBitDepth::Bits8);
    addEnum(depthCombo_, tr("1-bit Threshold — Not Screened"), TiffBitDepth::Bits1);
    depthCombo_->setAccessibleName(tr("Separation bit depth"));
    depthCombo_->setToolTip(tr("1-bit uses a fixed threshold only. It is not AM/FM screening, calibrated film, or RIP output."));
    colorSection->contentLayout()->addWidget(labeledRow(tr("Plate depth"), depthCombo_));
    thresholdSpin_ = new QSpinBox(colorSection);
    thresholdSpin_->setObjectName(QStringLiteral("exportThreshold"));
    thresholdSpin_->setRange(1, 100);
    thresholdSpin_->setValue(50);
    thresholdSpin_->setSuffix(tr(" %"));
    thresholdSpin_->setAccessibleName(tr("1-bit ink threshold percentage"));
    thresholdSpin_->setToolTip(tr("Coverage at or above this percentage becomes an ink pixel. No screening or calibration is applied."));
    colorSection->contentLayout()->addWidget(labeledRow(tr("Threshold"), thresholdSpin_));
    missingInkCombo_ = new QComboBox(colorSection);
    addEnum(missingInkCombo_, tr("Write blank pages for absent inks (preserve page order)"), MissingInkPolicy::WriteBlankPlates);
    addEnum(missingInkCombo_, tr("Skip absent plates/pages"), MissingInkPolicy::SkipAbsentPlates);
    missingInkCombo_->setAccessibleName(tr("Missing ink policy"));
    colorSection->contentLayout()->addWidget(labeledRow(tr("Missing inks"), missingInkCombo_));
    auto* colorNote = new QLabel(tr("CMYK uses document/device CMYK preservation policy. RGB is a direct render, not RGB soft proof. ICC embedding and destination-profile conversion are unavailable. Technical inks are omitted from composite output unless explicitly folded and acknowledged."),
                                 colorSection);
    colorNote->setWordWrap(true);
    colorSection->contentLayout()->addWidget(colorNote);
    techInkPolicyCombo_ = new QComboBox(colorSection);
    techInkPolicyCombo_->setObjectName(QStringLiteral("exportTechnicalInksPolicy"));
    addEnum(techInkPolicyCombo_, tr("Omit technical inks from composite (recommended)"), SpotFoldPolicy::OmitFromComposite);
    addEnum(techInkPolicyCombo_, tr("Convert technical inks into composite channels"), SpotFoldPolicy::FoldIntoComposite);
    techInkPolicyCombo_->setAccessibleName(tr("Composite technical ink policy"));
    connect(techInkPolicyCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    colorSection->contentLayout()->addWidget(labeledRow(tr("Technical inks"), techInkPolicyCombo_));
    ackTechFoldCheck_ = new QCheckBox(tr("Acknowledge converting technical spot inks into composite channels (no independent technical plates)"), colorSection);
    ackTechFoldCheck_->setObjectName(QStringLiteral("exportAcknowledgeTechnicalFold"));
    ackTechFoldCheck_->setVisible(false);
    connect(ackTechFoldCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        ackTechFoldKey_ = checked ? pendingTechFoldKey_ : QString();
        updatePlan();
    });
    colorSection->contentLayout()->addWidget(ackTechFoldCheck_);
    contentLayout->addWidget(colorSection);

    auto* rasterSection = new CollapsibleSection(tr("Raster, polarity and orientation"), QString(), true, content);
    dpiSpin_ = new QSpinBox(rasterSection);
    dpiSpin_->setObjectName(QStringLiteral("exportDpi"));
    dpiSpin_->setRange(36, 9600);
    dpiSpin_->setValue(300);
    dpiSpin_->setAccessibleName(tr("Export resolution in DPI"));
    dpiSpin_->setToolTip(tr("The planner validates the requested DPI against every selected page. The application never lowers it automatically."));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Resolution"), dpiSpin_));
    compressionCombo_ = new QComboBox(rasterSection);
    compressionCombo_->setObjectName(QStringLiteral("exportCompression"));
    compressionCombo_->setAccessibleName(tr("TIFF compression"));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Compression"), compressionCombo_));
    containerCombo_ = new QComboBox(rasterSection);
    containerCombo_->setObjectName(QStringLiteral("exportContainer"));
    addEnum(containerCombo_, tr("Automatic"), TiffContainer::Auto);
    addEnum(containerCombo_, tr("Classic TIFF"), TiffContainer::Classic);
    addEnum(containerCombo_, tr("BigTIFF (older RIP compatibility may be limited)"), TiffContainer::BigTiff);
    containerCombo_->setAccessibleName(tr("TIFF container"));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Container"), containerCombo_));
    strategyCombo_ = new QComboBox(rasterSection);
    strategyCombo_->setObjectName(QStringLiteral("exportRenderStrategy"));
    addEnum(strategyCombo_, tr("Automatic (recommended)"), RenderStrategy::Automatic);
    addEnum(strategyCombo_, tr("Full page"), RenderStrategy::FullPage);
    addEnum(strategyCombo_, tr("Verified banded (qualified content only)"), RenderStrategy::VerifiedBanded);
    strategyCombo_->setAccessibleName(tr("Rendering strategy"));
    strategyCombo_->setToolTip(tr("Stroked paths, Type 3 glyphs, and images may require FullPage. If the requested strategy is unsafe or over budget, export is refused before publication."));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Strategy"), strategyCombo_));
    aaCheck_ = new QCheckBox(tr("Antialias (recommended)"), rasterSection);
    aaCheck_->setChecked(true);
    aaCheck_->setAccessibleName(tr("Antialias rendered pixels"));
    rasterSection->contentLayout()->addWidget(aaCheck_);
    negativeCheck_ = new QCheckBox(tr("Negative output"), rasterSection);
    negativeCheck_->setAccessibleName(tr("Negative output polarity"));
    rasterSection->contentLayout()->addWidget(negativeCheck_);
    polarityCombo_ = new QComboBox(rasterSection);
    addEnum(polarityCombo_, tr("Ink-is-dark storage"), Polarity::Positive);
    addEnum(polarityCombo_, tr("Negative image storage"), Polarity::Negative);
    polarityCombo_->setAccessibleName(tr("Plate polarity"));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Polarity"), polarityCombo_));
    photoCombo_ = new QComboBox(rasterSection);
    addEnum(photoCombo_, tr("BlackIsZero"), Photometric::MinIsBlack);
    addEnum(photoCombo_, tr("WhiteIsZero"), Photometric::MinIsWhite);
    photoCombo_->setAccessibleName(tr("TIFF photometric interpretation"));
    rasterSection->contentLayout()->addWidget(labeledRow(tr("Photometric"), photoCombo_));
    mirrorHCheck_ = new QCheckBox(tr("Horizontal mirror"), rasterSection);
    mirrorVCheck_ = new QCheckBox(tr("Vertical mirror"), rasterSection);
    mirrorHCheck_->setAccessibleName(tr("Mirror horizontally"));
    mirrorVCheck_->setAccessibleName(tr("Mirror vertically"));
    rasterSection->contentLayout()->addWidget(mirrorHCheck_);
    rasterSection->contentLayout()->addWidget(mirrorVCheck_);
    auto* limitNote = new QLabel(tr("Complex pages may require full-page rendering. Memory figures are estimates, not hard process-memory guarantees. Actual offsets above 4 GiB and external RIP/CorelDRAW compatibility are not qualified."),
                                 rasterSection);
    limitNote->setWordWrap(true);
    rasterSection->contentLayout()->addWidget(limitNote);
    contentLayout->addWidget(rasterSection);

    auto* destination = new CollapsibleSection(tr("Destination and output plan"), QString(), true, content);
    folderEdit_ = new QLineEdit(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation), destination);
    folderEdit_->setAccessibleName(tr("Output folder"));
    browseButton_ = new QPushButton(tr("Browse…"), destination);
    browseButton_->setAccessibleName(tr("Choose output folder"));
    auto* folderRow = new QWidget(destination);
    auto* folderLayout = new QHBoxLayout(folderRow);
    folderLayout->setContentsMargins(0, 0, 0, 0);
    folderLayout->addWidget(folderEdit_, 1);
    folderLayout->addWidget(browseButton_);
    destination->contentLayout()->addWidget(labeledRow(tr("Folder"), folderRow));
    baseNameEdit_ = new QLineEdit(QFileInfo(QString::fromUtf8(sources_.original.path.data(),
        static_cast<int>(sources_.original.path.size()))).completeBaseName(), destination);
    baseNameEdit_->setAccessibleName(tr("Output base filename"));
    destination->contentLayout()->addWidget(labeledRow(tr("Base name"), baseNameEdit_));
    planSummary_ = new QLabel(tr("Inspecting source…"), destination);
    planSummary_->setWordWrap(true);
    planFiles_ = new QLabel(destination);
    planFiles_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    planFiles_->setWordWrap(true);
    destination->contentLayout()->addWidget(planSummary_);
    destination->contentLayout()->addWidget(planFiles_);
    contentLayout->addWidget(destination);
    contentLayout->addStretch(1);
    scroll->setWidget(content);
    settingsLayout->addWidget(scroll);
    pages_->addWidget(settingsPage_);

    progressPage_ = new QWidget(pages_);
    auto* progressLayout = new QVBoxLayout(progressPage_);
    progressLayout->addStretch(1);
    statusLabel_ = new QLabel(tr("Preparing export…"), progressPage_);
    statusLabel_->setAccessibleName(tr("Export job status"));
    statusLabel_->setWordWrap(true);
    progressLayout->addWidget(statusLabel_);
    progressBar_ = new QProgressBar(progressPage_);
    progressBar_->setRange(0, 0);
    progressBar_->setAccessibleName(tr("Export progress"));
    progressLayout->addWidget(progressBar_);
    cancelButton_ = new QPushButton(tr("Cancel export"), progressPage_);
    cancelButton_->setAccessibleName(tr("Cancel export job"));
    progressLayout->addWidget(cancelButton_, 0, Qt::AlignRight);
    progressLayout->addStretch(1);
    pages_->addWidget(progressPage_);

    resultPage_ = new QWidget(pages_);
    auto* resultLayout = new QVBoxLayout(resultPage_);
    auto* resultHeading = new QLabel(tr("Export result"), resultPage_);
    resultHeading->setObjectName(QStringLiteral("exportResultHeading"));
    resultLayout->addWidget(resultHeading);
    auto* resultText = new QLabel(resultPage_);
    resultText->setObjectName(QStringLiteral("exportResultText"));
    resultText->setWordWrap(true);
    resultText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    resultLayout->addWidget(resultText, 1);
    pages_->addWidget(resultPage_);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    closeButton_ = new QPushButton(tr("Close"), this);
    closeButton_->setAccessibleName(tr("Close Export for Print dialog"));
    closeButton_->setVisible(false);
    exportButton_ = new QPushButton(tr("Export"), this);
    exportButton_->setObjectName(QStringLiteral("exportSubmit"));
    exportButton_->setAccessibleName(tr("Export TIFF files"));
    exportButton_->setEnabled(false);
    buttons->addWidget(closeButton_);
    buttons->addWidget(exportButton_);
    root->addLayout(buttons);

    connect(sourceCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &ExportForPrintDialog::beginInspection);
    for (auto* radio : {currentPage_, allPages_, rangePages_})
        connect(radio, &QRadioButton::toggled, this, [this]() {
            rangeEdit_->setEnabled(rangePages_->isChecked());
            if (controller_->inspection() && controller_->inspection()->ok) updateInkRows();
            updatePlan();
        });
    connect(rangeEdit_, &QLineEdit::textChanged, this, [this]() {
        if (controller_->inspection() && controller_->inspection()->ok) updateInkRows();
        updatePlan();
    });
    connect(boxCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(colorCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
        updateModeControls(); updatePlan();
    });
    connect(layoutCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(depthCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
        updateModeControls(); updatePlan();
    });
    connect(thresholdSpin_, qOverload<int>(&QSpinBox::valueChanged), this, &ExportForPrintDialog::updatePlan);
    connect(compressionCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(containerCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(strategyCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(dpiSpin_, qOverload<int>(&QSpinBox::valueChanged), this, &ExportForPrintDialog::updatePlan);
    connect(negativeCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        polarityCombo_->setCurrentIndex(checked ? 1 : 0); updatePlan();
    });
    connect(polarityCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        negativeCheck_->setChecked(i == 1); updatePlan();
    });
    connect(photoCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(mirrorHCheck_, &QCheckBox::toggled, this, &ExportForPrintDialog::updatePlan);
    connect(mirrorVCheck_, &QCheckBox::toggled, this, &ExportForPrintDialog::updatePlan);
    connect(aaCheck_, &QCheckBox::toggled, this, &ExportForPrintDialog::updatePlan);
    connect(missingInkCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &ExportForPrintDialog::updatePlan);
    connect(folderEdit_, &QLineEdit::textChanged, this, &ExportForPrintDialog::updatePlan);
    connect(baseNameEdit_, &QLineEdit::textChanged, this, &ExportForPrintDialog::updatePlan);
    connect(browseButton_, &QPushButton::clicked, this, [this]() {
        const QString selected = QFileDialog::getExistingDirectory(this, tr("Choose output folder"), folderEdit_->text());
        if (!selected.isEmpty()) folderEdit_->setText(selected);
    });
    connect(exportButton_, &QPushButton::clicked, this, [this]() {
        const ExportSettings settings = settingsFromControls();
        if (!controller_->startExport(settings)) {
            QMessageBox::warning(this, tr("Cannot start export"), tr("The inspected source is no longer available. Inspect it again before exporting."));
            return;
        }
        pages_->setCurrentWidget(progressPage_);
        exportButton_->setEnabled(false);
        cancelButton_->setEnabled(true);
        closeButton_->setEnabled(false);
        setBusyText(tr("Starting TIFF export…"));
    });
    connect(cancelButton_, &QPushButton::clicked, this, [this]() {
        if (controller_->isRunning()) {
            closingAfterCancel_ = false;
            setBusyText(tr("Cancelling… waiting for a safe render or publication checkpoint."));
            cancelButton_->setEnabled(false);
            controller_->cancel();
        }
    });
    connect(closeButton_, &QPushButton::clicked, this, &QDialog::accept);

    const auto presetValues = [this]() {
        QJsonObject values;
        values.insert(QStringLiteral("dpi"), dpiSpin_->value());
        values.insert(QStringLiteral("pageBox"), boxCombo_->currentData().toInt());
        values.insert(QStringLiteral("colorMode"), colorCombo_->currentData().toInt());
        values.insert(QStringLiteral("layout"), layoutCombo_->currentData().toInt());
        values.insert(QStringLiteral("bitDepth"), depthCombo_->currentData().toInt());
        values.insert(QStringLiteral("threshold"), thresholdSpin_->value());
        values.insert(QStringLiteral("compression"), compressionCombo_->currentData().toInt());
        values.insert(QStringLiteral("container"), containerCombo_->currentData().toInt());
        values.insert(QStringLiteral("strategy"), strategyCombo_->currentData().toInt());
        values.insert(QStringLiteral("photometric"), photoCombo_->currentData().toInt());
        values.insert(QStringLiteral("polarity"), polarityCombo_->currentData().toInt());
        values.insert(QStringLiteral("mirrorH"), mirrorHCheck_->isChecked());
        values.insert(QStringLiteral("mirrorV"), mirrorVCheck_->isChecked());
        values.insert(QStringLiteral("antialias"), aaCheck_->isChecked());
        values.insert(QStringLiteral("missingInk"), missingInkCombo_->currentData().toInt());
        if (techInkPolicyCombo_)
            values.insert(QStringLiteral("technicalInks"), techInkPolicyCombo_->currentData().toInt());
        if (allPages_)
            values.insert(QStringLiteral("allPages"), allPages_->isChecked());
        return values;
    };
    currentPresetValues_ = presetValues;
    const auto applyPresetValues = [this](const QJsonObject& values, bool selectAllInksForQa = false) {
        if (ackTechFoldCheck_) {
            const QSignalBlocker blocker(ackTechFoldCheck_);
            ackTechFoldCheck_->setChecked(false);
        }
        ackTechFoldKey_.clear();
        const auto setEnum = [&](QComboBox* combo, const QString& key) {
            if (!combo || !values.contains(key) || !values.value(key).isDouble()) return;
            const int index = combo->findData(values.value(key).toInt());
            if (index >= 0) combo->setCurrentIndex(index);
        };
        if (values.value(QStringLiteral("allPages")).isBool() && values.value(QStringLiteral("allPages")).toBool() && allPages_)
            allPages_->setChecked(true);
        if (values.value(QStringLiteral("dpi")).isDouble())
            dpiSpin_->setValue(values.value(QStringLiteral("dpi")).toInt());
        if (values.value(QStringLiteral("threshold")).isDouble())
            thresholdSpin_->setValue(values.value(QStringLiteral("threshold")).toInt());
        setEnum(boxCombo_, QStringLiteral("pageBox"));
        setEnum(colorCombo_, QStringLiteral("colorMode"));
        setEnum(depthCombo_, QStringLiteral("bitDepth"));
        setEnum(containerCombo_, QStringLiteral("container"));
        setEnum(strategyCombo_, QStringLiteral("strategy"));
        setEnum(missingInkCombo_, QStringLiteral("missingInk"));
        setEnum(techInkPolicyCombo_, QStringLiteral("technicalInks"));
        setEnum(photoCombo_, QStringLiteral("photometric"));
        setEnum(polarityCombo_, QStringLiteral("polarity"));
        setEnum(compressionCombo_, QStringLiteral("compression"));
        updateModeControls();
        setEnum(layoutCombo_, QStringLiteral("layout"));
        setEnum(compressionCombo_, QStringLiteral("compression"));
        if (values.value(QStringLiteral("mirrorH")).isBool())
            mirrorHCheck_->setChecked(values.value(QStringLiteral("mirrorH")).toBool());
        if (values.value(QStringLiteral("mirrorV")).isBool())
            mirrorVCheck_->setChecked(values.value(QStringLiteral("mirrorV")).toBool());
        if (values.value(QStringLiteral("antialias")).isBool())
            aaCheck_->setChecked(values.value(QStringLiteral("antialias")).toBool());
        if (selectAllInksForQa && enumValue<TiffColorMode>(colorCombo_) == TiffColorMode::Plates && inkTable_) {
            const QSignalBlocker bTable(inkTable_);
            for (int r = 0; r < inkTable_->rowCount(); ++r) {
                if (auto* item = inkTable_->item(r, 0)) item->setCheckState(Qt::Checked);
            }
        }
        updatePlan();
    };
    const auto refreshPresets = [this]() {
        const QString selectedTag = presetCombo_->currentData().toString();
        const QString selectedText = presetCombo_->currentText();
        const QSignalBlocker blocker(presetCombo_);
        presetCombo_->clear();
        presetCombo_->addItem(tr("Choose preset…"));
        QSettings settings;
        settings.beginGroup(QStringLiteral("printExport/presets"));
        const QStringList names = settings.childKeys();
        settings.endGroup();
        for (const QString& name : names) {
            if (!isBuiltInQaPresetName(name))
                presetCombo_->addItem(name, QStringLiteral("user:") + name);
        }
        presetCombo_->insertSeparator(presetCombo_->count());
        presetCombo_->addItem(tr("Built-in QA Presets (Read-Only)"));
        if (auto* model = qobject_cast<QStandardItemModel*>(presetCombo_->model())) {
            if (auto* hdr = model->item(presetCombo_->count() - 1))
                hdr->setFlags(Qt::NoItemFlags);
        }
        for (const auto& qa : builtInQaExportPresets()) {
            presetCombo_->addItem(QStringLiteral("%1 — %2").arg(qa.id, qa.name),
                                  QStringLiteral("qa:") + qa.id);
        }
        const int index = !selectedTag.isEmpty() ? presetCombo_->findData(selectedTag) : presetCombo_->findText(selectedText);
        presetCombo_->setCurrentIndex(index >= 0 ? index : 0);
        if (deletePresetButton_) {
            const QString tag = presetCombo_->currentData().toString();
            deletePresetButton_->setEnabled(presetCombo_->currentIndex() > 0 && !tag.startsWith(QStringLiteral("qa:")));
        }
    };
    refreshPresets();
    connect(presetCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this, applyPresetValues, presetValues](int index) {
        if (index <= 0) {
            if (deletePresetButton_) deletePresetButton_->setEnabled(false);
            activePresetId_.clear();
            activePresetDisplay_.clear();
            activePresetBaseDesc_.clear();
            activePresetSnapshot_ = QJsonObject{};
            if (presetDescriptionLabel_) presetDescriptionLabel_->setVisible(false);
            return;
        }
        const QString tag = presetCombo_->itemData(index).toString();
        if (tag.startsWith(QStringLiteral("qa:"))) {
            if (deletePresetButton_) deletePresetButton_->setEnabled(false);
            if (const auto* qa = findBuiltInQaExportPreset(tag.mid(3))) {
                applyPresetValues(qa->options, true);
                activePresetId_ = tag;
                activePresetDisplay_ = presetCombo_->currentText();
                activePresetBaseDesc_ = tr("Recommended fixture: %1 — %2").arg(qa->fixture, qa->description);
                activePresetSnapshot_ = presetValues();
                updatePlan();
            }
            return;
        }
        if (deletePresetButton_) deletePresetButton_->setEnabled(true);
        QSettings settings;
        settings.beginGroup(QStringLiteral("printExport/presets"));
        const QByteArray encoded = settings.value(presetCombo_->currentText()).toByteArray();
        settings.endGroup();
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(encoded, &parseError);
        if (parseError.error == QJsonParseError::NoError && doc.isObject()) {
            applyPresetValues(doc.object(), false);
            activePresetId_ = tag;
            activePresetDisplay_ = presetCombo_->currentText();
            activePresetBaseDesc_ = tr("User preset");
            activePresetSnapshot_ = presetValues();
            updatePlan();
        }
    });
    connect(savePresetButton, &QPushButton::clicked, this,
            [this, presetValues, refreshPresets]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save export preset"),
                                                   tr("Preset name:"), QLineEdit::Normal,
                                                   QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (isBuiltInQaPresetName(name)) {
            QMessageBox::warning(this, tr("Read-only preset"),
                                 tr("Built-in QA presets are read-only. Choose a different name for your user preset."));
            return;
        }
        QSettings settings;
        settings.beginGroup(QStringLiteral("printExport/presets"));
        settings.setValue(name, QJsonDocument(presetValues()).toJson(QJsonDocument::Compact));
        settings.endGroup();
        refreshPresets();
        const int idx = presetCombo_->findData(QStringLiteral("user:") + name);
        presetCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
    });
    connect(deletePresetButton_, &QPushButton::clicked, this, [this, refreshPresets]() {
        if (presetCombo_->currentIndex() <= 0) return;
        if (presetCombo_->currentData().toString().startsWith(QStringLiteral("qa:"))) return;
        QSettings settings;
        settings.beginGroup(QStringLiteral("printExport/presets"));
        settings.remove(presetCombo_->currentText());
        settings.endGroup();
        refreshPresets();
        presetCombo_->setCurrentIndex(0);
    });
    connect(importPresetButton, &QPushButton::clicked, this,
            [this, applyPresetValues, refreshPresets]() {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import print-export preset"), {},
                                                          tr("LibreXpress export presets (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, tr("Cannot import preset"), file.errorString());
            return;
        }
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject() ||
            doc.object().value(QStringLiteral("schemaVersion")).toInt() != 1 ||
            !doc.object().value(QStringLiteral("options")).isObject()) {
            QMessageBox::warning(this, tr("Invalid preset"), tr("This file is not a supported TIFF export preset."));
            return;
        }
        QString name = doc.object().value(QStringLiteral("name")).toString(QFileInfo(path).completeBaseName()).trimmed();
        if (isBuiltInQaPresetName(name)) name = QStringLiteral("User: ") + name;
        const QJsonObject options = doc.object().value(QStringLiteral("options")).toObject();
        QSettings settings;
        settings.beginGroup(QStringLiteral("printExport/presets"));
        settings.setValue(name, QJsonDocument(options).toJson(QJsonDocument::Compact));
        settings.endGroup();
        refreshPresets();
        const int idx = presetCombo_->findData(QStringLiteral("user:") + name);
        presetCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
        applyPresetValues(options, false);
    });
    connect(exportPresetButton, &QPushButton::clicked, this,
            [this, presetValues]() {
        const QString name = presetCombo_->currentIndex() > 0
            ? presetCombo_->currentText() : tr("Print export");
        const QString path = QFileDialog::getSaveFileName(this, tr("Export print-export preset"),
            name + QStringLiteral(".json"), tr("LibreXpress export presets (*.json)"));
        if (path.isEmpty()) return;
        QJsonObject document;
        document.insert(QStringLiteral("schemaVersion"), 1);
        document.insert(QStringLiteral("name"), name);
        document.insert(QStringLiteral("options"), presetValues());
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) ||
            file.write(QJsonDocument(document).toJson(QJsonDocument::Indented)) < 0 ||
            !file.commit()) {
            QMessageBox::warning(this, tr("Cannot export preset"), file.errorString());
        }
    });

    QSettings remembered;
    remembered.beginGroup(QStringLiteral("printExport"));
    const auto restoreEnum = [&](QComboBox* combo, const QString& key) {
        const int value = remembered.value(key, combo->currentData()).toInt();
        const int index = combo->findData(value);
        if (index >= 0) combo->setCurrentIndex(index);
    };
    dpiSpin_->setValue(remembered.value(QStringLiteral("dpi"), dpiSpin_->value()).toInt());
    thresholdSpin_->setValue(remembered.value(QStringLiteral("threshold"), thresholdSpin_->value()).toInt());
    restoreEnum(boxCombo_, QStringLiteral("pageBox"));
    restoreEnum(colorCombo_, QStringLiteral("colorMode"));
    restoreEnum(depthCombo_, QStringLiteral("bitDepth"));
    restoreEnum(containerCombo_, QStringLiteral("container"));
    restoreEnum(strategyCombo_, QStringLiteral("strategy"));
    restoreEnum(missingInkCombo_, QStringLiteral("missingInk"));
    restoreEnum(photoCombo_, QStringLiteral("photometric"));
    restoreEnum(polarityCombo_, QStringLiteral("polarity"));
    restoreEnum(compressionCombo_, QStringLiteral("compression"));
    folderEdit_->setText(remembered.value(QStringLiteral("folder"), folderEdit_->text()).toString());
    mirrorHCheck_->setChecked(remembered.value(QStringLiteral("mirrorH"), false).toBool());
    mirrorVCheck_->setChecked(remembered.value(QStringLiteral("mirrorV"), false).toBool());
    aaCheck_->setChecked(remembered.value(QStringLiteral("antialias"), true).toBool());
    remembered.endGroup();
    updateModeControls();
    {
        const int compression = remembered.value(QStringLiteral("printExport/compression"),
                                                 compressionCombo_->currentData()).toInt();
        const int compressionIndex = compressionCombo_->findData(compression);
        if (compressionIndex >= 0) compressionCombo_->setCurrentIndex(compressionIndex);
        const int layout = remembered.value(QStringLiteral("printExport/layout"),
                                             layoutCombo_->currentData()).toInt();
        const int index = layoutCombo_->findData(layout);
        if (index >= 0) layoutCombo_->setCurrentIndex(index);
    }
    beginInspection();
}

ExportForPrintDialog::~ExportForPrintDialog() {
    cancelAndWait();
    QSettings remembered;
    remembered.beginGroup(QStringLiteral("printExport"));
    remembered.setValue(QStringLiteral("dpi"), dpiSpin_->value());
    remembered.setValue(QStringLiteral("threshold"), thresholdSpin_->value());
    remembered.setValue(QStringLiteral("pageBox"), boxCombo_->currentData());
    remembered.setValue(QStringLiteral("colorMode"), colorCombo_->currentData());
    remembered.setValue(QStringLiteral("layout"), layoutCombo_->currentData());
    remembered.setValue(QStringLiteral("bitDepth"), depthCombo_->currentData());
    remembered.setValue(QStringLiteral("container"), containerCombo_->currentData());
    remembered.setValue(QStringLiteral("strategy"), strategyCombo_->currentData());
    remembered.setValue(QStringLiteral("missingInk"), missingInkCombo_->currentData());
    remembered.setValue(QStringLiteral("photometric"), photoCombo_->currentData());
    remembered.setValue(QStringLiteral("polarity"), polarityCombo_->currentData());
    remembered.setValue(QStringLiteral("compression"), compressionCombo_->currentData());
    remembered.setValue(QStringLiteral("folder"), folderEdit_->text());
    remembered.setValue(QStringLiteral("mirrorH"), mirrorHCheck_->isChecked());
    remembered.setValue(QStringLiteral("mirrorV"), mirrorVCheck_->isChecked());
    remembered.setValue(QStringLiteral("antialias"), aaCheck_->isChecked());
    remembered.endGroup();
}

void ExportForPrintDialog::cancelAndWait() {
    if (controller_) controller_->cancelAndWait();
}

void ExportForPrintDialog::setVisibleViewerInks(const std::vector<InkIdentity>& inks) {
    viewerInks_ = inks;
}

void ExportForPrintDialog::beginInspection() {
    if (controller_->isRunning()) return;
    const SourceKind kind = static_cast<SourceKind>(sourceCombo_->currentData().toInt());
    const SourceRef ref = kind == SourceKind::OriginalPdf ? sources_.original : sources_.acceptedPreview;
    pages_->setCurrentWidget(settingsPage_);
    sourceCombo_->setEnabled(false);
    exportButton_->setEnabled(false);
    planSummary_->setText(tr("Inspecting %1 asynchronously…").arg(sourceDescription()));
    planFiles_->clear();
    controller_->inspect(ref);
}

void ExportForPrintDialog::onInspectionFinished(const ExportController::Inspection& result) {
    sourceCombo_->setEnabled(true);
    if (closingAfterCancel_) {
        closingAfterCancel_ = false;
        accept();
        return;
    }
    if (!result.ok) {
        planSummary_->setText(tr("Inspection failed [%1]: %2").arg(
            QString::fromStdString(result.errorCode), QString::fromStdString(result.error)));
        exportButton_->setEnabled(false);
        return;
    }
    updateInkRows();
    updatePlan();
}

void ExportForPrintDialog::updateInkRows() {
    const auto* inspection = controller_->inspection();
    if (!inspection) return;
    const std::vector<int> pages = [&]() {
        std::vector<int> out;
        std::vector<ExportIssue> issues;
        PageScope scope;
        if (currentPage_->isChecked()) { scope.kind = PageScopeKind::CurrentPage; scope.currentPageIndex = sources_.currentPageIndex; }
        else if (rangePages_->isChecked()) { scope.kind = PageScopeKind::CustomRange; scope.rangeText = rangeEdit_->text().toUtf8().toStdString(); }
        else scope.kind = PageScopeKind::AllPages;
        resolvePages(scope, inspection->facts.pageCount, ExportLimits{}, &out, &issues);
        return out;
    }();
    const InkInventory inventory = buildInkInventory(pages, inspection->facts.pageInks);
    const QSignalBlocker blocker(inkTable_);
    inkTable_->setRowCount(static_cast<int>(inventory.inks.size()));
    for (int r = 0; r < static_cast<int>(inventory.inks.size()); ++r) {
        const auto& entry = inventory.inks[static_cast<size_t>(r)];
        auto* check = new QTableWidgetItem;
        check->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        check->setCheckState(Qt::Checked);
        check->setData(Qt::UserRole, r);
        check->setData(Qt::UserRole + 1, entry.ink.isProcess());
        check->setData(Qt::AccessibleTextRole,
                       tr("Export %1").arg(QString::fromUtf8(entry.ink.name.data(), static_cast<int>(entry.ink.name.size()))));
        inkTable_->setItem(r, 0, check);
        const QString name = QString::fromUtf8(entry.ink.name.data(), static_cast<int>(entry.ink.name.size()));
        auto* nameItem = new QTableWidgetItem(name);
        nameItem->setToolTip(tr("Exact PDF colorant identity. Similar names and matching swatches are not merged."));
        inkTable_->setItem(r, 1, nameItem);
        inkTable_->setItem(r, 2, new QTableWidgetItem(QString::fromUtf8(toString(entry.ink.category))));
        auto* presence = new QTableWidgetItem(presenceSummary(entry));
        presence->setToolTip(tr("Coverage is preliminary: inventory uses a reduced-resolution render. It is not proof of zero or nonzero export-resolution coverage."));
        inkTable_->setItem(r, 3, presence);
    }
}

ExportSettings ExportForPrintDialog::settingsFromControls() const {
    ExportSettings settings;
    if (const auto* inspection = controller_->inspection()) {
        settings.source = inspection->snapshot->identity().kind == SourceKind::OriginalPdf
            ? sources_.original : sources_.acceptedPreview;
    }
    if (currentPage_->isChecked()) {
        settings.pages.kind = PageScopeKind::CurrentPage;
        settings.pages.currentPageIndex = sources_.currentPageIndex;
    } else if (rangePages_->isChecked()) {
        settings.pages.kind = PageScopeKind::CustomRange;
        settings.pages.rangeText = rangeEdit_->text().toUtf8().toStdString();
    } else {
        settings.pages.kind = PageScopeKind::AllPages;
    }
    settings.pageBox = enumValue<PageBoxKind>(boxCombo_);
    settings.dpi = dpiSpin_->value();
    settings.colorMode = enumValue<TiffColorMode>(colorCombo_);
    settings.layout = enumValue<TiffLayout>(layoutCombo_);
    settings.bitDepth = enumValue<TiffBitDepth>(depthCombo_);
    settings.thresholdPercent = thresholdSpin_->value();
    settings.compression = static_cast<TiffCompression>(compressionCombo_->currentData().toInt());
    settings.container = enumValue<TiffContainer>(containerCombo_);
    settings.renderStrategy = enumValue<RenderStrategy>(strategyCombo_);
    settings.photometric = enumValue<Photometric>(photoCombo_);
    settings.polarity = enumValue<Polarity>(polarityCombo_);
    settings.mirror.horizontal = mirrorHCheck_->isChecked();
    settings.mirror.vertical = mirrorVCheck_->isChecked();
    settings.compositeAntialias = aaCheck_->isChecked() ? Antialias::On : Antialias::Off;
    settings.separationAntialias = settings.compositeAntialias;
    if (techInkPolicyCombo_)
        settings.compositeInks.technicalInks = enumValue<SpotFoldPolicy>(techInkPolicyCombo_);
    settings.compositeInks.acknowledgeTechnicalInkFold = ackTechFoldCheck_ && ackTechFoldCheck_->isChecked();
    settings.compositeInks.acknowledgedTechnicalFoldKey =
        settings.compositeInks.acknowledgeTechnicalInkFold ? ackTechFoldKey_.toStdString() : std::string();
    settings.missingInk = enumValue<MissingInkPolicy>(missingInkCombo_);
    settings.destination.folder = QDir::cleanPath(folderEdit_->text()).toUtf8().toStdString();
    settings.destination.baseName = baseNameEdit_->text().toUtf8().toStdString();
    if (settings.colorMode == TiffColorMode::Plates) {
        settings.layout = layoutCombo_->currentData().toInt() == static_cast<int>(TiffLayout::FilePerInkPerPage)
            ? TiffLayout::FilePerInkPerPage : TiffLayout::FilePerInk;
        settings.inks.mode = InkSelectionMode::Explicit;
        const auto* inspection = controller_->inspection();
        std::vector<int> selectedPages;
        std::vector<ExportIssue> ignored;
        resolvePages(settings.pages, inspection ? inspection->facts.pageCount : 0,
                     settings.limits, &selectedPages, &ignored);
        const InkInventory inventory = inspection ? buildInkInventory(selectedPages, inspection->facts.pageInks) : InkInventory{};
        for (int r = 0; r < inkTable_->rowCount(); ++r) {
            if (inkTable_->item(r, 0)->checkState() != Qt::Checked) continue;
            const int i = inkTable_->item(r, 0)->data(Qt::UserRole).toInt();
            if (i >= 0 && i < static_cast<int>(inventory.inks.size()))
                settings.inks.explicitInks.push_back(inventory.inks[static_cast<size_t>(i)].ink);
        }
    } else {
        settings.layout = enumValue<TiffLayout>(layoutCombo_);
    }
    return settings;
}

void ExportForPrintDialog::updateModeControls() {
    const auto mode = enumValue<TiffColorMode>(colorCombo_);
    const bool plates = mode == TiffColorMode::Plates;
    const bool supportsOneBit = plates || mode == TiffColorMode::Gray;
    const TiffLayout previousLayout = static_cast<TiffLayout>(layoutCombo_->currentData().toInt());
    {
        const QSignalBlocker blocker(layoutCombo_);
        layoutCombo_->clear();
        if (plates) {
            addEnum(layoutCombo_, tr("One multi-page TIFF per ink"), TiffLayout::FilePerInk);
            addEnum(layoutCombo_, tr("One TIFF per ink per page"), TiffLayout::FilePerInkPerPage);
            layoutCombo_->setCurrentIndex(previousLayout == TiffLayout::FilePerInkPerPage ? 1 : 0);
        } else {
            addEnum(layoutCombo_, tr("One multi-page TIFF"), TiffLayout::SingleFile);
            addEnum(layoutCombo_, tr("One TIFF per page"), TiffLayout::FilePerPage);
            layoutCombo_->setCurrentIndex(previousLayout == TiffLayout::FilePerPage ? 1 : 0);
        }
    }
    layoutCombo_->setEnabled(true);
    inkTable_->parentWidget()->setVisible(plates);
    if (!supportsOneBit) {
        const QSignalBlocker blocker(depthCombo_);
        const int idx8 = depthCombo_->findData(static_cast<int>(TiffBitDepth::Bits8));
        if (idx8 >= 0) depthCombo_->setCurrentIndex(idx8);
    }
    if (!plates) {
        const QSignalBlocker bPol(polarityCombo_), bNeg(negativeCheck_);
        const int idxPos = polarityCombo_->findData(static_cast<int>(Polarity::Positive));
        if (idxPos >= 0) polarityCombo_->setCurrentIndex(idxPos);
        negativeCheck_->setChecked(false);
    }
    depthCombo_->setVisible(supportsOneBit);
    const bool oneBit = supportsOneBit && enumValue<TiffBitDepth>(depthCombo_) == TiffBitDepth::Bits1;
    thresholdSpin_->setVisible(oneBit);
    missingInkCombo_->setVisible(plates);
    if (techInkPolicyCombo_) techInkPolicyCombo_->parentWidget()->setVisible(!plates);
    photoCombo_->setVisible(supportsOneBit);
    polarityCombo_->setVisible(plates);
    negativeCheck_->setVisible(plates);

    compressionCombo_->clear();
    auto addCompression = [this](const QString& label, TiffCompression c) {
        if (tiffCompressionAvailable(c)) compressionCombo_->addItem(label, static_cast<int>(c));
    };
    if (oneBit) {
        addCompression(tr("CCITT Group 4"), TiffCompression::CcittG4);
        addCompression(tr("None"), TiffCompression::None);
        addCompression(tr("LZW"), TiffCompression::Lzw);
        addCompression(tr("PackBits"), TiffCompression::PackBits);
    } else {
        addCompression(tr("LZW"), TiffCompression::Lzw);
        addCompression(tr("None"), TiffCompression::None);
        addCompression(tr("Deflate"), TiffCompression::Deflate);
        addCompression(tr("PackBits"), TiffCompression::PackBits);
    }
    const int wanted = static_cast<int>(oneBit ? TiffCompression::CcittG4 : TiffCompression::Lzw);
    for (int i = 0; i < compressionCombo_->count(); ++i)
        if (compressionCombo_->itemData(i).toInt() == wanted) compressionCombo_->setCurrentIndex(i);
    if (compressionCombo_->count() == 0) compressionCombo_->addItem(tr("Unavailable"), static_cast<int>(TiffCompression::Lzw));
}

void ExportForPrintDialog::updatePlan() {
    if (!controller_ || !controller_->inspection() || !controller_->inspection()->ok) return;
    const auto* inspection = controller_->inspection();
    if (!controller_->inspectionCurrent()) {
        planSummary_->setText(tr("The open document changed after this source was inspected. Close and reopen Export for Print to inspect the current document."));
        exportButton_->setEnabled(false);
        return;
    }
    ExportSettings settings = settingsFromControls();
    ExportPlan plan = planExport(settings, inspection->source, inspection->facts);
    pendingTechFoldKey_ = QString::fromStdString(plan.technicalFoldKey);
    if (ackTechFoldCheck_ && ackTechFoldCheck_->isChecked() &&
        (pendingTechFoldKey_.isEmpty() || pendingTechFoldKey_ != ackTechFoldKey_)) {
        const QSignalBlocker blocker(ackTechFoldCheck_);
        ackTechFoldCheck_->setChecked(false);
        ackTechFoldKey_.clear();
        settings = settingsFromControls();
        plan = planExport(settings, inspection->source, inspection->facts);
    }
    QStringList errors, warnings, names;
    for (const auto& issue : inspection->issues) {
        const QString text = QStringLiteral("%1: %2").arg(QString::fromStdString(issue.code),
                                                          QString::fromStdString(issue.message));
        (issue.severity == IssueSeverity::Error ? errors : warnings).append(text);
    }
    bool showTechAck = ackTechFoldCheck_ && ackTechFoldCheck_->isChecked();
    for (const auto& issue : plan.issues) {
        if (issue.code == "ink.technical_fold_unacknowledged" || issue.code == "ink.technical_fold_acknowledged")
            showTechAck = true;
        const QString text = QStringLiteral("%1: %2").arg(QString::fromStdString(issue.code),
                                                          QString::fromStdString(issue.message));
        (issue.severity == IssueSeverity::Error ? errors : warnings).append(text);
    }
    if (ackTechFoldCheck_) ackTechFoldCheck_->setVisible(showTechAck && settings.colorMode != TiffColorMode::Plates);
    if (!QDir(folderEdit_->text()).exists()) errors << tr("Output folder does not exist.");
    if (baseNameEdit_->text().trimmed().isEmpty()) errors << tr("Enter an output base filename.");
    for (const auto& file : plan.files) {
        names << QString::fromUtf8(file.fileName.data(), static_cast<int>(file.fileName.size()));
        if (QFileInfo::exists(QString::fromUtf8(file.fullPath.data(), static_cast<int>(file.fullPath.size()))))
            errors << tr("Existing files are never overwritten: %1").arg(QString::fromUtf8(file.fileName.data(), static_cast<int>(file.fileName.size())));
    }
    if (!plan.manifestFileName.empty()) {
        const QString manifest = QString::fromUtf8(plan.manifestFileName.data(), static_cast<int>(plan.manifestFileName.size()));
        names << manifest;
        if (QFileInfo::exists(QDir(folderEdit_->text()).filePath(manifest)))
            errors << tr("Existing manifest is never overwritten: %1").arg(manifest);
    }
    QString dimensions;
    for (const auto& p : plan.pages) {
        dimensions += tr("p%1: %2 × %3 mm → %4 × %5 px; ")
            .arg(p.pageIndex + 1).arg(p.box.widthMm, 0, 'f', 2).arg(p.box.heightMm, 0, 'f', 2)
            .arg(p.raster.widthPx).arg(p.raster.heightPx);
    }
    std::uint64_t diskEstimate = plan.tempDisk.bytes;
    const std::uint64_t snapshotBytes = inspection->source.sizeBytes;
    const bool diskEstimateOverflow =
        snapshotBytes > (std::numeric_limits<std::uint64_t>::max() - diskEstimate) / 2;
    if (!diskEstimateOverflow) diskEstimate += snapshotBytes * 2;
    const QString diskText = diskEstimateOverflow ? tr("estimate overflow") : humanBytes(diskEstimate);
    QString summary = tr("%1 page(s); %2 output file(s); strategy %3; estimated peak memory %4; estimated temporary disk %5 (includes two source snapshots).\n%6")
        .arg(plan.pages.size()).arg(plan.files.size() + (plan.manifestFileName.empty() ? 0 : 1))
        .arg(QString::fromUtf8(toString(plan.selectedStrategy))).arg(humanBytes(plan.estimatedPeakMemoryBytes))
        .arg(diskText, dimensions);
    summary += tr("\nThe planner's staging limit covers output/adjusted-copy data; source snapshots are additional. All resource figures are estimates.");
    if (!errors.isEmpty()) summary += tr("\nCannot export:\n• %1").arg(errors.join(QStringLiteral("\n• ")));
    if (!warnings.isEmpty()) summary += tr("\nWarnings:\n• %1").arg(warnings.join(QStringLiteral("\n• ")));
    planSummary_->setText(summary);
    if (presetDescriptionLabel_) {
        if (activePresetId_.isEmpty()) {
            presetDescriptionLabel_->setVisible(false);
        } else {
            const bool modified = currentPresetValues_ && (currentPresetValues_() != activePresetSnapshot_);
            presetDescriptionLabel_->setText(modified
                ? tr("Modified (from %1)\n%2").arg(activePresetDisplay_, activePresetBaseDesc_)
                : tr("%1\n%2").arg(activePresetDisplay_, activePresetBaseDesc_));
            presetDescriptionLabel_->setVisible(true);
        }
    }
    planFiles_->setText(tr("Planned filenames (no files are created during preview):\n%1").arg(names.join(QStringLiteral("\n"))));
    std::vector<int> selected;
    std::vector<ExportIssue> pageIssues;
    resolvePages(settings.pages, inspection->facts.pageCount, settings.limits, &selected, &pageIssues);
    pageSummary_->setText(tr("%1 page(s) selected in ascending document order. Mixed page dimensions are planned independently.")
                              .arg(selected.size()));
    exportButton_->setEnabled(errors.isEmpty() && plan.ok() && !plan.files.empty() && controller_->inspection());
}

void ExportForPrintDialog::onProgress(const ExportProgress& p) {
    if (pages_->currentWidget() != progressPage_) return;
    const QString state = QString::fromLatin1(toString(p.state));
    QString text = state;
    if (!p.message.empty()) text += QStringLiteral(": ") + QString::fromStdString(p.message);
    else if (p.fileCount > 0) text += tr(" — output %1 of %2").arg(p.fileIndex + 1).arg(p.fileCount);
    statusLabel_->setText(text);
    if (p.unitsTotal > 0) {
        progressBar_->setRange(0, 1000);
        progressBar_->setValue(static_cast<int>(std::min<std::uint64_t>(1000, p.unitsDone * 1000 / p.unitsTotal)));
    } else {
        progressBar_->setRange(0, 0);
    }
}

void ExportForPrintDialog::onExportFinished(const ExportResult& result) {
    showResult(result);
    if (closingAfterCancel_) {
        closingAfterCancel_ = false;
        accept();
    }
}

void ExportForPrintDialog::showResult(const ExportResult& result) {
    pages_->setCurrentWidget(resultPage_);
    closeButton_->setVisible(true);
    closeButton_->setEnabled(true);
    cancelButton_->setEnabled(false);
    auto* label = resultPage_->findChild<QLabel*>(QStringLiteral("exportResultText"));
    QString text;
    if (result.terminal == ExportState::Completed) {
        text = tr("Export completed and verified.\nOutput folder: %1\nPublished files: %2")
            .arg(folderEdit_->text()).arg(result.published.size());
        for (const auto& file : result.published) {
            const QString path = QString::fromUtf8(file.data(), static_cast<int>(file.size()));
            text += QStringLiteral("\n• %1 (%2 bytes)").arg(QFileInfo(path).fileName()).arg(QFileInfo(path).size());
        }
        if (result.cancelTooLate) text += tr("\nCancellation arrived after publication; completed outputs were preserved.");
        for (const auto& issue : result.issues)
            if (issue.severity == IssueSeverity::Warning) text += QStringLiteral("\nWarning: ") + QString::fromStdString(issue.code) + QStringLiteral(" — ") + QString::fromStdString(issue.message);
    } else if (result.terminal == ExportState::Cancelled) {
        text = tr("Export cancelled.\nPublished files: %1\nCleanup complete: %2")
            .arg(result.published.size()).arg(result.cleanupComplete ? tr("yes") : tr("no"));
        for (const auto& leftover : result.leftovers) text += QStringLiteral("\nUnresolved file: ") + QString::fromStdString(leftover);
    } else {
        text = tr("Export failed [%1].\n%2\nCleanup complete: %3")
            .arg(QString::fromStdString(result.error.code), QString::fromStdString(result.error.message),
                 result.cleanupComplete ? tr("yes") : tr("no"));
        for (const auto& leftover : result.leftovers) text += QStringLiteral("\nUnresolved file: ") + QString::fromStdString(leftover);
    }
    label->setText(text);
    exportButton_->setVisible(false);
}

void ExportForPrintDialog::setBusyText(const QString& text) {
    if (statusLabel_) statusLabel_->setText(text);
}

QString ExportForPrintDialog::sourceDescription() const {
    return sourceCombo_->currentData().toInt() == static_cast<int>(SourceKind::OriginalPdf)
        ? tr("Original document") : tr("accepted After preview");
}

void ExportForPrintDialog::reject() {
    if (controller_ && controller_->isRunning()) {
        closingAfterCancel_ = true;
        setBusyText(tr("Cancelling… waiting for a safe checkpoint."));
        controller_->cancel();
        return;
    }
    QDialog::reject();
}

}  // namespace librexpress::ui
