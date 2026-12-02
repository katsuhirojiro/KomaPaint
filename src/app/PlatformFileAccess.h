#pragma once

#include <QString>

class QIODevice;

namespace komapaint::platform {

// Portable boundary for native file locations.
//
// Desktop paths are ordinary local files. Android's Storage Access Framework
// returns content:// URIs instead of filesystem paths; Qt's Android content
// file engine can read and write those URIs through QFile, but QSaveFile cannot
// replace them atomically and the rest of KomaPaint deliberately works with
// local paths. This adapter keeps that difference at the edge:
//
//   * normalizedPath()     accepts plain paths, file:// URLs and content://
//   * materializeForRead() copies a content URI into the app cache for the
//                          duration of a decode/open, preserving the URI as the
//                          document's identity for the next save
//   * copyToContentUri()   publishes an already validated local save back to
//                          the user-selected SAF document
//
// No HTTP, cloud or account access is involved, and no storage permission is
// required for these document-picker flows.
class FileAccess
{
public:
    static bool isContentUri(const QString& pathOrUrl);
    static QString normalizedPath(const QString& pathOrUrl);
    static QString displayName(const QString& pathOrUrl);
    static QString suffix(const QString& pathOrUrl);
    // Provider-declared MIME type, or an empty string when the platform does
    // not expose one. Android uses this to disambiguate document URIs whose
    // display name has no extension.
    static QString mimeType(const QString& pathOrUrl);

    // Returns a local readable path. Local files are returned unchanged;
    // content:// URIs are copied into the cache. Remote schemes are rejected.
    static QString materializeForRead(const QString& pathOrUrl, QString* error = nullptr);

    // Copy a blocking input until read returns EOF, rather than trusting a
    // provider's optional size metadata. The caller controls publication.
    static bool copyReadStream(QIODevice& source, QIODevice& destination,
                               QString* error = nullptr);

    // Copies a fully written local file to an existing SAF document. The caller
    // must not treat this as atomic replacement: SAF does not offer one.
    static bool copyToContentUri(const QString& localPath, const QString& contentUri,
                                 QString* error = nullptr);

    // Asks Android's Storage Access Framework to keep this document grant
    // across activity restarts so restored session tabs remain readable.
    // A provider may refuse (for example a one-shot VIEW grant); that is not
    // an error for the current session. No-op elsewhere.
    static void preserveAccess(const QString& pathOrUrl);
};

}  // namespace komapaint::platform
