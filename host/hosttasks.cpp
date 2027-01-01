// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrlQuery>
#include <QUuid>

// Tasks for Bots on this computer (docs/own-bots.md, step 4c), as HQ 2's host shares them: one list of tasks and goals
// for you and all your Bots, kept in host.db. It answers as HQ's hermes-hq-push add-on does
// (/api/plugins/hermes-hq-push/tasks and /goals), so Lookout's Tasks page reads it as it reads any gateway's. The Bots
// read and change it with tasks_list, tasks_add and tasks_update; after a web page in the chat, a change asks first.

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostTasks)
};

constexpr int MostTasks = 5000;
const QString Prefix = QStringLiteral("/api/plugins/hermes-hq-push");
const QStringList Statuses = {QStringLiteral("open"), QStringLiteral("working"), QStringLiteral("ready"), QStringLiteral("needs_you"),
                              QStringLiteral("done")};

QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }
QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }

QJsonObject newTask(const QJsonObject &fields) {
    const QString at = now();
    QJsonObject task{{"id", newId()}, {"rev", 1}, {"title", ""}, {"notes", ""}, {"who", "me"}, {"bot", QJsonValue()}, {"status", "open"},
                     {"status_note", ""}, {"due", QJsonValue()}, {"repeat", QJsonValue()}, {"prep", false}, {"steps", QJsonArray()},
                     {"made", QJsonArray()}, {"section", QJsonValue()}, {"position", double(QDateTime::currentMSecsSinceEpoch()) / 1000},
                     {"priority", 0}, {"tags", QJsonArray()}, {"alert", QJsonValue()}, {"starts", QJsonValue()}, {"goal", QJsonValue()},
                     {"milestone", QJsonValue()}, {"created_at", at}, {"updated_at", at}, {"done_at", QJsonValue()}, {"created_by", "you"},
                     {"log", QJsonArray()}};
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (it.key() != u"id" && it.key() != u"rev" && it.key() != u"source")
            task.insert(it.key(), it.value());
    return task;
}

QJsonObject newGoal(const QJsonObject &fields) {
    const QString at = now();
    QJsonObject goal{{"id", newId()}, {"rev", 1}, {"title", ""}, {"why", ""}, {"status", "active"}, {"status_at", at}, {"color", "blue"},
                     {"due", QJsonValue()}, {"position", double(QDateTime::currentMSecsSinceEpoch()) / 1000}, {"measure", QJsonValue()},
                     {"milestones", QJsonArray()}, {"created_at", at}, {"updated_at", at}, {"log", QJsonArray()}};
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (it.key() != u"id" && it.key() != u"rev")
            goal.insert(it.key(), it.value());
    return goal;
}

QJsonArray milestones(const QJsonArray &given, const QJsonArray &known) {
    QJsonArray out;
    for (const QJsonValue &v : given) {
        QJsonObject row = v.toObject();
        for (const QJsonValue &k : known)
            if (!row.value("id").toString().isEmpty() && k.toObject().value("id") == row.value("id")) {
                QJsonObject merged = k.toObject();
                for (auto it = row.begin(); it != row.end(); ++it)
                    merged.insert(it.key(), it.value());
                row = merged;
            }
        if (row.value("id").toString().isEmpty())
            row.insert("id", newId().left(12));
        if (!row.contains("due"))
            row.insert("due", QJsonValue());
        row.insert("done", row.value("done").toBool());
        row.insert("done_at", row.value("done").toBool() ? (row.value("done_at").toString().isEmpty() ? QJsonValue(now()) : row.value("done_at"))
                                                          : QJsonValue());
        out << row;
    }
    return out;
}

// What a Bot sees of a task: enough to find and change it, no more.
QJsonObject brief(const QJsonObject &t) {
    QJsonObject out{{"id", t.value("id")}, {"title", t.value("title")}, {"status", t.value("status")}, {"who", t.value("who")}};
    for (const char *key : {"notes", "status_note", "due", "bot"})
        if (!t.value(QLatin1String(key)).isNull() && !t.value(QLatin1String(key)).toString().isEmpty())
            out.insert(QLatin1String(key), t.value(QLatin1String(key)));
    return out;
}

} // namespace

