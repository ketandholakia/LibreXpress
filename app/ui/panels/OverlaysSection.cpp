#include "ui/panels/OverlaysSection.h"

#include "ui/theme/OverlayColors.h"
#include "ui/widgets/SectionHeader.h"

#include <QCheckBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace librexpress::ui {

namespace {

// Compact color key chip drawn from the existing OverlayColors constants.
class ColorKey : public QWidget {
public:
    explicit ColorKey(const QColor& color, QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(10, 10);
        color_ = color;
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(color_);
        p.drawEllipse(rect());
    }

private:
    QColor color_;
};

}  // namespace

OverlaysSection::OverlaysSection(QWidget* parent) : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(4);

    auto* header = new SectionHeader(tr("Page overlays"), this);
    rootLayout->addWidget(header);

    // Full box names with color keys, in a 2-column grid to stay usable at 260 px.
    static const struct {
        const char* objectName;
        const char* fullName;
        QColor color;
    } boxes[5] = {
        {"boxMedia", "MediaBox", overlay_colors::kMediaBox},
        {"boxCrop", "CropBox", overlay_colors::kCropBox},
        {"boxBleed", "BleedBox", overlay_colors::kBleedBox},
        {"boxTrim", "TrimBox", overlay_colors::kTrimBox},
        {"boxArt", "ArtBox", overlay_colors::kArtBox},
    };

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(3);
    for (int i = 0; i < 5; ++i) {
        auto* check = new QCheckBox(tr(boxes[i].fullName), this);
        check->setObjectName(QLatin1String(boxes[i].objectName));
        check->setToolTip(tr("%1 (use Fit to window to see boxes outside CropBox)")
                              .arg(QLatin1String(boxes[i].fullName)));
        check->setChecked(i == 3);
        auto* row = new QWidget(this);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(5);
        rowLayout->addWidget(new ColorKey(boxes[i].color, row));
        rowLayout->addWidget(check, 1);
        grid->addWidget(row, i / 2, i % 2);
        boxChecks_[i] = check;
        connect(check, &QCheckBox::toggled, this, &OverlaysSection::overlayToggled);
    }
    rootLayout->addLayout(grid);

    auto addOverlayCheck = [&](const QString& label, const char* objName, QColor keyColor,
                               const QString& tooltip, bool withKey) {
        auto* check = new QCheckBox(label, this);
        check->setObjectName(QLatin1String(objName));
        check->setToolTip(tooltip);
        if (withKey) {
            auto* row = new QWidget(this);
            auto* rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(5);
            rowLayout->addWidget(new ColorKey(keyColor, row));
            rowLayout->addWidget(check, 1);
            rootLayout->addWidget(row);
        } else {
            rootLayout->addWidget(check);
        }
        connect(check, &QCheckBox::toggled, this, &OverlaysSection::overlayToggled);
        return check;
    };

    safeCheck_ = addOverlayCheck(tr("Safe margin"), "safeMargin", overlay_colors::kSafeMargin,
                                 tr("Insets the TrimBox by the profile's safe margin"),
                                 true);
    dielineCheck_ =
        addOverlayCheck(tr("Highlight die-line spot"), "dielineHighlight",
                        overlay_colors::kTechnicalSpot,
                        tr("Outlines objects filled with a technical die-line spot color"), true);
    wireframeCheck_ = addOverlayCheck(
        tr("Wireframe (no fills or images)"), "wireframe", QColor(),
        tr("Preview paths, text and shading outlines without fill or image pixels"), false);

    editBoxesButton_ = new QPushButton(tr("Edit page boxes..."), this);
    editBoxesButton_->setToolTip(
        tr("Edit TrimBox, BleedBox and ArtBox in millimetres; writes a new PDF only"));
    rootLayout->addWidget(editBoxesButton_);
    connect(editBoxesButton_, &QPushButton::clicked, this,
            &OverlaysSection::editPageBoxesRequested);

    cropPagesButton_ = new QPushButton(tr("Crop Pages..."), this);
    cropPagesButton_->setObjectName(QStringLiteral("cropPagesButton"));
    cropPagesButton_->setToolTip(
        tr("Crop CropBox margins across a page range with even/odd filtering"));
    rootLayout->addWidget(cropPagesButton_);
    connect(cropPagesButton_, &QPushButton::clicked, this,
            &OverlaysSection::cropPagesRequested);
}

bool OverlaysSection::isBoxChecked(int index) const {
    return index >= 0 && index < 5 && boxChecks_[index] && boxChecks_[index]->isChecked();
}

void OverlaysSection::setBoxChecked(int index, bool checked) {
    if (index >= 0 && index < 5 && boxChecks_[index]) boxChecks_[index]->setChecked(checked);
}

bool OverlaysSection::isSafeMarginChecked() const {
    return safeCheck_ && safeCheck_->isChecked();
}

void OverlaysSection::setSafeMarginChecked(bool checked) { safeCheck_->setChecked(checked); }

bool OverlaysSection::isDielineChecked() const { return dielineCheck_->isChecked(); }

void OverlaysSection::setDielineChecked(bool checked) { dielineCheck_->setChecked(checked); }

bool OverlaysSection::isWireframeChecked() const { return wireframeCheck_->isChecked(); }

void OverlaysSection::setWireframeChecked(bool checked) { wireframeCheck_->setChecked(checked); }

}  // namespace librexpress::ui
