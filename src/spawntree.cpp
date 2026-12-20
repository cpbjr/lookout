// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "spawntree.h"

#include <QDateTime>
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

#include "gatewayclient.h"
#include "modelnames.h"

namespace SpawnTree {

Status statusOf(const QString &raw) {
    const QString s = raw.toLower();
    if (QStringList{"queued", "pending", "waiting", "starting"}.contains(s))
        return Status::Queued;
    if (QStringList{"done", "completed", "complete", "finished", "success", "succeeded"}.contains(s))
        return Status::Done;
    if (QStringList{"failed", "error", "errored", "interrupted", "timeout", "timed_out", "cancelled", "canceled", "killed"}.contains(s))
        return Status::Failed;
    return Status::Running;
}

QString statusWord(Status status) {
    switch (status) {
    case Status::Queued: return QObject::tr("Queued");
    case Status::Done: return QObject::tr("Done");
    case Status::Failed: return QObject::tr("Failed");
    case Status::Running: break;
    }
    return QObject::tr("Running");
}

namespace {
QString text(const QJsonValue &value) {
    if (value.isString())
        return value.toString().trimmed();
    if (value.isDouble())
        return QString::number(value.toInteger());
    return {};
}
} // namespace

std::optional<Record> fromJson(const QJsonObject &json) {
    Record record;
    record.id = text(json.value("subagent_id"));
    if (record.id.isEmpty())
        return std::nullopt;
    record.parentId = text(json.value("parent_id"));
    record.goal = json.value("goal").toString().simplified();
    record.model = json.value("model").toString();
    if (json.value("started_at").isDouble())
        record.startedAt = json.value("started_at").toDouble();
    else if (json.value("started_at").isString()) // a numeral, or an ISO time
        record.startedAt = json.value("started_at").toString().toDouble() > 0
                               ? json.value("started_at").toString().toDouble()
                               : QDateTime::fromString(json.value("started_at").toString(), Qt::ISODate).toMSecsSinceEpoch() / 1000.0;
    if (record.startedAt <= 0)
        record.startedAt = -1;
    record.status = statusOf(json.value("status").toString());
    if (json.value("tool_count").isDouble())
        record.toolCount = qMax(0, json.value("tool_count").toInt());
    record.ownerSession = text(json.value("owner_agent_session_id"));
    return record;
}

QList<QPair<Record, int>> flatten(const QList<Record> &records) {
    QHash<QString, Record> byId;
    QStringList order;
    for (const Record &record : records) {
        if (byId.contains(record.id))
            continue;
        byId.insert(record.id, record);
        order.append(record.id);
    }
    QHash<QString, int> position;
    for (int i = 0; i < order.size(); ++i)
        position.insert(order.at(i), i);
    const auto earlier = [&](const QString &a, const QString &b) {
        const double x = byId.value(a).startedAt < 0 ? std::numeric_limits<double>::max() : byId.value(a).startedAt;
        const double y = byId.value(b).startedAt < 0 ? std::numeric_limits<double>::max() : byId.value(b).startedAt;
        return x != y ? x < y : position.value(a) < position.value(b);
    };
    QHash<QString, QStringList> children;
    QStringList roots;
    for (const QString &id : std::as_const(order)) {
        const QString parent = byId.value(id).parentId;
        if (!parent.isEmpty() && parent != id && byId.contains(parent))
            children[parent].append(id);
        else
            roots.append(id);
    }
    QList<QPair<Record, int>> out;
    QSet<QString> visited;
    const auto walk = [&](const QString &start) {
        QList<QPair<QString, int>> stack{{start, 0}};
        while (!stack.isEmpty()) {
            const auto [id, level] = stack.takeLast();
            if (visited.contains(id))
                continue;
            visited.insert(id);
            out.append({byId.value(id), level});
            QStringList kids = children.value(id);
            std::sort(kids.begin(), kids.end(), earlier);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it)
                if (!visited.contains(*it))
                    stack.append({*it, level + 1});
        }
    };
    std::sort(roots.begin(), roots.end(), earlier);
    for (const QString &root : std::as_const(roots))
        walk(root);
    // What is left sits on a cycle, or hangs from one: enter each at its earliest member.
    while (true) {
        QString next;
        for (const QString &id : std::as_const(order))
            if (!visited.contains(id) && (next.isEmpty() || earlier(id, next)))
                next = id;
        if (next.isEmpty())
            break;
        walk(next);
    }
    return out;
}

