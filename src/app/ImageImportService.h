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
    // The source is decoded at its original resolution. Importing never
    // resamples an image just because it is larger than the canvas.
    quint64 enqueue(const QString& path);

    static QStringList supportedImageExtensions();
    static QString supportedFormatsText();

signals:
    // Always emitted on the thread that owns this service.
    void loaded(quint64 id, const QString& path, const QImage& image, const QString& error);

private:
    QThreadPool m_pool;
    quint64 m_nextId = 1;
};

}  // namespace komapaint
