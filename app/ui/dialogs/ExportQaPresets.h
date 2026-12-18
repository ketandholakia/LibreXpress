#pragma once

#include <QJsonObject>
#include <QString>
#include <vector>

namespace librexpress::ui {

struct QaExportPreset {
    QString id;           // Stable ID, e.g. "QA-01"
    QString name;         // Short display name, e.g. "CMYK 8-bit LZW"
    QString fixture;      // Recommended testdata PDF
    QString description;  // What to verify & any manual owner action
    QJsonObject options;  // Uses ExportForPrintDialog JSON preset schema
};

const std::vector<QaExportPreset>& builtInQaExportPresets();
const QaExportPreset* findBuiltInQaExportPreset(const QString& id);
bool isBuiltInQaPresetName(const QString& name);

}  // namespace librexpress::ui
