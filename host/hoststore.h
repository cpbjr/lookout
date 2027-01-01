// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QSqlDatabase>
#include <optional>
#include <QString>

// What Bots on this computer keep (docs/own-bots.md): the Bots, their chats and each chat's rows, in one SQLite
// file (0600, WAL). A newer file than this program knows is refused without a write.
class HostStore {
public:
    struct Bot {
        QString name, displayName, provider, baseUrl, model;
        QJsonObject meta;            // Lookout's ui_meta['hermes-bots']: its title, face, pin, section
        QString soul, description;   // SOUL.md, its instructions; and the words under its name
        QString notes;               // what it keeps for later chats, a Markdown list
        // What it may do without asking, as HQ 2 has it: "ask" (the default), "folder" or "full"; and Auto-approve
        // all requests, only with Full access, which no copy or backup carries.
        QString access = QStringLiteral("ask");
        bool autoApprove = false;
    };
    ~HostStore();
    bool open(const QString &file, QString *error);
    QList<Bot> bots() const;
    std::optional<Bot> bot(const QString &name) const;
    bool saveBot(const Bot &bot);
    // Not the last one. Its chats, jobs and Always Allow rules go too.
    bool removeBot(const QString &name);
    bool setBotNotes(const QString &name, const QString &notes);
    bool setBotAccess(const QString &name, const QString &access, bool autoApprove);
    // After a restore: a grant to approve everything is made on this computer, by a person, never brought in.
    void clearAutoApprovals();
    bool setBotDetails(const QString &name, const QJsonObject &meta, const QString &soul, const QString &description);
    // Its chats, jobs and rules keep with it.
    bool renameBot(const QString &from, const QString &to);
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
    // Scheduled jobs (docs/own-bots.md, step 4): each a Bot, a prompt and a cron line; each run a hidden chat.
    struct Job {
        QString id, bot, name, prompt, schedule, model, provider, lastStatus, lastError;
        bool enabled = true;
        double created = 0, next = 0, last = 0; // seconds since 1970, 0 for none
    };
    QList<Job> jobs(const QString &bot = {}) const;
    std::optional<Job> job(const QString &id) const;
    bool saveJob(const Job &job);
    bool removeJob(const QString &id);
    void setChatJob(const QString &chat, const QString &job);
    QJsonArray jobRuns(const QString &job, int limit) const;

    // Spending (docs/own-bots.md, step 4c): one row per model request, with its tokens and its charge in US dollars as
    // the provider reported it, estimated from a price you set, or unknown. Prices are per million tokens, by
    // "provider/model". Limits are per Bot, or for all of them under "". Days and months are this computer's.
    struct Price {
        double input = 0, output = 0, cached = -1; // cached -1: as input
    };
    struct Budget {
        double today = 0, month = 0, daily = -1, monthly = -1;
        qint64 review = 0; // a guarded request whose charge nobody knows: limits wait until you've looked
    };
    qint64 openSpend(const QString &bot, const QString &chat, const QString &model, qint64 atMs, bool guarded);
    // What the request used; cost -1 when the provider said no price. partial: cut off, so perhaps more.
    void settleSpend(qint64 id, qint64 input, qint64 cached, qint64 output, double cost, bool partial);
    void dropSpend(qint64 id);       // the provider refused it: nothing was charged
    void unknownSpend(qint64 id);    // stopped before the provider said
    std::optional<Price> price(const QString &model) const;
    std::pair<double, double> limits(const QString &bot) const; // daily, monthly; -1 none
    Budget budget(const QString &bot, qint64 nowMs, const QSet<qint64> &pending = {}) const;
    int spendRevision() const;
    QJsonObject spendReport(const QString &bot, qint64 sinceMs, const QSet<qint64> &pending) const;
    bool setPrice(const QString &model, const std::optional<Price> &price);
    bool setLimits(const QString &bot, double daily, double monthly);
    bool reviewSpend(const QString &bot, qint64 through);
    // The answer to /api/analytics/usage: tokens and charges by day and by model.
    QJsonObject analytics(int days, qint64 nowMs) const;
    static QString modelId(const QString &provider, const QString &model);

    // The shared list of tasks and goals (docs/own-bots.md, step 4c), each kept whole as the Tasks page reads it, and
    // small documents such as the list's revision and sections.
    QList<QJsonObject> taskDocs(const QString &kind) const; // "task" or "goal", oldest first
    bool putTaskDoc(const QString &kind, const QJsonObject &doc);
    bool removeTaskDoc(const QString &id);
    QJsonObject document(const QString &name) const;
    bool setDocument(const QString &name, const QJsonObject &value);

    // Backups (hostbackup.cpp): a copy of everything at one moment; whether nothing is kept yet but the first Bot;
    // everything replaced by a copy's rows (migrated first, so an older copy comes in too); and everything forgotten.
    bool snapshot(const QString &file, QString *error) const;
    bool fresh() const;
    bool replaceWith(const QString &file, QString *error);
    bool eraseAll();
    int storedVersion() const;

    static constexpr int Version = 10;

private:
    QString m_name;
    QSqlDatabase db() const;
};