int HostServer::taskRev() const { return m_store.document(QStringLiteral("tasks")).value("rev").toInt(1); }

void HostServer::bumpTasks() {
    QJsonObject doc = m_store.document(QStringLiteral("tasks"));
    doc.insert("rev", doc.value("rev").toInt(1) + 1);
    m_store.setDocument(QStringLiteral("tasks"), doc);
}

std::optional<QJsonObject> HostServer::findTaskDoc(const QString &kind, const QString &id) const {
    for (const QJsonObject &d : m_store.taskDocs(kind))
        if (d.value("id").toString() == id)
            return d;
    return std::nullopt;
}

QString HostServer::taskWords() const {
    return Words::tr("The person shares one list of tasks with you and their other Bots. tasks_list shows it, tasks_add adds to it and "
                     "tasks_update changes it. When they mention something they need to do, offer to add it, and add it only after they "
                     "agree. When you work on a task that is yours, keep it true with tasks_update: \"ready\" when the person can look at the "
                     "result, \"needs_you\" with a short question when you can't go on, \"done\" when all of it is finished. Never say that a "
                     "task was changed before the tool did it.");
}

void HostServer::tasksHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json) {
    const QString rest = path.mid(Prefix.size());
    if (rest == u"/status" && method == "GET")
        return respond(socket, 200, {{"tasks", true}, {"task_goals", true}});
    if (rest == u"/tasks" && method == "GET") {
        const int rev = taskRev();
        if (query.hasQueryItem(QStringLiteral("since")) && query.queryItemValue(QStringLiteral("since")).toInt() >= rev)
            return respond(socket, 200, {{"rev", rev}, {"unchanged", true}});
        const QJsonObject doc = m_store.document(QStringLiteral("tasks"));
        QJsonArray tasks, goals;
        for (const QJsonObject &t : m_store.taskDocs(QStringLiteral("task")))
            tasks << t;
        for (const QJsonObject &g : m_store.taskDocs(QStringLiteral("goal")))
            goals << g;
        return respond(socket, 200, {{"rev", rev}, {"tasks", tasks}, {"goals", goals}, {"sections", doc.value("sections").toArray()},
                                     {"settings", QJsonObject{{"enabled", true}, {"sort", "smart"}}}, {"fields", true}, {"lists", true},
                                     {"offers", QJsonArray()}});
    }
    if (rest == u"/tasks" && method == "POST") {
        const QString title = json.value("title").toString().trimmed();
        if (title.isEmpty())
            return respond(socket, 422, {{"detail", Words::tr("A task needs a title.")}});
        if (m_store.taskDocs(QStringLiteral("task")).size() >= MostTasks)
            return respond(socket, 422, {{"detail", Words::tr("The list is full. Delete some done tasks first.")}});
        QJsonObject task = newTask(json);
        task.insert("title", title.left(300));
        m_store.putTaskDoc(QStringLiteral("task"), task);
        bumpTasks();
        return respond(socket, 200, task);
    }
    static const QRegularExpression one(QStringLiteral("^/(tasks|goals)/([0-9A-Za-z_-]+)$"));
    const QRegularExpressionMatch m = one.match(rest);
    if (rest == u"/goals" && method == "POST") {
        const QString title = json.value("title").toString().trimmed();
        if (title.isEmpty())
            return respond(socket, 422, {{"detail", Words::tr("A goal needs a name.")}});
        QJsonObject goal = newGoal(json);
        goal.insert("title", title.left(300));
        goal.insert("milestones", milestones(json.value("milestones").toArray(), {}));
        if (json.value("measure").isObject()) {
            QJsonObject measure{{"unit", ""}, {"start", 0}, {"target", 0}, {"at", now()}, {"source", "you"}, {"history", QJsonArray()}};
            const QJsonObject given = json.value("measure").toObject();
            for (auto it = given.begin(); it != given.end(); ++it)
                measure.insert(it.key(), it.value());
            if (!given.contains("now"))
                measure.insert("now", measure.value("start"));
            goal.insert("measure", measure);
        }
        m_store.putTaskDoc(QStringLiteral("goal"), goal);
        bumpTasks();
        return respond(socket, 200, goal);
    }
    if (!m.hasMatch() || (method != "PATCH" && method != "DELETE"))
        return respond(socket, 404, {{"detail", "Not Found"}});
    const QString kind = m.captured(1) == u"tasks" ? QStringLiteral("task") : QStringLiteral("goal");
    const auto found = findTaskDoc(kind, m.captured(2));
    if (!found)
        return respond(socket, 404, {{"detail", kind == u"task" ? Words::tr("This task was deleted.") : Words::tr("This goal was deleted.")}});
    if (method == "DELETE") {
        m_store.removeTaskDoc(found->value("id").toString());
        if (kind == u"goal")
            for (QJsonObject t : m_store.taskDocs(QStringLiteral("task")))
                if (t.value("goal") == found->value("id")) {
                    t.insert("goal", QJsonValue());
                    t.insert("milestone", QJsonValue());
                    m_store.putTaskDoc(QStringLiteral("task"), t);
                }
        bumpTasks();
        return respond(socket, 200, {{"ok", true}});
    }
    // Over what was read only: a change made meanwhile on another device comes back to merge.
    QJsonObject doc = *found;
    if (json.value("rev").toInt() != doc.value("rev").toInt())
        return respond(socket, 409, {{"detail", QJsonObject{{kind, doc}}}});
    if (kind == u"task") {
        for (auto it = json.begin(); it != json.end(); ++it)
            if (it.key() != u"rev" && it.key() != u"id" && it.key() != u"created_at" && it.key() != u"created_by")
                doc.insert(it.key(), it.value());
        if (json.contains("status"))
            doc.insert("done_at", json.value("status").toString() == u"done" ? QJsonValue(now()) : QJsonValue());
        if (json.contains("goal") && json.value("goal").isNull())
            doc.insert("milestone", QJsonValue());
    } else {
        for (auto it = json.begin(); it != json.end(); ++it)
            if (it.key() != u"rev" && it.key() != u"id" && it.key() != u"measure_now" && it.key() != u"measure" && it.key() != u"milestones")
                doc.insert(it.key(), it.value());
        if (json.contains("status"))
            doc.insert("status_at", now());
        if (json.contains("measure")) {
            if (json.value("measure").isNull())
                doc.insert("measure", QJsonValue());
            else {
                QJsonObject measure = doc.value("measure").isObject() ? doc.value("measure").toObject()
                                                                      : QJsonObject{{"unit", ""}, {"start", 0}, {"target", 0}, {"now", 0},
                                                                                    {"history", QJsonArray()}, {"source", "you"}};
                const QJsonObject given = json.value("measure").toObject();
                for (auto it = given.begin(); it != given.end(); ++it)
                    measure.insert(it.key(), it.value());
                doc.insert("measure", measure);
            }
        }
        if (json.contains("measure_now") && doc.value("measure").isObject()) {
            QJsonObject measure = doc.value("measure").toObject();
            measure.insert("now", json.value("measure_now"));
            QJsonArray history = measure.value("history").toArray();
            history << QJsonObject{{"at", now()}, {"value", json.value("measure_now")}};
            measure.insert("history", history);
            doc.insert("measure", measure);
        }
        if (json.contains("milestones"))
            doc.insert("milestones", milestones(json.value("milestones").toArray(), doc.value("milestones").toArray()));
    }
    doc.insert("rev", doc.value("rev").toInt() + 1);
    doc.insert("updated_at", now());
    m_store.putTaskDoc(kind, doc);
    bumpTasks();
    respond(socket, 200, doc);
}

