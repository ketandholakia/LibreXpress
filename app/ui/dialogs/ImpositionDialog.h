#pragma once

#include "Imposition.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QMap>
#include <QTimer>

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
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;

namespace librexpress::ui {

/** One sheet as it will be written: pages with their numbers, bleed, crop marks, folds and the gripper. */
class ImpositionPreview : public QWidget {
    Q_OBJECT
public:
    explicit ImpositionPreview(const std::vector<pdffix::ImpositionPage>* document, QWidget* parent = nullptr);
    void setPlan(const std::optional<pdffix::ImpositionPlan>& plan, const pdffix::ImpositionOptions& options);
    void setSheet(int sheet);
    void setThumbnail(int page, const QImage& image);
    QImage thumbnail(int page) const { return thumbnails_.value(page); }
    QSize sizeHint() const override { return {520, 420}; }
    QSize minimumSizeHint() const override { return {280, 200}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    const std::vector<pdffix::ImpositionPage>* document_;
    std::optional<pdffix::ImpositionPlan> plan_;
    pdffix::ImpositionOptions options_;
    int sheet_ = 0;
    QMap<int, QImage> thumbnails_;
};

/** File > Imposition... (docs/prepress/IMPOSITION_SPEC.md). Writes in the background. */
class ImpositionDialog : public QDialog {
    Q_OBJECT
public:
    struct Source {
        std::vector<pdffix::ImpositionPage> pages;
        /** The visible page as a small picture. Called on another thread, one at a time. Optional. */
        std::function<QImage(int page)> thumbnail;
    };
    using Writer = std::function<bool(const QString& output, const pdffix::ImpositionOptions& options,
                                      const pdffix::CancellationToken& cancel, const std::function<void(double)>& progress,
                                      std::string* error)>;
    /** Asks for the new file's name; empty = not now. */
    using NameChooser = std::function<QString(const pdffix::ImpositionOptions& options)>;

    ImpositionDialog(Source source, Writer writer, NameChooser chooser, QWidget* parent = nullptr);
    ~ImpositionDialog() override;

    QString output() const { return output_; }
    void reject() override;

private:
    /** False when the page list cannot be read. */
    bool readOptions(pdffix::ImpositionOptions* options, std::string* error) const;
    QDoubleSpinBox* length(QFormLayout* form, const QString& label, const char* name, double value, double largest, double step = 1);
    void replan();
    void showSheet(int sheet);
    /** How to print this file on both sides. Empty for one side. */
    QString printingHint(const pdffix::ImpositionOptions& options) const;
    void nextThumbnail();
    void create();
    void writeFinished();
    void loadSettings();
    void saveSettings() const;
    QList<QPair<QString, QDoubleSpinBox*>> storedLengths() const;

    Source source_;
    Writer writer_;
    NameChooser chooser_;
    std::optional<pdffix::ImpositionPlan> plan_;
    int sheet_ = 0;

    QWidget* settings_ = nullptr;
    QLineEdit* pages_ = nullptr;
    QComboBox* preset_ = nullptr;
    QDoubleSpinBox *sheetWidth_ = nullptr, *sheetHeight_ = nullptr, *margin_ = nullptr, *gripper_ = nullptr;
    QSpinBox *columns_ = nullptr, *rows_ = nullptr;
    QDoubleSpinBox *gutterAcross_ = nullptr, *gutterDown_ = nullptr, *bleed_ = nullptr;
    QCheckBox* ownCell_ = nullptr;
    QDoubleSpinBox *cellWidth_ = nullptr, *cellHeight_ = nullptr;
    QComboBox *order_ = nullptr, *sides_ = nullptr;
    QComboBox *scaling_ = nullptr, *rotation_ = nullptr, *alternate_ = nullptr;
    QGroupBox* marks_ = nullptr;
    QDoubleSpinBox *markLength_ = nullptr, *markOffset_ = nullptr, *markLine_ = nullptr;

    ImpositionPreview* preview_ = nullptr;
    QPushButton *previous_ = nullptr, *next_ = nullptr, *create_ = nullptr, *cancelButton_ = nullptr;
    QLabel *sheetLabel_ = nullptr, *summary_ = nullptr, *printing_ = nullptr, *notes_ = nullptr, *failure_ = nullptr;
    QProgressBar* progress_ = nullptr;

    struct Written {
        bool ok = false;
        std::string error;
    };
    QFutureWatcher<Written> writeWatcher_;
    QFutureWatcher<QImage> thumbnailWatcher_;
    int thumbnailPage_ = -1;
    /** Until the result has arrived here. QFutureWatcher::isRunning() is false a moment earlier. */
    bool drawing_ = false, writing_ = false;
    QMap<int, bool> thumbnailDone_;
    QTimer progressTimer_;
    std::shared_ptr<std::atomic<double>> done_;
    pdffix::CancellationSource cancel_;
    bool closing_ = false;
    QString output_;
};

}  // namespace librexpress::ui
