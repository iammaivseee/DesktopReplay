#pragma once

#include <QAbstractNativeEventFilter>
#include <QList>
#include <QObject>
#include <QString>
#include <QSet>

namespace dr {

// Registers system-wide hotkeys on Windows (RegisterHotKey) and reports them
// through activated(). On other platforms registration fails, so the
// window-scoped QML shortcuts remain the only fallback.
class GlobalHotkey : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    explicit GlobalHotkey(QObject* parent = nullptr);
    ~GlobalHotkey() override;

    // Returns false when the chord is invalid or no system-wide mechanism
    // (RegisterHotKey or the fallback keyboard hook) could be installed.
    bool registerHotkey(int id, const QString& sequence, bool allowFallback = true);
    static QString normalizedSequence(const QString& sequence);
    QString lastError() const { return m_lastError; }
    bool isActive(int id) const;
    void unregisterAll();

    // Called by the low-level keyboard hook on Windows. Public only so the
    // file-local hook procedure can reach it.
    void handleHookKey(unsigned int virtualKey, bool down);

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

signals:
    void activated(int id);

private:
    struct HookBinding {
        int id = 0;
        unsigned int virtualKey = 0;
        unsigned int modifiers = 0;
    };

    void installHookFallback();

    QList<int> m_registeredIds;
    QList<HookBinding> m_hookBindings;
    void* m_keyboardHook = nullptr;
    QSet<unsigned int> m_pressedKeys;
    QString m_lastError;
    quint64 m_generation = 0;
};

}  // namespace dr
