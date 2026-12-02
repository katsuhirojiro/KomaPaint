#include "PlatformFileAccess.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

#if defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

#include <algorithm>
#include <cstddef>

namespace komapaint::platform {
namespace {

QString cacheDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("saf-read"));
}

// A bounded cleanup keeps repeated picker sessions from growing the cache
// forever. It only touches our own saf-read directory.
void pruneOldCopies()
{
    QDir dir(cacheDirectory());
    if (!dir.exists()) return;
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-7);
    const auto entries = dir.entryInfoList(QDir::Files | QDir::NoSymLinks);
    for (const QFileInfo& info : entries) {
        if (info.lastModified().toUTC() < cutoff) QFile::remove(info.absoluteFilePath());
    }
}

#if defined(Q_OS_ANDROID)
// Android's document picker returns content:// URIs, and the URI itself often
// ends in a provider-specific numeric document id (":1234", "msf:42") rather
// than the user's filename. Qt Quick Dialogs exposes only that URI, so ask the
// ContentResolver for OpenableColumns.DISPLAY_NAME. This is the missing piece
// that lets a picked .koma be distinguished from a picked .png; guessing from
// the URI would silently route every Android document through image import.
QString contentDisplayName(const QString& uri)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return {};
    const QJniObject resolver = context.callObjectMethod(
        "getContentResolver", "()Landroid/content/ContentResolver;");
    if (!resolver.isValid()) return {};
    const QJniObject parsed = QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(uri).object<jstring>());
    if (!parsed.isValid()) return {};
    const QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
        parsed.object(), static_cast<jobject>(nullptr), static_cast<jstring>(nullptr),
        static_cast<jobject>(nullptr), static_cast<jstring>(nullptr));
    if (!cursor.isValid()) return {};
    QString name;
    if (cursor.callMethod<jboolean>("moveToFirst", "()Z")) {
        const jint column = cursor.callMethod<jint>(
            "getColumnIndex", "(Ljava/lang/String;)I",
            QJniObject::fromString(QStringLiteral("_display_name")).object<jstring>());
        if (column >= 0) {
            const QJniObject value = cursor.callObjectMethod(
                "getString", "(I)Ljava/lang/String;", column);
            if (value.isValid()) name = value.toString();
        }
    }
    cursor.callMethod<void>("close", "()V");
    QJniEnvironment env;
    env.checkAndClearExceptions();
    return name;
}
#endif

}  // namespace

bool FileAccess::isContentUri(const QString& pathOrUrl)
{
    return pathOrUrl.startsWith(QStringLiteral("content:"), Qt::CaseInsensitive);
}

QString FileAccess::normalizedPath(const QString& pathOrUrl)
{
    if (pathOrUrl.isEmpty()) return {};
    // Windows drive-letter ("C:/...") and UNC ("\\\\server\\share") paths are
    // plain filesystem paths, not URLs: QUrl would parse "c:" as a scheme.
    if (pathOrUrl.size() >= 3 && pathOrUrl[1] == u':' && pathOrUrl[0].isLetter()
        && (pathOrUrl[2] == u'/' || pathOrUrl[2] == u'\\')) {
        return pathOrUrl;
    }
    if (pathOrUrl.startsWith(QStringLiteral("\\\\"))) return pathOrUrl;
    const QUrl url(pathOrUrl);
    if (url.isLocalFile()) return url.toLocalFile();
    if (isContentUri(pathOrUrl)) return url.toString(QUrl::FullyEncoded);
    if (url.scheme().isEmpty()) return pathOrUrl;
    return {};
}

QString FileAccess::displayName(const QString& pathOrUrl)
{
    if (isContentUri(pathOrUrl)) {
#if defined(Q_OS_ANDROID)
        const QString providerName = contentDisplayName(pathOrUrl);
        if (!providerName.isEmpty()) return providerName;
#endif
        const QString name = QUrl(pathOrUrl).fileName(QUrl::FullyDecoded);
        if (!name.isEmpty()) return name;
        return QStringLiteral("Document");
    }
    return QFileInfo(pathOrUrl).fileName();
}

QString FileAccess::mimeType(const QString& pathOrUrl)
{
#if defined(Q_OS_ANDROID)
    if (!isContentUri(pathOrUrl)) return {};
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return {};
    const QJniObject resolver = context.callObjectMethod(
        "getContentResolver", "()Landroid/content/ContentResolver;");
    if (!resolver.isValid()) return {};
    const QJniObject parsed = QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(pathOrUrl).object<jstring>());
    if (!parsed.isValid()) return {};
    const QJniObject value = resolver.callObjectMethod(
        "getType", "(Landroid/net/Uri;)Ljava/lang/String;", parsed.object());
    QJniEnvironment env;
    env.checkAndClearExceptions();
    return value.isValid() ? value.toString() : QString();
