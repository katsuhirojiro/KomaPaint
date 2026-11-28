#include "ImageImportService.h"

#include <QFileInfo>
#include <QImageReader>
#include <QMetaObject>
#include <QPointer>
#include <QRunnable>
#include <QSize>
#include <QStringList>
#include <exception>
#include <new>
#include <stdexcept>

namespace komapaint {
namespace {

struct DecodeResult {
    QImage image;
    QSize originalSize;
    bool scaled = false;
    QString error;
};

DecodeResult decodeImage(const QString& path, const QSize& maxSize)
{
    DecodeResult result;
    const QFileInfo info(path);
    if (!info.exists()) {
        result.error = QStringLiteral("\"%1\" does not exist.").arg(info.fileName());
        return result;
    }
    if (!info.isFile()) {
        result.error = QStringLiteral("\"%1\" is not a file.").arg(info.fileName());
        return result;
    }
    if (!info.isReadable()) {
        result.error = QStringLiteral("\"%1\" cannot be read. Check the file permissions.").arg(info.fileName());
        return result;
    }

    try {
        QImageReader reader(path);
        // Honour EXIF orientation. The imported layer should look like the
        // photograph/illustration does in other applications.
        reader.setAutoTransform(true);
        // The extension is only a hint; a PNG renamed to .jpg should still
        // decode correctly, and an unsupported extension should not be
        // trusted just because it looks familiar.
        reader.setDecideFormatFromContent(true);
        if (!reader.canRead()) {
            const QString detail = reader.errorString();
            result.error = QStringLiteral("\"%1\" is not an image this KomaPaint build can read%2. Supported formats: %3.")
                               .arg(info.fileName(),
                                    detail.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(detail),
                                    ImageImportService::supportedFormatsText());
            return result;
        }
        // No arbitrary pixel or file-size quota. When the caller supplies a
        // document size, ask the decoder to produce only the fitted image;
        // that keeps a large import from allocating the full source bitmap.
        const QSize sourceSize = reader.size();
        result.originalSize = sourceSize;
        if (sourceSize.isValid() && maxSize.isValid()
            && (sourceSize.width() > maxSize.width() || sourceSize.height() > maxSize.height())) {
            const QSize fitted = sourceSize.scaled(maxSize, Qt::KeepAspectRatio);
            if (fitted.isValid()) {
                reader.setScaledSize(fitted);
                result.scaled = true;
            }
        }
        result.image = reader.read();
        if (!result.image.isNull() && !result.originalSize.isValid())
            result.originalSize = result.image.size();
        if (result.image.isNull()) {
            const QString detail = reader.errorString();
            result.error = QStringLiteral("\"%1\" could not be decoded%2.")
                               .arg(info.fileName(),
                                    detail.isEmpty() ? QString() : QStringLiteral(": %1").arg(detail));
            return result;
        }
        // Straight RGBA keeps the source alpha and makes the tile writer's
        // byte order explicit. This conversion does not alter colour values.
        result.image = result.image.convertToFormat(QImage::Format_RGBA8888);
        if (result.image.isNull())
            result.error = QStringLiteral("\"%1\" could not be converted to the image format KomaPaint uses.").arg(info.fileName());
    } catch (const std::bad_alloc&) {
        result.image = QImage();
        result.error = QStringLiteral("\"%1\" is too large for the available memory. No artwork was changed.").arg(info.fileName());
    } catch (const std::length_error&) {
        result.image = QImage();
        result.error = QStringLiteral("\"%1\" is too large to import. No artwork was changed.").arg(info.fileName());
    } catch (const std::exception& e) {
        result.image = QImage();
        result.error = QStringLiteral("\"%1\" could not be imported: %2").arg(info.fileName(), QString::fromUtf8(e.what()));
    }
    return result;
}

class DecodeRunnable : public QRunnable {
public:
    DecodeRunnable(ImageImportService* service, quint64 id, QString path, QSize maxSize)
        : m_service(service), m_id(id), m_path(std::move(path)), m_maxSize(maxSize) {}
    void run() override
    {
        DecodeResult result = decodeImage(m_path, m_maxSize);
        // The service lives on the GUI thread. If the application is closing,
        // the queued call is discarded with the service instead of touching a
        // destroyed object.
        QMetaObject::invokeMethod(m_service, [service = m_service, id = m_id,
                                              path = m_path,
                                              image = std::move(result.image),
                                              originalSize = result.originalSize,
                                              scaled = result.scaled,
                                              error = std::move(result.error)]() mutable {
            emit service->loaded(id, path, image, originalSize, scaled, error);
        }, Qt::QueuedConnection);
    }
private:
    ImageImportService* m_service;
    quint64 m_id;
    QString m_path;
    QSize m_maxSize;
};

}  // namespace

ImageImportService::ImageImportService(QObject* parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    // Qt's default image allocation ceiling is an arbitrary guard that can
    // reject a perfectly valid large illustration. Decode failures and
    // std::bad_alloc are handled below instead; the canvas dimension limit
    // still prevents an image that cannot fit a document.
    QImageReader::setAllocationLimit(0);
}

ImageImportService::~ImageImportService()
{
    m_pool.clear();
    m_pool.waitForDone();
}

quint64 ImageImportService::enqueue(const QString& path, const QSize& maxSize)
{
    const quint64 id = m_nextId++;
    m_pool.start(new DecodeRunnable(this, id, QFileInfo(path).absoluteFilePath(), maxSize));
    return id;
}

QStringList ImageImportService::supportedImageExtensions()
{
    QStringList extensions;
    const auto formats = QImageReader::supportedImageFormats();
    for (const QByteArray& format : formats) {
        const QString suffix = QString::fromLatin1(format).toLower();
        if (!suffix.isEmpty() && !extensions.contains(suffix)) extensions.append(suffix);
    }
    extensions.sort();
    return extensions;
}

QString ImageImportService::supportedFormatsText()
{
    const auto extensions = supportedImageExtensions();
    QStringList upper;
    for (const QString& extension : extensions) upper.append(extension.toUpper());
    return upper.isEmpty() ? QStringLiteral("no image formats are available") : upper.join(QStringLiteral(", "));
}

}  // namespace komapaint
