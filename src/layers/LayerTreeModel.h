#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QtGlobal>

namespace komapaint {

class Layer;
class LayerModel;

// The layer panel's display order: folders and layers in one list, top first.
// LayerModel keeps the flat layer rows used by painting, history and the file
// format; this proxy only adds folder header rows and indentation. A group's
// descendants are always contiguous in the layer model, so a folder header can
// sit immediately above its first child without moving any layer row.
class LayerTreeModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int activeRow READ activeRow NOTIFY activeRowChanged)
public:
    enum Roles {
        KindRole = Qt::UserRole + 1,
        LayerRowRole,
        LayerObjectRole,
        GroupIdRole,
        NameRole,
        VisibleRole,
        EffectiveVisibleRole,
        ReferenceRole,
        EffectiveReferenceRole,
        InheritedReferenceRole,
        DepthRole,
        ExpandedRole,
        ChildCountRole
    };

    explicit LayerTreeModel(LayerModel* model, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Rebuilds the display rows after a folder/membership change. Layer
    // metadata flows through the Layer objects, so it does not reset the view.
    void rebuild();
    Q_INVOKABLE int rowForLayer(int layerRow) const;
    Q_INVOKABLE int layerRowAt(int displayRow) const;
    Q_INVOKABLE bool isGroupRow(int displayRow) const;
    Q_INVOKABLE void toggleExpanded(qulonglong groupId);
    Q_INVOKABLE bool isExpanded(qulonglong groupId) const;
    int activeRow() const;

signals:
    void activeRowChanged();

private:
    struct Node {
        bool group = false;
        int layerRow = -1;
        quint64 groupId = 0;
        int depth = 0;
    };
    void appendChildren(quint64 parentId, int depth);

    LayerModel* m_model = nullptr;
    QList<Node> m_nodes;
    QHash<quint64, bool> m_expanded;
};

} // namespace komapaint
