#include "LayerModel.h"

#include "LayerTreeModel.h"

#include <QSet>
#include <QVariantMap>
#include <algorithm>
#include <limits>
#include <utility>

namespace komapaint {

namespace {
bool sameOrganization(const LayerOrganizationSnapshot& a, const LayerOrganizationSnapshot& b)
{
    if (a.activeLayer != b.activeLayer || a.activeGroupId != b.activeGroupId
        || a.nextGroupId != b.nextGroupId || a.selectedRows != b.selectedRows
        || a.layers != b.layers || a.layerGroups != b.layerGroups
        || a.layerReferences != b.layerReferences || a.groups.size() != b.groups.size())
        return false;
    for (int i = 0; i < a.groups.size(); ++i) {
        const LayerGroup& x = a.groups[i];
        const LayerGroup& y = b.groups[i];
        if (x.id != y.id || x.parentId != y.parentId || x.name != y.name
            || x.visible != y.visible || x.isReference != y.isReference || x.order != y.order)
            return false;
    }
    return true;
}
}  // namespace

class LayerModel::OrganizationEdit {
public:
    OrganizationEdit(LayerModel* model, const QString& label)
        : m_model(model), m_label(label)
    {
        m_outer = model->m_organizationEditDepth++ == 0;
        if (m_outer && model->m_organizationRecorder) {
            try {
                m_before = model->organizationSnapshot();
                m_capture = true;
            } catch (...) {
                m_capture = false;
            }
        }
    }
    ~OrganizationEdit()
    {
        const bool outer = m_outer;
        if (--m_model->m_organizationEditDepth != 0 || !outer) return;
        if (!m_capture || !m_model->m_organizationRecorder) return;
        LayerOrganizationSnapshot after;
        try { after = m_model->organizationSnapshot(); }
        catch (...) { return; }
        if (sameOrganization(m_before, after)) return;
        m_model->m_organizationRecorder(m_before, after, m_label);
    }
private:
    LayerModel* m_model = nullptr;
    QString m_label;
    LayerOrganizationSnapshot m_before;
    bool m_outer = false;
    bool m_capture = false;
};

LayerModel::LayerModel(QObject* parent, bool createDefaultLayer) : QAbstractListModel(parent)
{
    if (!createDefaultLayer) return;
    auto* l = new Layer(QStringLiteral("Layer 1"), this);
    l->tiles().setDocumentBudget(m_documentBudget);
    l->materialTiles().setDocumentBudget(m_documentBudget);
    l->setIndex(0);
    m_layers.append(l);
    m_active = 0;
    m_selectedRows = {0};
    connect(l, &Layer::nameChanged,       this, [this,l]{ onLayerChanged(l, {NameRole}); });
    connect(l, &Layer::visibilityChanged, this, [this,l]{ onLayerChanged(l, {VisibleRole}); });
    connect(l, &Layer::lockedChanged,     this, [this,l]{ onLayerChanged(l, {LockedRole}); });
    connect(l, &Layer::opacityChanged,    this, [this,l]{ onLayerChanged(l, {OpacityRole}); });
    connect(l, &Layer::blendModeChanged,  this, [this,l]{ onLayerChanged(l, {BlendModeRole}); });
    connect(l, &Layer::colorLabelChanged, this, [this,l]{ onLayerChanged(l, {ColorLabelRole}); });
    connect(l, &Layer::referenceChanged, this, [this,l]{ onLayerChanged(l, {ReferenceRole, EffectiveReferenceRole}); emit referenceChanged(); });
    connect(l, &Layer::groupIdChanged, this, [this,l]{ onLayerChanged(l, {GroupIdRole, GroupDepthRole, GroupNameRole, EffectiveVisibleRole, EffectiveReferenceRole}); });
    m_tree = new LayerTreeModel(this, this);
}

bool LayerModel::resizeEmptyLayers(const QSize& size)
{
    if (size.width() <= 0 || size.height() <= 0) return false;
    for (const auto* layer : m_layers)
        if (layer->tiles().allocatedTiles() != 0 || !layer->tiles().dirtyRegions().empty()
            || layer->materialTiles().allocatedTiles() != 0 || !layer->materialTiles().dirtyRegions().empty()) return false;
    for (auto* layer : m_layers)
        if (!layer->tiles().resizeEmpty(size.width(), size.height())
            || !layer->materialTiles().resizeEmpty(size.width(), size.height())) return false;
    m_canvasSize = size;
    m_storageBounds = {0, 0, size.width(), size.height()};
    return true;
}

QSize LayerModel::storageSize() const
{
    const TileRect bounds = storageBounds();
    return QSize(static_cast<int>(bounds.width()), static_cast<int>(bounds.height()));
}

TileRect LayerModel::storageBounds() const
{
    TileRect bounds = m_layers.isEmpty() ? m_storageBounds : TileRect{0, 0, 0, 0};
    bool first = m_layers.isEmpty();
    for (const auto* layer : m_layers) {
        const auto& tileGeometry = layer->tiles().geometry();
        const auto& materialGeometry = layer->materialTiles().geometry();
        for (const TileRect candidate : {tileGeometry.bounds(), materialGeometry.bounds()}) {
            if (candidate.empty()) continue;
            if (!first) {
                bounds = candidate;
                first = true;
            } else {
                bounds.left = std::min(bounds.left, candidate.left);
                bounds.top = std::min(bounds.top, candidate.top);
                bounds.right = std::max(bounds.right, candidate.right);
                bounds.bottom = std::max(bounds.bottom, candidate.bottom);
            }
        }
    }
    return bounds;
}

bool LayerModel::expandStorage(const QSize& size)
{
    return expandStorage(TileRect{0, 0, size.width(), size.height()});
}

bool LayerModel::expandStorage(TileRect requested)
{
    if (requested.empty()) return false;
    TileRect wanted = storageBounds();
    if (wanted.empty()) wanted = requested;
    wanted.left = std::min(wanted.left, requested.left);
    wanted.top = std::min(wanted.top, requested.top);
    wanted.right = std::max(wanted.right, requested.right);
    wanted.bottom = std::max(wanted.bottom, requested.bottom);

    bool already = true;
    for (const auto* layer : m_layers) {
        const auto& tiles = layer->tiles().geometry();
        const auto& material = layer->materialTiles().geometry();
        if (tiles.bounds() != wanted || material.bounds() != wanted) { already = false; break; }
    }
    if (already) { m_storageBounds = wanted; return true; }
    for (const auto* layer : m_layers) {
        if (!layer->tiles().geometry().contains(wanted)
            || !layer->materialTiles().geometry().contains(wanted)) {
            // Every layer must be grown together; the stores accept only
            // outward growth, so this is the authoritative check.
            const auto& tiles = layer->tiles().geometry();
            const auto& material = layer->materialTiles().geometry();
            if (wanted.left > tiles.left() || wanted.top > tiles.top()
                || wanted.right < tiles.right() || wanted.bottom < tiles.bottom()
                || wanted.left > material.left() || wanted.top > material.top()
                || wanted.right < material.right() || wanted.bottom < material.bottom())
                return false;
        }
    }
    for (auto* layer : m_layers) {
        if (!layer->tiles().expandStorage(wanted)
            || !layer->materialTiles().expandStorage(wanted)) return false;
    }
    m_storageBounds = wanted;
    emit storageChanged();
    return true;
}

void LayerModel::onLayerChanged(Layer* layer, const QList<int>& roles)
{
    if (m_restoringOrganization) return;
    const int row = m_layers.indexOf(layer);
    if (row < 0) return;
    const QModelIndex idx = index(row, 0);
    emit dataChanged(idx, idx, roles);
}

int LayerModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : m_layers.size(); }

