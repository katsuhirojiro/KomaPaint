#include <QtTest/QtTest>
#include "files/DocumentFile.h"
#include "app/WorkspaceState.h"
#include "app/PlatformFileAccess.h"
#include <QBuffer>
#include <QSaveFile>
#include "canvas/CanvasDocument.h"
#include "layers/LayerModel.h"
#include "layers/Layer.h"
#include <QTemporaryDir>
#include <QFile>
#include <QSignalSpy>
#include <QUrl>
#include <algorithm>
#include <cstring>
#include <utility>
#include <memory>
#include <limits>

using namespace komapaint;

// Builds candidate files with full control over every byte, then fixes the
// trailing CRC-32 so structural (not checksum) validation is what fails.
struct FileBuilder {
    QByteArray bytes;
    void raw(const char* data, qsizetype size) { bytes.append(data, size); }
    void u8(quint8 v) { bytes.append(static_cast<char>(v)); }
    void u16(quint16 v) { for (int i = 0; i < 2; ++i) bytes.append(static_cast<char>((v >> (8 * i)) & 0xff)); }
    void u32(quint32 v) { for (int i = 0; i < 4; ++i) bytes.append(static_cast<char>((v >> (8 * i)) & 0xff)); }
    void u64(quint64 v) { for (int i = 0; i < 8; ++i) bytes.append(static_cast<char>((v >> (8 * i)) & 0xff)); }
    void dbl(double v) { quint64 bits; std::memcpy(&bits, &v, sizeof(bits)); u64(bits); }
    void utf8(const QString& s) { const auto b = s.toUtf8(); u32(static_cast<quint32>(b.size())); raw(b.constData(), b.size()); }
    void utf8Raw(const QByteArray& b, quint32 declaredLength) { u32(declaredLength); raw(b.constData(), b.size()); }
    QByteArray finish() const {
        QByteArray out = bytes;
        const quint32 crc = DocumentFile::crc32(bytes);
        for (int i = 0; i < 4; ++i) out.append(static_cast<char>((crc >> (8 * i)) & 0xff));
        return out;
    }
};

// The illustration document body (shared by the v1 flat format and the v2
// project envelope).
static QByteArray illustrationPayload()
{
    FileBuilder b;
    b.u32(4); b.u32(4);          // 4 x 4 canvas
    b.dbl(300.0);                // dpi
    b.u8(1);                     // transparent background
    b.u32(0xffffffffU);          // background colour (opaque, required)
    b.utf8(QStringLiteral(""));  // title
    b.u32(0);                    // active layer
    b.u32(1);                    // one layer
    b.utf8(QStringLiteral("Layer 1"));
    b.u8(1); b.u8(0);            // visible, not locked
    b.dbl(1.0);                  // opacity
    b.u32(0);                    // no tile rectangles
    return b.bytes;
}

// Wraps a payload in the version 2 project envelope (CRC-32 trailer included).
static QByteArray toVersion2Envelope(const QByteArray& payload)
{
    FileBuilder b;
    b.raw("KOMAPAINT", 9);
    b.u16(2);                    // envelope version
    b.u32(1);                    // one document
    b.u8(1);                     // kind: illustration
    b.u64(static_cast<quint64>(payload.size()));
    b.raw(payload.constData(), payload.size());
    b.u32(0);                    // asset count (shared assets unused)
    return b.finish();
}

static QByteArray minimalValidV1()
{
    FileBuilder b;
    b.raw("KOMAPAINT", 9);
    b.u16(1);                    // legacy version 1 flat layout
    const QByteArray payload = illustrationPayload();
    b.raw(payload.constData(), payload.size());
    return b.finish();
}

static QByteArray minimalValidV2()
{
    return toVersion2Envelope(illustrationPayload());
}

// A minimal, well-formed illustration at any legacy envelope version. Later
// fields are added exactly where the loader gates them, so this also exercises
// the v4 material sentinel, the v5/v6 lifecycle table and v7/v8 layer geometry.
static QByteArray minimalValidVersion(quint16 version)
{
    FileBuilder payload;
    payload.u32(4); payload.u32(4);
    payload.dbl(300.0);
    payload.u8(1);
    payload.u32(0xffffffffU);
    payload.utf8(QStringLiteral(""));
    payload.u32(0);
    payload.u32(1);
    payload.utf8(QStringLiteral("Layer 1"));
    payload.u8(1); payload.u8(0);
    payload.dbl(1.0);
    if (version >= DocumentFile::LayerMetadataVersion) {
        payload.u8(0);           // blend mode
        payload.u8(0);           // colour label
    }
    if (version >= DocumentFile::LayerExtentVersion) {
        payload.u32(4); payload.u32(4);
    }
    if (version >= DocumentFile::LayerOriginVersion) {
        payload.u64(0); payload.u64(0);
    }
    payload.u32(0);              // no tile rectangles
    if (version >= DocumentFile::MaterialVersion) {
        payload.u64(1);          // composition table: sentinel only
        payload.utf8(QStringLiteral(""));
        payload.u64(0);
        payload.u64(0);          // no material pixels
    }
    if (version >= DocumentFile::SurfaceVersion) {
        payload.utf8(QStringLiteral("paper"));
        payload.utf8(QStringLiteral("Paper"));
        for (int i = 0; i < 9; ++i) payload.dbl(0.5);
        payload.dbl(1.0);        // drying acceleration
        for (int i = 0; i < 4; ++i) payload.dbl(0.5);
    }

    FileBuilder file;
    file.raw("KOMAPAINT", 9);
    file.u16(version);
    file.u32(1);
    file.u8(1);
    file.u64(static_cast<quint64>(payload.bytes.size()));
    file.raw(payload.bytes.constData(), payload.bytes.size());
    file.u32(0);                 // asset count
    return file.finish();
}


static quint16 fileVersion(const QByteArray& bytes)
{
    if (bytes.size() < 11) return 0;
    return static_cast<quint16>(static_cast<quint8>(bytes[9]))
        | (static_cast<quint16>(static_cast<quint8>(bytes[10])) << 8);
}

static quint32 readU32At(const QByteArray& bytes, qsizetype offset)
{
    if (offset < 0 || offset + 4 > bytes.size()) return 0;
    return static_cast<quint32>(static_cast<quint8>(bytes[offset]))
        | (static_cast<quint32>(static_cast<quint8>(bytes[offset + 1])) << 8)
        | (static_cast<quint32>(static_cast<quint8>(bytes[offset + 2])) << 16)
        | (static_cast<quint32>(static_cast<quint8>(bytes[offset + 3])) << 24);
}

static void writeU32At(QByteArray& bytes, qsizetype offset, quint32 value)
{
    for (int i = 0; i < 4; ++i)
        bytes[offset + i] = static_cast<char>((value >> (8 * i)) & 0xff);
}

