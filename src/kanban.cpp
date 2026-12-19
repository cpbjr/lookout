// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "kanban.h"

#include <QObject>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QSet>
#include <cmath>

namespace Kanban {

namespace {

QString str(const QJsonObject &o, const QString &key) {
    const QJsonValue v = o.value(key);
    if (v.isString())
        return v.toString();
    if (v.isDouble())
        return QString::number(qint64(v.toDouble()));
    return {};
}

// Seconds since 1970 from a number (seconds or milliseconds) or an ISO date.
double seconds(const QJsonObject &o, const QString &key) {
    const QJsonValue v = o.value(key);
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d > 1e12 ? d / 1000 : d;
    }
    if (v.isString()) {
        bool number = false;
        const double d = v.toString().toDouble(&number);
        if (number)
            return d > 1e12 ? d / 1000 : d;
        const QDateTime when = QDateTime::fromString(v.toString(), Qt::ISODateWithMs);
        if (when.isValid())
            return when.toMSecsSinceEpoch() / 1000.0;
    }
    return 0;
}

int whole(const QJsonObject &o, const QString &key) {
    const QJsonValue v = o.value(key);
    return v.isDouble() ? int(v.toDouble()) : v.isString() ? v.toString().toInt() : 0;
}

} // namespace

bool Task::operator==(const Task &o) const {
    return id == o.id && title == o.title && status == o.status && assignee == o.assignee && priority == o.priority
           && createdAt == o.createdAt && completedAt == o.completedAt && blockKind == o.blockKind
           && commentCount == o.commentCount && body == o.body && editToken == o.editToken;
}

QList<Task> Board::all() const {
    QList<Task> out;
    for (const Column &column : columns)
        out += column.tasks;
    return out;
}

const Task *Board::task(const QString &id) const {
    for (const Column &column : columns)
        for (const Task &task : column.tasks)
            if (task.id == id)
                return &task;
    return nullptr;
}

int Board::count(const QString &status) const {
    for (const Column &column : columns)
        if (column.name == status)
            return int(column.tasks.size());
    return 0;
}

int Boards::taskCount() const {
    int total = 0;
    for (const BoardMeta &board : boards)
        total += board.total;
    return total;
}

std::optional<Task> taskFromJson(const QJsonValue &json) {
    const QJsonObject o = json.toObject();
    Task task;
    task.id = str(o, "id");
    if (task.id.isEmpty())
        return std::nullopt;
    task.title = str(o, "title");
    task.status = str(o, "status");
    if (task.status.isEmpty())
        task.status = QStringLiteral("todo");
    task.assignee = str(o, "assignee").trimmed();
    task.priority = whole(o, "priority");
    task.createdAt = seconds(o, "created_at");
    task.completedAt = seconds(o, "completed_at");
    task.startedAt = seconds(o, "started_at");
    task.currentRunStartedAt = seconds(o, "current_run_started_at");
    task.blockKind = str(o, "block_kind");
    task.commentCount = whole(o, "comment_count");
    task.body = str(o, "body");
    return task;
}

Board boardFromJson(const QJsonValue &json) {
    Board board;
    for (const QJsonValue &c : json.toObject().value("columns").toArray()) {
        const QString name = str(c.toObject(), "name");
        if (name.isEmpty())
            continue;
        Column column{name, {}};
        for (const QJsonValue &t : c.toObject().value("tasks").toArray())
            if (const auto task = taskFromJson(t))
                column.tasks.append(*task);
        board.columns.append(column);
    }
    return board;
}

Boards boardsFromJson(const QJsonValue &json) {
    Boards out;
    const QJsonObject o = json.toObject();
    for (const QJsonValue &b : o.value("boards").toArray()) {
        const QJsonObject board = b.toObject();
        BoardMeta meta{str(board, "slug"), str(board, "name"), whole(board, "total"), board.value("is_current").toBool()};
        if (meta.slug.isEmpty())
            continue;
        out.boards.append(meta);
    }
    out.current = str(o, "current");
    if (out.current.isEmpty())
        for (const BoardMeta &board : out.boards)
            if (board.current)
                out.current = board.slug;
    return out;
}

const QStringList &statusOrder() {
    static const QStringList order{"blocked", "triage", "todo", "scheduled", "ready", "running", "review", "done"};
    return order;
}

QString label(const QString &status) {
    if (status == u"triage") return QObject::tr("Triage");
    if (status == u"todo") return QObject::tr("Todo");
    if (status == u"scheduled") return QObject::tr("Scheduled");
    if (status == u"ready") return QObject::tr("Ready");
    if (status == u"running") return QObject::tr("Running");
    if (status == u"blocked") return QObject::tr("Blocked");
    if (status == u"review") return QObject::tr("Review");
    if (status == u"done") return QObject::tr("Done");
    if (status == u"archived") return QObject::tr("Archived");
    if (status.isEmpty())
        return {};
    QString words = status;
    words.replace(QLatin1Char('_'), QLatin1Char(' '));
    words[0] = words[0].toUpper();
    return words;
}

