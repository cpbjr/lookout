// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "statuspages.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

#include "diagnostics.h"
#include "gatewayclient.h"

namespace StatusWords {

QString platformName(const QString &id) {
    static const QHash<QString, QString> known{{"whatsapp", "WhatsApp"}, {"imessage", "iMessage"}, {"sms", "SMS"},
                                               {"api_server", "API Server"}, {"homeassistant", "Home Assistant"},
                                               {"dingtalk", "DingTalk"}, {"wecom", "WeCom"}, {"bluebubbles", "BlueBubbles"},
                                               {"qqbot", "QQ Bot"}};
    if (known.contains(id.toLower()))
        return known.value(id.toLower());
    QStringList words;
    for (const QString &word : id.split(QRegularExpression(QStringLiteral("[_-]")), Qt::SkipEmptyParts))
        words << word.left(1).toUpper() + word.mid(1);
    return words.join(u' ');
}

QString platformState(const QString &state) {
    const QString s = state.toLower();
    if (QStringList{"connected", "running", "ready", "ok"}.contains(s))
        return QObject::tr("Connected");
    if (QStringList{"connecting", "starting", "retrying", "reconnecting"}.contains(s))
        return QObject::tr("Connecting…");
    if (QStringList{"disconnected", "stopped", "disabled"}.contains(s))
        return QObject::tr("Disconnected");
    if (QStringList{"error", "fatal", "failed", "crashed"}.contains(s))
        return QObject::tr("Error");
    if (s.isEmpty() || s == QLatin1String("unknown"))
        return QStringLiteral("—");
    QString words = state;
    words.replace(u'_', u' ');
    return words.left(1).toUpper() + words.mid(1);
}

bool platformUp(const QString &state) { return QStringList{"connected", "running", "ready", "ok"}.contains(state.toLower()); }

bool platformDown(const QString &state, const QString &error) {
    return !error.isEmpty() || QStringList{"error", "fatal", "failed", "crashed"}.contains(state.toLower());
}

QString update(const QJsonObject &check) {
    const bool known = check.value("behind").isDouble();
    const int behind = check.value("behind").toInt();
    const bool available = check.contains("update_available") ? check.value("update_available").toBool() : (known && behind != 0);
    if (!known)
        return available ? QObject::tr("Update Available") : QObject::tr("Couldn’t Check");
    if (behind == 0 && !available)
        return QObject::tr("Up to Date");
    if (behind > 0)
        return QObject::tr("%n Updates Available", "", behind);
    return QObject::tr("Update Available");
}

QString compact(qint64 value) {
    const double n = std::abs(double(value));
    const QString sign = value < 0 ? QStringLiteral("-") : QString();
    const auto scaled = [&](double divisor, const char *unit) {
        const double v = n / divisor;
        QString text = QString::number(v, 'f', v >= 99.95 ? 0 : 1);
        if (text.endsWith(QLatin1String(".0")))
            text.chop(2);
        return sign + text + QLatin1String(unit);
    };
    if (n < 1000)
        return sign + QString::number(qint64(n));
    if (n < 999950)
        return scaled(1000, "K");
    if (n < 999950000)
        return scaled(1000000, "M");
    return scaled(1000000000, "B");
}

QString cost(double value, bool known) {
    if (!known || !std::isfinite(value))
        return QStringLiteral("—");
    if (value > 0 && value < 0.01)
        return QStringLiteral("<$0.01");
    if (value >= 1000)
        return QStringLiteral("$") + compact(qint64(std::llround(value)));
    return QStringLiteral("$") + QString::number(value, 'f', 2);
}

QString logLevel(const QString &line) {
    const QStringList words = line.left(60).split(u' ', Qt::SkipEmptyParts).mid(0, 4);
    for (const QString &word : words) {
        if (QStringList{"ERROR", "CRITICAL", "[ERROR]", "[CRITICAL]"}.contains(word))
            return QStringLiteral("error");
        if (QStringList{"WARNING", "WARN", "[WARNING]", "[WARN]"}.contains(word))
            return QStringLiteral("warning");
    }
    return {};
}

} // namespace StatusWords

