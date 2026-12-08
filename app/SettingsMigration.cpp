#include "SettingsMigration.h"

#include <QSettings>
#include <QStringList>

namespace librexpress {

namespace {
const char kMarker[] = "migration/importedFromPdffix";
}

int migrateLegacySettings(QSettings& legacy, QSettings& current) {
    if (current.contains(kMarker)) return 0;

    int copied = 0;
    const QStringList keys = legacy.allKeys();
    for (const QString& key : keys) {
        if (current.contains(key)) continue;
        current.setValue(key, legacy.value(key));
        ++copied;
    }
    current.setValue(kMarker, true);
    current.sync();
    return copied;
}

}  // namespace librexpress