QVariant LayerModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.parent().isValid() || index.row() < 0 || index.row() >= m_layers.size() || index.column() != 0) return {};
    const Layer* l = m_layers[index.row()];
    switch (role) {
        case NameRole:    return l->name();
        case VisibleRole: return l->isVisible();
        case LockedRole:  return l->isLocked();
        case OpacityRole: return l->opacity();
        case IndexRole:   return l->index();
        case BlendModeRole: return l->blendMode();
        case ColorLabelRole: return l->colorLabel();
        case ReferenceRole: return l->isReference();
        case GroupIdRole: return QVariant::fromValue<qulonglong>(l->groupId());
        case EffectiveVisibleRole: return isLayerEffectivelyVisible(index.row());
        case EffectiveReferenceRole: return isLayerEffectivelyReference(index.row());
        case GroupDepthRole: return groupDepth(l->groupId());
        case GroupNameRole: {
            const LayerGroup* group = groupById(l->groupId());
            return group ? group->name : QString();
        }
    }
    return {};
}

QHash<int, QByteArray> LayerModel::roleNames() const
{
    return {
        { NameRole,    "name"    },
        { VisibleRole, "visible" },
        { LockedRole,  "locked"  },
        { OpacityRole, "opacity" },
        { IndexRole,   "index"   },
        { BlendModeRole, "blendMode" },
        { ColorLabelRole, "colorLabel" },
        { ReferenceRole, "reference" },
        { GroupIdRole, "groupId" },
        { EffectiveVisibleRole, "effectiveVisible" },
        { EffectiveReferenceRole, "effectiveReference" },
        { GroupDepthRole, "groupDepth" },
        { GroupNameRole, "groupName" },
    };
}

Layer* LayerModel::layerAt(int row) const
{
    if (row < 0 || row >= m_layers.size()) return nullptr;
    return m_layers[row];
}

void LayerModel::setActiveLayerIndex(int row)
{
    if (row < 0 || row >= m_layers.size() || row == m_active) return;
    m_active = row;
    m_selectedRows = {row};
    if (Layer* layer = layerAt(row); layer && layer->groupId() != m_activeGroupId) {
        m_activeGroupId = layer->groupId();
        emit activeGroupIdChanged();
    }
    emit activeLayerIndexChanged(m_active);
    emit layerSelectionChanged();
}

QVariantList LayerModel::selectedLayerRows() const
{
    QVariantList rows;
    rows.reserve(m_selectedRows.size());
    for (int row : m_selectedRows) rows.append(row);
    return rows;
}

void LayerModel::setSelectedLayerRows(const QVariantList& rows)
{
    QList<int> next;
    for (const auto& value : rows) {
        bool ok = false;
        const int row = value.toInt(&ok);
        if (ok && row >= 0 && row < m_layers.size() && !next.contains(row)) next.append(row);
    }
    std::sort(next.begin(), next.end());
    if (next == m_selectedRows) return;
    m_selectedRows = std::move(next);
    emit layerSelectionChanged();
}

void LayerModel::selectLayerRow(int row, bool additive)
{
    if (row < 0 || row >= m_layers.size()) return;
    if (!additive) {
        if (m_active != row) {
            m_active = row;
            if (Layer* layer = layerAt(row); layer && layer->groupId() != m_activeGroupId) {
                m_activeGroupId = layer->groupId();
                emit activeGroupIdChanged();
            }
            emit activeLayerIndexChanged(m_active);
        }
        setSelectedLayerRows({row});
        return;
    }
    if (m_selectedRows.contains(row)) m_selectedRows.removeAll(row);
    else m_selectedRows.append(row);
    std::sort(m_selectedRows.begin(), m_selectedRows.end());
    emit layerSelectionChanged();
}

