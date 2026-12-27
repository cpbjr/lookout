// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hermesupdate.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

#include "gatewayclient.h"

namespace HermesUpdate {

namespace {
QString text(const QJsonValue &value) {
    if (value.isDouble())
        return QString::number(value.toDouble());
    return value.toString().trimmed();
}
} // namespace

Check check(const QJsonObject &json) {
    Check c;
    c.hasBehind = json.value("behind").isDouble();
    c.behind = json.value("behind").toInt();
    c.updateAvailable = json.contains("update_available") ? json.value("update_available").toBool() : (c.hasBehind && c.behind != 0);
    c.canApply = json.value("can_apply").toBool();
    c.channelSelectable = json.value("channel_selectable").toBool();
    c.message = text(json.value("message"));
    c.currentVersion = text(json.value("current_version"));
    c.command = text(json.value("update_command"));
    c.installMethod = text(json.value("install_method"));
    c.channel = text(json.value("channel"));
    c.sourceVersion = text(json.value("source_version"));
    c.rollbackTo = text(json.value("rollback_to"));
    for (const QJsonValue &value : json.value("commits").toArray()) {
        const QJsonObject o = value.toObject();
        const QString summary = text(o.value("summary"));
        if (summary.isEmpty())
            continue;
        c.commits.append({text(o.value("sha")), summary, text(o.value("author"))});
    }
    return c;
}

QString words(const Check &c) {
    if (!c.hasBehind)
        return c.updateAvailable ? QObject::tr("Update Available") : QObject::tr("Couldn’t Check");
    if (c.behind == 0 && !c.updateAvailable)
        return QObject::tr("Up to Date");
    if (c.behind > 0)
        return c.behind == 1 ? QObject::tr("1 Update Available") : QObject::tr("%1 Updates Available").arg(c.behind);
    return QObject::tr("Update Available");
}

bool couldNotCheck(const Check &c) {
    return !c.hasBehind && !c.updateAvailable;
}

QString methodWords(const QString &code) {
    const QString key = code.toLower();
    if (QStringList{"docker", "image-marker", "image-marker-invalid", "docker_update_unsupported"}.contains(key))
        return QObject::tr("Hermes runs in a Docker container here");
    if (key == u"apt" || key == u"apt_update_required")
        return QObject::tr("Hermes was installed with the system’s package manager (APT)");
    if (QStringList{"nix", "nixos", "nix_update_unsupported"}.contains(key))
        return QObject::tr("Hermes was installed with Nix");
    if (key == u"commit-build" || key == u"desktop-app")
        return QObject::tr("Hermes here is a fixed build that came with an app");
    if (key == u"managed-runtime" || key == u"dashboard_update_managed_externally")
        return QObject::tr("Hermes here is updated by whatever runs it");
    if (key == u"update_not_in_place")
        return QObject::tr("Hermes here wasn’t installed in a way it can update itself");
    return {};
}

QStringList channels() {
    return {QStringLiteral("stable"), QStringLiteral("canary"), QStringLiteral("main")};
}

QString channelTitle(const QString &channel) {
    const QString key = channel.trimmed().toLower();
    if (key == u"stable" || key.isEmpty())
        return QObject::tr("Stable");
    if (key == u"canary")
        return QObject::tr("Canary");
    if (key == u"main")
        return QObject::tr("Main");
    return key.left(1).toUpper() + key.mid(1);
}

QString profileOf(const QString &label) {
    QString name = label.trimmed();
    for (const QString &suffix : {QStringLiteral(".service"), QStringLiteral(".plist")})
        if (name.endsWith(suffix))
            name.chop(suffix.size());
    for (const QString &prefix : {QStringLiteral("ai.hermes.gateway"), QStringLiteral("hermes-gateway")}) {
        if (!name.startsWith(prefix))
            continue;
        const QString rest = name.mid(prefix.size());
        if (rest.isEmpty())
            return QStringLiteral("default");
        if (rest.startsWith(u'-') || rest.startsWith(u'@') || rest.startsWith(u'.')) {
            const QString profile = rest.mid(1);
            return profile.isEmpty() ? QStringLiteral("default") : profile;
        }
    }
    return {};
}

namespace {
bool drainDetail(const QString &line) {
    const QString t = line.trimmed();
    return t.isEmpty() || t.startsWith(u'•') || t.contains(QLatin1String("still draining")) || t.startsWith(QLatin1String("waiting on "))
           || t.startsWith(QLatin1String("finish or kill")) || t.contains(QLatin1String("draining (up to"))
           || t.contains(QLatin1String("for in-flight turns on"));
}
void merge(QStringList &into, const QStringList &more) {
    for (const QString &name : more)
        if (!into.contains(name))
            into << name;
}
} // namespace

Drain drain(const QStringList &lines) {
    static const QRegularExpression posix(QStringLiteral("Waiting up to (\\d+)s for in-flight turns on (.+?) to finish"));
    static const QRegularExpression fleet(QStringLiteral("→ (\\S+): draining \\(up to (\\d+)s\\)"));
    static const QRegularExpression left(QStringLiteral("still draining\\D+(\\d+)s left"));
    Drain d;
    int last = -1;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (const auto m = posix.match(line); m.hasMatch()) {
            QStringList profiles;
            for (const QString &label : m.captured(2).split(u',')) {
                const QString t = label.trimmed();
                if (t.isEmpty())
                    continue;
                const QString p = profileOf(t);
                profiles << (p.isEmpty() ? t : p);
            }
            QStringList kept = d.found && !d.over ? d.profiles : QStringList();
            merge(kept, profiles);
            d = Drain{true, kept, m.captured(1).toInt(), -1, false};
            last = i;
        } else if (const auto f = fleet.match(line); f.hasMatch()) {
            const QString p = profileOf(f.captured(1));
            const QString name = p.isEmpty() ? f.captured(1) : p;
            if (d.found && !d.over) {
                merge(d.profiles, {name});
                d.budget = qMax(d.budget, f.captured(2).toInt());
            } else {
                d = Drain{true, {name}, f.captured(2).toInt(), -1, false};
            }
            last = i;
        } else if (d.found) {
            if (const auto l = left.match(line); l.hasMatch()) {
                d.left = l.captured(1).toInt();
                last = i;
            } else if (line.contains(QLatin1String("waiting on ")) && line.contains(QLatin1String("active work unit"))) {
                last = i;
            }
        }
    }
    if (d.found)
        for (int i = last + 1; i < lines.size(); ++i)
            if (!drainDetail(lines.at(i))) {
                d.over = true;
                break;
            }
    return d;
}

