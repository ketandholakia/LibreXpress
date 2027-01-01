#include "PrintJob.h"

#include "PageGeometry.h"
#include "PlateCompositor.h"

#include <QPageRanges>
#include <QTransform>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kTileRasterPx = 2048;
/** Rounded page sizes (A4 as 595 x 842) must not count as larger than the paper. */
constexpr double kFitTolerancePt = 2.0;

/** Whole printer pixels per raster pixel, so that scaling a tile up never makes uneven steps. */
int rasterStep(const QRect& paper, int dpi) {
    const double squareInches = double(paper.width()) * paper.height() / (double(dpi) * dpi);
    const double wanted = squareInches > 200 ? 300.0 : 600.0;  // 600 ppi up to A3
    return std::max(1, static_cast<int>(std::lround(dpi / wanted)));
}

QRect turnedTile(const QRect& tile, int pageHeight) {
    return QRect(pageHeight - tile.y() - tile.height(), tile.x(), tile.height(), tile.width());
}

}  // namespace

PrintJob::PrintJob(Source source, std::unique_ptr<QPrinter> printer, QObject* parent)
    : QObject(parent), source_(std::move(source)), printer_(std::move(printer)),
      engine_(std::make_shared<pdffix::PdfSeparationEngine>()) {
    connect(&prepareWatcher_, &QFutureWatcherBase::finished, this, &PrintJob::onPrepared);
    connect(&tileWatcher_, &QFutureWatcherBase::finished, this, &PrintJob::onTile);
}

PrintJob::~PrintJob() {
    cancel_.requestCancel();
    prepareWatcher_.waitForFinished();
    tileWatcher_.waitForFinished();
    if (painter_.isActive()) {
        printer_->abort();
        painter_.end();
    }
}

void PrintJob::cancel() { cancel_.requestCancel(); }

std::vector<int> PrintJob::chosenPages(const QPrinter& printer, int pageCount, int currentPage) {
    std::vector<int> pages;
    const auto add = [&](int first, int last) {
        for (int page = std::max(1, first); page <= std::min(pageCount, last); ++page) pages.push_back(page - 1);
    };
    if (printer.printRange() == QPrinter::CurrentPage) {
        add(currentPage + 1, currentPage + 1);
    } else if (printer.printRange() == QPrinter::PageRange && !printer.pageRanges().isEmpty()) {
        for (const QPageRanges::Range& range : printer.pageRanges().toRangeList()) add(range.from, range.to);
    } else {
        add(1, pageCount);
    }
    return pages;
}

bool PrintJob::tooLarge(const QSizeF& pagePt, const QRect& paper, int dpi) {
    const double width = paper.width() * 72.0 / dpi + kFitTolerancePt;
    const double height = paper.height() * 72.0 / dpi + kFitTolerancePt;
    return (pagePt.width() > width || pagePt.height() > height) &&
           (pagePt.height() > width || pagePt.width() > height);
}

PrintJob::Placement PrintJob::place(const QSizeF& pagePt, const QRect& area, int dpi, bool shrink) {
    const double w = pagePt.width() * dpi / 72.0;
    const double h = pagePt.height() * dpi / 72.0;
    const double upright = std::min(area.width() / w, area.height() / h);
    const double turned = std::min(area.width() / h, area.height() / w);

    Placement result;
    const double slack = 1.0 + kFitTolerancePt / std::max(pagePt.width(), pagePt.height());
    result.turned = upright * slack < 1.0 && turned > upright;
    const double factor = shrink ? std::min(1.0, std::max(upright, turned)) : 1.0;
    result.pixelsPerPt = dpi / 72.0 * factor;
    QSize size(std::max(1, static_cast<int>(std::lround(w * factor))),
               std::max(1, static_cast<int>(std::lround(h * factor))));
    if (result.turned) size.transpose();
    result.rect = QRect(QPoint(area.x() + (area.width() - size.width()) / 2,
                               area.y() + (area.height() - size.height()) / 2), size);
    return result;
}

