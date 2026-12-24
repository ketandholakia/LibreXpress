#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QProcess>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTreeWidget>

#include <tiffio.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "MainWindow.h"
#include "PageView.h"
#include "ExportController.h"
#include "ui/actions/ActionRegistry.h"
#include "ui/dialogs/ExportForPrintDialog.h"
#include "ui/widgets/StatusInfoBar.h"

extern "C" {
#include <mupdf/fitz.h>
}
#include "export/ExportTypes.h"

namespace {

using namespace pdffix::pexport;
using librexpress::ui::ExportForPrintDialog;

int failures = 0;
std::uint64_t decodedSamples = 0;
std::uint64_t nonzeroSamples = 0;
std::uint64_t verifiedFiles = 0;
std::uint64_t independentPythonDecodes = 0;
std::uint64_t independentMuPdfFaxDecodes = 0;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); ++failures; \
} } while (0)

template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs = 120000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (predicate()) return true;
    }
    return predicate();
}

template <typename Widget>
Widget* named(QWidget* root, const QString& accessibleName) {
    for (QWidget* widget : root->findChildren<QWidget*>())
        if (widget->accessibleName() == accessibleName)
            if (auto* typed = qobject_cast<Widget*>(widget)) return typed;
    return nullptr;
}

QComboBox* combo(QWidget* root, const QString& accessibleName) {
    return named<QComboBox>(root, accessibleName);
}

template <typename Enum>
bool choose(QComboBox* widget, Enum value) {
    if (!widget) return false;
    const int index = widget->findData(static_cast<int>(value));
    if (index < 0) return false;
    widget->setCurrentIndex(index);
    return true;
}

struct Scenario {
    const char* name;
    const char* pdf;
    TiffColorMode mode = TiffColorMode::CompositeCmyk;
    TiffLayout layout = TiffLayout::SingleFile;
    TiffBitDepth depth = TiffBitDepth::Bits8;
    TiffCompression compression = TiffCompression::Lzw;
    PageBoxKind box = PageBoxKind::Crop;
    int dpi = 72;
    QString pageScope = QStringLiteral("Current page");
    QString pageRange;
    bool negative = false;
    bool mirrorH = false;
    bool mirrorV = false;
    bool spotsOnly = false;
    bool processOnly = false;
    bool selectSpecial = false;
    bool allInks = false;
    bool highDpiReject = false;
    bool collisionReject = false;
    bool failAtReservation = false;
    bool cancelAtRender = false;
};

QString testData(const char* file) {
    return QDir(QStringLiteral(PDFFIX_TESTDATA_DIR)).filePath(QString::fromUtf8(file));
}