static QByteArray withCrc(QByteArray content)
{
    const quint32 crc = DocumentFile::crc32(content);
    for (int i = 0; i < 4; ++i)
        content.append(static_cast<char>((crc >> (8 * i)) & 0xff));
    return content;
}

static QByteArray appendUnknownExtension(const QByteArray& file, const QByteArray& tag,
                                         const QByteArray& payload)
{
    Q_ASSERT(file.size() > 32);
    const quint64 payloadLength = static_cast<quint64>(readU32At(file, 16))
        | (static_cast<quint64>(readU32At(file, 20)) << 32);
    const qsizetype payloadEnd = 24 + static_cast<qsizetype>(payloadLength);
    const qsizetype extensionCountOffset = payloadEnd + 4;
    QByteArray content = file.left(file.size() - 4);
    const quint32 count = readU32At(content, extensionCountOffset);
    writeU32At(content, extensionCountOffset, count + 1);
    content.append(tag);
    FileBuilder length;
    length.u32(0);                 // flags
    length.u64(static_cast<quint64>(payload.size()));
    content.append(length.bytes);
    content.append(payload);
    return withCrc(content);
}

static bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    return f.write(bytes) == bytes.size();
}

// A provider-like blocking device with valid bytes but no size metadata.
class UnknownSizeReadDevice : public QIODevice
{
public:
    explicit UnknownSizeReadDevice(QByteArray bytes, bool failAfterFirstRead = false)
        : m_bytes(std::move(bytes)), m_fail(failAfterFirstRead) { open(ReadOnly | Unbuffered); }
    qint64 size() const override { return 0; }
protected:
    qint64 readData(char* data, qint64 maxSize) override {
        if (m_fail && m_offset > 0) return -1;
        if (m_offset >= m_bytes.size()) return 0;
        const qint64 n = std::min<qint64>({maxSize, 32, m_bytes.size() - m_offset});
        std::memcpy(data, m_bytes.constData() + m_offset, static_cast<size_t>(n));
        m_offset += n;
        return n;
    }
    qint64 writeData(const char*, qint64) override { return -1; }
private:
    QByteArray m_bytes;
    qint64 m_offset = 0;
    bool m_fail;
};

class TestDocumentFile : public QObject
{
    Q_OBJECT
private slots:
    void roundTripsPixelsAndMetadata();
    void negativeStorageOriginRoundTrips();
    void emptyDocumentRoundTrip();
    void tileBoundariesAndPartialTiles();
    void corruptedFilesAreRejected();
    void structurallyInvalidFilesAreRejected();
    void failedSaveLeavesPreviousFileUntouched();
    void workspaceSaveOpenFlow();
    void workspaceProductionOpenRouting();
    void providerUnknownSizeStream();
    void saveWritesVersion2Envelope();
    void legacyVersion1FilesOpen();
    void legacyVersion1ResaveWritesVersion2();
    void legacyVersion1CorruptionRejected();
    void extendedLayerMetadataRoundTripAndValidation();
    void saveRejectsUnrepresentableDocumentsWithoutChangingFile();
    void transparentBackgroundPreservesHiddenColor();
    void openLoadsSparseTileArtworkWithoutAFixedLayerCap();
    void legacyVersions2Through8Open();
    void v9FoldersReferencesAndUnknownExtensionsRoundTrip();
    void v9NestedHierarchyAndReferenceFlagsRoundTrip();
    void v9SaveFailureLeavesPreviousFileUntouched();
    void v9RejectsInvalidExtensionTable();
};

void TestDocumentFile::negativeStorageOriginRoundTrips()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("negative-origin.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(64, 64));
        doc.setTransparentBackground(true);
        auto* layer = doc.layers()->layerAt(0);
        QVERIFY2(doc.layers()->expandStorage(TileRect{-300, -200, 64, 64}), "expand storage");
        QCOMPARE(static_cast<qint64>(layer->tiles().geometry().left()), qint64{-512});
        QCOMPARE(static_cast<qint64>(layer->tiles().geometry().top()), qint64{-256});
        QCOMPARE(layer->tiles().setPixel({-300, -200}, 0xff112233U), SparseTileStore::WriteResult::Changed);
        QCOMPARE(layer->tiles().setPixel({-1, -1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
        QCOMPARE(layer->tiles().setPixel({0, 0}, 0xff445566U), SparseTileStore::WriteResult::Changed);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->width(), 64);
    QCOMPARE(loaded->height(), 64);
    const auto* layer = loaded->layers()->layerAt(0);
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().left()), qint64{-512});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().top()), qint64{-256});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().right()), qint64{64});
    QCOMPARE(static_cast<qint64>(layer->tiles().geometry().bottom()), qint64{64});
    QCOMPARE(layer->tiles().pixel({-300, -200}).value_or(0U), 0xff112233U);
    QCOMPARE(layer->tiles().pixel({-1, -1}).value_or(0U), 0x80402010U);
    QCOMPARE(layer->tiles().pixel({0, 0}).value_or(0U), 0xff445566U);
    QCOMPARE(static_cast<qint64>(loaded->layers()->storageBounds().left), qint64{-512});
    QCOMPARE(static_cast<qint64>(loaded->layers()->storageBounds().top), qint64{-256});
}

void TestDocumentFile::roundTripsPixelsAndMetadata()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("roundtrip.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(300, 200));
        doc.setTransparentBackground(false);
        doc.setBackgroundColor(Qt::darkGreen);
        doc.setDpi(150.5);
        doc.setTitle(QStringLiteral("My piece"));
        auto* base = doc.layers()->layerAt(0);
        base->setName(QStringLiteral("Base"));
        base->setLocked(true);
        base->tiles().setPixel({280, 190}, 0x80402010U); // partial alpha
        base->tiles().setPixel({0, 0}, 0xff010203U);
        doc.layers()->addLayer();
        auto* ink = doc.layers()->layerAt(doc.layers()->rowCount() - 1);
        ink->setName(QStringLiteral("Ink"));
        ink->setVisible(false);
        ink->setOpacity(0.5);
        ink->tiles().setPixel({10, 10}, 0x80808080U); // premultiplied: channels must not exceed alpha
        doc.layers()->setActiveLayerIndex(doc.layers()->rowCount() - 1);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->width(), 300);
    QCOMPARE(loaded->height(), 200);
    QCOMPARE(loaded->dpi(), 150.5);
    QVERIFY(!loaded->hasTransparentBackground());
    QCOMPARE(loaded->backgroundColor(), QColor(Qt::darkGreen));
    QCOMPARE(loaded->title(), QStringLiteral("My piece"));
    QVERIFY(!loaded->isModified());
    QCOMPARE(loaded->layers()->rowCount(), 2);
    auto* base = loaded->layers()->layerAt(0);
    auto* ink = loaded->layers()->layerAt(1);
    QCOMPARE(base->name(), QStringLiteral("Base"));
    QVERIFY(base->isLocked());
    QVERIFY(base->isVisible());
    QCOMPARE(base->opacity(), 1.0);
    QCOMPARE(ink->name(), QStringLiteral("Ink"));
    QVERIFY(!ink->isVisible());
    QCOMPARE(ink->opacity(), 0.5);
    QCOMPARE(loaded->layers()->activeLayerIndex(), 1);
    QCOMPARE(base->tiles().pixel({280, 190}).value(), 0x80402010U);
    QCOMPARE(base->tiles().pixel({0, 0}).value(), 0xff010203U);
    QCOMPARE(ink->tiles().pixel({10, 10}).value(), 0x80808080U);
    QCOMPARE(ink->tiles().pixel({280, 190}).value(), 0U); // layers stay isolated
    QCOMPARE(base->tiles().pixel({100, 100}).value(), 0U);
}

