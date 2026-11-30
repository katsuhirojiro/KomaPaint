#pragma once

#include "../transform/TransformGeometry.h"
#include "../canvas/SparseTileStore.h"
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <vector>

namespace komapaint {

class CanvasDocument;
class Layer;
class UndoStack;

// Document-facing half of the shared transform system.
//
// The session owns the captured sources of every selected raster layer
// (clipped by the selection when one exists) and one shared
// transform::TransformState, so the whole selection moves as a single
// boundary while each layer keeps its own pixels, name and appearance. It
// separates the non-destructive preview from the committed edit:
//
//   begin()          inspect the target, compute content bounds (no copy)
//   preparePreview() capture source pixels once, clear that contribution from
//                    the layer without touching undo history
//   commit()         restore the original, then perform clear + destination in
//                    exactly one UndoStack transaction
//   cancel()         restore the captured tiles exactly
//
// Source data is never resampled by a preview. Every frame draws the one
// captured QImage through the current matrix; commit samples it once.
class TransformSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(bool previewing READ isPreviewing NOTIFY previewChanged)
    Q_PROPERTY(bool canCommit READ canCommit NOTIFY stateChanged)
    Q_PROPERTY(bool hasContent READ hasContent NOTIFY activeChanged)
    Q_PROPERTY(QRectF sourceBounds READ sourceBounds NOTIFY activeChanged)
    Q_PROPERTY(int x READ x NOTIFY stateChanged)
    Q_PROPERTY(int y READ y NOTIFY stateChanged)
    Q_PROPERTY(int width READ width NOTIFY stateChanged)
    Q_PROPERTY(int height READ height NOTIFY stateChanged)
    Q_PROPERTY(int rotation READ rotation NOTIFY stateChanged)
    Q_PROPERTY(int pivotX READ pivotX NOTIFY stateChanged)
    Q_PROPERTY(int pivotY READ pivotY NOTIFY stateChanged)
    Q_PROPERTY(qreal scaleX READ scaleX NOTIFY stateChanged)
    Q_PROPERTY(qreal scaleY READ scaleY NOTIFY stateChanged)

public:
    explicit TransformSession(QObject* parent = nullptr);
    ~TransformSession() override;

    // Inspects the current target. Returns false and fills error when there is
    // no editable raster content. Does not copy pixels or change the document.
    // includeHidden is the explicit opt-in for transforming hidden layers;
    // otherwise hidden rows are ignored, never silently flattened.
    bool begin(CanvasDocument* document, UndoStack* history, QString* error = nullptr,
               bool includeHidden = false);
    bool isActive() const { return m_document != nullptr && m_layer != nullptr; }
    bool hasContent() const { return isActive() && !m_sourceBounds.empty(); }
    bool isPreviewing() const { return m_previewActive; }
    bool canCommit() const { return isActive() && m_previewActive && !m_state.isIdentity(); }

    Layer* layer() const { return m_layer; }
    const std::vector<QPointer<Layer>>& layers() const { return m_layers; }
    int layerCount() const { return static_cast<int>(m_layers.size()); }
    QString layerName(int index) const;
    const transform::TransformState& state() const { return m_state; }
    // Legacy single-source accessors: the first (active) layer's capture.
    const QImage& sourceImage() const { return m_sourceImage; }
    int sourceCount() const { return static_cast<int>(m_captures.size()); }
    QImage sourceImageAt(int index) const;
    transform::Rect sourceRect() const;

    QRectF sourceBounds() const;
    int x() const;
    int y() const;
    int width() const;
    int height() const;
    int rotation() const;
    int pivotX() const;
    int pivotY() const;
    qreal scaleX() const { return m_state.scaleX(); }
    qreal scaleY() const { return m_state.scaleY(); }

    // Applies a complete state (used by drags and the numeric fields). The
    // caller passes the state computed from the drag's start state, so no
    // repeated relative update can accumulate.
    void setState(const transform::TransformState& state, QString* error = nullptr);
    void setBoxPosition(double x, double y, QString* error = nullptr);
    void setBoxSize(double width, double height, QString* error = nullptr);
    void setRotation(double degrees, QString* error = nullptr);
    void setPivot(double x, double y, QString* error = nullptr);
    void flipHorizontal(QString* error = nullptr);
    void flipVertical(QString* error = nullptr);
    void reset(QString* error = nullptr);

    // Captures the source and clears it from the layer once. Called on the
    // first edit; repeated calls are cheap no-ops.
    bool preparePreview(QString* error = nullptr);

    // Restores the captured source without ending the session. The pure state
    // is kept. Used by cancel and at the start of commit.
    bool restoreSource(QString* error = nullptr);

    bool commit(QString* error = nullptr);
    void cancel();

    // Drops the session without touching pixels. The caller must have restored
    // first (cancel() does both).
    void clear();

signals:
    void activeChanged();
    void previewChanged();
    void stateChanged();
    void errorOccurred(const QString& message);

private:
    struct PixelBounds {
        std::int64_t x = 0, y = 0, width = 0, height = 0;
        bool empty() const noexcept { return width <= 0 || height <= 0; }
    };

    struct LayerCapture {
        QPointer<Layer> layer;
        QImage image;
        std::vector<SparseTileStore::TileSnapshot> tiles;
    };

    PixelBounds computeSourceBounds() const;
    bool collectLayers(bool includeHidden, QString* error);
    // A layer can gain reference protection or be locked after begin(); the
    // commit path re-checks so a live preview can never modify those pixels.
    bool targetsEditable(QString* message) const;
    bool captureSource(QString* error);
    bool clearSourceContribution(QString* error);
    bool renderDestination(QString* error);
    bool updateSelectionAfterCommit(QString* error);
    bool expandStorageForDestination(const PixelBounds& destination, QString* error);
    PixelBounds destinationBounds(double* rotationDegrees = nullptr) const;

    std::uint8_t coverageAt(std::int64_t x, std::int64_t y) const;
    void setError(QString* out, const QString& message);

    QPointer<CanvasDocument> m_document;
    QPointer<UndoStack> m_history;
    QPointer<Layer> m_layer; // first selected layer, the session's anchor
    std::vector<QPointer<Layer>> m_layers;
    std::vector<LayerCapture> m_captures;
    transform::TransformState m_state;
    PixelBounds m_sourceBounds;
    PixelBounds m_destinationAtCommit;
    std::vector<std::uint8_t> m_coverage;
    QImage m_sourceImage;
    bool m_previewActive = false;
    bool m_documentWasModified = false;
    bool m_selectionSnapshotPushed = false;
    QString m_lastError;
};

} // namespace komapaint