bool inspectTiff(const QString& path, TiffColorMode mode, TiffBitDepth depth,
                 TiffCompression compression, bool negative, bool mirrorH, bool mirrorV,
                 int expectedPages, int expectedDpi, bool knownCmykFixture,
                 bool expectMixedDimensions) {
    TIFF* tif = TIFFOpen(QFile::encodeName(path).constData(), "r");
    if (!tif) {
        std::fprintf(stderr, "FAIL cannot independently open TIFF: %s\n", qPrintable(path));
        ++failures;
        return false;
    }
    int pages = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> pageDimensions;
    do {
        std::uint32_t width = 0, height = 0;
        std::uint16_t samples = 0, bits = 0, photo = 0, comp = 0, orient = 0;
        float xres = 0, yres = 0;
        char* description = nullptr;
        CHECK(TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width) == 1 && width > 0);
        CHECK(TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &height) == 1 && height > 0);
        pageDimensions.emplace_back(width, height);
        CHECK(TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &samples) == 1);
        CHECK(TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits) == 1);
        CHECK(TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photo) == 1);
        CHECK(TIFFGetField(tif, TIFFTAG_COMPRESSION, &comp) == 1);
        CHECK(TIFFGetField(tif, TIFFTAG_ORIENTATION, &orient) == 1);
        TIFFGetField(tif, TIFFTAG_XRESOLUTION, &xres);
        TIFFGetField(tif, TIFFTAG_YRESOLUTION, &yres);
        TIFFGetField(tif, TIFFTAG_IMAGEDESCRIPTION, &description);
        const int expectedSamples = mode == TiffColorMode::CompositeCmyk ? 4
                                  : mode == TiffColorMode::CompositeRgb ? 3 : 1;
        CHECK(samples == expectedSamples);
        CHECK(bits == (depth == TiffBitDepth::Bits1 ? 1 : 8));
        CHECK(std::abs(xres - expectedDpi) < 0.1f);
        CHECK(std::abs(yres - expectedDpi) < 0.1f);
        CHECK(orient == ORIENTATION_TOPLEFT);
        CHECK(photo == PHOTOMETRIC_MINISBLACK || photo == PHOTOMETRIC_MINISWHITE ||
              photo == PHOTOMETRIC_SEPARATED || photo == PHOTOMETRIC_RGB);
        if (compression == TiffCompression::CcittG4) CHECK(comp == COMPRESSION_CCITTFAX4);
        if (compression == TiffCompression::Lzw) CHECK(comp == COMPRESSION_LZW);
        if (compression == TiffCompression::Deflate) CHECK(comp == COMPRESSION_ADOBE_DEFLATE ||
                                                            comp == COMPRESSION_DEFLATE);
        if (compression == TiffCompression::PackBits) CHECK(comp == COMPRESSION_PACKBITS);
        (void)negative;
        (void)mirrorH;
        (void)mirrorV;

        const tmsize_t scanlineBytes = TIFFScanlineSize(tif);
        CHECK(scanlineBytes > 0);
        std::vector<std::uint8_t> row(static_cast<size_t>(scanlineBytes));
        std::uint64_t nonzero = 0;
        for (std::uint32_t y = 0; y < height; ++y) {
            if (TIFFReadScanline(tif, row.data(), y, 0) < 0) {
                CHECK(false);
                break;
            }
            for (tmsize_t i = 0; i < scanlineBytes; ++i)
                nonzero += row[static_cast<size_t>(i)] != 0;
            if (knownCmykFixture && mode == TiffColorMode::CompositeCmyk && bits == 8 &&
                samples == 4 && width >= 500 && height >= 700) {
                const double scale = static_cast<double>(expectedDpi) / 72.0;
                if (y == static_cast<std::uint32_t>(std::floor(112.0 * scale))) {
                    const size_t offset = static_cast<size_t>(std::floor(450.0 * scale)) * 4u;
                    CHECK(row[offset] == 255 && row[offset + 1] == 0 &&
                          row[offset + 2] == 0 && row[offset + 3] == 0);
                }
                if (y == static_cast<std::uint32_t>(std::floor(532.0 * scale))) {
                    const size_t offset = static_cast<size_t>(std::floor(460.0 * scale)) * 4u;
                    CHECK(row[offset] == 0 && row[offset + 1] == 0 &&
                          row[offset + 2] == 0 && row[offset + 3] == 0);
                }
            }
            if (knownCmykFixture && mode == TiffColorMode::Plates && description &&
                QString::fromUtf8(description).startsWith(QStringLiteral("Ink: Cyan"))) {
                const double scale = static_cast<double>(expectedDpi) / 72.0;
                std::uint32_t sampleX = static_cast<std::uint32_t>(std::floor(450.0 * scale));
                std::uint32_t sampleY = static_cast<std::uint32_t>(std::floor(112.0 * scale));
                if (mirrorH) sampleX = width - 1 - sampleX;
                if (mirrorV) sampleY = height - 1 - sampleY;
                if (y == sampleY) {
                    if (bits == 8) {
                        const std::uint8_t expected = negative ? 255 : 0;
                        CHECK(row[sampleX] == expected);
                    } else {
                        const int actual = (row[sampleX / 8] >> (7 - (sampleX % 8))) & 1;
                        CHECK(actual == 0);  // solid positive ink under BlackIsZero
                    }
                }
            }
            if (knownCmykFixture && mode == TiffColorMode::Plates && bits == 8 &&
                description && QString::fromUtf8(description).startsWith(QStringLiteral("Ink: Black"))) {
                const double scale = static_cast<double>(expectedDpi) / 72.0;
                std::uint32_t blackX = static_cast<std::uint32_t>(std::floor(450.0 * scale));
                std::uint32_t blackY = static_cast<std::uint32_t>(std::floor(382.0 * scale));
                std::uint32_t whiteX = static_cast<std::uint32_t>(std::floor(460.0 * scale));
                std::uint32_t whiteY = static_cast<std::uint32_t>(std::floor(532.0 * scale));
                if (mirrorH) {
                    blackX = width - 1 - blackX;
                    whiteX = width - 1 - whiteX;
                }
                if (mirrorV) {
                    blackY = height - 1 - blackY;
                    whiteY = height - 1 - whiteY;
                }
                const std::uint8_t positiveBlack = photo == PHOTOMETRIC_MINISWHITE ? 255 : 0;
                const std::uint8_t expectedBlack = negative ? 255 - positiveBlack : positiveBlack;
                const std::uint8_t expectedWhite = 255 - expectedBlack;
                if (y == blackY && row[blackX] != expectedBlack) {
                    std::fprintf(stderr, "plate black mismatch %s sample=(%u,%u) got=%u expected=%u photo=%u\n",
                                 qPrintable(path), blackX, blackY, row[blackX], expectedBlack, photo);
                    ++failures;
                }
                if (y == whiteY && row[whiteX] != expectedWhite) {
                    std::fprintf(stderr, "plate white mismatch %s sample=(%u,%u) got=%u expected=%u photo=%u\n",
                                 qPrintable(path), whiteX, whiteY, row[whiteX], expectedWhite, photo);
                    ++failures;
                }
            }
            if (knownCmykFixture && mode == TiffColorMode::Gray && bits == 8 && samples == 1) {
                const auto transformed = [&](std::uint32_t x, std::uint32_t topY) {
                    if (mirrorH) x = width - 1 - x;
                    if (mirrorV) topY = height - 1 - topY;
                    return std::pair<std::uint32_t, std::uint32_t>{x, topY};
                };
                const double scale = static_cast<double>(expectedDpi) / 72.0;
                const auto [blackX, blackY] = transformed(
                    static_cast<std::uint32_t>(std::floor(350.0 * scale)),
                    static_cast<std::uint32_t>(std::floor(542.0 * scale)));
                const auto [whiteX, whiteY] = transformed(
                    static_cast<std::uint32_t>(std::floor(460.0 * scale)),
                    static_cast<std::uint32_t>(std::floor(532.0 * scale)));
                const std::uint8_t expectedBlack = photo == PHOTOMETRIC_MINISWHITE ? 255 : 0;
                const std::uint8_t expectedWhite = photo == PHOTOMETRIC_MINISWHITE ? 0 : 255;
                if (y == blackY && row[blackX] != expectedBlack)
                    std::fprintf(stderr,
                        "mirror black sample mismatch path=%s x=%u y=%u size=%ux%u photo=%u got=%u expected=%u H=%d V=%d\n",
                        qPrintable(path), blackX, blackY, width, height, photo, row[blackX],
                        expectedBlack, mirrorH, mirrorV), ++failures;
                if (y == whiteY && row[whiteX] != expectedWhite)
                    std::fprintf(stderr,
                        "mirror white sample mismatch path=%s x=%u y=%u size=%ux%u photo=%u got=%u expected=%u H=%d V=%d\n",
                        qPrintable(path), whiteX, whiteY, width, height, photo, row[whiteX],
                        expectedWhite, mirrorH, mirrorV), ++failures;
            }
        }
        nonzeroSamples += nonzero;
        if (mode != TiffColorMode::Plates) CHECK(nonzero > 0);
        decodedSamples += static_cast<std::uint64_t>(width) * height * samples;
        ++pages;
    } while (TIFFReadDirectory(tif));
    TIFFClose(tif);
    CHECK(pages == expectedPages);
    if (expectMixedDimensions && pageDimensions.size() > 1) {
        bool mixed = false;
        for (size_t i = 1; i < pageDimensions.size(); ++i)
            mixed |= pageDimensions[i] != pageDimensions[0];
        CHECK(mixed);
    }
    ++verifiedFiles;
    return pages == expectedPages;
}

bool independentlyDecodePython(const QString& path, int expectedDpi) {
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python"));
    CHECK(!python.isEmpty());
    if (python.isEmpty()) return false;
    const QString code = QStringLiteral(
        "import sys; sys.path.insert(0,sys.argv[1]); import tiff_check; "
        "big,info,pages=tiff_check.decode(sys.argv[2]); "
        "assert info and pages and all(len(p)>0 for p in pages); "
        "assert all(abs(float(i['xres'])-%1)<0.1 and abs(float(i['yres'])-%1)<0.1 "
        "and i['resunit']==2 for i in info); "
        "print('independent-python-tiff',[(i['w'],i['h']) for i in info],len(info),'page(s)',sum(map(len,pages)),"
        "'decoded bytes','compression',info[0]['comp'],'sha256-bytes',len(pages[0]))")
        .arg(expectedDpi);
    QProcess process;
    process.start(python, {QStringLiteral("-c"), code,
                           QStringLiteral(PDFFIX_SOURCE_DIR) + QStringLiteral("/spikes/phase8"),
                           path});
    if (!process.waitForStarted(10000) || !process.waitForFinished(60000)) {
        std::fprintf(stderr, "FAIL independent Python TIFF decoder did not finish: %s\n", qPrintable(path));
        ++failures;
        process.kill();
        return false;
    }
    const QByteArray output = process.readAllStandardOutput();
    const QByteArray error = process.readAllStandardError();
    std::fwrite(output.constData(), 1, static_cast<size_t>(output.size()), stdout);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        std::fprintf(stderr, "FAIL independent Python TIFF decoder: %s\n%s\n",
                     qPrintable(path), error.constData());
        ++failures;
        return false;
    }
    ++independentPythonDecodes;
    return true;
}

