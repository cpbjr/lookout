// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <functional>
#include <optional>

// The Kanban board's model and words (HQ's spec 1x-pages §4, ported from HQ's KanbanModel, KanbanWire and
// KanbanWords). Pure functions on value snapshots; every time word takes `now` so the tests can pin it.
namespace Kanban {

struct Task {
    QString id;
    QString title;
    QString status;
    QString assignee;
    int priority = 0;
    double createdAt = 0;   // seconds since 1970, 0 when unknown
    double completedAt = 0;
    double startedAt = 0;
    double currentRunStartedAt = 0;
    QString blockKind;
    int commentCount = 0;
    QString body;
    // Set by an optimistic edit here, never by the gateway: a failed write puts back only what it left.
    int editToken = 0;

    bool operator==(const Task &other) const;
};

struct Column {
    QString name;
    QList<Task> tasks;
};

struct Board {
    QList<Column> columns;
    QList<Task> all() const;
    const Task *task(const QString &id) const;
    int count(const QString &status) const;
};

struct BoardMeta {
    QString slug;
    QString name;
    int total = 0;
    bool current = false;
};

struct Boards {
    QList<BoardMeta> boards;
    QString current;
    int taskCount() const;
};

// Read leniently: every documented key optional, unknown keys ignored.
std::optional<Task> taskFromJson(const QJsonValue &json);
Board boardFromJson(const QJsonValue &json);
Boards boardsFromJson(const QJsonValue &json);

// Chips in workflow order, except Blocked: it is often waiting on you, so it leads.
const QStringList &statusOrder();
QString label(const QString &status);
QString help(const QString &status);
// "2 Tasks · A bot is working on it": the help without its full stop.
QString groupHeading(int count, const QString &status);
// Every known status in order, then any the gateway adds, never "archived".
QStringList chipOrder(const QStringList &columns);
// System-owned targets: a card may leave them, never be moved into them.
bool locked(const QString &status);
QString lockedReason(const QString &status);
// The first status with work in it (Done last, it is history), else the first chip.
QString defaultStatus(const QStringList &order, const Board &board);
bool matches(const Task &task, const QString &query);
Board filter(const Board &board, const QString &query);
QString blockReason(const QString &kind);

struct QuickMove {
    QString to;
    QString label;
};
// The step a person usually takes from a status: Unblock, Mark Ready, Reopen.
std::optional<QuickMove> quickMove(const QString &status);
// Where Move To can send a card: every column but its own, "archived" and the locked ones.
QStringList moveTargets(const QStringList &order, const QString &status);

// "4m", "3h", "2d", "5w", "4mo", "1y" ("now" under a minute; "" for no time).
QString shortAge(double seconds, const QDateTime &now);
// Done reads as history: Today, Yesterday, This Week, then months ("September", "June 2025").
QString doneGroup(double seconds, const QDateTime &now, const QTimeZone &zone);
// A board's name as people read it: its own name, else its slug in words.
QString boardTitle(const QString &slug, const QString &name);
bool canDeleteBoard(const QString &slug);

struct Bit {
    QString text;
    bool alert = false;
};
// The meta bits under a card's title: who, why blocked, no-one-assigned, running for, age, comments. `fallback` is
// the board's default bot, which runs a Ready task nobody is assigned to.
QList<Bit> bits(const Task &task, const QString &fallback, const std::function<QString(const QString &)> &botName,
                const QDateTime &now);
// Who runs a card: its assignee, or the fallback for a Ready task.
QString runner(const Task &task, const QString &fallback);

// Optimistic edits: the card leaves its column and goes to the top of the target.
Board moveCard(const Board &board, const QString &id, const QString &to, int token);
Board removeCard(const Board &board, const QString &id);
Board assignCard(const Board &board, const QString &id, const QString &assignee, int token);
// One failed write undone on its own task, only while the task is still what this write left.
Board restoreTask(const Board &now, const Board &before, const Board &after, const QString &id);

QString deleteMessage(const QString &title);

} // namespace Kanban
