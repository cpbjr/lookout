// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "taskspage.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>

#include "gatewayclient.h"
#include "sessions.h"

namespace {

QString segment(const QString &id) { return QString::fromLatin1(QUrl::toPercentEncoding(id)); }

QString reason(const QByteArray &body, const QString &fallback) {
    const QJsonValue detail = QJsonDocument::fromJson(body).object().value("detail");
    if (detail.isString() && !detail.toString().trimmed().isEmpty())
        return detail.toString().trimmed();
    if (detail.isArray()) {
        const QString msg = detail.toArray().first().toObject().value("msg").toString().trimmed();
        if (!msg.isEmpty())
            return msg;
    }
    return fallback;
}

// The 409's current task or goal: {"detail": {"task": …}} as the add-on sends it, or {"task": …}.
QJsonObject current(const QByteArray &body, const QString &key) {
    const QJsonObject answer = QJsonDocument::fromJson(body).object();
    const QJsonObject inDetail = answer.value("detail").toObject().value(key).toObject();
    return inDetail.isEmpty() ? answer.value(key).toObject() : inDetail;
}

QJsonValue optional(const QString &value) { return value.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(value); }

} // namespace

TasksPage::TasksPage(GatewayClient *client, BotModel *bots, QObject *parent) : QObject(parent), m_client(client), m_bots(bots) {
    m_poll.setInterval(30000);
    connect(&m_poll, &QTimer::timeout, this, [this] { load(false); });
}

QString TasksPage::base() const { return QStringLiteral("/api/plugins/hermes-hq-push"); }

QDateTime TasksPage::now() const { return m_now.isValid() ? m_now : QDateTime::currentDateTime(); }

QString TasksPage::botName(const QString &profile) const {
    const QString who = profile.isEmpty() ? QStringLiteral("default") : profile;
    if (m_bots)
        if (const BotModel::Bot *bot = m_bots->find(who))
            if (!bot->name.isEmpty())
                return bot->name;
    return who == u"default" ? QStringLiteral("Hermes") : who;
}

void TasksPage::connectionReady() {
    if (!m_client)
        return;
    const int generation = m_generation;
    m_client->get(base() + QStringLiteral("/status"), {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const bool has = status == 200 && QJsonDocument::fromJson(body).object().value("tasks").toBool();
        if (has != m_available) {
            m_available = has;
            emit availableChanged();
        }
        if (m_shown)
            load(true);
    });
}

void TasksPage::reset() {
    ++m_generation;
    m_book = {};
    m_taskJson.clear();
    m_goalJson.clear();
    m_loaded = false;
    m_loading = false;
    m_error.clear();
    m_openTask.clear();
    m_openGoal.clear();
    m_undo.clear();
    if (m_available) {
        m_available = false;
        emit availableChanged();
    }
    hide();
    emitAll();
}

void TasksPage::show() {
    if (!m_shown) {
        m_shown = true;
        m_poll.start();
        emit shownChanged();
    }
    load(!m_loaded);
}

void TasksPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_poll.stop();
    m_openTask.clear();
    m_openGoal.clear();
    emit detailChanged();
    emit shownChanged();
}

void TasksPage::refresh() { load(true); }