bool independentlyDecodeMuPdfFax(const QString& path) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    CHECK(ctx != nullptr);
    if (!ctx) return false;
    fz_image* image = nullptr;
    fz_pixmap* pixmap = nullptr;
    bool ok = false;
    fz_try(ctx) {
        const QByteArray encodedPath = QFile::encodeName(path);
        image = fz_new_image_from_file(ctx, encodedPath.constData());
        CHECK(image != nullptr);
        if (image) {
            pixmap = fz_get_pixmap_from_image(ctx, image, nullptr, nullptr, nullptr, nullptr);
            CHECK(pixmap != nullptr);
            if (pixmap) {
                const int width = fz_pixmap_width(ctx, pixmap);
                const int height = fz_pixmap_height(ctx, pixmap);
                const int components = fz_pixmap_components(ctx, pixmap);
                CHECK(width > 0 && height > 0 && components > 0);
                if (width > 0 && height > 0 && components > 0) {
                    decodedSamples += static_cast<std::uint64_t>(width) * height * components;
                    ok = true;
                }
            }
        }
    }
    fz_catch(ctx) {
        std::fprintf(stderr, "FAIL MuPDF TIFF/fax decoder: %s: %s\n", qPrintable(path),
                     fz_caught_message(ctx));
        ++failures;
    }
    if (pixmap) fz_drop_pixmap(ctx, pixmap);
    if (image) fz_drop_image(ctx, image);
    fz_drop_context(ctx);
    if (ok) ++independentMuPdfFaxDecodes;
    return ok;
}

bool verifyManifestAndFiles(const QString& folder, const QString& baseName,
                            const Scenario& scenario) {
    const QString manifestPath = QDir(folder).filePath(baseName + QStringLiteral("_manifest.json"));
    QFile manifestFile(manifestPath);
    CHECK(manifestFile.open(QIODevice::ReadOnly));
    if (!manifestFile.isOpen()) return false;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(manifestFile.readAll(), &parseError);
    CHECK(parseError.error == QJsonParseError::NoError && doc.isObject());
    const QJsonObject root = doc.object();
    CHECK(root.value(QStringLiteral("schemaVersion")).toInt() == 1);
    CHECK(!root.value(QStringLiteral("sourceSha256")).toString().isEmpty());
    CHECK(root.value(QStringLiteral("files")).isArray());
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    const QJsonArray inks = root.value(QStringLiteral("inks")).toArray();
    CHECK(!files.isEmpty());
    CHECK(!inks.isEmpty());
    if (scenario.processOnly) CHECK(inks.size() >= 1);
    if (scenario.spotsOnly) CHECK(inks.size() >= 1);
    if (scenario.selectSpecial) {
        bool white = false, varnish = false, technical = false;
        for (const QJsonValue& inkValue : inks) {
            const QString name = inkValue.toObject().value(QStringLiteral("name")).toString();
            white |= name.compare(QStringLiteral("White"), Qt::CaseInsensitive) == 0;
            varnish |= name.compare(QStringLiteral("Varnish"), Qt::CaseInsensitive) == 0;
            technical |= name.compare(QStringLiteral("DieCut"), Qt::CaseInsensitive) == 0;
        }
        CHECK(white && varnish && technical);
    }
    for (const QJsonValue& value : files) {
        const QJsonObject entry = value.toObject();
        const QString name = entry.value(QStringLiteral("fileName")).toString();
        const QString expectedHash = entry.value(QStringLiteral("sha256")).toString();
        QFile output(QDir(folder).filePath(name));
        CHECK(output.open(QIODevice::ReadOnly));
        if (!output.isOpen()) continue;
        const QByteArray actual = QCryptographicHash::hash(output.readAll(), QCryptographicHash::Sha256).toHex();
        CHECK(actual == expectedHash.toLatin1());
    }
    return true;
}