Stage stage(const QStringList &lines) {
    static const QStringList installSigns{"⏸ Paused", "Restoring local changes", "Preparing Node", "Building the", "Syncing bundled skills",
                                          "Checking configuration", "stale __pycache__", "Installing", "dependencies", "Refreshed installer",
                                          "Updating config format", "Model catalog cache"};
    static const QStringList restartSigns{"Restarted paused gateway", "Restarting gateway", "Restarted ", "⟲ Stopping",
                                          "=== hermes-update completed", "Update complete!", "Fleet version check", "Handed gateway profile"};
    Stage s = Checking;
    const Drain d = drain(lines);
    if (d.found)
        s = d.over ? Installing : Draining;
    for (const QString &line : lines) {
        if (std::any_of(restartSigns.begin(), restartSigns.end(), [&](const QString &sign) { return line.contains(sign); }))
            s = qMax(s, Restarting);
        else if (std::any_of(installSigns.begin(), installSigns.end(), [&](const QString &sign) { return line.contains(sign); }))
            s = qMax(s, Installing);
    }
    return s;
}

bool completed(const QStringList &lines, QString *from, QString *to) {
    static const QRegularExpression done(QStringLiteral("Update complete!\\s*\\(v?([^\\s)]+)\\s*→\\s*v?([^\\s)]+)\\)"));
    for (auto it = lines.crbegin(); it != lines.crend(); ++it)
        if (const auto m = done.match(*it); m.hasMatch()) {
            *from = m.captured(1);
            *to = m.captured(2);
            return true;
        }
    return false;
}

