#include "UndoStack.h"
#include "../layers/Layer.h"
#include <algorithm>
#include <new>
#include <limits>
#include <stdexcept>

namespace komapaint {
UndoStack::StrokeCommand::~StrokeCommand()
{
    // A layer insertion or removal command owns its layer only while that
    // layer is detached. Deleting it here is what makes dropping the command
    // (history trim or document close) release the pixels safely. Clear the
    // pointer so the material-snapshot cleanup below cannot touch a deleted
    // layer.
    if ((layerInsertion || layerDeletion) && ownsLayer && layer) {
        delete layer;
        layer = nullptr;
    }
    if (layer && materialStroke && (!materialBefore.empty() || !materialAfter.empty())) {
        auto& store = layer->materialTiles();
        store.unpinSnapshots(materialBefore);
        store.unpinSnapshots(materialAfter);
        store.reclaimUnreferenced();
    }
    if (budget) budget->release(DocumentMemoryBudget::Category::History, historyBytes);
}

UndoStack::UndoStack(QObject* parent) : QObject(parent)
{
    // Qt allocates a QObject's weak-reference block the first time a QPointer
    // is made for it. Doing that once here means the "is this stack still
    // alive?" guards in cancel/undo/redo never allocate, so cancelling a
    // stroke keeps working when memory has just run out.
    m_self = this;
}
UndoStack::~UndoStack() {
    if (m_current && m_current->layer) {
        detachCapture();
        if (m_current->materialStroke)
            m_current->layer->materialTiles().restoreTiles(m_current->materialBefore, false);
        else rollbackRecordedLayers(*m_current);
    }
}
QString UndoStack::undoText() const
{
    if (!canUndo()) return {};
    const auto& command = m_commands[m_cursor - 1];
    if (!command->label.isEmpty()) return command->label;
    return command->materialStroke ? QStringLiteral("Material stroke")
                                   : QStringLiteral("Brush stroke");
}
QString UndoStack::redoText() const
{
    if (!canRedo()) return {};
    const auto& command = m_commands[m_cursor];
    if (!command->label.isEmpty()) return command->label;
    return command->materialStroke ? QStringLiteral("Material stroke")
                                   : QStringLiteral("Brush stroke");
}
bool UndoStack::beginStroke(Layer* layer, const QString& label)
{
    if (!layer) return false;
    Layer* single[1] = {layer};
    return beginStrokeFor(single, 1, label);
}
bool UndoStack::beginStroke(const std::vector<Layer*>& layers, const QString& label)
{
    if (layers.empty()) return false;
    return beginStrokeFor(layers.data(), layers.size(), label);
}
bool UndoStack::beginStrokeFor(Layer* const* layers, std::size_t count, const QString& label)
{
    if (!layers || count == 0 || m_current || m_replaying) return false;
    Layer* primary = layers[0];
    if (!primary) return false;
    try {
        if (m_commands.size() == m_commands.capacity()) {
            const auto max = m_commands.max_size();
            if (m_commands.size() == max) throw std::length_error("history full");
            const auto growth = std::max<std::size_t>(m_commands.size(), 1);
            const auto capacity = m_commands.size() + std::min(growth, max - m_commands.size());
            if (capacity > std::numeric_limits<std::size_t>::max() / sizeof(m_commands[0]))
                throw std::length_error("history index too large");
            const auto bytes = capacity * sizeof(m_commands[0]);
            auto budget = primary->tiles().documentBudget();
            if (!admitHistory(budget.get(), bytes)) {
                fail(QStringLiteral("Not enough available memory to grow undo history; the stroke was not recorded."));
                return false;
            }
            struct Reservation {
                std::shared_ptr<DocumentMemoryBudget> budget;
                std::size_t bytes;
                ~Reservation() { if (budget) budget->release(DocumentMemoryBudget::Category::History, bytes); }
            } reservation{std::move(budget), bytes};
            m_commands.reserve(capacity);
        } // commit must not allocate
        m_current = std::make_unique<StrokeCommand>();
        m_current->layer = primary;
        m_current->label = label;
        m_current->budget = primary->tiles().documentBudget();
        for (std::size_t index = 0; index < count; ++index) {
            Layer* layer = layers[index];
            if (!layer) continue;
            if (std::find(m_current->layers.begin(), m_current->layers.end(), layer)
                != m_current->layers.end()) continue;
            m_current->layers.push_back(layer);
            if (!layer->tiles().beginRecordedStroke()) {
                detachCapture();
                commitRecordedLayers(*m_current);
                m_current.reset();
                return false;
            }
            auto route = std::make_unique<CaptureRoute>();
            route->stack = this;
            route->layer = layer;
            m_captureRoutes.push_back(std::move(route));
            layer->tiles().setBeforeChange(&UndoStack::capture, m_captureRoutes.back().get());
        }
        if (m_current->layers.empty()) { m_current.reset(); return false; }
        emit stackChanged();
        return true;
    } catch (const std::bad_alloc&) {
        // An allocation can fail after the command object exists (for example
        // while Qt attaches the layer pointer). No stroke may stay half-open.
        if (m_current) { detachCapture(); commitRecordedLayers(*m_current); }
        else m_captureRoutes.clear();
        m_current.reset();
        fail(QStringLiteral("Not enough memory to start undo history.")); return false;
    } catch (const std::length_error&) {
        if (m_current) { detachCapture(); commitRecordedLayers(*m_current); }
        else m_captureRoutes.clear();
        m_current.reset();
        fail(QStringLiteral("Undo history is full.")); return false;
    }
}
bool UndoStack::recordLayerInsertion(LayerModel* model, Layer* layer, int row, const QString& label)
{
    if (!model || !layer || m_current || m_replaying) return false;
    const int actualRow = model->rowOf(layer);
    if (actualRow < 0) return false;
    // row is a hint from the caller; the model is authoritative if a layer
    // move happened between insertion and recording.
    (void)row;
    try {
        if (m_commands.size() == m_commands.capacity()) {
            const auto max = m_commands.max_size();
            if (m_commands.size() == max) throw std::length_error("history full");
            const auto growth = std::max<std::size_t>(m_commands.size(), 1);
            const auto capacity = m_commands.size() + std::min(growth, max - m_commands.size());
            m_commands.reserve(capacity);
        }
        auto command = std::make_unique<StrokeCommand>();
        command->layerInsertion = true;
        command->layerModel = model;
        command->layer = layer;
        command->layerRow = actualRow;
        command->label = label;
        command->bytes = sizeof(StrokeCommand) + 512;
        // A new edit always discards the redo branch.
        while (m_commands.size() > m_cursor) {
            m_bytes -= m_commands.back()->bytes;
            m_commands.pop_back();
        }
        m_bytes += command->bytes;
        m_commands.push_back(std::move(command));
        ++m_cursor;
        while (m_maxCommands > 0 && m_commands.size() > m_maxCommands && m_cursor > 0) {
            m_bytes -= m_commands.front()->bytes;
            m_commands.erase(m_commands.begin());
            --m_cursor;
        }
        emit stackChanged();
        return true;
    } catch (const std::bad_alloc&) {
        fail(QStringLiteral("Not enough memory to record the imported layer in undo history."));
        return false;
    } catch (const std::length_error&) {
        fail(QStringLiteral("Undo history is full; the imported layer was not kept."));
        return false;
    }
}

bool UndoStack::recordLayerRemoval(LayerModel* model, Layer* layer, int row, const QString& label)
{
    if (!model || !layer || m_current || m_replaying || model->rowOf(layer) >= 0) return false;
    try {
        if (m_commands.size() == m_commands.capacity()) {
            const auto max = m_commands.max_size();
            if (m_commands.size() == max) throw std::length_error("history full");
            const auto growth = std::max<std::size_t>(m_commands.size(), 1);
            const auto capacity = m_commands.size() + std::min(growth, max - m_commands.size());
            m_commands.reserve(capacity);
        }
        auto command = std::make_unique<StrokeCommand>();
        command->layerInsertion = true;
        command->layerDeletion = true;
        command->layerModel = model;
        command->layer = layer;
        command->layerRow = row;
        command->label = label;
        command->bytes = sizeof(StrokeCommand) + 512;
        while (m_commands.size() > m_cursor) {
            m_bytes -= m_commands.back()->bytes;
            m_commands.pop_back();
        }
        m_bytes += command->bytes;
        m_commands.push_back(std::move(command));
        m_commands.back()->ownsLayer = true;
        ++m_cursor;
        while (m_maxCommands > 0 && m_commands.size() > m_maxCommands && m_cursor > 0) {
            m_bytes -= m_commands.front()->bytes;
            m_commands.erase(m_commands.begin());
            --m_cursor;
        }
        emit stackChanged();
        return true;
    } catch (const std::bad_alloc&) {
        fail(QStringLiteral("Not enough memory to record the deleted layer in undo history."));
        return false;
    } catch (const std::length_error&) {
        fail(QStringLiteral("Undo history is full; the deleted layer could not be retained."));
        return false;
    }
}

bool UndoStack::recordOrganizationChange(LayerModel* model,
                                         const LayerOrganizationSnapshot& before,
                                         const LayerOrganizationSnapshot& after,
                                         const QString& label)
{
    if (!model || m_current || m_replaying) return false;
    try {
        if (m_commands.size() == m_commands.capacity()) {
            const auto max = m_commands.max_size();
            if (m_commands.size() == max) throw std::length_error("history full");
            const auto growth = std::max<std::size_t>(m_commands.size(), 1);
            const auto capacity = m_commands.size() + std::min(growth, max - m_commands.size());
            m_commands.reserve(capacity);
        }
        auto command = std::make_unique<StrokeCommand>();
        command->organizationChange = true;
        command->layerModel = model;
        command->organizationBefore = before;
        command->organizationAfter = after;
        command->label = label;
        command->bytes = sizeof(StrokeCommand) + 512
            + static_cast<std::size_t>(before.groups.size() + after.groups.size()) * sizeof(LayerGroup)
            + static_cast<std::size_t>(before.layers.size() + after.layers.size()) * sizeof(Layer*)
            + static_cast<std::size_t>(before.layerGroups.size() + after.layerGroups.size()) * sizeof(quint64)
            + static_cast<std::size_t>(before.layerReferences.size() + after.layerReferences.size()) * sizeof(bool);
        while (m_commands.size() > m_cursor) {
            m_bytes -= m_commands.back()->bytes;
            m_commands.pop_back();
        }
        m_bytes += command->bytes;
        m_commands.push_back(std::move(command));
        ++m_cursor;
        while (m_maxCommands > 0 && m_commands.size() > m_maxCommands && m_cursor > 0) {
            m_bytes -= m_commands.front()->bytes;
            m_commands.erase(m_commands.begin());
            --m_cursor;
        }
        emit stackChanged();
        return true;
    } catch (const std::bad_alloc&) {
        fail(QStringLiteral("Not enough memory to record the layer organisation change."));
        return false;
    } catch (const std::length_error&) {
        fail(QStringLiteral("Undo history is full; the layer organisation change was not recorded."));
        return false;
    }
}

bool UndoStack::replayBlockedByReference(const StrokeCommand& command, bool forward, QString* message) const
{
    if (command.organizationChange) return false;
    auto isProtected = [](const Layer* layer) {
        if (!layer) return false;
        const auto* model = qobject_cast<const LayerModel*>(layer->parent());
        if (model) {
            const int row = model->rowOf(layer);
            if (row >= 0) return model->isLayerEffectivelyReference(row);
        }
        return layer->isReference();
    };
    const Layer* blocked = nullptr;
    if (command.layerInsertion) {
        const bool removing = command.layerDeletion ? forward : !forward;
        if (removing) blocked = isProtected(command.layer) ? command.layer.data() : nullptr;
    } else {
        for (const auto& layer : command.layers) {
            if (isProtected(layer)) { blocked = layer.data(); break; }
        }
        if (!blocked && command.materialStroke && isProtected(command.layer)) blocked = command.layer.data();
    }
    if (!blocked) return false;
    if (message) {
        *message = QStringLiteral("Cannot %1 \"%2\" because \"%3\" is now a reference layer. "
                                 "Turn off reference protection and try again. "
                                 "Artwork and history were not changed.")
                       .arg(forward ? QStringLiteral("redo") : QStringLiteral("undo"),
                            command.label.isEmpty() ? QStringLiteral("this edit") : command.label,
                            blocked->name());
    }
    return true;
}

bool UndoStack::beginMaterialStroke(Layer* layer)
{
    if (!layer || m_current || m_replaying) return false;
    try {
        if (m_commands.size() == m_commands.capacity()) {
            const auto max = m_commands.max_size();
            if (m_commands.size() == max) throw std::length_error("history full");
            const auto growth = std::max<std::size_t>(m_commands.size(), 1);
            const auto capacity = m_commands.size() + std::min(growth, max - m_commands.size());
            if (capacity > std::numeric_limits<std::size_t>::max() / sizeof(m_commands[0]))
                throw std::length_error("history index too large");
            const auto bytes = capacity * sizeof(m_commands[0]);
            auto budget = layer->materialTiles().documentBudget();
            if (!admitHistory(budget.get(), bytes)) {
                fail(QStringLiteral("Not enough available memory to grow undo history; the stroke was not recorded."));
                return false;
            }
            struct Reservation {
                std::shared_ptr<DocumentMemoryBudget> budget;
                std::size_t bytes;
                ~Reservation() { if (budget) budget->release(DocumentMemoryBudget::Category::History, bytes); }
            } reservation{std::move(budget), bytes};
            m_commands.reserve(capacity);
        }
        m_current = std::make_unique<StrokeCommand>();
        m_current->layer = layer;
        m_current->budget = layer->materialTiles().documentBudget();
        m_current->materialStroke = true;
        m_current->materialBefore.reserve(4);
        m_current->materialAfter.reserve(4);
        m_current->materialBeforeCharges.reserve(4);
        m_hasLastCapturedMaterialTile = false;
        layer->materialTiles().setBeforeChange(&UndoStack::captureMaterial, this);
        emit stackChanged();
        return true;
    } catch (const std::bad_alloc&) {
        m_current.reset();
        fail(QStringLiteral("Not enough memory to start material undo history."));
        return false;
    } catch (const std::length_error&) {
        m_current.reset();
        fail(QStringLiteral("Undo history is full."));
        return false;
    }
}

SparseTileStore::CaptureResult UndoStack::capture(void* context, TilePoint tile, bool existed, std::span<const std::uint32_t> pixels) noexcept
{
    try {
        auto* route = static_cast<CaptureRoute*>(context);
        if (!route || !route->stack) return SparseTileStore::CaptureResult::AllocationFailed;
        return route->stack->captureTile(route->layer, tile, existed, pixels);
    }
    catch (const std::bad_alloc&) { return SparseTileStore::CaptureResult::AllocationFailed; }
    catch (const std::length_error&) { return SparseTileStore::CaptureResult::AllocationFailed; }
}
SparseTileStore::CaptureResult UndoStack::captureTile(Layer* layer, TilePoint tile, bool existed, std::span<const std::uint32_t> pixels)
{
    if (!m_current || !layer) return SparseTileStore::CaptureResult::AllocationFailed;
    for (std::size_t i = 0; i < m_current->before.size(); ++i) {
        if (m_current->beforeLayers[i] == layer && m_current->before[i].tile == tile)
            return SparseTileStore::CaptureResult::Ready;
    }
    const auto tileBytes = layer->tiles().tileBytes();
    const std::size_t charge = 2 * tileBytes + 512; // conservative allowance for containers
    const auto max = std::numeric_limits<std::size_t>::max();
    if (charge > max - m_bytes || m_currentBytes > max - m_bytes - charge)
        return SparseTileStore::CaptureResult::AllocationFailed;
    const std::size_t tracked = tileBytes * (existed ? 2 : 1);
    struct Reservation {
        DocumentMemoryBudget* budget;
        std::size_t bytes;
        bool retained = false;
        ~Reservation() { if (budget && !retained) budget->release(DocumentMemoryBudget::Category::History, bytes); }
    };
    auto* budget = m_current->budget.get();
    if (!admitHistory(budget, tracked)) return SparseTileStore::CaptureResult::DocumentLimit;
    Reservation reservation{budget, tracked};
    SparseTileStore::TileSnapshot before{tile, {}}, after{tile, {}};
    if (existed) before.pixels.assign(pixels.begin(), pixels.end());
    after.pixels.resize(tileBytes / sizeof(std::uint32_t)); // reserve redo before painting
    // Reserve every parallel vector before publishing the snapshots, so a
    // failed allocation leaves the history record exactly as it was.
    m_current->before.reserve(m_current->before.size() + 1);
    m_current->after.reserve(m_current->after.size() + 1);
    m_current->beforeLayers.reserve(m_current->beforeLayers.size() + 1);
    m_current->afterLayers.reserve(m_current->afterLayers.size() + 1);
    m_current->before.push_back(std::move(before));
    m_current->after.push_back(std::move(after));
    m_current->beforeLayers.push_back(layer);
    m_current->afterLayers.push_back(layer);
    m_currentBytes += charge;
    m_current->historyBytes += tracked;
    reservation.retained = true;
    return SparseTileStore::CaptureResult::Ready;
}
bool UndoStack::captureMaterial(void* context, TilePoint tile,
                                std::span<const material::MaterialEntry> entries) noexcept
{
    try { return static_cast<UndoStack*>(context)->captureMaterialTile(tile, entries); }
    catch (const std::bad_alloc&) { return false; }
    catch (const std::length_error&) { return false; }
}
bool UndoStack::captureMaterialTile(TilePoint tile, std::span<const material::MaterialEntry> entries)
{
    if (!m_current || !m_current->layer || !m_current->materialStroke) return false;
    if (m_hasLastCapturedMaterialTile && m_lastCapturedMaterialTile == tile) return true;
    for (const auto& item : m_current->materialBefore) {
        if (item.tile == tile) {
            m_lastCapturedMaterialTile = tile;
            m_hasLastCapturedMaterialTile = true;
            return true;
        }
    }
    if (entries.size() > (std::numeric_limits<std::size_t>::max() - 512) / sizeof(material::MaterialEntry))
        return false;
    const std::size_t dataBytes = entries.size() * sizeof(material::MaterialEntry);
    const std::size_t charge = dataBytes + 512;
    if (charge > std::numeric_limits<std::size_t>::max() - m_bytes
        || m_currentBytes > std::numeric_limits<std::size_t>::max() - m_bytes - charge) return false;
    auto* budget = m_current->budget.get();
    if (!admitHistory(budget, dataBytes)) return false;
    struct Reservation {
        DocumentMemoryBudget* budget; std::size_t bytes; bool retained = false;
        ~Reservation() { if (budget && bytes && !retained) budget->release(DocumentMemoryBudget::Category::History, bytes); }
    } reservation{budget, dataBytes};
    material::MaterialTileSnapshot before{tile, std::vector<material::MaterialEntry>(entries.begin(), entries.end())};
    material::MaterialTileSnapshot after{tile, {}};
    m_current->materialBefore.reserve(m_current->materialBefore.size() + 1);
    m_current->materialAfter.reserve(m_current->materialAfter.size() + 1);
    m_current->materialBeforeCharges.reserve(m_current->materialBeforeCharges.size() + 1);
    m_current->materialBefore.push_back(std::move(before));
    m_current->materialAfter.push_back(std::move(after));
    m_current->materialBeforeCharges.push_back(dataBytes);
    m_current->layer->materialTiles().pinSnapshots(
        std::span<const material::MaterialTileSnapshot>(&m_current->materialBefore.back(), 1));
    m_current->historyBytes += dataBytes;
    m_currentBytes += charge;
    reservation.retained = true;
    m_lastCapturedMaterialTile = tile;
    m_hasLastCapturedMaterialTile = true;
    return true;
}
// A history charge is admitted when the memory budget can take it. When it
// cannot, the oldest committed commands are discarded and the charge is
// retried. This is what lets history grow with the machine instead of a fixed
// command count: painting never stops because an arbitrary step quota is full,
// and nothing is dropped while there is memory to keep it.
bool UndoStack::admitHistory(DocumentMemoryBudget* budget, std::size_t bytes) noexcept
{
    if (!budget || !bytes) return true;
    if (budget->reserve(DocumentMemoryBudget::Category::History, bytes)) return true;
    // Releasing a material command unpins pigment snapshots and reclaims
    // compositions. That is only safe between strokes, never while a material
    // stroke is still building its own pinned set, so those keep the older
    // behaviour (the stroke is refused and rolled back as before).
    if (m_current && m_current->materialStroke) return false;
    while (!m_commands.empty() && m_cursor > 0) {
        // Erasing the oldest command runs its destructor, which releases the
        // charge it held, so the budget shrinks before the retry.
        m_bytes -= m_commands.front()->bytes;
        m_commands.erase(m_commands.begin());
        --m_cursor;
        ++m_pendingDiscarded;
        if (budget->reserve(DocumentMemoryBudget::Category::History, bytes)) return true;
    }
    return false;
}

void UndoStack::flushTrimNotice()
{
    if (!m_pendingDiscarded) return;
    const auto discarded = m_pendingDiscarded;
    m_pendingDiscarded = 0;
    emit historyTrimmed(static_cast<int>(discarded));
}

void UndoStack::detachCapture() noexcept
{
    m_hasLastCapturedMaterialTile = false;
    for (const auto& route : m_captureRoutes) {
        if (route && route->layer) route->layer->tiles().setBeforeChange(nullptr, nullptr);
    }
    m_captureRoutes.clear();
    if (!m_current || !m_current->layer) return;
    if (m_current->materialStroke) m_current->layer->materialTiles().setBeforeChange(nullptr, nullptr);
    else m_current->layer->tiles().setBeforeChange(nullptr, nullptr);
}
void UndoStack::commitRecordedLayers(const StrokeCommand& command) noexcept
{
    for (const auto& layer : command.layers)
        if (layer) layer->tiles().commitRecordedStroke();
}
bool UndoStack::rollbackRecordedLayers(const StrokeCommand& command) noexcept
{
    // The single-layer path must not allocate: cancelling a stroke has to work
    // after the allocation that failed the edit, and rollbackRecordedStroke is
    // designed to replay already-admitted snapshots without allocating.
    if (command.layers.size() == 1 && command.layers.front())
        return command.layers.front()->tiles().rollbackRecordedStroke(command.before);
    bool ok = true;
    try {
        for (const auto& layer : command.layers) {
            if (!layer) { ok = false; continue; }
            std::vector<SparseTileStore::TileSnapshot> snapshots;
            for (std::size_t i = 0; i < command.before.size(); ++i)
                if (command.beforeLayers[i] == layer) snapshots.push_back(command.before[i]);
            if (!layer->tiles().rollbackRecordedStroke(snapshots)) ok = false;
        }
    } catch (const std::bad_alloc&) { return false; }
      catch (const std::length_error&) { return false; }
    return ok;
}
void UndoStack::finishCapture()
{
    if (m_current->materialStroke) { finishMaterialCapture(); return; }
    for (std::size_t i = 0; i < m_current->before.size();) {
        Layer* owner = m_current->beforeLayers[i];
        if (!owner) throw std::length_error("stroke layer removed");
        auto& store = owner->tiles();
        auto pixels = store.tilePixels(m_current->before[i].tile);
        auto& after = m_current->after[i].pixels;
        if (pixels.empty()) after.clear();
        else std::copy(pixels.begin(), pixels.end(), after.begin());
        if (m_current->before[i].pixels == after) {
            const auto tileBytes = store.tileBytes();
            const auto tracked = tileBytes * (m_current->before[i].pixels.empty() ? 1 : 2);
            m_current->before.erase(m_current->before.begin() + static_cast<std::ptrdiff_t>(i));
            m_current->after.erase(m_current->after.begin() + static_cast<std::ptrdiff_t>(i));
            m_current->beforeLayers.erase(m_current->beforeLayers.begin() + static_cast<std::ptrdiff_t>(i));
            m_current->afterLayers.erase(m_current->afterLayers.begin() + static_cast<std::ptrdiff_t>(i));
            // Both snapshot buffers have been destroyed. Keep the logical
            // budget and history-limit charge in step with the retained tiles.
            if (m_current->budget) m_current->budget->release(DocumentMemoryBudget::Category::History, tracked);
            m_current->historyBytes -= tracked;
            m_currentBytes -= 2 * tileBytes + 512;
        } else ++i;
    }
}
void UndoStack::finishMaterialCapture()
{
    auto& store = m_current->layer->materialTiles();
    for (std::size_t i = 0; i < m_current->materialBefore.size();) {
        const auto current = store.tileEntries(m_current->materialBefore[i].tile);
        if (current.size() > std::numeric_limits<std::size_t>::max() / sizeof(material::MaterialEntry))
            throw std::length_error("material tile history size overflow");
        const std::size_t bytes = current.size() * sizeof(material::MaterialEntry);
        auto* budget = m_current->budget.get();
        if (!admitHistory(budget, bytes))
            throw std::bad_alloc();
        struct Reservation {
            DocumentMemoryBudget* budget; std::size_t bytes; bool retained = false;
            ~Reservation() { if (budget && bytes && !retained) budget->release(DocumentMemoryBudget::Category::History, bytes); }
        } reservation{budget, bytes};
        auto& after = m_current->materialAfter[i].entries;
        after.assign(current.begin(), current.end());
        m_current->historyBytes += bytes;
        m_currentBytes += bytes;
        reservation.retained = true;
        if (m_current->materialBefore[i].entries == after) {
            store.unpinSnapshots(
                std::span<const material::MaterialTileSnapshot>(&m_current->materialBefore[i], 1));
            const auto beforeBytes = m_current->materialBeforeCharges[i];
            if (budget && beforeBytes) budget->release(DocumentMemoryBudget::Category::History, beforeBytes);
            if (budget && bytes) budget->release(DocumentMemoryBudget::Category::History, bytes);
            m_current->historyBytes -= beforeBytes + bytes;
            m_currentBytes -= beforeBytes + bytes + 512;
            m_current->materialBefore.erase(m_current->materialBefore.begin() + static_cast<std::ptrdiff_t>(i));
            m_current->materialAfter.erase(m_current->materialAfter.begin() + static_cast<std::ptrdiff_t>(i));
            m_current->materialBeforeCharges.erase(m_current->materialBeforeCharges.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            store.pinSnapshots(
                std::span<const material::MaterialTileSnapshot>(&m_current->materialAfter[i], 1));
            ++i;
        }
    }
}

// Compact only after the complete raw rollback/fallback record is admitted.
// Failure is optional: retain the already-reserved raw record unchanged.
void UndoStack::tryCompact() noexcept
{
    if (m_current->before.empty()) return;
    // Compact encoding is verified against one store. Multi-layer commands keep
    // their per-layer snapshots so replay can address each layer independently.
    if (m_current->layers.size() != 1 || !m_current->beforeLayers.empty()
        && m_current->beforeLayers.front() != m_current->layer) return;
    const auto n = m_current->before.size();
    const auto tileBytes = m_current->layer->tiles().tileBytes();
    if (n > std::numeric_limits<std::size_t>::max() / (2 * tileBytes + sizeof(CompactTile))) return;
    const auto reserved = n * (2 * tileBytes + sizeof(CompactTile));
    auto* budget = m_current->budget.get();
    if (budget && !budget->reserve(DocumentMemoryBudget::Category::History, reserved)) return;
    struct Release {
        DocumentMemoryBudget* budget; std::size_t bytes;
        ~Release() { if (budget) budget->release(DocumentMemoryBudget::Category::History, bytes); }
    } extra{budget, reserved};
    try {
        std::vector<CompactTile> compact;
        compact.reserve(n);
        std::size_t actual = compact.capacity() * sizeof(CompactTile);
        if (actual > reserved) return;
        for (std::size_t i = 0; i < n; ++i) {
            auto record = history_codec::encode(m_current->before[i].pixels, m_current->after[i].pixels,
                                                static_cast<std::uint32_t>(tileBytes / sizeof(std::uint32_t)));
            if (record.payload.capacity() > reserved - actual) return;
            actual += record.payload.capacity();
            compact.push_back({m_current->before[i].tile, std::move(record)});
        }
        // Keep the conservative per-tile metadata allowance in reporting.
        if (n > (std::numeric_limits<std::size_t>::max() - actual) / 512) return;
        const auto charge = actual + 512 * n;
        if (charge >= m_currentBytes) return; // only retain a genuine saving
        if (actual > std::numeric_limits<std::size_t>::max() - m_current->historyBytes ||
            actual > std::numeric_limits<std::size_t>::max() - m_currentBytes - m_bytes) return;
        m_current->compact = std::move(compact);
        // Keep the before-images alive until the stroke is actually committed.
        // Future persistence failures must still be able to roll back.
        m_current->compactBytes = actual;
        m_current->historyBytes += actual;
        m_currentBytes += actual;
        extra.bytes -= actual; // transfer the retained part of the reservation
    } catch (const std::bad_alloc&) {} catch (const std::length_error&) {} catch (const std::invalid_argument&) {}
}
bool UndoStack::commitStroke()
{
    if (!m_current) return false;
    if (m_current->materialStroke) {
        if (m_current->layer && m_current->layer->materialTiles().notifyingChange()) return false;
    } else {
        for (const auto& layer : m_current->layers)
            if (layer && layer->tiles().notifyingChange()) return false;
    }
    if (!m_current->materialStroke) {
        for (const auto& layer : m_current->layers) {
            if (!layer || layer->tiles().recordedStrokeFailed()) {
                cancelStroke();
                return false;
            }
        }
    }
    detachCapture();
    if (!m_current->layer) { m_current.reset(); m_currentBytes = 0; fail(QStringLiteral("The stroke layer was removed; earlier history was retained.")); return false; }
    if (!m_current->materialStroke) {
        for (const auto& layer : m_current->layers) {
            if (!layer) {
                if (!rollbackRecordedLayers(*m_current)) { m_current.reset(); m_currentBytes = 0; fail(QStringLiteral("A transformed layer was removed; its pixels could not be restored.")); return false; }
                m_current.reset(); m_currentBytes = 0;
                fail(QStringLiteral("A transformed layer was removed; the stroke was rolled back."));
                return false;
            }
        }
    }
    try {
        finishCapture();
    } catch (const std::bad_alloc&) {
        fail(QStringLiteral("Not enough memory to finish stroke history; the stroke was rolled back."));
        cancelStroke();
        return false;
    } catch (const std::length_error&) {
        fail(QStringLiteral("The stroke history record is too large; the stroke was rolled back."));
        cancelStroke();
        return false;
    }
    if (!m_current->materialStroke) tryCompact();
    if (!m_current->materialStroke) commitRecordedLayers(*m_current);
    if (!m_current->compact.empty()) {
        const auto rawBytes = m_current->historyBytes - m_current->compactBytes;
        std::vector<SparseTileStore::TileSnapshot>().swap(m_current->before);
        std::vector<SparseTileStore::TileSnapshot>().swap(m_current->after);
        if (m_current->budget) m_current->budget->release(DocumentMemoryBudget::Category::History, rawBytes);
        m_current->historyBytes = m_current->compactBytes;
        m_currentBytes = m_current->compactBytes + 512 * m_current->compact.size();
    }
    if (m_current->before.empty() && m_current->materialBefore.empty() && m_current->compact.empty()) { m_current.reset(); m_currentBytes = 0; emit stackChanged(); flushTrimNotice(); return true; }
    while (m_commands.size() > m_cursor) { m_bytes -= m_commands.back()->bytes; m_commands.pop_back(); }
    m_current->bytes = m_currentBytes; m_bytes += m_currentBytes; m_currentBytes = 0;
    m_commands.push_back(std::move(m_current)); ++m_cursor;
    while (m_maxCommands > 0 && m_commands.size() > m_maxCommands && m_cursor > 0) {
        m_bytes -= m_commands.front()->bytes;
        m_commands.erase(m_commands.begin());
        --m_cursor;
    }
    emit stackChanged(); flushTrimNotice(); return true;
}

void UndoStack::setMaxCommands(int count)
{
    const std::size_t next = count > 0 ? static_cast<std::size_t>(count) : 0;
    if (m_maxCommands == next) return;
    m_maxCommands = next;
    bool trimmed = false;
    while (m_maxCommands > 0 && m_commands.size() > m_maxCommands && m_cursor > 0) {
        m_bytes -= m_commands.front()->bytes;
        m_commands.erase(m_commands.begin());
        --m_cursor;
        trimmed = true;
    }
    if (trimmed) emit stackChanged();
}
bool UndoStack::cancelStroke()
{
    if (!m_current) return true;
    if (m_current->materialStroke) {
        if (m_current->layer && m_current->layer->materialTiles().notifyingChange()) return false;
    } else {
        for (const auto& layer : m_current->layers)
            if (layer && layer->tiles().notifyingChange()) return false;
    }
    detachCapture();
    if (!m_current->layer) { m_current.reset(); m_currentBytes = 0; fail(QStringLiteral("The stroke layer was removed; earlier history was retained.")); return false; }
    if (!m_current->materialStroke) {
        if (!rollbackRecordedLayers(*m_current)) {
            fail(QStringLiteral("Could not roll back the stroke; the history transaction is still active."));
            return false;
        }
    } else if (m_current->materialStroke) {
        const auto result = m_current->layer->materialTiles().restoreTiles(m_current->materialBefore, false);
        if (result != material::MaterialTileStore::Result::Changed
            && result != material::MaterialTileStore::Result::Unchanged) {
            fail(QStringLiteral("Could not roll back the material stroke; the history transaction is still active."));
            return false;
        }
    }
    m_current.reset(); m_currentBytes = 0;
    QPointer<UndoStack> alive(this);
    emit strokeRolledBack();
    if (!alive) return true;
    emit stackChanged();
    flushTrimNotice();
    return true;
}
void UndoStack::undo() { replay(false); }
void UndoStack::redo() { replay(true); }
void UndoStack::replay(bool forward)
{
    if (forward ? !canRedo() : !canUndo()) return;
    auto& command = m_commands[forward ? m_cursor : m_cursor - 1];
    QString referenceError;
    if (replayBlockedByReference(*command, forward, &referenceError)) {
        fail(referenceError);
        return;
    }
    if (command->organizationChange) {
        QPointer<LayerModel> model = command->layerModel;
        if (!model) {
            fail(QStringLiteral("Cannot replay the layer organisation edit because its layer list was removed. History has been retained."));
            return;
        }
        QPointer<UndoStack> alive(this);
        m_replaying = true;
        QString error;
        const auto& target = forward ? command->organizationAfter : command->organizationBefore;
        bool restored = false;
        try {
            restored = model->restoreOrganization(target, &error);
        } catch (const std::bad_alloc&) {
            error = QStringLiteral("Not enough memory to restore the layer organisation. Artwork and history were not changed.");
        } catch (const std::length_error&) {
            error = QStringLiteral("The layer organisation is too large to restore. Artwork and history were not changed.");
        }
        if (restored) {
            if (forward) ++m_cursor; else --m_cursor;
        }
        m_replaying = false;
        if (!alive) return;
        if (!restored) {
            fail(error.isEmpty()
                ? QStringLiteral("The layer organisation change could not be replayed. Artwork and history were not changed.")
                : error);
            return;
        }
        emit stackChanged();
        return;
    }
    if (command->layerDeletion) {
        QPointer<LayerModel> model = command->layerModel;
        QPointer<Layer> layer = command->layer;
        if (!model || !layer) {
            fail(QStringLiteral("Cannot replay the deleted layer because its layer or layer list was removed. History has been retained."));
            return;
        }
        QPointer<UndoStack> alive(this);
        m_replaying = true;
        if (forward) {
            if (command->ownsLayer) {
                m_replaying = false;
                fail(QStringLiteral("The deleted layer is already detached; history was not changed."));
                return;
            }
            const int row = model->rowOf(layer);
            if (row < 0) {
                m_replaying = false;
                fail(QStringLiteral("Cannot delete the layer again because it is no longer in the layer list. History has been retained."));
                return;
            }
            Layer* detached = model->takeLayer(row);
            if (!detached) {
                m_replaying = false;
                fail(QStringLiteral("Cannot delete the layer again because the layer list changed. History has been retained."));
                return;
            }
            command->layer = detached;
            command->layerRow = row;
            command->ownsLayer = true;
            ++m_cursor;
        } else {
            if (!command->ownsLayer) {
                m_replaying = false;
                fail(QStringLiteral("The deleted layer is already present; history was not changed."));
                return;
            }
            const int row = std::clamp(command->layerRow, 0, model->rowCount());
            if (!model->insertLayer(row, layer.data())) {
                m_replaying = false;
                fail(QStringLiteral("Cannot restore the deleted layer because the layer list changed. History has been retained."));
                return;
            }
            command->ownsLayer = false;
            command->layerRow = row;
            --m_cursor;
        }
        m_replaying = false;
        if (!alive) return;
        emit stackChanged();
        return;
    }
    if (command->layerInsertion) {
        QPointer<LayerModel> model = command->layerModel;
        QPointer<Layer> layer = command->layer;
        if (!model || !layer) {
            fail(QStringLiteral("Cannot replay history because its layer or layer list was removed. History has been retained."));
            return;
        }
        QPointer<UndoStack> alive(this);
        m_replaying = true;
        if (forward) {
            if (!command->ownsLayer) {
                m_replaying = false;
                fail(QStringLiteral("The imported layer is already present; history was not changed."));
                return;
            }
            int row = command->layerRow;
            if (layer->groupId() != 0) row = model->insertionRowForGroup(layer->groupId());
            row = std::clamp(row, 0, model->rowCount());
            if (!model->insertLayer(row, layer.data())) {
                m_replaying = false;
                fail(QStringLiteral("Cannot restore the imported layer because the layer list changed. History has been retained."));
                return;
            }
            command->ownsLayer = false;
            ++m_cursor;
        } else {
            if (command->ownsLayer) {
                m_replaying = false;
                fail(QStringLiteral("The imported layer is already detached; history was not changed."));
                return;
            }
            const int row = model->rowOf(layer);
            if (row < 0) {
                m_replaying = false;
                fail(QStringLiteral("Cannot undo the imported layer because it is no longer in the layer list. History has been retained."));
                return;
            }
            Layer* detached = model->takeLayer(row);
            if (detached != layer) {
                if (detached) model->insertLayer(row, detached);
                m_replaying = false;
                fail(QStringLiteral("The imported layer could not be detached because the layer list changed. History has been retained."));
                return;
            }
            command->ownsLayer = true;
            --m_cursor;
        }
        m_replaying = false;
        if (!alive) return;
        emit stackChanged();
        return;
    }
    if (!command->layer) { fail(QStringLiteral("Cannot replay history because its layer was removed. History has been retained.")); return; }
    // Keep the budget alive even if a synchronous notification destroys history.
    struct Staging {
        std::shared_ptr<DocumentMemoryBudget> budget;
        std::size_t bytes = 0;
        ~Staging() { if (budget) budget->release(DocumentMemoryBudget::Category::RestoreStaging, bytes); }
    } staging{command->budget};
    if (command->materialStroke) {
        m_replaying = true;
        QPointer<UndoStack> alive(this);
        QPointer<Layer> layer = command->layer;
        const auto& snapshots = forward ? command->materialAfter : command->materialBefore;
        const auto result = layer->materialTiles().restoreTiles(snapshots, false);
        if (result == material::MaterialTileStore::Result::Changed) {
            if (forward) ++m_cursor; else --m_cursor;
            for (const auto& snapshot : snapshots) {
                if (!layer) break;
                emit layer->artworkChanged(snapshot.tile.x, snapshot.tile.y);
                if (!alive) return;
            }
        }
        m_replaying = false;
        if (result != material::MaterialTileStore::Result::Changed) {
            fail(QStringLiteral("Material history replay could not be completed due to memory, tile or tracking limits. Artwork and history were not changed."));
            return;
        }
        emit stackChanged();
        return;
    }
    std::vector<SparseTileStore::TileSnapshot> decoded;
    const auto* snapshots = forward ? &command->after : &command->before;
    m_replaying = true;
    if (!command->compact.empty()) {
        const auto tile = command->layer->tiles().tileBytes();
        const auto count = command->compact.size();
        bool prepared = count <= std::numeric_limits<std::size_t>::max() / (2 * tile);
        const auto bytes = prepared ? count * 2 * tile : 0;
        if (prepared && staging.budget && !staging.budget->reserve(DocumentMemoryBudget::Category::RestoreStaging, bytes)) prepared = false;
        else if (prepared && staging.budget) staging.bytes = bytes;
        if (prepared) {
            try {
                decoded.reserve(count);
                auto& store = command->layer->tiles();
                for (const auto& item : command->compact) {
                    decoded.push_back({item.tile, history_codec::apply(item.record, store.tilePixels(item.tile), forward)});
                }
            } catch (const std::bad_alloc&) { prepared = false; }
              catch (const std::length_error&) { prepared = false; }
              catch (const std::invalid_argument&) { prepared = false; }
        }
        if (!prepared) {
            m_replaying = false;
            fail(QStringLiteral("History replay could not be prepared due to memory or incompatible tile state. Artwork and history were not changed."));
            return;
        }
        snapshots = &decoded;
    }
    QPointer<UndoStack> alive(this);
    if (!command->compact.empty()) {
        QPointer<Layer> layer = command->layer;
        const auto result = layer->tiles().restoreTiles(*snapshots, false);
        if (result == SparseTileStore::WriteResult::Changed) {
            if (forward) ++m_cursor; else --m_cursor;
            for (const auto& snapshot : *snapshots) {
                if (!layer) break;
                emit layer->artworkChanged(snapshot.tile.x, snapshot.tile.y);
                if (!alive) return;
            }
        }
        m_replaying = false;
        if (result != SparseTileStore::WriteResult::Changed) {
            fail(QStringLiteral("History replay could not be completed due to memory, tile or tracking limits. Artwork and history were not changed.")); return;
        }
        emit stackChanged();
        return;
    }
    if (command->layers.size() == 1) {
        // Single-layer replay keeps its original allocation-free shape.
        QPointer<Layer> layer = command->layers.front();
        if (!layer) {
            m_replaying = false;
            fail(QStringLiteral("Cannot replay history because its layer was removed. History has been retained."));
            return;
        }
        const auto result = layer->tiles().restoreTiles(*snapshots, false);
        if (result == SparseTileStore::WriteResult::Changed) {
            if (forward) ++m_cursor; else --m_cursor;
            for (const auto& snapshot : *snapshots) {
                emit layer->artworkChanged(snapshot.tile.x, snapshot.tile.y);
                if (!alive) return;
            }
        }
        m_replaying = false;
        if (result != SparseTileStore::WriteResult::Changed) {
            fail(QStringLiteral("History replay could not be completed due to memory, tile or tracking limits. Artwork and history were not changed.")); return;
        }
        emit stackChanged();
        return;
    }
    // Multi-layer commands group their snapshots per owning layer and restore
    // each layer independently. Relative positions and layer identity are
    // preserved because no layer is merged or reordered.
    QList<Layer*> owners;
    for (const auto& owner : command->layers) {
        if (!owner) {
            m_replaying = false;
            fail(QStringLiteral("Cannot replay history because a transformed layer was removed. History has been retained."));
            return;
        }
        owners.append(owner);
    }
    bool anyChanged = false;
    for (Layer* owner : owners) {
        std::vector<SparseTileStore::TileSnapshot> grouped;
        for (std::size_t i = 0; i < snapshots->size(); ++i) {
            const auto& ownerForTile = forward ? command->afterLayers[i] : command->beforeLayers[i];
            if (ownerForTile == owner) grouped.push_back((*snapshots)[i]);
        }
        if (grouped.empty()) continue;
        const auto result = owner->tiles().restoreTiles(grouped, false);
        if (result == SparseTileStore::WriteResult::Changed) {
            anyChanged = true;
            for (const auto& snapshot : grouped) {
                emit owner->artworkChanged(snapshot.tile.x, snapshot.tile.y);
                if (!alive) return;
            }
        } else if (result == SparseTileStore::WriteResult::Unchanged) {
            continue;
        } else {
            m_replaying = false;
            fail(QStringLiteral("History replay could not be completed due to memory, tile or tracking limits. Artwork and history were not changed."));
            return;
        }
    }
    m_replaying = false;
    if (!anyChanged) {
        fail(QStringLiteral("History replay could not be completed due to memory, tile or tracking limits. Artwork and history were not changed.")); return;
    }
    if (forward) ++m_cursor; else --m_cursor;
    emit stackChanged();
}
void UndoStack::clear()
{
    if (m_replaying) return;
    QPointer<UndoStack> alive(this);
    if (m_current && !cancelStroke()) return;
    if (!alive) return;
    m_commands.clear(); m_cursor = m_bytes = m_currentBytes = 0;
    emit stackChanged();
}
} // namespace komapaint