bool LayerModel::isLayerRowSelected(int row) const
{
    return m_selectedRows.contains(row);
}

void LayerModel::addLayer()
{
    const quint64 groupId = groupById(m_activeGroupId) ? m_activeGroupId : 0;
    const int row = insertionRowForGroup(groupId);
    beginInsertRows({}, row, row);
    auto* l = new Layer(QString("Layer %1").arg(m_layers.size() + 1), this);
    l->tiles().setDocumentBudget(m_documentBudget);
    l->materialTiles().setDocumentBudget(m_documentBudget);
    const TileRect storage = storageBounds();
    l->tiles().resizeEmpty(storage);
    l->materialTiles().resizeEmpty(storage);
    l->setGroupId(groupId);
    l->setIndex(row);
    connect(l, &Layer::nameChanged,       this, [this,l]{ onLayerChanged(l, {NameRole}); });
    connect(l, &Layer::visibilityChanged, this, [this,l]{ onLayerChanged(l, {VisibleRole}); });
    connect(l, &Layer::lockedChanged,     this, [this,l]{ onLayerChanged(l, {LockedRole}); });
    connect(l, &Layer::opacityChanged,    this, [this,l]{ onLayerChanged(l, {OpacityRole}); });
    connect(l, &Layer::blendModeChanged,  this, [this,l]{ onLayerChanged(l, {BlendModeRole}); });
    connect(l, &Layer::colorLabelChanged, this, [this,l]{ onLayerChanged(l, {ColorLabelRole}); });
    connect(l, &Layer::referenceChanged, this, [this,l]{ onLayerChanged(l, {ReferenceRole, EffectiveReferenceRole}); emit referenceChanged(); });
    connect(l, &Layer::groupIdChanged, this, [this,l]{ onLayerChanged(l, {GroupIdRole, GroupDepthRole, GroupNameRole, EffectiveVisibleRole, EffectiveReferenceRole}); });
    m_layers.insert(row, l);
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    if (m_active >= row) ++m_active;
    endInsertRows();
    bumpOrganizationRevision();
    if (m_active < 0) {
        m_active = row;
        m_selectedRows = {row};
        emit activeLayerIndexChanged(m_active);
        emit layerSelectionChanged();
    }
    if (m_layerInsertionRecorder) m_layerInsertionRecorder(l, row, tr("Add layer"));
}

int LayerModel::rowOf(const Layer* layer) const
{
    return layer ? m_layers.indexOf(const_cast<Layer*>(layer)) : -1;
}

bool LayerModel::insertLayer(int row, Layer* layer)
{
    if (!layer || row < 0 || row > m_layers.size() || m_layers.contains(layer)) return false;
    // A detached layer can outlive the folder it belonged to while history
    // owns it. Re-adopt it at the root rather than creating an invalid
    // organisation that the save side would reject.
    if (layer->groupId() != 0 && !groupById(layer->groupId())) layer->setGroupId(0);
    beginInsertRows({}, row, row);
    layer->setParent(this);
    layer->tiles().setDocumentBudget(m_documentBudget);
    layer->materialTiles().setDocumentBudget(m_documentBudget);
    m_layers.insert(row, layer);
    const auto expandBounds = [this](TileRect candidate) {
        if (candidate.empty()) return;
        m_storageBounds.left = std::min(m_storageBounds.left, candidate.left);
        m_storageBounds.top = std::min(m_storageBounds.top, candidate.top);
        m_storageBounds.right = std::max(m_storageBounds.right, candidate.right);
        m_storageBounds.bottom = std::max(m_storageBounds.bottom, candidate.bottom);
    };
    expandBounds(layer->tiles().geometry().bounds());
    expandBounds(layer->materialTiles().geometry().bounds());
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    // A layer may be re-adopted after an undo detached it. Drop any stale
    // model-side connections before installing the current set.
    disconnect(layer, nullptr, this, nullptr);
    connect(layer, &Layer::nameChanged,       this, [this,layer]{ onLayerChanged(layer, {NameRole}); });
    connect(layer, &Layer::visibilityChanged, this, [this,layer]{ onLayerChanged(layer, {VisibleRole}); });
    connect(layer, &Layer::lockedChanged,     this, [this,layer]{ onLayerChanged(layer, {LockedRole}); });
    connect(layer, &Layer::opacityChanged,    this, [this,layer]{ onLayerChanged(layer, {OpacityRole}); });
    connect(layer, &Layer::blendModeChanged,  this, [this,layer]{ onLayerChanged(layer, {BlendModeRole}); });
    connect(layer, &Layer::colorLabelChanged, this, [this,layer]{ onLayerChanged(layer, {ColorLabelRole}); });
    connect(layer, &Layer::referenceChanged, this, [this,layer]{ onLayerChanged(layer, {ReferenceRole, EffectiveReferenceRole}); emit referenceChanged(); });
    connect(layer, &Layer::groupIdChanged, this, [this,layer]{ onLayerChanged(layer, {GroupIdRole, GroupDepthRole, GroupNameRole, EffectiveVisibleRole, EffectiveReferenceRole}); });
    endInsertRows();
    bumpOrganizationRevision();
    // The imported/redone layer is the one the artist just acted on. Selecting
    // it makes the result visible and puts it under the brush immediately.
    m_active = row;
    m_selectedRows = {row};
    if (m_activeGroupId != layer->groupId()) {
        m_activeGroupId = layer->groupId();
        emit activeGroupIdChanged();
    }
    emit layerSelectionChanged();
    emit activeLayerIndexChanged(m_active);
    return true;
}

