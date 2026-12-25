#pragma once

#include "WhitePlate.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QMap>
#include <QPointF>
#include <QRectF>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;

namespace librexpress::ui {

/** Draws the label on a grey checkerboard background with the planned white plate overlay or white alone.
 *  Supports mouse-dragging a solid white box when `setDrawingBox(true)` is active. */
class WhitePlatePreview : public QWidget {
    Q_OBJECT
public:
    WhitePlatePreview(QImage page, QSizeF pagePt, QWidget* parent = nullptr);
    void setPlan(const pdffix::WhitePlatePlan* plan, bool whiteOnly,
                 const std::vector<std::array<double, 4>>& boxesPt);
    void setDrawingBox(bool on);
    bool drawingBox() const { return drawingBox_; }
    QSize sizeHint() const override { return {420, 320}; }
    QSize minimumSizeHint() const override { return {260, 180}; }

signals:
    void boxDrawn(const QRectF& rectPt);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QRectF pageRectOnScreen() const;
    QPointF screenToPage(const QPointF& p) const;

    QImage page_;
    QSizeF pagePt_;
    std::optional<pdffix::WhitePlatePlan> plan_;
    std::vector<std::array<double, 4>> boxes_;
    bool whiteOnly_ = false;
    bool drawingBox_ = false;
    bool dragging_ = false;
    QPointF dragStartPt_;
    QPointF dragEndPt_;
};

/**
 * File > White plate... dialog: shares label-area selection conventions with Step and repeat.
 * Runs planning and writing in the background using the exact same WhitePlatePlan for preview and PDF output.
 */
class WhitePlateDialog : public QDialog {
    Q_OBJECT
public:
    struct Source {
        int pageIndex = 0;
        QSizeF pagePt;
        QImage page;
        std::optional<QRectF> selected;
        std::optional<QRectF> trim;
        std::vector<pdffix::LayoutInk> inks;
        std::function<bool(const QString& ink)> isTechnical;
    };
    using Planner = std::function<bool(const pdffix::WhitePlateOptions& options, const pdffix::CancellationToken& cancel,
                                       const std::function<void(double)>& progress, pdffix::WhitePlatePlan* plan,
                                       std::string* error)>;
    using Writer = std::function<bool(const QString& output, const pdffix::WhitePlateOptions& options,
                                      const pdffix::WhitePlatePlan& plan, const pdffix::CancellationToken& cancel,
                                      const std::function<void(double)>& progress, std::string* error)>;
    using NameChooser = std::function<QString(const pdffix::WhitePlateOptions& options)>;

    WhitePlateDialog(Source source, Planner planner, Writer writer, NameChooser chooser, QWidget* parent = nullptr);
    ~WhitePlateDialog() override;

    pdffix::WhitePlateOptions options() const;
    QString output() const { return output_; }
    void reject() override;

private:
    enum LabelSource { Selected, Trim, Typed };
    void useLabelSource(int source);
    void schedulePlan();
    void startPlan();
    void planFinished();
    void create();
    void writeFinished();
    void addBox(const std::array<double, 4>& box);
    void addNextBarcodeBox();
    void removeSelectedBox();
    void refreshBoxList();
    void loadSettings();
    void saveSettings() const;
    void updateSummary();

    Source source_;
    Planner planner_;
    Writer writer_;
    NameChooser chooser_;

    std::array<double, 4> label_{};  // x, y, w, h in pt
    std::vector<std::array<double, 4>> boxesPt_;
    std::optional<pdffix::WhitePlatePlan> plan_;

    QWidget* settings_ = nullptr;
    QComboBox* labelSource_ = nullptr;
    std::array<QDoubleSpinBox*, 4> labelFields_{};
    QLabel* labelMessage_ = nullptr;
    QDoubleSpinBox* bleed_ = nullptr;
    QComboBox* mode_ = nullptr;
    QLineEdit* inkName_ = nullptr;
    QDoubleSpinBox* shrink_ = nullptr;
    QComboBox* smallParts_ = nullptr;
    QCheckBox* includeWhite_ = nullptr;
    QCheckBox* includeEdgeWhite_ = nullptr;
    QCheckBox* confirmOtherWhite_ = nullptr;
    QCheckBox* whiteOnly_ = nullptr;
    QListWidget* inkList_ = nullptr;
    QListWidget* boxList_ = nullptr;
    std::array<QDoubleSpinBox*, 4> boxFields_{};
    QPushButton* addTypedBox_ = nullptr;
    QPushButton* drawBox_ = nullptr;
    QPushButton* addBarcodeBoxes_ = nullptr;
    QPushButton* removeBox_ = nullptr;
    QPushButton* clearBoxes_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* warnings_ = nullptr;
    QLabel* failure_ = nullptr;
    WhitePlatePreview* preview_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* create_ = nullptr;
    QPushButton* cancelButton_ = nullptr;

    struct Planned {
        bool ok = false;
        pdffix::WhitePlatePlan plan;
        std::string error;
    };
    QFutureWatcher<Planned> planWatcher_;
    pdffix::CancellationSource planCancel_;
    QTimer planTimer_;

    struct Written {
        bool ok = false;
        std::string error;
    };
    QFutureWatcher<Written> writeWatcher_;
    pdffix::CancellationSource writeCancel_;
    std::shared_ptr<std::atomic<double>> done_;
    QTimer progressTimer_;

    QString output_;
    bool closing_ = false;
    bool planPending_ = false;
};

}  // namespace librexpress::ui