void TasksPage::load(bool whole) {
    if (!m_client || m_loading || m_writes > 0)
        return;
    m_loading = true;
    emit changed();
    QUrlQuery query;
    if (!whole && m_loaded)
        query.addQueryItem(QStringLiteral("since"), QString::number(m_book.rev));
    const int generation = m_generation;
    m_client->get(base() + QStringLiteral("/tasks"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        if (status != 200) {
            if (!m_loaded)
                m_error = status == 404 ? tr("Tasks need HQ’s push add-on on your gateway.")
                                        : status == 0 ? tr("Your gateway didn’t answer.") : reason(body, tr("Your gateway couldn’t read your tasks."));
            emit changed();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        bool unchanged = false;
        Todo::Book next = Todo::book(answer, &unchanged);
        if (unchanged && m_loaded) {
            emit changed();
            return;
        }
        m_book = next;
        m_taskJson.clear();
        m_goalJson.clear();
        for (const QJsonValue &v : answer.value("tasks").toArray())
            m_taskJson.insert(v.toObject().value("id").toString(), v.toObject());
        for (const QJsonValue &v : answer.value("goals").toArray())
            m_goalJson.insert(v.toObject().value("id").toString(), v.toObject());
        m_loaded = true;
        m_error.clear();
        if (m_view == u"goals" && !m_book.goalsKept)
            m_view = QStringLiteral("today");
        if (!m_openTask.isEmpty() && !findTask(m_openTask))
            m_openTask.clear();
        if (!m_openGoal.isEmpty() && !findGoal(m_openGoal))
            m_openGoal.clear();
        emitAll();
    });
}

void TasksPage::emitAll() {
    emit changed();
    emit detailChanged();
}

void TasksPage::setView(const QString &view) {
    if (view == m_view)
        return;
    m_view = view;
    m_openGoal.clear();
    emitAll();
}

Todo::Task *TasksPage::findTask(const QString &id) {
    for (Todo::Task &t : m_book.tasks)
        if (t.id == id)
            return &t;
    return nullptr;
}

Todo::Goal *TasksPage::findGoal(const QString &id) {
    for (Todo::Goal &g : m_book.goals)
        if (g.id == id)
            return &g;
    return nullptr;
}

void TasksPage::applyTask(const QJsonObject &o) {
    const QString id = o.value("id").toString();
    if (id.isEmpty())
        return;
    m_taskJson.insert(id, o);
    const Todo::Task t = Todo::task(o);
    if (Todo::Task *found = findTask(id))
        *found = t;
    else
        m_book.tasks << t;
    emitAll();
}

void TasksPage::applyGoal(const QJsonObject &o) {
    const QString id = o.value("id").toString();
    if (id.isEmpty())
        return;
    m_goalJson.insert(id, o);
    const Todo::Goal g = Todo::goal(o);
    if (Todo::Goal *found = findGoal(id))
        *found = g;
    else
        m_book.goals << g;
    emitAll();
}

// ---- Drawing

QVariantList TasksPage::pills() const {
    QVariantList out;
    const QDateTime at = now();
    QSet<QString> paused;
    int active = 0;
    for (const Todo::Goal &g : m_book.goals) {
        if (g.status == u"paused")
            paused << g.id;
        if (g.status == u"active")
            ++active;
    }
    const auto count = [&](const QString &view) {
        return Todo::openCount(Todo::groups(m_book.tasks, view, m_book.lists, paused, at, m_zone));
    };
    if (m_book.goalsKept)
        out << QVariantMap{{"key", "goals"}, {"label", tr("Goals")}, {"count", active}, {"color", QString()}};
    out << QVariantMap{{"key", "today"}, {"label", tr("Today")}, {"count", count("today")}, {"color", QString()}};
    out << QVariantMap{{"key", "upcoming"}, {"label", tr("Upcoming")}, {"count", count("upcoming")}, {"color", QString()}};
    out << QVariantMap{{"key", "inbox"}, {"label", tr("Inbox")}, {"count", count("inbox")}, {"color", QString()}};
    for (const Todo::List &l : m_book.lists)
        out << QVariantMap{{"key", "list:" + l.id}, {"label", l.name}, {"count", count("list:" + l.id)}, {"color", l.color}};
    if (Todo::showsBots(m_book.tasks))
        out << QVariantMap{{"key", "bots"}, {"label", tr("Bots")}, {"count", count("bots")}, {"color", QString()}};
    return out;
}

QVariantMap TasksPage::rowMap(const Todo::Task &t, const Todo::Group &group) const {
    const Todo::RowWords w = Todo::row(t, group, now(), m_zone, botName(t.bot));
    QString goalTitle, goalColor;
    for (const Todo::Goal &g : m_book.goals)
        if (g.id == t.goal) {
            goalTitle = g.title;
            goalColor = g.color;
        }
    QStringList spoken;
    if (!w.mark.isEmpty())
        spoken << tr("%1 priority").arg(Todo::priorityWord(t.priority));
    if (!w.when.isEmpty())
        spoken << (w.late ? tr("due %1, late").arg(w.when) : w.when);
    if (!w.note.isEmpty())
        spoken << w.note;
    return {{"id", t.id}, {"title", t.title}, {"done", t.done()}, {"when", w.when}, {"late", w.late}, {"steps", w.steps},
            {"mark", w.mark}, {"note", w.note}, {"tone", w.tone}, {"tags", w.tags}, {"repeats", !t.repeat.isEmpty()},
            {"goal", goalTitle}, {"goalColor", goalColor}, {"spoken", spoken.join(QStringLiteral(", "))}};
}

QVariantList TasksPage::groups() const {
    QVariantList out;
    if (m_view == u"goals")
        return out;
    QSet<QString> paused;
    for (const Todo::Goal &g : m_book.goals)
        if (g.status == u"paused")
            paused << g.id;
    const QDate today = now().toTimeZone(m_zone).date();
    for (const Todo::Group &g : Todo::groups(m_book.tasks, m_view, m_book.lists, paused, now(), m_zone)) {
        const auto head = Todo::heading(g, m_book.lists, today, botName(g.key));
        QVariantList rows;
        for (const Todo::Task &t : g.tasks)
            rows << rowMap(t, g);
        QString title = head.first;
        if (g.kind == u"done" && m_view == u"today")
            title = tr("Done today · %1").arg(g.tasks.size());
        QString more;
        if (g.more > 0)
            for (const Todo::List &l : m_book.lists)
                if (l.id == g.key)
                    more = tr("%1 more in %2").arg(g.more).arg(l.name);
        out << QVariantMap{{"kind", g.kind}, {"key", g.key}, {"title", title}, {"detail", head.second}, {"more", more}, {"rows", rows}};
    }
    return out;
}

QVariantList TasksPage::goalGroups() const {
    QVariantList out;
    const QDate today = now().toTimeZone(m_zone).date();
    QList<Todo::Goal> active, someday, achieved, letGo;
    for (const Todo::Goal &g : m_book.goals) {
        if (g.status == u"paused")
            someday << g;
        else if (g.status == u"achieved")
            achieved << g;
        else if (g.status == u"let_go")
            letGo << g;
        else
            active << g;
    }
    const auto ordered = [](QList<Todo::Goal> &list) {
        std::stable_sort(list.begin(), list.end(), [](const Todo::Goal &a, const Todo::Goal &b) {
            return a.position != b.position ? a.position < b.position : a.id < b.id;
        });
    };
    const auto latest = [](QList<Todo::Goal> &list) {
        std::stable_sort(list.begin(), list.end(), [](const Todo::Goal &a, const Todo::Goal &b) { return a.statusAt > b.statusAt; });
    };
    ordered(active);
    ordered(someday);
    latest(achieved);
    latest(letGo);
    const auto cards = [&](const QList<Todo::Goal> &list) {
        QVariantList rows;
        for (const Todo::Goal &g : list) {
            const auto f = Todo::fraction(g, m_book.tasks);
            const auto p = Todo::pace(g, m_book.tasks, today);
            const auto next = g.status == u"active" ? Todo::nextTask(g, m_book.tasks) : std::nullopt;
            rows << QVariantMap{{"id", g.id}, {"title", g.title}, {"color", g.color}, {"fraction", f ? *f : -1.0},
                                {"percent", f ? Todo::percent(*f) : QString()}, {"line", Todo::goalLine(g, m_book.tasks, today)},
                                {"pace", p ? p->words : QString()}, {"paceTone", p ? p->tone : QString()},
                                {"status", Todo::statusLine(g, today, m_zone)}, {"next", next ? next->title : QString()}};
        }
        return rows;
    };
    const auto add = [&](const QString &title, const QList<Todo::Goal> &list) {
        if (!list.isEmpty())
            out << QVariantMap{{"title", title}, {"goals", cards(list)}};
    };
    add(QString(), active);
    add(tr("Someday"), someday);
    add(tr("Achieved"), achieved);
    add(tr("Let Go"), letGo);
    return out;
}

QString TasksPage::emptyText() const {
    if (m_view == u"goals")
        return m_book.goals.isEmpty() ? tr("A goal is something you want to finish: a number to reach, a date, or a few milestones. Put tasks under it, and the ring shows how far you’ve come.") : QString();
    if (!groups().isEmpty())
        return {};
    if (m_view == u"today")
        return tr("Nothing due today.");
    if (m_view == u"upcoming")
        return tr("Nothing coming up.");
    if (m_view == u"inbox")
        return tr("Everything is filed.");
    if (m_view == u"bots")
        return tr("No bot has a task of its own.");
    return tr("No tasks in this list.");
}

QVariantList TasksPage::lists() const {
    QVariantList out;
    for (const Todo::List &l : m_book.lists)
        out << QVariantMap{{"id", l.id}, {"name", l.name}, {"color", l.color}};
    return out;
}

QVariantList TasksPage::goalChoices() const {
    QVariantList out;
    for (const Todo::Goal &g : m_book.goals) {
        if (g.status != u"active" && g.status != u"paused")
            continue;
        QVariantList milestones;
        for (const Todo::Milestone &m : g.milestones)
            milestones << QVariantMap{{"id", m.id}, {"title", m.title}};
        out << QVariantMap{{"id", g.id}, {"title", g.title}, {"color", g.color}, {"milestones", milestones}};
    }
    return out;
}

QVariantMap TasksPage::taskDetail() const {
    for (const Todo::Task &t : m_book.tasks) {
        if (t.id != m_openTask)
            continue;
        QString day, time;
        if (const auto w = Todo::when(t.due, m_zone)) {
            day = Todo::dayKey(w->day);
            if (w->hasTime())
                time = w->at.toTimeZone(m_zone).time().toString(QStringLiteral("HH:mm"));
        }
        QString who;
        if (t.who == u"bot")
            who = tr("%1 does this one").arg(botName(t.bot));
        else if (t.who == u"together")
            who = tr("You and %1 share it").arg(botName(t.bot));
        return {{"id", t.id}, {"title", t.title}, {"notes", t.notes}, {"day", day}, {"time", time}, {"list", t.section},
                {"goal", t.goal}, {"milestone", t.milestone}, {"priority", t.priority}, {"repeat", t.repeat}, {"done", t.done()},
                {"who", who}, {"mine", t.who == u"me"}, {"statusNote", t.statusNote},
                {"steps", t.steps > 0 ? tr("%1 of %2 steps done").arg(t.stepsDone).arg(t.steps) : QString()}};
    }
    return {};
}

QVariantMap TasksPage::goalDetail() const {
    for (const Todo::Goal &g : m_book.goals) {
        if (g.id != m_openGoal)
            continue;
        const QDate today = now().toTimeZone(m_zone).date();
        const auto f = Todo::fraction(g, m_book.tasks);
        const auto p = Todo::pace(g, m_book.tasks, today);
        const Todo::Group open{QStringLiteral("open"), {}, {}, 0};
        QVariantList milestones;
        for (const Todo::Milestone &m : g.milestones) {
            QVariantList rows;
            const QList<Todo::Task> under = Todo::tasksOf(g, m.id, m_book.tasks);
            for (const Todo::Task &t : under)
                rows << rowMap(t, open);
            const int done = int(std::count_if(under.cbegin(), under.cend(), [](const Todo::Task &t) { return t.done(); }));
            const auto mdue = Todo::when(m.due, m_zone);
            milestones << QVariantMap{{"id", m.id}, {"title", m.title}, {"done", m.done},
                                      {"count", under.isEmpty() ? QString() : tr("%1 of %2").arg(done).arg(under.size())},
                                      {"due", mdue ? Todo::monthDay(mdue->day, today) : QString()}, {"rows", rows}};
        }
        QVariantList loose;
        for (const Todo::Task &t : Todo::looseTasks(g, m_book.tasks))
            loose << rowMap(t, open);
        QVariantMap measure;
        if (g.measure)
            measure = {{"unit", g.measure->unit}, {"start", g.measure->start}, {"target", g.measure->target}, {"now", g.measure->now},
                       {"words", Todo::measureWords(*g.measure, true)}};
        QVariantMap offer;
        if (const auto o = Todo::offer(g, m_book.tasks, m_notYet))
            offer = {{"text", o->text}, {"yes", o->yes}};
        return {{"id", g.id}, {"title", g.title}, {"why", g.why}, {"color", g.color}, {"status", g.status},
                {"statusLine", Todo::statusLine(g, today, m_zone)}, {"due", g.due.left(10)}, {"dateRow", Todo::dateRow(g, today)},
                {"left", Todo::left(g, today)}, {"fraction", f ? *f : -1.0}, {"percent", f ? Todo::percent(*f) : QString()},
                {"barLine", Todo::barLine(g, m_book.tasks, today)}, {"pace", p ? p->words : QString()},
                {"paceTone", p ? p->tone : QString()}, {"measure", measure}, {"milestones", milestones}, {"loose", loose},
                {"offer", offer}};
    }
    return {};
}

// ---- Tasks

bool TasksPage::addTask(const QString &title, const QString &goal, const QString &milestone) {
    const QString name = title.trimmed();
    if (!m_client || name.isEmpty() || !m_available)
        return false;
    QJsonObject body{{"title", name.left(200)}};
    if (!goal.isEmpty()) {
        body.insert("goal", goal);
        if (!milestone.isEmpty())
            body.insert("milestone", milestone);
    } else if (m_view == u"today") {
        body.insert("due", Todo::dayKey(now().toTimeZone(m_zone).date()));
    } else if (m_view.startsWith(QLatin1String("list:"))) {
        body.insert("section", m_view.mid(5));
    }
    ++m_writes;
    const int generation = m_generation;
    m_client->post(base() + QStringLiteral("/tasks"), {}, body, [this, generation, name](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status != 200) {
            emit failed(tr("Couldn’t add %1").arg(name), reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
            return;
        }
        applyTask(QJsonDocument::fromJson(answer).object());
    });
    return true;
}

bool TasksPage::begin(const QString &kind, const QString &id, const QJsonObject &fields) {
    const QString key = kind + QLatin1Char(':') + id;
    if (m_inFlight.contains(key)) {
        m_queued[key] << fields;
        return false;
    }
    m_inFlight << key;
    return true;
}

void TasksPage::finish(const QString &kind, const QString &id, const QJsonObject &answer) {
    const QString key = kind + QLatin1Char(':') + id;
    QList<QJsonObject> waiting = m_queued.take(key);
    m_inFlight.remove(key);
    // What is still to go shows on top of the answer, then goes, as one change, on the answer's rev.
    QJsonObject shown = answer.isEmpty() ? (kind == u"task" ? m_taskJson.value(id) : m_goalJson.value(id)) : answer;
    QJsonObject fields;
    for (const QJsonObject &f : waiting)
        for (auto it = f.begin(); it != f.end(); ++it)
            fields.insert(it.key(), it.value());
    if (fields.isEmpty()) {
        if (!answer.isEmpty())
            kind == u"task" ? applyTask(answer) : applyGoal(answer);
        return;
    }
    QJsonObject mine = shown;
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (it.key() != u"measure_now")
            mine.insert(it.key(), it.value());
    if (kind == u"task") {
        applyTask(mine);
        m_taskJson.insert(id, mine);
        patchTask(id, fields, shown);
    } else {
        applyGoal(mine);
        m_goalJson.insert(id, mine);
        patchGoal(id, fields, shown);
    }
}

void TasksPage::patchTask(const QString &id, const QJsonObject &fields, const QJsonObject &before, int attempt) {
    if (attempt == 0) {
        if (!begin(QStringLiteral("task"), id, fields))
            return;
        m_taskJson[id].insert("rev", before.value("rev"));
    }
    QJsonObject body = fields;
    body.insert("rev", before.value("rev").toInt());
    ++m_writes;
    const int generation = m_generation;
    m_client->send("PATCH", base() + QStringLiteral("/tasks/") + segment(id), {}, body,
                   [this, generation, id, fields, before, attempt](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status == 200) {
            finish(QStringLiteral("task"), id, QJsonDocument::fromJson(answer).object());
            return;
        }
        if (status == 409) {
            const QJsonObject theirs = current(answer, QStringLiteral("task"));
            bool same = false;
            for (auto it = fields.begin(); it != fields.end(); ++it)
                if (theirs.value(it.key()) != before.value(it.key()))
                    same = true;
            if (same || attempt > 0 || theirs.isEmpty()) {
                // The other edit touched what this one did: it stands.
                emit notice(tr("“%1” was changed on another device").arg(theirs.value("title").toString(before.value("title").toString())));
                finish(QStringLiteral("task"), id, theirs);
                return;
            }
            QJsonObject mine = theirs;
            for (auto it = fields.begin(); it != fields.end(); ++it)
                mine.insert(it.key(), it.value());
            applyTask(mine);
            m_taskJson[id].insert("rev", theirs.value("rev"));
            patchTask(id, fields, theirs, attempt + 1);
            return;
        }
        finish(QStringLiteral("task"), id, before);
        emit failed(tr("Couldn’t change %1").arg(before.value("title").toString()),
                    reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
    });
}

void TasksPage::setDone(const QString &id, bool done) {
    if (!m_client || !m_taskJson.contains(id))
        return;
    const QJsonObject before = m_taskJson.value(id);
    if ((before.value("status").toString() == u"done") == done)
        return;
    const QJsonObject fields{{"status", done ? "done" : "open"}};
    QJsonObject mine = before;
    mine.insert("status", fields.value("status"));
    mine.insert("done_at", done ? QJsonValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODate)) : QJsonValue(QJsonValue::Null));
    applyTask(mine);
    patchTask(id, fields, before);
}

