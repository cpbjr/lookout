// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>

// What Bots on this computer keep (docs/own-bots.md): the Bots, their chats and each chat's rows, in one SQLite
// file (0600, WAL). A newer file than this program knows is refused without a write.
class HostStore {
public:
    struct Bot {
        QString name, displayName, provider, baseUrl, model;
    };
    ~HostStore();
    bool open(const QString &file, QString *error);
    QList<Bot> bots() const;
    std::optional<Bot> bot(const QString &name) const;
    bool saveBot(const Bot &bot);
    bool removeBot(const QString &name);
    // Chats, newest first, as Hermes lists them; and one by its id.
    QJsonArray chats(const QString &profile, bool hidden = false) const;
    QJsonObject chat(const QString &id) const;
    QString createChat(const QString &profile, const QString &title, bool hidden);
    bool renameChat(const QString &id, const QString &title);
    bool archiveChat(const QString &id, bool archived);
    bool removeChat(const QString &id);
    // Rows oldest first; `offset` counts back from the newest when `latest`.
    QJsonArray rows(const QString &chat, int limit, int offset, bool latest) const;
    // `extra` may hold tool_calls (an assistant's), tool_call_id and tool_name (a tool's result).
    qint64 addRow(const QString &chat, const QString &role, const QString &content, const QJsonObject &extra = {});
    int rowCount(const QString &chat) const;
    // What Codex or Claude Code gave the chat to go on with (its thread or session).
    QString appToken(const QString &chat) const;
    void setAppToken(const QString &chat, const QString &token);

    // Always Allow: what a Bot may do without asking, by tool and the exact command, file or page, until taken back.
    struct Allowed {
        QString bot, tool, what;
        double created = 0;
    };
    bool isAllowed(const QString &bot, const QString &tool, const QString &what) const;
    bool allow(const QString &bot, const QString &tool, const QString &what);
    bool disallow(const QString &bot, const QString &tool, const QString &what);
    QList<Allowed> allowed() const;

    static constexpr int Version = 4;

private:
    QString m_name;
    QSqlDatabase db() const;
};