bool runScenario(MainWindow& window, const Scenario& scenario, int ordinal) {
    std::printf("CASE %02d: %s\n", ordinal, scenario.name);
    window.openPath(testData(scenario.pdf));
    QAction* action = window.actionRegistry()
        ? window.actionRegistry()->action(QStringLiteral("file.exportForPrint")) : nullptr;
    const QString openedName = QFileInfo(testData(scenario.pdf)).fileName();
    auto* status = window.findChild<librexpress::ui::StatusInfoBar*>();
    const bool renderWasStarted = status &&
        status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    CHECK(renderWasStarted);
    CHECK(waitFor([&] {
        return window.windowTitle().contains(openedName) && action && action->isEnabled() &&
               window.pageViewForTest() && window.pageViewForTest()->hasImage() &&
               renderWasStarted &&
               !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    }));
    if (QString::fromUtf8(scenario.name) == QStringLiteral("Accepted After preview")) {
        QAction* convert = window.actionRegistry()->action(QStringLiteral("edit.convertSpots"));
        QAction* after = window.actionRegistry()->action(QStringLiteral("view.after"));
        CHECK(convert && after);
        if (convert && after) {
            convert->trigger();
            CHECK(waitFor([&] { return after->isEnabled(); }));
            after->trigger();
            auto* separations = window.findChild<QTreeWidget*>(QStringLiteral("separationsTree"));
            CHECK(waitFor([&] {
                return window.windowTitle().contains(QStringLiteral("PREVIEW")) &&
                       separations && separations->topLevelItemCount() == 4;
            }));
            auto* previewStatus = window.findChild<librexpress::ui::StatusInfoBar*>();
            CHECK(waitFor([&] {
                return previewStatus && action->isEnabled() &&
                       !previewStatus->currentDisplayMessage().startsWith(QStringLiteral("Rendering"));
            }));
        }
    }

    CHECK(action && action->isEnabled());
    if (!action || !action->isEnabled()) return false;
    action->trigger();
    auto* dialog = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
    CHECK(waitFor([&] { return dialog && dialog->isVisible(); }));
    if (!dialog) return false;

    auto* controller = dialog->findChild<ExportController*>();
    auto* exportButton = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
    auto* color = combo(dialog, QStringLiteral("TIFF colour mode"));
    auto* layout = dialog->findChild<QComboBox*>(QStringLiteral("exportLayout"));
    auto* depth = combo(dialog, QStringLiteral("Separation bit depth"));
    auto* compression = combo(dialog, QStringLiteral("TIFF compression"));
    auto* box = combo(dialog, QStringLiteral("Page box"));
    auto* dpiSpin = dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"));
    auto* folder = named<QLineEdit>(dialog, QStringLiteral("Output folder"));
    auto* base = named<QLineEdit>(dialog, QStringLiteral("Output base filename"));
    CHECK(controller && exportButton && color && layout && depth && compression && box && dpiSpin && folder && base);
    if (!controller || !exportButton || !color || !layout || !depth || !compression ||
        !box || !dpiSpin || !folder || !base) return false;
    CHECK(waitFor([&] { return controller->inspection() && controller->inspection()->ok; }));
    if (QString::fromUtf8(scenario.name) == QStringLiteral("Accepted After preview")) {
        auto* source = combo(dialog, QStringLiteral("Document version to export"));
        CHECK(source && source->count() == 2);
        if (source && source->count() == 2) source->setCurrentIndex(1);
        CHECK(waitFor([&] {
            return controller->inspection() && controller->inspection()->ok &&
                   controller->inspection()->source.kind == SourceKind::AcceptedAfterPreview;
        }));
        CHECK(controller->inspection()->source.previewRevision > 0);
        CHECK(controller->inspection()->snapshot != nullptr);
        CHECK(!controller->inspection()->source.sha256.empty());
    }

    QTemporaryDir output;
    CHECK(output.isValid());
    folder->setText(output.path());
    base->setText(QStringLiteral("case_%1").arg(ordinal, 2, 10, QLatin1Char('0')));
    choose(color, scenario.mode);
    choose(layout, scenario.layout);
    choose(depth, scenario.depth);
    choose(compression, scenario.compression);
    choose(box, scenario.box);
    dpiSpin->setValue(scenario.highDpiReject ? 9600 : scenario.dpi);
    if (scenario.highDpiReject) {
        auto* strategy = dialog->findChild<QComboBox*>(QStringLiteral("exportRenderStrategy"));
        CHECK(choose(strategy, RenderStrategy::FullPage));
    }
    for (QRadioButton* radio : dialog->findChildren<QRadioButton*>()) {
        if (radio->text().startsWith(QStringLiteral("Current page"))) radio->setChecked(scenario.pageScope == QStringLiteral("Current page"));
        else if (radio->text() == QStringLiteral("All pages")) radio->setChecked(scenario.pageScope == QStringLiteral("All pages"));
        else if (radio->text() == QStringLiteral("Page range")) radio->setChecked(scenario.pageScope == QStringLiteral("Page range"));
    }
    if (auto* range = named<QLineEdit>(dialog, QStringLiteral("Page range")))
        range->setText(scenario.pageRange);
    if (auto* negative = named<QCheckBox>(dialog, QStringLiteral("Negative output polarity")))
        negative->setChecked(scenario.negative);
    if (auto* horizontal = named<QCheckBox>(dialog, QStringLiteral("Mirror horizontally")))
        horizontal->setChecked(scenario.mirrorH);
    if (auto* vertical = named<QCheckBox>(dialog, QStringLiteral("Mirror vertically")))
        vertical->setChecked(scenario.mirrorV);
    if (scenario.mode == TiffColorMode::Plates) {
        auto* table = dialog->findChild<QTableWidget*>(QStringLiteral("exportInkTable"));
        CHECK(table && table->rowCount() > 0);
        if (table) {
            for (int row = 0; row < table->rowCount(); ++row) {
                auto* item = table->item(row, 0);
                const bool isProcess = item->data(Qt::UserRole + 1).toBool();
                const QString inkName = table->item(row, 1)->text().toLower();
                const QString category = table->item(row, 2)->text().toLower();
                const bool special = !isProcess && category != QStringLiteral("spot");
                const bool selected = scenario.allInks || (scenario.processOnly && isProcess) ||
                                      (scenario.spotsOnly && !isProcess) ||
                                      (scenario.selectSpecial && special);
                item->setCheckState(selected ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    CHECK(waitFor([&] { return controller->inspection() && !controller->isRunning(); }));
    CHECK(waitFor([&] { return exportButton->isEnabled() || scenario.highDpiReject; }));

    if (scenario.highDpiReject || scenario.collisionReject) {
        if (scenario.collisionReject) {
            QString plannedName;
            for (QLabel* label : dialog->findChildren<QLabel*>()) {
                if (!label->text().startsWith(QStringLiteral("Planned filenames"))) continue;
                const QStringList lines = label->text().split(QLatin1Char('\n'));
                if (lines.size() > 1 && !lines[1].trimmed().isEmpty())
                    plannedName = lines[1].trimmed();
            }
            CHECK(!plannedName.isEmpty());
            QFile sentinel(output.filePath(plannedName));
            CHECK(sentinel.open(QIODevice::WriteOnly));
            sentinel.write("owned sentinel");
            sentinel.close();
            const QString originalBase = base->text();
            base->setText(originalBase + QStringLiteral("_refresh"));
            base->setText(originalBase);
            QApplication::processEvents();
            CHECK(waitFor([&] { return !exportButton->isEnabled(); }));
            CHECK(QFileInfo::exists(sentinel.fileName()));
            QFile verify(sentinel.fileName());
            CHECK(verify.open(QIODevice::ReadOnly) && verify.readAll() == "owned sentinel");
        } else {
            CHECK(!exportButton->isEnabled());
            bool explicitRefusal = false;
            for (QLabel* label : dialog->findChildren<QLabel*>())
                explicitRefusal |= label->text().contains(QStringLiteral("Cannot export"));
            CHECK(explicitRefusal);
        }
        dialog->close();
        waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; });
        return true;
    }

    int terminalCount = 0;
    ExportResult result;
    QObject::connect(controller, &ExportController::exportFinished, dialog,
                     [&](const ExportResult& r) { result = r; ++terminalCount; });
    bool cancellationObserved = false;
    QMetaObject::Connection progressConnection;
    if (scenario.cancelAtRender) {
        progressConnection = QObject::connect(controller, &ExportController::progressUpdated, dialog,
            [&](const ExportProgress& p) {
                if (p.state == ExportState::Exporting && !cancellationObserved) {
                    cancellationObserved = true;
                    controller->cancel();
                }
            });
    }
    if (scenario.failAtReservation) {
        QFile sentinel(output.filePath(base->text() + QStringLiteral(".tif")));
        CHECK(sentinel.open(QIODevice::WriteOnly));
        sentinel.write("controlled-failure-sentinel");
        sentinel.close();
    }
    CHECK(exportButton->isEnabled());
    exportButton->click();
    if (scenario.cancelAtRender) CHECK(!exportButton->isEnabled());
    if (scenario.cancelAtRender) exportButton->click();  // disabled UI must not enqueue a second job
    CHECK(waitFor([&] { return terminalCount == 1; }, 120000));
    if (progressConnection) QObject::disconnect(progressConnection);
    CHECK(terminalCount == 1);
    CHECK(result.terminal == (scenario.cancelAtRender ? ExportState::Cancelled :
                              scenario.failAtReservation ? ExportState::Failed : ExportState::Completed));
    CHECK(result.cleanupComplete);
    if (scenario.cancelAtRender) CHECK(cancellationObserved);
    if (scenario.cancelAtRender || scenario.failAtReservation) {
        CHECK(result.published.empty());
        QFile sentinel(output.filePath(base->text() + QStringLiteral(".tif")));
        if (scenario.failAtReservation) {
            CHECK(sentinel.open(QIODevice::ReadOnly));
            CHECK(sentinel.readAll() == "controlled-failure-sentinel");
        } else {
            CHECK(!sentinel.exists());
        }
        const QStringList leftoverFiles = QDir(output.path()).entryList(
            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        CHECK(leftoverFiles.size() == (scenario.failAtReservation ? 1 : 0));
    } else {
        CHECK(!result.published.empty());
        const int expectedSamples = scenario.mode == TiffColorMode::CompositeCmyk ? 4 :
                                    scenario.mode == TiffColorMode::CompositeRgb ? 3 : 1;
        (void)expectedSamples;
        int fileCount = 0;
        for (const auto& rawPath : result.published) {
            const QString path = QString::fromUtf8(rawPath.data(), static_cast<int>(rawPath.size()));
            if (path.endsWith(QStringLiteral("_manifest.json"))) continue;
            CHECK(inspectTiff(path, scenario.mode, scenario.depth, scenario.compression,
                              scenario.negative, scenario.mirrorH, scenario.mirrorV,
                              scenario.pageScope == QStringLiteral("All pages")
                                  ? (QString::fromUtf8(scenario.pdf).contains(QStringLiteral("p8_geometry")) ? 4 : 2)
                                  : 1,
                              scenario.dpi,
                              QString::fromUtf8(scenario.pdf).contains(QStringLiteral("p8_cmyk_steps")),
                              QString::fromUtf8(scenario.pdf).contains(QStringLiteral("p8_geometry"))));
            if (scenario.compression == TiffCompression::CcittG4)
                CHECK(independentlyDecodeMuPdfFax(path));
            else
                CHECK(independentlyDecodePython(path, scenario.dpi));
            ++fileCount;
        }
        CHECK(fileCount > 0);
        if (scenario.mode == TiffColorMode::Plates)
            CHECK(verifyManifestAndFiles(output.path(), base->text(), scenario));
    }
    dialog->close();
    waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; });
    return true;
}

void runLifecycleChecks(MainWindow& window) {
    std::puts("LIFECYCLE: modeless/reopen/navigation/stale-source/preset persistence");
    window.openPath(testData("bleed_mixed_2page.pdf"));
    QAction* action = window.actionRegistry()->action(QStringLiteral("file.exportForPrint"));
    auto* status = window.findChild<librexpress::ui::StatusInfoBar*>();
    const bool renderWasStarted = status &&
        status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    CHECK(renderWasStarted);
    CHECK(waitFor([&] {
        return window.windowTitle().contains(QStringLiteral("bleed_mixed_2page.pdf")) &&
               action && action->isEnabled() && window.pageViewForTest()->hasImage() &&
               renderWasStarted &&
               !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    }));
    action->trigger();
    auto* dialog = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
    CHECK(waitFor([&] { return dialog && dialog->isVisible(); }));
    if (!dialog) return;
    auto* controller = dialog->findChild<ExportController*>();
    auto* submit = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
    auto* dpi = dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"));
    QTemporaryDir lifecycleOutput;
    CHECK(lifecycleOutput.isValid());
    if (auto* outputFolder = named<QLineEdit>(dialog, QStringLiteral("Output folder")))
        outputFolder->setText(lifecycleOutput.path());
    CHECK(waitFor([&] { return controller && controller->inspection() && controller->inspection()->ok; }));
    CHECK(!dialog->isModal());
    CHECK(window.isEnabled());
    CHECK(submit && submit->isEnabled());
    if (dpi) dpi->setValue(444);
    action->trigger();
    CHECK(window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == dialog);

    auto* currentPage = [&]() -> QRadioButton* {
        for (auto* radio : dialog->findChildren<QRadioButton*>())
            if (radio->text().startsWith(QStringLiteral("Current page"))) return radio;
        return nullptr;
    }();
    auto* pageSpin = window.findChild<QSpinBox*>(QStringLiteral("pageSpin"));
    CHECK(currentPage && pageSpin && pageSpin->maximum() >= 2);
    if (currentPage && pageSpin && pageSpin->maximum() >= 2) {
        const QString capturedLabel = currentPage->text();
        pageSpin->setValue(2);
        CHECK(waitFor([&] { return pageSpin->value() == 2; }));
        CHECK(waitFor([&] {
            return status && !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
        }));
        CHECK(currentPage->text() == capturedLabel);
        CHECK(capturedLabel.contains(QStringLiteral("1 at dialog open")));
    }
    CHECK(waitFor([&] { return action && action->isEnabled(); }));

    dialog->close();
    CHECK(waitFor([&] {
        return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr;
    }));
    action->trigger();
    dialog = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
    CHECK(waitFor([&] { return dialog && dialog->isVisible(); }));
    if (!dialog) return;
    dpi = dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"));
    CHECK(dpi && dpi->value() == 444);
    controller = dialog->findChild<ExportController*>();
    CHECK(waitFor([&] { return controller && controller->inspection() && controller->inspection()->ok; }));

    // A new document invalidates the inspected generation while the modeless dialog remains open.
    window.openPath(testData("clean.pdf"));
    const bool cleanRenderStarted = status &&
        status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    CHECK(cleanRenderStarted);
    CHECK(waitFor([&] {
        return window.windowTitle().contains(QStringLiteral("clean.pdf")) &&
               cleanRenderStarted &&
               !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering page"));
    }));
    CHECK(waitFor([&] {
        if (!dialog) return false;
        if (auto* freshSubmit = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit")))
            return !freshSubmit->isEnabled();
        return false;
    }));
    bool staleMessage = false;
    for (QLabel* label : dialog->findChildren<QLabel*>())
        staleMessage |= label->text().contains(QStringLiteral("document changed"));
    CHECK(staleMessage);
    dialog->close();
    CHECK(waitFor([&] {
        return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr;
    }));
}

QString writeQr5aPdf(const QString& dir, const QString& name, const QStringList& objs) {
    QByteArray out = "%PDF-1.4\n";
    QList<int> off;
    off << 0;
    for (int i = 0; i < objs.size(); ++i) {
        off << out.size();
        out += QByteArray::number(i + 1) + " 0 obj\n" + objs[i].toUtf8() + "\nendobj\n";
    }
    const int xref = out.size();
    out += "xref\n0 " + QByteArray::number(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (int i = 1; i <= objs.size(); ++i) {
        out += QString::asprintf("%010d 00000 n \n", off[i]).toUtf8();
    }
    out += "trailer << /Size " + QByteArray::number(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           QByteArray::number(xref) + "\n%%EOF\n";
    const QString path = QDir(dir).filePath(name);
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(out);
    return path;
}

QString pdfStreamObj(const QString& s) {
    const QByteArray b = s.toUtf8();
    return QStringLiteral("<< /Length %1 >>\nstream\n%2\nendstream").arg(b.size()).arg(s);
}

void runQr5aAppScenarios(MainWindow& window) {
    std::puts("QR-5A APP SCENARIOS: missing negative 1-bit plate + technical-ink acknowledgement");
    QTemporaryDir tempDir;
    CHECK(tempDir.isValid());
    auto setScopeRadio = [](ExportForPrintDialog* dlg, const QString& prefix) {
        for (QRadioButton* r : dlg->findChildren<QRadioButton*>()) {
            if (r->text().startsWith(prefix)) { r->setChecked(true); return true; }
        }
        return false;
    };

    // Scenario A: Missing negative 1-bit plate through MainWindow + ExportForPrintDialog
    {
        const QString pdf = writeQr5aPdf(tempDir.path(), QStringLiteral("qr5a_neg_missing.pdf"), {
            QStringLiteral("<< /Type /Catalog /Pages 2 0 R >>"),
            QStringLiteral("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>"),
            QStringLiteral("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 101 100] /Resources << /ColorSpace << /CS1 5 0 R >> >> /Contents 6 0 R >>"),
            QStringLiteral("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 101 100] /Contents 7 0 R >>"),
            QStringLiteral("[ /Separation /SpotMiss /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 0 0] /N 1 >> ]"),
            pdfStreamObj(QStringLiteral("q /CS1 cs 1 scn 0 0 101 100 re f Q")),
            pdfStreamObj(QStringLiteral("q 1 0 0 0 k 0 0 101 100 re f Q")),
        });
        QTemporaryDir outDir;
        CHECK(outDir.isValid());
        window.openPath(pdf);
        QAction* action = window.actionRegistry()->action(QStringLiteral("file.exportForPrint"));
        auto* status = window.findChild<librexpress::ui::StatusInfoBar*>();
        CHECK(waitFor([&] {
            return window.windowTitle().contains(QStringLiteral("qr5a_neg_missing.pdf")) &&
                   action && action->isEnabled() && window.pageViewForTest()->hasImage() &&
                   status && !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering"));
        }));
        action->trigger();
        ExportForPrintDialog* dialog = nullptr;
        CHECK(waitFor([&] {
            dialog = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
            return dialog && dialog->isVisible();
        }));
        if (!dialog) return;
        auto* controller = dialog->findChild<ExportController*>();
        CHECK(waitFor([&] { return controller && controller->inspection() && controller->inspection()->ok; }));

        CHECK(setScopeRadio(dialog, QStringLiteral("All pages")));
        dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"))->setValue(300);
        auto* colorMode = dialog->findChild<QComboBox*>(QStringLiteral("exportColorMode"));
        colorMode->setCurrentIndex(colorMode->findData(static_cast<int>(TiffColorMode::Plates)));
        auto* bitDepth = dialog->findChild<QComboBox*>(QStringLiteral("exportBitDepth"));
        bitDepth->setCurrentIndex(bitDepth->findData(static_cast<int>(TiffBitDepth::Bits1)));
        auto* comp = dialog->findChild<QComboBox*>(QStringLiteral("exportCompression"));
        comp->setCurrentIndex(comp->findData(static_cast<int>(TiffCompression::CcittG4)));
        auto* neg = named<QCheckBox>(dialog, QStringLiteral("Negative output polarity"));
        CHECK(neg != nullptr);
        if (neg) neg->setChecked(true);
        auto* folder = named<QLineEdit>(dialog, QStringLiteral("Output folder"));
        auto* base = named<QLineEdit>(dialog, QStringLiteral("Output base filename"));
        CHECK(folder && base);
        if (folder) folder->setText(outDir.path());
        if (base) base->setText(QStringLiteral("qr5a_neg"));

        auto* exportBtn = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
        CHECK(waitFor([&] { return exportBtn && exportBtn->isEnabled(); }));
        ExportResult res;
        int termCount = 0;
        QObject::connect(controller, &ExportController::exportFinished, dialog, [&](const ExportResult& r) {
            res = r; ++termCount;
        });
        exportBtn->click();
        CHECK(waitFor([&] { return termCount == 1; }, 120000));
        CHECK(res.terminal == ExportState::Completed);

        const QString spotPath = outDir.filePath(QStringLiteral("qr5a_neg_SpotMiss.tif"));
        CHECK(QFile::exists(spotPath));
        CHECK(inspectTiff(spotPath, TiffColorMode::Plates, TiffBitDepth::Bits1, TiffCompression::CcittG4, true, false, false, 2, 300, false, false));
        CHECK(independentlyDecodeMuPdfFax(spotPath));
        TiffReadback rb;
        CHECK(readTiffBack(spotPath.toUtf8().toStdString(), &rb, pdffix::CancellationToken{}).isOk());
        CHECK(rb.pages.size() == 2 && rb.pages[0].fillOrder == 1 && rb.pages[1].fillOrder == 1);
        CHECK(rb.pages[0].sampleSha256 != rb.pages[1].sampleSha256);

        dialog->close();
        CHECK(waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; }));
    }

    // Scenario B: Technical-ink acknowledgement + PageScope invalidation in ExportForPrintDialog
    {
        const QString pdf = writeQr5aPdf(tempDir.path(), QStringLiteral("qr5a_tech_ack.pdf"), {
            QStringLiteral("<< /Type /Catalog /Pages 2 0 R >>"),
            QStringLiteral("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>"),
            QStringLiteral("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CSDie 5 0 R >> >> /Contents 7 0 R >>"),
            QStringLiteral("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Resources << /ColorSpace << /CSVar 6 0 R >> >> /Contents 8 0 R >>"),
            QStringLiteral("[ /Separation /DieCut /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 1 1 0] /N 1 >> ]"),
            QStringLiteral("[ /Separation /Varnish /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [0 0 0 0.2] /N 1 >> ]"),
            pdfStreamObj(QStringLiteral("q /CSDie cs 1 scn 10 10 40 40 re f Q")),
            pdfStreamObj(QStringLiteral("q /CSVar cs 1 scn 10 10 40 40 re f Q")),
        });
        QTemporaryDir outDir;
        CHECK(outDir.isValid());
        window.openPath(pdf);
        QAction* action = window.actionRegistry()->action(QStringLiteral("file.exportForPrint"));
        auto* status = window.findChild<librexpress::ui::StatusInfoBar*>();
        CHECK(waitFor([&] {
            return window.windowTitle().contains(QStringLiteral("qr5a_tech_ack.pdf")) &&
                   action && action->isEnabled() && window.pageViewForTest()->hasImage() &&
                   status && !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering"));
        }));
        action->trigger();
        ExportForPrintDialog* dialog = nullptr;
        CHECK(waitFor([&] {
            dialog = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
            return dialog && dialog->isVisible();
        }));
        if (!dialog) return;
        auto* controller = dialog->findChild<ExportController*>();
        CHECK(waitFor([&] { return controller && controller->inspection() && controller->inspection()->ok; }));

        CHECK(setScopeRadio(dialog, QStringLiteral("Current page")));
        dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"))->setValue(300);
        auto* colorMode = dialog->findChild<QComboBox*>(QStringLiteral("exportColorMode"));
        colorMode->setCurrentIndex(colorMode->findData(static_cast<int>(TiffColorMode::CompositeCmyk)));
        auto* techPol = dialog->findChild<QComboBox*>(QStringLiteral("exportTechnicalInksPolicy"));
        CHECK(techPol != nullptr);
        techPol->setCurrentIndex(techPol->findData(static_cast<int>(SpotFoldPolicy::FoldIntoComposite)));
        auto* folder = named<QLineEdit>(dialog, QStringLiteral("Output folder"));
        auto* base = named<QLineEdit>(dialog, QStringLiteral("Output base filename"));
        CHECK(folder && base);
        if (folder) folder->setText(outDir.path());
        if (base) base->setText(QStringLiteral("qr5a_ack"));

        auto* ackCheck = dialog->findChild<QCheckBox*>(QStringLiteral("exportAcknowledgeTechnicalFold"));
        auto* exportBtn = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
        CHECK(ackCheck && !ackCheck->isHidden() && !ackCheck->isChecked());
        CHECK(exportBtn && !exportBtn->isEnabled());

        // Acknowledge Page 1 (DieCut)
        ackCheck->setChecked(true);
        CHECK(exportBtn->isEnabled());

        // Expanding PageScope to AllPages introduces Varnish -> acknowledgement MUST invalidate!
        CHECK(setScopeRadio(dialog, QStringLiteral("All pages")));
        dialog->findChild<QSpinBox*>(QStringLiteral("exportDpi"))->setValue(300);
        CHECK(!ackCheck->isChecked());
        CHECK(!exportBtn->isEnabled());

        // Re-acknowledge AllPages (DieCut + Varnish) and export
        ackCheck->setChecked(true);
        CHECK(exportBtn->isEnabled());
        ExportResult res;
        int termCount = 0;
        QObject::connect(controller, &ExportController::exportFinished, dialog, [&](const ExportResult& r) {
            res = r; ++termCount;
        });
        exportBtn->click();
        CHECK(waitFor([&] { return termCount == 1; }, 120000));
        CHECK(res.terminal == ExportState::Completed);
        const QString outTif = outDir.filePath(QStringLiteral("qr5a_ack.tif"));
        CHECK(QFile::exists(outTif));
        CHECK(independentlyDecodePython(outTif, 300));

        dialog->close();
        CHECK(waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; }));
    }
}