QString failure(const QStringList &lines) {
    QStringList kept;
    for (const QString &line : lines) {
        const QString t = line.trimmed();
        if (!t.isEmpty() && !t.startsWith(QLatin1String("===")))
            kept << t;
    }
    for (auto it = kept.crbegin(); it != kept.crend(); ++it)
        if (it->startsWith(u'✗') || it->startsWith(u'✘') || it->startsWith(QLatin1String("Error"))) {
            QString t = *it;
            while (!t.isEmpty() && (t.front() == u'✗' || t.front() == u'✘' || t.front() == u' '))
                t.remove(0, 1);
            return t;
        }
    return kept.isEmpty() ? QString() : kept.last();
}

void Progress::read(const QJsonObject &status) {
    if (status.value("action_id").isString() && !status.value("action_id").toString().isEmpty())
        actionId = status.value("action_id").toString();
    waitingForIdle = status.value("waiting_for_idle").toBool();
    canCancel = status.value("can_cancel").toBool();
    cancelling = status.value("cancelling").toBool();
    cancelled = status.value("cancelled").toBool();
    QStringList fresh;
    for (const QJsonValue &value : status.value("lines").toArray()) {
        if (!value.isString())
            continue;
        QString line = value.toString();
        while (line.endsWith(u'\n') || line.endsWith(u'\r'))
            line.chop(1);
        fresh << line;
    }
    if (!fresh.isEmpty())
        lines = fresh;
    const QJsonObject receipt = status.value("receipt").toObject();
    if (!receipt.isEmpty()) {
        outcome = receipt.value("outcome").toString().toLower();
        const QJsonValue action = receipt.value("user_action");
        owed = action.isObject() ? action.toObject().value("reason").toString() : action.toString();
        if (owed.isEmpty()) {
            const QJsonObject first = receipt.value("followups").toArray().first().toObject();
            owed = first.value("reason").toString(first.value("step").toString());
        }
    }
    Stage next = HermesUpdate::stage(lines);
    if (status.value("waiting_for_idle").toBool())
        next = qMax(next, Draining);
    drain = HermesUpdate::drain(lines);
    // Back after a gap the install had started: the restart happened.
    if (sawGap && (next >= Installing || stage >= Installing))
        next = qMax(next, Restarting);
    const bool running = status.value("running").toBool();
    const bool exited = status.value("exit_code").isDouble();
    if (!running && (exited || cancelled || (!outcome.isEmpty() && outcome != u"running"))) {
        finished = true;
        hasExit = true;
        exitCode = exited ? status.value("exit_code").toInt() : (cancelled ? 1 : (succeeded() ? 0 : 1));
        // A failed or cancelled run stays on the step it stopped on.
        if (exitCode == 0 && !cancelled && outcome != u"failed" && outcome != u"interrupted")
            next = Done;
    }
    stage = qMax(stage, next);
}

void Progress::unanswered() {
    if (stage >= Installing || (drain.found && drain.over))
        sawGap = true;
}

bool Progress::succeeded() const {
    if (!outcome.isEmpty())
        return outcome == u"success" || outcome == u"partial";
    return hasExit && exitCode == 0;
}

QString Progress::state(const QString &step) const {
    static const QHash<QString, Stage> order{{"check", Checking}, {"drain", Draining}, {"install", Installing}, {"restart", Restarting}, {"confirm", Done}};
    if (!order.contains(step))
        return QStringLiteral("waiting");
    const Stage mine = order.value(step);
    const bool failedRun = finished && !succeeded();
    if (step == u"drain" && drainSkipped())
        return QStringLiteral("skipped");
    if (step == u"confirm")
        return failedRun ? QStringLiteral("waiting") : finished ? QStringLiteral("active") : QStringLiteral("waiting");
    if (stage > mine)
        return QStringLiteral("done");
    if (step == u"check")
        return QStringLiteral("done");
    if (stage == mine)
        return failedRun ? QStringLiteral("failed") : QStringLiteral("active");
    return QStringLiteral("waiting");
}

