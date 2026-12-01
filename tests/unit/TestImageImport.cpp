// Image import through the real WorkspaceState: decoded pixels and alpha,
// centred placement, new-layer insertion, undo/redo, save/reopen, open as a
// separate document, and rejection of files the build cannot decode.
#include <QtTest/QtTest>

#include "app/LevelsController.h"
#include "app/WorkspaceState.h"
#include "canvas/CanvasDocument.h"
#include "history/UndoStack.h"
#include "layers/Layer.h"
#include "layers/LayerModel.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QByteArray>
#include <cstdint>
#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(Q_OS_LINUX)
#include <cstdio>
#endif

using namespace komapaint;

class TestImageImport : public QObject
{
    Q_OBJECT
private slots:
    void largeOpaqueImageIsNotRejectedByAFixedLayerBudget();
    void failedPlacementPreservesDocumentAndHistory();
    void importedPixelsAlphaAndPlacement();
    void undoRedoAndSaveReopen();
    void openImageAsSeparateDocument();
    void multipleImagesBecomePredictableLayers();
    void oversizedImageKeepsOriginalResolutionInAnExtendedLayer();
    void importedLayerWorksWithLevelsAndBrushTips();
    void formatsImportWhenDecodersAreAvailable();
    void unsupportedAndCorruptFilesAreRejected();
};

namespace {

QString writePng(const QTemporaryDir& dir, const QString& name, int width, int height,
                 const QColor& colour, QImage* out = nullptr)
{
    QImage image(width, height, QImage::Format_RGBA8888);
    image.fill(colour);
    if (out) *out = image;
    const QString path = dir.filePath(name);
    if (!image.save(path, "PNG")) return {};
    return path;
}

QString writeMixedAlphaPng(const QTemporaryDir& dir, const QString& name)
{
    QImage image(8, 6, QImage::Format_RGBA8888);
    image.fill(Qt::transparent);
    image.setPixelColor(0, 0, QColor(255, 0, 0, 255));
    image.setPixelColor(1, 0, QColor(0, 255, 0, 128));
    image.setPixelColor(2, 0, QColor(0, 0, 255, 0));
    const QString path = dir.filePath(name);
    return image.save(path, "PNG") ? path : QString();
}

Layer* activeLayer(WorkspaceState& workspace)
{
    return workspace.layers()->layerAt(workspace.layers()->activeLayerIndex());
}

// Writes a solid 24-bit BMP by streaming one row at a time. This lets a large
// import test set up a >256 MiB image without first allocating another full
// QImage and without a multi-hundred-megabyte compressed fixture in the repo.
bool writeLargeSolidBmp(const QString& path, int width, int height,
                        uchar red, uchar green, uchar blue)
{
    const int rowBytes = width * 3;
    const int stride = (rowBytes + 3) & ~3;
    const quint64 fileSize = 54ULL + quint64(stride) * quint64(height);
    if (width <= 0 || height <= 0 || fileSize > 0xffffffffULL) return false;
    QByteArray header(54, '\0');
    auto put16 = [&header](int offset, quint16 value) {
        header[offset] = char(value & 0xff);
        header[offset + 1] = char((value >> 8) & 0xff);
    };
    auto put32 = [&header](int offset, quint32 value) {
        for (int i = 0; i < 4; ++i) header[offset + i] = char((value >> (8 * i)) & 0xff);
    };
    header[0] = 'B';
    header[1] = 'M';
    put32(2, quint32(fileSize));
    put32(10, 54);
    put32(14, 40);
    put32(18, quint32(width));
    put32(22, quint32(height));
    put16(26, 1);
    put16(28, 24);
    put32(30, 0);                 // BI_RGB
    put32(34, quint32(stride) * quint32(height));
    put32(38, 2835);
    put32(42, 2835);
    QByteArray row(stride, '\0');
    for (int x = 0; x < width; ++x) {
        row[x * 3] = char(blue);
        row[x * 3 + 1] = char(green);
        row[x * 3 + 2] = char(red);
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(header) != header.size()) return false;
    for (int y = 0; y < height; ++y) {
        if (file.write(row) != row.size()) return false;
    }
    return file.flush();
}

quint64 currentResidentBytes()
{
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters))) return 0;
    return counters.WorkingSetSize;