namespace {
// Why a read failed, in the gateway's words where it gave some.
QString failure(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString()
                                                            : json.value("message").toString(json.value("error").toString());
    return detail.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : detail;
}
} // namespace

// ---- Status & Maintenance

StatusPage::StatusPage(QObject *parent) : QObject(parent) {
    m_poll.setInterval(2000);
    connect(&m_poll, &QTimer::timeout, this, &StatusPage::poll);
}

// Each issue as HQ's ConfigIssue reads it: a message, a severity (warning when none is named) and a hint.
QVariantList StatusWords::configIssues(const QJsonObject &answer) {
    QList<QVariantMap> errors, warnings;
    for (const QJsonValue &value : answer.value("issues").toArray()) {
        const QJsonObject row = value.toObject();
        const QString message = Diagnostics::redact(row.value("message").toString().trimmed());
        if (message.isEmpty())
            continue;
        const QString severity = row.value("severity").toString().trimmed().toLower();
        const bool error = severity == u"error";
        const QVariantMap issue{{"error", error}, {"message", message}, {"hint", Diagnostics::redact(row.value("hint").toString().trimmed())}};
        (error ? errors : warnings).append(issue);
    }
    QVariantList out;
    for (const QVariantMap &issue : errors + warnings)
        out.append(issue);
    return out;
}

QString StatusPage::configWords() const {
    int errors = 0;
    for (const QVariant &issue : m_configIssues)
        errors += issue.toMap().value("error").toBool() ? 1 : 0;
    const int warnings = int(m_configIssues.size()) - errors;
    QStringList parts;
    if (errors > 0)
        parts << tr("%n errors", nullptr, errors);
    if (warnings > 0)
        parts << tr("%n warnings", nullptr, warnings);
    return parts.join(QStringLiteral(" · "));
}

void StatusPage::refresh() {
    if (!m_client)
        return;
    m_loading = true;
    m_error.clear();
    emit changed();
    // config.yaml's issues (Hermes 1.0); an older Hermes answers 404 and has none to show.
    QUrlQuery query;
    if (!m_profile.isEmpty())
        query.addQueryItem(QStringLiteral("profile"), m_profile);
    const int generation = ++m_configGeneration;
    m_client->get(QStringLiteral("/api/config/issues"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_configGeneration)
            return;
        m_configIssues = status == 200 ? StatusWords::configIssues(QJsonDocument::fromJson(body).object()) : QVariantList();
        emit changed();
    });
    m_client->get(QStringLiteral("/api/status"), {}, [this](int status, const QByteArray &body) {
        m_loading = false;
        if (status != 200) {
            m_error = failure(status, body);
            emit changed();
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        QString version = json.value("version").toString();
        if (version.startsWith(u'v'))
            version.remove(0, 1);
        m_version = version.isEmpty() ? QStringLiteral("—") : QStringLiteral("Hermes ") + version;
        m_gatewayRunning = json.value("gateway_running").toBool();
        m_gatewayWords = !json.value("gateway_running").isBool() ? QStringLiteral("—")
                         : m_gatewayRunning                      ? tr("Running")
                                                                 : tr("Stopped");
        m_sessionsWords = json.value("active_sessions").isDouble() ? QString::number(json.value("active_sessions").toInt())
                                                                   : QStringLiteral("—");
        QList<QVariantMap> rows;
        const QJsonObject platforms = json.value("gateway_platforms").toObject();
        for (auto it = platforms.begin(); it != platforms.end(); ++it) {
            if (it.key().isEmpty())
                continue;
            // An older gateway wrote the state as a bare string.
            const QString state = it.value().isString() ? it.value().toString()
                                                        : it.value().toObject().value("state").toString(QStringLiteral("unknown"));
            const QString error = it.value().toObject().value("error_message").toString();
            rows.append({{"name", StatusWords::platformName(it.key())}, {"words", StatusWords::platformState(state)},
                         {"up", StatusWords::platformUp(state)}, {"down", StatusWords::platformDown(state, error)},
                         {"error", Diagnostics::redact(error)}});
        }
        std::sort(rows.begin(), rows.end(), [](const QVariantMap &a, const QVariantMap &b) {
            return a.value("name").toString().compare(b.value("name").toString(), Qt::CaseInsensitive) < 0;
        });
        m_platforms.clear();
        for (const QVariantMap &row : std::as_const(rows))
            m_platforms.append(row);
        emit changed();
    });
    m_client->get(QStringLiteral("/api/hermes/update/check"), {}, [this](int status, const QByteArray &body) {
        const QJsonObject check = QJsonDocument::fromJson(body).object();
        m_updateWords = status == 200 ? StatusWords::update(check) : tr("Couldn’t Check");
        // Only an install Hermes can update in place, and only when there is something to update to.
        const bool available = check.contains("update_available") ? check.value("update_available").toBool()
                                                                  : check.value("behind").toInt() != 0;
        m_canUpdate = status == 200 && check.value("can_apply").toBool() && available;
        emit changed();
    });
}