void TasksPage::updateTask(const QString &id, const QVariantMap &edit) {
    if (!m_client || !m_taskJson.contains(id))
        return;
    const QJsonObject before = m_taskJson.value(id);
    const Todo::Task t = Todo::task(before);
    QJsonObject fields;
    if (edit.contains("title")) {
        const QString title = edit.value("title").toString().trimmed().left(200);
        if (!title.isEmpty() && title != t.title)
            fields.insert("title", title);
    }
    if (edit.contains("notes") && edit.value("notes").toString() != t.notes)
        fields.insert("notes", edit.value("notes").toString().left(4000));
    if (edit.contains("day") || edit.contains("time")) {
        const auto was = Todo::when(t.due, m_zone);
        const QString day = edit.contains("day") ? edit.value("day").toString().trimmed()
                                                 : (was ? Todo::dayKey(was->day) : QString());
        const QString time = edit.contains("time") ? edit.value("time").toString().trimmed()
                                                   : (was && was->hasTime() ? was->at.toTimeZone(m_zone).time().toString("HH:mm") : QString());
        QString due;
        const QDate d = QDate::fromString(day, Qt::ISODate);
        if (d.isValid()) {
            const QTime clock = QTime::fromString(time, QStringLiteral("HH:mm"));
            due = clock.isValid() ? QDateTime(d, clock, m_zone).toString(Qt::ISODate) : day;
        }
        if (due != t.due)
            fields.insert("due", optional(due));
    }
    if (edit.contains("list") && edit.value("list").toString() != t.section)
        fields.insert("section", optional(edit.value("list").toString()));
    if (edit.contains("goal") && edit.value("goal").toString() != t.goal) {
        fields.insert("goal", optional(edit.value("goal").toString()));
        fields.insert("milestone", optional(edit.value("goal").toString().isEmpty() ? QString() : edit.value("milestone").toString()));
    } else if (edit.contains("milestone") && edit.value("milestone").toString() != t.milestone && !t.goal.isEmpty()) {
        fields.insert("milestone", optional(edit.value("milestone").toString()));
    }
    if (edit.contains("priority") && edit.value("priority").toInt() != t.priority)
        fields.insert("priority", qBound(0, edit.value("priority").toInt(), 3));
    if (edit.contains("repeat") && edit.value("repeat").toString() != t.repeat && t.who == u"me")
        fields.insert("repeat", optional(edit.value("repeat").toString()));
    if (fields.isEmpty())
        return;
    QJsonObject mine = before;
    for (auto it = fields.begin(); it != fields.end(); ++it)
        mine.insert(it.key(), it.value());
    applyTask(mine);
    patchTask(id, fields, before);
}

