#include "LayerModel.h"

#include <algorithm>

namespace komapaint {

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
    const int row = m_layers.size();
    beginInsertRows({}, row, row);
    auto* l = new Layer(QString("Layer %1").arg(row + 1), this);
    l->tiles().setDocumentBudget(m_documentBudget);
    l->materialTiles().setDocumentBudget(m_documentBudget);
    const TileRect storage = storageBounds();
    l->tiles().resizeEmpty(storage);
    l->materialTiles().resizeEmpty(storage);
    l->setIndex(row);
    connect(l, &Layer::nameChanged,       this, [this,l]{ onLayerChanged(l, {NameRole}); });
    connect(l, &Layer::visibilityChanged, this, [this,l]{ onLayerChanged(l, {VisibleRole}); });
    connect(l, &Layer::lockedChanged,     this, [this,l]{ onLayerChanged(l, {LockedRole}); });
    connect(l, &Layer::opacityChanged,    this, [this,l]{ onLayerChanged(l, {OpacityRole}); });
    connect(l, &Layer::blendModeChanged,  this, [this,l]{ onLayerChanged(l, {BlendModeRole}); });
    connect(l, &Layer::colorLabelChanged, this, [this,l]{ onLayerChanged(l, {ColorLabelRole}); });
    m_layers.append(l);
    endInsertRows();
    if (m_active < 0) {
        m_active = row;
        m_selectedRows = {row};
        emit activeLayerIndexChanged(m_active);
        emit layerSelectionChanged();
    }
}

int LayerModel::rowOf(const Layer* layer) const
{
    return layer ? m_layers.indexOf(const_cast<Layer*>(layer)) : -1;
}

bool LayerModel::insertLayer(int row, Layer* layer)
{
    if (!layer || row < 0 || row > m_layers.size() || m_layers.contains(layer)) return false;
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
    endInsertRows();
    // The imported/redone layer is the one the artist just acted on. Selecting
    // it makes the result visible and puts it under the brush immediately.
    m_active = row;
    m_selectedRows = {row};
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
    // Removing the active row may leave the numeric index unchanged while
    // replacing the selected object. Consumers need to re-read layerAt().
    m_selectedRows = m_active >= 0 ? QList<int>{m_active} : QList<int>{};
    emit layerSelectionChanged();
    if (m_active != previousActive || row == previousActive) emit activeLayerIndexChanged(m_active);
    return layer;
}

void LayerModel::removeLayer(int row)
{
    if (row < 0 || row >= m_layers.size() || m_layers.size() <= 1) return;
    delete takeLayer(row);
}

void LayerModel::moveLayer(int from, int to)
{
    if (from == to) return;
    if (from < 0 || from >= m_layers.size()) return;
    if (to   < 0 || to   >= m_layers.size()) return;
    const int previousActive = m_active;
    if (!beginMoveRows({}, from, from, {}, to + (to > from ? 1 : 0))) return;
    m_layers.move(from, to);
    if (m_active == from) m_active = to;
    else if (from < m_active && to >= m_active) --m_active;
    else if (from > m_active && to <= m_active) ++m_active;
    for (int i = 0; i < m_layers.size(); ++i) m_layers[i]->setIndex(i);
    endMoveRows();
    m_selectedRows = m_active >= 0 ? QList<int>{m_active} : QList<int>{};
    emit layerSelectionChanged();
    if (m_active != previousActive) emit activeLayerIndexChanged(m_active);
}

}  // namespace komapaint