End gatewayEnd(const Progress &progress, const QString &before, const QString &after) {
    if (!after.isEmpty() && !before.isEmpty() && !versionsMatch(after, before))
        return {QStringLiteral("updated"), after, {}};
    if (progress.finishedCancelled())
        return {QStringLiteral("cancelled"), {}, {}};
    const bool failedReceipt = progress.outcome == u"failed" || progress.outcome == u"interrupted";
    if (progress.succeeded() && !failedReceipt) {
        if (after.isEmpty() || before.isEmpty())
            return {QStringLiteral("unconfirmed"), {}, {}};
        return {QStringLiteral("unchanged"), after, {}};
    }
    QString reason = progress.owed;
    if (reason.isEmpty())
        reason = failure(progress.lines);
    if (reason.isEmpty() && progress.hasExit)
        reason = QObject::tr("Hermes stopped with an error (exit %1).").arg(progress.exitCode);
    if (reason.isEmpty())
        reason = QObject::tr("The update didn’t finish.");
    return {QStringLiteral("failed"), {}, reason};
}

bool stopsReading(int attempt, const Progress &progress) {
    return progress.hasExit && attempt >= 3 && progress.exitCode != 0;
}

QString normalized(const QString &version) {
    QString t = version.trimmed().toLower();
    if (t.startsWith(QLatin1String("hermes ")))
        t.remove(0, 7);
    if (t.startsWith(u'v'))
        t.remove(0, 1);
    return t;
}

bool versionsMatch(const QString &a, const QString &b) {
    return normalized(a) == normalized(b);
}

QString list(const QStringList &names) {
    if (names.isEmpty())
        return {};
    if (names.size() == 1)
        return names.first();
    return QObject::tr("%1 and %2").arg(names.mid(0, names.size() - 1).join(QStringLiteral(", ")), names.last());
}

QString minutes(int seconds) {
    const int total = int(std::ceil(seconds / 60.0));
    if (total < 1)
        return QObject::tr("under a minute");
    if (total < 60)
        return QObject::tr("%1 min").arg(total);
    const int hours = total / 60, rest = total % 60;
    return rest == 0 ? QObject::tr("%1 hr").arg(hours) : QObject::tr("%1 hr %2 min").arg(hours).arg(rest);
}

QString versions(const QString &from, const QString &to) {
    const QString a = normalized(from), b = normalized(to);
    if (!a.isEmpty() && !b.isEmpty() && a != b)
        return a + QStringLiteral(" → ") + b;
    if (!a.isEmpty())
        return a;
    if (!b.isEmpty())
        return QStringLiteral("→ ") + b;
    return {};
}

} // namespace HermesUpdate

using namespace HermesUpdate;

UpdateSheet::UpdateSheet(QObject *parent) : QObject(parent) {
    m_poll.setInterval(1500);
    m_versionTimer.setInterval(5000);
    m_versionTimer.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &UpdateSheet::poll);
    connect(&m_versionTimer, &QTimer::timeout, this, &UpdateSheet::readVersion);
}

QString UpdateSheet::botName(const QString &profile) const {
    return m_names.value(profile, profile);
}

void UpdateSheet::openFor(const QString &gatewayName) {
    if (m_open)
        return;
    m_open = true;
    // A run under way comes back as it is.
    if (m_phase == u"working") {
        emit changed();
        return;
    }
    m_name = gatewayName;
    runCheck(true);
}

void UpdateSheet::close() {
    m_open = false;
    // Only a run under way is kept; anything else starts again next time.
    if (m_phase != u"working") {
        ++m_generation;
        m_phase.clear();
    }
    emit changed();
}