void TestDocumentFile::emptyDocumentRoundTrip()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("empty.koma"));
    {
        CanvasDocument doc; // default 1600x1200, transparent, one empty layer
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->rowCount(), 1);
    QCOMPARE(loaded->layers()->layerAt(0)->tiles().allocatedTiles(), size_t(0));
    QVERIFY(!loaded->isModified());
    QCOMPARE(loaded->title(), QStringLiteral("Untitled"));
    QVERIFY(loaded->hasTransparentBackground());
}

void TestDocumentFile::tileBoundariesAndPartialTiles()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("edges.koma"));
    const std::vector<std::pair<int, int>> points = {
        {0, 0}, {255, 0}, {256, 0}, {511, 399}, {599, 399}, {300, 100}, {88, 255}, {87, 255}, {0, 399},
    };
    {
        CanvasDocument doc;
        doc.setSize(QSize(600, 400)); // exercises partial edge tiles in both axes
        auto* layer = doc.layers()->layerAt(0);
        for (std::size_t i = 0; i < points.size(); ++i)
            QCOMPARE(layer->tiles().setPixel({points[i].first, points[i].second},
                                             static_cast<quint32>(0xff000000U) | (quint32(i + 1) * 2917U)),
                     SparseTileStore::WriteResult::Changed);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    auto* layer = loaded->layers()->layerAt(0);
    for (std::size_t i = 0; i < points.size(); ++i)
        QCOMPARE(layer->tiles().pixel({points[i].first, points[i].second}).value(),
                 static_cast<quint32>(0xff000000U) | (quint32(i + 1) * 2917U));
    QCOMPARE(layer->tiles().pixel({1, 1}).value(), 0U);
    QCOMPARE(layer->tiles().allocatedTiles(), size_t(5)); // only tiles with painted pixels exist
}

void TestDocumentFile::corruptedFilesAreRejected()
{
    QTemporaryDir dir;
    const QString goodPath = dir.filePath(QStringLiteral("good.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(64, 64));
        doc.layers()->layerAt(0)->tiles().setPixel({3, 4}, 0x80112233U);
        QString error;
        QVERIFY2(DocumentFile::save(doc, goodPath, &error), qPrintable(error));
    }
    QFile f(goodPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray good = f.readAll();
    QVERIFY(good.size() > 64);

    const auto tryBytes = [&](const QString& name, const QByteArray& bytes) {
        const QString path = dir.filePath(name);
        QVERIFY(writeFile(path, bytes));
        QString error;
        std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
        QVERIFY2(loaded == nullptr, qPrintable(name));
        QVERIFY2(!error.isEmpty(), qPrintable(name));
    };

    QByteArray midFlip = good;
    midFlip[good.size() / 2] = static_cast<char>(midFlip[good.size() / 2] ^ 0x40);
    tryBytes(QStringLiteral("flip-middle.koma"), midFlip);

    QByteArray crcFlip = good;
    crcFlip[good.size() - 1] = static_cast<char>(crcFlip[good.size() - 1] ^ 0x01);
    tryBytes(QStringLiteral("flip-crc.koma"), crcFlip);

    tryBytes(QStringLiteral("truncated.koma"), good.left(good.size() - 10));
    tryBytes(QStringLiteral("tiny.koma"), good.left(10));

    QByteArray garbage(200, '\0');
    for (int i = 0; i < garbage.size(); ++i) garbage[i] = static_cast<char>((i * 2654435761U) & 0xff);
    tryBytes(QStringLiteral("garbage.koma"), garbage);
}

void TestDocumentFile::structurallyInvalidFilesAreRejected()
{
    QTemporaryDir dir;
    const auto expectRejected = [&dir](const QString& name, const QByteArray& bytes) {
        const QString path = dir.filePath(name);
        QVERIFY(writeFile(path, bytes));
        QString error;
        std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
        QVERIFY2(loaded == nullptr, qPrintable(name));
    };

    expectRejected(QStringLiteral("unknown-version.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(4); // version this build does not know
        b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0); b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-zero-documents.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(0); // zero documents declared
        b.u32(0); // asset count
        // Pad so the file clears the minimum-file-size gate and actually
        // reaches the document-count validation it is meant to exercise.
        const char padding[32] = {};
        b.raw(padding, sizeof(padding));
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-multi-document.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(2); // multi-page projects do not exist yet
        b.u8(1);  // kind: illustration
        b.u64(static_cast<quint64>(payload.size()));
        b.raw(payload.constData(), payload.size());
        b.u8(1);  // kind: illustration
        b.u64(static_cast<quint64>(payload.size()));
        b.raw(payload.constData(), payload.size());
        b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-comic-page-kind.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(1); // one document
        b.u8(2);  // reserved: comic page (not implemented)
        b.u64(static_cast<quint64>(payload.size()));
        b.raw(payload.constData(), payload.size());
        b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-length-too-large.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(1);
        b.u8(1);
        b.u64(static_cast<quint64>(payload.size()) + 1); // one byte too many
        b.raw(payload.constData(), payload.size());
        b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-length-too-small.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(1);
        b.u8(1);
        b.u64(static_cast<quint64>(payload.size()) - 8); // swallows part of the payload
        b.raw(payload.constData(), payload.size());
        b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-shared-assets.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(1);
        b.u8(1);
        b.u64(static_cast<quint64>(payload.size()));
        b.raw(payload.constData(), payload.size());
        b.u32(1); // shared asset section: reserved, not supported yet
        return b.finish();
    }());
    expectRejected(QStringLiteral("zero-size.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(0); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0); b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("no-layers.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(0); // zero layers
        return b.finish();
    }());
    expectRejected(QStringLiteral("bad-active.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(1); b.u32(1); // active layer 1 of 1
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0); b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("bad-opacity.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.5); b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("rect-out-of-bounds.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0);
        b.u32(1);          // one rect
        b.u64(3); b.u64(0); b.u32(2); b.u32(2); // 3..5 exceeds width 4
        for (int i = 0; i < 8; ++i) b.u32(0xff102030U);
        return b.finish();
    }());
    expectRejected(QStringLiteral("not-premultiplied.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0);
        b.u32(1);
        b.u64(0); b.u64(0); b.u32(1); b.u32(1);
        b.u32(0x10102020U); // red channel larger than alpha
        return b.finish();
    }());
    expectRejected(QStringLiteral("invalid-utf8.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8Raw(QByteArray::fromHex("fffefd"), 3); // not valid UTF-8
        b.u8(1); b.u8(0); b.dbl(1.0); b.u32(0);
        return b.finish();
    }());
    expectRejected(QStringLiteral("trailing-garbage.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0); b.u32(0);
        b.u32(0xdeadbeefU); // one extra word before the checksum
        return b.finish();
    }());
    expectRejected(QStringLiteral("empty-rect.koma"), [] {
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(1); b.u32(4); b.u32(4); b.dbl(300.0); b.u8(1); b.u32(0xffffffffU);
        b.utf8(QStringLiteral("")); b.u32(0); b.u32(1);
        b.utf8(QStringLiteral("Layer 1")); b.u8(1); b.u8(0); b.dbl(1.0);
        b.u32(1);
        b.u64(0); b.u64(0); b.u32(1); b.u32(1);
        b.u32(0x00000000U); // all-zero rect (never produced by the writer)
        return b.finish();
    }());
    expectRejected(QStringLiteral("v2-trailing-after-assets.koma"), [] {
        const QByteArray payload = illustrationPayload();
        FileBuilder b;
        b.raw("KOMAPAINT", 9);
        b.u16(2);
        b.u32(1);
        b.u8(1);
        b.u64(static_cast<quint64>(payload.size()));
        b.raw(payload.constData(), payload.size());
        b.u32(0);
        b.u32(0xdeadbeefU); // bytes after the asset count
        return b.finish();
    }());
    // Sanity: the untouched minimal files really are accepted, in both versions.
    const QString okPathV1 = dir.filePath(QStringLiteral("minimal-v1.koma"));
    QVERIFY(writeFile(okPathV1, minimalValidV1()));
    QString error;
    std::unique_ptr<CanvasDocument> loadedV1(DocumentFile::open(okPathV1, &error));
    QVERIFY2(loadedV1 != nullptr, qPrintable(error));
    const QString okPathV2 = dir.filePath(QStringLiteral("minimal-v2.koma"));
    QVERIFY(writeFile(okPathV2, minimalValidV2()));
    std::unique_ptr<CanvasDocument> loadedV2(DocumentFile::open(okPathV2, &error));
    QVERIFY2(loadedV2 != nullptr, qPrintable(error));
}