void TasksPage::deleteTask(const QString &id) {
    if (!m_client || !m_taskJson.contains(id))
        return;
    const QJsonObject before = m_taskJson.take(id);
    m_book.tasks.erase(std::remove_if(m_book.tasks.begin(), m_book.tasks.end(), [&](const Todo::Task &t) { return t.id == id; }),
                       m_book.tasks.end());
    if (m_openTask == id)
        m_openTask.clear();
    m_undo = {{"id", id}, {"title", before.value("title").toString()}};
    m_undoBody = {};
    for (const char *key : {"title", "notes", "due", "repeat", "section", "priority", "tags", "starts", "goal", "milestone", "who", "bot"})
        if (before.contains(key) && !before.value(key).isNull())
            m_undoBody.insert(key, before.value(key));
    emit undoChanged();
    emitAll();
    // Undo is offered for a few seconds.
    QTimer::singleShot(8000, this, [this, id] {
        if (m_undo.value("id").toString() == id) {
            m_undo.clear();
            emit undoChanged();
        }
    });
    ++m_writes;
    const int generation = m_generation;
    m_client->send("DELETE", base() + QStringLiteral("/tasks/") + segment(id), {}, {},
                   [this, generation, before](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status == 200 || status == 404)
            return;
        applyTask(before);
        m_undo.clear();
        emit undoChanged();
        emit failed(tr("Couldn’t delete %1").arg(before.value("title").toString()),
                    reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
    });
}