void UpdateSheet::checkAgain() {
    if (m_phase == u"working")
        return;
    runCheck(true);
}

void UpdateSheet::runCheck(bool force) {
    if (!m_client)
        return;
    const int generation = ++m_generation;
    m_phase = QStringLiteral("checking");
    m_cancelSending = false;
    m_cancelError.clear();
    m_checkFailed = false;
    m_note.clear();
    m_channelError.clear();
    m_progress = Progress();
    m_end = End();
    emit changed();
    QUrlQuery query;
    if (force)
        query.addQueryItem(QStringLiteral("force"), QStringLiteral("true"));
    m_client->get(QStringLiteral("/api/hermes/update/check"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status != 200) {
            m_checkFailed = true;
            const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
            endWith(QStringLiteral("failed"), {}, status == 0 ? tr("Your gateway didn’t answer.")
                                                  : !detail.isEmpty() ? detail : tr("Your gateway answered %1.").arg(status));
            return;
        }
        apply(check(QJsonDocument::fromJson(body).object()));
    });
}

void UpdateSheet::apply(const Check &c) {
    m_channel = c.channel;
    m_channelSelectable = c.channelSelectable;
    m_from = c.currentVersion;
    m_to = !c.sourceVersion.isEmpty() ? c.sourceVersion : c.rollbackTo;
    m_commits = c.commits;
    m_command = c.command;
    m_note.clear();
    const int generation = m_generation;
    const auto decide = [this, c] {
        if (couldNotCheck(c)) {
            m_checkFailed = true;
            endWith(QStringLiteral("failed"), {}, !c.message.isEmpty() ? c.message : tr("Hermes couldn’t reach its update source. Try again later."));
        } else if (!c.updateAvailable) {
            endWith(QStringLiteral("upToDate"), m_from);
        } else if (!c.canApply) {
            QString method = methodWords(c.installMethod);
            if (method.isEmpty())
                method = !c.message.isEmpty() ? c.message : tr("Hermes here wasn’t installed in a way it can update itself");
            endWith(QStringLiteral("cantUpdate"), {}, method);
        } else {
            if (!c.rollbackTo.isEmpty())
                m_note = tr("This moves %1 back to release %2.").arg(m_name, c.rollbackTo);
            m_phase = QStringLiteral("asking");
            emit changed();
        }
    };
    if (!m_from.isEmpty()) {
        decide();
        return;
    }
    // No version in the check: the status says which Hermes it is.
    m_client->get(QStringLiteral("/api/status"), {}, [this, generation, decide](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status == 200)
            m_from = text(QJsonDocument::fromJson(body).object().value("version"));
        decide();
    });
}

void UpdateSheet::selectChannel(const QString &channel) {
    if (!m_client || !canSelectChannel() || !channels().contains(channel) || channel == m_channel)
        return;
    m_changingChannel = true;
    m_channelError.clear();
    const int generation = ++m_generation;
    emit changed();
    m_client->post(QStringLiteral("/api/hermes/update/channel"), {}, QJsonObject{{"channel", channel}},
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_changingChannel = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200) {
            m_channelError = status == 404 || status == 405 ? tr("This Hermes gateway does not support switching update channels yet.")
                             : json.value("detail").isString() ? json.value("detail").toString()
                             : status == 0 ? tr("Your gateway didn’t answer.") : tr("Your gateway answered %1.").arg(status);
            emit changed();
            return;
        }
        m_end = End();
        m_phase = QStringLiteral("checking");
        apply(check(json));
    });
}

