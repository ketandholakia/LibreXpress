// See ImagesPanel.h for the presentation contracts.
#include "ImagesPanel.h"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>

#include "ui/widgets/SectionHeader.h"
#include "ui/widgets/SegmentedControl.h"

namespace librexpress::ui {

namespace {

// Filter labels; the combo index maps 1:1 onto ImagesProxyModel::Filter order.
const QStringList kFilterLabels = {
    QStringLiteral("All images"),           QStringLiteral("Below minimum resolution"),
    QStringLiteral("Colour"),               QStringLiteral("Grayscale"),
    QStringLiteral("1-bit"),                QStringLiteral("Reused resources"),
    QStringLiteral("Embedded images"),      QStringLiteral("Inline images"),
    QStringLiteral("Unknown / incomplete"), QStringLiteral("Mask-bearing"),
};

QString scopeText(bool wholeDocument) {
    return wholeDocument ? QStringLiteral("All pages") : QStringLiteral("Current page");
}

}  // namespace

ImagesProxyModel::ImagesProxyModel(QObject* parent) : QSortFilterProxyModel(parent) {}

void ImagesProxyModel::setFilter(Filter filter) {
    if (filter_ == filter) return;
    filter_ = filter;
    invalidateFilter();
}

void ImagesProxyModel::setSearchText(const QString& text) {
    if (search_ == text) return;
    search_ = text;
    invalidateFilter();
}

bool ImagesProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    const QModelIndex tagsIndex = sourceModel()->index(sourceRow, 0, sourceParent);
    const QString tags = tagsIndex.data(ImagesInventoryModel::kFilterRole).toString();

    bool accepted = true;
    switch (filter_) {
        case Filter::All: accepted = true; break;
        case Filter::BelowThreshold: accepted = tags.contains(QLatin1String("below")); break;
        case Filter::Reused: accepted = tags.contains(QLatin1String("reused")); break;
        case Filter::Embedded: accepted = tags.contains(QLatin1String("embedded")); break;
        case Filter::Inline: accepted = tags.contains(QLatin1String("inline")); break;
        case Filter::UnknownIncomplete: accepted = tags.contains(QLatin1String("unknown")); break;
        case Filter::MaskBearing: accepted = tags.contains(QLatin1String("mask")); break;
        case Filter::Colour:
        case Filter::Gray:
        case Filter::OneBit:
            // Colour classification lives on the source row's Colour column text (or the model's
            // resource data); use the model's own classification through the data functions.
            accepted = tags.contains(QLatin1String("all"));  // refined below via source data
            break;
    }

    if (accepted && (filter_ == Filter::Colour || filter_ == Filter::Gray || filter_ == Filter::OneBit)) {
        const QModelIndex colourIndex = sourceModel()->index(sourceRow, 2, sourceParent);
        const QString colour = colourIndex.data(Qt::DisplayRole).toString();
        const QModelIndex bpcIndex = sourceModel()->index(sourceRow, 3, sourceParent);
        const QVariant bpc = bpcIndex.data(ImagesInventoryModel::kSortRole);
        switch (filter_) {
            case Filter::Colour:
                accepted = colour.contains(QLatin1String("RGB")) || colour.contains(QLatin1String("CMYK")) ||
                           colour.contains(QLatin1String("Lab")) || colour.contains(QLatin1String("Indexed")) ||
                           colour.contains(QLatin1String("Separation")) || colour.contains(QLatin1String("DeviceN"));
                break;
            case Filter::Gray:
                accepted = colour.contains(QLatin1String("Gray")) && !(bpc.isValid() && bpc.toInt() == 1);
                break;
            case Filter::OneBit:
                accepted = bpc.isValid() && bpc.toInt() == 1;
                break;
            default: break;
        }
    }

    if (accepted && !search_.isEmpty()) {
        // Search over the visible identifier-ish text of the row (object id, colour, compression).
        bool match = false;
        for (int column = 0; column < sourceModel()->columnCount(sourceParent) && !match; ++column) {
            const QString text = sourceModel()->index(sourceRow, column, sourceParent).data(Qt::DisplayRole).toString();
            match = text.contains(search_, Qt::CaseInsensitive);
        }
        accepted = match;
    }
    return accepted;
}

