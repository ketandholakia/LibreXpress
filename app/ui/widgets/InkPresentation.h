#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <string>

class QWidget;

namespace librexpress::ui {
QString inkDisplayName(const std::string& name);
QPixmap inkSwatch(QWidget* widget, bool available, const QColor& color, QSize size = QSize(16, 16));
}
