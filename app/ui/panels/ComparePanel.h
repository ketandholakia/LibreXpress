#pragma once

#include "PdfCompare.h"

#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace librexpress::ui {

/**
 * The result of comparing the open PDF with a reference: a summary, the pages, and their differences.
 * Presentation only; the window runs the comparison and owns the report.
 */
class ComparePanel : public QWidget {
    Q_OBJECT
public:
    explicit ComparePanel(QWidget* parent = nullptr);

    /** The window's own actions, so buttons, menu and shortcuts always agree. */
    void setActions(QAction* choose, QAction* showReference, QAction* previous, QAction* next);

    bool allPages() const;
    int allowedLevels() const;

    /** "" = no comparison. */
    void setReference(const QString& path);
    void setRunning(bool running);
    void setProgress(double done);
    /** The report must stay alive until the next call; null shows `message` instead. */
    void setReport(const pdffix::PdfCompareReport* report, const QString& message = {});
    /** One of the PDFs was saved after the comparison. */
    void setStale(bool stale);
    /** Selects an area in the list; `page` counts within the report. */
    void setCurrentArea(int page, int area);

    QString summary() const;

signals:
    void compareAgainRequested();
    void cancelRequested();
    void closeRequested();
    void areaActivated(int page, int area);
    void pageActivated(int page);

private:
    void fillPage(QTreeWidgetItem* item);
    void onItemSelected(QTreeWidgetItem* item);
    void updateState();
    QString summaryText() const;

    const pdffix::PdfCompareReport* report_ = nullptr;
    QString referencePath_;
    QString message_;
    bool running_ = false;
    bool stale_ = false;
    bool selecting_ = false;
    int areaCount_ = 0;

    QLabel* intro_ = nullptr;
    QLabel* reference_ = nullptr;
    QPushButton* chooseButton_ = nullptr;
    QComboBox* pagesCombo_ = nullptr;
    QComboBox* levelsCombo_ = nullptr;
    QPushButton* againButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    QPushButton* cancelButton_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* details_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QWidget* filler_ = nullptr;
    QPushButton* showButton_ = nullptr;
    QPushButton* previousButton_ = nullptr;
    QPushButton* nextButton_ = nullptr;
    QLabel* position_ = nullptr;
};

}  // namespace librexpress::ui
