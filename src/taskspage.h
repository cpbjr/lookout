// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QTimeZone>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "tasks.h"

class BotModel;
class GatewayClient;

// The Tasks page (HQ's Tasks and Goals): read from HQ's push add-on (`?since=<rev>` answers unchanged when nothing
// moved), every write shown at once and sent with its task's rev. A 409 from an edit on another device is sent again
// when that edit touched other fields, and gives way when it touched the same ones. Read every 30 s while it shows.
class TasksPage : public QObject {
    Q_OBJECT
    // The gateway has HQ's push add-on with its task list.
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool goalsAvailable READ goalsAvailable NOTIFY changed)
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // "today", "upcoming", "inbox", "goals", "bots" or "list:<id>".
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY changed)
    // [{key, label, count, color}] in HQ's order: Goals (with the add-on's goals), Today, Upcoming, Inbox, each list, Bots.
    Q_PROPERTY(QVariantList pills READ pills NOTIFY changed)
    // The view's groups: [{kind, title, detail, more, rows: [{id, title, done, when, late, steps, mark, note, tone, tags,
    // repeats, goal, goalColor}]}].
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    // Goals: [{title, goals: [{id, title, color, fraction (-1 for none), percent, line, pace, paceTone, status, next}]}].
    Q_PROPERTY(QVariantList goalGroups READ goalGroups NOTIFY changed)
    Q_PROPERTY(QString emptyText READ emptyText NOTIFY changed)
    // [{id, name, color}] and [{id, title, color, milestones: [{id, title}]}] for the task sheet's menus.
    Q_PROPERTY(QVariantList lists READ lists NOTIFY changed)
    Q_PROPERTY(QVariantList goalChoices READ goalChoices NOTIFY changed)
    // The task sheet and the goal page: which is open and what it shows.
    Q_PROPERTY(QString openTask READ openTask NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap taskDetail READ taskDetail NOTIFY detailChanged)
    Q_PROPERTY(QString openGoal READ openGoal NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap goalDetail READ goalDetail NOTIFY detailChanged)
    // The task just deleted, for Undo: {id, title}.
    Q_PROPERTY(QVariantMap undo READ undo NOTIFY undoChanged)

public:
    explicit TasksPage(GatewayClient *client, BotModel *bots = nullptr, QObject *parent = nullptr);

    bool available() const { return m_available; }
    bool goalsAvailable() const { return m_book.goalsKept; }
    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QString view() const { return m_view; }
    void setView(const QString &view);
    QVariantList pills() const;
    QVariantList groups() const;
    QVariantList goalGroups() const;
    QString emptyText() const;
    QVariantList lists() const;
    QVariantList goalChoices() const;
    QString openTask() const { return m_openTask; }
    QVariantMap taskDetail() const;
    QString openGoal() const { return m_openGoal; }
    QVariantMap goalDetail() const;
    QVariantMap undo() const { return m_undo; }

    const Todo::Book &book() const { return m_book; }
    // Tests set the clock and the zone the views are drawn in.
    void setNow(const QDateTime &now) { m_now = now; }
    void setZone(const QTimeZone &zone) { m_zone = zone; }
    void setPollInterval(int ms) { m_poll.setInterval(ms); }

    Q_INVOKABLE void show();
    Q_INVOKABLE void hide();
    Q_INVOKABLE void refresh();

    // A new task in the view shown: on Today it is due today, in a list it joins that list, on a goal's page it joins
    // the goal (and `milestone`). Its title is all it needs.
    Q_INVOKABLE bool addTask(const QString &title, const QString &goal = {}, const QString &milestone = {});
    Q_INVOKABLE void setDone(const QString &id, bool done);
    // The sheet's fields: title, notes, due (a day, "" for none), time ("17:00", "" for none), list, goal, milestone,
    // priority, repeat. Only the ones that changed are sent.
    Q_INVOKABLE void updateTask(const QString &id, const QVariantMap &fields);
    Q_INVOKABLE void deleteTask(const QString &id);
    Q_INVOKABLE void undoDelete();
    Q_INVOKABLE void openTaskSheet(const QString &id);
    Q_INVOKABLE void closeTask();

    // Goals: {title, why, due, color, unit, start, target, milestones: [titles]}.
    Q_INVOKABLE bool addGoal(const QVariantMap &fields);
    Q_INVOKABLE void updateGoal(const QString &id, const QVariantMap &fields);
    // "active" (Resume), "paused" (Pause), "achieved" (Mark Achieved), "let_go" (Let Go).
    Q_INVOKABLE void setGoalStatus(const QString &id, const QString &status);
    Q_INVOKABLE void setMeasure(const QString &id, double now);
    Q_INVOKABLE void setMilestoneDone(const QString &goal, const QString &milestone, bool done);
    Q_INVOKABLE void addMilestone(const QString &goal, const QString &title);
    Q_INVOKABLE void deleteGoal(const QString &id);
    // The offer under a goal's bar (rule 5): Mark Done or Mark Achieved, or Not Yet.
    Q_INVOKABLE void answerOffer(const QString &goal, bool yes);
    Q_INVOKABLE void openGoalPage(const QString &id);
    Q_INVOKABLE void closeGoal();
    Q_INVOKABLE QString nextColor() const { return Todo::nextColor(m_book.goals); }

    void connectionReady();
    void reset();

signals:
    void availableChanged();
    void shownChanged();
    void changed();
    void detailChanged();
    void undoChanged();
    void notice(const QString &text);
    void failed(const QString &title, const QString &reason);

private:
    QString base() const;
    QDateTime now() const;
    QTimeZone zone() const { return m_zone; }
    QString botName(const QString &profile) const;
    QVariantMap rowMap(const Todo::Task &t, const Todo::Group &group) const;
    Todo::Task *findTask(const QString &id);
    Todo::Goal *findGoal(const QString &id);
    QJsonObject goalJson(const Todo::Goal &g) const;
    void applyTask(const QJsonObject &o);
    void applyGoal(const QJsonObject &o);
    void patchTask(const QString &id, const QJsonObject &fields, const QJsonObject &before, int attempt = 0);
    void patchGoal(const QString &id, const QJsonObject &fields, const QJsonObject &before, int attempt = 0);
    // One change at a time for each task or goal: a second waits for the first's answer, then goes on its rev.
    // `kind` is "task" or "goal". Returns false when it was queued.
    bool begin(const QString &kind, const QString &id, const QJsonObject &fields);
    void finish(const QString &kind, const QString &id, const QJsonObject &answer);
    void load(bool whole);
    void emitAll();

    GatewayClient *m_client = nullptr;
    BotModel *m_bots = nullptr;
    bool m_available = false;
    bool m_shown = false;
    bool m_loading = false;
    bool m_loaded = false;
    QString m_error;
    QString m_view = QStringLiteral("today");
    Todo::Book m_book;
    QHash<QString, QJsonObject> m_taskJson;
    QHash<QString, QJsonObject> m_goalJson;
    QString m_openTask;
    QString m_openGoal;
    QVariantMap m_undo;
    QJsonObject m_undoBody;
    QHash<QString, QString> m_notYet;
    QSet<QString> m_inFlight;
    QHash<QString, QList<QJsonObject>> m_queued;
    QTimer m_poll;
    int m_generation = 0;
    int m_writes = 0;
    QDateTime m_now;
    QTimeZone m_zone = QTimeZone::systemTimeZone();
};
