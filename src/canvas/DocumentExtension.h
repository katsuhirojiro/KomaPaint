#pragma once

#include <QByteArray>
#include <QtGlobal>

namespace komapaint {

// One envelope extension block from a .koma file. Blocks this build does not
// understand are retained verbatim and written back on save. `tag` is exactly
// four bytes so a future tag can never be confused with a shorter one.
struct DocumentExtensionBlock {
    QByteArray tag;
    quint32 flags = 0;
    QByteArray payload;
};

} // namespace komapaint
