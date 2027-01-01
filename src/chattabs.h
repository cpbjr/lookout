// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

// Chat tabs (HQ's SessionStrip, v2/src/components/ChatTabs.tsx and shared/chatTabs.ts): a strip over a bot's chat
// with its own chat first, then up to seven of its other chats. The one on show comes first in priority, then those
// working or waiting on you, then unread, then pinned, then ones you opened in a tab or kept, then the newest; a tab
// keeps its place when a reply lands, and a new one comes in on the left.
namespace ChatTabs {
constexpr int Limit = 7;
struct Tab {
    QString id, title, detail;
    bool working = false, needs = false, unread = false, pinned = false;
    double at = 0; // last activity, seconds
};
// Each bot's strip: the order on show, the chats kept in it, and those taken out (Remove from Tabs).
struct Order {
    QStringList order;
    QSet<QString> kept, removed;
};
struct Selection {
    QList<Tab> tabs;
    QStringList sticky; // the ones that stay once shown
};
Selection select(QList<Tab> chats, const QString &selected, const Order &order, int limit = Limit);
void remember(Order &order, const Selection &selection);
void dismiss(Order &order, const QString &id);
// Open in New Tab: it stays in the strip until taken out.
void keep(Order &order, const QString &id);
// Remove from Tabs is for a quiet tab only: not the one on show, not working, waiting, unread or pinned.
bool removable(const Tab &tab, const QString &current);
// A tab's words on hover: its name, its state, and its latest line.
QString tooltip(const Tab &tab);
} // namespace ChatTabs

class ChatTabModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int allCount READ allCount NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    // The bot's own chat, the first tab.
    Q_PROPERTY(bool mainWorking READ mainWorking NOTIFY changed)
    Q_PROPERTY(bool mainNeeds READ mainNeeds NOTIFY changed)
    Q_PROPERTY(bool mainUnread READ mainUnread NOTIFY changed)
public:
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, DetailRole, WorkingRole, NeedsRole, UnreadRole, PinnedRole, CurrentRole,
                RemovableRole, TooltipRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_tabs.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_tabs.size()); }
    int allCount() const { return m_all; }
    bool more() const { return m_more; }
    // HQ hides the strip while a bot has no other chat and its own is on show.
    bool shown() const { return m_enabled && (m_all > 0 || !m_current.isEmpty()); }
    QString current() const { return m_current; }
    bool mainWorking() const { return m_main.working; }
    bool mainNeeds() const { return m_main.needs; }
    bool mainUnread() const { return m_main.unread; }
    const QList<ChatTabs::Tab> &tabs() const { return m_tabs; }
    const ChatTabs::Tab *find(const QString &id) const;
    void set(const QList<ChatTabs::Tab> &tabs, int all, bool more, const QString &current, const ChatTabs::Tab &main, bool enabled);

signals:
    void changed();

private:
    QList<ChatTabs::Tab> m_tabs;
    ChatTabs::Tab m_main;
    QString m_current;
    int m_all = 0;
    bool m_more = false, m_enabled = true;
};
