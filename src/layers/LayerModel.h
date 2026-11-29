#pragma once

#include "Layer.h"

#include <QAbstractListModel>
#include <QList>
#include <QSize>

namespace komapaint {

// Model that lists the layers of a document. Document-owned models start with
// one raster layer; the workspace's detached empty-state model starts empty.

class LayerModel : public QAbstractListModel
{
    Q_OBJECT
    // Bound from QML (LayersPanel currentIndex); must be a property so the
    // binding tracks activeLayerIndexChanged instead of reading a method.
    Q_PROPERTY(int activeLayerIndex READ activeLayerIndex WRITE setActiveLayerIndex NOTIFY activeLayerIndexChanged)
    // Multi-layer operations (Create Brush Tip from Selection, future merge
    // commands) need a real selected set, not a guess from the active row.
    Q_PROPERTY(QVariantList selectedLayerRows READ selectedLayerRows NOTIFY layerSelectionChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, VisibleRole, LockedRole, OpacityRole, IndexRole, BlendModeRole, ColorLabelRole };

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

private:
    void onLayerChanged(Layer* layer, const QList<int>& roles);

    std::shared_ptr<DocumentMemoryBudget> m_documentBudget = std::make_shared<DocumentMemoryBudget>();
    QSize m_canvasSize{1600, 1200};
    TileRect m_storageBounds{0, 0, 1600, 1200};
    QList<Layer*> m_layers;
    int           m_active = -1;
    QList<int>    m_selectedRows;
};

}  // namespace komapaint
