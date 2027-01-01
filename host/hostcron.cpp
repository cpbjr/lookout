// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include "jobs.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimeZone>
#include <QUuid>

// Scheduled jobs for Bots on this computer (docs/own-bots.md, step 4): Hermes' /api/cron routes as Lookout's Jobs page
// uses them, kept in host.db. A job's run is a hidden chat of its Bot, answered as any chat is, so it asks before it
// changes anything, as the Bot does. Nothing is delivered elsewhere: a run's answer is in its run history.

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostCron)
};
QString iso(double seconds) {
    return seconds > 0 ? QDateTime::fromSecsSinceEpoch(qint64(seconds), QTimeZone::utc()).toString(Qt::ISODate) : QString();
}
QJsonValue orNull(const QString &s) { return s.isEmpty() ? QJsonValue() : QJsonValue(s); }
} // namespace

QDateTime HostServer::nextRun(const QString &schedule, const QDateTime &after) {
    const QString s = schedule.trimmed().toLower();
    static const QRegularExpression every(QStringLiteral(R"(^every\s+(\d+)\s*(m|min|minutes?|h|hours?)$)"));
    if (const auto m = every.match(s); m.hasMatch()) {
        const int n = m.captured(1).toInt();
        const bool hours = m.captured(2).startsWith(u'h');
        if (n <= 0 || (!hours && n < 5) || n > (hours ? 24 * 31 : 60 * 24 * 31))
            return {};
        return after.addSecs(qint64(n) * (hours ? 3600 : 60));
    }
    return Jobs::nextCronFire(s, after, std::nullopt, QTimeZone::systemTimeZone());
}

void HostServer::setClockInterval(int ms) {
    if (m_clock)
        m_clock->start(ms);
}

QJsonObject HostServer::jobJson(const HostStore::Job &j) const {
    const bool running = m_jobRuns.values().contains(j.id);
    const bool interval = j.schedule.trimmed().toLower().startsWith(u"every");
    return {{"id", j.id}, {"name", j.name}, {"prompt", j.prompt}, {"enabled", j.enabled},
            {"state", running ? "running" : j.enabled ? "scheduled" : "paused"},
            {"schedule", QJsonObject{{"kind", interval ? "interval" : "cron"}, {"expr", j.schedule}, {"display", j.schedule}}},
            {"schedule_display", j.schedule}, {"deliver", "local"}, {"profile", j.bot}, {"model", orNull(j.model)}, {"provider", orNull(j.provider)},
            {"next_run_at", j.enabled ? orNull(iso(j.next)) : QJsonValue()}, {"last_run_at", orNull(iso(j.last))},
            {"last_status", orNull(j.lastStatus)}, {"last_error", orNull(j.lastError)}};
}