QString help(const QString &status) {
    if (status == u"blocked") return QObject::tr("Waiting on something, often you.");
    if (status == u"triage") return QObject::tr("A bot turns the idea into a proper task first.");
    if (status == u"todo") return QObject::tr("Waits until the tasks it depends on are done.");
    if (status == u"scheduled") return QObject::tr("Waiting for its scheduled time.");
    if (status == u"ready") return QObject::tr("The assigned bot picks it up within a minute.");
    if (status == u"running") return QObject::tr("A bot is working on it.");
    if (status == u"review") return QObject::tr("A bot is checking the work.");
    if (status == u"done") return QObject::tr("Finished. The result is on the task.");
    return {};
}

QString groupHeading(int count, const QString &status) {
    QString words = help(status);
    if (words.endsWith(QLatin1Char('.')))
        words.chop(1);
    const QString tasks = QObject::tr("%n Tasks", nullptr, count);
    return words.isEmpty() ? tasks : tasks + QStringLiteral(" · ") + words;
}

QStringList chipOrder(const QStringList &columns) {
    QStringList out;
    for (const QString &status : statusOrder())
        if (columns.contains(status))
            out << status;
    for (const QString &status : columns)
        if (!statusOrder().contains(status) && status != u"archived" && !out.contains(status))
            out << status;
    return out;
}

bool locked(const QString &status) { return status == u"review" || status == u"running" || status == u"scheduled"; }

QString lockedReason(const QString &status) {
    if (status == u"review") return QObject::tr("A bot moves tasks into Review when it checks the work.");
    if (status == u"running") return QObject::tr("A bot moves a task into Running when it starts work on it.");
    if (status == u"scheduled") return QObject::tr("A bot schedules a task when it gives it a time to start.");
    return QObject::tr("%1 is set by the board.").arg(label(status));
}

QString defaultStatus(const QStringList &order, const Board &board) {
    for (const QString &status : order)
        if (status != u"done" && board.count(status) > 0)
            return status;
    if (board.count(QStringLiteral("done")) > 0)
        return QStringLiteral("done");
    return order.isEmpty() ? QStringLiteral("triage") : order.first();
}

bool matches(const Task &task, const QString &query) {
    const QString words = query.trimmed();
    return words.isEmpty() || (task.title + QLatin1Char(' ') + task.body + QLatin1Char(' ') + task.id).contains(words, Qt::CaseInsensitive);
}

Board filter(const Board &board, const QString &query) {
    if (query.trimmed().isEmpty())
        return board;
    Board out;
    for (const Column &column : board.columns) {
        Column kept{column.name, {}};
        for (const Task &task : column.tasks)
            if (matches(task, query))
                kept.tasks.append(task);
        out.columns.append(kept);
    }
    return out;
}

QString blockReason(const QString &kind) {
    if (kind == u"needs_input") return QObject::tr("Needs your input");
    if (kind == u"dependency") return QObject::tr("Waiting on another task");
    if (kind == u"capability") return QObject::tr("Missing a tool or skill");
    if (kind == u"transient") return QObject::tr("Will try again");
    return QObject::tr("Needs you");
}

std::optional<QuickMove> quickMove(const QString &status) {
    if (status == u"blocked")
        return QuickMove{QStringLiteral("ready"), QObject::tr("Unblock")};
    if (status == u"triage" || status == u"todo")
        return QuickMove{QStringLiteral("ready"), QObject::tr("Mark Ready")};
    if (status == u"done")
        return QuickMove{QStringLiteral("ready"), QObject::tr("Reopen")};
    return std::nullopt;
}

QStringList moveTargets(const QStringList &order, const QString &status) {
    QStringList out;
    for (const QString &target : order)
        if (target != status && target != u"archived" && !locked(target))
            out << target;
    return out;
}

QString shortAge(double s, const QDateTime &now) {
    if (s <= 0)
        return {};
    const double elapsed = std::max(0.0, now.toMSecsSinceEpoch() / 1000.0 - s);
    const double day = 86400;
    if (elapsed < 60) return QStringLiteral("now");
    if (elapsed < 3600) return QStringLiteral("%1m").arg(int(elapsed / 60));
    if (elapsed < day) return QStringLiteral("%1h").arg(int(elapsed / 3600));
    if (elapsed < day * 14) return QStringLiteral("%1d").arg(int(elapsed / day));
    if (elapsed < day * 60) return QStringLiteral("%1w").arg(int(elapsed / (day * 7)));
    if (elapsed < day * 365) return QStringLiteral("%1mo").arg(int(elapsed / (day * 30)));
    return QStringLiteral("%1y").arg(int(elapsed / (day * 365)));
}

