// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

#include "heads.h"

// The chats besides each bot's own (HQ's spec 02 §9 and 3x-sessions): the gateway's Sessions list, newest
// first in date groups, and a search that matches the listed chats as you type, then adds the gateway's
// full-text hits in what was said.
namespace Sessions {

struct Row {
    QString id;
    QString profile;
    QString title;
    QString preview;
    QString source;
    QString snippet; // a search hit's words, with the match between >>> and <<<
    QString cwd;     // the folder it works in, which says the project it's in
    QString projectId; // the project the gateway says it's in, when it says (it outranks the folder)
    double lastActive = 0;
    double started = 0;
    int messageCount = 0;
    bool pinned = false;
    bool archived = false;
    bool unread = false;
    bool hidden = false;
    bool hit = false; // found in what was said, not in the listed rows
    bool more = false; // a Show More or Show Less row under a capped project group, not a chat
    QString moreGroup;
    int moreCount = 0; // the chats Show More opens; 0 on Show Less
    QString pr;      // its pull request's mark ("#12 ✓"), from the push add-on (coding.h)
    QString prWords; // and in words
};

// A stored row, or a search hit (`session_id`, `last_active`); nothing without an id.
Row fromJson(const QJsonObject &json, const QString &profile = {});
// The recents from GET /api/profiles/sessions/sidebar, or from the older GET /api/profiles/sessions.
QList<Row> fromList(const QJsonObject &answer);
// A row's name: its title, else its first words, else "Untitled session".
QString titleOf(const Row &row);
// The date group a time falls in, from `now`: Today, Yesterday, Previous 7 Days, Previous 30 Days or Older.
QString groupOf(double lastActive, const QDateTime &now);
// When, as the list shows it: the time today, the weekday this week, else the date.
QString timeLabel(double lastActive, const QDateTime &now);
// The listed rows that hold every word of `query` in their title, first words or bot's name.
QList<Row> matching(const QList<Row> &rows, const QString &query, const QHash<QString, QString> &botNames);
// One list from each bot's hits, a rank at a time (the first of each, then the second, …), each chat once.
QList<Row> merge(const QList<QList<Row>> &lists);
// A hit the list never shows: a bot's own chat, a group's chat, or a hidden one.
bool isHiddenHit(const Row &row);
// A hit's words as plain text, opening near the match: Markdown and tool JSON out, the match kept between
// >>> and <<< so the row can mark it.
QString cleanSnippet(const QString &snippet, int around = 120);

} // namespace Sessions

class SessionModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, ProfileRole, TitleRole, LineRole, TimeRole, SectionRole, UnreadRole,
                PinnedRole, CurrentRole, HitRole, ArchivedRole, MoreRole, MoreCountRole, PrRole, PrWordsRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }

    // Pinned first, then by date group, newest first, then archived ones; hits after them under "In What Was Said".
    // `groupOf` (chat key -> project label) groups by project instead of by date, in `groupOrder`; `flat` puts the
    // dated chats in one untitled run newest first. With `groupLimit` over zero, each project group shows that many
    // chats and "Show N more", or every chat and "Show less" when its label is in `expandedGroups`.
    void set(const QList<Sessions::Row> &rows, const QHash<QString, QString> &botNames, const QString &current,
             const QDateTime &now = QDateTime::currentDateTime(),
             const QHash<QString, QString> &groupOf = {}, const QStringList &groupOrder = {}, bool flat = false,
             const QSet<QString> &expandedGroups = {}, int groupLimit = 0);
    const QList<Sessions::Row> &rows() const { return m_rows; }
    void setCurrent(const QString &current);
    // Its dot off, in place, so the list doesn't move under the pointer.
    void markRead(const QString &profile, const QString &id);

signals:
    void countChanged();

private:
    QList<Sessions::Row> m_rows;
    QStringList m_sections;
    QHash<QString, QString> m_botNames;
    QString m_current;
    QDateTime m_now;
};

// The bots on the gateway, each with its head and its own chat (HQ's spec 02 §6 and 3x-botslist), the one in use
// first among equals: listed in the gateway's order.
class BotModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY countChanged)

public:
    struct Bot {
        QString profile;
        QString name;
        QString chatId; // its own chat, when it has one
        QString line;   // what the row says under the name
        Heads::Head head;
        QJsonObject meta;  // ui_meta['hermes-bots'], as the gateway keeps it
        double lastActive = 0; // when its own chat last said something
        // Drawn from the meta: pinned bots first, as tiles (six at most); then the Pinned section; the user's
        // sections; the rest; and hidden bots last.
        bool pinned() const { return meta.value("pinned").toBool(); }
        bool hidden() const { return meta.value("hidden").toBool(); }
        QString sectionId() const { return meta.value("sectionId").toString(); }
        QString sectionName() const { return meta.value("sectionName").toString(); }
    };
    enum Role { ProfileRole = Qt::UserRole + 1, NameRole, LineRole, HeadRole, CurrentRole, WorkingRole, TileRole, SectionRole,
                PinnedRole, HiddenRole, TimeRole, FirstRole, PresenceRole, PresenceBrowserRole };
    static constexpr int MaxTiles = 6;
    static inline const QString PinnedSection = QStringLiteral("hermes-hq-pinned");
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_bots.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_bots.size()); }

    // In the gateway's order; drawn in HQ's (spec 02 §7.2 to §7.5).
    void set(const QList<Bot> &bots, const QDateTime &now = QDateTime::currentDateTime());
    int hiddenCount() const;
    const QList<Bot> &bots() const { return m_bots; }
    const Bot *find(const QString &profile) const;
    // Which bot's own chat is open (none: another chat), and whether it's replying.
    void setCurrent(const QString &profile, bool working);
    // What each bot is doing outside its chat (spec 3x-presence): its line, and whether it's browser use.
    void setPresence(const QHash<QString, QString> &lines, const QSet<QString> &browsers = {});

signals:
    void countChanged();

private:
    QList<Bot> m_bots;
    QStringList m_sections; // each row's heading ("" for none)
    QList<bool> m_tiles;
    QDateTime m_now;
    QString m_current;
    bool m_working = false;
    QHash<QString, QString> m_presence;
    QSet<QString> m_presenceBrowsers;
};

namespace Heads {
// image://head/… for a head, as the window draws it: the head itself rides in the address.
QString source(const Head &head, const QString &state = QStringLiteral("idle"));
Head fromSource(const QString &id, QString *state);
} // namespace Heads