void HostServer::cron(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json) {
    const QString profile = query.queryItemValue(QStringLiteral("profile"));
    const QString bot = profile.isEmpty() ? defaultBot() : profile;
    const auto changed = [this] { emitEvent(QStringLiteral("cron.changed"), QString()); };
    const auto badSchedule = [&](const QString &schedule) {
        respond(socket, 400, {{"detail", Words::tr("Invalid schedule '%1'. Use a cron line, like 0 9 * * *, or every 30m.").arg(schedule.left(100))}});
    };
    if (method == "GET" && path == u"/api/cron/delivery-targets")
        return respond(socket, 200, {{"targets", QJsonArray{QJsonObject{{"id", "local"}, {"name", "Local (save only)"}, {"home_target_set", true},
                                                                        {"home_env_var", QJsonValue()}}}}});
    if (method == "GET" && path == u"/api/cron/blueprints")
        return respond(socket, 200, {{"blueprints", QJsonArray()}});
    if (path == u"/api/cron/jobs") {
        if (method == "GET") {
            QJsonArray rows;
            for (const HostStore::Job &j : m_store.jobs(profile == u"all" ? QString() : bot))
                rows << jobJson(j);
            return respond(socket, 200, {{"jobs", rows}});
        }
        if (method != "POST")
            return respond(socket, 405, {{"detail", "Method not allowed"}});
        const QString prompt = json.value("prompt").toString().trimmed(), schedule = json.value("schedule").toString().trimmed();
        if (prompt.isEmpty() || schedule.isEmpty())
            return respond(socket, 400, {{"detail", "prompt and schedule are required"}});
        if (prompt.size() > 20000)
            return respond(socket, 400, {{"detail", Words::tr("The prompt is too long.")}});
        if (!m_store.bot(bot))
            return respond(socket, 404, {{"detail", Words::tr("This Bot is gone.")}});
        const QDateTime next = nextRun(schedule, QDateTime::currentDateTime());
        if (!next.isValid())
            return badSchedule(schedule);
        HostStore::Job j;
        j.id = QUuid::createUuid().toString(QUuid::Id128).left(12);
        j.bot = bot;
        j.name = json.value("name").toString().trimmed().left(200);
        if (j.name.isEmpty())
            j.name = prompt.left(50);
        j.prompt = prompt;
        j.schedule = schedule;
        j.model = json.value("model").toString();
        j.provider = json.value("provider").toString();
        j.created = double(QDateTime::currentSecsSinceEpoch());
        j.next = double(next.toSecsSinceEpoch());
        if (!m_store.saveJob(j))
            return respond(socket, 500, {{"detail", Words::tr("Couldn't save the job. Check that the disk has room.")}});
        changed();
        return respond(socket, 200, jobJson(j));
    }
    if (!path.startsWith(u"/api/cron/jobs/"))
        return respond(socket, 404, {{"detail", "Not found"}});
    const QStringList parts = path.mid(15).split(u'/');
    auto found = m_store.job(QUrl::fromPercentEncoding(parts.value(0).toUtf8()));
    if (!found || (profile != u"all" && !profile.isEmpty() && found->bot != profile))
        return respond(socket, 404, {{"detail", "Job not found"}});
    HostStore::Job j = *found;
    const QString action = parts.value(1);
    if (method == "GET" && action.isEmpty())
        return respond(socket, 200, jobJson(j));
    if (method == "GET" && action == u"runs") {
        QJsonArray runs;
        const int limit = std::clamp(query.queryItemValue(QStringLiteral("limit")).toInt(), 1, 100);
        for (const QJsonValue &v : m_store.jobRuns(j.id, query.hasQueryItem(QStringLiteral("limit")) ? limit : 20)) {
            QJsonObject run = v.toObject();
            run.insert("title", j.name);
            run.insert("is_active", m_jobRuns.contains(run.value("id").toString()));
            runs << run;
        }
        return respond(socket, 200, {{"runs", runs}, {"limit", 20}});
    }
    if (method == "POST" && (action == u"pause" || action == u"resume")) {
        j.enabled = action == u"resume";
        if (j.enabled)
            j.next = double(nextRun(j.schedule, QDateTime::currentDateTime()).toSecsSinceEpoch());
        m_store.saveJob(j);
        changed();
        return respond(socket, 200, jobJson(j));
    }
    if (method == "POST" && (action == u"trigger" || action == u"run")) {
        if (m_jobRuns.values().contains(j.id))
            return respond(socket, 409, {{"detail", Words::tr("This job is running already.")}});
        // Run now turns a paused job back on, as Hermes' does.
        if (!j.enabled) {
            j.enabled = true;
            j.next = double(nextRun(j.schedule, QDateTime::currentDateTime()).toSecsSinceEpoch());
            m_store.saveJob(j);
        }
        runJob(j.id);
        return respond(socket, 200, jobJson(*m_store.job(j.id)));
    }
    if (method == "PUT" && action.isEmpty()) {
        const QJsonObject updates = json.value("updates").toObject();
        if (updates.isEmpty())
            return respond(socket, 400, {{"detail", "No updates"}});
        if (updates.contains("schedule")) {
            const QString schedule = updates.value("schedule").toString().trimmed();
            const QDateTime next = nextRun(schedule, QDateTime::currentDateTime());
            if (!next.isValid())
                return badSchedule(schedule);
            j.schedule = schedule;
            j.next = double(next.toSecsSinceEpoch());
        }
        if (updates.contains("name"))
            j.name = updates.value("name").toString().trimmed().left(200);
        if (updates.contains("prompt")) {
            const QString prompt = updates.value("prompt").toString().trimmed();
            if (prompt.isEmpty() || prompt.size() > 20000)
                return respond(socket, 400, {{"detail", "prompt is required"}});
            j.prompt = prompt;
        }
        if (updates.contains("model")) {
            j.model = updates.value("model").toString();
            j.provider = updates.value("provider").toString();
        }
        if (updates.contains("enabled"))
            j.enabled = updates.value("enabled").toBool();
        m_store.saveJob(j);
        changed();
        return respond(socket, 200, jobJson(j));
    }
    if (method == "DELETE" && action.isEmpty()) {
        m_store.removeJob(j.id);
        changed();
        return respond(socket, 200, {{"ok", true}});
    }
    respond(socket, 404, {{"detail", "Not found"}});
}

void HostServer::cronTick() {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (HostStore::Job j : m_store.jobs())
        if (j.enabled && j.next > 0 && j.next <= now && !m_jobRuns.values().contains(j.id)) {
            // The next time is set before the run, so a run that takes long never starts twice.
            const QDateTime next = nextRun(j.schedule, QDateTime::currentDateTime());
            j.next = next.isValid() ? double(next.toSecsSinceEpoch()) : 0;
            m_store.saveJob(j);
            runJob(j.id);
        }
}

void HostServer::runJob(const QString &id) {
    auto j = m_store.job(id);
    if (!j)
        return;
    if (!m_store.bot(j->bot)) {
        j->lastStatus = QStringLiteral("error");
        j->lastError = Words::tr("This Bot is gone.");
        j->last = double(QDateTime::currentSecsSinceEpoch());
        m_store.saveJob(*j);
        emitEvent(QStringLiteral("cron.changed"), QString());
        return;
    }
    const QString chat = m_store.createChat(j->bot, j->name, true);
    m_store.setChatJob(chat, j->id);
    m_store.addRow(chat, QStringLiteral("user"), j->prompt);
    m_jobRuns.insert(chat, j->id);
    j->last = double(QDateTime::currentSecsSinceEpoch());
    m_store.saveJob(*j);
    m_runs.insert(chat, Run{nullptr, j->bot, {}, {}, 0, false, nullptr});
    emitEvent(QStringLiteral("cron.changed"), QString());
    QMetaObject::invokeMethod(this, [this, chat] { answer(chat); }, Qt::QueuedConnection);
}

void HostServer::jobEnded(const QString &chat) {
    if (!m_jobRuns.contains(chat) || m_runs.contains(chat))
        return;
    const QString id = m_jobRuns.take(chat), error = m_jobErrors.take(chat);
    if (auto j = m_store.job(id)) {
        j->lastStatus = error.isEmpty() ? QStringLiteral("ok") : QStringLiteral("error");
        j->lastError = error.left(500);
        m_store.saveJob(*j);
    }
    emitEvent(QStringLiteral("cron.changed"), QString());
}