void UpdateSheet::confirm() {
    if (!m_client || m_phase != u"asking")
        return;
    const int generation = ++m_generation;
    m_phase = QStringLiteral("working");
    m_progress = Progress();
    m_drainDeadline = 0;
    m_versionAttempts = 0;
    m_cancelSending = false;
    m_cancelError.clear();
    emit changed();
    m_client->send("POST", QStringLiteral("/api/hermes/update"), {}, {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status == 200 && json.value("ok") == QJsonValue(false)) {
            // Refused: this Hermes won't update itself here.
            m_command = json.value("update_command").toString();
            QString method = methodWords(json.value("error").toString());
            if (method.isEmpty())
                method = json.value("message").toString(tr("The gateway couldn’t start the update."));
            endWith(QStringLiteral("cantUpdate"), {}, method);
            return;
        }
        if (status != 200) {
            const QString detail = json.value("detail").toString();
            endWith(QStringLiteral("failed"), {}, !detail.isEmpty() ? detail : status == 0 ? tr("Your gateway didn’t answer.")
                                                                                            : tr("Your gateway answered %1.").arg(status));
            return;
        }
        m_actionName = json.value("name").toString(QStringLiteral("hermes-update"));
        m_poll.start();
    });
}

bool UpdateSheet::canCancelUpdate() const {
    return m_phase == u"working" && m_progress.canCancel && !m_progress.cancelling && !m_cancelSending;
}

bool UpdateSheet::cancelling() const {
    return m_cancelSending || m_progress.cancelling;
}

void UpdateSheet::cancelUpdate() {
    if (!m_client || !canCancelUpdate())
        return;
    const int generation = m_generation;
    m_cancelSending = true;
    m_cancelError.clear();
    emit changed();
    QJsonObject body;
    if (!m_progress.actionId.isEmpty())
        body.insert(QStringLiteral("action_id"), m_progress.actionId);
    m_client->post(QStringLiteral("/api/hermes/update/cancel"), {}, body,
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_phase != u"working")
            return;
        m_cancelSending = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const bool cancelled = json.contains("cancelled") ? json.value("cancelled").toBool()
                                                          : json.value("ok").toBool(false);
        if (status != 200 || !cancelled) {
            QString why = json.value("detail").toString().trimmed();
            if (why.isEmpty())
                why = json.value("message").toString().trimmed();
            if (why.isEmpty())
                why = status == 200 ? tr("Your gateway refused to cancel the update.") : status == 0
                    ? tr("Your gateway didn’t answer.") : tr("Your gateway answered %1.").arg(status);
            m_cancelError = why;
            emit changed();
            return;
        }
        if (json.value("pending_exit").toBool())
            m_progress.cancelling = true;
        else
            m_progress.cancelled = true;
        emit changed();
        m_poll.start();
    });
}

void UpdateSheet::poll() {
    if (!m_client || m_phase != u"working")
        return;
    const int generation = m_generation;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("lines"), QStringLiteral("200"));
    m_client->get(QStringLiteral("/api/actions/%1/status").arg(QString::fromLatin1(QUrl::toPercentEncoding(m_actionName))), query,
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_phase != u"working")
            return;
        if (status == 404) {
            // A Hermes that doesn't report the update's progress: read its version until it says.
            m_poll.stop();
            m_progress.finished = true;
            m_versionAttempts = 0;
            readVersion();
            return;
        }
        if (status != 200) {
            m_progress.unanswered();
            emit changed();
            return;
        }
        const Drain before = m_progress.drain;
        m_progress.read(QJsonDocument::fromJson(body).object());
        const Drain &now = m_progress.drain;
        const qint64 at = QDateTime::currentMSecsSinceEpoch();
        if (now.found && (!before.found || before.budget != now.budget || before.profiles != now.profiles))
            m_drainDeadline = at + qint64(now.budget) * 1000;
        if (now.found && now.left >= 0 && now.left != before.left)
            m_drainDeadline = at + qint64(now.left) * 1000;
        if (m_progress.finished) {
            m_poll.stop();
            m_versionAttempts = 0;
            if (m_progress.finishedCancelled())
                endWith(QStringLiteral("cancelled"));
            else
                readVersion();
        }
        emit changed();
    });
}