void TestDocumentFile::failedSaveLeavesPreviousFileUntouched()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("keep.koma"));
    CanvasDocument doc;
    doc.setSize(QSize(32, 32));
    doc.layers()->layerAt(0)->tiles().setPixel({1, 1}, 0xff112233U);
    QString error;
    QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    QFile::remove(dir.filePath(QStringLiteral("keep.tmp"))); // hygiene, not used by the format
    // A save to a location that cannot be written must fail and report an error.
    QVERIFY(!DocumentFile::save(doc, QString(), nullptr));
    QVERIFY(!DocumentFile::save(doc, dir.filePath(QStringLiteral("no-such-dir/keep.koma")), &error));
    QVERIFY2(!error.isEmpty(), "save failure must carry a message");
    // The previously saved file is still fully readable and unchanged.
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->layerAt(0)->tiles().pixel({1, 1}).value(), 0xff112233U);
    // And saving again over the good file works (atomic replace path).
    doc.layers()->layerAt(0)->tiles().setPixel({2, 2}, 0xff445566U);
    QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    loaded.reset(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->layerAt(0)->tiles().pixel({2, 2}).value(), 0xff445566U);
}

void TestDocumentFile::workspaceSaveOpenFlow()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("ws.koma"));
    QStringList errors;
    {
        WorkspaceState workspace;
        connect(&workspace, &WorkspaceState::fileErrorOccurred, &workspace, [&errors](const QString& m) { errors << m; });
        QVERIFY(workspace.newDocument(120, 80, true, Qt::white));
        auto* layer = workspace.layers()->layerAt(0);
        // Paint through the history path, exactly like a real brush stroke.
        QVERIFY(workspace.history()->beginStroke(layer));
        QCOMPARE(layer->tiles().setPixel({5, 5}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
        QVERIFY(workspace.history()->commitStroke());
        QVERIFY(workspace.document()->isModified());
        errors.clear();
        // Saving with no current file and no argument must fail with a message.
        QVERIFY(!workspace.saveToPath(QString()));
        QCOMPARE(errors.size(), 1);
        errors.clear();
        QVERIFY(workspace.saveToPath(path));
        QVERIFY(errors.isEmpty());
        QVERIFY(!workspace.document()->isModified());
        QCOMPARE(workspace.currentFile(), path);
        QVERIFY(workspace.history()->canUndo()); // painting is still undoable after a save
    }
    {
        WorkspaceState reopened;
        connect(&reopened, &WorkspaceState::fileErrorOccurred, &reopened, [&errors](const QString& m) { errors << m; });
        errors.clear();
        QSignalSpy docChanged(&reopened, &WorkspaceState::documentChanged);
        QVERIFY(reopened.openFromPath(path));
        QCOMPARE(docChanged.count(), 1);
        QVERIFY(!reopened.document()->isModified());
        QVERIFY(!reopened.history()->canUndo()); // history never travels with the file
        QCOMPARE(reopened.document()->layers()->layerAt(0)->tiles().pixel({5, 5}).value(), 0xffff0000U);
        QCOMPARE(reopened.currentFile(), path);
        // Saving with an empty argument reuses the current file.
        QVERIFY(reopened.saveToPath(QString()));
        // A failed open must leave the live document completely untouched.
        const QString before = reopened.currentFile();
        auto* beforeDoc = reopened.document();
        errors.clear();
        QVERIFY(!reopened.openFromPath(dir.filePath(QStringLiteral("does-not-exist.koma"))));
        QCOMPARE(errors.size(), 1);
        QCOMPARE(reopened.document(), beforeDoc);
        QCOMPARE(reopened.currentFile(), before);
        QCOMPARE(reopened.document()->layers()->layerAt(0)->tiles().pixel({5, 5}).value(), 0xffff0000U);
        // File-URL form works for both open and save.
        const QString url = QUrl::fromLocalFile(path).toString();
        QVERIFY(reopened.openFromPath(url));
        const QString path2 = dir.filePath(QStringLiteral("ws-url.koma"));
        QVERIFY(reopened.saveToPath(QUrl::fromLocalFile(path2).toString()));
        QVERIFY(QFile::exists(path2));
    }
}

void TestDocumentFile::providerUnknownSizeStream()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray valid = minimalValidV2();
    UnknownSizeReadDevice source(valid);
    QVERIFY(source.atEnd()); // misleading provider size, despite readable data
    const QString path = dir.filePath(QStringLiteral("provider.koma"));
    {
        QSaveFile staged(path);
        QVERIFY(staged.open(QIODevice::WriteOnly));
        QString error;
        QVERIFY2(platform::FileAccess::copyReadStream(source, staged, &error), qPrintable(error));
        QVERIFY(staged.commit());
    }
    QFile copied(path);
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), valid);
    copied.close();
    WorkspaceState workspace;
    QVERIFY(workspace.newDocument(8, 8, true, Qt::white));
    auto* previous = workspace.document();
    QVERIFY(workspace.openPath(path));
    QVERIFY(workspace.document() != previous);
    QCOMPARE(workspace.document()->width(), 4);

    UnknownSizeReadDevice failing(valid, true);
    {
        QSaveFile staged(path);
        QVERIFY(staged.open(QIODevice::WriteOnly));
        QString error;
        QVERIFY(!platform::FileAccess::copyReadStream(failing, staged, &error));
        QVERIFY(!error.isEmpty());
        // No commit: the original staged file must remain untouched.
    }
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), valid);
    QVERIFY(workspace.document() != previous);
}

