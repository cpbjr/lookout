// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// Tasks and Goals (HQ's Tasks page and docs/goals.md): your own to-do list and what it is for, kept by HQ's
// hermes-hq-push add-on on the gateway (/api/plugins/hermes-hq-push/tasks and /goals). Lookout draws it. The rules
// here are plain data, the same as HQ's TodoViews and GoalViews: the views (Today, Upcoming, Inbox, a list, Bots),
// each row's words, a goal's ring, its pace in words and what it offers when its last task or milestone is done.
// Never Hermes's Kanban: that is the bots' own board.

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <optional>

namespace Todo {

struct Task {
    QString id;
    int rev = 0;
    QString title;
    QString notes;
    QString who;        // "me", "bot", "together"
    QString bot;        // its bot's profile; "" for one of yours
    QString status;     // "open", "working", "ready", "needs_you", "done"
    QString statusNote;
    QString due;        // "2026-11-05" (a day) or "2026-11-05T17:00:00-06:00" (a time); "" for none
    QString repeat;     // "", "daily", "weekdays", "weekly", "monthly", "yearly"
    QString section;    // one of your lists, or ""
    double position = 0;
    int priority = 0;   // 0 none, 1 high, 2 medium, 3 low
    QStringList tags;
    QString starts;     // a day it starts on, or ""
    QString goal;
    QString milestone;
    QString createdAt;
    QString updatedAt;
    QString doneAt;
    QString createdBy;
    int stepsDone = 0;
    int steps = 0;
    QJsonObject raw;    // as the add-on sent it, for the fields Lookout doesn't show
    bool done() const { return status == u"done"; }
    bool botsOwn() const { return who == u"bot"; }
};

struct Milestone {
    QString id;
    QString title;
    QString due;
    bool done = false;
    QString doneAt;
};

struct Measure {
    QString unit;
    double start = 0;
    double target = 0;
    double now = 0;
    bool countsDown() const { return target < start; }
};

struct Goal {
    QString id;
    int rev = 0;
    QString title;
    QString why;
    QString status;     // "active", "paused", "achieved", "let_go"
    QString statusAt;
    QString color;
    QString due;
    double position = 0;
    std::optional<Measure> measure;
    QList<Milestone> milestones;
    QString createdAt;
    QString updatedAt;
};

struct List {
    QString id;
    QString name;
    QString color;
    QString icon;
    bool inToday = true;
};

struct Book {
    int rev = 0;
    QList<Task> tasks;
    QList<Goal> goals;
    QList<List> lists;
    bool goalsKept = false;   // the add-on keeps goals (its answer has the key)
};

Task task(const QJsonObject &o);
Goal goal(const QJsonObject &o);
List list(const QJsonObject &o);
// GET /tasks. `unchanged` is set when the answer says nothing moved since the rev asked about.
Book book(const QJsonObject &answer, bool *unchanged = nullptr);

// A due, a start or a done time, in `zone`: the day, and the time when it has one.
struct When {
    QDate day;
    QDateTime at;       // valid only with a time
    bool hasTime() const { return at.isValid(); }
};
std::optional<When> when(const QString &raw, const QTimeZone &zone);

// The words a row and a heading use: "Today", "Tomorrow", "Yesterday", "Nov 12" (with the year when it isn't this
// year's), "Mon" for one of the next six days, "Fri, Nov 13", "5:00 PM".
QString dayWord(const QDate &day, const QDate &today);
QString soon(const QDate &day, const QDate &today);
QString monthDay(const QDate &day, const QDate &today);
QString fullDay(const QDate &day, const QDate &today);
QString clock(const QDateTime &at, const QTimeZone &zone);
QString dayKey(const QDate &day);

// The views: "today", "upcoming", "inbox", "goals", "bots" and "list:<id>".
struct Group {
    QString kind;       // "overdue", "today", "waiting", "day", "next", "open", "stale", "bot", "done"
    QString key;        // a day's "2026-11-13", a list's or a bot's id
    QList<Task> tasks;
    int more = 0;       // "next": how many more the list has
};
QList<Group> groups(const QList<Task> &tasks, const QString &view, const QList<List> &lists, const QSet<QString> &paused,
                    const QDateTime &now, const QTimeZone &zone);
// The number on a view's pill: its open tasks (Today's own; a list's next tasks are counted on its pill).
int openCount(const QList<Group> &groups);
// A bot finished its part or has a question: it waits on you.
bool waitsOnYou(const Task &t, const QDateTime &now, const QTimeZone &zone);
bool showsBots(const QList<Task> &tasks);

// A row's words in its group.
struct RowWords {
    QString when;
    bool late = false;
    QString steps;      // "2/4"
    QString mark;       // "!!" high, "!" medium
    QString note;       // only when a bot has something for you
    QString tone;       // "", "ready", "needsYou"
    QStringList tags;
};
RowWords row(const Task &t, const Group &group, const QDateTime &now, const QTimeZone &zone, const QString &botName);
// A group's heading: {title, detail}; empty title for a list's own tasks and Inbox's.
QPair<QString, QString> heading(const Group &group, const QList<List> &lists, const QDate &today, const QString &botName);
QString priorityWord(int priority);

// Goals.
QList<Task> tasksOf(const Goal &goal, const QList<Task> &tasks);
QList<Task> tasksOf(const Goal &goal, const QString &milestone, const QList<Task> &tasks);
QList<Task> looseTasks(const Goal &goal, const QList<Task> &tasks);
// The ring, 0 to 1: your number, else milestones done, else tasks done; none ("No plan yet") without any.
std::optional<double> fraction(const Goal &goal, const QList<Task> &tasks);
double fraction(const Measure &measure);
QString percent(double fraction);
std::optional<double> evenPace(const Goal &goal, const QDate &today);
// "on pace", "ahead", "3 days behind", "a week behind", "2 weeks behind", "3 days late"; tone "good", "behind", "late".
struct Pace {
    QString words;
    QString tone;
};
std::optional<Pace> pace(const Goal &goal, const QList<Task> &tasks, const QDate &today);
QString number(double value, const QString &unit = {});
QString measureWords(const Measure &measure, bool withUnit = false);
// "340 of 1,000 · by Jan 31", "1 of 4 milestones", "4 of 6 tasks", "No plan yet".
QString goalLine(const Goal &goal, const QList<Task> &tasks, const QDate &today);
// "Paused Nov 30", "Achieved Dec 2", "Let go Dec 4"; empty for an active goal.
QString statusLine(const Goal &goal, const QDate &today, const QTimeZone &zone);
// "By Sun, Jan 31"; "48 days left", "17 weeks left", "Due today", "3 days late".
QString dateRow(const Goal &goal, const QDate &today);
QString left(const Goal &goal, const QDate &today);
QString barLine(const Goal &goal, const QList<Task> &tasks, const QDate &today);
// The goal's next task: the first open one of the first milestone not done, else the first open one under none.
std::optional<Task> nextTask(const Goal &goal, const QList<Task> &tasks);
// Rule 5, nothing finishes by itself: {kind "milestone" with its id, or "achieved"}; none when neither, or when Not
// Yet was said and nothing under it changed since. `notYet` maps an offer's key to its signature.
struct Offer {
    QString kind;
    QString milestone;
    QString text;
    QString yes;
    QString key;
    QString signature;
};
std::optional<Offer> offer(const Goal &goal, const QList<Task> &tasks, const QHash<QString, QString> &notYet);
// The colour a new goal takes: the first no active goal uses.
QString nextColor(const QList<Goal> &goals);
QStringList colors();

} // namespace Todo