void UpdateSheet::readVersion() {
    if (!m_client || m_phase != u"working")
        return;
    const int generation = m_generation;
    m_client->get(QStringLiteral("/api/status"), {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_phase != u"working")
            return;
        const QString after = status == 200 ? text(QJsonDocument::fromJson(body).object().value("version")) : QString();
        if (!after.isEmpty())
            m_lastVersion = after;
        const int attempt = m_versionAttempts++;
        if (!after.isEmpty() && !m_from.isEmpty() && !versionsMatch(after, m_from)) {
            endWith(QStringLiteral("updated"), after);
            return;
        }
        // Read for about a minute and a half: Hermes may still be restarting.
        if (stopsReading(attempt, m_progress) || attempt >= 17) {
            const End end = gatewayEnd(m_progress, m_from, after.isEmpty() ? m_lastVersion : after);
            endWith(end.kind, end.version, end.reason);
            return;
        }
        m_versionTimer.start();
    });
}

void UpdateSheet::endWith(const QString &kind, const QString &version, const QString &reason) {
    const bool wasWorking = m_phase == u"working";
    m_poll.stop();
    m_versionTimer.stop();
    m_end = End{kind, version, reason};
    if (kind == u"unchanged" && m_progress.finished) {
        QString from, to;
        if (completed(m_progress.lines, &from, &to) && !versionsMatch(to, version))
            m_note = tr("Hermes says it installed %1, but %2 still reports %3. Restarting Hermes may finish it.")
                         .arg(normalized(to), m_name, normalized(version));
    }
    m_phase = QStringLiteral("ended");
    emit changed();
    if (wasWorking)
        emit finished();
}

QString UpdateSheet::headline() const {
    if (m_phase == u"checking")
        return tr("Checking %1…").arg(m_name);
    if (m_phase == u"asking")
        return tr("Update Hermes on %1").arg(m_name);
    if (m_phase == u"working")
        return m_progress.state(QStringLiteral("drain")) == u"active" ? tr("Waiting for Bots…") : tr("Updating Hermes on %1…").arg(m_name);
    if (m_phase != u"ended")
        return {};
    if (m_end.kind == u"updated")
        return tr("Updated to %1").arg(normalized(m_end.version));
    if (m_end.kind == u"upToDate")
        return tr("Hermes Is Up to Date");
    if (m_end.kind == u"cantUpdate")
        return tr("%1 Can’t Update Itself").arg(m_name);
    if (m_end.kind == u"unchanged")
        return m_end.version.isEmpty() ? tr("Version Unchanged") : tr("Still on %1").arg(normalized(m_end.version));
    if (m_end.kind == u"cancelled")
        return tr("Update Cancelled");
    if (m_end.kind == u"unconfirmed")
        return tr("Couldn’t Confirm the Version");
    return m_checkFailed ? tr("Couldn’t Check for Updates") : tr("The Update Didn’t Finish");
}

QString UpdateSheet::versions() const {
    if (m_phase == u"checking")
        return {};
    if (m_phase == u"ended") {
        if (m_end.kind == u"updated")
            return HermesUpdate::versions(m_from, m_end.version);
        if (m_end.kind == u"upToDate")
            return normalized(m_end.version);
        if (m_end.kind == u"unchanged")
            return normalized(m_end.version.isEmpty() ? m_from : m_end.version);
    }
    return HermesUpdate::versions(m_from, m_to);
}

