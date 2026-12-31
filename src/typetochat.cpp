// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "typetochat.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>

TypeToChat *TypeToChat::install(QQuickWindow *window) {
    return window ? new TypeToChat(window) : nullptr;
}

TypeToChat::TypeToChat(QQuickWindow *window) : QObject(window), m_window(window) {
    window->installEventFilter(this);
}

bool TypeToChat::takes(const QKeyEvent &event) {
    const Qt::KeyboardModifiers mods = event.modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier | Qt::GroupSwitchModifier);
    const bool altGr = mods == (Qt::ControlModifier | Qt::AltModifier);
    if (mods != Qt::NoModifier && !altGr)
        return false;
    const QString text = event.text();
    if (text.isEmpty())
        return false;
    for (const QChar c : text)
        if (!c.isPrint() || c.isSpace())
            return false;
    return true;
}

namespace {
bool typesText(QObject *object) {
    if (!object)
        return false;
    for (const char *kind : {"QQuickTextInput", "QQuickTextEdit", "QQuickComboBox", "QQuickSpinBox"})
        if (object->inherits(kind))
            return true;
    return false;
}
} // namespace

bool TypeToChat::covered(QQuickItem *focus) const {
    // A popup (a dialog, a menu, the palette) keeps the keys; so does any page in the chat's place.
    for (QQuickItem *at = focus; at; at = at->parentItem())
        if (at->inherits("QQuickPopupItem") || at->inherits("QQuickOverlay"))
            return true;
    QQuickItem *root = m_window->contentItem();
    for (QQuickItem *child : root ? root->childItems() : QList<QQuickItem *>())
        if (child->inherits("QQuickOverlay"))
            for (QQuickItem *popup : child->childItems())
                if (popup->isVisible() && popup->inherits("QQuickPopupItem"))
                    return true;
    const QVariant pageOpen = m_window->property("pageOpen");
    return (pageOpen.isValid() && pageOpen.toBool()) || m_window->property("finding").toBool();
}

bool TypeToChat::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_window || event->type() != QEvent::KeyPress || m_sending)
        return false;
    auto *key = static_cast<QKeyEvent *>(event);
    if (!takes(*key))
        return false;
    QQuickItem *focus = m_window->activeFocusItem();
    if (typesText(focus) || covered(focus))
        return false;
    auto *box = m_window->findChild<QQuickItem *>(QStringLiteral("composer"));
    if (!box || !box->isVisible() || !box->isEnabled() || box->property("readOnly").toBool())
        return false;
    // The box takes the keyboard, and the same press goes on to it.
    box->forceActiveFocus(Qt::OtherFocusReason);
    m_sending = true;
    QKeyEvent again(key->type(), key->key(), key->modifiers(), key->text(), key->isAutoRepeat(), ushort(key->count()));
    QCoreApplication::sendEvent(box, &again);
    m_sending = false;
    return true;
}