#elif defined(Q_OS_LINUX)
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f)) {
            if (std::sscanf(line, "VmRSS: %llu kB", &kb) == 1) {
                std::fclose(f);
                return kb * 1024ULL;
            }
        }
        std::fclose(f);
    }
    return 0;
#else
    return 0;
#endif
}

quint64 peakResidentBytes()
{
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters))) return 0;
    return counters.PeakWorkingSetSize;
#elif defined(Q_OS_LINUX)
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f)) {
            if (std::sscanf(line, "VmHWM: %llu kB", &kb) == 1) {
                std::fclose(f);
                return kb * 1024ULL;
            }
        }
        std::fclose(f);
    }
    return 0;
#else
    return 0;
#endif
}

}  // namespace

void TestImageImport::largeOpaqueImageIsNotRejectedByAFixedLayerBudget()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("large-solid.bmp"));
    // 8193 x 8193 needs 33 x 33 opaque tiles (about 272 MiB). The old fixed
    // 256 MiB store ceiling rejected the 1025th tile with "not enough memory"
    // even though this image is well within the machine's capacity.
    QVERIFY(writeLargeSolidBmp(path, 8193, 8193, 10, 20, 30));

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(64, 64, true, Qt::white));
    auto* original = activeLayer(workspace);
    QVERIFY(original);
    QCOMPARE(original->tiles().setPixel({28, 21}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);

    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QSignalSpy failures(&workspace, &WorkspaceState::fileErrorOccurred);
    const quint64 before = currentResidentBytes();
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() + failures.count() > 0, 120000);
    QVERIFY2(failures.isEmpty(), qPrintable(failures.isEmpty() ? QString()
        : failures.first().at(0).toString()));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(workspace.layers()->rowCount(), 2);
    auto* imported = workspace.layers()->layerAt(0);
    QVERIFY(imported);
    QCOMPARE(imported->tiles().geometry().width(), std::int64_t(8193));
    QCOMPARE(imported->tiles().geometry().height(), std::int64_t(8193));
    QCOMPARE(quint64(imported->tiles().allocatedTiles()), quint64{33 * 33});
    QCOMPARE(imported->tiles().pixel({0, 0}).value(), 0xff0a141eU);
    QCOMPARE(imported->tiles().pixel({5000, 5000}).value(), 0xff0a141eU);
    QCOMPARE(imported->tiles().pixel({8192, 8192}).value(), 0xff0a141eU);
    QCOMPARE(original->tiles().pixel({28, 21}).value(), 0xff0000ffU);
    QVERIFY(workspace.history()->canUndo());
    QCOMPARE(workspace.history()->undoText(), QStringLiteral("Import image"));

    const quint64 peak = peakResidentBytes();
    const quint64 delta = peak > before ? peak - before : 0;
    qInfo().noquote() << QStringLiteral("MEASURE image_import_peak_delta_mb %1")
                             .arg(double(delta) / (1024.0 * 1024.0), 0, 'f', 1);
    // The decoded image plus its sparse tiles are two representations by
    // design; a third/fourth full-size copy would indicate a regression.
    const quint64 dataBytes = 8193ULL * 8193ULL * 4ULL;
    QVERIFY(delta == 0 || delta < dataBytes * 4ULL);
}

