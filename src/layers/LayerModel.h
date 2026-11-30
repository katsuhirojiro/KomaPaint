#pragma once

#include "Layer.h"
#include "LayerGroup.h"

#include <QAbstractListModel>
#include <QList>
#include <QSize>
#include <QVector>

namespace komapaint {

// Model that lists the layers of a document. Document-owned models start with
// one raster layer; the workspace's detached empty-state model starts empty.

class LayerTreeModel;

class LayerModel : public QAbstractListModel
{
    Q_OBJECT
    // Bound from QML (LayersPanel currentIndex); must be a property so the
    // binding tracks activeLayerIndexChanged instead of reading a method.
    Q_PROPERTY(int activeLayerIndex READ activeLayerIndex WRITE setActiveLayerIndex NOTIFY activeLayerIndexChanged)
    // Multi-layer operations (Create Brush Tip from Selection, future merge
    // commands) need a real selected set, not a guess from the active row.
    Q_PROPERTY(QVariantList selectedLayerRows READ selectedLayerRows NOTIFY layerSelectionChanged)
    // Folders and layers as the Layers panel shows them, top first.
    Q_PROPERTY(QObject* layerTree READ layerTreeObject CONSTANT)
    // The folder that receives a new layer or subfolder. 0 means the root.
    Q_PROPERTY(qulonglong activeGroupId READ activeGroupId WRITE setActiveGroupId NOTIFY activeGroupIdChanged)
    // Flat folder metadata for menus. Each map has id, parentId, name, depth,
    // visible, reference, effectiveVisible and effectiveReference.
    Q_PROPERTY(QVariantList groupEntries READ groupEntries NOTIFY groupsChanged)
    // Increments on every folder/reference change so QML bindings that call a
    // predicate (canRemoveLayer, canMoveLayerUp, ...) re-evaluate.
    Q_PROPERTY(int organizationRevision READ organizationRevision NOTIFY organizationChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, VisibleRole, LockedRole, OpacityRole, IndexRole, BlendModeRole, ColorLabelRole,
                 ReferenceRole, GroupIdRole, EffectiveVisibleRole, EffectiveReferenceRole, GroupDepthRole, GroupNameRole };

    explicit LayerModel(QObject* parent = nullptr, bool createDefaultLayer = true);

    int      rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool resizeEmptyLayers(const QSize& size);
    // Grow every layer's storage rectangle to include an imported image that
    // is larger than the document. Pixels are not moved or resampled.
    bool expandStorage(const QSize& size);
    // Union the storage rectangle with this document-space rectangle. The
    // origin may be negative; no pixel is moved or resampled.
    bool expandStorage(TileRect bounds);
    QSize storageSize() const;
    TileRect storageBounds() const;
    std::shared_ptr<DocumentMemoryBudget> documentBudget() const noexcept { return m_documentBudget; }
    Q_INVOKABLE Layer* layerAt(int row) const;
    Q_INVOKABLE int    activeLayerIndex() const { return m_active; }
    Q_INVOKABLE void   setActiveLayerIndex(int row);
    QVariantList selectedLayerRows() const;
    Q_INVOKABLE void setSelectedLayerRows(const QVariantList& rows);
    Q_INVOKABLE void selectLayerRow(int row, bool additive);
    Q_INVOKABLE bool isLayerRowSelected(int row) const;

    Q_INVOKABLE void addLayer();
    Q_INVOKABLE void removeLayer(int row);
    Q_INVOKABLE void moveLayer(int from, int to);
    Q_INVOKABLE bool canMoveLayerUp(int row) const;
    Q_INVOKABLE bool canMoveLayerDown(int row) const;
    Q_INVOKABLE bool canRemoveLayer(int row) const;