bool ImagesProxyModel::lessThan(const QModelIndex& left, const QModelIndex& right) const {
    const QVariant lv = left.data(ImagesInventoryModel::kSortRole);
    const QVariant rv = right.data(ImagesInventoryModel::kSortRole);
    // Numeric comparison when both sides carry numbers (unavailable values, tagged -1, sort last
    // in ascending order rather than behaving as the smallest legitimate value).
    if (lv.typeId() == QMetaType::Double && rv.typeId() == QMetaType::Double) {
        const double l = lv.toDouble(), r = rv.toDouble();
        if (l != r) return l < r;
        return left.row() < right.row();  // deterministic tie-break keeps navigation stable
    }
    if (lv.canConvert<int>() && rv.canConvert<int>() && lv.typeId() != QMetaType::QString) {
        const int l = lv.toInt(), r = rv.toInt();
        if (l != r) return l < r;
        return left.row() < right.row();
    }
    const QString ls = lv.toString(), rs = rv.toString();
    if (ls != rs) return ls < rs;
    return left.row() < right.row();
}

// ---------------------------------------------------------------------------------------------

ImagesPanel::ImagesPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(6);

    // --- scope + scan controls ---------------------------------------------------------------
    scopeSelector_ = new SegmentedControl(this);
    scopeSelector_->addSegment(QStringLiteral("Current page"), QStringLiteral("Inspect the images of the current page"),
                               QStringLiteral("Scope: current page"));
    scopeSelector_->addSegment(QStringLiteral("All pages"), QStringLiteral("Inspect the images of the whole document"),
                               QStringLiteral("Scope: all pages"));
    scopeSelector_->setCurrentIndex(0);
    connect(scopeSelector_, &SegmentedControl::currentIndexChanged, this, [this](int index) {
        emit scopeChanged(index == 1);
    });

    scanButton_ = new QPushButton(QStringLiteral("Scan"), this);
    scanButton_->setAccessibleName(QStringLiteral("Scan images"));
    scanButton_->setAccessibleDescription(QStringLiteral("Start an image inventory scan of the selected scope"));
    connect(scanButton_, &QPushButton::clicked, this, [this] {
        if (state_ == PanelState::Scanning) emit cancelRequested();
        else emit scanRequested();
    });

    auto* scopeRow = new QHBoxLayout();
    scopeRow->setSpacing(6);
    scopeRow->addWidget(scopeSelector_, 1);
    scopeRow->addWidget(scanButton_, 0);
    layout->addLayout(scopeRow);

    // --- summary -----------------------------------------------------------------------------
    summaryHeader_ = new SectionHeader(QStringLiteral("Inventory"), this);
    layout->addWidget(summaryHeader_);
    summaryLabel_ = new QLabel(QStringLiteral("No document"), this);
    summaryLabel_->setWordWrap(true);
    summaryLabel_->setAccessibleName(QStringLiteral("Inventory summary"));
    layout->addWidget(summaryLabel_);

    // --- filters -----------------------------------------------------------------------------
    imagesHeader_ = new SectionHeader(QStringLiteral("Images"), this);
    layout->addWidget(imagesHeader_);
    auto* controlsRow = new QHBoxLayout();
    controlsRow->setSpacing(6);
    viewSelector_ = new SegmentedControl(this);
    viewSelector_->addSegment(QStringLiteral("Placements"), QStringLiteral("One row per observed image placement"),
                              QStringLiteral("View: placements"));
    viewSelector_->addSegment(QStringLiteral("Resources"), QStringLiteral("One row per verified image resource"),
                              QStringLiteral("View: resources"));
    viewSelector_->setCurrentIndex(0);
    controlsRow->addWidget(viewSelector_);
    filterCombo_ = new QComboBox(this);
    filterCombo_->addItems(kFilterLabels);
    filterCombo_->setAccessibleName(QStringLiteral("Image filter"));
    filterCombo_->setToolTip(QStringLiteral("Filter the image list"));
    controlsRow->addWidget(filterCombo_, 1);
    layout->addLayout(controlsRow);

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setPlaceholderText(QStringLiteral("Search…"));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->setAccessibleName(QStringLiteral("Search images"));
    layout->addWidget(searchEdit_);

    // --- table -------------------------------------------------------------------------------
    model_ = new ImagesInventoryModel(this);
    proxy_ = new ImagesProxyModel(this);
    proxy_->setSourceModel(model_);
    table_ = new QTableView(this);
    table_->setModel(proxy_);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(22);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->setAccessibleName(QStringLiteral("Image list"));
    table_->setToolTip(QStringLiteral("Observed images of the current scope"));
    table_->setEnabled(false);
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        const QModelIndex current = table_->selectionModel()->currentIndex();
        showDetails(current.isValid() ? proxy_->mapToSource(current).row() : -1);
    });
    layout->addWidget(table_, 1);

    // --- properties --------------------------------------------------------------------------
    propertiesHeader_ = new SectionHeader(QStringLiteral("Properties"), this);
    layout->addWidget(propertiesHeader_);
    details_ = new QPlainTextEdit(this);
    details_->setReadOnly(true);
    details_->setMaximumHeight(140);
    details_->setAccessibleName(QStringLiteral("Image properties"));
    details_->setPlaceholderText(QStringLiteral("Select an image to inspect its properties."));
    layout->addWidget(details_);

    // --- status ------------------------------------------------------------------------------
    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    statusLabel_->setAccessibleName(QStringLiteral("Scan status"));
    layout->addWidget(statusLabel_);

    connect(viewSelector_, &SegmentedControl::currentIndexChanged, this, [this](int index) {
        model_->setViewMode(index == 1 ? ImagesInventoryModel::ViewMode::Resources
                                       : ImagesInventoryModel::ViewMode::Placements);
        table_->resizeColumnsToContents();
        showDetails(-1);
    });
    connect(filterCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        proxy_->setFilter(static_cast<ImagesProxyModel::Filter>(index));
        updateSummary();
    });
    connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        proxy_->setSearchText(text);
        updateSummary();
    });

    updateStateDisplay();
}