void TasksPage::undoDelete() {
    if (!m_client || m_undo.isEmpty())
        return;
    const QJsonObject body = m_undoBody;
    const QString title = m_undo.value("title").toString();
    m_undo.clear();
    emit undoChanged();
    ++m_writes;
    const int generation = m_generation;
    m_client->post(base() + QStringLiteral("/tasks"), {}, body, [this, generation, title](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status != 200) {
            emit failed(tr("Couldn’t put back %1").arg(title), reason(answer, QString()));
            return;
        }
        applyTask(QJsonDocument::fromJson(answer).object());
    });
}

void TasksPage::openTaskSheet(const QString &id) {
    if (!findTask(id))
        return;
    m_openTask = id;
    emit detailChanged();
}

void TasksPage::closeTask() {
    if (m_openTask.isEmpty())
        return;
    m_openTask.clear();
    emit detailChanged();
}

// ---- Goals

bool TasksPage::addGoal(const QVariantMap &fields) {
    const QString title = fields.value("title").toString().trimmed();
    if (!m_client || title.isEmpty() || !m_book.goalsKept)
        return false;
    QJsonObject body{{"title", title.left(200)}};
    const QString why = fields.value("why").toString().trimmed();
    if (!why.isEmpty())
        body.insert("why", why.left(300));
    const QDate due = QDate::fromString(fields.value("due").toString().trimmed(), Qt::ISODate);
    if (due.isValid())
        body.insert("due", due.toString(Qt::ISODate));
    const QString color = fields.value("color").toString();
    body.insert("color", Todo::colors().contains(color) ? color : nextColor());
    bool hasTarget = false;
    const double target = fields.value("target").toString().trimmed().toDouble(&hasTarget);
    if (hasTarget) {
        const double start = fields.value("start").toString().trimmed().toDouble();
        body.insert("measure", QJsonObject{{"unit", fields.value("unit").toString().trimmed().left(20)}, {"start", start},
                                           {"target", target}, {"now", start}});
    }
    QJsonArray milestones;
    for (const QVariant &m : fields.value("milestones").toList())
        if (!m.toString().trimmed().isEmpty())
            milestones << QJsonObject{{"title", m.toString().trimmed().left(120)}};
    if (!milestones.isEmpty())
        body.insert("milestones", milestones);
    ++m_writes;
    const int generation = m_generation;
    m_client->post(base() + QStringLiteral("/goals"), {}, body, [this, generation, title](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status != 200) {
            emit failed(tr("Couldn’t add %1").arg(title), reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
            return;
        }
        const QJsonObject goal = QJsonDocument::fromJson(answer).object();
        applyGoal(goal);
        m_openGoal = goal.value("id").toString();
        emit detailChanged();
    });
    return true;
}

