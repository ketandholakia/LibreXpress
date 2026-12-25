#pragma once

#include "BarcodeCheck.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;

namespace librexpress::ui {

/**
 * The barcodes of the page on screen: buttons, the list of codes, and what was measured for the chosen one.
 * Shows only what the window gives it. docs/prepress/BARCODE_CHECK_SPEC.md, section 9.
 */
class BarcodePanel : public QWidget {
    Q_OBJECT
public:
    explicit BarcodePanel(QWidget* parent = nullptr);

    /** What was searched, for example "page 2 (saved file)". */
    void setReport(pdffix::BarcodeReport report, const QString& searched, bool markedArea);
    /** No result. `message` says why; "" shows how to begin. */
    void clearReport(const QString& message = {}, bool isError = false);
    void setRunning(bool running);
    void setProgress(double done);
    /** The mouse marks an area at the moment. */
    void setMarking(bool marking);

    pdffix::BarcodeRules rules() const;
    void setWebRunsDown(bool down);
    void clearExpected();
    /** Position in the report, -1 = none. */
    int currentCode() const;
    QString summary() const;

signals:
    void checkRequested();
    void cancelRequested();
    void markAreaRequested(bool on);
    /** Another code was chosen (`chosenByUser`: go to it), or none. */
    void currentCodeChanged(int code, bool chosenByUser);
    void webDirectionChanged(bool down);

private:
    /** Judges the codes again and fills the list; the chosen code stays chosen. */
    void refill(int current);
    void showDetails();
    void setSummary(const QString& text, const char* icon);

    pdffix::BarcodeReport report_;
    bool haveReport_ = false;
    QPushButton* checkButton_ = nullptr;
    QPushButton* markButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
    QLineEdit* expected_ = nullptr;
    QComboBox* web_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* summaryIcon_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* detailsCaption_ = nullptr;
    QListWidget* codes_ = nullptr;
    QListWidget* details_ = nullptr;
};

}  // namespace librexpress::ui
