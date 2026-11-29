#include <QtTest/QtTest>
#include "transform/TransformGeometry.h"

#include <cmath>

using namespace komapaint::transform;

namespace {
bool near(double a, double b, double eps = 1.0e-6) { return std::abs(a - b) <= eps; }
bool nearPoint(Point a, Point b, double eps = 1.0e-6)
{
    return near(a.x, b.x, eps) && near(a.y, b.y, eps);
}
}

class TestTransform : public QObject {
    Q_OBJECT
private slots:
    void identityAndTranslation();
    void scaleAndRotationAroundPivot();
    void pivotMoveKeepsMapping();
    void cornerDragKeepsOppositeCorner();
    void proportionalCornerDrag();
    void edgeDragOnlyChangesOneAxis();
    void rotationDragAndSnap();
    void numericPositionSizeAndReset();
    void flipsAreSignedScale();
    void inverseRoundTrip();
    void contentBoundsFollowRotation();
    void rotationHandleSitsAboveTopEdge();
};

void TestTransform::identityAndTranslation()
{
    TransformState s(Rect{10, 20, 100, 50});
    QVERIFY(s.isValid());
    QVERIFY(s.isIdentity());
    QCOMPARE(s.pivot().x, 60.0);
    QCOMPARE(s.pivot().y, 45.0);
    QVERIFY(s.matrix().isIdentity());

    s.setTranslation(7, -3);
    QVERIFY(!s.isIdentity());
    QVERIFY(nearPoint(s.mapPoint({10, 20}), {17, 17}));
    QVERIFY(nearPoint(s.mapVector({1, 0}), {1, 0}));
}

void TestTransform::scaleAndRotationAroundPivot()
{
    TransformState s(Rect{0, 0, 100, 100});
    s.setScale(2.0, 0.5);
    // The pivot (50,50) is the only fixed point of the scale.
    QVERIFY(nearPoint(s.mapPoint({50, 50}), {50, 50}));
    QVERIFY(nearPoint(s.mapPoint({0, 0}), {-50, 25}));
    QVERIFY(nearPoint(s.mapPoint({100, 100}), {150, 75}));

    s.setScale(1.0, 1.0);
    s.setRotationDegrees(90.0);
    QVERIFY(nearPoint(s.mapPoint({50, 50}), {50, 50}, 1.0e-9));
    QVERIFY(nearPoint(s.mapPoint({100, 50}), {50, 100}));
    QVERIFY(nearPoint(s.mapPoint({50, 0}), {100, 50}));
}

void TestTransform::pivotMoveKeepsMapping()
{
    TransformState s(Rect{0, 0, 100, 50});
    s.setRotationDegrees(30.0);
    s.setScale(1.7, 0.6);
    s.setTranslation(12, -8);
    const Point probe{23, 11};
    const Point before = s.mapPoint(probe);
    s.setPivotPreservingMapping({5, 5});
    QVERIFY(nearPoint(s.mapPoint(probe), before, 1.0e-9));
    QCOMPARE(s.pivot().x, 5.0);
    QCOMPARE(s.pivot().y, 5.0);
}

void TestTransform::cornerDragKeepsOppositeCorner()
{
    TransformState s(Rect{0, 0, 100, 80});
    s.setRotationDegrees(25.0);
    const Point anchor = s.mapPoint(s.source().bottomRight());
    const Point startPointer = s.mapPoint(s.source().topLeft());
    const TransformState out = TransformState::dragged(s, Handle::TopLeft,
                                                       startPointer,
                                                       {startPointer.x - 20, startPointer.y - 10});
    QVERIFY(nearPoint(out.mapPoint(out.source().bottomRight()), anchor, 1.0e-6));
    QVERIFY(std::abs(out.scaleX()) > 0.0);
    QVERIFY(std::abs(out.scaleY()) > 0.0);
}

void TestTransform::proportionalCornerDrag()
{
    TransformState s(Rect{0, 0, 100, 50});
    const Point startPointer = s.mapPoint(s.source().bottomRight());
    const Point anchor = s.mapPoint(s.source().topLeft());
    const TransformState free = TransformState::dragged(s, Handle::BottomRight,
                                                        startPointer,
                                                        {startPointer.x + 50, startPointer.y + 10});
    QVERIFY(std::abs(std::abs(free.scaleX()) - std::abs(free.scaleY())) > 0.01);
    DragModifiers mods;
    mods.proportional = true;
    const TransformState proportional = TransformState::dragged(s, Handle::BottomRight,
                                                                startPointer,
                                                                {startPointer.x + 50, startPointer.y + 10},
                                                                mods);
    QVERIFY(near(std::abs(proportional.scaleX()), std::abs(proportional.scaleY()), 1.0e-9));
    QVERIFY(nearPoint(proportional.mapPoint(proportional.source().topLeft()), anchor, 1.0e-6));
}

