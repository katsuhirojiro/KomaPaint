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
#include <utility>

namespace komapaint {
namespace {

struct DecodeResult {
    QImage image;
    QString error;
};

DecodeResult decodeImage(const QString& path)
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
        // No arbitrary pixel or file-size quota and no automatic scaling.
        // The imported layer keeps the artist's source pixels, including
        // resolution and alpha, even when the image is larger than the canvas.
        result.image = reader.read();
        if (result.image.isNull()) {
            const QString detail = reader.errorString();
            result.error = QStringLiteral("\"%1\" could not be decoded%2.")
                               .arg(info.fileName(),
                                    detail.isEmpty() ? QString() : QStringLiteral(": %1").arg(detail));
            return result;
        }
        // Keep the decoder's native layout. The import writer understands the
        // common 8-bit layouts directly (ARGB32, RGB32, RGBA8888/RGBX8888,
        // RGB888/BGR888, grayscale, indexed and alpha) and converts only
        // unusual formats. Converting every image
        // here used to allocate a second full-resolution copy before the first
        // one was released, which is significant for large photographs on a
        // low-memory machine.
        if (result.image.format() == QImage::Format_Invalid) {
            result.error = QStringLiteral("\"%1\" could not be converted to the image format KomaPaint uses.").arg(info.fileName());
        }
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
    DecodeRunnable(ImageImportService* service, quint64 id, QString path)
        : m_service(service), m_id(id), m_path(std::move(path)) {}
    void run() override
    {
        DecodeResult result = decodeImage(m_path);
        // The service lives on the GUI thread. If the application is closing,
        // the queued call is discarded with the service instead of touching a
        // destroyed object.
        QMetaObject::invokeMethod(m_service, [service = m_service, id = m_id,
                                              path = m_path,
                                              image = std::move(result.image),
                                              error = std::move(result.error)]() mutable {
            emit service->loaded(id, path, image, error);
        }, Qt::QueuedConnection);
    }
private:
    ImageImportService* m_service;
    quint64 m_id;
    QString m_path;
};

}  // namespace

ImageImportService::ImageImportService(QObject* parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    // Qt's default image allocation ceiling is an arbitrary guard that can
    // reject a perfectly valid large illustration. Decode failures and
    // std::bad_alloc are handled below instead. A source image used as a
    // standalone document still has to satisfy CanvasDocument's maximum
    // canvas; importing into an existing illustration can keep its full size.
    QImageReader::setAllocationLimit(0);
}

ImageImportService::~ImageImportService()
{
    m_queue.clear();
    m_pool.clear();
    m_pool.waitForDone();
}

quint64 ImageImportService::enqueue(const QString& path)
{
    const quint64 id = m_nextId++;
    m_queue.append(QPair<quint64, QString>(id, QFileInfo(path).absoluteFilePath()));
    startNext();
    return id;
}

void ImageImportService::imageHandled(quint64 id)
{
    if (!m_busy || id != m_activeId) return;
    m_activeId = 0;
    m_busy = false;
    startNext();
}

void ImageImportService::startNext()
{
    if (m_busy || m_queue.isEmpty()) return;
    const auto next = m_queue.takeFirst();
    m_activeId = next.first;
    m_busy = true;
    m_pool.start(new DecodeRunnable(this, next.first, next.second));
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
