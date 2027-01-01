// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "windowtabs.h"

#include <QJsonObject>
#include <QSet>
#include <algorithm>

namespace WindowTabs {

QString key(const QString &profile, const QString &sid) {
    return (profile.isEmpty() ? QStringLiteral("default") : profile) + u'\n' + sid;
}

int group(const Tab &tab) {
    return (tab.pinned ? 0 : 2) + (tab.sid.isEmpty() ? 0 : 1);
}

QList<Tab> grouped(QList<Tab> tabs) {
    std::stable_sort(tabs.begin(), tabs.end(), [](const Tab &a, const Tab &b) { return group(a) < group(b); });
    return tabs;
}

QList<Tab> remember(QList<Tab> tabs, const Tab &tab) {
    for (Tab &t : tabs)
        if (key(t) == key(tab)) {
            if (!tab.title.isEmpty())
                t.title = tab.title;
            t.used = std::max(t.used, tab.used);
            return tabs;
        }
    tabs << tab;
    return grouped(tabs);
}

QList<Tab> pin(QList<Tab> tabs, const QString &which, bool pinned, qint64 used) {
    for (Tab &t : tabs)
        if (key(t) == which) {
            t.pinned = pinned;
            t.used = used;
        }
    return grouped(tabs);
}

QList<Tab> move(QList<Tab> tabs, const QString &from, const QString &to) {
    const auto find = [&](const QString &k) {
        for (qsizetype i = 0; i < tabs.size(); ++i)
            if (key(tabs.at(i)) == k)
                return i;
        return qsizetype(-1);
    };
    const qsizetype start = find(from), end = find(to);
    if (start < 0 || end < 0 || start == end || group(tabs.at(start)) != group(tabs.at(end)))
        return tabs;
    tabs.move(start, end);
    return tabs;
}

int limit(double width) {
    if (width <= 0)
        return 10;
    const double reserve = width > 720 ? std::min(120.0, std::round(width * 0.1)) : 0;
    return std::min(10, std::max(6, int((width - reserve) / 210)));
}

QList<Tab> trim(QList<Tab> tabs, int most, const QString &selected, const std::function<bool(const Tab &)> &busy) {
    QList<Tab> idle;
    int unpinned = 0;
    for (const Tab &t : tabs)
        if (!t.pinned) {
            ++unpinned;
            if (key(t) != selected && !busy(t))
                idle << t;
        }
    const int excess = unpinned - most;
    if (excess <= 0)
        return tabs;
    std::stable_sort(idle.begin(), idle.end(), [](const Tab &a, const Tab &b) { return a.used < b.used; });
    QSet<QString> gone;
    for (qsizetype i = 0; i < std::min<qsizetype>(excess, idle.size()); ++i)
        gone.insert(key(idle.at(i)));
    tabs.removeIf([&](const Tab &t) { return gone.contains(key(t)); });
    return tabs;
}

QList<Tab> read(const QJsonArray &saved) {
    QList<Tab> tabs;
    QSet<QString> seen;
    for (const QJsonValue &v : saved) {
        const QJsonObject o = v.toObject();
        Tab tab;
        tab.profile = o.value("profile").toString();
        tab.sid = o.value("sid").toString();
        if (tab.profile.isEmpty() || seen.contains(key(tab)))
            continue;
        tab.title = o.value("title").toString();
        tab.pinned = o.value("pinned").toBool();
        tab.used = qint64(std::max(0.0, o.value("used").toDouble()));
        seen.insert(key(tab));
        tabs << tab;
    }
    return grouped(tabs);
}

QJsonArray write(const QList<Tab> &tabs) {
    QJsonArray out;
    for (const Tab &t : tabs) {
        QJsonObject o{{"profile", t.profile}, {"used", double(t.used)}};
        if (!t.sid.isEmpty())
            o.insert("sid", t.sid);
        if (!t.title.isEmpty())
            o.insert("title", t.title);
        if (t.pinned)
            o.insert("pinned", true);
        out << o;
    }
    return out;
}

History visit(History history, const QString &where) {
    if (history.index >= 0 && history.index < history.keys.size() && history.keys.at(history.index) == where)
        return history;
    history.keys = history.keys.mid(0, history.index + 1);
    history.keys << where;
    if (history.keys.size() > 40)
        history.keys = history.keys.mid(history.keys.size() - 40);
    history.index = int(history.keys.size()) - 1;
    return history;
}

} // namespace WindowTabs

QVariant WindowTabModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return WindowTabs::key(r.tab);
    case ProfileRole: return r.tab.profile;
    case SidRole: return r.tab.sid;
    case TitleRole: return r.tab.title;
    case DetailRole: return r.detail;
    case PinnedRole: return r.tab.pinned;
    case CurrentRole: return WindowTabs::key(r.tab) == m_current;
    case WorkingRole: return r.working;
    case UnreadRole: return r.unread;
    case SessionRole: return !r.tab.sid.isEmpty();
    case GroupRole: return WindowTabs::group(r.tab);
    default: return {};
    }
}

QHash<int, QByteArray> WindowTabModel::roleNames() const {
    return {{KeyRole, "tabKey"}, {ProfileRole, "profile"}, {SidRole, "sid"}, {TitleRole, "title"}, {DetailRole, "detail"},
            {PinnedRole, "isPinned"}, {CurrentRole, "isCurrent"}, {WorkingRole, "isWorking"}, {UnreadRole, "isUnread"},
            {SessionRole, "isSession"}, {GroupRole, "tabGroup"}};
}

void WindowTabModel::set(const QList<Row> &rows, const QString &current, bool back, bool forward) {
    bool same = rows.size() == m_rows.size() && current == m_current && back == m_back && forward == m_forward;
    for (qsizetype i = 0; same && i < rows.size(); ++i) {
        const Row &a = rows.at(i), &b = m_rows.at(i);
        same = WindowTabs::key(a.tab) == WindowTabs::key(b.tab) && a.tab.title == b.tab.title && a.tab.pinned == b.tab.pinned
               && a.detail == b.detail && a.working == b.working && a.unread == b.unread;
    }
    if (same)
        return;
    beginResetModel();
    m_rows = rows;
    m_current = current;
    m_back = back;
    m_forward = forward;
    endResetModel();
    emit changed();
}
