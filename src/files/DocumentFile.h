#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace komapaint {

class CanvasDocument;

// Strict native .koma reader/writer. Versions 1 and 2 load with default
// layer metadata. Version 3 adds blend and label bytes; v4 adds sparse
// material composition, v5 persists drying and settling state, and v6 adds
// substrate settings. Version 7 stores each layer's storage extent so an
// imported image can keep original-resolution pixels that extend beyond the
// document canvas. Version 8 adds signed per-layer storage origins and
// signed tile/material coordinates so artwork can extend left, top, right and
// bottom without moving document pixels. Version 9 adds a validated extension
// section: layer folders, explicit reference-layer flags, and verbatim
// retention of extension blocks this build does not understand. Unknown
// versions are rejected rather than silently discarded. Digital artwork
// remains document-space ARGB rectangles. See
// docs/architecture/file-format.md for the binary layout and safety model.
class DocumentFile {
public:
    // Latest supported version. v6 adds substrate settings; v7 adds layer
    // extents larger than the document canvas (for un-resampled imports).
    static constexpr quint16 FormatVersion = 9;
    // v6 adds the substrate profile; v7 stores a per-layer storage
    // width/height before the tile rectangles; v8 adds the signed storage
    // origin and signed tile/material coordinates.
    static constexpr quint16 SurfaceVersion = 6;
    static constexpr quint16 LayerExtentVersion = 7;
    static constexpr quint16 LayerOriginVersion = 8;
    static constexpr quint16 LayerOrganizationVersion = 9;
    static constexpr quint16 MaterialLifecycleVersion = 5;
    static constexpr quint16 MaterialVersion = 4;
    static constexpr quint16 LayerMetadataVersion = 3;
    static constexpr quint16 FlatEnvelopeVersion = 2;
    // Legacy version written by KomaPaint before the project envelope
    // existed. Read-only support; never written.
    static constexpr quint16 LegacyFormatVersion = 1;
    // Document kind ids (the first payload byte of each document).
    static constexpr quint8 DocumentKindIllustration = 1;
    // Hard upper bound on documents per file; generous for future
    // multi-page projects, prevents absurd allocations on hostile input.
    static constexpr quint32 MaxDocuments = 8;
    static constexpr const char* FileExtension = "koma";
    // Identification only, not validation; DocumentFile::open validates the
    // entire document, its version and checksum before constructing it.
    static bool hasNativeHeader(const QByteArray& prefix) noexcept;
    // A corrupt or hostile file must not exhaust memory before validation.
    static constexpr quint64 MaxFileBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL;
    static constexpr quint32 MaxLayers = 512;
    static constexpr quint32 MaxTileRectsPerLayer = 262144;
    static constexpr qsizetype MaxTitleBytes = 4096;   // UTF-8 bytes
    static constexpr qsizetype MaxNameBytes = 1024;    // UTF-8 bytes
    // Extension blocks are bounded by the file-size limit; this is only the
    // protocol's count bound, not a feature limit.
    static constexpr quint32 MaxExtensionBlocks = 64;

    // Atomically saves the document. The new file is fully written and synced
    // to a temporary file in the destination directory first; the previous
    // file (if any) is only replaced afterwards, and only on success. On any
    // failure the previous file is left untouched and *error (if given) is
    // set to a human-readable message.
    static bool save(const CanvasDocument& document, const QString& path, QString* error = nullptr);

    // Reads and fully validates the file before constructing anything.
    // Returns a detached, unmodified document on success (caller takes
    // ownership), or nullptr on any failure. Never modifies the file and
    // never touches any other document, so a failed open cannot harm
    // existing artwork. Versions 2 through 9 must describe exactly one
    // illustration document.
    static CanvasDocument* open(const QString& path, QString* error = nullptr);

    // IEEE CRC-32 (zlib polynomial), for the format's end-of-file checksum.
    // Exposed for tests.
    static quint32 crc32(const QByteArray& bytes);
};

} // namespace komapaint
