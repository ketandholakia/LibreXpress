#pragma once

#include "StepRepeat.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QRectF>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;

namespace librexpress::ui {

/** Draws the original page with the label area, or the layout. It shows a plan and calculates nothing. */
class StepRepeatPreview : public QWidget {
public:
    enum class Kind { Page, Layout };
    StepRepeatPreview(Kind kind, QImage page, QSizeF pagePt, QWidget* parent = nullptr);
    /** `plan` can be null: then there is no layout to show. */
    void show(const QRectF& labelPt, const pdffix::StepRepeatPlan* plan, int rotation, double bleedPt);
    QSize sizeHint() const override { return {420, 260}; }
    QSize minimumSizeHint() const override { return {240, 130}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void paintPage(QPainter& painter);
    void paintLayout(QPainter& painter);

    Kind kind_;
    QImage page_;
    QSizeF pagePt_;
    QRectF label_;
    std::optional<pdffix::StepRepeatPlan> plan_;
    int rotation_ = 0;
    double bleed_ = 0;
};

/**
 * Settings and preview of a layout. Create PDF asks for a file name and writes in the background; the window
 * closes when the file is written and checked, and stays open with the reason when it is not.
 */
class StepRepeatDialog : public QDialog {
    Q_OBJECT
public:
    struct Source {
        int pageIndex = 0;
        QSizeF pagePt;
        QImage page;
        /** In points from the visible page's top-left. */
        std::optional<QRectF> selected;
        std::optional<QRectF> trim;
    };
    /** Runs on a worker thread. False with the reason in `error`. */
    using Writer = std::function<bool(const QString& output, const pdffix::StepRepeatOptions& options,
                                      const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                      std::string* error)>;
    /** Asks for the new file's name. "" = the user changed their mind. */
    using NameChooser = std::function<QString(const pdffix::StepRepeatOptions& options)>;

    StepRepeatDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent = nullptr);
    ~StepRepeatDialog() override;

    pdffix::StepRepeatOptions options() const;
    /** The file that was written. */
    QString output() const { return output_; }
    void reject() override;

private:
    enum LabelSource { Selected, Trim, Typed };
    void useLabelSource(int source);
    void refresh();
    void create();
    void finished();
    void loadSettings();
    void saveSettings() const;
    double aroundPt() const;

    Source source_;
    Writer writer_;
    NameChooser chooser_;
    std::array<double, 4> label_{};  // left, top, width, height in points; exact, unlike the fields
    QWidget* settings_ = nullptr;
    QComboBox* labelSource_ = nullptr;
    std::array<QDoubleSpinBox*, 4> labelFields_{};
    QLabel* labelMessage_ = nullptr;
    QSpinBox* columns_ = nullptr;
    QSpinBox* rows_ = nullptr;
    QDoubleSpinBox* gapAcross_ = nullptr;
    QComboBox* aroundKind_ = nullptr;
    QDoubleSpinBox* around_ = nullptr;
    QDoubleSpinBox* margin_ = nullptr;
    QDoubleSpinBox* bleed_ = nullptr;
    QComboBox* rotation_ = nullptr;
    QLabel* layoutMessage_ = nullptr;
    QLabel* summary_ = nullptr;
    StepRepeatPreview* pagePreview_ = nullptr;
    StepRepeatPreview* layoutPreview_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* failure_ = nullptr;
    QPushButton* create_ = nullptr;
    QPushButton* cancelButton_ = nullptr;

    struct Written {
        bool ok = false;
        std::string error;
    };
    QFutureWatcher<Written> watcher_;
    pdffix::CancellationSource cancel_;
    std::shared_ptr<std::atomic<double>> done_;
    QTimer progressTimer_;
    QString output_;
    bool closing_ = false;
};

}  // namespace librexpress::ui
