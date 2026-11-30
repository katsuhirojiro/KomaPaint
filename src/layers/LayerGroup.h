#pragma once

#include <QString>
#include <QtGlobal>

namespace komapaint {

// A folder in the layer stack. Groups are document data: they own nothing but
// membership, so deleting a folder never deletes artwork. `parentId` is 0 for
// a root folder; any nesting depth is allowed. `order` is only the ordering of
// sibling folders that have no artwork yet; once a folder has layers its
// position follows those layers in the stack.
struct LayerGroup {
    quint64 id = 0;
    quint64 parentId = 0;
    QString name;
    bool visible = true;
    bool isReference = false;
    quint32 order = 0;
};

} // namespace komapaint