QString UpdateSheet::line() const {
    if (m_phase == u"asking")
        return tr("Bots finish the replies they’re working on, then Hermes installs the update and restarts. Hermes can’t skip that wait.");
    if (m_phase == u"working")
        return tr("You can close this. The update keeps going, and Status & Maintenance shows how it’s doing.");
    if (m_phase != u"ended")
        return {};
    if (m_end.kind == u"updated")
        return !m_note.isEmpty() ? m_note : tr("%1 is back and running the new Hermes.").arg(m_name);
    if (m_end.kind == u"upToDate")
        return tr("%1 runs the newest Hermes. Nothing to do.").arg(m_name);
    if (m_end.kind == u"cantUpdate")
        return m_command.isEmpty() ? tr("%1, so it’s updated wherever it’s run from, not from here.").arg(m_end.reason)
                                   : tr("%1. Run this on %2 to update it:").arg(m_end.reason, m_name);
    if (m_end.kind == u"unchanged")
        return !m_note.isEmpty() ? m_note : tr("The update finished, but %1 still reports the same version.").arg(m_name);
    if (m_end.kind == u"cancelled")
        return tr("Nothing changed. %1 stays on its version.").arg(m_name);
    if (m_end.kind == u"unconfirmed")
        return tr("The update finished, but %1 didn’t answer with its version. Check Status & Maintenance in a minute.").arg(m_name);
    return m_end.reason;
}

QVariantList UpdateSheet::notes() const {
    QVariantList out;
    for (int i = 0; i < qMin(8, int(m_commits.size())); ++i)
        out.append(QVariantMap{{"sha", m_commits.at(i).sha.left(7)}, {"summary", m_commits.at(i).summary}});
    return out;
}

QVariantList UpdateSheet::steps() const {
    if (m_phase != u"asking" && m_phase != u"working" && !(m_phase == u"ended" && m_progress.stage > Checking))
        return {};
    static const QStringList ids{"check", "drain", "install", "restart", "confirm"};
    QVariantList out;
    for (const QString &id : ids) {
        QString state = m_phase == u"asking" ? (id == u"check" ? QStringLiteral("done") : QStringLiteral("waiting")) : m_progress.state(id);
        if (m_phase == u"ended" && id == u"confirm")
            state = m_end.kind == u"updated" ? QStringLiteral("done") : m_end.kind == u"failed" ? QStringLiteral("waiting") : QStringLiteral("failed");
        const QString title = id == u"check"     ? tr("Check")
                              : id == u"drain"   ? tr("Wait for Bots")
                              : id == u"install" ? tr("Install")
                              : id == u"restart" ? tr("Restart")
                                                 : tr("Confirm");
        QString detail;
        if (m_phase == u"asking") {
            if (id == u"drain")
                detail = tr("Bots finish the replies they’re working on first. This can take a while.");
            else if (id == u"restart")
                detail = tr("Replies pause for a minute or two.");
        } else if (state == u"active") {
            if (id == u"drain") {
                QStringList who;
                for (const QString &profile : m_progress.drain.profiles)
                    who << botName(profile);
                detail = who.isEmpty() ? tr("Finishing replies") : tr("Finishing replies on %1").arg(list(who));
                if (m_drainDeadline > 0)
                    detail += QStringLiteral(" · ") + tr("up to %1").arg(minutes(int((m_drainDeadline - QDateTime::currentMSecsSinceEpoch()) / 1000)));
            } else if (id == u"install") {
                detail = tr("Installing the new Hermes");
            } else if (id == u"restart") {
                detail = tr("Waiting for %1 to come back").arg(m_name);
            } else if (id == u"confirm") {
                detail = tr("Reading %1’s version").arg(m_name);
            }
        } else if (state == u"skipped" && id == u"drain") {
            detail = tr("No bots were busy");
        }
        out.append(QVariantMap{{"id", id}, {"title", title}, {"state", state}, {"detail", detail}});
    }
    return out;
}

bool UpdateSheet::canTryAgain() const {
    return m_phase == u"ended" && (m_end.kind == u"failed" || m_end.kind == u"unconfirmed");
}

void UpdateSheet::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

QString UpdateSheet::copyDetails() const {
    QStringList lines{tr("Update Hermes on %1").arg(m_name), headline()};
    if (!versions().isEmpty())
        lines << versions();
    if (!line().isEmpty())
        lines << line();
    if (!m_progress.lines.isEmpty())
        lines << QString() << m_progress.lines;
    const QString text = lines.join(u'\n');
    copy(text);
    return text;
}