bool HostServer::taskTool(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QJsonObject &result)> done) {
    const QString bot = m_runs.value(chat).bot;
    if (name == u"tasks_list") {
        const bool all = args.value("include_done").toBool();
        QJsonArray rows;
        for (const QJsonObject &t : m_store.taskDocs(QStringLiteral("task")))
            if (all || t.value("status").toString() != u"done")
                rows << brief(t);
        done({{"tasks", rows}});
        return true;
    }
    if (name != u"tasks_add" && name != u"tasks_update")
        return false;
    const auto change = [this, chat, bot, name, args, done] {
        if (name == u"tasks_add") {
            const QString title = args.value("title").toString().trimmed().replace(u'\n', u' ');
            if (title.isEmpty())
                return done({{"error", Words::tr("A task needs a title.")}});
            if (m_store.taskDocs(QStringLiteral("task")).size() >= MostTasks)
                return done({{"error", Words::tr("The list is full. Ask the person to delete some done tasks first.")}});
            const QString who = args.value("who").toString() == u"bot" ? QStringLiteral("bot") : QStringLiteral("me");
            QJsonObject task = newTask({{"title", title.left(300)}, {"notes", args.value("notes").toString().left(4000)}, {"who", who},
                                        {"bot", who == u"bot" ? QJsonValue(bot) : QJsonValue()}, {"created_by", bot},
                                        {"chat", QJsonObject{{"profile", bot}, {"session_id", chat}}}});
            if (!args.value("due").toString().trimmed().isEmpty())
                task.insert("due", args.value("due").toString().trimmed().left(40));
            m_store.putTaskDoc(QStringLiteral("task"), task);
            bumpTasks();
            return done({{"success", true}, {"task", brief(task)}});
        }
        const auto found = findTaskDoc(QStringLiteral("task"), args.value("id").toString());
        if (!found)
            return done({{"error", Words::tr("There's no task with that id. Look with tasks_list.")}});
        QJsonObject task = *found;
        // Its own tasks only: one it made, one it was given, one from its chat. Another is the person's to change.
        if (task.value("bot").toString() != bot && task.value("created_by").toString() != bot
            && task.value("chat").toObject().value("profile").toString() != bot)
            return done({{"error", Words::tr("That task isn't yours to change. Ask the person.")}});
        if (args.contains("status")) {
            const QString status = args.value("status").toString();
            if (!Statuses.contains(status))
                return done({{"error", Words::tr("Give status as open, working, ready, needs_you or done.")}});
            task.insert("status", status);
            task.insert("done_at", status == u"done" ? QJsonValue(now()) : QJsonValue());
        }
        for (const char *key : {"title", "notes", "status_note", "due"})
            if (args.contains(QLatin1String(key)))
                task.insert(QLatin1String(key), args.value(QLatin1String(key)).toString().trimmed().left(qstrcmp(key, "notes") == 0 ? 4000 : 300));
        if (task.value("title").toString().isEmpty())
            return done({{"error", Words::tr("A task needs a title.")}});
        QJsonArray log = task.value("log").toArray();
        log << QJsonObject{{"at", now()}, {"by", bot}, {"text", Words::tr("Changed by %1").arg(bot)}, {"kind", "change"}};
        while (log.size() > 50)
            log.removeFirst();
        task.insert("log", log);
        task.insert("rev", task.value("rev").toInt() + 1);
        task.insert("updated_at", now());
        m_store.putTaskDoc(QStringLiteral("task"), task);
        bumpTasks();
        done({{"success", true}, {"task", brief(task)}});
    };
    // After a web page in this chat, what the page said may be behind the change: the person says yes first.
    if (m_webChats.contains(chat)) {
        const QString what = name == u"tasks_add" ? Words::tr("Add a task: %1").arg(args.value("title").toString().left(300))
                                                  : Words::tr("Change a task: %1").arg(QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)).left(300));
        askFirstWith(chat, name, {{"command", what}, {"description", Words::tr("This chat opened a web page; the list is shared with you")}},
                     [change, done](const QString &choice) {
            if (choice == u"once" || choice == u"session" || choice == u"always")
                return change();
            done({{"error", Words::tr("The person said no, so the list wasn't changed. Don't try another way.")}});
        });
        return true;
    }
    change();
    return true;
}