void runQr5bQaPresetScenarios(MainWindow& window) {
    std::puts("QR-5B QA PRESET SCENARIOS: QA-01, QA-04, QA-08, QA-09, QA-15, QA-16, QA-19, QA-20");
    auto runQa = [&](const char* pdfRel, const QString& qaId, const QString& baseName,
                     bool expectAckNeeded, bool expectCollision,
                     const std::function<void(const QTemporaryDir&, const ExportResult&)>& verifyFn) {
        QTemporaryDir outDir;
        CHECK(outDir.isValid());
        const QString pdfPath = testData(pdfRel);
        window.openPath(pdfPath);
        QAction* action = window.actionRegistry()->action(QStringLiteral("file.exportForPrint"));
        auto* status = window.findChild<librexpress::ui::StatusInfoBar*>();
        CHECK(waitFor([&] {
            return window.windowTitle().contains(QFileInfo(pdfPath).fileName()) &&
                   action && action->isEnabled() && window.pageViewForTest()->hasImage() &&
                   status && !status->currentDisplayMessage().startsWith(QStringLiteral("Rendering"));
        }));
        auto openAndSelect = [&](ExportForPrintDialog*& dlg) {
            action->trigger();
            CHECK(waitFor([&] {
                dlg = window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog"));
                return dlg && dlg->isVisible();
            }));
            if (!dlg) return false;
            auto* ctrl = dlg->findChild<ExportController*>();
            CHECK(waitFor([&] { return ctrl && ctrl->inspection() && ctrl->inspection()->ok; }));
            auto* preset = dlg->findChild<QComboBox*>(QStringLiteral("exportPreset"));
            const int idx = preset ? preset->findData(QStringLiteral("qa:") + qaId) : -1;
            CHECK(idx > 0);
            if (preset && idx > 0) preset->setCurrentIndex(idx);
            auto* folder = named<QLineEdit>(dlg, QStringLiteral("Output folder"));
            auto* base = named<QLineEdit>(dlg, QStringLiteral("Output base filename"));
            if (folder) folder->setText(outDir.path());
            if (base) base->setText(baseName);
            return true;
        };

        ExportForPrintDialog* dialog = nullptr;
        if (!openAndSelect(dialog)) return;
        auto* ctrl = dialog->findChild<ExportController*>();
        auto* exportBtn = dialog->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
        if (expectAckNeeded) {
            auto* ack = dialog->findChild<QCheckBox*>(QStringLiteral("exportAcknowledgeTechnicalFold"));
            CHECK(ack && !ack->isHidden() && !ack->isChecked());
            CHECK(exportBtn && !exportBtn->isEnabled());
            if (ack) ack->setChecked(true);
        }
        CHECK(waitFor([&] { return exportBtn && exportBtn->isEnabled(); }));
        ExportResult res;
        int doneCount = 0;
        QObject::connect(ctrl, &ExportController::exportFinished, dialog, [&](const ExportResult& r) {
            res = r; ++doneCount;
        });
        exportBtn->click();
        CHECK(waitFor([&] { return doneCount == 1; }, 120000));
        CHECK(res.terminal == ExportState::Completed);
        verifyFn(outDir, res);
        dialog->close();
        CHECK(waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; }));

        if (expectCollision) {
            // Re-open with same QA-20 preset and same destination -> must refuse overwrite and keep file intact
            const QString target = outDir.filePath(baseName + QStringLiteral(".tif"));
            const QByteArray beforeBytes = [&]() { QFile f(target); f.open(QIODevice::ReadOnly); return f.readAll(); }();
            ExportForPrintDialog* dlg2 = nullptr;
            if (!openAndSelect(dlg2)) return;
            auto* btn2 = dlg2->findChild<QPushButton*>(QStringLiteral("exportSubmit"));
            CHECK(btn2 && !btn2->isEnabled());
            const QByteArray afterBytes = [&]() { QFile f(target); f.open(QIODevice::ReadOnly); return f.readAll(); }();
            CHECK(beforeBytes == afterBytes);
            dlg2->close();
            CHECK(waitFor([&] { return window.findChild<ExportForPrintDialog*>(QStringLiteral("exportForPrintDialog")) == nullptr; }));
        }
    };

    runQa("cmyk_spot_test.pdf", QStringLiteral("QA-01"), QStringLiteral("qa01"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodePython(d.filePath(QStringLiteral("qa01.tif")), 300));
          });
    runQa("cmyk_spot_test.pdf", QStringLiteral("QA-04"), QStringLiteral("qa04"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodeMuPdfFax(d.filePath(QStringLiteral("qa04.tif"))));
          });
    runQa("phase8/p8_cmyk_steps.pdf", QStringLiteral("QA-08"), QStringLiteral("qa08"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodeMuPdfFax(d.filePath(QStringLiteral("qa08_K.tif"))));
          });
    runQa("phase8/p8_text.pdf", QStringLiteral("QA-09"), QStringLiteral("qa09"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodePython(d.filePath(QStringLiteral("qa09.tif")), 300));
          });
    runQa("phase8/p8_spot.pdf", QStringLiteral("QA-15"), QStringLiteral("qa15"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodePython(d.filePath(QStringLiteral("qa15.tif")), 300));
          });
    runQa("phase8/p8_spot.pdf", QStringLiteral("QA-16"), QStringLiteral("qa16"), true, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodePython(d.filePath(QStringLiteral("qa16.tif")), 300));
          });
    runQa("qr5b/qr5b_missing_plate_2page.pdf", QStringLiteral("QA-19"), QStringLiteral("qa19"), false, false,
          [&](const QTemporaryDir& d, const ExportResult&) {
              const QString diePath = d.filePath(QStringLiteral("qa19_DieCut.tif"));
              CHECK(independentlyDecodeMuPdfFax(diePath));
              TiffReadback rb;
              CHECK(readTiffBack(diePath.toUtf8().toStdString(), &rb, pdffix::CancellationToken{}).isOk());
              CHECK(rb.pages.size() == 2 && rb.pages[0].fillOrder == 1 && rb.pages[1].fillOrder == 1);
              CHECK(rb.pages[0].sampleSha256 != rb.pages[1].sampleSha256);
          });
    runQa("cmyk_spot_test.pdf", QStringLiteral("QA-20"), QStringLiteral("qa20"), false, true,
          [&](const QTemporaryDir& d, const ExportResult&) {
              CHECK(independentlyDecodePython(d.filePath(QStringLiteral("qa20.tif")), 300));
          });
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("LibreXpressPhase84C"));
    QApplication::setApplicationName(QStringLiteral("ExportAppIntegrationTest"));
    QSettings().clear();

    const Scenario scenarios[] = {
        {"Composite CMYK", "phase8/p8_cmyk_steps.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 300},
        {"Composite RGB", "phase8/p8_cmyk_steps.pdf", TiffColorMode::CompositeRgb, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 600},
        {"Composite grayscale", "cmyk_spot_test.pdf", TiffColorMode::Gray},
        {"Four process plates", "cmyk_spot_test.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, true},
        {"Selected spot plates", "cmyk_spot_test.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, true},
        {"White, varnish and technical inks", "phase8/p8_spot.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, false, true},
        {"8-bit positive output", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, true},
        {"8-bit negative output", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, true, false, false, false, true},
        {"1-bit threshold with Group 4", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits1, TiffCompression::CcittG4, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, true},
        {"Horizontal mirror", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, true, false, false, true},
        {"Vertical mirror", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, true, false, true},
        {"Both mirror axes", "phase8/p8_cmyk_steps.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, true, true, false, true},
        {"Multi-page composite TIFF", "phase8/p8_geometry.pdf", TiffColorMode::CompositeRgb, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "All pages"},
        {"Multi-page TIFF per ink", "phase8/p8_geometry.pdf", TiffColorMode::Plates, TiffLayout::FilePerInk, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "All pages", {}, false, false, false, false, true},
        {"Mixed page dimensions", "phase8/p8_geometry.pdf", TiffColorMode::Gray, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "All pages"},
        {"Explicit page range", "bleed_mixed_2page.pdf", TiffColorMode::CompositeRgb, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Page range", "2"},
        {"BleedBox export", "page_boxes_phase2.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Bleed},
        {"Accepted After preview", "cmyk_spot_test.pdf"},
        {"Existing-file collision protection", "cmyk_spot_test.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, false, false, false, false, true},
        {"Unsupported high-resolution request", "phase8/p8_cmyk_steps.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, false, false, false, true},
        {"Cancellation", "cmyk_spot_test.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 1200, "Current page", {}, false, false, false, false, false, false, false, false, false, true},
        {"Controlled failure and transaction cleanup", "cmyk_spot_test.pdf", TiffColorMode::CompositeCmyk, TiffLayout::SingleFile, TiffBitDepth::Bits8, TiffCompression::Lzw, PageBoxKind::Crop, 72, "Current page", {}, false, false, false, false, false, false, false, false, false, false, true},
        {"Composite 1-bit grayscale with Group 4", "cmyk_spot_test.pdf", TiffColorMode::Gray, TiffLayout::SingleFile, TiffBitDepth::Bits1, TiffCompression::CcittG4, PageBoxKind::Crop, 72},
    };

    MainWindow window;
    window.resize(1400, 900);
    window.show();
    const int onlyCase = argc > 1 ? std::atoi(argv[1]) : 0;
    int index = 0;
    int executed = 0;
    for (const Scenario& scenario : scenarios) {
        ++index;
        if (onlyCase == 0 || onlyCase == index) {
            ++executed;
            runScenario(window, scenario, index);
        }
    }
    if (onlyCase == 0) {
        runLifecycleChecks(window);
        runQr5aAppScenarios(window);
        runQr5bQaPresetScenarios(window);
    }

    std::printf("Application integration: %d scenarios; libtiff files=%llu; independent Python decodes=%llu; MuPDF fax decodes=%llu; decoded samples=%llu; nonzero bytes=%llu; failures=%d\n",
                executed, static_cast<unsigned long long>(verifiedFiles),
                static_cast<unsigned long long>(independentPythonDecodes),
                static_cast<unsigned long long>(independentMuPdfFaxDecodes),
                static_cast<unsigned long long>(decodedSamples),
                static_cast<unsigned long long>(nonzeroSamples), failures);
    if (onlyCase == 19 || onlyCase == 20) {
        CHECK(verifiedFiles == 0 && decodedSamples == 0);
    } else {
        CHECK(verifiedFiles > 0 && decodedSamples > 0 && nonzeroSamples > 0);
    }
    if (onlyCase == 0)
        CHECK(independentPythonDecodes > 0 && independentMuPdfFaxDecodes > 0);
    else if (onlyCase == 9)
        CHECK(independentMuPdfFaxDecodes > 0);
    else if (onlyCase != 19 && onlyCase != 20)
        CHECK(independentPythonDecodes > 0);
    return failures == 0 ? 0 : 1;
}