void TasksPage::patchGoal(const QString &id, const QJsonObject &fields, const QJsonObject &before, int attempt) {
    if (attempt == 0) {
        if (!begin(QStringLiteral("goal"), id, fields))
            return;
        m_goalJson[id].insert("rev", before.value("rev"));
    }
    QJsonObject body = fields;
    body.insert("rev", before.value("rev").toInt());
    ++m_writes;
    const int generation = m_generation;
    m_client->send("PATCH", base() + QStringLiteral("/goals/") + segment(id), {}, body,
                   [this, generation, id, fields, before, attempt](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status == 200) {
            finish(QStringLiteral("goal"), id, QJsonDocument::fromJson(answer).object());
            return;
        }
        if (status == 409) {
            const QJsonObject theirs = current(answer, QStringLiteral("goal"));
            bool same = false;
            for (auto it = fields.begin(); it != fields.end(); ++it) {
                const QString key = it.key() == u"measure_now" ? QStringLiteral("measure") : it.key();
                if (theirs.value(key) != before.value(key))
                    same = true;
            }
            if (same || attempt > 0 || theirs.isEmpty()) {
                emit notice(tr("“%1” was changed on another device").arg(theirs.value("title").toString(before.value("title").toString())));
                finish(QStringLiteral("goal"), id, theirs);
                return;
            }
            QJsonObject mine = theirs;
            for (auto it = fields.begin(); it != fields.end(); ++it)
                if (it.key() != u"measure_now")
                    mine.insert(it.key(), it.value());
            applyGoal(mine);
            m_goalJson[id].insert("rev", theirs.value("rev"));
            patchGoal(id, fields, theirs, attempt + 1);
            return;
        }
        finish(QStringLiteral("goal"), id, before);
        emit failed(tr("Couldn’t change %1").arg(before.value("title").toString()),
                    reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
    });
}