void StatusPage::loadLogs(const QString &level) {
    if (!m_client)
        return;
    m_logLevel = QStringList{"all", "errors", "warnings"}.contains(level) ? level : QStringLiteral("all");
    m_logsLoading = true;
    m_logsError.clear();
    const int generation = ++m_logsGeneration;
    emit logsChanged();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("file"), QStringLiteral("agent"));
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("200"));
    if (m_logLevel == QLatin1String("errors"))
        query.addQueryItem(QStringLiteral("level"), QStringLiteral("ERROR"));
    else if (m_logLevel == QLatin1String("warnings"))
        query.addQueryItem(QStringLiteral("level"), QStringLiteral("WARNING"));
    m_client->get(QStringLiteral("/api/logs"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_logsGeneration)
            return;
        m_logsLoading = false;
        if (status != 200) {
            m_logsError = failure(status, body);
            emit logsChanged();
            return;
        }
        m_logs.clear();
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("lines").toArray()) {
            if (!value.isString())
                continue;
            QString line = value.toString();
            while (line.endsWith(u'\n') || line.endsWith(u'\r'))
                line.chop(1);
            m_logs.append(line);
        }
        emit logsChanged();
    });
}

namespace {
struct Action {
    const char *path;
    const char *name; // its name when the answer names none
    bool body;        // the doctor and the backup take {}; the others take no body
};
const QHash<QString, Action> &actions() {
    static const QHash<QString, Action> list{{"restart", {"/api/gateway/restart", "gateway-restart", false}},
                                             {"update", {"/api/hermes/update", "hermes-update", false}},
                                             {"doctor", {"/api/ops/doctor", "doctor", true}},
                                             {"audit", {"/api/ops/security-audit", "security-audit", false}},
                                             {"backup", {"/api/ops/backup", "backup", true}}};
    return list;
}
} // namespace

QString StatusPage::words(const QString &state) const {
    const bool restart = m_actionKind == QLatin1String("restart");
    const bool update = m_actionKind == QLatin1String("update");
    if (state == QLatin1String("running"))
        return restart ? tr("Restarting…") : update ? tr("Updating…") : tr("Running…");
    if (state == QLatin1String("stalled"))
        return restart  ? tr("Still restarting. This page updates when your gateway is back.")
               : update ? tr("Still updating. This page updates when your gateway is back.")
                        : tr("Still running. This page updates when your gateway answers.");
    if (state == QLatin1String("untracked"))
        return update ? tr("Update started. This Hermes doesn’t report an update’s progress, so it can’t be followed here.")
                      : tr("Started. This Hermes doesn’t report its progress, so it can’t be followed here.");
    if (state == QLatin1String("ok"))
        return restart ? tr("Gateway Restarted") : update ? tr("Hermes Updated") : tr("Finished");
    return restart ? tr("The restart didn’t finish.") : update ? tr("The update didn’t finish.") : tr("Finished with Problems");
}

