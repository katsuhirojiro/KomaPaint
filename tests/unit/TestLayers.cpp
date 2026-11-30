#include <QtTest/QtTest>

#include "layers/LayerModel.h"
#include "layers/Layer.h"
#include "layers/LayerTreeModel.h"
#include "layers/ReferencePolicy.h"
#include <QSignalSpy>

using namespace komapaint;

class TestLayers : public QObject
{
    Q_OBJECT
private slots:
    void startsWithOneLayer();
    void addLayer();
    void removeLayerPreservesOne();
    void activeLayerClamps();
    void sharesDocumentBudget();
    void removeDuringArtworkCallback();
    void thumbnailsFollowIndividualLayerPixels();
    void movingAndRemovingPreservesActiveLayer();
    void removingSelectedLayerNotifiesEvenWhenIndexUnchanged();
    void childIndexesHaveNoRows();
    void foldersNestAndVisibilityFollowsAncestors();
    void folderReferencePropagatesAndProtectsLayers();
    void deletingFolderReparentsWithoutDeletingArtwork();
    void movingFoldersRejectsCyclesAndKeepsDescendants();
    void folderDepthHasNoFixedLimit();
    void organizationRejectsNonContiguousMembership();
    void emptyNestedFolderInsertsInsideAncestorBlock();
    void leavingReferenceFolderKeepsProtectionAtEveryLevel();
    void reorderingNestedFoldersKeepsFlatOrderValid();
    void movingFolderUnderEmptyNestedParentStaysInsideAncestorBlock();
    void referenceResolverScopesAndExclusions();
};

void TestLayers::startsWithOneLayer()
{
    LayerModel model;
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.activeLayerIndex(), 0);
}

void TestLayers::addLayer()
{
    LayerModel model;
    model.addLayer();
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(model.layerAt(1) != nullptr);
}

void TestLayers::removeLayerPreservesOne()
{
    LayerModel model;
    model.addLayer();
    model.removeLayer(1);
    QCOMPARE(model.rowCount(), 1);
    model.removeLayer(0);  // should refuse, must always have >= 1 layer
    QCOMPARE(model.rowCount(), 1);
}

void TestLayers::activeLayerClamps()
{
    LayerModel model;
    model.addLayer(); model.addLayer();
    model.setActiveLayerIndex(2);
    model.removeLayer(2);
    QCOMPARE(model.activeLayerIndex(), 1);
}

void TestLayers::movingAndRemovingPreservesActiveLayer()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    model.setActiveLayerIndex(1);
    Layer* selected = model.layerAt(1);
    model.moveLayer(1, 2);
    QCOMPARE(model.activeLayerIndex(), 2);
    QCOMPARE(model.layerAt(model.activeLayerIndex()), selected);
    model.moveLayer(0, 2);
    QCOMPARE(model.activeLayerIndex(), 1);
    QCOMPARE(model.layerAt(model.activeLayerIndex()), selected);
    model.removeLayer(0);
    QCOMPARE(model.activeLayerIndex(), 0);
    QCOMPARE(model.layerAt(model.activeLayerIndex()), selected);
    for (int i = 0; i < model.rowCount(); ++i) QCOMPARE(model.layerAt(i)->index(), i);
}

void TestLayers::removingSelectedLayerNotifiesEvenWhenIndexUnchanged()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    model.setActiveLayerIndex(1);
    Layer* replacement = model.layerAt(2);
    QSignalSpy changed(&model, &LayerModel::activeLayerIndexChanged);
    model.removeLayer(1);
    QCOMPARE(model.activeLayerIndex(), 1);
    QCOMPARE(model.layerAt(1), replacement);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.takeFirst().at(0).toInt(), 1);
}

void TestLayers::childIndexesHaveNoRows()
{
    LayerModel model;
    QCOMPARE(model.rowCount(model.index(0, 0)), 0);
    QVERIFY(!model.index(0, 0, model.index(0, 0)).isValid());
}

