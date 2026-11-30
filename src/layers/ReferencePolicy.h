#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace komapaint {

class LayerModel;

enum class ReferenceScope {
    CurrentLayer,
    AllVisible,
    SelectedLayers,
    ReferenceLayers,
    ReferenceFolder,
    ColorLabels
};

enum class SelectionBinding {
    None,
    UseSelectionAsBoundary
};

// Data-only description of which layers a region/boundary operation may sample.
// It never composites and never modifies a layer. Rows are LayerModel flat rows,
// valid for the duration of one operation.
struct ReferencePolicy {
    ReferenceScope scope = ReferenceScope::AllVisible;
    bool includeHidden = false;
    bool excludeEditingLayer = false;
    bool excludeLockedLayers = false;
    QVector<int> selectedRows;
    QVector<quint64> referenceFolderIds;
    quint8 labelMask = 0;             // bit per colour label (0 = none)
    QVector<int> excludedRows;
    QVector<quint64> excludedGroupIds;
    SelectionBinding selection = SelectionBinding::None;
    bool canvasBorderIsBoundary = true;
};

struct ResolvedReference {
    QVector<int> layerRows;           // flat z-order, top first
    QString error;
    bool ok() const { return error.isEmpty(); }
};

class ReferenceResolver
{
public:
    // Returns participating leaf layers in flat z-order. Effective visibility
    // is layer.visible && all ancestors visible; includeHidden bypasses only
    // that visibility test, never reference protection or exclusions.
    static ResolvedReference resolve(const LayerModel& layers, const ReferencePolicy& policy);
};

} // namespace komapaint