void StatusPage::run(const QString &kind) {
    if (!m_client || m_actionBusy || !actions().contains(kind))
        return;
    const Action action = actions().value(kind);
    m_actionKind = kind;
    m_actionBusy = true;
    m_actionFailed = false;
    m_stalled = false;
    m_actionLines.clear();
    m_actionWords = words(QStringLiteral("running"));
    m_seenRunning = false;
    m_actionName.clear();
    m_actionStarted = QDateTime::currentMSecsSinceEpoch();
    emit actionChanged();
    const auto started = [this, action](int status, const QByteArray &body) {
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            const QString reason = status == 200
                ? answer.value("message").toString(answer.value("error").toString(tr("The gateway couldn’t start that.")))
                : failure(status, body);
            finish(false, Diagnostics::failed(reason));
            return;
        }
        m_actionName = answer.value("name").toString(QString::fromLatin1(action.name));
        m_poll.start();
    };
    if (action.body)
        m_client->post(QString::fromLatin1(action.path), {}, QJsonObject{}, started);
    else
        m_client->send("POST", QString::fromLatin1(action.path), {}, {}, started);
}

void StatusPage::poll() {
    if (!m_client || m_actionName.isEmpty() || !m_actionBusy)
        return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("200"));
    const QString name = QString::fromLatin1(QUrl::toPercentEncoding(m_actionName));
    m_client->get(QStringLiteral("/api/actions/%1/status").arg(name), query, [this](int status, const QByteArray &body) {
        if (!m_actionBusy)
            return;
        if (status == 404) {
            // A Hermes that doesn't report an action's progress: it was started, and can't be followed.
            m_poll.stop();
            finish(true, words(QStringLiteral("untracked")));
            return;
        }
        // Anything else that isn't an answer is a gateway restarting for a moment: keep reading.
        if (status == 200) {
            const QJsonObject answer = QJsonDocument::fromJson(body).object();
            QStringList lines;
            for (const QJsonValue &value : answer.value("lines").toArray()) {
                if (!value.isString())
                    continue;
                QString line = value.toString();
                while (line.endsWith(u'\n') || line.endsWith(u'\r'))
                    line.chop(1);
                lines << line;
            }
            if (!lines.isEmpty() && lines != m_actionLines) {
                m_actionLines = lines;
                emit actionChanged();
            }
            const bool exited = answer.value("exit_code").isDouble();
            const bool running = answer.contains("running") ? answer.value("running").toBool() : !exited;
            m_seenRunning = m_seenRunning || running;
            // Not running and no exit code before it was ever seen running is an older run's status: keep reading.
            if (!running && (exited || m_seenRunning)) {
                m_poll.stop();
                const bool ok = answer.value("exit_code").toInt() == 0;
                finish(ok, words(ok ? QStringLiteral("ok") : QStringLiteral("failed")));
                return;
            }
        }
        if (!m_stalled && QDateTime::currentMSecsSinceEpoch() - m_actionStarted > m_patience) {
            m_stalled = true;
            m_actionWords = words(QStringLiteral("stalled"));
            emit actionChanged();
        }
    });
}

void StatusPage::finish(bool ok, const QString &words) {
    m_actionBusy = false;
    m_actionFailed = !ok;
    m_actionWords = words;
    emit actionChanged();
    // A restart or an update changes what the gateway reports.
    if (m_actionKind == QLatin1String("restart") || m_actionKind == QLatin1String("update"))
        refresh();
}

// ---- Usage

void UsagePage::load(int days) {
    if (!m_client)
        return;
    m_days = days == 7 || days == 90 ? days : 30;
    m_loading = true;
    m_error.clear();
    const int generation = ++m_generation;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("days"), QString::number(m_days));
    m_client->get(QStringLiteral("/api/analytics/usage"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        const QJsonDocument json = QJsonDocument::fromJson(body);
        if (status != 200 || !json.isObject()) {
            m_error = status == 200 ? tr("Your gateway’s answer couldn’t be read.") : failure(status, body);
            emit changed();
            return;
        }
        read(json.object(), m_days);
    });
}

