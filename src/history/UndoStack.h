#pragma once
#include "../canvas/SparseTileStore.h"
#include "../material/MaterialTileStore.h"
#include "../layers/LayerModel.h"
#include "HistoryTileCodec.h"
#include <QObject>
#include <QPointer>
#include <QString>
#include <memory>
#include <vector>

namespace komapaint {
class Layer;
// Stroke commands retain only touched tile states, never full canvases.
class UndoStack : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY stackChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY stackChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY stackChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY stackChanged)
    Q_PROPERTY(qulonglong memoryBytes READ memoryBytes NOTIFY stackChanged)
public:
    explicit UndoStack(QObject* parent = nullptr);
    ~UndoStack() override;
    bool canUndo() const { return !m_replaying && !m_current && m_cursor > 0; }
    bool canRedo() const { return !m_replaying && !m_current && m_cursor < m_commands.size(); }
    QString undoText() const;
    QString redoText() const;
    qulonglong memoryBytes() const { return m_bytes + m_currentBytes; }
    // label is shown by undoText/redoText; empty keeps the historical
    // "Brush stroke" wording. Pixel edits (adjustments) use the same
    // tile-snapshot transaction as a stroke.
    bool beginStroke(Layer* layer, const QString& label = {});
private:
    bool beginStrokeFor(Layer* const* layers, std::size_t count, const QString& label);
public:
    // One logical edit spanning several layers (a multi-layer transform). All
    // captured tiles share a single command, so one undo restores every layer.
    bool beginStroke(const std::vector<Layer*>& layers, const QString& label = {});
    bool beginMaterialStroke(Layer* layer);
    // Records the insertion of a whole layer as one undo step. Importing an
    // image uses this: undo detaches the layer (pixels and metadata kept for
    // redo), redo re-adopts it. The layer must already be in model at row.
    bool recordLayerInsertion(LayerModel* model, Layer* layer, int row, const QString& label);
    // Adopts a layer the model has just detached. Undo re-adopts it, redo
    // detaches it again. Returns true only when history now owns the layer.
    bool recordLayerRemoval(LayerModel* model, Layer* layer, int row, const QString& label);
    // Records a folder/reference/organisation edit. The snapshots come from
    // LayerModel::organizationSnapshot(); no pixel data is copied.
    bool recordOrganizationChange(LayerModel* model,
                                  const LayerOrganizationSnapshot& before,
                                  const LayerOrganizationSnapshot& after,
                                  const QString& label);
    bool commitStroke();
    bool cancelStroke();
    bool strokeActive() const { return bool(m_current); }
    // Layer removal during history replay is expected; the workspace must not
    // clear the rest of the stack when undo removes an imported layer.
    bool isReplaying() const { return m_replaying; }
    void setMaxCommands(int count);
    int maxCommands() const { return static_cast<int>(m_maxCommands); }
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void clear();
signals:
    void stackChanged();
    void errorOccurred(const QString& message);
    void strokeRolledBack();
    // Emitted once per stroke when old history had to be dropped so that new
    // artwork could still be recorded. Memory pressure, never a fixed quota.
    void historyTrimmed(int discardedCommands);
private:
    struct CompactTile {
        TilePoint tile;
        history_codec::TileRecord record;
    };
    struct StrokeCommand {
        QPointer<Layer> layer;
        // The distinct layers and the owner of each captured tile. For a
        // single-layer stroke both contain just the primary layer.
        std::vector<QPointer<Layer>> layers;
        // Raw owners: command->layers carries the liveness check, and a capture
        // must never allocate while a tile is being written.
        std::vector<Layer*> beforeLayers, afterLayers;
        std::vector<SparseTileStore::TileSnapshot> before, after;
        std::vector<material::MaterialTileSnapshot> materialBefore, materialAfter;
        std::vector<std::size_t> materialBeforeCharges;
        bool materialStroke = false;
        // A whole-layer insertion (import) instead of a tile transaction.
        bool layerInsertion = false;
        // True for a removal command: the command owns a layer that is not in
        // the model. Replay reverses the direction of layerInsertion.
        bool layerDeletion = false;
        // A folder/membership/reference edit instead of pixel data.
        bool organizationChange = false;
        LayerOrganizationSnapshot organizationBefore, organizationAfter;
        QPointer<LayerModel> layerModel;
        int layerRow = 0;
        // True while undo has detached the layer and this command owns it.
        bool ownsLayer = false;
        QString label;
        std::vector<CompactTile> compact;
        std::size_t bytes = 0;
        std::shared_ptr<DocumentMemoryBudget> budget;
        std::size_t historyBytes = 0;
        std::size_t compactBytes = 0;
        ~StrokeCommand();
    };
    struct CaptureRoute {
        UndoStack* stack = nullptr;
        Layer* layer = nullptr;
    };
    static SparseTileStore::CaptureResult capture(void* context, TilePoint tile, bool existed, std::span<const std::uint32_t> pixels) noexcept;
    SparseTileStore::CaptureResult captureTile(Layer* layer, TilePoint tile, bool existed, std::span<const std::uint32_t> pixels);
    static bool captureMaterial(void* context, TilePoint tile, std::span<const material::MaterialEntry> entries) noexcept;
    bool captureMaterialTile(TilePoint tile, std::span<const material::MaterialEntry> entries);
    void finishCapture();
    void finishMaterialCapture();
    void tryCompact() noexcept;
    // Admits a history charge, discarding the oldest committed commands when
    // the system is out of memory rather than refusing the new artwork.
    bool admitHistory(DocumentMemoryBudget* budget, std::size_t bytes) noexcept;
    void flushTrimNotice();
    void replay(bool forward);
    bool replayBlockedByReference(const StrokeCommand& command, bool forward, QString* message) const;
    void detachCapture() noexcept;
    static void commitRecordedLayers(const StrokeCommand& command) noexcept;
    static bool rollbackRecordedLayers(const StrokeCommand& command) noexcept;
    void fail(const QString& message) { emit errorOccurred(message); }
    std::vector<std::unique_ptr<StrokeCommand>> m_commands;
    std::unique_ptr<StrokeCommand> m_current;
    std::vector<std::unique_ptr<CaptureRoute>> m_captureRoutes;
    bool m_replaying = false;
    QPointer<UndoStack> m_self;  // see constructor: keeps liveness guards allocation-free
    TilePoint m_lastCapturedMaterialTile{};
    bool m_hasLastCapturedMaterialTile = false;
    std::size_t m_cursor = 0, m_bytes = 0, m_currentBytes = 0;
    std::size_t m_maxCommands = 0; // 0 = unlimited
    // Old commands dropped during the current stroke because memory ran out.
    // Reported once, after the stroke finishes, so painting is never stalled by
    // a dialog in the middle of a line.
    std::size_t m_pendingDiscarded = 0;
};
} // namespace komapaint
