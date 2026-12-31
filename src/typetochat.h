// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// Type to Chat (HQ's TypeToChat, Mac and Windows): after a click on a chat or a bot, nothing has the keyboard, and the
// letters typed went nowhere. Now the first key that types something, pressed while a chat is on show and no text field
// has the keyboard, goes into the chat's message box, and the box keeps the keyboard. The keys the window uses with
// nothing focused (the arrows, Return, Space, Tab, Escape, Delete, the page keys, every Ctrl shortcut) keep their
// meaning, and nothing moves while a page, a dialog or a menu is open.

#include <QObject>

class QKeyEvent;
class QQuickItem;
class QQuickWindow;

class TypeToChat : public QObject {
    Q_OBJECT

public:
    // Watches the window's key presses; the message box is the item named "composer".
    static TypeToChat *install(QQuickWindow *window);
    // Whether a press is typing: a printable character with no Ctrl, Alt or Super (Ctrl+Alt is AltGr, which types).
    static bool takes(const QKeyEvent &event);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit TypeToChat(QQuickWindow *window);
    bool covered(QQuickItem *focus) const;
    QQuickWindow *m_window;
    bool m_sending = false;
};