void TestImageImport::failedPlacementPreservesDocumentAndHistory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("blocked.png"), 8, 6,
                                  QColor(255, 0, 0, 255));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(64, 48, true, Qt::white));
    auto* original = activeLayer(workspace);
    QVERIFY(original);
    QCOMPARE(original->tiles().setPixel({10, 10}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    const int originalRows = workspace.layers()->rowCount();
    auto budget = workspace.layers()->documentBudget();
    // The existing tile is allowed, but a new layer's first tile is not.
    QVERIFY(budget->setLimit(budget->usedBytes()));
    workspace.document()->setModified(false);

    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QSignalSpy failures(&workspace, &WorkspaceState::fileErrorOccurred);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(failures.count() > 0, 5000);
    QCOMPARE(workspace.layers()->rowCount(), originalRows);
    QCOMPARE(original->tiles().pixel({10, 10}).value(), 0xff123456U);
    QCOMPARE(workspace.layers()->activeLayerIndex(), 0);
    QVERIFY(!workspace.document()->isModified());
    QVERIFY(!workspace.history()->canUndo());
    QCOMPARE(finished.count(), 0);
    QVERIFY2(failures.first().at(0).toString().contains(QStringLiteral("memory"), Qt::CaseInsensitive),
             qPrintable(failures.first().at(0).toString()));
}

void TestImageImport::importedPixelsAlphaAndPlacement()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writeMixedAlphaPng(dir, QStringLiteral("sample.png"));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(64, 48, true, Qt::white));
    auto* original = activeLayer(workspace);
    QVERIFY(original);
    QCOMPARE(original->tiles().setPixel({28, 21}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);

    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QSignalSpy failures(&workspace, &WorkspaceState::fileErrorOccurred);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(QUrl::fromLocalFile(path).toString())}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QCOMPARE(failures.count(), 0);
    QCOMPARE(workspace.layers()->rowCount(), 2);

    auto* imported = workspace.layers()->layerAt(0);
    QVERIFY(imported);
    QCOMPARE(imported->name(), QStringLiteral("Imported sample"));
    // 8x6 image centred in a 64x48 canvas: top-left (28,21). The image is
    // placed 1:1; no resampling is allowed for an image that already fits.
    QCOMPARE(imported->tiles().pixel({28, 21}).value(), 0xffff0000U);
    QCOMPARE(imported->tiles().pixel({29, 21}).value(), 0x80008000U); // green, alpha 128, premultiplied
    QCOMPARE(imported->tiles().pixel({30, 21}).value(), 0u);           // fully transparent source pixel
    QCOMPARE(imported->tiles().pixel({0, 0}).value(), 0u);
    QCOMPARE(original->tiles().pixel({28, 21}).value(), 0xff0000ffU);
}

void TestImageImport::undoRedoAndSaveReopen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writeMixedAlphaPng(dir, QStringLiteral("undo.png"));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(64, 48, true, Qt::white));
    QCOMPARE(workspace.layers()->rowCount(), 1);

    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QCOMPARE(workspace.layers()->rowCount(), 2);
    QVERIFY(workspace.history()->canUndo());
    QCOMPARE(workspace.history()->undoText(), QStringLiteral("Import image"));

    workspace.history()->undo();
    QCOMPARE(workspace.layers()->rowCount(), 1);
    QVERIFY(workspace.history()->canRedo());
    QCOMPARE(workspace.history()->redoText(), QStringLiteral("Import image"));

    workspace.history()->redo();
    QCOMPARE(workspace.layers()->rowCount(), 2);
    auto* imported = workspace.layers()->layerAt(0);
    QVERIFY(imported);
    QCOMPARE(imported->tiles().pixel({28, 21}).value(), 0xffff0000U);
    QCOMPARE(imported->tiles().pixel({29, 21}).value(), 0x80008000U);

    const QString projectPath = dir.filePath(QStringLiteral("imported.koma"));
    QVERIFY2(workspace.saveToPath(projectPath), "save failed");
    WorkspaceState reopened;
    QVERIFY2(reopened.openFromPath(projectPath), "reopen failed");
    QCOMPARE(reopened.layers()->rowCount(), 2);
    auto* reopenedImported = reopened.layers()->layerAt(0);
    QVERIFY(reopenedImported);
    QCOMPARE(reopenedImported->name(), QStringLiteral("Imported undo"));
    QCOMPARE(reopenedImported->tiles().pixel({28, 21}).value(), 0xffff0000U);
    QCOMPARE(reopenedImported->tiles().pixel({29, 21}).value(), 0x80008000U);
}

