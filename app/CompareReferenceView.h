#pragma once

#include "PageView.h"
#include "PdfSeparationEngine.h"

#include <QFutureWatcher>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

class QLabel;

/**
 * Shows the reference PDF of a comparison on a canvas of its own, exactly over the window's canvas and
 * at the same position and zoom. The window's own page, selection and pending changes stay untouched.
 * The file is open only while it is shown.
 */
class CompareReferenceView : public QObject {
    Q_OBJECT
public:
    struct Request {
        QString path;
        int pageIndex = 0;
        int widthPx = 0;
        pdffix::RenderUsage usage = pdffix::RenderUsage::Print;
        bool operator==(const Request& o) const {
            return path == o.path && pageIndex == o.pageIndex && widthPx == o.widthPx && usage == o.usage;
        }
    };
    /** Turns plates into the picture, with the inks that are switched on in the window. */
    using Composer = std::function<QImage(const pdffix::PageSeparation&)>;

    CompareReferenceView(PageView* main, Composer composer, QObject* parent);
    ~CompareReferenceView() override;

    /** Renders in the background; the canvas appears when the page is ready. Also changes the page. */
    void show(const Request& request);
    void hide();
    /** Closes the file; waits for a render that is using it. */
    void release();
    /** show() was called and hide() was not. */
    bool isShown() const { return wanted_; }
    /** Nothing is being rendered. */
    bool isIdle() const { return !running_; }
    QString path() const { return request_.path; }

    void recomposite();
    void setOverlays(const QList<PageView::OverlayRect>& overlays);
    void setLabel(const QString& text);
    /** The canvas, or null before the first use. */
    PageView* canvas() const { return view_; }

signals:
    void failed(const QString& message);
    /** Position and inks under the cursor; the second is empty when there is nothing to read. */
    void hovered(const QPointF& positionPt, const pdffix::PageSeparation* page, const pdffix::InkSample* sample);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Result {
        Request request;
        bool isDetail = false;
        bool ok = false;
        std::string error;
        QRectF regionPt;
        pdffix::PageSeparation page;
    };
    void createCanvas();
    void start();
    void startDetail();
    void onFinished();
    void onHover(const QPointF& pos);

    PageView* main_ = nullptr;
    PageView* view_ = nullptr;
    QLabel* label_ = nullptr;
    QString labelText_;
    Composer composer_;
    std::shared_ptr<pdffix::PdfSeparationEngine> engine_;
    QString loadedPath_;
    Request request_;
    bool wanted_ = false;
    bool running_ = false;
    bool syncing_ = false;
    pdffix::PageSeparation page_;
    pdffix::PageSeparation detail_;
    QRectF detailRegionPt_;
    QList<PageView::OverlayRect> overlays_;
    QTimer detailTimer_;
    QFutureWatcher<Result> watcher_;
};