Layer* LayerModel::takeLayer(int row)
{
    if (row < 0 || row >= m_layers.size() || m_layers.size() <= 1) return nullptr;
    // A synchronous artwork callback runs inside the store or a brush dab.
    // Removing a layer there can invalidate an active operation's owner.
    for (const auto* layer : m_layers)
        if (layer->tiles().notifyingChange() || layer->materialTiles().notifyingChange()) return nullptr;
    const int previousActive = m_active;
    beginRemoveRows({}, row, row);
    Layer* layer = m_layers.takeAt(row);
    disconnect(layer, nullptr, this, nullptr);
    layer->setParent(nullptr);
    if (row < m_active) --m_active;
    else if (m_active >= m_layers.size()) m_active = m_layers.size() - 1;
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    endRemoveRows();
    bumpOrganizationRevision();
    // Removing the active row may leave the numeric index unchanged while
    // replacing the selected object. Consumers need to re-read layerAt().
    m_selectedRows = m_active >= 0 ? QList<int>{m_active} : QList<int>{};
    const quint64 nextGroup = m_active >= 0 && m_active < m_layers.size()
        ? m_layers[m_active]->groupId() : 0;
    if (nextGroup != m_activeGroupId) {
        m_activeGroupId = nextGroup;
        emit activeGroupIdChanged();
    }
    emit layerSelectionChanged();
    if (m_active != previousActive || row == previousActive) emit activeLayerIndexChanged(m_active);
    return layer;
}

void LayerModel::removeLayer(int row)
{
    if (row < 0 || row >= m_layers.size() || m_layers.size() <= 1) return;
    if (!canRemoveLayer(row)) {
        emit operationRejected(tr("\"%1\" is a reference layer. Turn off its reference status before deleting it.")
                               .arg(layerAt(row) ? layerAt(row)->name() : tr("This layer")));
        return;
    }
    m_removingLayerForHistory = bool(m_layerRemovalRecorder);
    Layer* detached = takeLayer(row);
    m_removingLayerForHistory = false;
    if (!detached) return;
    if (m_layerRemovalRecorder && m_layerRemovalRecorder(detached, row, tr("Delete layer"))) return;
    delete detached;
}

bool LayerModel::canRemoveLayer(int row) const
{
    return row >= 0 && row < m_layers.size() && m_layers.size() > 1
        && !isLayerEffectivelyReference(row);
}

bool LayerModel::canMoveLayerUp(int row) const
{
    if (row <= 0 || row >= m_layers.size()) return false;
    return layerAt(row)->groupId() == layerAt(row - 1)->groupId();
}

bool LayerModel::canMoveLayerDown(int row) const
{
    if (row < 0 || row + 1 >= m_layers.size()) return false;
    return layerAt(row)->groupId() == layerAt(row + 1)->groupId();
}

void LayerModel::moveLayer(int from, int to)
{
    if (from == to) return;
    OrganizationEdit edit(this, tr("Move layer"));
    if (from < 0 || from >= m_layers.size()) return;
    if (to   < 0 || to   >= m_layers.size()) return;
    if (layerAt(from)->groupId() != layerAt(to)->groupId()) {
        emit operationRejected(tr("Move the layer into the folder before reordering it there."));
        return;
    }
    moveLayerRow(from, to);
}

void LayerModel::moveLayerRow(int from, int to)
{
    if (from == to || from < 0 || from >= m_layers.size() || to < 0 || to >= m_layers.size()) return;
    const int previousActive = m_active;
    Layer* activeLayer = layerAt(m_active);
    const int destination = to + (to > from ? 1 : 0);
    if (!beginMoveRows({}, from, from, {}, destination)) return;
    m_layers.move(from, to);
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    m_active = activeLayer ? m_layers.indexOf(activeLayer) : -1;
    endMoveRows();
    bumpOrganizationRevision();
    m_selectedRows = m_active >= 0 ? QList<int>{m_active} : QList<int>{};
    emit layerSelectionChanged();
    if (m_active != previousActive || from == previousActive) emit activeLayerIndexChanged(m_active);
}

bool LayerModel::moveLayerBlock(int start, int count, int target)
{
    if (count <= 0 || start < 0 || start + count > m_layers.size()) return false;
    target = std::clamp(target, 0, static_cast<int>(m_layers.size()) - count);
    if (target == start) return true;
    Layer* activeLayer = layerAt(m_active);
    const int previousActive = m_active;
    // beginMoveRows wants the insertion point in the pre-move model. Moving a
    // block down therefore names the row just after the block's destination.
    const int destination = target > start ? target + count : target;
    if (!beginMoveRows({}, start, start + count - 1, {}, destination)) return false;
    if (target < start) {
        std::rotate(m_layers.begin() + target, m_layers.begin() + start,
                    m_layers.begin() + start + count);
    } else {
        std::rotate(m_layers.begin() + start, m_layers.begin() + start + count,
                    m_layers.begin() + target + count);
    }
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    m_active = activeLayer ? m_layers.indexOf(activeLayer) : -1;
    endMoveRows();
    bumpOrganizationRevision();
    m_selectedRows = m_active >= 0 ? QList<int>{m_active} : QList<int>{};
    emit layerSelectionChanged();
    if (m_active != previousActive || start == previousActive) emit activeLayerIndexChanged(m_active);
    return true;
}

QObject* LayerModel::layerTreeObject() const
{
    return m_tree;
}

