#pragma once

#include "GangLayout.h"
#include "LabelArea.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QStringList>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace librexpress::ui {

/** The planned layout, one colour for each label. */
class GangLayoutPreview : public QWidget {
    Q_OBJECT
public:
    struct Art {
        QImage page;
        QSizeF pagePt;
        QRectF labelPt;
    };
    explicit GangLayoutPreview(QWidget* parent = nullptr);
    void setPlan(const std::optional<pdffix::GangPlan>& plan, std::vector<Art> art, double bleedPt);
    static QColor colourOf(int label);
    QSize sizeHint() const override { return {520, 360}; }
    QSize minimumSizeHint() const override { return {280, 160}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::optional<pdffix::GangPlan> plan_;
    std::vector<Art> art_;
    double bleed_ = 0;
};

/**
 * File > Gang labels... (docs/prepress/GANG_LAYOUT_SPEC.md). Plans and writes in the background. The file is
 * written from the same settings as the plan that is shown.
 */
class GangLayoutDialog : public QDialog {
    Q_OBJECT
public:
    struct Source {
        std::string inputPath;
        int pageIndex = 0;
        std::optional<pdffix::pexport::FileStat> expectedStat;
        /** In points from the visible page's top-left. */
        std::optional<QRectF> selected;
        std::function<bool(const std::string& path, int page, LabelFileInfo* out, std::string* error)> inspect;
        /** Optional. */
        std::function<QStringList()> chooseFiles;
        /** The inks of the labels, for the marks. Runs on a worker thread. */
        std::function<bool(const pdffix::GangOptions& options, const pdffix::CancellationToken& cancel,
                           pdffix::LayoutInksReport* report, std::string* error)> findInks;
        /** A cut line or another ink that is not printed. */
        std::function<bool(const QString& ink)> isTechnical;
    };
    using Writer = std::function<bool(const QString& output, const pdffix::GangOptions& options,
                                      const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                      std::string* error)>;
    /** Asks for the new file's name; empty = not now. */
    using NameChooser = std::function<QString()>;

    GangLayoutDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent = nullptr);
    ~GangLayoutDialog() override;

    QString output() const { return output_; }
    /** The plan that is shown; empty while it is being made or when there is none. */
    const std::optional<pdffix::GangPlan>& plan() const { return plan_; }
    /** The settings of that plan. */
    const pdffix::GangOptions& plannedOptions() const { return planned_; }
    /** What the press needs, as plain text. Empty without a plan. */
    QString summaryText() const;
    void addFile(const QString& path);
    void reject() override;

private:
    enum AreaMode { WholePage, TrimBox, Selected, Typed };
    struct Row {
        std::string path;
        int pageIndex = 0;
        LabelFileInfo info;
        AreaMode mode = WholePage;
        QRectF typed;
        long long quantity = 1000;
        int rotation = 0;
        bool mayTurn = true;
        std::optional<pdffix::pexport::FileStat> stat;
    };
    struct Planned {
        int generation = 0;
        bool ok = false;
        std::string error;
        pdffix::GangPlan plan;
        pdffix::GangOptions options;
        std::string inksKey;
        std::vector<pdffix::LayoutInk> inks;
        std::vector<std::string> warnings;
    };

    QRectF areaOf(const Row& row) const;
    bool readOptions(pdffix::GangOptions* options, std::string* error) const;
    QDoubleSpinBox* length(QFormLayout* form, const QString& label, const char* name, double value, double largest, double step = 1);
    void addRow(Row row);
    void fillTable();
    void showResults();
    void syncEditor();
    void removeRow();
    void duplicateRow();
    void changed();
    void startPlan();
    void planFinished();
    void updateAvailability();
    void create();
    void writeFinished();
    void loadSettings();
    void saveSettings() const;
    QList<QPair<QString, QDoubleSpinBox*>> storedLengths() const;

    Source source_;
    Writer writer_;
    NameChooser chooser_;
    std::vector<Row> rows_;
    std::optional<pdffix::GangPlan> plan_;
    pdffix::GangOptions planned_;
    std::string inksKey_;
    std::vector<pdffix::LayoutInk> inks_;
    int generation_ = 0;

    QWidget* settings_ = nullptr;
    QWidget* labels_ = nullptr;
    QTableWidget* table_ = nullptr;
    QPushButton *add_ = nullptr, *duplicate_ = nullptr, *remove_ = nullptr;
    QSpinBox* page_ = nullptr;
    QComboBox* area_ = nullptr;
    std::array<QDoubleSpinBox*, 4> fields_{};
    QComboBox *cutting_ = nullptr, *material_ = nullptr;
    QPlainTextEdit* media_ = nullptr;
    QDoubleSpinBox *gapAcross_ = nullptr, *gapAround_ = nullptr, *side_ = nullptr, *bleed_ = nullptr;
    QDoubleSpinBox *end_ = nullptr, *gripper_ = nullptr, *height_ = nullptr;
    QGroupBox *marks_ = nullptr, *cropMarks_ = nullptr;
    QCheckBox *registers_ = nullptr, *names_ = nullptr, *patches_ = nullptr;
    QDoubleSpinBox *cropLength_ = nullptr, *cropOffset_ = nullptr, *cropLine_ = nullptr;

    GangLayoutPreview* preview_ = nullptr;
    QLabel *summary_ = nullptr, *notes_ = nullptr, *failure_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton *create_ = nullptr, *cancelButton_ = nullptr;

    struct Written {
        bool ok = false;
        std::string error;
    };
    QFutureWatcher<Planned> planWatcher_;
    QFutureWatcher<Written> writeWatcher_;
    QTimer planTimer_, progressTimer_;
    bool planning_ = false, writing_ = false, closing_ = false;
    std::shared_ptr<std::atomic<double>> done_;
    pdffix::CancellationSource planCancel_, cancel_;
    QString output_;
};

}  // namespace librexpress::ui
