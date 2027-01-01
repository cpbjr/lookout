// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "chattabs.h"

#include <QCoreApplication>
#include <QHash>
#include <algorithm>

namespace ChatTabs {

Selection select(QList<Tab> chats, const QString &selected, const Order &order, int limit) {
    const auto priority = [&](const Tab &t) {
        return t.id == selected ? 0 : t.working || t.needs ? 1 : t.unread ? 2 : t.pinned ? 3 : order.kept.contains(t.id) ? 4 : 5;
    };
    chats.erase(std::remove_if(chats.begin(), chats.end(), [&](const Tab &t) { return priority(t) == 5 && order.removed.contains(t.id); }),
                chats.end());
    std::stable_sort(chats.begin(), chats.end(), [&](const Tab &a, const Tab &b) {
        const int pa = priority(a), pb = priority(b);
        return pa != pb ? pa < pb : a.at > b.at;
    });
    if (chats.size() > limit)
        chats = chats.mid(0, limit);
    QHash<QString, Tab> live;
    for (const Tab &t : std::as_const(chats))
        live.insert(t.id, t);
    QList<Tab> previous;
    for (const QString &id : order.order)
        if (live.contains(id))
            previous << live.value(id);
    QList<Tab> incoming;
    for (const Tab &t : std::as_const(chats))
        if (!order.order.contains(t.id))
            incoming << t;
    const auto rank = [](const Tab &t) { return t.working ? 0 : t.unread ? 1 : 2; };
    std::stable_sort(incoming.begin(), incoming.end(), [&](const Tab &a, const Tab &b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.at > b.at;
    });
    Selection out;
    out.tabs = incoming + previous;
    for (const Tab &t : std::as_const(chats))
        if (priority(t) <= 3)
            out.sticky << t.id;
    return out;
}

void remember(Order &order, const Selection &selection) {
    order.order.clear();
    for (const Tab &t : selection.tabs)
        order.order << t.id;
    for (const QString &id : selection.sticky) {
        order.kept.insert(id);
        order.removed.remove(id);
    }
}

void dismiss(Order &order, const QString &id) {
    order.order.removeAll(id);
    order.kept.remove(id);
    order.removed.insert(id);
}

void keep(Order &order, const QString &id) {
    order.kept.insert(id);
    order.removed.remove(id);
}

bool removable(const Tab &tab, const QString &current) {
    return tab.id != current && !tab.working && !tab.needs && !tab.unread && !tab.pinned;
}

QString tooltip(const Tab &tab) {
    const QString state = tab.needs ? QCoreApplication::translate("ChatTabs", "Needs you")
                          : tab.working ? QCoreApplication::translate("ChatTabs", "Working…")
                          : tab.unread ? QCoreApplication::translate("ChatTabs", "Unread") : QString();
    QStringList lines{tab.title};
    if (!state.isEmpty())
        lines << state;
    if (!tab.detail.isEmpty())
        lines << tab.detail;
    return lines.join(u'\n');
}

} // namespace ChatTabs

const ChatTabs::Tab *ChatTabModel::find(const QString &id) const {
    for (const ChatTabs::Tab &t : m_tabs)
        if (t.id == id)
            return &t;
    return nullptr;
}

QVariant ChatTabModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_tabs.size())
        return {};
    const ChatTabs::Tab &t = m_tabs.at(index.row());
    switch (role) {
    case IdRole: return t.id;
    case TitleRole: return t.title;
    case DetailRole: return t.detail;
    case WorkingRole: return t.working;
    case NeedsRole: return t.needs;
    case UnreadRole: return t.unread;
    case PinnedRole: return t.pinned;
    case CurrentRole: return t.id == m_current;
    case RemovableRole: return ChatTabs::removable(t, m_current);
    case TooltipRole: return ChatTabs::tooltip(t);
    default: return {};
    }
}

QHash<int, QByteArray> ChatTabModel::roleNames() const {
    return {{IdRole, "tabId"}, {TitleRole, "title"}, {DetailRole, "detail"}, {WorkingRole, "isWorking"}, {NeedsRole, "isNeeds"},
            {UnreadRole, "isUnread"}, {PinnedRole, "isPinned"}, {CurrentRole, "isCurrent"}, {RemovableRole, "removable"}, {TooltipRole, "hint"}};
}

void ChatTabModel::set(const QList<ChatTabs::Tab> &tabs, int all, bool more, const QString &current, const ChatTabs::Tab &main, bool enabled) {
    bool same = tabs.size() == m_tabs.size() && all == m_all && more == m_more && current == m_current && enabled == m_enabled
                && main.working == m_main.working && main.needs == m_main.needs && main.unread == m_main.unread;
    for (qsizetype i = 0; same && i < tabs.size(); ++i) {
        const ChatTabs::Tab &a = tabs.at(i), &b = m_tabs.at(i);
        same = a.id == b.id && a.title == b.title && a.detail == b.detail && a.working == b.working && a.needs == b.needs
               && a.unread == b.unread && a.pinned == b.pinned;
    }
    if (same)
        return;
    beginResetModel();
    m_tabs = tabs;
    m_all = all;
    m_more = more;
    m_current = current;
    m_main = main;
    m_enabled = enabled;
    endResetModel();
    emit changed();
}
