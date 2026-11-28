#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QThreadPool>

namespace komapaint {

// Decodes an image file off the GUI thread. Qt's image plugins can spend a
// noticeable amount of time on a large PNG/JPEG, so import and "open as a new
// illustration" both use this service instead of calling QImageReader on the
// event-loop thread.
//
// Decoding is intentionally serialised: a multi-file drop imports one file at
// a time, in the order the artist dropped them, instead of holding several
// full-resolution images in memory at once.
class ImageImportService : public QObject {
    Q_OBJECT
public:
    explicit ImageImportService(QObject* parent = nullptr);
    ~ImageImportService() override;

    // Returns a request id; the image (or error) arrives through loaded().
    // maxSize optionally asks the decoder to scale a larger image down during
    // decode, so an 8K photograph imported into a 2K canvas never needs the
    // full 8K QImage in memory. An invalid size leaves the source dimensions
    // untouched.
    quint64 enqueue(const QString& path, const QSize& maxSize = {});

    static QStringList supportedImageExtensions();
    static QString supportedFormatsText();

signals:
    // Always emitted on the thread that owns this service.
    void loaded(quint64 id, const QString& path, const QImage& image,
                const QSize& originalSize, bool scaled, const QString& error);

private:
    QThreadPool m_pool;
    quint64 m_nextId = 1;
};

}  // namespace komapaint
