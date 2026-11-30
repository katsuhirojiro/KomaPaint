#include "ReferencePolicy.h"

#include "Layer.h"
#include "LayerModel.h"

#include <algorithm>

namespace komapaint {

ResolvedReference ReferenceResolver::resolve(const LayerModel& layers, const ReferencePolicy& policy)
{
    ResolvedReference result;
    const int count = layers.rowCount();
    auto groupExcluded = [&](quint64 groupId) {
        int guard = 0;
        while (groupId != 0 && guard++ <= layers.groups().size()) {
            if (policy.excludedGroupIds.contains(groupId)) return true;
            const LayerGroup* group = layers.groupById(groupId);
            if (!group) break;
            groupId = group->parentId;
        }
        return false;
    };
    auto inReferenceFolder = [&](quint64 groupId) {
        if (policy.referenceFolderIds.isEmpty()) return false;
        int guard = 0;
        while (groupId != 0 && guard++ <= layers.groups().size()) {
            if (policy.referenceFolderIds.contains(groupId)) return true;
            const LayerGroup* group = layers.groupById(groupId);
            if (!group) break;
            groupId = group->parentId;
        }
        return false;
    };

    for (int row = 0; row < count; ++row) {
        Layer* layer = layers.layerAt(row);
        if (!layer) continue;
        if (policy.excludedRows.contains(row)) continue;
        if (groupExcluded(layer->groupId())) continue;
        if (policy.excludeEditingLayer && row == layers.activeLayerIndex()) continue;
        if (policy.excludeLockedLayers && layer->isLocked()) continue;
        if (!policy.includeHidden && !layers.isLayerEffectivelyVisible(row)) continue;

        bool participates = false;
        switch (policy.scope) {
        case ReferenceScope::CurrentLayer:
            participates = row == layers.activeLayerIndex();
            break;
        case ReferenceScope::AllVisible:
            participates = true;
            break;
        case ReferenceScope::SelectedLayers:
            participates = policy.selectedRows.contains(row);
            break;
        case ReferenceScope::ReferenceLayers:
            participates = layers.isLayerEffectivelyReference(row);
            break;
        case ReferenceScope::ReferenceFolder:
            participates = inReferenceFolder(layer->groupId());
            break;
        case ReferenceScope::ColorLabels:
            participates = layer->colorLabel() >= 0 && layer->colorLabel() < 8
                && (policy.labelMask & (1u << layer->colorLabel())) != 0;
            break;
        }
        if (participates) result.layerRows.push_back(row);
    }
    if (policy.scope == ReferenceScope::ReferenceFolder && policy.referenceFolderIds.isEmpty())
        result.error = QStringLiteral("Choose at least one reference folder.");
    else if (policy.scope == ReferenceScope::SelectedLayers && policy.selectedRows.isEmpty())
        result.error = QStringLiteral("Select at least one layer to reference.");
    return result;
}

} // namespace komapaint