const LayerGroup* LayerModel::groupById(quint64 groupId) const
{
    if (groupId == 0) return nullptr;
    for (const LayerGroup& group : m_groups)
        if (group.id == groupId) return &group;
    return nullptr;
}

bool LayerModel::isDescendantGroup(quint64 groupId, quint64 possibleAncestor) const
{
    if (possibleAncestor == 0) return true;
    int guard = 0;
    while (groupId != 0 && guard++ <= m_groups.size()) {
        if (groupId == possibleAncestor) return true;
        const LayerGroup* group = groupById(groupId);
        if (!group) break;
        groupId = group->parentId;
    }
    return false;
}

bool LayerModel::groupEffectivelyVisible(quint64 groupId) const
{
    int guard = 0;
    while (groupId != 0 && guard++ <= m_groups.size()) {
        const LayerGroup* group = groupById(groupId);
        if (!group) return true;
        if (!group->visible) return false;
        groupId = group->parentId;
    }
    return true;
}

bool LayerModel::groupEffectivelyReference(quint64 groupId) const
{
    int guard = 0;
    while (groupId != 0 && guard++ <= m_groups.size()) {
        const LayerGroup* group = groupById(groupId);
        if (!group) return false;
        if (group->isReference) return true;
        groupId = group->parentId;
    }
    return false;
}

int LayerModel::groupDepth(quint64 groupId) const
{
    int depth = 0;
    int guard = 0;
    while (groupId != 0 && guard++ <= m_groups.size()) {
        const LayerGroup* group = groupById(groupId);
        if (!group) break;
        ++depth;
        groupId = group->parentId;
    }
    return depth;
}

bool LayerModel::isLayerEffectivelyVisible(int row) const
{
    Layer* layer = layerAt(row);
    if (!layer || !layer->isVisible()) return false;
    return groupEffectivelyVisible(layer->groupId());
}

bool LayerModel::isLayerEffectivelyReference(int row) const
{
    Layer* layer = layerAt(row);
    return layer && (layer->isReference() || groupEffectivelyReference(layer->groupId()));
}

bool LayerModel::isLayerEditable(int row) const
{
    Layer* layer = layerAt(row);
    return layer && !layer->isLocked() && isLayerEffectivelyVisible(row)
        && !isLayerEffectivelyReference(row);
}

int LayerModel::firstLayerRowInGroup(quint64 groupId) const
{
    for (int row = 0; row < m_layers.size(); ++row)
        if (isDescendantGroup(m_layers[row]->groupId(), groupId)) return row;
    return -1;
}

int LayerModel::lastLayerRowInGroup(quint64 groupId) const
{
    for (int row = m_layers.size() - 1; row >= 0; --row)
        if (isDescendantGroup(m_layers[row]->groupId(), groupId)) return row;
    return -1;
}

int LayerModel::groupLayerCount(quint64 groupId) const
{
    int count = 0;
    for (const Layer* layer : m_layers)
        if (isDescendantGroup(layer->groupId(), groupId)) ++count;
    return count;
}

int LayerModel::insertionRowForGroup(quint64 groupId) const
{
    quint64 current = groupId;
    int guard = 0;
    while (current != 0 && guard++ <= m_groups.size()) {
        const int last = lastLayerRowInGroup(current);
        if (last >= 0) return last + 1;
        const LayerGroup* group = groupById(current);
        if (!group) break;
        current = group->parentId;
    }
    return m_layers.size();
}

int LayerModel::groupBlockStart(quint64 groupId) const
{
    return firstLayerRowInGroup(groupId);
}

int LayerModel::groupBlockEnd(quint64 groupId) const
{
    return lastLayerRowInGroup(groupId);
}

quint64 LayerModel::nextGroupId()
{
    while (m_nextGroupId == 0 || groupById(m_nextGroupId)) ++m_nextGroupId;
    return m_nextGroupId++;
}

void LayerModel::bumpOrganizationRevision()
{
    ++m_organizationRevision;
    emit organizationChanged();
}

void LayerModel::notifyOrganizationChanged(bool structural)
{
    if (m_activeGroupId != 0 && !groupById(m_activeGroupId)) {
        m_activeGroupId = 0;
        emit activeGroupIdChanged();
    }
    if (!m_layers.isEmpty())
        emit dataChanged(index(0, 0), index(m_layers.size() - 1, 0),
                         { ReferenceRole, GroupIdRole, EffectiveVisibleRole,
                           EffectiveReferenceRole, GroupDepthRole, GroupNameRole });
    bumpOrganizationRevision();
    if (structural) emit groupsChanged();
    emit referenceChanged();
}

QVariantList LayerModel::groupEntries() const
{
    QVariantList entries;
    entries.reserve(m_groups.size());
    for (const LayerGroup& group : m_groups) {
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), QVariant::fromValue<qulonglong>(group.id));
        entry.insert(QStringLiteral("parentId"), QVariant::fromValue<qulonglong>(group.parentId));
        entry.insert(QStringLiteral("name"), group.name);
        entry.insert(QStringLiteral("depth"), groupDepth(group.id));
        entry.insert(QStringLiteral("visible"), group.visible);
        entry.insert(QStringLiteral("reference"), group.isReference);
        entry.insert(QStringLiteral("effectiveVisible"), groupEffectivelyVisible(group.id));
        entry.insert(QStringLiteral("effectiveReference"), groupEffectivelyReference(group.id));
        entry.insert(QStringLiteral("layerCount"), groupLayerCount(group.id));
        entries.push_back(entry);
    }
    std::stable_sort(entries.begin(), entries.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QStringLiteral("depth")).toInt() < b.toMap().value(QStringLiteral("depth")).toInt();
    });
    return entries;
}