void UsagePage::read(const QJsonObject &answer, int asked) {
    m_days = answer.value("period_days").isDouble() ? answer.value("period_days").toInt() : asked;
    const QJsonObject totals = answer.value("totals").toObject();
    qint64 tokens = -1;
    if (totals.value("total_tokens").isDouble())
        tokens = totals.value("total_tokens").toInteger();
    else if (totals.value("total_input").isDouble() || totals.value("total_output").isDouble())
        tokens = totals.value("total_input").toInteger() + totals.value("total_output").toInteger();
    const qint64 sessions = totals.value("total_sessions").isDouble() ? totals.value("total_sessions").toInteger() : -1;
    m_tokens = tokens < 0 ? QStringLiteral("—") : StatusWords::compact(tokens);
    m_sessions = sessions < 0 ? QStringLiteral("—") : QLocale().toString(sessions);
    m_cost = StatusWords::cost(totals.value("total_estimated_cost").toDouble(), totals.value("total_estimated_cost").isDouble());

    struct Day {
        QDate date;
        qint64 tokens;
        qint64 sessions;
    };
    QList<Day> days;
    QSet<QString> seen;
    for (const QJsonValue &value : answer.value("daily").toArray()) {
        const QJsonObject row = value.toObject();
        const QString day = row.value("day").toString().left(10);
        const QDate date = QDate::fromString(day, Qt::ISODate);
        if (!date.isValid() || seen.contains(day))
            continue;
        seen.insert(day);
        days.append({date, qMax<qint64>(0, row.value("input_tokens").toInteger()) + qMax<qint64>(0, row.value("output_tokens").toInteger()),
                     qMax<qint64>(0, row.value("sessions").toInteger())});
    }
    std::sort(days.begin(), days.end(), [](const Day &a, const Day &b) { return a.date < b.date; });
    qint64 most = 0;
    const Day *peak = nullptr;
    for (const Day &day : std::as_const(days)) {
        if (day.tokens > most) {
            most = day.tokens;
            peak = &day;
        }
    }
    m_daily.clear();
    for (const Day &day : std::as_const(days))
        m_daily.append(QVariantMap{{"day", QLocale().toString(day.date, QStringLiteral("MMM d"))}, {"tokens", StatusWords::compact(day.tokens)},
                                   {"share", most > 0 ? double(day.tokens) / double(most) : 0.0}});
    m_peak = peak ? tr("Most on %1: %2").arg(QLocale().toString(peak->date, QStringLiteral("MMMM d")), StatusWords::compact(peak->tokens))
                  : QString();

    m_models.clear();
    QSet<QString> names;
    for (const QJsonValue &value : answer.value("by_model").toArray()) {
        const QJsonObject row = value.toObject();
        const QString name = row.value("model").toString();
        if (name.isEmpty() || names.contains(name))
            continue;
        names.insert(name);
        const qint64 used = qMax<qint64>(0, row.value("input_tokens").toInteger() + row.value("output_tokens").toInteger());
        QStringList parts{StatusWords::compact(used)};
        if (row.value("sessions").isDouble())
            parts << tr("%n sessions", "", row.value("sessions").toInt());
        if (row.value("estimated_cost").isDouble())
            parts << StatusWords::cost(row.value("estimated_cost").toDouble(), true);
        m_models.append(QVariantMap{{"name", name}, {"detail", parts.join(QStringLiteral(" · "))}});
    }
    m_skills.clear();
    QSet<QString> skillNames;
    for (const QJsonValue &value : answer.value("skills").toObject().value("top_skills").toArray()) {
        const QJsonObject row = value.toObject();
        const QString name = row.value("skill").toString();
        if (name.isEmpty() || skillNames.contains(name))
            continue;
        skillNames.insert(name);
        const int count = row.value("total_count").isDouble() ? row.value("total_count").toInt()
                                                              : row.value("view_count").toInt() + row.value("manage_count").toInt();
        m_skills.append(QVariantMap{{"name", name}, {"detail", tr("Used %n times", "", qMax(0, count))}});
    }
    bool quiet = true;
    for (const Day &day : std::as_const(days))
        quiet = quiet && day.tokens == 0 && day.sessions == 0;
    m_empty = quiet && m_models.isEmpty() && sessions <= 0 && tokens <= 0;
    emit changed();
}
