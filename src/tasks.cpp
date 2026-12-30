// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "tasks.h"

#include <QJsonArray>
#include <QLocale>
#include <QMap>
#include <QObject>
#include <algorithm>
#include <cmath>

namespace Todo {

namespace {

QString text(const QJsonValue &v) { return v.isString() ? v.toString().trimmed() : QString(); }

const QStringList Months{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const QStringList Days{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

QDateTime moment(const QString &raw, const QTimeZone &zone) {
    if (raw.isEmpty())
        return {};
    QDateTime at = QDateTime::fromString(raw, Qt::ISODateWithMs);
    if (!at.isValid())
        at = QDateTime::fromString(raw, Qt::ISODate);
    return at.isValid() ? at.toTimeZone(zone) : QDateTime();
}

std::optional<QDate> dueDay(const Task &t, const QTimeZone &zone) {
    const auto w = when(t.due, zone);
    return w ? std::optional<QDate>(w->day) : std::nullopt;
}

std::optional<QDate> startDay(const Task &t) {
    const QDate d = QDate::fromString(t.starts.left(10), Qt::ISODate);
    return d.isValid() ? std::optional<QDate>(d) : std::nullopt;
}

QDateTime dueAt(const Task &t, const QTimeZone &zone) {
    const auto w = when(t.due, zone);
    if (!w)
        return QDateTime(QDate(9999, 12, 31), QTime(0, 0), zone);
    return w->hasTime() ? w->at : QDateTime(w->day, QTime(0, 0), zone);
}

bool deferred(const Task &t, const QDate &today) {
    if (t.status == u"needs_you")
        return false;
    const auto start = startDay(t);
    return start && *start > today;
}

bool inYourDay(const Task &t, const QDateTime &now, const QTimeZone &zone) {
    return !t.botsOwn() || waitsOnYou(t, now, zone);
}

int priorityRank(const Task &t) { return t.priority == 0 ? 4 : t.priority; }

void byDue(QList<Task> &items, const QTimeZone &zone) {
    std::stable_sort(items.begin(), items.end(), [&](const Task &a, const Task &b) {
        const QDateTime da = dueAt(a, zone), db = dueAt(b, zone);
        if (da != db)
            return da < db;
        return a.createdAt != b.createdAt ? a.createdAt < b.createdAt : a.id < b.id;
    });
}

void byToday(QList<Task> &items, const QTimeZone &zone) {
    std::stable_sort(items.begin(), items.end(), [&](const Task &a, const Task &b) {
        if (priorityRank(a) != priorityRank(b))
            return priorityRank(a) < priorityRank(b);
        const QDateTime da = dueAt(a, zone), db = dueAt(b, zone);
        if (da != db)
            return da < db;
        return a.position != b.position ? a.position < b.position : a.id < b.id;
    });
}

void byOrder(QList<Task> &items) {
    std::stable_sort(items.begin(), items.end(), [](const Task &a, const Task &b) {
        return a.position != b.position ? a.position < b.position : a.id < b.id;
    });
}

void newestDone(QList<Task> &items) {
    std::stable_sort(items.begin(), items.end(), [](const Task &a, const Task &b) {
        const QString fa = a.doneAt.isEmpty() ? a.updatedAt : a.doneAt, fb = b.doneAt.isEmpty() ? b.updatedAt : b.doneAt;
        return fa != fb ? fa > fb : a.id > b.id;
    });
}

// A bot added it and nobody touched it for two weeks.
bool stale(const Task &t, const QDateTime &now, const QTimeZone &zone) {
    if (t.createdBy.isEmpty() || t.createdBy == u"you")
        return false;
    const QDateTime touched = moment(t.updatedAt.isEmpty() ? t.createdAt : t.updatedAt, zone);
    return touched.isValid() && touched.daysTo(now) >= 14;
}

int days(const QDate &from, const QDate &to) { return int(from.daysTo(to)); }

std::optional<QDate> goalDue(const Goal &g) {
    const QDate d = QDate::fromString(g.due.left(10), Qt::ISODate);
    return d.isValid() ? std::optional<QDate>(d) : std::nullopt;
}

} // namespace

// ---- Reading

Task task(const QJsonObject &o) {
    Task t;
    t.raw = o;
    t.id = text(o.value("id"));
    t.rev = o.value("rev").toInt();
    t.title = text(o.value("title"));
    t.notes = o.value("notes").toString();
    t.who = text(o.value("who"));
    if (t.who.isEmpty())
        t.who = QStringLiteral("me");
    t.bot = text(o.value("bot"));
    t.status = text(o.value("status"));
    if (t.status.isEmpty())
        t.status = QStringLiteral("open");
    t.statusNote = text(o.value("status_note"));
    t.due = text(o.value("due"));
    t.repeat = text(o.value("repeat"));
    t.section = text(o.value("section"));
    t.position = o.value("position").toDouble();
    t.priority = qBound(0, o.value("priority").toInt(), 3);
    for (const QJsonValue &tag : o.value("tags").toArray())
        if (!text(tag).isEmpty())
            t.tags << text(tag);
    t.starts = text(o.value("starts"));
    t.goal = text(o.value("goal"));
    t.milestone = text(o.value("milestone"));
    t.createdAt = text(o.value("created_at"));
    t.updatedAt = text(o.value("updated_at"));
    t.doneAt = text(o.value("done_at"));
    t.createdBy = text(o.value("created_by"));
    for (const QJsonValue &step : o.value("steps").toArray()) {
        ++t.steps;
        if (step.toObject().value("done").toBool())
            ++t.stepsDone;
    }
    return t;
}

Goal goal(const QJsonObject &o) {
    Goal g;
    g.id = text(o.value("id"));
    g.rev = o.value("rev").toInt();
    g.title = text(o.value("title"));
    g.why = text(o.value("why"));
    g.status = text(o.value("status"));
    if (g.status.isEmpty())
        g.status = QStringLiteral("active");
    g.statusAt = text(o.value("status_at"));
    g.color = text(o.value("color"));
    if (!colors().contains(g.color))
        g.color = QStringLiteral("blue");
    g.due = text(o.value("due"));
    g.position = o.value("position").toDouble();
    if (o.value("measure").isObject()) {
        const QJsonObject m = o.value("measure").toObject();
        g.measure = Measure{m.value("unit").toString(), m.value("start").toDouble(), m.value("target").toDouble(),
                            m.value("now").toDouble(m.value("start").toDouble())};
    }
    for (const QJsonValue &v : o.value("milestones").toArray()) {
        const QJsonObject m = v.toObject();
        if (text(m.value("id")).isEmpty())
            continue;
        g.milestones << Milestone{text(m.value("id")), text(m.value("title")), text(m.value("due")), m.value("done").toBool(),
                                  text(m.value("done_at"))};
    }
    g.createdAt = text(o.value("created_at"));
    g.updatedAt = text(o.value("updated_at"));
    return g;
}

List list(const QJsonObject &o) {
    List l;
    l.id = text(o.value("id"));
    l.name = text(o.value("name"));
    l.color = text(o.value("color"));
    l.icon = text(o.value("icon"));
    l.inToday = !o.contains("today") || o.value("today").toBool(true);
    return l;
}

Book book(const QJsonObject &answer, bool *unchanged) {
    Book b;
    b.rev = answer.value("rev").toInt();
    if (unchanged)
        *unchanged = answer.value("unchanged").toBool();
    for (const QJsonValue &v : answer.value("tasks").toArray()) {
        Task t = task(v.toObject());
        if (!t.id.isEmpty())
            b.tasks << t;
    }
    b.goalsKept = answer.contains("goals");
    for (const QJsonValue &v : answer.value("goals").toArray()) {
        Goal g = goal(v.toObject());
        if (!g.id.isEmpty())
            b.goals << g;
    }
    for (const QJsonValue &v : answer.value("sections").toArray()) {
        List l = list(v.toObject());
        if (!l.id.isEmpty() && !l.name.isEmpty())
            b.lists << l;
    }
    return b;
}

// ---- Words

std::optional<When> when(const QString &raw, const QTimeZone &zone) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return std::nullopt;
    if (trimmed.size() == 10) {
        const QDate d = QDate::fromString(trimmed, Qt::ISODate);
        if (d.isValid())
            return When{d, {}};
    }
    const QDateTime at = moment(trimmed, zone);
    if (!at.isValid())
        return std::nullopt;
    return When{at.date(), at};
}

QString dayKey(const QDate &day) { return day.toString(Qt::ISODate); }

QString dayWord(const QDate &day, const QDate &today) {
    const int n = days(today, day);
    if (n == 0)
        return QObject::tr("Today");
    if (n == 1)
        return QObject::tr("Tomorrow");
    if (n == -1)
        return QObject::tr("Yesterday");
    QString out = Months.at(day.month() - 1) + QLatin1Char(' ') + QString::number(day.day());
    if (day.year() != today.year())
        out += QStringLiteral(", ") + QString::number(day.year());
    return out;
}

QString monthDay(const QDate &day, const QDate &today) {
    QString out = Months.at(day.month() - 1) + QLatin1Char(' ') + QString::number(day.day());
    if (day.year() != today.year())
        out += QStringLiteral(", ") + QString::number(day.year());
    return out;
}

QString soon(const QDate &day, const QDate &today) {
    const int n = days(today, day);
    if (n >= 2 && n <= 6)
        return Days.at(day.dayOfWeek() - 1);
    return dayWord(day, today);
}

QString fullDay(const QDate &day, const QDate &today) {
    QString out = Days.at(day.dayOfWeek() - 1) + QStringLiteral(", ") + Months.at(day.month() - 1) + QLatin1Char(' ')
                  + QString::number(day.day());
    if (day.year() != today.year())
        out += QStringLiteral(", ") + QString::number(day.year());
    return out;
}

QString clock(const QDateTime &at, const QTimeZone &zone) {
    const QTime t = at.toTimeZone(zone).time();
    const int twelve = t.hour() % 12 == 0 ? 12 : t.hour() % 12;
    return QStringLiteral("%1:%2 %3").arg(twelve).arg(t.minute(), 2, 10, QLatin1Char('0')).arg(t.hour() < 12 ? "AM" : "PM");
}

QString priorityWord(int priority) {
    switch (priority) {
    case 1: return QObject::tr("High");
    case 2: return QObject::tr("Medium");
    case 3: return QObject::tr("Low");
    default: return QObject::tr("None");
    }
}

// ---- Views

bool waitsOnYou(const Task &t, const QDateTime &now, const QTimeZone &zone) {
    const QDate today = now.toTimeZone(zone).date();
    if (deferred(t, today))
        return false;
    if (t.status != u"ready")
        return t.status == u"needs_you";
    if (!t.botsOwn())
        return true;
    const auto due = dueDay(t, zone);
    return !(due && *due > today);
}

bool showsBots(const QList<Task> &tasks) {
    return std::any_of(tasks.cbegin(), tasks.cend(), [](const Task &t) { return t.botsOwn(); });
}

QList<Group> groups(const QList<Task> &tasks, const QString &view, const QList<List> &lists, const QSet<QString> &paused,
                    const QDateTime &now, const QTimeZone &zone) {
    const QDate today = now.toTimeZone(zone).date();
    QSet<QString> known;
    for (const List &l : lists)
        known << l.id;
    const auto waits = [&](const Task &t) { const auto s = startDay(t); return s && *s > today; };
    const auto started = [&](const Task &t) { const auto s = startDay(t); return s && *s <= today; };
    QList<Group> out;
    const auto add = [&](const QString &kind, const QString &key, const QList<Task> &items) {
        if (!items.isEmpty())
            out << Group{kind, key, items, 0};
    };
    QList<Task> open, done;
    for (const Task &t : tasks)
        (t.done() ? done : open) << t;

    if (view == u"today") {
        QList<Task> mine, overdue, todays, waiting, finished;
        for (const Task &t : open)
            if (!deferred(t, today) && inYourDay(t, now, zone))
                mine << t;
        QSet<QString> dated;
        for (const Task &t : mine) {
            if (waits(t))
                continue;
            const auto due = dueDay(t, zone);
            if (due && *due < today) {
                overdue << t;
                dated << t.id;
            } else if ((due && *due == today) || (started(t) && (!due || *due > today))) {
                todays << t;
                dated << t.id;
            }
        }
        byDue(overdue, zone);
        byToday(todays, zone);
        add(QStringLiteral("overdue"), {}, overdue);
        add(QStringLiteral("today"), {}, todays);
        for (const Task &t : mine)
            if (waitsOnYou(t, now, zone) && !dated.contains(t.id))
                waiting << t;
        std::stable_sort(waiting.begin(), waiting.end(), [](const Task &a, const Task &b) { return a.updatedAt > b.updatedAt; });
        add(QStringLiteral("waiting"), {}, waiting);
        QSet<QString> shown = dated;
        for (const Task &t : waiting)
            shown << t.id;
        for (const List &l : lists) {
            if (!l.inToday)
                continue;
            QList<Task> rest;
            for (const Task &t : mine) {
                const auto due = dueDay(t, zone);
                if (t.section == l.id && !t.botsOwn() && !shown.contains(t.id) && !waits(t) && (!due || *due <= today)
                    && !paused.contains(t.goal))
                    rest << t;
            }
            if (rest.isEmpty())
                continue;
            byOrder(rest);
            out << Group{QStringLiteral("next"), l.id, rest.mid(0, 3), int(qMax<qsizetype>(0, rest.size() - 3))};
        }
        for (const Task &t : done) {
            const QDateTime at = moment(t.doneAt.isEmpty() ? t.updatedAt : t.doneAt, zone);
            if (!t.botsOwn() && at.isValid() && at.date() == today)
                finished << t;
        }
        newestDone(finished);
        add(QStringLiteral("done"), {}, finished);
    } else if (view == u"upcoming") {
        QMap<QString, QList<Task>> byDay;
        for (const Task &t : open) {
            if (!inYourDay(t, now, zone))
                continue;
            std::optional<QDate> day;
            if (waits(t))
                day = startDay(t);
            else if (!started(t)) {
                const auto due = dueDay(t, zone);
                if (due && *due > today)
                    day = due;
            }
            if (day)
                byDay[dayKey(*day)] << t;
        }
        for (auto it = byDay.begin(); it != byDay.end(); ++it) {
            byDue(it.value(), zone);
            add(QStringLiteral("day"), it.key(), it.value());
        }
    } else if (view == u"inbox") {
        QList<Task> fresh, old, finished;
        for (const Task &t : open)
            if (!t.botsOwn() && !known.contains(t.section))
                (stale(t, now, zone) ? old : fresh) << t;
        std::stable_sort(fresh.begin(), fresh.end(), [](const Task &a, const Task &b) {
            return a.createdAt != b.createdAt ? a.createdAt > b.createdAt : a.id > b.id;
        });
        std::stable_sort(old.begin(), old.end(), [](const Task &a, const Task &b) { return a.updatedAt < b.updatedAt; });
        add(QStringLiteral("open"), {}, fresh);
        add(QStringLiteral("stale"), {}, old);
        for (const Task &t : done)
            if (!t.botsOwn() && !known.contains(t.section))
                finished << t;
        newestDone(finished);
        add(QStringLiteral("done"), {}, finished);
    } else if (view.startsWith(QLatin1String("list:"))) {
        const QString id = view.mid(5);
        QList<Task> mine, finished;
        for (const Task &t : open)
            if (t.section == id)
                mine << t;
        for (const Task &t : done)
            if (t.section == id)
                finished << t;
        byOrder(mine);
        newestDone(finished);
        add(QStringLiteral("open"), {}, mine);
        add(QStringLiteral("done"), {}, finished);
    } else if (view == u"bots") {
        QMap<QString, QList<Task>> byBot;
        QList<Task> finished;
        for (const Task &t : open)
            if (t.botsOwn())
                byBot[t.bot.isEmpty() ? QStringLiteral("default") : t.bot] << t;
        for (auto it = byBot.begin(); it != byBot.end(); ++it) {
            std::stable_sort(it.value().begin(), it.value().end(), [&](const Task &a, const Task &b) {
                const int wa = a.status == u"working" ? 0 : 1, wb = b.status == u"working" ? 0 : 1;
                if (wa != wb)
                    return wa < wb;
                return dueAt(a, zone) < dueAt(b, zone);
            });
            add(QStringLiteral("bot"), it.key(), it.value());
        }
        for (const Task &t : done)
            if (t.botsOwn())
                finished << t;
        newestDone(finished);
        add(QStringLiteral("done"), {}, finished);
    }
    return out;
}

int openCount(const QList<Group> &groups) {
    int n = 0;
    for (const Group &g : groups)
        if (g.kind != u"next" && g.kind != u"done")
            n += int(g.tasks.size());
    return n;
}

RowWords row(const Task &t, const Group &group, const QDateTime &now, const QTimeZone &zone, const QString &botName) {
    RowWords w;
    const QDate today = now.toTimeZone(zone).date();
    if (!t.done()) {
        if (t.priority == 1)
            w.mark = QStringLiteral("!!");
        else if (t.priority == 2)
            w.mark = QStringLiteral("!");
    }
    if (group.kind == u"open" && !t.done())
        w.tags = t.tags.mid(0, 2);
    if (t.steps > 0)
        w.steps = QStringLiteral("%1/%2").arg(t.stepsDone).arg(t.steps);
    if (t.done()) {
        const QDateTime at = moment(t.doneAt, zone);
        if (at.isValid())
            w.when = dayWord(at.date(), today);
        return w;
    }
    if (const auto due = when(t.due, zone)) {
        const QString time = due->hasTime() ? clock(due->at, zone) : QString();
        if (group.kind == u"today" && due->day > today)
            w.when = soon(due->day, today);
        else if (group.kind == u"day" && group.key != dayKey(due->day))
            w.when = QObject::tr("Due %1").arg(soon(due->day, today));
        else if (group.kind == u"today" || group.kind == u"day")
            w.when = time;
        else if (group.kind == u"overdue") {
            w.when = dayWord(due->day, today);
            w.late = true;
        } else {
            w.when = due->day == today ? (time.isEmpty() ? QObject::tr("Today") : time) : soon(due->day, today);
            w.late = due->day <= today;
        }
    }
    if (t.status == u"ready") {
        w.note = t.statusNote.isEmpty() ? QObject::tr("%1 finished its part").arg(botName) : botName + QStringLiteral(": ") + t.statusNote;
        w.tone = QStringLiteral("ready");
    } else if (t.status == u"needs_you") {
        if (t.statusNote.isEmpty())
            w.note = QObject::tr("%1 needs you").arg(botName);
        else
            w.note = t.statusNote.endsWith(QLatin1Char('?')) ? QObject::tr("%1 asks: %2").arg(botName, t.statusNote)
                                                             : QObject::tr("%1 needs you: %2").arg(botName, t.statusNote);
        w.tone = QStringLiteral("needsYou");
    } else if (group.kind == u"bot" && t.status == u"working" && !t.statusNote.isEmpty()) {
        w.note = t.statusNote;
    }
    return w;
}

QPair<QString, QString> heading(const Group &group, const QList<List> &lists, const QDate &today, const QString &botName) {
    if (group.kind == u"next") {
        QString name = QObject::tr("List");
        for (const List &l : lists)
            if (l.id == group.key)
                name = l.name;
        return {QObject::tr("Next in %1").arg(name), {}};
    }
    if (group.kind == u"overdue")
        return {QObject::tr("Overdue"), {}};
    if (group.kind == u"today")
        return {QObject::tr("Today"), {}};
    if (group.kind == u"waiting")
        return {QObject::tr("Waiting on You"), {}};
    if (group.kind == u"day") {
        const QDate d = QDate::fromString(group.key, Qt::ISODate);
        if (days(today, d) == 1)
            return {QObject::tr("Tomorrow"), fullDay(d, today)};
        return {fullDay(d, today), {}};
    }
    if (group.kind == u"stale")
        return {QObject::tr("Still Need These?"), {}};
    if (group.kind == u"bot")
        return {botName, {}};
    if (group.kind == u"done")
        return {QObject::tr("Done"), {}};
    return {};
}

// ---- Goals

QList<Task> tasksOf(const Goal &goal, const QList<Task> &tasks) {
    QList<Task> out;
    for (const Task &t : tasks)
        if (t.goal == goal.id)
            out << t;
    byOrder(out);
    return out;
}

QList<Task> tasksOf(const Goal &goal, const QString &milestone, const QList<Task> &tasks) {
    QList<Task> out;
    for (const Task &t : tasksOf(goal, tasks))
        if (t.milestone == milestone)
            out << t;
    return out;
}

QList<Task> looseTasks(const Goal &goal, const QList<Task> &tasks) {
    QSet<QString> known;
    for (const Milestone &m : goal.milestones)
        known << m.id;
    QList<Task> out;
    for (const Task &t : tasksOf(goal, tasks))
        if (!known.contains(t.milestone))
            out << t;
    return out;
}

double fraction(const Measure &m) {
    const double span = m.target - m.start;
    if (span == 0)
        return m.now == m.target ? 1 : 0;
    return qBound(0.0, (m.now - m.start) / span, 1.0);
}

std::optional<double> fraction(const Goal &goal, const QList<Task> &tasks) {
    if (goal.measure)
        return fraction(*goal.measure);
    if (!goal.milestones.isEmpty()) {
        const auto done = std::count_if(goal.milestones.cbegin(), goal.milestones.cend(), [](const Milestone &m) { return m.done; });
        return double(done) / double(goal.milestones.size());
    }
    const QList<Task> mine = tasksOf(goal, tasks);
    if (mine.isEmpty())
        return std::nullopt;
    const auto done = std::count_if(mine.cbegin(), mine.cend(), [](const Task &t) { return t.done(); });
    return double(done) / double(mine.size());
}

QString percent(double fraction) { return QString::number(int(std::floor(fraction * 100 + 1e-9))) + QLatin1Char('%'); }

std::optional<double> evenPace(const Goal &goal, const QDate &today) {
    const auto due = goalDue(goal);
    if (!due)
        return std::nullopt;
    QDate created = QDateTime::fromString(goal.createdAt, Qt::ISODate).toLocalTime().date();
    if (!created.isValid())
        created = *due;
    const int span = days(created, *due);
    if (span <= 0)
        return today >= *due ? 1.0 : 0.0;
    return qBound(0.0, double(days(created, today)) / double(span), 1.0);
}

std::optional<Pace> pace(const Goal &goal, const QList<Task> &tasks, const QDate &today) {
    const auto due = goalDue(goal);
    if (goal.status != u"active" || !due)
        return std::nullopt;
    if (today > *due) {
        const int late = days(*due, today);
        return Pace{QObject::tr("%n days late", nullptr, late), QStringLiteral("late")};
    }
    const auto done = fraction(goal, tasks);
    const auto even = evenPace(goal, today);
    if (!done || !even)
        return std::nullopt;
    const double gap = *even - *done;
    if (std::abs(gap) <= 0.05)
        return Pace{QObject::tr("on pace"), QStringLiteral("good")};
    if (gap < 0)
        return Pace{QObject::tr("ahead"), QStringLiteral("good")};
    QDate created = QDateTime::fromString(goal.createdAt, Qt::ISODate).toLocalTime().date();
    if (!created.isValid())
        created = *due;
    const int behind = qMax(1, int(std::round(gap * double(qMax(1, days(created, *due))))));
    QString words;
    if (behind < 7)
        words = QObject::tr("%n days behind", nullptr, behind);
    else if (behind < 14)
        words = QObject::tr("a week behind");
    else
        words = QObject::tr("%n weeks behind", nullptr, behind / 7);
    return Pace{words, QStringLiteral("behind")};
}

QString number(double value, const QString &unit) {
    QLocale english(QLocale::English, QLocale::UnitedStates);
    QString out = english.toString(value, 'f', 2);
    if (out.contains(QLatin1Char('.'))) {
        while (out.endsWith(QLatin1Char('0')))
            out.chop(1);
        if (out.endsWith(QLatin1Char('.')))
            out.chop(1);
    }
    return unit == u"$" ? QStringLiteral("$") + out : out;
}

QString measureWords(const Measure &m, bool withUnit) {
    const QString suffix = withUnit && !m.unit.isEmpty() && m.unit != u"$" ? QStringLiteral(" ") + m.unit : QString();
    const QString now = number(m.now, m.unit), target = number(m.target, m.unit);
    if (m.countsDown())
        return QObject::tr("%1, down to %2").arg(now, target) + suffix;
    return QObject::tr("%1 of %2").arg(now, target) + suffix;
}

QString goalLine(const Goal &goal, const QList<Task> &tasks, const QDate &today) {
    QStringList parts;
    if (goal.measure) {
        parts << measureWords(*goal.measure);
    } else if (!goal.milestones.isEmpty()) {
        const int done = int(std::count_if(goal.milestones.cbegin(), goal.milestones.cend(), [](const Milestone &m) { return m.done; }));
        parts << QObject::tr("%1 of %n milestones", nullptr, int(goal.milestones.size())).arg(done);
    } else {
        const QList<Task> mine = tasksOf(goal, tasks);
        if (mine.isEmpty())
            parts << QObject::tr("No plan yet");
        else
            parts << QObject::tr("%1 of %n tasks", nullptr, int(mine.size()))
                         .arg(int(std::count_if(mine.cbegin(), mine.cend(), [](const Task &t) { return t.done(); })));
    }
    if (const auto due = goalDue(goal))
        parts << QObject::tr("by %1").arg(monthDay(*due, today));
    return parts.join(QStringLiteral(" · "));
}

QString statusLine(const Goal &goal, const QDate &today, const QTimeZone &zone) {
    QString word;
    if (goal.status == u"paused")
        word = QObject::tr("Paused");
    else if (goal.status == u"achieved")
        word = QObject::tr("Achieved");
    else if (goal.status == u"let_go")
        word = QObject::tr("Let go");
    else
        return {};
    QDateTime at = moment(goal.statusAt, zone);
    if (!at.isValid())
        at = moment(goal.updatedAt, zone);
    if (!at.isValid())
        return word;
    const QDate d = at.date();
    QString day = Months.at(d.month() - 1) + QLatin1Char(' ') + QString::number(d.day());
    if (d.year() != today.year())
        day += QStringLiteral(", ") + QString::number(d.year());
    return word + QLatin1Char(' ') + day;
}

QString dateRow(const Goal &goal, const QDate &today) {
    const auto due = goalDue(goal);
    return due ? QObject::tr("By %1").arg(fullDay(*due, today)) : QString();
}

QString left(const Goal &goal, const QDate &today) {
    const auto due = goalDue(goal);
    if (!due || (goal.status != u"active" && goal.status != u"paused"))
        return {};
    const int n = days(today, *due);
    if (n == 0)
        return QObject::tr("Due today");
    if (n < 0)
        return QObject::tr("%n days late", nullptr, -n);
    if (n <= 60)
        return QObject::tr("%n days left", nullptr, n);
    return QObject::tr("%n weeks left", nullptr, n / 7);
}

QString barLine(const Goal &goal, const QList<Task> &tasks, const QDate &today) {
    const auto done = fraction(goal, tasks);
    if (!done)
        return QObject::tr("No plan yet");
    QStringList parts;
    if (goal.measure)
        parts << percent(*done);
    else
        parts << goalLine(Goal{goal.id, goal.rev, goal.title, goal.why, goal.status, goal.statusAt, goal.color, QString(),
                               goal.position, goal.measure, goal.milestones, goal.createdAt, goal.updatedAt},
                          tasks, today);
    if (const auto p = pace(goal, tasks, today)) {
        if (p->tone == u"behind") {
            if (const auto even = evenPace(goal, today))
                parts << QObject::tr("an even pace would be %1 today").arg(percent(*even));
        } else {
            parts << p->words;
        }
    }
    return parts.join(QStringLiteral(" · "));
}

std::optional<Task> nextTask(const Goal &goal, const QList<Task> &tasks) {
    for (const Milestone &m : goal.milestones) {
        if (m.done)
            continue;
        for (const Task &t : tasksOf(goal, m.id, tasks))
            if (!t.done())
                return t;
        break;
    }
    for (const Task &t : looseTasks(goal, tasks))
        if (!t.done())
            return t;
    return std::nullopt;
}

std::optional<Offer> offer(const Goal &goal, const QList<Task> &tasks, const QHash<QString, QString> &notYet) {
    if (goal.status != u"active")
        return std::nullopt;
    for (const Milestone &m : goal.milestones) {
        if (m.done)
            continue;
        const QList<Task> under = tasksOf(goal, m.id, tasks);
        if (under.isEmpty() || !std::all_of(under.cbegin(), under.cend(), [](const Task &t) { return t.done(); }))
            continue;
        QStringList sig;
        for (const Task &t : under)
            sig << t.id + QStringLiteral("=1");
        Offer o{QStringLiteral("milestone"), m.id, QObject::tr("That was the last task in %1. Mark it done?").arg(m.title),
                QObject::tr("Mark Done"), QStringLiteral("milestone:") + m.id, sig.join(QLatin1Char(','))};
        if (notYet.value(o.key) != o.signature)
            return o;
    }
    if (!goal.milestones.isEmpty()
        && std::all_of(goal.milestones.cbegin(), goal.milestones.cend(), [](const Milestone &m) { return m.done; })) {
        QStringList sig;
        for (const Milestone &m : goal.milestones)
            sig << m.id + QStringLiteral("=1");
        Offer o{QStringLiteral("achieved"), {}, QObject::tr("Every milestone is done. Mark this goal achieved?"),
                QObject::tr("Mark Achieved"), QStringLiteral("goal:") + goal.id, sig.join(QLatin1Char(','))};
        if (notYet.value(o.key) != o.signature)
            return o;
    }
    return std::nullopt;
}

QStringList colors() {
    return {"blue", "green", "orange", "red", "purple", "pink", "teal", "yellow", "gray"};
}

QString nextColor(const QList<Goal> &goals) {
    QSet<QString> used;
    for (const Goal &g : goals)
        if (g.status == u"active")
            used << g.color;
    for (const QString &c : colors())
        if (!used.contains(c))
            return c;
    return QStringLiteral("blue");
}

} // namespace Todo
