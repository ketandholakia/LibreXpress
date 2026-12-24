#include "CompareReferenceView.h"

#include "DetailNeed.h"

#include <QEvent>
#include <QLabel>
#include <QtConcurrent/QtConcurrent>

#include <cmath>

CompareReferenceView::CompareReferenceView(PageView* main, Composer composer, QObject* parent)
    : QObject(parent), main_(main), composer_(std::move(composer)),
      engine_(std::make_shared<pdffix::PdfSeparationEngine>()) {
    detailTimer_.setSingleShot(true);
    detailTimer_.setInterval(300);
    connect(&detailTimer_, &QTimer::timeout, this, &CompareReferenceView::startDetail);
    connect(&watcher_, &QFutureWatcher<Result>::finished, this, &CompareReferenceView::onFinished);
}

CompareReferenceView::~CompareReferenceView() {
    disconnect(&watcher_, nullptr, this, nullptr);
    watcher_.waitForFinished();
}

void CompareReferenceView::createCanvas() {
    if (view_) return;
    view_ = new PageView(main_);
    view_->setObjectName(QStringLiteral("compareReferenceCanvas"));
    view_->setAccessibleName(tr("Reference page"));
    view_->hide();
    label_ = new QLabel(view_);
    label_->setObjectName(QStringLiteral("compareReferenceLabel"));
    label_->setProperty("lxInfoCard", true);
    label_->setTextFormat(Qt::PlainText);
    label_->move(8, 8);
    setLabel(labelText_);
    main_->installEventFilter(this);
    // Either canvas can be zoomed or moved; the other one follows.
    connect(main_, &PageView::viewChanged, this, [this] {
        if (syncing_ || !wanted_) return;
        syncing_ = true;
        view_->adoptView(*main_);
        syncing_ = false;
        detailTimer_.start();
    });
    connect(view_, &PageView::viewChanged, this, [this] {
        if (syncing_ || !view_->isVisible()) return;
        syncing_ = true;
        main_->adoptView(*view_);
        syncing_ = false;
        detailTimer_.start();
    });
    connect(view_, &PageView::hoverPoint, this, &CompareReferenceView::onHover);
}

bool CompareReferenceView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == main_ && event->type() == QEvent::Resize && view_) view_->setGeometry(main_->rect());
    return QObject::eventFilter(watched, event);
}

void CompareReferenceView::show(const Request& request) {
    createCanvas();
    wanted_ = true;
    request_ = request;
    if (!running_) start();
}

void CompareReferenceView::hide() {
    wanted_ = false;
    detailTimer_.stop();
    if (view_ && view_->isVisible()) {
        const bool focused = view_->hasFocus();
        view_->hide();
        if (focused) main_->setFocus();
    }
    if (!running_) release();
}

void CompareReferenceView::release() {
    if (wanted_) hide();
    watcher_.waitForFinished();
    engine_->closeDocument();
    loadedPath_.clear();
    page_ = {};
    detail_ = {};
    detailRegionPt_ = {};
    if (view_) view_->clearDetail();
}

void CompareReferenceView::start() {
    running_ = true;
    const bool load = loadedPath_ != request_.path;
    loadedPath_ = request_.path;
    watcher_.setFuture(QtConcurrent::run([engine = engine_, request = request_, load] {
        Result result;
        result.request = request;
        result.ok = (!load || engine->loadDocument(request.path.toUtf8().toStdString(), &result.error)) &&
                    engine->extractPage(request.pageIndex, request.widthPx, &result.page, &result.error, true, request.usage);
        return result;
    }));
}

