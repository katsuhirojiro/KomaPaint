#include "LayerTreeModel.h"

#include "Layer.h"
#include "LayerModel.h"

#include <algorithm>
#include <limits>

namespace komapaint {
namespace {

constexpr int EmptyGroupAnchor = std::numeric_limits<int>::min();

}

LayerTreeModel::LayerTreeModel(LayerModel* model, QObject* parent)
    : QAbstractListModel(parent), m_model(model)
{
    if (!m_model) return;
    connect(m_model, &LayerModel::groupsChanged, this, &LayerTreeModel::rebuild);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &LayerTreeModel::rebuild);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &LayerTreeModel::rebuild);
    connect(m_model, &QAbstractItemModel::rowsMoved, this, &LayerTreeModel::rebuild);
    connect(m_model, &QAbstractItemModel::modelReset, this, &LayerTreeModel::rebuild);
    connect(m_model, &QAbstractItemModel::dataChanged, this, [this] {
        if (!m_nodes.isEmpty()) emit dataChanged(index(0), index(m_nodes.size() - 1));
    });
    connect(m_model, &LayerModel::activeLayerIndexChanged, this, [this] { emit activeRowChanged(); });
    rebuild();
}

int LayerTreeModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_nodes.size();
}

int LayerTreeModel::rowForLayer(int layerRow) const
{
    for (int i = 0; i < m_nodes.size(); ++i)
        if (!m_nodes[i].group && m_nodes[i].layerRow == layerRow) return i;
    return -1;
}

int LayerTreeModel::layerRowAt(int displayRow) const
{
    if (displayRow < 0 || displayRow >= m_nodes.size() || m_nodes[displayRow].group) return -1;
    return m_nodes[displayRow].layerRow;
}

bool LayerTreeModel::isGroupRow(int displayRow) const
{
    return displayRow >= 0 && displayRow < m_nodes.size() && m_nodes[displayRow].group;
}

int LayerTreeModel::activeRow() const
{
    return m_model ? rowForLayer(m_model->activeLayerIndex()) : -1;
}

bool LayerTreeModel::isExpanded(quint64 groupId) const
{
    return m_expanded.value(groupId, true);
}

void LayerTreeModel::toggleExpanded(quint64 groupId)
{
    if (!m_model || !m_model->groupById(groupId)) return;
    m_expanded.insert(groupId, !isExpanded(groupId));
    rebuild();
    emit activeRowChanged();
}

QVariant LayerTreeModel::data(const QModelIndex& index, int role) const
{
    if (!m_model || !index.isValid() || index.parent().isValid() || index.column() != 0
        || index.row() < 0 || index.row() >= m_nodes.size()) return {};
    const Node& node = m_nodes[index.row()];
    if (node.group) {
        const LayerGroup* group = m_model->groupById(node.groupId);
        if (!group) return {};
        switch (role) {
        case KindRole: return QStringLiteral("group");
        case LayerRowRole: return -1;
        case LayerObjectRole: return QVariant();
        case GroupIdRole: return QVariant::fromValue<qulonglong>(group->id);
        case NameRole: return group->name;
        case VisibleRole: return group->visible;
        case EffectiveVisibleRole: return m_model->groupEffectivelyVisible(group->id);
        case ReferenceRole: return group->isReference;
        case EffectiveReferenceRole: return m_model->groupEffectivelyReference(group->id);
        case InheritedReferenceRole: return !group->isReference && m_model->groupEffectivelyReference(group->id);
        case DepthRole: return node.depth;
        case ExpandedRole: return isExpanded(group->id);
        case ChildCountRole: return m_model->groupLayerCount(group->id);
        default: return {};
        }
    }
    Layer* layer = m_model->layerAt(node.layerRow);
    if (!layer) return {};
    switch (role) {
    case KindRole: return QStringLiteral("layer");
    case LayerRowRole: return node.layerRow;
    case LayerObjectRole: return QVariant::fromValue<QObject*>(layer);
    case GroupIdRole: return QVariant::fromValue<qulonglong>(layer->groupId());
    case NameRole: return layer->name();
    case VisibleRole: return layer->isVisible();
    case EffectiveVisibleRole: return m_model->isLayerEffectivelyVisible(node.layerRow);
    case ReferenceRole: return layer->isReference();
    case EffectiveReferenceRole: return m_model->isLayerEffectivelyReference(node.layerRow);
    case InheritedReferenceRole: return !layer->isReference() && m_model->isLayerEffectivelyReference(node.layerRow);
    case DepthRole: return node.depth;
    case ExpandedRole: return false;
    case ChildCountRole: return 0;
    default: return {};
    }
}

QHash<int, QByteArray> LayerTreeModel::roleNames() const
{
    return {
        { KindRole, "kind" },
        { LayerRowRole, "layerRow" },
        { LayerObjectRole, "layerObject" },
        { GroupIdRole, "groupId" },
        { NameRole, "name" },
        { VisibleRole, "ownVisible" },
        { EffectiveVisibleRole, "effectiveVisible" },
        { ReferenceRole, "reference" },
        { EffectiveReferenceRole, "effectiveReference" },
        { InheritedReferenceRole, "inheritedReference" },
        { DepthRole, "depth" },
        { ExpandedRole, "expanded" },
        { ChildCountRole, "childCount" }
    };
}

void LayerTreeModel::rebuild()
{
    beginResetModel();
    m_nodes.clear();
    if (m_model) appendChildren(0, 0);
    endResetModel();
    emit activeRowChanged();
}

void LayerTreeModel::appendChildren(quint64 parentId, int depth)
{
    struct Unit {
        bool group = false;
        int anchor = std::numeric_limits<int>::max();
        quint32 order = 0;
        quint64 id = 0;
        int layerRow = -1;
    };
    QList<Unit> units;
    for (const LayerGroup& group : m_model->groups()) {
        if (group.parentId != parentId) continue;
        Unit unit;
        unit.group = true;
        unit.id = group.id;
        unit.order = group.order;
        const int first = m_model->firstLayerRowInGroup(group.id);
        const int last = m_model->lastLayerRowInGroup(group.id);
        if (first >= 0) unit.anchor = first;
        else unit.anchor = EmptyGroupAnchor;
        if (first < 0 || last < first) {
            // An empty folder is shown at the top of its parent, in sibling
            // order, so it remains reachable for the layer it is about to own.
            unit.anchor = EmptyGroupAnchor + static_cast<int>(std::min<quint32>(group.order, 1000000U));
        }
        units.push_back(unit);
    }
    for (int row = 0; row < m_model->rowCount(); ++row) {
        Layer* layer = m_model->layerAt(row);
        if (!layer || layer->groupId() != parentId) continue;
        Unit unit;
        unit.layerRow = row;
        unit.anchor = row;
        units.push_back(unit);
    }
    std::stable_sort(units.begin(), units.end(), [](const Unit& a, const Unit& b) {
        if (a.anchor != b.anchor) return a.anchor < b.anchor;
        if (a.group != b.group) return a.group;
        return a.order < b.order;
    });
    for (const Unit& unit : units) {
        if (!unit.group) {
            m_nodes.push_back(Node{false, unit.layerRow, 0, depth});
            continue;
        }
        m_nodes.push_back(Node{true, -1, unit.id, depth});
        if (isExpanded(unit.id)) appendChildren(unit.id, depth + 1);
    }
}

} // namespace komapaint
