// Tests for the legacy (pdffix) -> LibreXpress settings migration. Uses INI files in a
// temporary directory, so the real registry is never touched.
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdio>

#include "../SettingsMigration.h"

static int g_failures = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                      \
            ++g_failures;                                                            \
        }                                                                            \
    } while (0)

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString oldPath = dir.filePath("old.ini");
    const QString newPath = dir.filePath("new.ini");
    const QByteArray geom("\x01\x02\x03geometry", 11);

    {   // Seed the legacy store like the old MainWindow destructor did.
        QSettings legacy(oldPath, QSettings::IniFormat);
        legacy.setValue("window/geometry", geom);
        legacy.setValue("window/stateV2", QByteArray("state"));
        legacy.setValue("preflight/profileName", "Offset CMYK");
        legacy.setValue("preflight/profilePath", "C:/profiles/mine.json");
        legacy.sync();
    }

    {   // First start: everything is copied.
        QSettings legacy(oldPath, QSettings::IniFormat);
        QSettings current(newPath, QSettings::IniFormat);
        CHECK(librexpress::migrateLegacySettings(legacy, current) == 4);
        CHECK(current.value("window/geometry").toByteArray() == geom);
        CHECK(current.value("window/stateV2").toByteArray() == QByteArray("state"));
        CHECK(current.value("preflight/profileName").toString() == "Offset CMYK");
        CHECK(current.value("preflight/profilePath").toString() == "C:/profiles/mine.json");
    }

    {   // User changes a value, legacy changes too; a second start must not re-import.
        QSettings current(newPath, QSettings::IniFormat);
        current.setValue("preflight/profileName", "Label flexo");
        current.sync();
        QSettings legacy(oldPath, QSettings::IniFormat);
        legacy.setValue("preflight/profileName", "Stale");
        legacy.sync();
        CHECK(librexpress::migrateLegacySettings(legacy, current) == 0);
        CHECK(current.value("preflight/profileName").toString() == "Label flexo");
        // Legacy store is left untouched.
        CHECK(legacy.value("window/geometry").toByteArray() == geom);
    }

    {   // Existing destination values are never overwritten; empty legacy is harmless.
        QSettings legacy(dir.filePath("old2.ini"), QSettings::IniFormat);
        legacy.setValue("a", 1);
        legacy.setValue("b", 2);
        legacy.sync();
        QSettings current(dir.filePath("new2.ini"), QSettings::IniFormat);
        current.setValue("a", 99);
        CHECK(librexpress::migrateLegacySettings(legacy, current) == 1);
        CHECK(current.value("a").toInt() == 99);
        CHECK(current.value("b").toInt() == 2);

        QSettings emptyLegacy(dir.filePath("old3.ini"), QSettings::IniFormat);
        QSettings fresh(dir.filePath("new3.ini"), QSettings::IniFormat);
        CHECK(librexpress::migrateLegacySettings(emptyLegacy, fresh) == 0);
        CHECK(fresh.contains("migration/importedFromPdffix"));
    }

    if (g_failures == 0) std::printf("settings_migration_test: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
