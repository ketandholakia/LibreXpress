#pragma once

#include "StepRepeat.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QMap>
#include <QRectF>
#include <QTimer>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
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
    void show(const QRectF& labelPt, const pdffix::StepRepeatPlan* plan, int rotation, double bleedPt,
              const std::vector<pdffix::LayoutInk>& inks = {});
    /** Stage 2a: per-label artwork and own geometry for copies with labelIndex > 0. */
    struct ExtraLabelPreview {
        QImage page;
        QSizeF pagePt;
        QRectF labelPt;
    };
    void setExtraLabels(const std::vector<ExtraLabelPreview>& labels) { extraLabels_ = labels; }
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
    std::vector<pdffix::LayoutInk> inks_;
    std::vector<ExtraLabelPreview> extraLabels_;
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
        std::string inputPath;
        QSizeF pagePt;
        QImage page;
        /** In points from the visible page's top-left. */
        std::optional<QRectF> selected;
        std::optional<QRectF> trim;
        /** Below 1: LibreXpress has already made this page shorter for a flexo plate. */
        double heightFactor = 1;
        /** The inks that print in the label. Runs on a worker thread. */
        std::function<bool(const pdffix::StepRepeatOptions& options, const pdffix::CancellationToken& cancel,
                           std::vector<pdffix::LayoutInk>* inks, std::string* error)> findInks;
        /** Optional Stage 2a multi-label ink discovery with warnings. */
        std::function<bool(const pdffix::StepRepeatOptions& options, const pdffix::CancellationToken& cancel,
                           pdffix::LayoutInksReport* report, std::string* error)> findMultiInks;
        /** Optional file picker for adding another label PDF. */
        std::function<QString()> chooseLabelFile;
        /** Optional inspector for an added label PDF/page (size, TrimBox, page count, thumbnail). */
        struct LabelFileInfo {
            int pageCount = 1;
            QSizeF pagePt;
            std::optional<QRectF> trimPt;
            QImage thumbnail;
        };
        std::function<bool(const std::string& path, int pageIndex, LabelFileInfo* out, std::string* error)> inspectLabel;
        /** Optional stat of the open input file (label 1) to detect edits on disk. */
        std::optional<pdffix::pexport::FileStat> expectedStat;
        /** A cut line or another ink that is not printed. */
        std::function<bool(const QString& ink)> isTechnical;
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
    QWidget* createExtras();
    /** Without marks and distortion. */
    pdffix::StepRepeatOptions layoutOptions() const;
    pdffix::LayoutMarkOptions markOptions() const;
    double heightFactor() const;
    void findInks();
    void inksFound();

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

    QGroupBox* marks_ = nullptr;
    QCheckBox* registers_ = nullptr;
    QDoubleSpinBox* registerSize_ = nullptr;
    QDoubleSpinBox* registerLine_ = nullptr;
    QComboBox* registerCount_ = nullptr;
    QCheckBox* names_ = nullptr;
    QDoubleSpinBox* letterHeight_ = nullptr;
    QCheckBox* patches_ = nullptr;
    QDoubleSpinBox* patchSize_ = nullptr;
    QLineEdit* tints_ = nullptr;
    QLineEdit* text_ = nullptr;
    QComboBox* textInk_ = nullptr;
    QListWidget* inkList_ = nullptr;
    QLabel* marksMessage_ = nullptr;
    QGroupBox* distortion_ = nullptr;
    QComboBox* distortionKind_ = nullptr;
    QDoubleSpinBox* percent_ = nullptr;
    QDoubleSpinBox* k_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QDoubleSpinBox* base_ = nullptr;
    QLabel* distortionMessage_ = nullptr;
    QLabel* summary_ = nullptr;
    StepRepeatPreview* pagePreview_ = nullptr;
    StepRepeatPreview* layoutPreview_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* failure_ = nullptr;
    QPushButton* create_ = nullptr;
    QPushButton* cancelButton_ = nullptr;

    enum class ExtraAreaMode { SamePosition = 0, TrimBox = 1, Typed = 2 };
    struct ExtraLabelEntry {
        std::string path;
        int pageIndex = 0;
        int pageCount = 1;
        ExtraAreaMode areaMode = ExtraAreaMode::SamePosition;
        QSizeF pagePt;
        std::optional<QRectF> trimPt;
        std::array<double, 4> typedPt = {0, 0, 0, 0};  // x, y, w, h
        std::optional<pdffix::pexport::FileStat> expectedStat;
        QImage thumbnail;
        std::string inspectError;
    };
    QListWidget* labelList_ = nullptr;
    QPushButton* addLabelButton_ = nullptr;
    QPushButton* removeLabelButton_ = nullptr;
    QSpinBox* labelPageSpin_ = nullptr;
    QComboBox* labelAreaMode_ = nullptr;
    std::array<QDoubleSpinBox*, 4> labelTypedFields_{};
    QWidget* labelTypedWidget_ = nullptr;
    QComboBox* placementMode_ = nullptr;
    QLineEdit* positionEdit_ = nullptr;
    QLabel* multiLabelWarnings_ = nullptr;
    std::vector<ExtraLabelEntry> extraLabels_;
    QString lastAddError_;
    void refreshLabelList();
    void syncExtraLabelControls();
    void addExtraLabel();
    void removeExtraLabel();
    bool inspectExtraEntry(ExtraLabelEntry* entry);

    struct FoundInks {
        std::array<double, 5> area{};  // label and bleed that were looked at
        std::vector<std::string> labelsKey;
        std::vector<pdffix::LayoutInk> inks;
        std::vector<pdffix::LayoutInkInfo> inkInfos;
        std::vector<std::string> warnings;
        std::string error;
    };
    QFutureWatcher<FoundInks> inkWatcher_;
    pdffix::CancellationSource inkCancel_;
    QTimer inkTimer_;
    std::optional<FoundInks> found_;
    QMap<QString, bool> inkChoices_;  // what the user switched, by ink name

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