void PrintJob::start() {
    prepareWatcher_.setFuture(QtConcurrent::run([engine = engine_, path = source_.path.toUtf8().toStdString(),
                                                 pages = source_.pages, cancel = cancel_.token()] {
        Prepared result;
        std::string error;
        if (!engine->loadDocument(path, &error)) {
            result.error = QString::fromStdString(error);
            return result;
        }
        // Every page is checked before the first one is sent, so a refusal never leaves half a job on paper.
        for (const int page : pages) {
            if (cancel.isCancellationRequested()) return result;
            pdffix::PageGeometry geometry;
            std::vector<std::string> warnings;
            if (!engine->pageGeometry(page, &geometry, &error) || !geometry.available ||
                !(geometry.cropWidthPt > 0) || !(geometry.cropHeightPt > 0)) {
                result.error = tr("The size of page %1 cannot be read. %2").arg(page + 1)
                                   .arg(QString::fromStdString(error)).trimmed();
                return result;
            }
            if (!engine->detectUnsupportedVisibility(page, &warnings, &error)) warnings.push_back(error);
            if (!warnings.empty()) {
                result.error = tr("It is not certain which layers of page %1 print. %2").arg(page + 1)
                                   .arg(QString::fromStdString(warnings.front())).trimmed();
                return result;
            }
            result.sizesPt.emplace_back(geometry.cropWidthPt, geometry.cropHeightPt);
        }
        return result;
    }));
}

void PrintJob::onPrepared() {
    const Prepared prepared = prepareWatcher_.future().takeResult();
    if (cancel_.isCancellationRequested()) return finish(Outcome::Cancelled);
    if (!prepared.error.isEmpty()) return finish(Outcome::Failed, prepared.error);
    if (source_.pages.empty()) return finish(Outcome::Failed, tr("No pages were chosen."));
    sizesPt_ = prepared.sizesPt;

    const int dpi = printer_->resolution();
    printable_ = printer_->pageLayout().paintRectPixels(dpi);  // full-page mode forgets the margins
    // Coordinates count from the paper's corner, so centring does not depend on the printer's margins.
    printer_->setFullPage(true);
    paper_ = printer_->pageLayout().fullRectPixels(dpi);
    if (!paper_.isValid()) return finish(Outcome::Failed, tr("The printer did not report a paper size."));
    if (!printable_.isValid()) printable_ = paper_;

    const auto oversized = std::count_if(sizesPt_.begin(), sizesPt_.end(),
                                         [&](const QSizeF& size) { return tooLarge(size, paper_, dpi); });
    if (oversized > 0) {
        const TooLarge choice = source_.askTooLarge ? source_.askTooLarge(static_cast<int>(oversized)) : TooLarge::Cancel;
        if (choice == TooLarge::Cancel || cancel_.isCancellationRequested()) return finish(Outcome::Cancelled);
        shrink_ = choice == TooLarge::Shrink;
    }

    // Most drivers make the copies themselves; the others get every page again.
    if (!printer_->supportsMultipleCopies() && printer_->copyCount() > 1) {
        const std::vector<int> pages = source_.pages;
        const std::vector<QSizeF> sizes = sizesPt_;
        const int copies = printer_->copyCount();
        source_.pages.clear();
        sizesPt_.clear();
        const size_t count = pages.size();
        for (size_t i = 0; i < count * copies; ++i) {
            const size_t from = printer_->collateCopies() ? i % count : i / copies;
            source_.pages.push_back(pages[from]);
            sizesPt_.push_back(sizes[from]);
        }
    }

    if (!painter_.begin(printer_.get()))
        return finish(Outcome::Failed, tr("The printer did not accept the job, or it was cancelled there."));
    beginPage();
}