void TestDocumentFile::workspaceProductionOpenRouting()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("saved.koma"));
    const QString opaque = dir.filePath(QStringLiteral("opaque"));
    WorkspaceState ws;
    QVERIFY(ws.newDocument(120, 80, true, Qt::white));
    ws.document()->setDpi(150.5);
    auto* base = ws.layers()->layerAt(0);
    base->setName(QStringLiteral("Base"));
    QVERIFY(ws.history()->beginStroke(base));
    QCOMPARE(base->tiles().setPixel({5, 5}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    QVERIFY(ws.history()->commitStroke());
    ws.layers()->addLayer();
    auto* ink = ws.layers()->layerAt(1);
    ink->setName(QStringLiteral("Ink"));
    ink->setOpacity(0.5);
    QVERIFY(ws.saveToPath(path));
    QVERIFY(QFile::copy(path, opaque));
    QVERIFY(ws.closeTab(ws.activeTab(), true));
    QVERIFY(ws.openPath(opaque)); // same signature, but no useful name/MIME
    QCOMPARE(ws.document()->width(), 120);
    QCOMPARE(ws.document()->height(), 80);
    QCOMPARE(ws.document()->dpi(), 150.5);
    QCOMPARE(ws.layers()->rowCount(), 2);
    QCOMPARE(ws.layers()->layerAt(0)->name(), QStringLiteral("Base"));
    QCOMPARE(ws.layers()->layerAt(1)->name(), QStringLiteral("Ink"));
    QCOMPARE(ws.layers()->layerAt(1)->opacity(), 0.5);
    QCOMPARE(ws.layers()->layerAt(0)->tiles().pixel({5, 5}).value(), 0xffff0000U);
    auto* before = ws.document();
    QSignalSpy errors(&ws, &WorkspaceState::fileErrorOccurred);
    const QString bad = dir.filePath(QStringLiteral("broken.koma"));
    QFile file(bad);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("KOMAPAINT", 9), qint64(9));
    file.close();
    QVERIFY(!ws.openPath(bad));
    QCOMPARE(errors.count(), 1);
    QCOMPARE(ws.document(), before);
    QCOMPARE(ws.layers()->layerAt(0)->tiles().pixel({5, 5}).value(), 0xffff0000U);
    QVERIFY(!ws.openPath(dir.filePath(QStringLiteral("missing.koma"))));
    QCOMPARE(ws.document(), before);
}

static QByteArray legacyFileWithPixels()
{
    FileBuilder p;
    p.u32(8); p.u32(8);
    p.dbl(144.0);
    p.u8(0);              // opaque background
    p.u32(0xffff8800U);   // background colour, alpha 0xFF
    p.utf8(QStringLiteral("Legacy piece"));
    p.u32(0);             // active layer
    p.u32(1);             // one layer
    p.utf8(QStringLiteral("Ink"));
    p.u8(1); p.u8(1);     // visible, locked
    p.dbl(0.75);
    p.u32(1);             // one tile rectangle
    p.u64(2); p.u64(3);   // left, top
    p.u32(2); p.u32(1);   // 2 x 1 pixels
    p.u32(0x80112233U);   // premultiplied: channels <= alpha
    p.u32(0x80445566U);
    FileBuilder b;
    b.raw("KOMAPAINT", 9);
    b.u16(1);             // version 1 flat layout
    b.raw(p.bytes.constData(), p.bytes.size());
    return b.finish();
}

void TestDocumentFile::saveWritesVersion2Envelope()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("written.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(16, 16));
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    QVERIFY(bytes.size() >= 9 + 2 + 1 + 8 + 4 + 4);
    QCOMPARE(memcmp(bytes.constData(), "KOMAPAINT", 9), 0);
    const quint16 version = static_cast<quint16>(static_cast<quint8>(bytes[9]))
        | static_cast<quint16>(static_cast<quint8>(bytes[10]) << 8);
    QCOMPARE(version, quint16(2));      // this build always writes the v2 envelope
    const quint32 documentCount = static_cast<quint32>(static_cast<quint8>(bytes[11]))
        | (static_cast<quint32>(static_cast<quint8>(bytes[12])) << 8)
        | (static_cast<quint32>(static_cast<quint8>(bytes[13])) << 16)
        | (static_cast<quint32>(static_cast<quint8>(bytes[14])) << 24);
    QCOMPARE(documentCount, quint32(1)); // one illustration document
    QCOMPARE(static_cast<quint8>(bytes[15]), quint8(1)); // kind: illustration
    // Document length must cover exactly the payload bytes before assetCount+CRC.
    quint64 payloadLength = 0;
    for (int i = 0; i < 8; ++i)
        payloadLength |= static_cast<quint64>(static_cast<quint8>(bytes[16 + i])) << (8 * i);
    QCOMPARE(payloadLength, static_cast<quint64>(bytes.size()) - 24 - 4 - 4); // header (incl. length field) + assetCount + CRC
    // And it must still open.
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
}

void TestDocumentFile::legacyVersion1FilesOpen()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("legacy.koma"));
    QVERIFY(writeFile(path, legacyFileWithPixels()));
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->width(), 8);
    QCOMPARE(loaded->height(), 8);
    QCOMPARE(loaded->dpi(), 144.0);
    QVERIFY(!loaded->hasTransparentBackground());
    QCOMPARE(loaded->backgroundColor(), QColor(0xff, 0x88, 0x00));
    QCOMPARE(loaded->title(), QStringLiteral("Legacy piece"));
    QCOMPARE(loaded->layers()->rowCount(), 1);
    auto* layer = loaded->layers()->layerAt(0);
    QCOMPARE(layer->name(), QStringLiteral("Ink"));
    QVERIFY(layer->isLocked());
    QVERIFY(layer->isVisible());
    QCOMPARE(layer->opacity(), 0.75);
    QCOMPARE(layer->tiles().pixel({2, 3}).value(), 0x80112233U);
    QCOMPARE(layer->tiles().pixel({3, 3}).value(), 0x80445566U);
    QCOMPARE(layer->tiles().pixel({0, 0}).value(), 0U);
}