    // ---- folders and reference status ---------------------------------
    // Folders may be nested without a fixed depth or count limit. Deleting a
    // folder reparents its children; it never deletes a layer.
    Q_INVOKABLE qulonglong addGroup(const QString& name, qulonglong parentId = 0);
    Q_INVOKABLE void removeGroup(qulonglong groupId);
    Q_INVOKABLE bool canRemoveGroup(qulonglong groupId) const;
    Q_INVOKABLE void renameGroup(qulonglong groupId, const QString& name);
    Q_INVOKABLE void setGroupVisible(qulonglong groupId, bool visible);
    Q_INVOKABLE void setGroupReference(qulonglong groupId, bool reference);
    Q_INVOKABLE void setGroupParent(qulonglong groupId, qulonglong parentId);
    Q_INVOKABLE bool canMoveGroup(qulonglong groupId, qulonglong parentId) const;
    Q_INVOKABLE void setLayerGroup(int row, qulonglong groupId);
    Q_INVOKABLE void setLayerReference(int row, bool reference);
    Q_INVOKABLE void setActiveGroupId(qulonglong groupId);

    const QVector<LayerGroup>& groups() const { return m_groups; }
    const LayerGroup* groupById(quint64 groupId) const;
    bool groupEffectivelyVisible(quint64 groupId) const;
    bool groupEffectivelyReference(quint64 groupId) const;
    int groupDepth(quint64 groupId) const;
    int groupLayerCount(quint64 groupId) const; // descendants, not the header
    int firstLayerRowInGroup(quint64 groupId) const;
    int lastLayerRowInGroup(quint64 groupId) const;
    // Where a new member of this folder (or its nearest non-empty ancestor)
    // belongs so the folder's flat block stays contiguous. With no members the
    // document end is returned.
    int insertionRowForGroup(quint64 groupId) const;
    bool isLayerEffectivelyVisible(int row) const;
    bool isLayerEffectivelyReference(int row) const;
    // The only layers any pixel-editing path may modify.
    bool isLayerEditable(int row) const;
    quint64 activeGroupId() const { return m_activeGroupId; }
    int organizationRevision() const { return m_organizationRevision; }
    LayerTreeModel* layerTree() const { return m_tree; }
    QObject* layerTreeObject() const;
    QVariantList groupEntries() const;

    // Loads folder organisation from a file. Rejects duplicate ids, missing
    // parents, cycles and non-contiguous folder membership before changing
    // anything. The caller applies explicit layer reference flags.
    bool setOrganization(const QVector<LayerGroup>& groups,
                         const QVector<quint64>& layerGroupIds,
                         QString* error = nullptr);
    // Save-side invariant check: every folder's descendants occupy one
    // contiguous block of flat layer rows.
    bool organizationValid(QString* error = nullptr) const;

    // History-facing layer lifetime. A layer insertion is a single undo step;
    // undo detaches the layer without destroying it, and redo adopts it again.
    // These are C++-only because QML must not be able to detach a layer that a
    // history command still owns.
    int rowOf(const Layer* layer) const;
    bool insertLayer(int row, Layer* layer);
    Layer* takeLayer(int row);

signals:
    void activeLayerIndexChanged(int index);
    void layerSelectionChanged();
    // The storage rectangle changed without any pixel changing.
    void storageChanged();
    void groupsChanged();
    void organizationChanged();
    void referenceChanged();
    void activeGroupIdChanged();
    // A refused operation with a user-facing reason. The UI never silently
    // drops a request; reference protection is reported the same way.
    void operationRejected(const QString& message);

private:
    void onLayerChanged(Layer* layer, const QList<int>& roles);
    void notifyOrganizationChanged(bool structural = false);
    void bumpOrganizationRevision();
    void moveLayerRow(int from, int to);
    bool moveLayerBlock(int start, int count, int target);
    int groupBlockStart(quint64 groupId) const;
    int groupBlockEnd(quint64 groupId) const;
    bool isDescendantGroup(quint64 groupId, quint64 possibleAncestor) const;
    quint64 nextGroupId();

    std::shared_ptr<DocumentMemoryBudget> m_documentBudget = std::make_shared<DocumentMemoryBudget>();
    QSize m_canvasSize{1600, 1200};
    TileRect m_storageBounds{0, 0, 1600, 1200};
    QList<Layer*> m_layers;
    int           m_active = -1;
    QList<int>    m_selectedRows;
    QVector<LayerGroup> m_groups;
    quint64 m_activeGroupId = 0;
    quint64 m_nextGroupId = 1;
    int m_organizationRevision = 0;
    LayerTreeModel* m_tree = nullptr;
};

}  // namespace komapaint