int Tree::total() const {
    int count = 0;
    for (const Bot &bot : bots)
        for (const Chat &chat : bot.chats)
            count += chat.rows.size();
    return count;
}

int Tree::active() const {
    int count = 0;
    for (const Bot &bot : bots)
        for (const Chat &chat : bot.chats)
            for (const Row &row : chat.rows)
                count += row.record.status == Status::Running ? 1 : 0;
    return count;
}

Tree build(const QList<QPair<QString, QList<Record>>> &answers, const QList<bool> &paused,
           const QHash<QString, Session> &sessions) {
    QHash<QString, QString> owner; // subagent → bot
    QStringList order;
    QHash<QString, Record> records;
    for (const auto &[profile, list] : answers) {
        for (const Record &record : list) {
            if (records.contains(record.id))
                continue;
            records.insert(record.id, record);
            order.append(record.id);
            const auto known = sessions.find(record.ownerSession);
            owner.insert(record.id, known != sessions.end() && !record.ownerSession.isEmpty() ? known->profile : profile);
        }
    }
    QStringList profiles;
    for (const auto &answer : answers)
        if (!profiles.contains(answer.first))
            profiles.append(answer.first);
    for (const QString &id : std::as_const(order))
        if (!profiles.contains(owner.value(id)))
            profiles.append(owner.value(id));

    Tree tree;
    tree.paused = std::any_of(paused.begin(), paused.end(), [](bool p) { return p; });
    for (const QString &profile : std::as_const(profiles)) {
        QStringList chatOrder;
        QHash<QString, QList<Record>> byChat;
        for (const QString &id : std::as_const(order)) {
            if (owner.value(id) != profile)
                continue;
            const Record &record = records[id];
            if (!byChat.contains(record.ownerSession))
                chatOrder.append(record.ownerSession);
            byChat[record.ownerSession].append(record);
        }
        if (chatOrder.isEmpty())
            continue;
        Bot bot{profile, {}};
        for (const QString &key : std::as_const(chatOrder)) {
            const QString title = sessions.value(key).title.trimmed();
            Chat chat{profile, key, title.isEmpty() ? QObject::tr("Chat") : title, {}};
            for (const auto &[record, level] : flatten(byChat.value(key)))
                chat.rows.append({record, level});
            bot.chats.append(chat);
        }
        tree.bots.append(bot);
    }
    return tree;
}

QString duration(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds >= 3.2e9)
        return {};
    const qint64 s = qint64(seconds);
    if (s < 60)
        return QStringLiteral("%1s").arg(s);
    if (s < 3600)
        return QStringLiteral("%1m %2s").arg(s / 60).arg(s % 60);
    if (s < 86400)
        return QStringLiteral("%1h %2m").arg(s / 3600).arg(s % 3600 / 60);
    return QStringLiteral("%1d %2h").arg(s / 86400).arg(s % 86400 / 3600);
}

QString detail(const Record &record, double now) {
    QStringList parts;
    if (!record.model.isEmpty())
        parts << ModelNames::displayName(record.model);
    if (record.toolCount >= 0)
        parts << QObject::tr("%n tools", "", record.toolCount);
    switch (record.status) {
    case Status::Running: {
        const QString time = record.startedAt >= 0 ? duration(now - record.startedAt) : QString();
        parts << (time.isEmpty() ? QObject::tr("running") : QObject::tr("running %1").arg(time));
        break;
    }
    case Status::Queued: parts << QObject::tr("queued"); break;
    case Status::Done: parts << QObject::tr("done"); break;
    case Status::Failed: parts << QObject::tr("failed"); break;
    }
    return parts.join(QStringLiteral(" · "));
}

} // namespace SpawnTree