void TestDocumentFile::legacyVersion1ResaveWritesVersion2()
{
    QTemporaryDir dir;
    const QString path1 = dir.filePath(QStringLiteral("legacy.koma"));
    QVERIFY(writeFile(path1, legacyFileWithPixels()));
    QString error;
    QString output;
    {
        std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path1, &error));
        QVERIFY2(loaded != nullptr, qPrintable(error));
        output = dir.filePath(QStringLiteral("resaved.koma"));
        QVERIFY2(DocumentFile::save(*loaded, output, &error), qPrintable(error));
    }
    // Re-saving a legacy file migrates it to the v2 envelope; it is never
    // renamed, invalidated or left in a half-written state.
    QFile f(output);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    const quint16 version = static_cast<quint16>(static_cast<quint8>(bytes[9]))
        | static_cast<quint16>(static_cast<quint8>(bytes[10]) << 8);
    QCOMPARE(version, quint16(2));
    std::unique_ptr<CanvasDocument> reloaded(DocumentFile::open(output, &error));
    QVERIFY2(reloaded != nullptr, qPrintable(error));
    QCOMPARE(reloaded->dpi(), 144.0);
    QCOMPARE(reloaded->title(), QStringLiteral("Legacy piece"));
    QCOMPARE(reloaded->backgroundColor(), QColor(0xff, 0x88, 0x00));
    auto* layer = reloaded->layers()->layerAt(0);
    QVERIFY(layer->isLocked());
    QCOMPARE(layer->opacity(), 0.75);
    QCOMPARE(layer->tiles().pixel({2, 3}).value(), 0x80112233U);
    QCOMPARE(layer->tiles().pixel({3, 3}).value(), 0x80445566U);
}

void TestDocumentFile::extendedLayerMetadataRoundTripAndValidation()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("extended.koma"));
    CanvasDocument doc;
    doc.setSize(QSize(4, 4));
    Layer* layer = doc.layers()->layerAt(0);
    layer->setBlendMode(2);
    layer->setColorLabel(5);
    QString error;
    QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray saved = file.readAll();
    file.close();
    QCOMPARE(static_cast<quint8>(saved[9]), quint8(3));
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->layerAt(0)->blendMode(), 2);
    QCOMPARE(loaded->layers()->layerAt(0)->colorLabel(), 5);
    // A CRC-correct v3 file with unknown metadata must fail, not silently
    // flatten or replace the layer appearance. Locate the fixed empty-layer
    // tail: blend, label, rect count, asset count, checksum.
    for (int offset : {14, 13}) {
        QByteArray bad = saved;
        const qsizetype pos = bad.size() - offset;
        bad[pos] = static_cast<char>(99);
        const quint32 crc = DocumentFile::crc32(bad.left(bad.size() - 4));
        for (int i = 0; i < 4; ++i)
            bad[bad.size() - 4 + i] = static_cast<char>((crc >> (8 * i)) & 0xff);
        QVERIFY(writeFile(path, bad));
        error.clear();
        std::unique_ptr<CanvasDocument> rejected(DocumentFile::open(path, &error));
        QVERIFY(!rejected);
        QVERIFY(!error.isEmpty());
    }
}

void TestDocumentFile::transparentBackgroundPreservesHiddenColor()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("transparent.koma"));
    CanvasDocument doc;
    doc.setSize(QSize(4, 4));
    doc.setBackgroundColor(QColor(17, 34, 51));
    doc.setTransparentBackground(true);
    QString error;
    QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QVERIFY(loaded->hasTransparentBackground());
    QCOMPARE(loaded->backgroundColor(), QColor(17, 34, 51));
    loaded->setTransparentBackground(false);
    QCOMPARE(loaded->backgroundColor(), QColor(17, 34, 51));
}

void TestDocumentFile::saveRejectsUnrepresentableDocumentsWithoutChangingFile()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("keep.koma"));
    CanvasDocument doc;
    doc.setSize(QSize(32, 32));
    auto* layer = doc.layers()->layerAt(0);
    QCOMPARE(layer->tiles().setPixel({1, 1}, 0xff112233U), SparseTileStore::WriteResult::Changed);
    QString error;
    QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray original = file.readAll();
    file.close();
    const auto checkFailure = [&] {
        error.clear();
        QVERIFY(!DocumentFile::save(doc, path, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), original);
        file.close();
    };
    layer->setName(QString(DocumentFile::MaxNameBytes + 1, QLatin1Char('x')));
    checkFailure();
    layer->setName(QStringLiteral("Layer"));
    doc.setTitle(QString(DocumentFile::MaxTitleBytes + 1, QLatin1Char('x')));
    checkFailure();
    doc.setTitle(QString(QChar(0xd800))); // lone surrogate cannot be round-tripped as UTF-8
    checkFailure();
    doc.setTitle(QStringLiteral("Good"));
    doc.setDpi(std::numeric_limits<qreal>::quiet_NaN());
    checkFailure();
    doc.setDpi(300);
    for (quint32 i = 1; i <= DocumentFile::MaxLayers; ++i) doc.layers()->addLayer();
    checkFailure(); // writer must not emit a file its own reader rejects
}

void TestDocumentFile::openLoadsSparseTileArtworkWithoutAFixedLayerCap()
{
    // 1025 one-pixel rectangles in different 256x256 tiles are only about
    // 29 KiB on disk. A fixed 256 MiB per-layer cap used to reject this file
    // even on machines with plenty of free memory; admission is now decided by
    // the document's resource budget and the real allocation, not a constant.
    FileBuilder payload;
    payload.u32(32768); payload.u32(32768); payload.dbl(300);
    payload.u8(1); payload.u32(0xffffffffU); payload.utf8(QStringLiteral(""));
    payload.u32(0); payload.u32(1);
    payload.utf8(QStringLiteral("Sparse")); payload.u8(1); payload.u8(0); payload.dbl(1);
    payload.u32(1025);
    for (int i = 0; i < 1025; ++i) {
        payload.u64(static_cast<quint64>((i % 128) * 256));
        payload.u64(static_cast<quint64>((i / 128) * 256));
        payload.u32(1); payload.u32(1); payload.u32(0xff000000U);
    }
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("sparse.koma"));
    QVERIFY(writeFile(path, toVersion2Envelope(payload.bytes)));
    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    const auto* sparse = loaded->layers()->layerAt(0);
    QVERIFY(sparse != nullptr);
    QCOMPARE(quint64(sparse->tiles().allocatedTiles()), quint64{1025});
    QCOMPARE(sparse->tiles().pixel({0, 0}).value_or(0U), 0xff000000U);
    QCOMPARE(sparse->tiles().pixel({127 * 256, 7 * 256}).value_or(0U), 0xff000000U);
}