void TasksPage::updateGoal(const QString &id, const QVariantMap &edit) {
    if (!m_client || !m_goalJson.contains(id))
        return;
    const QJsonObject before = m_goalJson.value(id);
    const Todo::Goal g = Todo::goal(before);
    QJsonObject fields;
    if (edit.contains("title")) {
        const QString title = edit.value("title").toString().trimmed().left(200);
        if (!title.isEmpty() && title != g.title)
            fields.insert("title", title);
    }
    if (edit.contains("why") && edit.value("why").toString().trimmed() != g.why)
        fields.insert("why", edit.value("why").toString().trimmed().left(300));
    if (edit.contains("due")) {
        const QDate due = QDate::fromString(edit.value("due").toString().trimmed(), Qt::ISODate);
        const QString next = due.isValid() ? due.toString(Qt::ISODate) : QString();
        if (next != g.due.left(10))
            fields.insert("due", optional(next));
    }
    if (edit.contains("color") && Todo::colors().contains(edit.value("color").toString()) && edit.value("color").toString() != g.color)
        fields.insert("color", edit.value("color").toString());
    if (fields.isEmpty())
        return;
    QJsonObject mine = before;
    for (auto it = fields.begin(); it != fields.end(); ++it)
        mine.insert(it.key(), it.value());
    applyGoal(mine);
    patchGoal(id, fields, before);
}