// ---- The page

SpawnTreePage::SpawnTreePage(QObject *parent) : QObject(parent) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SpawnTreePage::refresh);
}

void SpawnTreePage::start() {
    m_timer.stop();
    refresh();
}

void SpawnTreePage::stop() {
    m_timer.stop();
    ++m_generation;
    m_reading = false;
}

void SpawnTreePage::refresh() {
    if (!m_client || m_reading)
        return;
    const QStringList bots = m_bots ? m_bots() : QStringList{QStringLiteral("default")};
    if (bots.isEmpty())
        return;
    m_reading = true;
    const int generation = ++m_generation;
    struct Round {
        QList<QPair<QString, QList<SpawnTree::Record>>> answers;
        QList<bool> paused;
        int left = 0;
        bool failed = false;
        bool unsupported = false;
        QString error;
    };
    auto round = std::make_shared<Round>();
    round->left = bots.size();
    for (const QString &profile : bots) {
        // {} for the default bot, {"profile": id} for another: no other key.
        const QJsonObject params = profile == QLatin1String("default") ? QJsonObject{} : QJsonObject{{"profile", profile}};
        m_client->call(QStringLiteral("delegation.status"), params,
                       [this, generation, round, profile](const QJsonValue &result, const QJsonObject &error) {
            if (generation != m_generation)
                return;
            if (!error.isEmpty()) {
                round->failed = true;
                round->unsupported = round->unsupported || error.value("code").toInt() == -32601;
                round->error = error.value("message").toString();
            } else {
                QList<SpawnTree::Record> records;
                for (const QJsonValue &value : result.toObject().value("active").toArray())
                    if (const auto record = SpawnTree::fromJson(value.toObject()))
                        records.append(*record);
                round->answers.append({profile, records});
                round->paused.append(result.toObject().value("paused").toBool());
            }
            if (--round->left > 0)
                return;
            m_reading = false;
            m_unsupported = round->unsupported;
            m_error = round->failed && round->answers.isEmpty() ? round->error : QString();
            if (!round->answers.isEmpty() || !round->failed) {
                // The answers in the order the bots were asked.
                show(SpawnTree::build(round->answers, round->paused, m_sessions ? m_sessions() : QHash<QString, SpawnTree::Session>()));
            } else {
                emit changed();
            }
            if (!m_unsupported)
                m_timer.start(round->failed ? qMax(m_interval, 10000) : m_interval);
        });
    }
}

void SpawnTreePage::show(const SpawnTree::Tree &tree) {
    const double now = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    m_rows.clear();
    for (const SpawnTree::Bot &bot : tree.bots) {
        m_rows.append(QVariantMap{{"kind", "bot"}, {"profile", bot.profile}});
        for (const SpawnTree::Chat &chat : bot.chats) {
            m_rows.append(QVariantMap{{"kind", "chat"}, {"profile", chat.profile}, {"session", chat.sessionId}, {"title", chat.title}});
            for (const SpawnTree::Row &row : chat.rows)
                m_rows.append(QVariantMap{{"kind", "agent"}, {"profile", chat.profile}, {"session", chat.sessionId},
                                          {"goal", row.record.goal.isEmpty() ? tr("Subagent") : row.record.goal},
                                          {"detail", SpawnTree::detail(row.record, now)},
                                          {"status", SpawnTree::statusWord(row.record.status)},
                                          {"running", row.record.status == SpawnTree::Status::Running},
                                          {"failed", row.record.status == SpawnTree::Status::Failed},
                                          {"indent", qMin(row.level, 4)}});
        }
    }
    m_header = tr("%n subagents", "", tree.total()) + QStringLiteral(" · ") + tr("%1 active").arg(tree.active());
    m_paused = tree.paused;
    m_loaded = true;
    emit changed();
}