void TestDocumentFile::legacyVersion1CorruptionRejected()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("legacy.koma"));
    QVERIFY(writeFile(path, legacyFileWithPixels()));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray good = f.readAll();
    QVERIFY(good.size() > 32);

    const auto tryBytes = [&](const QString& name, const QByteArray& bytes) {
        const QString p = dir.filePath(name);
        QVERIFY(writeFile(p, bytes));
        QString error;
        std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(p, &error));
        QVERIFY2(loaded == nullptr, qPrintable(name));
        QVERIFY2(!error.isEmpty(), qPrintable(name));
    };

    QByteArray crcFlip = good;
    crcFlip[good.size() - 1] = static_cast<char>(crcFlip[good.size() - 1] ^ 0x01);
    tryBytes(QStringLiteral("legacy-flip-crc.koma"), crcFlip);

    QByteArray midFlip = good;
    midFlip[20] = static_cast<char>(midFlip[20] ^ 0x40);
    tryBytes(QStringLiteral("legacy-flip-middle.koma"), midFlip);

    tryBytes(QStringLiteral("legacy-truncated.koma"), good.left(good.size() / 2));
    // A legacy v1 file with an unsupported version id is rejected, not guessed at.
    QByteArray badVersion = good;
    badVersion[9] = static_cast<char>(7);
    // (CRC will no longer match either, but version rejection must also be safe.)
    tryBytes(QStringLiteral("legacy-unknown-version.koma"), badVersion);
}


void TestDocumentFile::legacyVersions2Through8Open()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (quint16 version = 2; version <= 8; ++version) {
        const QString path = dir.filePath(QStringLiteral("legacy-v%1.koma").arg(version));
        QVERIFY(writeFile(path, minimalValidVersion(version)));
        QString error;
        std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
        QVERIFY2(loaded != nullptr, qPrintable(QStringLiteral("v%1: %2").arg(version).arg(error)));
        QCOMPARE(loaded->size(), QSize(4, 4));
        QCOMPARE(loaded->layers()->rowCount(), 1);
        QCOMPARE(loaded->layers()->layerAt(0)->name(), QStringLiteral("Layer 1"));
        QVERIFY(loaded->layers()->layerAt(0)->isVisible());
        QVERIFY(!loaded->isModified());
        if (version >= DocumentFile::SurfaceVersion)
            QCOMPARE(QString::fromStdString(loaded->surfaceProfile().id), QStringLiteral("paper"));
    }
}

void TestDocumentFile::v9FoldersReferencesAndUnknownExtensionsRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("v9.koma"));
    quint64 folderId = 0;
    {
        CanvasDocument doc;
        doc.setSize(QSize(64, 64));
        doc.setTransparentBackground(true);
        auto* first = doc.layers()->layerAt(0);
        QVERIFY(first);
        QCOMPARE(first->tiles().setPixel({4, 5}, 0x80402010U), SparseTileStore::WriteResult::Changed);
        first->setReference(true);
        folderId = doc.layers()->addGroup(QStringLiteral("Ink"), 0);
        doc.layers()->addLayer();
        QCOMPARE(doc.layers()->layerAt(1)->groupId(), folderId);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QFile saved(path);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    const QByteArray v9 = saved.readAll();
    QCOMPARE(fileVersion(v9), quint16(DocumentFile::FormatVersion));
    QCOMPARE(quint16(DocumentFile::FormatVersion), quint16(9));

    const QByteArray tag("XTRA", 4);
    const QByteArray future("future-extension-payload");
    const QByteArray withExtension = appendUnknownExtension(v9, tag, future);
    const QString extendedPath = dir.filePath(QStringLiteral("v9-unknown.koma"));
    QVERIFY(writeFile(extendedPath, withExtension));

    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(extendedPath, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->groups().size(), 1);
    QCOMPARE(loaded->layers()->groups().first().name, QStringLiteral("Ink"));
    QCOMPARE(loaded->opaqueExtensions().size(), 1);
    QCOMPARE(loaded->opaqueExtensions().first().tag, tag);
    QCOMPARE(loaded->opaqueExtensions().first().payload, future);
    QVERIFY(loaded->layers()->layerAt(0)->isReference());
    QVERIFY(loaded->layers()->isLayerEffectivelyReference(0));
    QCOMPARE(loaded->layers()->layerAt(0)->tiles().pixel({4, 5}).value(), 0x80402010U);
    QCOMPARE(loaded->layers()->layerAt(1)->groupId(), folderId);

    const QString resavedPath = dir.filePath(QStringLiteral("v9-resaved.koma"));
    QVERIFY2(DocumentFile::save(*loaded, resavedPath, &error), qPrintable(error));
    QFile resaved(resavedPath);
    QVERIFY(resaved.open(QIODevice::ReadOnly));
    const QByteArray bytes = resaved.readAll();
    QCOMPARE(fileVersion(bytes), quint16(9));
    const quint64 payloadLength = static_cast<quint64>(readU32At(bytes, 16))
        | (static_cast<quint64>(readU32At(bytes, 20)) << 32);
    const qsizetype extensionCountOffset = 24 + static_cast<qsizetype>(payloadLength) + 4;
    QCOMPARE(readU32At(bytes, extensionCountOffset), quint32(2));
    QVERIFY(bytes.contains(tag));
    QVERIFY(bytes.contains(future));

    std::unique_ptr<CanvasDocument> reopened(DocumentFile::open(resavedPath, &error));
    QVERIFY2(reopened != nullptr, qPrintable(error));
    QCOMPARE(reopened->opaqueExtensions().size(), 1);
    QCOMPARE(reopened->opaqueExtensions().first().payload, future);
    QCOMPARE(reopened->layers()->groups().size(), 1);
    QVERIFY(reopened->layers()->layerAt(0)->isReference());
}