void TasksPage::setGoalStatus(const QString &id, const QString &status) {
    if (!m_client || !m_goalJson.contains(id)
        || !QStringList{"active", "paused", "achieved", "let_go"}.contains(status))
        return;
    const QJsonObject before = m_goalJson.value(id);
    if (before.value("status").toString() == status)
        return;
    QJsonObject mine = before;
    mine.insert("status", status);
    mine.insert("status_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    applyGoal(mine);
    patchGoal(id, {{"status", status}}, before);
    const QString title = before.value("title").toString();
    if (status == u"achieved")
        emit notice(tr("%1 achieved").arg(title));
}

void TasksPage::setMeasure(const QString &id, double value) {
    if (!m_client || !m_goalJson.contains(id))
        return;
    const QJsonObject before = m_goalJson.value(id);
    if (!before.value("measure").isObject() || before.value("measure").toObject().value("now").toDouble() == value)
        return;
    QJsonObject mine = before;
    QJsonObject measure = mine.value("measure").toObject();
    measure.insert("now", value);
    mine.insert("measure", measure);
    applyGoal(mine);
    patchGoal(id, {{"measure_now", value}}, before);
}

void TasksPage::setMilestoneDone(const QString &goal, const QString &milestone, bool done) {
    if (!m_client || !m_goalJson.contains(goal))
        return;
    const QJsonObject before = m_goalJson.value(goal);
    QJsonArray list;
    bool found = false;
    for (const QJsonValue &v : before.value("milestones").toArray()) {
        QJsonObject m = v.toObject();
        if (m.value("id").toString() == milestone) {
            found = m.value("done").toBool() != done;
            m.insert("done", done);
        }
        list << QJsonObject{{"id", m.value("id")}, {"title", m.value("title")}, {"due", m.value("due")}, {"done", m.value("done")}};
    }
    if (!found)
        return;
    QJsonObject mine = before;
    QJsonArray shown;
    for (const QJsonValue &v : before.value("milestones").toArray()) {
        QJsonObject m = v.toObject();
        if (m.value("id").toString() == milestone)
            m.insert("done", done);
        shown << m;
    }
    mine.insert("milestones", shown);
    applyGoal(mine);
    patchGoal(goal, {{"milestones", list}}, before);
}

void TasksPage::addMilestone(const QString &goal, const QString &title) {
    const QString name = title.trimmed().left(120);
    if (!m_client || !m_goalJson.contains(goal) || name.isEmpty())
        return;
    const QJsonObject before = m_goalJson.value(goal);
    QJsonArray list;
    for (const QJsonValue &v : before.value("milestones").toArray()) {
        const QJsonObject m = v.toObject();
        list << QJsonObject{{"id", m.value("id")}, {"title", m.value("title")}, {"due", m.value("due")}, {"done", m.value("done")}};
    }
    if (list.size() >= 30)
        return;
    list << QJsonObject{{"title", name}};
    patchGoal(goal, {{"milestones", list}}, before);
}

void TasksPage::deleteGoal(const QString &id) {
    if (!m_client || !m_goalJson.contains(id))
        return;
    const QJsonObject before = m_goalJson.take(id);
    m_book.goals.erase(std::remove_if(m_book.goals.begin(), m_book.goals.end(), [&](const Todo::Goal &g) { return g.id == id; }),
                       m_book.goals.end());
    for (Todo::Task &t : m_book.tasks)
        if (t.goal == id) {
            t.goal.clear();
            t.milestone.clear();
        }
    if (m_openGoal == id)
        m_openGoal.clear();
    emitAll();
    ++m_writes;
    const int generation = m_generation;
    m_client->send("DELETE", base() + QStringLiteral("/goals/") + segment(id), {}, {},
                   [this, generation, before](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        --m_writes;
        if (status == 200 || status == 404) {
            emit notice(tr("Deleted %1").arg(before.value("title").toString()));
            load(true);
            return;
        }
        applyGoal(before);
        emit failed(tr("Couldn’t delete %1").arg(before.value("title").toString()),
                    reason(answer, status == 0 ? tr("Your gateway didn’t answer.") : QString()));
    });
}

void TasksPage::answerOffer(const QString &goal, bool yes) {
    const Todo::Goal *g = findGoal(goal);
    if (!g)
        return;
    const auto o = Todo::offer(*g, m_book.tasks, m_notYet);
    if (!o)
        return;
    if (!yes) {
        m_notYet.insert(o->key, o->signature);
        emit detailChanged();
        emit changed();
        return;
    }
    if (o->kind == u"milestone")
        setMilestoneDone(goal, o->milestone, true);
    else
        setGoalStatus(goal, QStringLiteral("achieved"));
}

void TasksPage::openGoalPage(const QString &id) {
    if (!findGoal(id))
        return;
    m_openGoal = id;
    emit detailChanged();
}

void TasksPage::closeGoal() {
    if (m_openGoal.isEmpty())
        return;
    m_openGoal.clear();
    emit detailChanged();
}

QJsonObject TasksPage::goalJson(const Todo::Goal &g) const { return m_goalJson.value(g.id); }
