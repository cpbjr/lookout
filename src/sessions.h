// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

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
    double lastActive = 0;
    double started = 0;
    int messageCount = 0;
    bool pinned = false;
    bool archived = false;
    bool unread = false;
    bool hidden = false;
    bool hit = false; // found in what was said, not in the listed rows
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
                PinnedRole, CurrentRole, HitRole, ArchivedRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }

    // Pinned first, then by date group, newest first, then archived ones; hits after them under "In What Was Said".
    void set(const QList<Sessions::Row> &rows, const QHash<QString, QString> &botNames, const QString &current,
             const QDateTime &now = QDateTime::currentDateTime());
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
