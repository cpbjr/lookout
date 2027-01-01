// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <functional>

// Window tabs (HQ 2's WindowTabs, v2/src/shared/windowTabs.ts): a strip along the top of the window with every chat
// you opened, across bots, and Back and Forward through where you've been. A bot's own chat is a tab with no chat id.
// Pinned tabs lead, and within pinned and the rest, bots' chats come before other chats. Opening a chat adds its tab;
// past the limit the quiet tab used longest ago goes.
namespace WindowTabs {
struct Tab {
    QString profile, sid, title;
    bool pinned = false;
    qint64 used = 0; // ms since the epoch
};
QString key(const QString &profile, const QString &sid);
inline QString key(const Tab &tab) { return key(tab.profile, tab.sid); }
int group(const Tab &tab);
QList<Tab> grouped(QList<Tab> tabs);
// Adds the tab, or brings its title and use up to date where it's there already.
QList<Tab> remember(QList<Tab> tabs, const Tab &tab);
QList<Tab> pin(QList<Tab> tabs, const QString &key, bool pinned, qint64 used);
// Within its group only.
QList<Tab> move(QList<Tab> tabs, const QString &from, const QString &to);
// 6 to 10, as HQ's: roughly one for every 210 px of strip.
int limit(double width);
QList<Tab> trim(QList<Tab> tabs, int limit, const QString &selected, const std::function<bool(const Tab &)> &busy);
QList<Tab> read(const QJsonArray &saved);
QJsonArray write(const QList<Tab> &tabs);

// Back and Forward: the last 40 places, and where you are among them.
struct History {
    QStringList keys;
    int index = -1;
};
History visit(History history, const QString &key);
} // namespace WindowTabs

class WindowTabModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY changed)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY changed)
public:
    struct Row {
        WindowTabs::Tab tab;
        QString detail; // the bot's name, for another chat
        bool working = false, unread = false;
    };
    enum Role { KeyRole = Qt::UserRole + 1, ProfileRole, SidRole, TitleRole, DetailRole, PinnedRole, CurrentRole, WorkingRole,
                UnreadRole, SessionRole, GroupRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    QString current() const { return m_current; }
    bool canGoBack() const { return m_back; }
    bool canGoForward() const { return m_forward; }
    void set(const QList<Row> &rows, const QString &current, bool back, bool forward);

signals:
    void changed();

private:
    QList<Row> m_rows;
    QString m_current;
    bool m_back = false, m_forward = false;
};
