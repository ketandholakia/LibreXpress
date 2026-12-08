#pragma once

class QSettings;

namespace librexpress {

/**
 * One-time copy of settings stored by the pre-rename build (organisation "pdffix",
 * application "pdffix_desktop") into the LibreXpress location.
 *
 * Runs at most once per destination: a marker key is written to `current`, so later
 * starts never re-import (and never resurrect values the user has since changed).
 * Keys that already exist in `current` are never overwritten. The legacy store is left
 * untouched so a downgrade still finds its settings.
 *
 * Returns the number of keys copied (0 when already migrated or nothing to copy).
 */
int migrateLegacySettings(QSettings& legacy, QSettings& current);

}  // namespace librexpress