void TestDocumentFile::v9NestedHierarchyAndReferenceFlagsRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("v9-nested.koma"));
    quint64 outerId = 0, innerId = 0;
    {
        CanvasDocument doc;
        doc.setSize(QSize(64, 64));
        doc.setTransparentBackground(true);
        auto* base = doc.layers()->layerAt(0);
        QVERIFY(base);
        base->setName(QStringLiteral("Base"));
        QCOMPARE(base->tiles().setPixel({4, 5}, 0xff102030U), SparseTileStore::WriteResult::Changed);
        outerId = doc.layers()->addGroup(QStringLiteral("Outer"), 0);
        innerId = doc.layers()->addGroup(QStringLiteral("Inner"), outerId);
        doc.layers()->setLayerGroup(doc.layers()->rowOf(base), innerId);
        doc.layers()->setActiveGroupId(innerId);
        doc.layers()->addLayer();
        auto* innerLayer = doc.layers()->layerAt(doc.layers()->rowOf(base) + 1);
        QVERIFY(innerLayer);
        innerLayer->setName(QStringLiteral("Inner 2"));
        doc.layers()->setActiveGroupId(0);
        doc.layers()->addLayer();
        auto* rootRef = doc.layers()->layerAt(doc.layers()->rowCount() - 1);
        QVERIFY(rootRef);
        rootRef->setName(QStringLiteral("Root Reference"));
        doc.layers()->setLayerReference(doc.layers()->rowOf(rootRef), true);
        doc.layers()->setGroupReference(outerId, true);
        doc.layers()->setGroupVisible(innerId, false);
        QVERIFY(doc.layers()->organizationValid());
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }

    QString error;
    std::unique_ptr<CanvasDocument> loaded(DocumentFile::open(path, &error));
    QVERIFY2(loaded != nullptr, qPrintable(error));
    QCOMPARE(loaded->layers()->groups().size(), 2);
    const LayerGroup* outer = loaded->layers()->groupById(outerId);
    const LayerGroup* inner = loaded->layers()->groupById(innerId);
    QVERIFY(outer && inner);
    QCOMPARE(outer->name, QStringLiteral("Outer"));
    QCOMPARE(inner->name, QStringLiteral("Inner"));
    QCOMPARE(outer->parentId, quint64{0});
    QCOMPARE(inner->parentId, outerId);
    QCOMPARE(loaded->layers()->groupDepth(innerId), 2);
    QVERIFY(outer->isReference);
    QVERIFY(!inner->visible);
    QVERIFY(loaded->layers()->organizationValid());

    const auto findLayer = [&](const QString& name) -> Layer* {
        for (int row = 0; row < loaded->layers()->rowCount(); ++row) {
            auto* layer = loaded->layers()->layerAt(row);
            if (layer && layer->name() == name) return layer;
        }
        return nullptr;
    };
    Layer* base = findLayer(QStringLiteral("Base"));
    Layer* innerLayer = findLayer(QStringLiteral("Inner 2"));
    Layer* rootRef = findLayer(QStringLiteral("Root Reference"));
    QVERIFY(base && innerLayer && rootRef);
    QCOMPARE(base->groupId(), innerId);
    QCOMPARE(innerLayer->groupId(), innerId);
    QCOMPARE(rootRef->groupId(), quint64{0});
    // Flat row order survives the round trip.
    const int baseRow = loaded->layers()->rowOf(base);
    const int innerRow = loaded->layers()->rowOf(innerLayer);
    const int rootRow = loaded->layers()->rowOf(rootRef);
    QVERIFY(baseRow >= 0 && innerRow > baseRow && rootRow > innerRow);
    QCOMPARE(base->tiles().pixel({4, 5}).value(), 0xff102030U);
    QVERIFY(loaded->layers()->isLayerEffectivelyReference(loaded->layers()->rowOf(base)));
    QVERIFY(loaded->layers()->isLayerEffectivelyReference(loaded->layers()->rowOf(innerLayer)));
    QVERIFY(!loaded->layers()->isLayerEffectivelyVisible(loaded->layers()->rowOf(base)));
    QVERIFY(rootRef->isReference());
    QVERIFY(loaded->layers()->isLayerEffectivelyReference(loaded->layers()->rowOf(rootRef)));

    // A second save of the loaded hierarchy stays v9 and keeps the same shape.
    const QString resaved = dir.filePath(QStringLiteral("v9-nested-resaved.koma"));
    QVERIFY2(DocumentFile::save(*loaded, resaved, &error), qPrintable(error));
    std::unique_ptr<CanvasDocument> again(DocumentFile::open(resaved, &error));
    QVERIFY2(again != nullptr, qPrintable(error));
    QCOMPARE(again->layers()->groups().size(), 2);
    QCOMPARE(again->layers()->groupById(innerId)->parentId, outerId);
    QVERIFY(again->layers()->groupById(outerId)->isReference);
    QVERIFY(!again->layers()->groupById(innerId)->visible);
}

void TestDocumentFile::v9SaveFailureLeavesPreviousFileUntouched()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("existing.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(32, 32));
        doc.layers()->layerAt(0)->tiles().setPixel({1, 1}, 0xff112233U);
        QString error;
        QVERIFY2(DocumentFile::save(doc, path, &error), qPrintable(error));
    }
    QFile before(path);
    QVERIFY(before.open(QIODevice::ReadOnly));
    const QByteArray original = before.readAll();
    before.close();

    CanvasDocument invalid;
    invalid.setSize(QSize(32, 32));
    invalid.layers()->addLayer();
    invalid.layers()->addLayer();
    const quint64 folder = invalid.layers()->addGroup(QStringLiteral("Broken"), 0);
    // A folder's layers must be one contiguous block. Creating this state
    // directly (as a corrupt or future writer might) must fail the save rather
    // than write a file this build cannot reopen.
    invalid.layers()->layerAt(0)->setGroupId(folder);
    invalid.layers()->layerAt(2)->setGroupId(folder);
    QString error;
    QVERIFY(!DocumentFile::save(invalid, path, &error));
    QVERIFY(!error.isEmpty());
    QFile after(path);
    QVERIFY(after.open(QIODevice::ReadOnly));
    QCOMPARE(after.readAll(), original);
}

void TestDocumentFile::v9RejectsInvalidExtensionTable()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString goodPath = dir.filePath(QStringLiteral("good-v9.koma"));
    {
        CanvasDocument doc;
        doc.setSize(QSize(32, 32));
        doc.layers()->addGroup(QStringLiteral("Folder"), 0);
        QString error;
        QVERIFY2(DocumentFile::save(doc, goodPath, &error), qPrintable(error));
    }
    QFile good(goodPath);
    QVERIFY(good.open(QIODevice::ReadOnly));
    const QByteArray bytes = good.readAll();
    QCOMPARE(fileVersion(bytes), quint16(9));
    const quint64 payloadLength = static_cast<quint64>(readU32At(bytes, 16))
        | (static_cast<quint64>(readU32At(bytes, 20)) << 32);
    const qsizetype extensionCountOffset = 24 + static_cast<qsizetype>(payloadLength) + 4;
    QByteArray content = bytes.left(bytes.size() - 4);
    writeU32At(content, extensionCountOffset, 1000); // above the protocol bound
    const QByteArray corrupted = withCrc(content);
    const QString badPath = dir.filePath(QStringLiteral("bad-v9.koma"));
    QVERIFY(writeFile(badPath, corrupted));
    QString error;
    std::unique_ptr<CanvasDocument> rejected(DocumentFile::open(badPath, &error));
    QVERIFY(rejected == nullptr);
    QVERIFY(!error.isEmpty());
}

QTEST_APPLESS_MAIN(TestDocumentFile)
#include "TestDocumentFile.moc"
