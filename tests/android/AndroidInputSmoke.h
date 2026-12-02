#pragma once
#include <QString>
class QQuickWindow;
namespace komapaint {
class CanvasViewport;
// Emulator-only fixture; an empty string means all checks passed.
QString verifyAndroidMotionHistory(QQuickWindow* window, CanvasViewport* canvas);
}