void TestLayers::sharesDocumentBudget()
{
    LayerModel model;
    model.addLayer();
    auto budget = model.documentBudget();
    const auto tile = model.layerAt(0)->tiles().tileBytes();
    QVERIFY(budget->setLimit(2 * tile));
    QVERIFY(model.layerAt(0)->tiles().documentBudget() == budget);
    QVERIFY(model.layerAt(1)->tiles().documentBudget() == budget);
    QCOMPARE(model.layerAt(0)->tiles().setPixel({0, 0}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(model.layerAt(1)->tiles().setPixel({0, 0}, 0xffabcdefU), SparseTileStore::WriteResult::Changed);
    QCOMPARE(budget->artworkBytes(), 2 * tile);
    QCOMPARE(model.layerAt(1)->tiles().setPixel({256, 0}, 0xff000000U), SparseTileStore::WriteResult::DocumentMemoryLimit);
    model.removeLayer(1);
    QCOMPARE(budget->artworkBytes(), tile);
    QCOMPARE(model.layerAt(0)->tiles().setPixel({256, 0}, 0xff000000U), SparseTileStore::WriteResult::Changed);
}


void TestLayers::removeDuringArtworkCallback()
{
    LayerModel model;
    model.addLayer();
    auto* layer = model.layerAt(1);
    int attempts = 0;
    connect(layer, &Layer::artworkChanged, &model, [&] {
        ++attempts;
        model.removeLayer(1);
    });
    QCOMPARE(layer->tiles().setPixel({1, 1}, 0x80402010U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(attempts, 1);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(layer->tiles().pixel({1, 1}).value(), 0x80402010U);
    layer->tiles().beginBatch();
    QCOMPARE(layer->tiles().setPixel({257, 1}, 0xff123456U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(layer->tiles().setPixel({513, 1}, 0x80800000U), SparseTileStore::WriteResult::Changed);
    layer->tiles().endBatch();
    QCOMPARE(attempts, 3);
    QCOMPARE(model.rowCount(), 2);
    model.removeLayer(1);
    QCOMPARE(model.rowCount(), 1);
}

void TestLayers::thumbnailsFollowIndividualLayerPixels()
{
    LayerModel model;
    model.addLayer();
    auto* first = model.layerAt(0);
    auto* second = model.layerAt(1);
    QVERIFY(first->tiles().resizeEmpty(32, 32));
    QVERIFY(second->tiles().resizeEmpty(32, 32));
    QCOMPARE(first->tiles().setPixel({8, 8}, 0xffff0000U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(second->tiles().setPixel({8, 8}, 0xff0000ffU), SparseTileStore::WriteResult::Changed);
    const auto a = first->thumbnailPixels(32);
    const auto b = second->thumbnailPixels(32);
    QCOMPARE(a.size(), 1024);
    QCOMPARE(b.size(), 1024);
    QCOMPARE(a.at(8 * 32 + 8).toUInt(), 0xffff0000U);
    QCOMPARE(b.at(8 * 32 + 8).toUInt(), 0xff0000ffU);
    QCOMPARE(a.at(0).toUInt(), 0U);
    first->setVisible(false);
    QCOMPARE(first->thumbnailPixels(32), a); // visibility changes presentation, not artwork
    QCOMPARE(first->tiles().setPixel({8, 8}, 0U), SparseTileStore::WriteResult::Changed);
    QCOMPARE(first->thumbnailPixels(32).at(8 * 32 + 8).toUInt(), 0U);
    QCOMPARE(first->thumbnailPixels(-1).size(), 16 * 16);
    QCOMPARE(first->thumbnailPixels(1000).size(), 64 * 64);
}

void TestLayers::foldersNestAndVisibilityFollowsAncestors()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    QCOMPARE(model.rowCount(), 3);
    const quint64 outer = model.addGroup(QStringLiteral("Outer"), 0);
    const quint64 inner = model.addGroup(QStringLiteral("Inner"), outer);
    QVERIFY(outer != 0 && inner != 0 && outer != inner);
    QCOMPARE(model.groupDepth(inner), 2);
    Layer* moved = model.layerAt(2);
    model.setLayerGroup(model.rowOf(moved), inner);
    const int movedRow = model.rowOf(moved);
    QCOMPARE(moved->groupId(), inner);
    QVERIFY(model.isLayerEffectivelyVisible(movedRow));
    model.setGroupVisible(outer, false);
    QVERIFY(!model.isLayerEffectivelyVisible(movedRow));
    QVERIFY(moved->isVisible());
    model.setGroupVisible(outer, true);
    QVERIFY(model.isLayerEffectivelyVisible(movedRow));
    // The tree shows both headers and indents the nested layer.
    QVERIFY(model.layerTree() != nullptr);
    QVERIFY(model.layerTree()->rowCount() >= 3);
}

void TestLayers::folderReferencePropagatesAndProtectsLayers()
{
    LayerModel model;
    model.addLayer();
    const quint64 folder = model.addGroup(QStringLiteral("Ink"), 0);
    Layer* ink = model.layerAt(1);
    model.setLayerGroup(model.rowOf(ink), folder);
    int targetRow = model.rowOf(ink);
    QVERIFY(targetRow >= 0);
    model.setGroupReference(folder, true);
    QVERIFY(model.isLayerEffectivelyReference(targetRow));
    QVERIFY(!model.isLayerEditable(targetRow));
    QVERIFY(!model.canRemoveLayer(targetRow));
    QSignalSpy rejected(&model, &LayerModel::operationRejected);
    const int count = model.rowCount();
    model.removeLayer(targetRow);
    QCOMPARE(model.rowCount(), count);
    QCOMPARE(rejected.count(), 1);
    QVERIFY(model.isLayerEffectivelyReference(targetRow));
    QVERIFY(!model.canRemoveGroup(folder));
    // Explicitly clearing the folder's status is the only way to release the
    // inherited protection; the layer's own flag was never set.
    model.setGroupReference(folder, false);
    QVERIFY(!model.isLayerEffectivelyReference(targetRow));
    QVERIFY(!model.layerAt(targetRow)->isReference());
    QVERIFY(model.canRemoveLayer(targetRow));
    // A layer's own flag is likewise explicit and survives folder changes.
    model.setLayerReference(targetRow, true);
    QVERIFY(model.isLayerEffectivelyReference(targetRow));
    model.setLayerGroup(model.rowOf(ink), 0);
    QVERIFY(model.isLayerEffectivelyReference(model.rowOf(ink)));
    model.setLayerReference(model.rowOf(ink), false);
    QVERIFY(!model.isLayerEffectivelyReference(model.rowOf(ink)));
}

void TestLayers::deletingFolderReparentsWithoutDeletingArtwork()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    const quint64 outer = model.addGroup(QStringLiteral("Outer"), 0);
    const quint64 inner = model.addGroup(QStringLiteral("Inner"), outer);
    Layer* movedLayer = model.layerAt(1);
    model.setLayerGroup(model.rowOf(movedLayer), inner);
    QVERIFY(model.rowOf(movedLayer) >= 0);
    model.removeGroup(outer);
    QCOMPARE(model.groups().size(), 1);
    QCOMPARE(model.groupById(inner)->parentId, quint64{0});
    QCOMPARE(model.rowOf(movedLayer) >= 0, true);
    QCOMPARE(movedLayer->groupId(), inner);
}

void TestLayers::movingFoldersRejectsCyclesAndKeepsDescendants()
{
    LayerModel model;
    model.addLayer();
    const quint64 a = model.addGroup(QStringLiteral("A"), 0);
    const quint64 b = model.addGroup(QStringLiteral("B"), a);
    const quint64 c = model.addGroup(QStringLiteral("C"), b);
    QSignalSpy rejected(&model, &LayerModel::operationRejected);
    QVERIFY(!model.canMoveGroup(a, a));
    QVERIFY(!model.canMoveGroup(a, c));
    QVERIFY(model.canMoveGroup(c, a));
    QVERIFY(!model.canMoveGroup(c, b));
    model.setGroupParent(a, c);
    QCOMPARE(rejected.count(), 1);
    QCOMPARE(model.groupById(a)->parentId, quint64{0});
    model.setGroupParent(c, 0);
    QCOMPARE(model.groupById(c)->parentId, quint64{0});
    QVERIFY(!model.canMoveGroup(c, 0));
    QVERIFY(model.canMoveGroup(c, b));
    QCOMPARE(model.groupDepth(b), 2);
}

void TestLayers::folderDepthHasNoFixedLimit()
{
    LayerModel model;
    quint64 parent = 0;
    for (int i = 0; i < 200; ++i)
        parent = model.addGroup(QStringLiteral("Depth %1").arg(i), parent);
    QCOMPARE(model.groupDepth(parent), 200);
    QVERIFY(model.groupById(parent) != nullptr);
    QVERIFY(model.organizationValid());
}

void TestLayers::organizationRejectsNonContiguousMembership()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    const quint64 folder = model.addGroup(QStringLiteral("Folder"), 0);
    QVector<LayerGroup> groups;
    groups.push_back(LayerGroup{folder, 0, QStringLiteral("Folder"), true, false, 0});
    QVector<quint64> assignment(model.rowCount(), 0);
    assignment[0] = folder;
    assignment[2] = folder;
    QString error;
    QVERIFY(!model.setOrganization(groups, assignment, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(model.groups().size(), 1); // unchanged
    QVERIFY(model.layerAt(0)->groupId() != folder || model.layerAt(2)->groupId() != folder);
    // A contiguous assignment is accepted.
    assignment[2] = 0;
    QVERIFY(model.setOrganization(groups, assignment, &error));
    QCOMPARE(model.layerAt(0)->groupId(), folder);
    QCOMPARE(model.layerAt(1)->groupId(), quint64{0});
}

void TestLayers::emptyNestedFolderInsertsInsideAncestorBlock()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    model.addLayer();
    const quint64 outer = model.addGroup(QStringLiteral("Outer"), 0);
    const quint64 inner = model.addGroup(QStringLiteral("Inner"), outer);

    // Put one layer in Outer so it has a block; Inner is still empty.
    Layer* first = model.layerAt(0);
    model.setLayerGroup(model.rowOf(first), outer);
    QVERIFY(model.organizationValid());

    const int expected = model.insertionRowForGroup(inner);
    QCOMPARE(expected, model.lastLayerRowInGroup(outer) + 1);

    // Moving a root layer into the empty nested folder must land inside Outer's
    // block, not at the end of the whole stack.
    Layer* second = model.layerAt(1);
    QVERIFY(second != first);
    model.setLayerGroup(model.rowOf(second), inner);
    QCOMPARE(second->groupId(), inner);
    QCOMPARE(model.rowOf(second), model.firstLayerRowInGroup(inner));
    QVERIFY(model.firstLayerRowInGroup(inner) >= model.firstLayerRowInGroup(outer));
    QVERIFY(model.lastLayerRowInGroup(inner) <= model.lastLayerRowInGroup(outer));
    QVERIFY(model.organizationValid());

    // The same insertion row is used when adding a layer while Inner is active.
    model.setActiveGroupId(inner);
    const int before = model.rowCount();
    const int insertRow = model.insertionRowForGroup(inner);
    model.addLayer();
    QCOMPARE(model.rowCount(), before + 1);
    Layer* added = model.layerAt(insertRow);
    QVERIFY(added);
    QCOMPARE(added->groupId(), inner);
    QVERIFY(model.organizationValid());
}

void TestLayers::leavingReferenceFolderKeepsProtectionAtEveryLevel()
{
    LayerModel model;
    model.addLayer();
    const quint64 outer = model.addGroup(QStringLiteral("Outer"), 0);
    const quint64 inner = model.addGroup(QStringLiteral("Inner"), outer);
    Layer* layer = model.layerAt(0);
    model.setLayerGroup(model.rowOf(layer), inner);
    model.setGroupReference(outer, true);
    QVERIFY(model.isLayerEffectivelyReference(model.rowOf(layer)));

    // Leaving the inner folder directly makes the layer explicitly protected.
    model.setLayerGroup(model.rowOf(layer), 0);
    QVERIFY(layer->isReference());
    QVERIFY(model.isLayerEffectivelyReference(model.rowOf(layer)));
    QVERIFY(!model.canRemoveLayer(model.rowOf(layer)));

    // Moving the nested folder out of the reference ancestor makes the folder
    // explicitly protected, so its layer stays protected after Outer is turned
    // off. Only an explicit change to Inner may release it.
    model.setLayerGroup(model.rowOf(layer), inner);
    QVERIFY(model.canMoveGroup(inner, 0));
    model.setGroupParent(inner, 0);
    QVERIFY(model.groupById(inner)->isReference);
    model.setGroupReference(outer, false);
    QVERIFY(model.isLayerEffectivelyReference(model.rowOf(layer)));
    QVERIFY(!model.isLayerEditable(model.rowOf(layer)));
    model.setGroupReference(inner, false);
    QVERIFY(!model.isLayerEffectivelyReference(model.rowOf(layer)) || layer->isReference());
    if (layer->isReference()) model.setLayerReference(model.rowOf(layer), false);
    QVERIFY(!model.isLayerEffectivelyReference(model.rowOf(layer)));
    QVERIFY(model.isLayerEditable(model.rowOf(layer)));
}

void TestLayers::reorderingNestedFoldersKeepsFlatOrderValid()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    model.addLayer();
    const quint64 a = model.addGroup(QStringLiteral("A"), 0);
    const quint64 b = model.addGroup(QStringLiteral("B"), a);
    const quint64 c = model.addGroup(QStringLiteral("C"), 0);
    Layer* l0 = model.layerAt(0);
    Layer* l1 = model.layerAt(1);
    Layer* l2 = model.layerAt(2);
    model.setLayerGroup(model.rowOf(l0), b);
    model.setLayerGroup(model.rowOf(l1), c);
    model.setLayerGroup(model.rowOf(l2), a);
    QVERIFY(model.organizationValid());

    // Move the whole nested folder to the root and back again; descendants stay
    // together and the flat order remains saveable.
    QVERIFY(model.canMoveGroup(b, 0));
    model.setGroupParent(b, 0);
    QCOMPARE(model.groupById(b)->parentId, quint64{0});
    QVERIFY(model.organizationValid());
    QCOMPARE(model.rowOf(l0), model.firstLayerRowInGroup(b));

    QVERIFY(model.canMoveGroup(b, a));
    model.setGroupParent(b, a);
    QCOMPARE(model.groupById(b)->parentId, a);
    QVERIFY(model.organizationValid());
    QVERIFY(model.firstLayerRowInGroup(b) <= model.rowOf(l0));
    QVERIFY(model.lastLayerRowInGroup(a) >= model.rowOf(l0));
}

void TestLayers::movingFolderUnderEmptyNestedParentStaysInsideAncestorBlock()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    model.addLayer();
    model.addLayer();
    model.addLayer();
    const quint64 a = model.addGroup(QStringLiteral("A"), 0);
    const quint64 emptyChild = model.addGroup(QStringLiteral("Empty child"), a);
    const quint64 c = model.addGroup(QStringLiteral("C"), 0);
    Layer* aLayer = model.layerAt(0);
    Layer* cLayer = model.layerAt(4);
    model.setLayerGroup(model.rowOf(aLayer), a);
    model.setLayerGroup(model.rowOf(cLayer), c);
    // Put a root layer after C so the old "append at the end" behaviour would
    // separate C from A's block.
    model.setActiveGroupId(0);
    model.addLayer();
    QVERIFY(model.organizationValid());
    QCOMPARE(model.groupLayerCount(emptyChild), 0);

    // The moved folder must join A's block because its new parent lives inside
    // A, even though that parent has no layers of its own yet.
    QVERIFY(model.canMoveGroup(c, emptyChild));
    model.setGroupParent(c, emptyChild);
    QCOMPARE(model.groupById(c)->parentId, emptyChild);
    QVERIFY(model.organizationValid());
    QVERIFY(model.firstLayerRowInGroup(c) >= model.firstLayerRowInGroup(a));
    QVERIFY(model.lastLayerRowInGroup(c) <= model.lastLayerRowInGroup(a));

    // And back out to the root without corrupting the remaining blocks.
    QVERIFY(model.canMoveGroup(c, 0));
    model.setGroupParent(c, 0);
    QCOMPARE(model.groupById(c)->parentId, quint64{0});
    QVERIFY(model.organizationValid());
}

void TestLayers::referenceResolverScopesAndExclusions()
{
    LayerModel model;
    model.addLayer();
    model.addLayer();
    const quint64 folder = model.addGroup(QStringLiteral("Reference"), 0);
    Layer* folderLayer = model.layerAt(1);
    model.setLayerGroup(model.rowOf(folderLayer), folder);
    Layer* hiddenLayer = model.layerAt(model.rowOf(folderLayer) == 0 ? 2 : 0);
    hiddenLayer->setVisible(false);
    hiddenLayer->setColorLabel(3);

    ReferencePolicy visible;
    visible.scope = ReferenceScope::AllVisible;
    auto resolved = ReferenceResolver::resolve(model, visible);
    QVERIFY(resolved.ok());
    QCOMPARE(resolved.layerRows.size(), 2);
    QVERIFY(!resolved.layerRows.contains(model.rowOf(hiddenLayer)));

    ReferencePolicy includeHidden = visible;
    includeHidden.includeHidden = true;
    resolved = ReferenceResolver::resolve(model, includeHidden);
    QCOMPARE(resolved.layerRows.size(), 3);

    ReferencePolicy current;
    current.scope = ReferenceScope::CurrentLayer;
    model.setActiveLayerIndex(model.rowOf(folderLayer));
    resolved = ReferenceResolver::resolve(model, current);
    QCOMPARE(resolved.layerRows, QVector<int>{model.rowOf(folderLayer)});

    ReferencePolicy selected;
    selected.scope = ReferenceScope::SelectedLayers;
    selected.selectedRows = {model.rowOf(hiddenLayer)};
    selected.includeHidden = true;
    resolved = ReferenceResolver::resolve(model, selected);
    QCOMPARE(resolved.layerRows, QVector<int>{model.rowOf(hiddenLayer)});
    selected.selectedRows.clear();
    QVERIFY(!ReferenceResolver::resolve(model, selected).ok());

    ReferencePolicy labels;
    labels.scope = ReferenceScope::ColorLabels;
    labels.includeHidden = true;
    labels.labelMask = 1u << 3;
    resolved = ReferenceResolver::resolve(model, labels);
    QCOMPARE(resolved.layerRows, QVector<int>{model.rowOf(hiddenLayer)});

    ReferencePolicy folderPolicy;
    folderPolicy.scope = ReferenceScope::ReferenceFolder;
    folderPolicy.referenceFolderIds = {folder};
    resolved = ReferenceResolver::resolve(model, folderPolicy);
    QCOMPARE(resolved.layerRows, QVector<int>{model.rowOf(folderLayer)});
    folderPolicy.excludedRows = {model.rowOf(folderLayer)};
    QVERIFY(ReferenceResolver::resolve(model, folderPolicy).layerRows.isEmpty());

    ReferencePolicy referenceLayers;
    referenceLayers.scope = ReferenceScope::ReferenceLayers;
    model.setGroupReference(folder, true);
    resolved = ReferenceResolver::resolve(model, referenceLayers);
    QCOMPARE(resolved.layerRows, QVector<int>{model.rowOf(folderLayer)});
    referenceLayers.excludeEditingLayer = true;
    model.setActiveLayerIndex(model.rowOf(folderLayer));
    QVERIFY(ReferenceResolver::resolve(model, referenceLayers).layerRows.isEmpty());
    referenceLayers.excludeEditingLayer = false;
    referenceLayers.excludedGroupIds = {folder};
    QVERIFY(ReferenceResolver::resolve(model, referenceLayers).layerRows.isEmpty());
}

QTEST_APPLESS_MAIN(TestLayers)
#include "TestLayers.moc"
