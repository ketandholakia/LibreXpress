// Offscreen UI test for CropPagesDialog (docs/prepress/CROP_PAGES_SPEC.md section 8).
#include "ui/dialogs/CropPagesDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using librexpress::ui::CropPagesDialog;

int failures = 0;

void check(bool ok, const char* expr, int line) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL crop_pages_ui_test line %d: %s\n", line, expr);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

template <class T>
T* find(QWidget* root, const char* name) {
    auto* w = root->findChild<T*>(QString::fromLatin1(name));
    if (!w) {
        ++failures;
        std::fprintf(stderr, "FAIL crop_pages_ui_test: missing widget %s\n", name);
    }
    return w;
}

pdffix::PageGeometry makePageGeom(float w, float h) {
    pdffix::PageGeometry g;
    g.available = true;
    g.cropWidthPt = w;
    g.cropHeightPt = h;
    g.media[0] = 0.f;
    g.media[1] = 0.f;
    g.media[2] = w;
    g.media[3] = h;
    g.crop[0] = 0.f;
    g.crop[1] = 0.f;
    g.crop[2] = w;
    g.crop[3] = h;
    return g;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    std::vector<pdffix::PageGeometry> geoms = {
        makePageGeom(595.28f, 841.89f),  // A4
        makePageGeom(595.28f, 841.89f),
        makePageGeom(595.28f, 841.89f),
        makePageGeom(595.28f, 841.89f),
    };

    CropPagesDialog dialog(4, 0, geoms);
    dialog.show();
    app.processEvents();

    // Required fields exist and defaults match spec.
    auto* unitCombo = find<QComboBox>(&dialog, "cropUnitCombo");
    auto* applyBox = find<QComboBox>(&dialog, "cropApplyToBoxCombo");
    auto* topSpin = find<QDoubleSpinBox>(&dialog, "cropTopSpin");
    auto* bottomSpin = find<QDoubleSpinBox>(&dialog, "cropBottomSpin");
    auto* leftSpin = find<QDoubleSpinBox>(&dialog, "cropLeftSpin");
    auto* rightSpin = find<QDoubleSpinBox>(&dialog, "cropRightSpin");
    auto* constrain = find<QCheckBox>(&dialog, "cropConstrainCheck");
    auto* zeroBtn = find<QPushButton>(&dialog, "cropSetZeroButton");
    auto* revertBtn = find<QPushButton>(&dialog, "cropRevertButton");
    auto* allRadio = find<QRadioButton>(&dialog, "cropAllPagesRadio");
    auto* rangeRadio = find<QRadioButton>(&dialog, "cropRangePagesRadio");
    auto* fromSpin = find<QSpinBox>(&dialog, "cropFromSpin");
    auto* toSpin = find<QSpinBox>(&dialog, "cropToSpin");
    auto* evenOdd = find<QComboBox>(&dialog, "cropEvenOddCombo");
    auto* preview = find<QWidget>(&dialog, "cropPreview");
    auto* sizeLabel = find<QLabel>(&dialog, "cropSizeLabel");
    auto* errorLabel = find<QLabel>(&dialog, "cropErrorLabel");
    auto* okBtn = find<QPushButton>(&dialog, "cropOkButton");

    if (failures > 0) return 1;

    CHECK(dialog.unit() == CropPagesDialog::Unit::Millimetres);
    CHECK(applyBox->currentText() == QStringLiteral("CropBox"));
    CHECK(!applyBox->isEnabled());
    CHECK(allRadio->isChecked());
    CHECK(dialog.selectedPageIndices().size() == 4);
    CHECK(preview != nullptr);
    CHECK(sizeLabel->text().contains(QStringLiteral("Cropped page size:")));
    CHECK(sizeLabel->text().contains(QStringLiteral("mm")));
    CHECK(okBtn->isEnabled());
    CHECK(errorLabel->isHidden());

    // Constrain Proportions mirrors edited value to all four margins.
    constrain->setChecked(true);
    topSpin->setValue(10.0);
    CHECK(std::fabs(bottomSpin->value() - 10.0) < 0.001);
    CHECK(std::fabs(leftSpin->value() - 10.0) < 0.001);
    CHECK(std::fabs(rightSpin->value() - 10.0) < 0.001);

    // Constrain Proportions keeps the ratios between margins (scales the others).
    constrain->setChecked(false);
    topSpin->setValue(10.0);
    bottomSpin->setValue(20.0);
    leftSpin->setValue(0.0);
    rightSpin->setValue(5.0);
    constrain->setChecked(true);
    CHECK(std::fabs(topSpin->value() - 10.0) < 0.001);  // turning the lock on changes nothing
    CHECK(std::fabs(bottomSpin->value() - 20.0) < 0.001);
    CHECK(std::fabs(rightSpin->value() - 5.0) < 0.001);
    topSpin->setValue(20.0);  // factor 2: bottom 40, left stays 0 (0 x 2), right 10
    CHECK(std::fabs(bottomSpin->value() - 40.0) < 0.001);
    CHECK(std::fabs(leftSpin->value() - 0.0) < 0.001);
    CHECK(std::fabs(rightSpin->value() - 10.0) < 0.001);
    // Restore all four to 10 mm for the unit checks below.
    constrain->setChecked(false);
    topSpin->setValue(10.0);
    bottomSpin->setValue(10.0);
    leftSpin->setValue(10.0);
    rightSpin->setValue(10.0);
    constrain->setChecked(true);

    // Switching units to inches preserves physical value and updates readout.
    unitCombo->setCurrentIndex(1);
    CHECK(dialog.unit() == CropPagesDialog::Unit::Inches);
    CHECK(sizeLabel->text().contains(QStringLiteral("in")));
    CHECK(std::fabs(topSpin->value() - (10.0 / 25.4)) < 0.002);

    // Set To Zero resets all margins.
    zeroBtn->click();
    CHECK(topSpin->value() == 0.0 && bottomSpin->value() == 0.0 &&
          leftSpin->value() == 0.0 && rightSpin->value() == 0.0);

    // Revert To Selection restores initial baseline (0).
    topSpin->setValue(1.0);
    revertBtn->click();
    CHECK(topSpin->value() == 0.0);

    // Outside MediaBox (negative margin) disables OK and shows error.
    constrain->setChecked(false);
    leftSpin->setValue(-0.5);
    CHECK(!dialog.isValid());
    CHECK(!okBtn->isEnabled());
    CHECK(!errorLabel->isHidden());
    CHECK(dialog.validationMessage().contains(QStringLiteral("MediaBox")));

    // Empty page selection (From 2 To 2 with Odd only) disables OK.
    zeroBtn->click();
    rangeRadio->setChecked(true);
    fromSpin->setValue(2);
    toSpin->setValue(2);
    evenOdd->setCurrentIndex(2);  // Odd Pages Only
    CHECK(dialog.selectedPageIndices().empty());
    CHECK(!dialog.isValid());
    CHECK(!okBtn->isEnabled());

    // Valid range selection with Even Only selects page index 1 (page 2).
    evenOdd->setCurrentIndex(1);  // Even Pages Only
    CHECK(dialog.selectedPageIndices().size() == 1);
    CHECK(dialog.selectedPageIndices()[0] == 1);
    CHECK(dialog.isValid());
    CHECK(okBtn->isEnabled());

    if (failures > 0) {
        std::fprintf(stderr, "crop_pages_ui_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("crop_pages_ui_test: PASSED\n");
    return 0;
}
