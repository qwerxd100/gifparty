#pragma once
#include <QKeySequence>
#include <QString>

// System-wide keys. Only Windows lets a program take them; on Linux the compositor runs
// "gifparty --play <link>" instead, which hands the link to the running window.
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QHash>
#include <functional>
#include <qt_windows.h>

class Hotkeys : QAbstractNativeEventFilter {
public:
    static constexpr bool Supported = true;
    Hotkeys() { qApp->installNativeEventFilter(this); }
    ~Hotkeys() { clear(); }

    bool add(const QString &keys, std::function<void()> action) {
        const QKeySequence seq(keys, QKeySequence::PortableText);
        if (seq.count() != 1) return false;
        const int key = seq[0].key();
        const auto mods = seq[0].keyboardModifiers();
        UINT vk = 0;
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) vk = UINT(key);
        else if (key >= Qt::Key_F1 && key <= Qt::Key_F24) vk = VK_F1 + UINT(key - Qt::Key_F1);
        else if (key == Qt::Key_Backspace) vk = VK_BACK;
        else if (key > 0x7f && key < 0x10000) { // Й and the like: a key of another installed layout
            HKL all[16];
            for (int n = GetKeyboardLayoutList(16, all); !vk && n > 0;)
                if (const SHORT k = VkKeyScanExW(WCHAR(key), all[--n]); k != -1) vk = LOBYTE(k);
        }
        const bool plainLetter = vk && !(key >= Qt::Key_F1 && key <= Qt::Key_F24) && !(mods & ~Qt::ShiftModifier);
        if (!vk || plainLetter) return false; // a bare letter would stop working everywhere else
        const UINT m = MOD_NOREPEAT | (mods & Qt::ControlModifier ? MOD_CONTROL : 0) | (mods & Qt::ShiftModifier ? MOD_SHIFT : 0)
                     | (mods & Qt::AltModifier ? MOD_ALT : 0) | (mods & Qt::MetaModifier ? MOD_WIN : 0);
        if (!RegisterHotKey(nullptr, next, m, vk)) return false;
        actions[next++] = std::move(action);
        return true;
    }
    void clear() {
        for (int id : actions.keys()) UnregisterHotKey(nullptr, id);
        actions.clear();
    }

private:
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override {
        const auto *msg = static_cast<MSG *>(message);
        const auto action = msg->message == WM_HOTKEY ? actions.value(int(msg->wParam)) : nullptr; // a copy: the action may re-register keys
        if (!action) return false;
        action();
        return true;
    }
    int next = 1;
    QHash<int, std::function<void()>> actions;
};
#else
class Hotkeys {
public:
    static constexpr bool Supported = false;
    template <class F> bool add(const QString &, F) { return false; }
    void clear() {}
};
#endif
