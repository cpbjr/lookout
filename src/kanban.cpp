// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "kanban.h"

#include "modelnames.h"

#include <QObject>
#include <QRegularExpression>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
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
    task.latestSummary = str(o, "latest_summary");
    task.result = str(o, "result");
    task.createdBy = str(o, "created_by");
    task.modelOverride = str(o, "model_override");
    task.reasoningEffort = str(o, "reasoning_effort");
    task.workspacePath = str(o, "workspace_path");
    task.lastFailureError = str(o, "last_failure_error");
    task.consecutiveFailures = whole(o, "consecutive_failures");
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

QString deleteBoardMessage(const QString &title, int total) {
    const QString tasks = total <= 0 ? QObject::tr("It has no tasks.") : QObject::tr("Its %n tasks go with it.", nullptr, total);
    return QObject::tr("“%1” leaves Kanban on every device. %2 Hermes keeps an archived copy on your gateway computer.").arg(title, tasks);
}

QString runner(const Task &task, const QString &fallback) {
    if (!task.assignee.isEmpty())
        return task.assignee;
    return task.status == u"ready" ? fallback : QString();
}

QString modelWords(const Task &task) {
    const QString override = task.modelOverride.trimmed();
    if (override.isEmpty())
        return QObject::tr("The bot’s own");
    QString words = ModelNames::displayName(override);
    const QString effort = task.reasoningEffort.trimmed();
    if (!effort.isEmpty())
        words += QStringLiteral(" · ") + ModelNames::effortLabel(effort);
    return words;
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

std::optional<Detail> detailFromJson(const QJsonValue &json) {
    const QJsonObject o = json.toObject();
    const auto task = taskFromJson(o.value("task"));
    if (!task)
        return std::nullopt;
    Detail d;
    d.task = *task;
    for (const QJsonValue &v : o.value("task").toObject().value("diagnostics").toArray()) {
        const QJsonObject n = v.toObject();
        Diagnostic diag{str(n, "kind"), str(n, "severity"), str(n, "title"), str(n, "detail"), std::max(1, whole(n, "count")), {}};
        if (diag.severity.isEmpty())
            diag.severity = QStringLiteral("warning");
        for (const QJsonValue &a : n.value("actions").toArray()) {
            const QJsonObject action = a.toObject();
            if (str(action, "kind").isEmpty())
                continue;
            diag.actions.append({str(action, "kind"), str(action, "label").isEmpty() ? str(action, "kind") : str(action, "label"),
                                 str(action.value("payload").toObject(), "command")});
        }
        if (!diag.title.isEmpty())
            d.diagnostics.append(diag);
    }
    for (const QJsonValue &v : o.value("comments").toArray()) {
        const QJsonObject c = v.toObject();
        if (!str(c, "id").isEmpty())
            d.comments.append({str(c, "id"), str(c, "author"), str(c, "body"), seconds(c, "created_at")});
    }
    for (const QJsonValue &v : o.value("events").toArray()) {
        const QJsonObject e = v.toObject();
        if (!str(e, "id").isEmpty())
            d.events.append({str(e, "id"), str(e, "kind"), e.value("payload"), seconds(e, "created_at")});
    }
    for (const QJsonValue &v : o.value("runs").toArray()) {
        const QJsonObject r = v.toObject();
        if (!str(r, "id").isEmpty())
            d.runs.append({str(r, "id"), str(r, "profile"), str(r, "status"), str(r, "outcome"), str(r, "summary"),
                           str(r, "error"), seconds(r, "started_at"), seconds(r, "ended_at")});
    }
    d.hasAttachments = o.contains("attachments") && o.value("attachments").isArray();
    for (const QJsonValue &v : o.value("attachments").toArray()) {
        const QJsonObject a = v.toObject();
        const QString id = str(a, "id");
        if (id.isEmpty())
            continue;
        d.attachments.append({id, str(a, "filename"), str(a, "content_type"), qint64(a.value("size").toDouble(0)),
                              str(a, "uploaded_by"), str(a, "stored_path"), seconds(a, "created_at")});
    }
    QHash<QString, Link> linked;
    for (const QJsonValue &v : o.value("link_tasks").toArray()) {
        const QJsonObject l = v.toObject();
        linked.insert(str(l, "id"), {str(l, "id"), str(l, "title"), str(l, "status")});
    }
    const QJsonObject links = o.value("links").toObject();
    for (const QJsonValue &v : links.value("parents").toArray())
        d.parents.append(linked.value(v.toString(), Link{v.toString(), v.toString(), {}}));
    for (const QJsonValue &v : links.value("children").toArray())
        d.children.append(linked.value(v.toString(), Link{v.toString(), v.toString(), {}}));
    return d;
}

QString ago(double s, const QDateTime &now) {
    const QString age = shortAge(s, now);
    if (age.isEmpty())
        return {};
    return age == u"now" ? QObject::tr("Just now") : QObject::tr("%1 ago").arg(age);
}

QString runningFor(double s, const QDateTime &now) {
    if (s <= 0)
        return {};
    const double elapsed = std::max(0.0, now.toMSecsSinceEpoch() / 1000.0 - s);
    if (elapsed < 60) return QObject::tr("Just started");
    if (elapsed < 3600) return QObject::tr("%1 min").arg(int(elapsed / 60));
    if (elapsed < 86400) return QObject::tr("%1 hr").arg(int(elapsed / 3600));
    return QObject::tr("%n days", nullptr, int(elapsed / 86400));
}

QString when(double s, const QTimeZone &zone) {
    return QLocale(QLocale::English).toString(QDateTime::fromMSecsSinceEpoch(qint64(s * 1000), zone), QStringLiteral("MMM d, h:mm AP"));
}

namespace {
QJsonObject payloadObject(const QJsonValue &payload, bool *broken) {
    *broken = false;
    if (payload.isString()) {
        if (payload.toString().isEmpty())
            return {};
        const QJsonDocument doc = QJsonDocument::fromJson(payload.toString().toUtf8());
        if (!doc.isObject())
            *broken = true;
        return doc.object();
    }
    return payload.toObject();
}
} // namespace

Line eventText(const QString &kind, const QJsonValue &payload) {
    bool broken = false;
    const QJsonObject p = payloadObject(payload, &broken);
    QString raw = kind;
    raw.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (broken)
        return {raw, payload.toString()};
    const auto text = [&](const char *key) { return p.value(QLatin1String(key)).isString() ? p.value(QLatin1String(key)).toString() : QString(); };
    const auto column = [&](const char *key) { return text(key).isEmpty() ? QString() : label(text(key)); };
    if (kind == u"created") {
        QString out = QStringLiteral("created");
        if (!column("status").isEmpty())
            out += QStringLiteral(" in ") + column("status");
        if (!text("assignee").isEmpty())
            out += QStringLiteral(" · assigned to ") + text("assignee");
        return {out, {}};
    }
    if (kind == u"status")
        return {QStringLiteral("moved to ") + (column("status").isEmpty() ? QStringLiteral("?") : column("status")),
                text("reason") == u"parent_reopened" ? QStringLiteral("parent %1 reopened").arg(text("parent")) : text("reason")};
    if (kind == u"assigned")
        return {text("assignee").isEmpty() ? QStringLiteral("unassigned") : QStringLiteral("assigned to ") + text("assignee"), {}};
    if (kind == u"commented")
        return {QStringLiteral("comment by ") + (text("author").isEmpty() ? QStringLiteral("someone") : text("author")), {}};
    if (kind == u"claimed")
        return {text("source_status") == u"review" ? QStringLiteral("claimed by a review agent") : QStringLiteral("claimed by a worker"), {}};
    if (kind == u"spawned")
        return {QStringLiteral("worker started"), p.contains("pid") && !p.value("pid").isNull()
                                                       ? QStringLiteral("pid ") + p.value("pid").toVariant().toString() : QString()};
    if (kind == u"completed") return {QStringLiteral("completed"), {}};
    if (kind == u"blocked") return {QStringLiteral("blocked — needs human input"), text("reason")};
    if (kind == u"unblocked")
        return {QStringLiteral("unblocked → ") + (column("status").isEmpty() ? label(QStringLiteral("ready")) : column("status")), {}};
    if (kind == u"reclaimed") return {QStringLiteral("reclaimed — returned to the queue"), text("reason")};
    if (kind == u"specified") return {QStringLiteral("spec written by the triage agent"), {}};
    if (kind == u"promoted") return {QStringLiteral("dependencies done — promoted to Ready"), {}};
    if (kind == u"scheduled") return {QStringLiteral("scheduled for later"), text("reason")};
    if (kind == u"archived") return {QStringLiteral("archived"), {}};
    if (kind == u"reprioritized")
        return {QStringLiteral("priority set to ") + (p.contains("priority") ? p.value("priority").toVariant().toString() : QStringLiteral("?")), {}};
    QStringList detail;
    QStringList keys = p.keys();
    keys.sort();
    for (const QString &key : keys) {
        const QJsonValue v = p.value(key);
        if (v.isObject() || v.isArray() || v.isNull() || v.isUndefined())
            continue;
        detail << key + QLatin1Char('=') + v.toVariant().toString();
    }
    return {raw, detail.join(QLatin1Char(' '))};
}

Line activityLine(const QString &kind, const QJsonValue &payload, const std::function<QString(const QString &)> &botName) {
    bool broken = false;
    const QJsonObject p = payloadObject(payload, &broken);
    const Line line = eventText(kind, payload);
    if (kind == u"heartbeat") {
        if (p.value("note").isString() && !p.value("note").toString().isEmpty())
            return {QObject::tr("Progress update"), p.value("note").toString()};
        QString d = line.detail;
        if (d.startsWith(QLatin1String("note=")))
            d = d.mid(5);
        return {QObject::tr("Progress update"), d};
    }
    if (kind == u"commented" && p.value("author").isString() && !p.value("author").toString().isEmpty()) {
        const QString author = p.value("author").toString();
        return {author == u"desktop" ? QObject::tr("Comment from you") : QObject::tr("Comment from %1").arg(botName(author)), {}};
    }
    return line;
}

QString latestUpdate(const Task &task) {
    static const QRegularExpression admin(QStringLiteral("^status changed to \\w+ \\(dashboard/direct\\)$"));
    const QString s = task.latestSummary;
    if (s.isEmpty() || admin.match(s).hasMatch() || s == task.result)
        return {};
    return s;
}

QString runWords(const Run &run, const std::function<QString(const QString &)> &botName) {
    QString outcome = run.outcome.isEmpty() ? run.status : run.outcome;
    outcome.replace(QLatin1Char('_'), QLatin1Char(' '));
    QStringList words;
    for (const QString &word : outcome.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        words << word.at(0).toUpper() + word.mid(1);
    return words.join(QLatin1Char(' ')) + (run.profile.isEmpty() ? QString() : QStringLiteral(" · ") + botName(run.profile));
}

bool runFailed(const Run &run) {
    const QString o = run.outcome.isEmpty() ? run.status : run.outcome;
    return o == u"crashed" || o == u"failed" || o == u"timed_out" || o == u"gave_up";
}

QString statusLine(const Task &task, const QString &worker) {
    if (task.status == u"blocked")
        return blockReason(task.blockKind) + QLatin1Char('.');
    if (task.status == u"running" && !worker.isEmpty())
        return QObject::tr("%1 is working on it.").arg(worker);
    return help(task.status);
}


// ---- Attachments and Estimate

QString tooLargeAttachment(int megabytes) {
    return QObject::tr("This file is larger than %1 MB, the most a task can hold.").arg(qMax(0, megabytes));
}

QString attachmentSize(qint64 bytes) {
    if (bytes <= 0)
        return {};
    if (bytes >= 1024LL * 1024 * 1024) {
        QString text = QString::number(double(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 1);
        if (text.endsWith(QLatin1String(".0")))
            text.chop(2);
        return text + QStringLiteral(" GB");
    }
    if (bytes >= 1024LL * 1024) {
        QString text = QString::number(double(bytes) / (1024.0 * 1024.0), 'f', 1);
        if (text.endsWith(QLatin1String(".0")))
            text.chop(2);
        return text + QStringLiteral(" MB");
    }
    if (bytes >= 1024)
        return QString::number(qRound(double(bytes) / 1024.0)) + QStringLiteral(" KB");
    return QString::number(bytes) + QStringLiteral(" bytes");
}

QString attachmentGlyph(const QString &filename) {
    const QString ext = filename.section(QLatin1Char('.'), -1).toLower();
    static const QSet<QString> text{"md", "txt", "json", "jsonl", "yaml", "yml", "toml", "py", "js", "ts", "sh", "swift",
                                    "go", "rs", "c", "h", "cpp", "css", "html", "xml", "sql", "log"};
    if (QStringList{"png", "jpg", "jpeg", "gif", "heic", "webp", "svg", "bmp"}.contains(ext))
        return QStringLiteral("🖼");
    if (ext == u"pdf")
        return QStringLiteral("📕");
    if (text.contains(ext))
        return QStringLiteral("📄");
    if (ext == u"csv" || ext == u"xlsx" || ext == u"xls" || ext == u"tsv")
        return QStringLiteral("📊");
    if (QStringList{"mp3", "wav", "ogg", "opus", "m4a", "flac"}.contains(ext))
        return QStringLiteral("🎵");
    if (QStringList{"mp4", "mov", "mkv", "webm", "avi", "m4v"}.contains(ext))
        return QStringLiteral("🎬");
    if (QStringList{"zip", "tar", "gz", "tgz", "7z", "rar", "bz2", "xz"}.contains(ext))
        return QStringLiteral("🗜");
    return QStringLiteral("📎");
}

QString attachmentSendName(const QString &name) {
    QString out = name;
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    out = out.section(QLatin1Char('/'), -1);
    QString cleaned;
    for (const QChar c : std::as_const(out)) {
        if (c.category() == QChar::Other_Control)
            continue;
        cleaned += c == QLatin1Char('"') ? QChar(QLatin1Char('_')) : c;
    }
    cleaned = cleaned.trimmed();
    while (cleaned.startsWith(QLatin1Char('.')))
        cleaned.remove(0, 1);
    return cleaned;
}

AttachmentFailure attachmentFailure(int status, const QByteArray &body) {
    QJsonObject o = QJsonDocument::fromJson(body).object();
    const QJsonValue detailValue = o.value("detail");
    QString detail = detailValue.isString() ? detailValue.toString()
                    : detailValue.isObject() && detailValue.toObject().value("message").isString()
                          ? detailValue.toObject().value("message").toString()
                          : QString();
    if (status == 413) {
        static const QRegularExpression mb(QStringLiteral("(\\d+)\\s*MB"), QRegularExpression::CaseInsensitiveOption);
        const auto match = mb.match(detail);
        bool ok = false;
        const int n = match.hasMatch() ? match.captured(1).toInt(&ok) : 0;
        return {tooLargeAttachment(ok && n > 0 ? n : int(MaxAttachmentBytes / (1024 * 1024))), false};
    }
    if (status == 400)
        return {detail.isEmpty() ? QObject::tr("The gateway couldn’t use this file’s name.") : detail, false};
    if (status == 404)
        return {QObject::tr("This task is no longer on the board."), true};
    if (status == 0)
        return {QObject::tr("Can’t reach your gateway."), false};
    return {detail.isEmpty() ? QObject::tr("The gateway couldn’t do that.") : detail, false};
}

std::optional<QString> estimateWords(const QJsonValue &json, QString *reason) {
    const QJsonObject o = json.toObject();
    if (!o.value("ok").toBool(false)) {
        if (reason)
            *reason = o.value("reason").toString().isEmpty() ? QObject::tr("Couldn’t estimate this task.")
                                                             : o.value("reason").toString();
        return std::nullopt;
    }
    const double tokens = o.value("est_tokens").toDouble(0);
    QString compact;
    if (tokens >= 1000000.0) {
        const double value = std::round(tokens / 100000.0) / 10.0;
        compact = QString::number(value, 'g', 6) + QStringLiteral("M");
    } else if (tokens >= 1000.0) {
        const double value = std::round(tokens / 100.0) / 10.0;
        compact = QString::number(value, 'g', 6) + QStringLiteral("K");
    } else {
        compact = QString::number(int(tokens));
    }
    const QString complexity = o.value("complexity").toString().trimmed();
    if (complexity.isEmpty())
        return QObject::tr("About %1 tokens").arg(compact);
    return QObject::tr("About %1 tokens · %2").arg(compact, complexity);
}

} // namespace Kanban
