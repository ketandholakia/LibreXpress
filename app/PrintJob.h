#pragma once

#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QPrinter>
#include <QRect>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

#include "Cancellation.h"
#include "CmykDisplay.h"
#include "PdfSeparationEngine.h"

/**
 * Prints pages of one PDF on a QPrinter: all inks, with the layers and annotations that print, in the colours of the
 * CMYK display profile. The file is opened again, so the canvas and its engine are not touched.
 *
 * Pages keep their real size and are centred on the paper, turned by 90 degrees only when they do not fit otherwise.
 * Rendering runs on a worker in tiles; painting stays on the GUI thread, one tile per event loop turn.
 */
class PrintJob final : public QObject {
    Q_OBJECT
public:
    enum class TooLarge { Shrink, ActualSize, Cancel };
    enum class Outcome { Printed, Cancelled, Failed };

    struct Source {
        QString path;
        std::vector<int> pages;  // 0-based, in printing order
        std::shared_ptr<const pdffix::CmykDisplayTransform> cmyk;
        /** Asked once, before anything is printed, with the number of pages larger than the paper. */
        std::function<TooLarge(int)> askTooLarge;
    };

    /** Where a page goes on the paper, in printer pixels from the paper's top-left corner. */
    struct Placement {
        QRect rect;
        double pixelsPerPt = 1;
        bool turned = false;  // 90 degrees clockwise
    };

    PrintJob(Source source, std::unique_ptr<QPrinter> printer, QObject* parent = nullptr);
    ~PrintJob() override;

    void start();
    void cancel();

    /** The 0-based pages chosen in the print dialog; out-of-range numbers are dropped. */
    static std::vector<int> chosenPages(const QPrinter& printer, int pageCount, int currentPage);

    /** True when the page is larger than `paper` either way round. */
    static bool tooLarge(const QSizeF& pagePt, const QRect& paper, int dpi);
    static Placement place(const QSizeF& pagePt, const QRect& area, int dpi, bool shrink);

signals:
    /** `page` of `total` is being printed, counted from 1. */
    void progress(int page, int total);
    /** Emitted exactly once. `incompletePages` are 1-based pages with content that could not be read. */
    void finished(PrintJob::Outcome outcome, const QString& error, const QStringList& incompletePages);

private:
    struct Prepared {
        QString error;
        std::vector<QSizeF> sizesPt;
    };
    struct Tile {
        QString error;
        QImage image;
        QRect target;
        int contentErrors = 0;
    };

    void onPrepared();
    void beginPage();
    void renderTile();
    void onTile();
    void finish(Outcome outcome, const QString& error = QString());

    Source source_;
    std::unique_ptr<QPrinter> printer_;
    QPainter painter_;
    std::shared_ptr<pdffix::PdfSeparationEngine> engine_;
    pdffix::CancellationSource cancel_;
    QFutureWatcher<Prepared> prepareWatcher_;
    QFutureWatcher<Tile> tileWatcher_;

    std::vector<QSizeF> sizesPt_;
    bool shrink_ = false;
    bool done_ = false;
    QRect paper_;
    QRect printable_;
    Placement placement_;
    int page_ = 0;  // index into source_.pages
    std::vector<QRect> tiles_;  // of this page, unturned, from the page's top-left
    size_t tile_ = 0;
    QStringList incomplete_;
};