void ImagesPanel::setHasDocument(bool hasDocument) {
    hasDocument_ = hasDocument;
    if (!hasDocument) {
        model_->clear();
        scopeLabel_.clear();
        setState(PanelState::NoDocument);
    }
    updateControlsEnabled();
    updateStateDisplay();
    updateSummary();
}

void ImagesPanel::setState(PanelState state) {
    state_ = state;
    updateStateDisplay();
    updateControlsEnabled();
}

void ImagesPanel::setScopeWholeDocument(bool wholeDocument) {
    scopeSelector_->setCurrentIndex(wholeDocument ? 1 : 0);
}

bool ImagesPanel::isWholeDocumentScope() const { return scopeSelector_->currentIndex() == 1; }


void ImagesPanel::setViewMode(ImagesInventoryModel::ViewMode mode) {
    viewSelector_->setCurrentIndex(mode == ImagesInventoryModel::ViewMode::Resources ? 1 : 0);
}

ImagesInventoryModel::ViewMode ImagesPanel::viewMode() const {
    return viewSelector_->currentIndex() == 1 ? ImagesInventoryModel::ViewMode::Resources
                                              : ImagesInventoryModel::ViewMode::Placements;
}

void ImagesPanel::setThresholds(double colorPpi, double grayPpi, double bitmapPpi) {
    thresholds_[0] = colorPpi;
    thresholds_[1] = grayPpi;
    thresholds_[2] = bitmapPpi;
    model_->setThresholds(colorPpi, grayPpi, bitmapPpi);
    updateSummary();
}

void ImagesPanel::setInventory(const pdffix::ImageInventory& inventory, const QString& scopeLabel) {
    scopeLabel_ = scopeLabel;
    model_->setInventory(inventory);
    table_->resizeColumnsToContents();
    if (state_ != PanelState::Cancelled && state_ != PanelState::Failed && state_ != PanelState::Superseded)
        setState(PanelState::Completed);
    showDetails(-1);
    updateSummary();
    updateStateDisplay();
}

void ImagesPanel::setProgress(int pagesDone, int pagesTotal, int observations) {
    lastProgressDone_ = pagesDone;
    lastProgressTotal_ = pagesTotal;
    if (state_ == PanelState::Scanning) {
        statusLabel_->setText(QStringLiteral("Scanning %1 — page %2 of %3, %4 image(s) observed")
                                  .arg(scopeText(isWholeDocumentScope()))
                                  .arg(pagesDone)
                                  .arg(pagesTotal)
                                  .arg(observations));
    }
}

void ImagesPanel::clear() {
    setHasDocument(false);
}

