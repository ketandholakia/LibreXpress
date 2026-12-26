#pragma once

#include "Trapping.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QMap>
#include <QSizeF>
#include <QTimer>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QTableWidget;

namespace librexpress::ui {

/** Preview canvas for File > Trapping...: draws traps in a strong highlight colour and marks skipped edges. */
class TrappingPreview : public QWidget {
    Q_OBJECT
public:
    TrappingPreview(QImage page, QSizeF pagePt, QWidget* parent = nullptr);
    void setPlan(const pdffix::TrappingPlan* plan);
    QSize sizeHint() const override { return {440, 340}; }
    QSize minimumSizeHint() const override { return {260, 180}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QImage page_;
    QSizeF pagePt_;
    std::optional<pdffix::TrappingPlan> plan_;
};

/**
 * File > Trapping... dialog (docs/prepress/TRAPPING_SPEC.md section 7).
 * Shows trap width, excluded/enabled inks, detected colour pairs with direction overrides,
 * and a live preview. Runs planning and writing in the background.
 */
class TrappingDialog : public QDialog {
    Q_OBJECT
public:
    struct Source {
        int pageIndex = 0;
        QSizeF pagePt;
        QImage page;
        std::vector<pdffix::LayoutInk> inks;
        std::function<bool(const QString& ink)> isTechnical;
    };
    using Planner = std::function<bool(const pdffix::TrappingOptions& options, const pdffix::CancellationToken& cancel,
                                       const std::function<void(double)>& progress, pdffix::TrappingPlan* plan,
                                       std::string* error)>;
    using Writer = std::function<bool(const QString& output, const pdffix::TrappingOptions& options,
                                      const pdffix::TrappingPlan& plan, const pdffix::CancellationToken& cancel,
                                      const std::function<void(double)>& progress, std::string* error)>;
    using NameChooser = std::function<QString(const pdffix::TrappingOptions& options)>;

    TrappingDialog(Source source, Planner planner, Writer writer, NameChooser chooser, QWidget* parent = nullptr);
    ~TrappingDialog() override;

    pdffix::TrappingOptions options() const;
    QString output() const { return output_; }
    void reject() override;

private:
    void schedulePlan();
    void startPlan();
    void planFinished();
    void updatePairsTable();
    void updateSummary();
    void create();
    void writeFinished();
    void loadSettings();
    void saveSettings() const;

    Source source_;
    Planner planner_;
    Writer writer_;
    NameChooser chooser_;

    std::map<std::string, pdffix::TrapDirection> pairOverrides_;
    std::optional<pdffix::TrappingPlan> plan_;

    QWidget* settings_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QListWidget* inkList_ = nullptr;
    QTableWidget* pairsTable_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* warnings_ = nullptr;
    QLabel* failure_ = nullptr;
    TrappingPreview* preview_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* create_ = nullptr;
    QPushButton* cancelButton_ = nullptr;

    QTimer planTimer_;
    QTimer progressTimer_;
    std::shared_ptr<std::atomic<double>> done_;
    pdffix::CancellationSource planCancel_;
    pdffix::CancellationSource writeCancel_;
    bool planPending_ = false;
    bool closing_ = false;
    QString output_;

    struct Planned {
        bool ok = false;
        pdffix::TrappingPlan plan;
        std::string error;
    };
    struct Written {
        bool ok = false;
        std::string error;
    };
    QFutureWatcher<Planned> planWatcher_;
    QFutureWatcher<Written> writeWatcher_;
};

}  // namespace librexpress::ui
