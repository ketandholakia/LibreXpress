#pragma once

#include "InkMerge.h"

#include <QColor>
#include <QDialog>
#include <QFuture>

#include <functional>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;

namespace librexpress::ui {

/**
 * Chooses the ink that receives another ink's artwork. Every choice is checked on all pages in the
 * background; Merge stays off until a check finds nothing in the way.
 */
class MergeInkDialog : public QDialog {
    Q_OBJECT
public:
    struct Ink {
        QString name;
        QColor colour;  // invalid when the PDF does not say how the ink looks
    };
    struct Check {
        bool ok = false;
        std::string error;
        pdffix::InkMergeReport report;
    };
    /** Runs on a worker thread. */
    using Checker = std::function<Check(const std::string& target, const pdffix::CancellationToken& cancel)>;

    MergeInkDialog(Ink source, std::vector<Ink> targets, Checker checker, QWidget* parent = nullptr);
    ~MergeInkDialog() override;

    QString target() const;

private:
    void startCheck();
    void showCheck(const Check& check);
    void fitHeight();

    Ink source_;
    std::vector<Ink> targets_;
    Checker checker_;
    QComboBox* targetCombo_ = nullptr;
    QLabel* sentence_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* blockers_ = nullptr;
    QPushButton* merge_ = nullptr;
    pdffix::CancellationSource cancel_;
    std::vector<QFuture<Check>> running_;
    int generation_ = 0;
};

}  // namespace librexpress::ui