void TestImageImport::openImageAsSeparateDocument()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("standalone.png"), 20, 10, QColor(10, 20, 30, 255));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QVERIFY(workspace.openImageFilesAsDocuments(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QVERIFY(workspace.document());
    QCOMPARE(workspace.document()->width(), 20);
    QCOMPARE(workspace.document()->height(), 10);
    QCOMPARE(workspace.layers()->rowCount(), 1);
    QVERIFY(workspace.currentFile().isEmpty());
    auto* layer = workspace.layers()->layerAt(0);
    QVERIFY(layer);
    QCOMPARE(layer->name(), QStringLiteral("Imported standalone"));
    QCOMPARE(layer->tiles().pixel({0, 0}).value(), 0xff0a141eU);
}

void TestImageImport::multipleImagesBecomePredictableLayers()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString red = writePng(dir, QStringLiteral("first.png"), 4, 4, QColor(255, 0, 0, 255));
    const QString green = writePng(dir, QStringLiteral("second.png"), 4, 4, QColor(0, 255, 0, 255));
    QVERIFY(!red.isEmpty() && !green.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(32, 32, true, Qt::white));
    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(red), QVariant(green)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QCOMPARE(workspace.layers()->rowCount(), 3);
    // Imports finish in the order they were dropped. Each one is inserted
    // above the active layer, so the second file ends up above the first.
    QCOMPARE(workspace.layers()->layerAt(0)->name(), QStringLiteral("Imported second"));
    QCOMPARE(workspace.layers()->layerAt(1)->name(), QStringLiteral("Imported first"));
    QCOMPARE(workspace.layers()->layerAt(0)->tiles().pixel({14, 14}).value(), 0xff00ff00U);
    QCOMPARE(workspace.layers()->layerAt(1)->tiles().pixel({14, 14}).value(), 0xffff0000U);
    QCOMPARE(workspace.layers()->layerAt(2)->tiles().pixel({14, 14}).value(), 0u);
}

void TestImageImport::oversizedImageKeepsOriginalResolutionInAnExtendedLayer()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("large.png"), 128, 96, QColor(255, 128, 0, 255));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(64, 48, true, Qt::white));
    auto* original = activeLayer(workspace);
    QVERIFY(original);
    QCOMPARE(original->tiles().setPixel({28, 21}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);

    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    QCOMPARE(workspace.layers()->rowCount(), 2);
    auto* imported = workspace.layers()->layerAt(0);
    QVERIFY(imported);
    // No resampling: all 128 x 96 source pixels are present, including those
    // outside the 64 x 48 canvas. The canvas itself is unchanged.
    QCOMPARE(imported->tiles().geometry().width(), std::int64_t(128));
    QCOMPARE(imported->tiles().geometry().height(), std::int64_t(96));
    QCOMPARE(workspace.document()->width(), 64);
    QCOMPARE(workspace.document()->height(), 48);
    QCOMPARE(imported->tiles().pixel({0, 0}).value(), 0xffff8000U);
    QCOMPARE(imported->tiles().pixel({63, 47}).value(), 0xffff8000U);
    QCOMPARE(imported->tiles().pixel({100, 80}).value(), 0xffff8000U);
    QCOMPARE(imported->tiles().pixel({127, 95}).value(), 0xffff8000U);
    // Existing artwork was not moved, clipped or replaced by the expansion.
    QCOMPARE(original->tiles().geometry().width(), std::int64_t(128));
    QCOMPARE(original->tiles().pixel({28, 21}).value(), 0xff0000ffU);
    const auto summary = finished.takeFirst().at(0).toString();
    QVERIFY2(summary.contains(QStringLiteral("original resolution")), qPrintable(summary));
    QVERIFY2(!summary.contains(QStringLiteral("scaled")), qPrintable(summary));

    // The full-resolution extent and all pixels survive the native format.
    const QString projectPath = dir.filePath(QStringLiteral("large.koma"));
    QVERIFY2(workspace.saveToPath(projectPath), "save failed");
    WorkspaceState reopened;
    QVERIFY2(reopened.openFromPath(projectPath), "reopen failed");
    auto* reopenedImported = reopened.layers()->layerAt(0);
    QVERIFY(reopenedImported);
    QCOMPARE(reopenedImported->tiles().geometry().width(), std::int64_t(128));
    QCOMPARE(reopenedImported->tiles().geometry().height(), std::int64_t(96));
    QCOMPARE(reopenedImported->tiles().pixel({100, 80}).value(), 0xffff8000U);
    QCOMPARE(reopenedImported->tiles().pixel({127, 95}).value(), 0xffff8000U);
}

