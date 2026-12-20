// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <optional>

class GatewayClient;

// Spawn Tree (HQ's spec 3x-morepages §16): the subagents running now, from each bot's `delegation.status`, grouped by
// bot and then by the chat that started them, each under the subagent that started it.
namespace SpawnTree {

enum class Status { Running, Queued, Done, Failed };
Status statusOf(const QString &raw);
QString statusWord(Status status);

struct Record {
    QString id;
    QString parentId;
    QString goal;
    QString model;
    double startedAt = -1; // seconds since the epoch, -1 when not known
    Status status = Status::Running;
    int toolCount = -1;
    QString ownerSession;
};
// Nothing for a record with no id.
std::optional<Record> fromJson(const QJsonObject &json);

// The records in tree order, a parent and then its children by start time, each with its level. A record whose parent
// isn't listed is a root; a cycle is entered at its earliest member.
QList<QPair<Record, int>> flatten(const QList<Record> &records);

struct Row {
    Record record;
    int level = 0;
};
struct Chat {
    QString profile;
    QString sessionId;
    QString title;
    QList<Row> rows;
};
struct Bot {
    QString profile;
    QList<Chat> chats;
};
struct Tree {
    QList<Bot> bots;
    bool paused = false;
    int total() const;
    int active() const;
};
// What the app knows of a chat: its bot and its title.
struct Session {
    QString profile;
    QString title;
};
// Each bot's answer grouped by bot, then by owning chat. A subagent listed under several bots is kept once: under
// the bot that owns its chat when that chat is known, else the first that listed it.
Tree build(const QList<QPair<QString, QList<Record>>> &answers, const QList<bool> &paused,
           const QHash<QString, Session> &sessions);

// 45 → "45s", 130 → "2m 10s", 3900 → "1h 5m", 93,600 → "1d 2h"; empty when not known.
QString duration(double seconds);
// "Claude Sonnet 5 · 3 tools · running 2m 10s".
QString detail(const Record &record, double now);

} // namespace SpawnTree

class SpawnTreePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QString header READ header NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool unsupported READ unsupported NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit SpawnTreePage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    // The bots to ask, the default one first, and what the app knows of each chat.
    void setSources(std::function<QStringList()> bots, std::function<QHash<QString, SpawnTree::Session>()> sessions) {
        m_bots = std::move(bots);
        m_sessions = std::move(sessions);
    }
    // Tests shorten the 3 seconds between reads.
    void setInterval(int ms) { m_interval = ms; }

    QVariantList rows() const { return m_rows; }
    QString header() const { return m_header; }
    bool paused() const { return m_paused; }
    bool loaded() const { return m_loaded; }
    bool unsupported() const { return m_unsupported; }
    QString error() const { return m_error; }

    // Reads now, then every 3 seconds until stopped (10 after a failed read).
    void start();
    void stop();
    Q_INVOKABLE void refresh();

signals:
    void changed();

private:
    void show(const SpawnTree::Tree &tree);

    QPointer<GatewayClient> m_client;
    std::function<QStringList()> m_bots;
    std::function<QHash<QString, SpawnTree::Session>()> m_sessions;
    QTimer m_timer;
    int m_interval = 3000;
    int m_generation = 0;
    bool m_reading = false;
    QVariantList m_rows;
    QString m_header;
    bool m_paused = false;
    bool m_loaded = false;
    bool m_unsupported = false;
    QString m_error;
};