int ImagesPanel::visibleRowCount() const {
    return proxy_->rowCount();
}

void ImagesPanel::updateControlsEnabled() {
    const bool enabled = hasDocument_;
    scopeSelector_->setEnabled(enabled);
    filterCombo_->setEnabled(enabled);
    searchEdit_->setEnabled(enabled);
    viewSelector_->setEnabled(enabled);
    table_->setEnabled(enabled);
    details_->setEnabled(enabled);
    scanButton_->setEnabled(enabled);
}

void ImagesPanel::updateStateDisplay() {
    switch (state_) {
        case PanelState::NoDocument:
            scanButton_->setText(QStringLiteral("Scan"));
            summaryLabel_->setText(QStringLiteral("No document"));
            statusLabel_->setText(QString());
            break;
        case PanelState::Ready:
            scanButton_->setText(QStringLiteral("Scan"));
            statusLabel_->setText(QStringLiteral("Ready to scan the %1.").arg(scopeText(isWholeDocumentScope())));
            break;
        case PanelState::Scanning:
            scanButton_->setText(QStringLiteral("Cancel"));
            break;
        case PanelState::Completed:
            scanButton_->setText(QStringLiteral("Scan"));
            break;
        case PanelState::Cancelled:
            scanButton_->setText(QStringLiteral("Scan"));
            statusLabel_->setText(QStringLiteral("Scan cancelled — the shown inventory covers only the scanned pages."));
            break;
        case PanelState::Failed:
            scanButton_->setText(QStringLiteral("Scan"));
            statusLabel_->setText(QStringLiteral("The scan failed; see the message above."));
            break;
        case PanelState::Superseded:
            scanButton_->setText(QStringLiteral("Scan"));
            statusLabel_->setText(QStringLiteral("This result was superseded by a newer scan or document."));
            break;
    }
    updateSummary();
}

void ImagesPanel::updateSummary() {
    if (!hasDocument_) {
        summaryHeader_->setBadge(QString());
        return;
    }
    const int placements = model_->observedPlacements();
    const int resources = model_->verifiedResources();
    const int below = model_->belowThresholdCount();
    const int unknown = model_->unknownCount();
    const int visible = visibleRowCount();
    const QString completeness = model_->inventoryComplete()
                                     ? QStringLiteral("complete")
                                     : QStringLiteral("PARTIAL (some pages not scanned)");
    summaryLabel_->setText(QStringLiteral("%1 · %2\n%3 placement(s), %4 resource(s), %5 below threshold, "
                                          "%6 unknown/incomplete · %7 shown")
                               .arg(scopeLabel_.isEmpty() ? scopeText(isWholeDocumentScope()) : scopeLabel_)
                               .arg(completeness)
                               .arg(placements)
                               .arg(resources)
                               .arg(below)
                               .arg(unknown)
                               .arg(visible));
    summaryHeader_->setBadge(QStringLiteral("%1").arg(placements));
}