LayerOrganizationSnapshot LayerModel::organizationSnapshot() const
{
    LayerOrganizationSnapshot snapshot;
    snapshot.groups = m_groups;
    snapshot.layers.reserve(m_layers.size());
    snapshot.layerGroups.reserve(m_layers.size());
    snapshot.layerReferences.reserve(m_layers.size());
    for (const Layer* layer : m_layers) {
        snapshot.layers.push_back(const_cast<Layer*>(layer));
        snapshot.layerGroups.push_back(layer->groupId());
        snapshot.layerReferences.push_back(layer->isReference());
    }
    snapshot.selectedRows = m_selectedRows;
    snapshot.activeLayer = m_active;
    snapshot.activeGroupId = m_activeGroupId;
    snapshot.nextGroupId = m_nextGroupId;
    return snapshot;
}

void LayerModel::setOrganizationRecorder(
    std::function<void(const LayerOrganizationSnapshot&, const LayerOrganizationSnapshot&, const QString&)> recorder)
{
    m_organizationRecorder = std::move(recorder);
}

void LayerModel::setLayerInsertionRecorder(std::function<void(Layer*, int, const QString&)> recorder)
{
    m_layerInsertionRecorder = std::move(recorder);
}

void LayerModel::setLayerRemovalRecorder(std::function<bool(Layer*, int, const QString&)> recorder)
{
    m_layerRemovalRecorder = std::move(recorder);
}

bool LayerModel::restoreOrganization(const LayerOrganizationSnapshot& snapshot, QString* error)
{
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (m_restoringOrganization) return fail(tr("Layer organisation is already being restored."));
    if (snapshot.layers.size() != m_layers.size())
        return fail(tr("The layer list changed since this organisation edit was recorded."));
    QSet<Layer*> current;
    for (Layer* layer : m_layers) current.insert(layer);
    QSet<Layer*> target;
    for (Layer* layer : snapshot.layers) {
        if (!layer || !current.contains(layer) || target.contains(layer))
            return fail(tr("The layer list changed since this organisation edit was recorded."));
        target.insert(layer);
    }
    if (snapshot.layerGroups.size() != snapshot.layers.size()
        || snapshot.layerReferences.size() != snapshot.layers.size())
        return fail(tr("The recorded layer organisation is incomplete."));
    QSet<quint64> groupIds;
    for (const LayerGroup& group : snapshot.groups) {
        if (group.id == 0 || groupIds.contains(group.id))
            return fail(tr("The recorded layer organisation has an invalid folder identifier."));
        groupIds.insert(group.id);
    }
    for (const LayerGroup& group : snapshot.groups) {
        if (group.parentId != 0 && !groupIds.contains(group.parentId))
            return fail(tr("The recorded layer organisation refers to a missing folder."));
        quint64 parent = group.parentId;
        int guard = 0;
        while (parent != 0 && guard++ <= snapshot.groups.size()) {
            if (parent == group.id)
                return fail(tr("The recorded layer organisation contains a folder cycle."));
            const auto it = std::find_if(snapshot.groups.begin(), snapshot.groups.end(),
                                         [parent](const LayerGroup& candidate) { return candidate.id == parent; });
            if (it == snapshot.groups.end())
                return fail(tr("The recorded layer organisation refers to a missing folder."));
            parent = it->parentId;
        }
        if (guard > snapshot.groups.size())
            return fail(tr("The recorded layer organisation contains a folder cycle."));
    }
    for (quint64 groupId : snapshot.layerGroups)
        if (groupId != 0 && !groupIds.contains(groupId))
            return fail(tr("A recorded layer refers to a missing folder."));

    const int previousActive = m_active;
    // Copy before the reset so an allocation failure leaves the model and its
    // signals untouched. The move assignments below cannot allocate.
    QVector<LayerGroup> nextGroups(snapshot.groups);
    QVector<Layer*> nextLayers(snapshot.layers);
    QVector<int> nextSelected;
    nextSelected.reserve(snapshot.selectedRows.size());
    for (int row : snapshot.selectedRows)
        if (row >= 0 && row < nextLayers.size() && !nextSelected.contains(row)) nextSelected.append(row);
    if (nextSelected.isEmpty() && snapshot.activeLayer >= 0 && snapshot.activeLayer < nextLayers.size())
        nextSelected.append(snapshot.activeLayer);
    m_restoringOrganization = true;
    beginResetModel();
    m_groups = std::move(nextGroups);
    m_layers = std::move(nextLayers);
    quint64 highestGroupId = 0;
    for (const LayerGroup& group : m_groups) highestGroupId = std::max(highestGroupId, group.id);
    m_nextGroupId = std::max<quint64>(snapshot.nextGroupId, highestGroupId + 1);
    if (m_nextGroupId == 0) m_nextGroupId = 1;
    for (int row = 0; row < m_layers.size(); ++row) {
        Layer* layer = m_layers[row];
        layer->setGroupId(snapshot.layerGroups[row]);
        layer->setReference(snapshot.layerReferences[row]);
        layer->setIndex(row);
    }
    m_active = snapshot.activeLayer >= 0 && snapshot.activeLayer < m_layers.size()
        ? snapshot.activeLayer : (m_layers.isEmpty() ? -1 : 0);
    m_selectedRows = std::move(nextSelected);
    const quint64 nextActiveGroup = groupIds.contains(snapshot.activeGroupId) ? snapshot.activeGroupId : 0;
    const bool activeGroupChanged = nextActiveGroup != m_activeGroupId;
    m_activeGroupId = nextActiveGroup;
    endResetModel();
    m_restoringOrganization = false;

    notifyOrganizationChanged(true);
    if (activeGroupChanged) emit activeGroupIdChanged();
    if (m_active != previousActive) emit activeLayerIndexChanged(m_active);
    emit layerSelectionChanged();
    return true;
}