void CompareReferenceView::startDetail() {
    if (!wanted_ || !view_ || !view_->isVisible()) return;
    if (running_) {
        detailTimer_.start();
        return;
    }
    const DetailNeed need = detailNeed(*view_, page_, detailRegionPt_, detail_.widthPx);
    if (need.kind == DetailNeed::Kind::BaseIsEnough && !detailRegionPt_.isEmpty()) {
        detail_ = {};
        detailRegionPt_ = {};
        view_->clearDetail();
    }
    if (need.kind != DetailNeed::Kind::Render) return;
    running_ = true;
    watcher_.setFuture(QtConcurrent::run([engine = engine_, request = request_, region = need.regionPt, scale = need.scale] {
        Result result;
        result.request = request;
        result.isDetail = true;
        const float x0 = static_cast<float>(region.left()), y0 = static_cast<float>(region.top());
        const float x1 = static_cast<float>(region.right()), y1 = static_cast<float>(region.bottom());
        result.regionPt = QRectF(QPointF(x0, y0), QPointF(x1, y1));
        result.ok = engine->extractRegion(request.pageIndex, x0, y0, x1, y1, static_cast<float>(scale), &result.page,
                                          &result.error, request.usage);
        return result;
    }));
}

void CompareReferenceView::onFinished() {
    running_ = false;
    Result result = watcher_.future().takeResult();
    if (!wanted_) {
        release();
        return;
    }
    if (!(result.request == request_) || loadedPath_.isEmpty()) {  // another page, or closed meanwhile
        start();
        return;
    }
    if (result.isDetail) {
        if (!result.ok) return;  // the base picture stays
        detail_ = std::move(result.page);
        detailRegionPt_ = result.regionPt;
        recomposite();
        detailTimer_.start();  // the view may have moved meanwhile
        return;
    }
    if (!result.ok) {
        hide();
        release();
        emit failed(QString::fromStdString(result.error));
        return;
    }
    page_ = std::move(result.page);
    detail_ = {};
    detailRegionPt_ = {};
    recomposite();
    if (!view_->isVisible()) {
        const bool focused = main_->hasFocus();
        view_->setGeometry(main_->rect());
        view_->setCanvasBackground(main_->canvasBackground());
        view_->show();
        view_->raise();
        if (focused) view_->setFocus();
    }
    syncing_ = true;
    view_->adoptView(*main_);
    syncing_ = false;
    detailTimer_.start();
}

void CompareReferenceView::recomposite() {
    if (!wanted_ || !view_ || page_.planes.empty()) return;
    view_->setImage(composer_(page_), false);
    view_->setOverlays(overlays_);
    if (detailRegionPt_.isEmpty()) {
        view_->clearDetail();
        return;
    }
    const double k = static_cast<double>(page_.widthPx) / page_.pageWidthPt;
    view_->setDetail(composer_(detail_), QRectF(detailRegionPt_.x() * k, detailRegionPt_.y() * k,
                                               detailRegionPt_.width() * k, detailRegionPt_.height() * k));
}

void CompareReferenceView::setOverlays(const QList<PageView::OverlayRect>& overlays) {
    overlays_ = overlays;
    if (view_) view_->setOverlays(overlays);
}

void CompareReferenceView::setLabel(const QString& text) {
    labelText_ = text;
    if (!label_) return;
    label_->setText(text);
    label_->adjustSize();
}

void CompareReferenceView::onHover(const QPointF& pos) {
    if (running_ || page_.widthPx <= 0) return;  // never wait for a render from here
    if (pos.x() < 0 || pos.y() < 0 || pos.x() >= page_.widthPx || pos.y() >= page_.heightPx) {
        emit hovered({}, nullptr, nullptr);
        return;
    }
    const double ptPerPx = static_cast<double>(page_.pageWidthPt) / page_.widthPx;
    const QPointF positionPt = pos * ptPerPx;
    pdffix::InkSample sample;
    bool sampled = false;
    if (detailRegionPt_.contains(positionPt)) {
        const int x = static_cast<int>(std::floor((positionPt.x() - detailRegionPt_.x()) * detail_.widthPx / detailRegionPt_.width()));
        const int y = static_cast<int>(std::floor((positionPt.y() - detailRegionPt_.y()) * detail_.heightPx / detailRegionPt_.height()));
        sampled = engine_->sampleInk(detail_, x, y, true, &sample);
    }
    if (!sampled)
        sampled = engine_->sampleInk(page_, static_cast<int>(std::floor(pos.x())), static_cast<int>(std::floor(pos.y())), false, &sample);
    emit hovered(positionPt, &page_, sampled ? &sample : nullptr);
}