void TestTransform::edgeDragOnlyChangesOneAxis()
{
    TransformState s(Rect{0, 0, 100, 50});
    s.setRotationDegrees(40.0);
    const Point startPointer = s.edgeMidpoint(Handle::Right);
    const TransformState out = TransformState::dragged(s, Handle::Right,
                                                       startPointer,
                                                       {startPointer.x + 30, startPointer.y});
    QVERIFY(near(out.scaleY(), s.scaleY()));
    QVERIFY(std::abs(out.scaleX()) > std::abs(s.scaleX()));
}

void TestTransform::rotationDragAndSnap()
{
    TransformState s(Rect{0, 0, 100, 100});
    const Point pivot = s.mapPoint(s.pivot());
    const Point start{pivot.x + 50, pivot.y};
    const TransformState out = TransformState::dragged(s, Handle::Rotation, start,
                                                       {pivot.x, pivot.y + 50});
    QVERIFY(near(out.rotationDegrees(), 90.0, 1.0e-6));

    DragModifiers snap;
    snap.snapRotation = true;
    const TransformState snapped = TransformState::dragged(s, Handle::Rotation, start,
                                                           {pivot.x + 50, pivot.y + 13}, snap);
    QVERIFY(near(std::fmod(snapped.rotationDegrees(), 15.0), 0.0, 1.0e-9));
}

void TestTransform::numericPositionSizeAndReset()
{
    TransformState s(Rect{10, 20, 100, 50});
    s.setBoxPosition({0, 0});
    QVERIFY(nearPoint(s.mapPoint(s.source().topLeft()), {0, 0}));
    s.setBoxSize(200, 25);
    QVERIFY(nearPoint(s.mapPoint(s.source().topLeft()), {0, 0}));
    QVERIFY(near(std::abs(s.scaleX()), 2.0));
    QVERIFY(near(std::abs(s.scaleY()), 0.5));
    s.setRotationDegrees(33);
    s.setTranslation(8, 9);
    s.reset();
    QVERIFY(s.isIdentity());
    QVERIFY(nearPoint(s.pivot(), s.source().centre()));
}

void TestTransform::flipsAreSignedScale()
{
    TransformState s(Rect{0, 0, 100, 100});
    s.flipHorizontal();
    QCOMPARE(s.scaleX(), -1.0);
    QVERIFY(nearPoint(s.mapPoint({0, 50}), {100, 50}));
    QVERIFY(nearPoint(s.mapPoint({50, 50}), {50, 50}));
    s.flipVertical();
    QVERIFY(nearPoint(s.mapPoint({50, 0}), {50, 100}));
}

void TestTransform::inverseRoundTrip()
{
    TransformState s(Rect{-20, 40, 333, 77});
    s.setRotationDegrees(-71.5);
    s.setScale(2.3, -1.4);
    s.setTranslation(11.5, -27.25);
    for (Point p : {Point{0, 0}, Point{-20, 40}, Point{313, 117}, Point{123.25, -9.75}}) {
        QVERIFY(nearPoint(s.inverseMapPoint(s.mapPoint(p)), p, 1.0e-6));
    }
}

void TestTransform::contentBoundsFollowRotation()
{
    TransformState s(Rect{0, 0, 100, 50});
    Rect b = s.contentBounds();
    QVERIFY(near(b.width, 100));
    QVERIFY(near(b.height, 50));
    s.setRotationDegrees(90.0);
    b = s.contentBounds();
    QVERIFY(near(b.width, 50, 1.0e-6));
    QVERIFY(near(b.height, 100, 1.0e-6));
    QVERIFY(near(b.centre().x, s.mapPoint(s.pivot()).x));
}

void TestTransform::rotationHandleSitsAboveTopEdge()
{
    TransformState s(Rect{0, 0, 100, 50});
    const Point handle = s.rotationHandle(20.0);
    QVERIFY(near(handle.x, 50.0));
    QVERIFY(near(handle.y, -20.0));
    s.setRotationDegrees(90.0);
    const Point rotated = s.rotationHandle(20.0);
    // After a 90 degree rotation the local up direction points to the right.
    QVERIFY(near(rotated.x, 95.0));
    QVERIFY(near(rotated.y, 25.0));
}

QTEST_APPLESS_MAIN(TestTransform)
#include "TestTransform.moc"