void LayerModel::setActiveGroupId(quint64 groupId)
{
    if (groupId != 0 && !groupById(groupId)) return;
    if (m_activeGroupId == groupId) return;
    m_activeGroupId = groupId;
    emit activeGroupIdChanged();
}

quint64 LayerModel::addGroup(const QString& name, quint64 parentId)
{
    if (parentId != 0 && !groupById(parentId)) parentId = 0;
    OrganizationEdit edit(this, tr("New folder"));
    LayerGroup group;
    group.id = nextGroupId();
    group.parentId = parentId;
    group.name = name.trimmed().isEmpty() ? tr("Folder") : name.trimmed();
    quint32 order = 0;
    for (const LayerGroup& existing : m_groups)
        if (existing.parentId == parentId) order = std::max(order, existing.order + 1);
    group.order = order;
    m_groups.push_back(group);
    m_activeGroupId = group.id;
    emit activeGroupIdChanged();
    notifyOrganizationChanged(true);
    return group.id;
}

bool LayerModel::canRemoveGroup(quint64 groupId) const
{
    if (!groupById(groupId)) return false;
    // Removing a reference folder would silently turn its children into
    // editable artwork. Reference status is cleared only by the explicit
    // folder/layer switch.
    return !groupEffectivelyReference(groupId);
}

void LayerModel::removeGroup(quint64 groupId)
{
    const LayerGroup* found = groupById(groupId);
    if (!found) return;
    if (!canRemoveGroup(groupId)) {
        emit operationRejected(tr("\"%1\" is a reference folder. Turn off its reference status before deleting it.")
                               .arg(found->name));
        return;
    }
    OrganizationEdit edit(this, tr("Delete folder"));
    const quint64 parentId = found->parentId;
    for (Layer* layer : m_layers)
        if (layer->groupId() == groupId) layer->setGroupId(parentId);
    for (LayerGroup& group : m_groups)
        if (group.parentId == groupId) group.parentId = parentId;
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups[i].id == groupId) {
            m_groups.removeAt(i);
            break;
        }
    }
    if (m_activeGroupId == groupId) {
        m_activeGroupId = parentId;
        emit activeGroupIdChanged();
    }
    notifyOrganizationChanged(true);
}

void LayerModel::renameGroup(quint64 groupId, const QString& name)
{
    for (LayerGroup& group : m_groups) {
        if (group.id != groupId) continue;
        const QString trimmed = name.trimmed();
        if (trimmed.isEmpty() || group.name == trimmed) return;
        OrganizationEdit edit(this, tr("Rename folder"));
        group.name = trimmed;
        notifyOrganizationChanged();
        return;
    }
}

void LayerModel::setGroupVisible(quint64 groupId, bool visible)
{
    for (LayerGroup& group : m_groups) {
        if (group.id != groupId || group.visible == visible) continue;
        OrganizationEdit edit(this, tr("Folder visibility"));
        group.visible = visible;
        notifyOrganizationChanged();
        return;
    }
}

void LayerModel::setGroupReference(quint64 groupId, bool reference)
{
    for (LayerGroup& group : m_groups) {
        if (group.id != groupId || group.isReference == reference) continue;
        OrganizationEdit edit(this, tr("Reference folder"));
        group.isReference = reference;
        notifyOrganizationChanged();
        return;
    }
}

void LayerModel::setLayerReference(int row, bool reference)
{
    Layer* layer = layerAt(row);
    if (!layer) return;
    if (reference && groupEffectivelyReference(layer->groupId())) return; // already inherited
    if (layer->isReference() == reference) return;
    OrganizationEdit edit(this, tr("Reference layer"));
    layer->setReference(reference);
    notifyOrganizationChanged();
}

bool LayerModel::canMoveGroup(quint64 groupId, quint64 parentId) const
{
    const LayerGroup* group = groupById(groupId);
    if (!group || group->parentId == parentId) return false;
    if (parentId == 0) return true;
    if (!groupById(parentId)) return false;
    return parentId != groupId && !isDescendantGroup(parentId, groupId);
}

void LayerModel::setGroupParent(quint64 groupId, quint64 parentId)
{
    LayerGroup* group = const_cast<LayerGroup*>(groupById(groupId));
    if (!group) return;
    if (parentId != 0 && !groupById(parentId)) return;
    if (parentId == group->parentId) return;
    if (parentId != 0 && (parentId == groupId || isDescendantGroup(parentId, groupId))) {
        emit operationRejected(tr("A folder cannot be placed inside itself."));
        return;
    }
    OrganizationEdit edit(this, tr("Move folder"));
    const int start = groupBlockStart(groupId);
    const int end = groupBlockEnd(groupId);
    const int count = end >= start ? end - start + 1 : 0;
    if (count > 0) {
        // Place the block after the new parent's last descendant. Using the
        // parent's insertion row (rather than its first row) keeps an empty
        // nested parent anchored inside its own ancestor's block instead of
        // appending the moved folder at the end of the document.
        const int insertAfter = insertionRowForGroup(parentId);
        int target = insertAfter - (start < insertAfter ? count : 0);
        target = std::clamp(target, 0, static_cast<int>(m_layers.size()) - count);
        if (target != start) {
            // Preserve reference status when leaving a reference ancestor.
            if (!group->isReference && groupEffectivelyReference(groupId)
                && !groupEffectivelyReference(parentId)) {
                group->isReference = true;
            }
            group->parentId = parentId;
            moveLayerBlock(start, count, target);
            notifyOrganizationChanged(true);
            return;
        }
    }
    if (!group->isReference && groupEffectivelyReference(groupId)
        && !groupEffectivelyReference(parentId)) {
        group->isReference = true;
    }
    group->parentId = parentId;
    notifyOrganizationChanged(true);
}