void TestImageImport::importedLayerWorksWithLevelsAndBrushTips()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = writePng(dir, QStringLiteral("levels.png"), 4, 4, QColor(128, 128, 128, 255));
    QVERIFY(!path.isEmpty());

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(32, 32, true, Qt::white));
    QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
    QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1, 5000);
    auto* imported = workspace.layers()->layerAt(0);
    QVERIFY(imported);
    QCOMPARE(imported->tiles().pixel({14, 14}).value(), 0xff808080U);

    // The imported layer is an ordinary raster layer: Levels applies to it,
    // creates one undo step, and undo/redo restores the imported pixels.
    QVERIFY(workspace.beginLevels());
    workspace.levels()->setInputWhite(128);
    workspace.levels()->previewNow();
    QCOMPARE(imported->tiles().pixel({14, 14}).value(), 0xffffffffU);
    QVERIFY(workspace.levels()->apply());
    QCOMPARE(workspace.history()->undoText(), QStringLiteral("Levels"));
    workspace.history()->undo();
    QCOMPARE(imported->tiles().pixel({14, 14}).value(), 0xff808080U);
    workspace.history()->redo();
    QCOMPARE(imported->tiles().pixel({14, 14}).value(), 0xffffffffU);

    // And it is a valid Brush Tip Creation source, with no extra special case.
    const QVariantMap tip = workspace.createBrushTipSource(QStringLiteral("current"), false,
                                                           QStringLiteral("colour"));
    QVERIFY2(tip.value(QStringLiteral("ok")).toBool(),
             qPrintable(tip.value(QStringLiteral("error")).toString()));
    QVERIFY(tip.value(QStringLiteral("width")).toInt() > 0);
    QVERIFY(!tip.value(QStringLiteral("png")).toString().isEmpty());
}

void TestImageImport::formatsImportWhenDecodersAreAvailable()
{
    // Claims must follow the decoders this Qt build really has. A missing
    // WebP/TIFF plugin is skipped rather than silently treated as success.
    const QStringList candidates{QStringLiteral("PNG"), QStringLiteral("JPEG"),
                                 QStringLiteral("BMP"), QStringLiteral("WEBP"),
                                 QStringLiteral("TIFF")};
    for (const QString& format : candidates) {
        const QByteArray name = format.toLatin1();
        const bool reader = QImageReader::supportedImageFormats().contains(name.toLower());
        const bool writer = QImageWriter::supportedImageFormats().contains(name.toLower());
        if (!reader || !writer) {
            qInfo() << "Skipping unavailable image decoder:" << format;
            continue;
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString suffix = format.toLower();
        if (format == QStringLiteral("JPEG")) suffix = QStringLiteral("jpg");
        if (format == QStringLiteral("TIFF")) suffix = QStringLiteral("tiff");
        const QString path = dir.filePath(QStringLiteral("format.%1").arg(suffix));
        QImage source(8, 6, QImage::Format_RGB32);
        source.fill(QColor(12, 34, 56));
        QVERIFY2(source.save(path, name.constData()), qPrintable(QStringLiteral("could not write ") + format));

        WorkspaceState workspace;
        QVERIFY(workspace.newDocument(32, 32, true, Qt::white));
        QSignalSpy finished(&workspace, &WorkspaceState::imageImportFinished);
        QSignalSpy failures(&workspace, &WorkspaceState::fileErrorOccurred);
        QVERIFY(workspace.importImageFiles(QVariantList{QVariant(path)}));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() + failures.count() > 0, 5000);
        QVERIFY2(failures.isEmpty(), qPrintable(format + QStringLiteral(": ")
            + (failures.isEmpty() ? QString() : failures.first().at(0).toString())));
        QCOMPARE(workspace.layers()->rowCount(), 2);
        auto* imported = workspace.layers()->layerAt(0);
        QVERIFY(imported);
        // Lossy formats are allowed to change exact channel values; what
        // matters here is that the decoder produced real, opaque artwork.
        const auto decoded = imported->tiles().pixel({14, 14});
        QVERIFY(decoded.has_value());
        QVERIFY((decoded.value() >> 24) == 0xffU);
        QVERIFY((decoded.value() & 0x00ffffffU) != 0U);
    }
}

void TestImageImport::unsupportedAndCorruptFilesAreRejected()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString corrupt = dir.filePath(QStringLiteral("not-an-image.png"));
    QFile file(corrupt);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("this is not a PNG");
    file.close();

    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(32, 32, true, Qt::white));
    QSignalSpy failures(&workspace, &WorkspaceState::fileErrorOccurred);
    QVERIFY(!workspace.importImageFiles(QVariantList{QVariant(corrupt)}));
    QCOMPARE(failures.count(), 1);
    QCOMPARE(workspace.layers()->rowCount(), 1);
    QVERIFY(!workspace.history()->canUndo());
    QVERIFY(failures.takeFirst().at(0).toString().contains(QStringLiteral("not an image")));
}

QTEST_MAIN(TestImageImport)
#include "TestImageImport.moc"