void ImagesPanel::showDetails(int row) {
    if (row < 0) {
        details_->setPlaceholderText(QStringLiteral("Select an image to inspect its properties."));
        details_->setPlainText(QString());
        return;
    }
    const pdffix::ImageObservation* observation = model_->observationAt(row);
    const pdffix::ImageResource* resource = model_->resourceAt(row);
    QStringList lines;

    if (observation) {
        lines << QStringLiteral("Page %1 · placement #%2 (%3)")
                     .arg(observation->pageIndex + 1)
                     .arg(observation->paintOrdinal)
                     .arg(QString::fromLatin1(dispositionName(observation->disposition)));
        if (observation->objectId)
            lines << QStringLiteral("Selectable page object id %1").arg(*observation->objectId);
        else
            lines << QStringLiteral("Not selectable: %1").arg(
                observation->disposition == pdffix::ObservationDisposition::ClippedAway
                    ? QStringLiteral("painted entirely outside the visible area")
                    : observation->disposition == pdffix::ObservationDisposition::InsidePatternTile
                        ? QStringLiteral("inside a pattern tile definition")
                        : observation->disposition == pdffix::ObservationDisposition::InsideSoftMask
                            ? QStringLiteral("a soft-mask definition, not a visible image")
                            : observation->disposition == pdffix::ObservationDisposition::StencilClipOnly
                                ? QStringLiteral("used only as a stencil clip")
                                : QStringLiteral("an observation without a selectable page object"));
        const auto& g = observation->placement.geometry;
        if (g.ppiMin) {
            lines << QStringLiteral("Resolution: %1 × %2 ppi per axis, %3 ppi worst direction")
                         .arg(*g.ppiU, 0, 'f', 0)
                         .arg(*g.ppiV, 0, 'f', 0)
                         .arg(*g.ppiMin, 0, 'f', 0);
        } else {
            lines << QStringLiteral("Resolution: Unavailable (the placement has no valid sampling density)");
        }
        if (g.rotationDeg)
            lines << QStringLiteral("Geometry: rotated %1°%2")
                         .arg(*g.rotationDeg, 0, 'f', 1)
                         .arg(g.mirrored && *g.mirrored ? QStringLiteral(", mirrored") : QString());
        if (g.skewDeg && std::fabs(*g.skewDeg) > 0.05)
            lines << QStringLiteral("Shear: %1°").arg(*g.skewDeg, 0, 'f', 1);
        const pdffix::ReuseCount reuse = model_->reuseForPlacement(row);
        if (reuse.inDocument > 0) {
            const QString scope = reuse.documentCountComplete
                                      ? QStringLiteral("document-wide")
                                      : QStringLiteral("in scope (partial inventory)");
            lines << QStringLiteral("Reuse: %1 placement(s) %2, %3 on this page")
                         .arg(reuse.inDocument)
                         .arg(scope)
                         .arg(reuse.onPage);
        }
    }
    if (resource) {
        lines << QString();
        lines << QStringLiteral("Resource %1").arg(QString::fromStdString(resource->key));
        if (resource->xref) lines << QStringLiteral("PDF object %1").arg(*resource->xref);
        if (resource->widthPx.isKnown() && resource->heightPx.isKnown())
            lines << QStringLiteral("Pixels: %1 × %2, %3 bits per component")
                         .arg(resource->widthPx.value())
                         .arg(resource->heightPx.value())
                         .arg(resource->bitsPerComponent.isKnown() ? resource->bitsPerComponent.value() : -1);
        if (resource->colorSpaceName.isKnown())
            lines << QStringLiteral("Colour space: %1")
                         .arg(QString::fromStdString(resource->colorSpaceName.value()));
        if (resource->filterChain.isKnown()) {
            QString chain;
            for (const std::string& f : resource->filterChain.value()) chain += (chain.isEmpty() ? "" : " → ") + QString::fromStdString(f);
            lines << QStringLiteral("Filter chain: %1").arg(chain);
        } else {
            lines << QStringLiteral("Filter chain: %1")
                         .arg(ImagesInventoryModel::metaStateLabel(resource->filterChain.state(), QString(),
                                                                   QStringLiteral("None")));
        }
        if (resource->encoding.isKnown())
            lines << QStringLiteral("Compression: %1 (declared)").arg(QString::fromStdString(resource->encoding.value()));
        else
            lines << QStringLiteral("Compression: %1")
                         .arg(ImagesInventoryModel::metaStateLabel(resource->encoding.state(), QString()));
        if (resource->mask.isKnown()) {
            QString mask = QStringLiteral("Mask: %1").arg(QString::fromLatin1(maskKindName(resource->mask.value())));
            if (resource->maskWidthPx.isKnown() && resource->maskHeightPx.isKnown())
                mask += QStringLiteral(" (%1 × %2 px)").arg(resource->maskWidthPx.value()).arg(resource->maskHeightPx.value());
            lines << mask;
        } else if (resource->mask.state() == pdffix::MetaState::ConfirmedAbsent) {
            lines << QStringLiteral("Mask: none (verified)");
        } else {
            lines << QStringLiteral("Mask: %1").arg(ImagesInventoryModel::metaStateLabel(resource->mask.state(), QString()));
        }
        if (resource->encodedBytes.isKnown())
            lines << QStringLiteral("Declared stream length: %1 bytes (not verified against the data)")
                         .arg(resource->encodedBytes.value());
        if (resource->decodedBytes.isKnown())
            lines << QStringLiteral("Estimated decoded size: %1 bytes").arg(resource->decodedBytes.value());
    }
    if (lines.isEmpty()) lines << QStringLiteral("No details available for this row.");
    details_->setPlainText(lines.join(QLatin1Char('\n')));
}

}  // namespace librexpress::ui

