#pragma once

#include <QList>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QWidget>

class QAction;

namespace librexpress::ui {

/**
 * Reusable mutually-exclusive segmented button control.
 *
 * Supports both standalone segments and bidirectional binding to existing QActions
 * (such as Before and After comparison views). Painted via ThemeManager tokens with
 * full keyboard navigation (Left/Right/Home/End/Space/Enter), visible focus ring,
 * tooltips, and accessible metadata.
 */
class SegmentedControl : public QWidget {
    Q_OBJECT
public:
    explicit SegmentedControl(QWidget* parent = nullptr);

    int addSegment(const QString& label, const QString& toolTip = {},
                   const QString& accessibleName = {});
    int addAction(QAction* action);

    int segmentCount() const { return segments_.size(); }
    int currentIndex() const { return currentIndex_; }
    int focusedIndex() const { return focusedIndex_; }

    void setCurrentIndex(int index);
    void setSegmentEnabled(int index, bool enabled);
    bool isSegmentEnabled(int index) const;
    QString segmentLabel(int index) const;
    QString segmentToolTip(int index) const;
    QString segmentAccessibleName(int index) const;
    QAction* segmentAction(int index) const;

    void setCompact(bool compact);
    bool isCompact() const { return compact_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void currentIndexChanged(int index);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    struct Segment {
        QString label;
        QString toolTip;
        QString accessibleName;
        QPointer<QAction> action;
        bool enabled = true;
    };

    void syncFromActions();
    void activateSegment(int index);
    int segmentAt(const QPoint& pos) const;
    QRect segmentRect(int index) const;
    int nextEnabledIndex(int start, int delta) const;
    int firstEnabledIndex() const;
    int lastEnabledIndex() const;
    void updateAccessibleSummary();

    QList<Segment> segments_;
    int currentIndex_ = -1;
    int focusedIndex_ = -1;
    int hoveredIndex_ = -1;
    int pressedIndex_ = -1;
    bool compact_ = false;
    bool syncingAction_ = false;
};

}  // namespace librexpress::ui
