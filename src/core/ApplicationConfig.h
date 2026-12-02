#pragma once

#include "Version.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVersionNumber>

#include <QtGlobal>

namespace komapaint {

// ApplicationConfig exposes immutable metadata about this KomaPaint build
// (name, version, paths, etc.) to QML and to C++ code. It is instantiated
// once and exposed as a context property.

class ApplicationConfig : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString name           READ name           CONSTANT)
    Q_PROPERTY(QString organization   READ organization   CONSTANT)
    Q_PROPERTY(QString version        READ version        CONSTANT)
    Q_PROPERTY(QString versionDisplay READ versionDisplay CONSTANT)
    Q_PROPERTY(QString copyrightYear  READ copyrightYear  CONSTANT)
    Q_PROPERTY(bool    alphaBuild     READ isAlphaBuild   CONSTANT)
    // Platform facts for the adaptive shell. These are diagnostics and layout
    // hints, never a user-facing graphics API or capability selector.
    Q_PROPERTY(bool    isWindows      READ isWindows      CONSTANT)
    Q_PROPERTY(bool    isMacOS        READ isMacOS        CONSTANT)
    Q_PROPERTY(bool    isAndroid      READ isAndroid      CONSTANT)
    Q_PROPERTY(bool    isLinux        READ isLinux        CONSTANT)
    Q_PROPERTY(bool    isMobile       READ isMobile       CONSTANT)
    Q_PROPERTY(bool    compactUi      READ compactUi      CONSTANT)

public:
    explicit ApplicationConfig(QObject* parent = nullptr);

    QString name() const { return QStringLiteral(KOMAPAINT_PRETTY_NAME); }
    QString organization() const { return QStringLiteral(KOMAPAINT_ORGANIZATION); }
    QString version() const { return QStringLiteral(KOMAPAINT_VERSION_STRING); }
    QString versionDisplay() const;
    QString copyrightYear() const { return QStringLiteral("2026"); }
    bool    isAlphaBuild() const { return true; }

#if defined(Q_OS_WIN)
    bool isWindows() const { return true; }
#else
    bool isWindows() const { return false; }
#endif
#if defined(Q_OS_MACOS)
    bool isMacOS() const { return true; }
#else
    bool isMacOS() const { return false; }
#endif
#if defined(Q_OS_ANDROID)
    bool isAndroid() const { return true; }
#else
    bool isAndroid() const { return false; }
#endif
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    bool isLinux() const { return true; }
#else
    bool isLinux() const { return false; }
#endif
    bool isMobile() const { return isAndroid(); }
    bool compactUi() const;

    static QVersionNumber versionNumber();

    // Observe window presses without accepting or redirecting them. Used only
    // to dismiss the optional menu overlay; drawing keeps its original event.
    Q_INVOKABLE void watchMenuWindow(QObject* window);
    Q_INVOKABLE void setMenuPressObservationEnabled(bool enabled) { m_observeMenuPress = enabled; }

signals:
    void menuWindowPressed(qreal x, qreal y);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QPointer<QObject> m_menuWindow;
    bool m_observeMenuPress = false;
};

}  // namespace komapaint