QString doneGroup(double s, const QDateTime &now, const QTimeZone &zone) {
    if (s <= 0)
        return QObject::tr("Earlier");
    const QDate date = QDateTime::fromMSecsSinceEpoch(qint64(s * 1000), zone).date();
    const QDate today = now.toTimeZone(zone).date();
    const qint64 days = date.daysTo(today);
    if (days <= 0) return QObject::tr("Today");
    if (days == 1) return QObject::tr("Yesterday");
    if (days < 7) return QObject::tr("This Week");
    const QString month = QLocale(QLocale::English).standaloneMonthName(date.month());
    return date.year() == today.year() ? month : QStringLiteral("%1 %2").arg(month).arg(date.year());
}

QString boardTitle(const QString &slug, const QString &name) {
    const QString n = name.trimmed();
    if (!n.isEmpty() && n != slug)
        return n;
    if (slug.isEmpty() || slug == u"default")
        return QObject::tr("Default Board");
    static const QSet<QString> upper{"ai", "ha", "ui", "ux", "api", "ios", "qa", "seo", "crm", "kpi", "mvp"};
    QStringList words;
    for (const QString &word : slug.split(QRegularExpression(QStringLiteral("[-_]")), Qt::SkipEmptyParts)) {
        if (upper.contains(word))
            words << word.toUpper();
        else if (word == u"saas")
            words << QStringLiteral("SaaS");
        else
            words << word.at(0).toUpper() + word.mid(1);
    }
    return words.join(QLatin1Char(' '));
}

bool canDeleteBoard(const QString &slug) { return !slug.isEmpty() && slug != u"default"; }

QString runner(const Task &task, const QString &fallback) {
    if (!task.assignee.isEmpty())
        return task.assignee;
    return task.status == u"ready" ? fallback : QString();
}

QList<Bit> bits(const Task &task, const QString &fallback, const std::function<QString(const QString &)> &botName,
                const QDateTime &now) {
    const QString who = runner(task, fallback);
    QList<Bit> out{{who.isEmpty() ? QObject::tr("No One") : botName(who), false}};
    if (task.status == u"blocked")
        out.append({blockReason(task.blockKind), true});
    if (task.status == u"ready" && task.assignee.isEmpty() && fallback.isEmpty())
        out.append({QObject::tr("No one assigned, won’t run"), true});
    if (task.status == u"running") {
        const QString age = shortAge(task.currentRunStartedAt > 0 ? task.currentRunStartedAt : task.startedAt, now);
        out.append({QObject::tr("Running %1").arg(age).trimmed(), false});
    } else {
        const QString age = shortAge(task.status == u"done" && task.completedAt > 0 ? task.completedAt : task.createdAt, now);
        if (!age.isEmpty())
            out.append({age, false});
    }
    if (task.commentCount > 0)
        out.append({QObject::tr("%n comments", nullptr, task.commentCount), false});
    return out;
}

Board moveCard(const Board &board, const QString &id, const QString &to, int token) {
    std::optional<Task> moved;
    Board out;
    for (const Column &column : board.columns) {
        Column kept{column.name, {}};
        for (const Task &task : column.tasks) {
            if (task.id == id) {
                moved = task;
                moved->status = to;
                moved->editToken = token;
            } else {
                kept.tasks.append(task);
            }
        }
        out.columns.append(kept);
    }
    if (!moved)
        return board;
    for (Column &column : out.columns)
        if (column.name == to)
            column.tasks.prepend(*moved);
    return out;
}

Board removeCard(const Board &board, const QString &id) {
    Board out = board;
    for (Column &column : out.columns)
        column.tasks.removeIf([&](const Task &task) { return task.id == id; });
    return out;
}

Board assignCard(const Board &board, const QString &id, const QString &assignee, int token) {
    Board out = board;
    for (Column &column : out.columns)
        for (Task &task : column.tasks)
            if (task.id == id) {
                task.assignee = assignee;
                task.editToken = token;
            }
    return out;
}

namespace {
struct Place {
    QString column;
    int index = -1;
    Task task;
};
std::optional<Place> locate(const Board &board, const QString &id) {
    for (const Column &column : board.columns)
        for (int i = 0; i < column.tasks.size(); ++i)
            if (column.tasks.at(i).id == id)
                return Place{column.name, i, column.tasks.at(i)};
    return std::nullopt;
}
} // namespace

Board restoreTask(const Board &now, const Board &before, const Board &after, const QString &id) {
    const auto mine = locate(after, id);
    const auto current = locate(now, id);
    const bool same = !mine ? !current : current && mine->task == current->task && mine->column == current->column;
    if (!same)
        return now;
    Board out = removeCard(now, id);
    if (const auto was = locate(before, id))
        for (Column &column : out.columns)
            if (column.name == was->column)
                column.tasks.insert(std::min<qsizetype>(was->index, column.tasks.size()), was->task);
    return out;
}

QString deleteMessage(const QString &title) {
    return QObject::tr("“%1” is deleted for every bot and device. This can’t be undone.").arg(title);
}

} // namespace Kanban