#else
    Q_UNUSED(pathOrUrl);
    return {};
#endif
}

QString FileAccess::suffix(const QString& pathOrUrl)
{
    const QString name = displayName(pathOrUrl);
    const int dot = name.lastIndexOf(u'.');
    return dot >= 0 && dot + 1 < name.size() ? name.mid(dot + 1).toLower() : QString();
}

bool FileAccess::copyReadStream(QIODevice& source, QIODevice& destination, QString* error)
{
    char buffer[64 * 1024];
    for (;;) {
        const qint64 count = source.read(buffer, sizeof buffer);
        if (count < 0) {
            if (error) *error = QStringLiteral("The document provider stopped while reading this file.");
            return false;
        }
        if (count == 0) return true;
        qint64 written = 0;
        while (written < count) {
            const qint64 n = destination.write(buffer + written, count - written);
            if (n <= 0) {
                if (error) *error = QStringLiteral("The imported file could not be copied into the application cache.");
                return false;
            }
            written += n;
        }
    }
}

QString FileAccess::materializeForRead(const QString& pathOrUrl, QString* error)
{
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return QString();
    };
    const QString path = normalizedPath(pathOrUrl);
    if (path.isEmpty()) return fail(QStringLiteral("That file location is not a local file or a document URI."));
    if (!isContentUri(path)) return path;

    pruneOldCopies();
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("The document provider could not open this file for reading."));

    if (!QDir().mkpath(cacheDirectory()))
        return fail(QStringLiteral("The application cache folder could not be created for this file."));

    QString extension = suffix(path);
    if (extension.size() > 16 || !std::all_of(extension.cbegin(), extension.cend(), [](QChar c) {
            return c.isLetterOrNumber();
        })) {
        extension.clear();
    }
    const QString target = QDir(cacheDirectory()).filePath(
        QUuid::createUuid().toString(QUuid::WithoutBraces)
        + (extension.isEmpty() ? QString() : QChar(u'.') + extension));
    QSaveFile copy(target);
    copy.setDirectWriteFallback(false);
    if (!copy.open(QIODevice::WriteOnly))
        return fail(QStringLiteral("The imported file could not be copied into the application cache."));
    // SAF providers may report unknown/zero length even when their stream
    // contains bytes. QFile::atEnd() can therefore be true before the first
    // read; only the read result is authoritative for this blocking stream.
    if (!copyReadStream(source, copy, error)) return {};
    if (!copy.commit())
        return fail(QStringLiteral("The imported file could not be finalized in the application cache."));
    return target;
}

bool FileAccess::copyToContentUri(const QString& localPath, const QString& contentUri,
                                  QString* error)
{
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (!isContentUri(contentUri))
        return fail(QStringLiteral("The save destination is not a document URI."));
    QFile source(localPath);
    if (!source.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("The prepared project file could not be read."));
    QFile destination(contentUri);
    // QFile's Android content engine supports openFileDescriptor("w") for an
    // existing SAF document. Truncate is required because the provider keeps
    // the previously saved bytes otherwise.
    if (!destination.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(QStringLiteral("The document provider could not open this file for writing."));
    while (!source.atEnd()) {
        const QByteArray block = source.read(1 << 20);
        if (block.isEmpty() && source.error() != QFileDevice::NoError)
            return fail(QStringLiteral("The prepared project file could not be read."));
        if (destination.write(block) != block.size())
            return fail(QStringLiteral("The document provider could not store the complete project."));
    }
    if (!destination.flush())
        return fail(QStringLiteral("The document provider could not flush the project to storage."));
    destination.close();
    return true;
}

void FileAccess::preserveAccess(const QString& pathOrUrl)
{
#if defined(Q_OS_ANDROID)
    if (!isContentUri(pathOrUrl)) return;
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return;
    const QJniObject resolver = context.callObjectMethod(
        "getContentResolver", "()Landroid/content/ContentResolver;");
    if (!resolver.isValid()) return;
    const QJniObject parsed = QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(pathOrUrl).object<jstring>());
    if (!parsed.isValid()) return;
    // Take read and write separately. A typical Open dialog grants only read,
    // and passing read|write when write was never granted makes the whole call
    // fail, which would lose the read grant we do have. Qt clears the
    // SecurityException from a refused write; the temporary grant remains
    // usable for the current session.
    resolver.callMethod<void>("takePersistableUriPermission", "(Landroid/net/Uri;I)V",
                             parsed.object(), jint(1)); // FLAG_GRANT_READ_URI_PERMISSION
    resolver.callMethod<void>("takePersistableUriPermission", "(Landroid/net/Uri;I)V",
                             parsed.object(), jint(2)); // FLAG_GRANT_WRITE_URI_PERMISSION
    QJniEnvironment env;
    env.checkAndClearExceptions();
#else
    Q_UNUSED(pathOrUrl);
#endif
}

}  // namespace komapaint::platform
