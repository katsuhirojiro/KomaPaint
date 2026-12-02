#include "ApplicationConfig.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QScreen>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QVersionNumber>
#include <QWindow>

namespace komapaint {

ApplicationConfig::ApplicationConfig(QObject* parent) : QObject(parent) {}

QString ApplicationConfig::versionDisplay() const
{
    // e.g. "KomaPaint 0.1.0 (Alpha)"
    return QStringLiteral("%1 %2%3")
        .arg(KOMAPAINT_PRETTY_NAME, KOMAPAINT_VERSION_STRING,
             isAlphaBuild() ? QStringLiteral(" (Alpha)") : QString());
}

bool ApplicationConfig::compactUi() const
{
    // Mobile shells are always compact. Desktop keeps its full window layout
    // unless the primary screen is genuinely too narrow for it.
    if (isMobile()) return true;
    const QScreen* screen = QGuiApplication::primaryScreen();
    return screen && screen->availableGeometry().width() < 900;
}

void ApplicationConfig::watchMenuWindow(QObject* window)
{
    auto* target = qobject_cast<QWindow*>(window);
    if (m_menuWindow == target) return;
    if (m_menuWindow) m_menuWindow->removeEventFilter(this);
    m_menuWindow = target;
    if (m_menuWindow) m_menuWindow->installEventFilter(this);
}

bool ApplicationConfig::eventFilter(QObject* watched, QEvent* event)
{
    if (m_observeMenuPress && watched == m_menuWindow && event) {
        QPointF position;
        bool press = true;
        switch (event->type()) {
        case QEvent::MouseButtonPress:
            position = static_cast<QMouseEvent*>(event)->position();
            break;
        case QEvent::TabletPress:
            position = static_cast<QTabletEvent*>(event)->position();
            break;
        case QEvent::TouchBegin: {
            const auto* touch = static_cast<QTouchEvent*>(event);
            if (touch->points().isEmpty()) { press = false; break; }
            position = touch->points().front().position();
            break;
        }
        default:
            press = false;
            break;
        }
        if (press) emit menuWindowPressed(position.x(), position.y());
    }
    // Never consume, synthesize or alter the input event.
    return QObject::eventFilter(watched, event);
}

QVersionNumber ApplicationConfig::versionNumber()
{
    return QVersionNumber(KOMAPAINT_VERSION_MAJOR,
                          KOMAPAINT_VERSION_MINOR,
                          KOMAPAINT_VERSION_PATCH);
}

}  // namespace komapaint
