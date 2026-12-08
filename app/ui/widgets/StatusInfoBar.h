#pragma once

#include <QString>
#include <QTimer>
#include <QWidget>

class QFrame;
class QLabel;

namespace librexpress::ui {

class ZoomControl;

/**
 * Reusable compact workspace status bar hosting:
 * - Left: fast-path, layout-stable cursor ink readout & temporary messages
 * - Right: preview warning banner, page counter, page dimensions, CMYK display
 *   soft-proof profile indicator (display-only, never inferring document color
 *   space), sharp-zoom detail PPI, and embedded ZoomControl.
 *
 * Pure presentation component: MainWindow pushes actual document/engine state,
 * and PageView remains the authoritative owner of viewport zoom.
 */
class StatusInfoBar : public QWidget {
    Q_OBJECT
public:
    explicit StatusInfoBar(QWidget* parent = nullptr);

    /** Fast-path cursor/readiness text (deduplicated; does not invalidate layout). */
    void setReadout(const QString& text);
    QString readoutText() const { return readoutText_; }

    /** Temporary status notification displayed in the left slot for `timeoutMs` (0 = sticky). */
    void showMessage(const QString& text, int timeoutMs = 0);
    void clearMessage();
    QString currentDisplayMessage() const;

    void setDocumentInfo(const QString& fileName, int pageNumber1Based, int pageCount,
                         double widthPt, double heightPt);
    void clearDocumentInfo();

    void setCmykDisplayProfile(const QString& profileName, const QString& fullPath, bool isSimple);
    void setPreviewBanner(const QString& text);
    QString previewBannerText() const;
    bool isPreviewBannerVisible() const;

    void setPreviewState(bool showingAfter, bool liveEnabled);
    void setDetailPpi(int ppi);  // <= 0 hides

    ZoomControl* zoomControl() const { return zoomControl_; }

    QString pageInfoText() const;
    QString dimensionsText() const;
    QString cmykProfileText() const;
    QString detailText() const;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    QFrame* makeDivider();
    void refreshReadoutDisplay();
    void updateProofElision();

    QString readoutText_;
    QString tempMessage_;
    QString fullProofText_;
    QTimer messageTimer_;

    QLabel* readoutLabel_ = nullptr;
    QLabel* previewBanner_ = nullptr;
    QLabel* pageLabel_ = nullptr;
    QFrame* pageDivider_ = nullptr;
    QLabel* dimsLabel_ = nullptr;
    QFrame* dimsDivider_ = nullptr;
    QLabel* cmykLabel_ = nullptr;
    QFrame* cmykDivider_ = nullptr;
    QLabel* detailLabel_ = nullptr;
    QFrame* detailDivider_ = nullptr;
    ZoomControl* zoomControl_ = nullptr;
};

}  // namespace librexpress::ui
