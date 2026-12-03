// Native Sub-Tool adjustments and install outcomes. The .kb asset is immutable;
// per-install controls live in the library manifest.
#include "app/BrushSettings.h"
#include "app/SubToolLibrary.h"
#include "brush/BrushFormat.h"
#include "drawing/DigitalBrushCapabilities.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QSignalSpy>

#include <cstdio>

using namespace komapaint;

static int g_checks = 0;

#define CHECK(test) do { \
    ++g_checks; \
    if (!(test)) { \
        std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); \
        return 1; \
    } \
} while (false)

namespace {

QByteArray bytesOf(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}

bool hasControl(const QVariantList& rows, const QString& key)
{
    for (const auto& row : rows)
        if (row.toMap().value(QStringLiteral("key")).toString() == key) return true;
    return false;
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString manifest = dir.filePath(QStringLiteral("brush-library.json"));
    const QString source = dir.filePath(QStringLiteral("Marker.kb"));
    auto doc = brush::BrushDocument::fromLegacy({}, "native-controls-test", "Marker");
    brush::BrushResource image;
    image.id="shared-grain"; image.name="Grain"; image.width=4; image.height=4;
    image.kind=brush::ResourceKind::Grayscale8;
    image.setPixels(std::vector<std::uint8_t>(16, 127));
    CHECK(doc.addResource(image));
    brush::BrushTextureLayer grain; grain.id="grain-layer"; grain.resourceId=image.id;
    doc.textureLayers.push_back(grain);
    CHECK(doc.setParameter("aspect", 220));
    CHECK(doc.setParameter("tip-angle", 40));
    CHECK(brush::saveBrushFile(QFileInfo(source).filesystemFilePath(), doc));
    const QByteArray assetBefore = bytesOf(source);
    CHECK(!assetBefore.isEmpty());

    BrushSettings settings;
    SubToolLibrary library(&settings);
    CHECK(library.initializePersistence(manifest));
    library.setTool(QStringLiteral("brush"));
    const QString markers = library.createTab(QStringLiteral("Markers"));
    CHECK(!markers.isEmpty());
    CHECK(library.currentTabId() == markers);

    const auto result = library.installNativeBrushInTab(QUrl::fromLocalFile(source), markers);
    CHECK(result.value(QStringLiteral("installed")).toBool());
    CHECK(result.value(QStringLiteral("supported")).toBool());
    CHECK(result.value(QStringLiteral("tabId")).toString() == markers);
    CHECK(result.value(QStringLiteral("tabName")).toString() == QStringLiteral("Markers"));
    const QString id = result.value(QStringLiteral("id")).toString();
    CHECK(!id.isEmpty());
    CHECK(library.currentTabId() == markers && library.currentBrushId() == id);
    CHECK(settings.nativeBrushDocument() && *settings.nativeBrushDocument() == doc);
    CHECK(library.nativeControls().size() >= 8);
    CHECK(hasControl(library.nativeControls(), QStringLiteral("aspect")));
    CHECK(hasControl(library.nativeControls(), QStringLiteral("tip-angle")));
    CHECK(hasControl(library.nativeControls(), QStringLiteral("follow-direction")));

    const auto beforeUpdate = settings.nativeBrushDocument();
    const auto* sharedPixels = beforeUpdate->resource("shared-grain")->pixels().data();
    CHECK(library.setNativeControl(QStringLiteral("tip-angle"), 55));
    CHECK(settings.nativeBrushDocument()->resource("shared-grain")->pixels().data() == sharedPixels);
    CHECK(settings.nativeBrushDocument());
    CHECK(settings.nativeBrushDocument()->parameters.value("tip-angle") == 55);
    CHECK(library.currentNativeModified());
    CHECK(bytesOf(source) == assetBefore); // the user's .kb is untouched
    // The private library snapshot is untouched as well.
    CHECK(settings.nativeBrushDocument()->parameters.value("aspect") == 220);

    // During a drag, publish each validated native value immediately, but do
    // not reload texture resources, rewrite the manifest on every tick, or
    // rebuild the Repeater that owns the pointer grab.
    const QByteArray manifestBeforeDrag = bytesOf(manifest);
    QSignalSpy changed(&library, &SubToolLibrary::currentChanged);
    library.beginInteractiveEdit();
    for (int angle = 56; angle <= 70; ++angle) {
        CHECK(library.setNativeControl(QStringLiteral("tip-angle"), angle));
        CHECK(settings.nativeBrushDocument()->parameters.value("tip-angle") == angle);
        CHECK(settings.nativeBrushDocument()->resource("shared-grain")->pixels().data() == sharedPixels);
    }
    CHECK(changed.size() == 0);
    CHECK(bytesOf(manifest) == manifestBeforeDrag);
    library.endInteractiveEdit();
    CHECK(changed.size() == 1);
    CHECK(bytesOf(manifest) != manifestBeforeDrag);
    CHECK(library.setNativeControl(QStringLiteral("tip-angle"), 55));

    {
        SubToolLibrary restarted(&settings);
        CHECK(restarted.initializePersistence(manifest));
        restarted.setTool(QStringLiteral("brush"));
        restarted.selectTabById(markers);
        restarted.selectById(id);
        CHECK(settings.nativeBrushDocument());
        CHECK(settings.nativeBrushDocument()->parameters.value("tip-angle") == 55);
        CHECK(restarted.currentNativeModified());
        CHECK(restarted.resetCurrentNativeOverrides());
        CHECK(!restarted.currentNativeModified());
        CHECK(settings.nativeBrushDocument());
        CHECK(settings.nativeBrushDocument()->parameters.value("tip-angle") == 40);
        CHECK(bytesOf(source) == assetBefore);
    }

    // A valid document in a library that cannot be written is a library
    // failure, not a renderer-support failure.
    SubToolLibrary noLibrary(&settings);
    const auto unavailable = noLibrary.installNativeBrush(QUrl::fromLocalFile(source));
    CHECK(unavailable.value(QStringLiteral("supported")).toBool());
    CHECK(!unavailable.value(QStringLiteral("installed")).toBool());
    CHECK(!unavailable.value(QStringLiteral("error")).toString().isEmpty());

    // Unsupported stored data is honestly refused.
    auto unsupported = doc;
    CHECK(unsupported.setParameter("accumulate", 0));
    const QString unsupportedFile = dir.filePath(QStringLiteral("Unsupported.kb"));
    CHECK(brush::saveBrushFile(QFileInfo(unsupportedFile).filesystemFilePath(), unsupported));
    const auto rejected = library.installNativeBrush(QUrl::fromLocalFile(unsupportedFile));
    CHECK(!rejected.value(QStringLiteral("supported")).toBool());
    CHECK(!rejected.value(QStringLiteral("installed")).toBool());
    CHECK(rejected.value(QStringLiteral("error")).toString().contains(QStringLiteral("Accumulation")));

    std::printf("%d checks, 0 failures\n", g_checks);
    std::puts("Native install outcomes, tab selection, overrides, reset and asset immutability passed.");
    return 0;
}