void PrintJob::beginPage() {
    emit progress(page_ + 1, static_cast<int>(source_.pages.size()));
    const int dpi = printer_->resolution();
    const QSizeF size = sizesPt_[page_];
    // Only pages that do not fit are shrunk; the others keep their size.
    const bool shrink = shrink_ && tooLarge(size, paper_, dpi);
    placement_ = place(size, shrink ? printable_ : paper_, dpi, shrink);

    const QSize upright = placement_.turned ? placement_.rect.size().transposed() : placement_.rect.size();
    const int step = kTileRasterPx * rasterStep(paper_, dpi);
    tiles_.clear();
    for (int y = 0; y < upright.height(); y += step) {
        for (int x = 0; x < upright.width(); x += step) {
            const QRect tile(x, y, std::min(step, upright.width() - x), std::min(step, upright.height() - y));
            const QRect onPaper = (placement_.turned ? turnedTile(tile, upright.height()) : tile)
                                      .translated(placement_.rect.topLeft());
            if (onPaper.intersects(paper_)) tiles_.push_back(tile);
        }
    }
    tile_ = 0;
    renderTile();
}

void PrintJob::renderTile() {
    const int pageHeight = placement_.turned ? placement_.rect.width() : placement_.rect.height();
    const float scale = static_cast<float>(placement_.pixelsPerPt / rasterStep(paper_, printer_->resolution()));
    tileWatcher_.setFuture(QtConcurrent::run([engine = engine_, page = source_.pages[page_], tile = tiles_[tile_],
                                              placement = placement_, pageHeight, scale, cmyk = source_.cmyk] {
        Tile result;
        const auto pt = [&](int pixels) { return static_cast<float>(pixels / placement.pixelsPerPt); };
        pdffix::PageSeparation plates;
        std::string error;
        if (!engine->extractRegionKeepingPage(page, pt(tile.x()), pt(tile.y()), pt(tile.x() + tile.width()),
                                              pt(tile.y() + tile.height()), scale, &plates, &error,
                                              pdffix::RenderUsage::Print, &result.contentErrors)) {
            result.error = QString::fromStdString(error);
            return result;
        }
        pdffix::CompositeOptions options;  // no ink-limit highlight on paper
        options.cmykTransform = cmyk.get();
        QImage image(plates.widthPx, plates.heightPx, QImage::Format_RGBA8888);
        if (image.isNull() ||
            !pdffix::compositeRgba(plates, pdffix::makePlateStyles(plates, {}), options, image.bits(),
                                   static_cast<size_t>(image.bytesPerLine()))) {
            result.error = tr("There is not enough memory to print this page.");
            return result;
        }
        image.convertTo(QImage::Format_RGB32);
        result.image = placement.turned ? image.transformed(QTransform().rotate(90)) : image;
        result.target = (placement.turned ? turnedTile(tile, pageHeight) : tile).translated(placement.rect.topLeft());
        return result;
    }));
}

void PrintJob::onTile() {
    const Tile tile = tileWatcher_.future().takeResult();
    if (cancel_.isCancellationRequested()) return finish(Outcome::Cancelled);
    const int number = source_.pages[page_] + 1;
    if (!tile.error.isEmpty()) return finish(Outcome::Failed, tr("Page %1: %2").arg(number).arg(tile.error));
    if (tile.contentErrors > 0 && !incomplete_.contains(QString::number(number))) incomplete_ << QString::number(number);

    painter_.drawImage(tile.target, tile.image);
    if (++tile_ < tiles_.size()) return renderTile();
    if (++page_ == static_cast<int>(source_.pages.size())) {
        const bool ok = painter_.end() && printer_->printerState() != QPrinter::Error;
        return ok ? finish(Outcome::Printed) : finish(Outcome::Failed, tr("The printer reported an error."));
    }
    if (!printer_->newPage()) return finish(Outcome::Failed, tr("The printer did not start the next page."));
    beginPage();
}

void PrintJob::finish(Outcome outcome, const QString& error) {
    if (done_) return;
    done_ = true;
    if (painter_.isActive()) {
        printer_->abort();
        painter_.end();
    }
    engine_->closeDocument();
    emit finished(outcome, error, incomplete_);
}