void LayerModel::setLayerGroup(int row, quint64 groupId)
{
    Layer* layer = layerAt(row);
    if (!layer || (groupId != 0 && !groupById(groupId))) return;
    if (layer->groupId() == groupId) return;
    OrganizationEdit edit(this, tr("Move layer to folder"));
    const bool wasReference = isLayerEffectivelyReference(row);
    const bool willBeReference = layer->isReference() || groupEffectivelyReference(groupId);
    if (wasReference && !willBeReference) {
        // Moving out of a reference folder is not an implicit unreference.
        layer->setReference(true);
    }
    // Insert after the target group's last descendant, not at the end of the
    // whole stack. An empty nested folder inherits its parent's insertion row;
    // appending to the document end would interleave unrelated layers and
    // break the parent's contiguous block.
    const int insertAfter = insertionRowForGroup(groupId);
    int target = insertAfter - (row < insertAfter ? 1 : 0);
    target = std::clamp(target, 0, static_cast<int>(m_layers.size()) - 1);
    layer->setGroupId(groupId);
    if (m_active == row && m_activeGroupId != groupId) {
        m_activeGroupId = groupId;
        emit activeGroupIdChanged();
    }
    if (target != row) moveLayerRow(row, target);
    else notifyOrganizationChanged(true);
}

bool LayerModel::organizationValid(QString* error) const
{
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    QSet<quint64> ids;
    for (const LayerGroup& group : m_groups) {
        if (group.id == 0 || ids.contains(group.id))
            return fail(tr("A layer folder has an invalid or duplicate identifier."));
        ids.insert(group.id);
        if (group.parentId != 0 && !groupById(group.parentId))
            return fail(tr("A layer folder refers to a missing parent folder."));
        if (group.name.isEmpty())
            return fail(tr("A layer folder has an empty name."));
    }
    for (const LayerGroup& group : m_groups) {
        quint64 parent = group.parentId;
        int guard = 0;
        while (parent != 0 && guard++ <= m_groups.size()) {
            if (parent == group.id)
                return fail(tr("Layer folders contain a cycle."));
            const LayerGroup* p = groupById(parent);
            if (!p) return fail(tr("A layer folder refers to a missing parent folder."));
            parent = p->parentId;
        }
        if (guard > m_groups.size()) return fail(tr("Layer folders contain a cycle."));
    }
    for (const Layer* layer : m_layers) {
        if (layer->groupId() != 0 && !groupById(layer->groupId()))
            return fail(tr("A layer refers to a missing folder."));
    }
    for (const LayerGroup& group : m_groups) {
        const int first = firstLayerRowInGroup(group.id);
        if (first < 0) continue;
        const int last = lastLayerRowInGroup(group.id);
        if (last - first + 1 != groupLayerCount(group.id))
            return fail(tr("A layer folder's layers are not contiguous in the layer stack."));
    }
    return true;
}

bool LayerModel::setOrganization(const QVector<LayerGroup>& groups,
                                 const QVector<quint64>& layerGroupIds,
                                 QString* error)
{
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (layerGroupIds.size() != m_layers.size())
        return fail(tr("The folder table does not match the layer count."));
    QSet<quint64> ids;
    quint64 highest = 0;
    for (const LayerGroup& group : groups) {
        if (group.id == 0 || ids.contains(group.id))
            return fail(tr("The file contains an invalid or duplicate layer folder identifier."));
        if (group.name.isEmpty() || group.name.size() > 1024)
            return fail(tr("The file contains an invalid layer folder name."));
        ids.insert(group.id);
        highest = std::max(highest, group.id);
    }
    for (const LayerGroup& group : groups) {
        if (group.parentId != 0 && !ids.contains(group.parentId))
            return fail(tr("The file contains a layer folder with a missing parent."));
        quint64 parent = group.parentId;
        int guard = 0;
        while (parent != 0) {
            if (parent == group.id || guard++ > groups.size())
                return fail(tr("The file contains a cycle in its layer folders."));
            for (const LayerGroup& candidate : groups) {
                if (candidate.id == parent) { parent = candidate.parentId; break; }
            }
        }
    }
    for (quint64 groupId : layerGroupIds) {
        if (groupId != 0 && !ids.contains(groupId))
            return fail(tr("The file assigns a layer to a missing folder."));
    }
    // Store the candidate and validate the contiguity invariant on a scratch
    // model before touching the live document.
    LayerModel scratch(nullptr, false);
    scratch.m_groups = groups;
    for (int i = 0; i < m_layers.size(); ++i) {
        auto* layer = new Layer(m_layers[i]->name());
        layer->setGroupId(layerGroupIds[i]);
        scratch.insertLayer(i, layer);
    }
    QString scratchError;
    if (!scratch.organizationValid(&scratchError))
        return fail(scratchError);
    m_groups = groups;
    for (int i = 0; i < m_layers.size(); ++i)
        m_layers[i]->setGroupId(layerGroupIds[i]);
    m_nextGroupId = highest + 1;
    if (m_nextGroupId == 0) m_nextGroupId = 1;
    notifyOrganizationChanged(true);
    return true;
}


}  // namespace komapaint
