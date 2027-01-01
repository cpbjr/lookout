// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include "hostapps.h"
#include "hostmodel.h"
#include "hoststore.h"
#include "hosttools.h"
#include "secretstore.h"

#include <memory>

#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTimer>
#include <QUrlQuery>

class QTcpSocket;

// Bots on this computer (docs/own-bots.md): the part of Hermes' gateway that Lookout uses, answered here on
// 127.0.0.1 only, so every Lookout page works with them. Sign-in is the one account "lookout" with the password
// in the data folder's token file (0600); nothing else is ever accepted.
class HostServer : public QObject {
    Q_OBJECT
public:
    // `dataDir` holds host.db and the port; created 0700 if missing. Its password and the Bots' keys are in the keyring.
    explicit HostServer(const QString &dataDir, QObject *parent = nullptr);
    ~HostServer() override;
    bool start(quint16 port, QString *error);
    quint16 port() const { return m_server.serverPort(); }
    QString password() const { return m_password; }
    static constexpr const char *Username = "lookout";
    // The port Lookout starts it on, so its saved address stays the same.
    static constexpr quint16 Port = 18942;
    HostStore &store() { return m_store; }
    // The key a Bot's model takes, from the keyring, by Bot.
    QString keyFor(const QString &bot) const;
    // The keyring entries: its own password, and each Bot's key.
    static inline const QString PasswordEntry = QStringLiteral("lookout-host");
    static QString keyEntry(const QString &bot) { return QStringLiteral("lookout-host key ") + bot; }
    // The desktop's keyring unless set (tests), before start().
    void setSecrets(SecretStore *secrets) { m_secrets = secrets; }
    // Where each Bot works: <home>/<bot>. ~/Lookout/Bots unless set.
    void setBotsHome(const QString &home) { m_botsHome = home; }
    // Where Claude Code and Codex are: on PATH unless set (tests).
    void setAppProgram(const QString &provider, const QString &program) { m_apps.insert(provider, program); }
    QString appProgram(const QString &provider) const;
    static constexpr int MaxSteps = 25;
    static constexpr int AskMinutes = 30;

signals:
    void quitAsked();

private:
    struct Client {
        QTcpSocket *socket = nullptr;
        QByteArray buffer;
        bool websocket = false;
    };
    struct Run {
        QPointer<ModelRun> model;
        QString bot;
        QStringList waiting; // messages sent while it answered, taken one by one afterwards
        QString text;        // what the reply has said so far, across its steps
        int steps = 0;
        bool stopped = false;
        QPointer<AppRun> app; // Codex or Claude Code, for such a Bot
        qint64 spend = 0;     // the request being counted (hostspending.cpp)
        // Auto-approve all requests, as it stood when this reply began: turning it on later never reaches it.
        bool autoApprove = false;
    };
    Run newRun(const QString &bot) const;
    // What a Bot may do without asking (docs/own-bots.md, What a Bot can do), and whether this reply approves itself.
    QString accessOf(const QString &bot) const;
    bool autoApproves(const QString &chat) const;
    bool withoutAsking(const QString &bot, const QString &tool, const QJsonObject &args) const;
    QString accessWords(const HostStore::Bot &bot) const;
    // An approval card Lookout shows: one tool call waiting for your yes.
    struct Ask {
        QString srq, chat;
        QJsonObject params;
        std::function<void(const QString &choice)> done;
    };
    void step(const QString &chat, const QJsonArray &calls, int at);
    void askFirst(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QString &)> done);
    void askFirstWith(const QString &chat, const QString &name, const QJsonObject &words, std::function<void(const QString &)> done);
    void settle(const QString &requestId, const QString &choice, const QString &reason);
    QString folder(const QString &bot) const;
    void readable(QTcpSocket *socket);
    void http(QTcpSocket *socket, const QByteArray &method, const QString &target, const QHash<QByteArray, QByteArray> &headers,
              const QByteArray &body);
    void respond(QTcpSocket *socket, int status, const QJsonObject &body, const QList<QByteArray> &extra = {});
    bool signedIn(const QHash<QByteArray, QByteArray> &headers) const;
    void frames(Client &client);
    void sendText(QTcpSocket *socket, const QByteArray &text);
    void rpc(QTcpSocket *socket, const QJsonObject &message);
    QJsonObject call(const QString &method, const QJsonObject &params, int *code, QString *error);
    void emitEvent(const QString &type, const QString &session, const QJsonObject &payload = {});
    QJsonObject info(const QString &bot) const;
    QJsonObject profiles() const;
    void answer(const QString &chat);
    QString defaultBot() const;

    QString m_dir, m_password;
    std::unique_ptr<SecretStore> m_keyring;
    SecretStore *m_secrets = nullptr;
    // Lookout's earlier versions kept the password and keys in files; they move to the keyring, and the files go.
    bool moveOldSecrets(QString *error);
    QTcpServer m_server;
    HostStore m_store;
    QNetworkAccessManager m_network;
    QHash<QTcpSocket *, Client> m_clients;
    QSet<QString> m_sessions, m_tickets;
    QHash<QString, Run> m_runs;            // by chat
    QHash<QString, QJsonObject> m_receipts; // prompt.submit answers, by submission id
    QHash<QString, Ask> m_asks;             // by request id
    QSet<QString> m_allowed;                // "chat\x1Ftool\x1Fwhat", allowed for this chat until the program ends
    QString m_botsHome;
    QHash<QString, QString> m_apps;
    void answerWithApp(const QString &chat, const HostStore::Bot &bot, qint64 spend);

    // Notes and skills (hostnotes.cpp).
    struct Skill {
        QString name, description, folder, text;
    };
    QList<Skill> skills() const;
    std::optional<Skill> skill(const QString &name) const;
    QString notesAndSkills(const HostStore::Bot &bot) const;
    // remember, forget, use_skill and read_skill_file, which the host answers itself; false for any other tool.
    bool ownTool(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QJsonObject &result)> done);
    // Spending (hostspending.cpp): a refusal's words, or a wait while another request under the same limit is counted.
    enum class SpendEnd { Done, Refused, Stopped, Cut };
    std::optional<QString> admitSpend(const QString &bot, const QString &chat, const QString &model, qint64 *id, bool *wait);
    void endSpend(qint64 id, const ModelRun::Usage &usage, double cost, SpendEnd how);
    void spendingHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json);
    QHash<qint64, QString> m_pendingSpend; // requests not yet counted, by Bot
    void backupHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QJsonObject &json);
    // Files and tiles (hostfiles.cpp): the Bots' folders as the file pages read them, and save_tile and read_tile.
    void filesHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query);
    bool tileTool(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QJsonObject &result)> done);
    QString tileWords() const;
    QString botFile(const QUrlQuery &query) const;
    QString botsHome() const;
    // Tasks (hosttasks.cpp): HQ's hermes-hq-push tasks and goals, and the Bots' tasks_ tools.
    void tasksHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json);
    bool taskTool(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QJsonObject &result)> done);
    QString taskWords() const;
    int taskRev() const;
    void bumpTasks();
    std::optional<QJsonObject> findTaskDoc(const QString &kind, const QString &id) const;
    void notesHttp(QTcpSocket *socket, const QByteArray &method, const QUrlQuery &query, const QJsonObject &json);
    void skillsHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query);
    QString m_skillsHome;
    QSet<QString> m_webChats; // chats that opened a web page: a note there asks first

    // More than one Bot (hostprofiles.cpp): profiles.create and .configure, setup.runtime_check, /api/profiles.
    QJsonObject profileCall(const QString &method, const QJsonObject &params, int *code, QString *error);
    void profileHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QJsonObject &json);

    // Scheduled jobs (hostcron.cpp): Hermes' /api/cron routes, the clock that starts them, and each run's end.
    void cron(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json);
    QJsonObject jobJson(const HostStore::Job &job) const;
    void cronTick();
    void runJob(const QString &id);
    void jobEnded(const QString &chat);
    QTimer *m_clock = nullptr;
    QHash<QString, QString> m_jobRuns;   // chat -> job, while it runs
    QHash<QString, QString> m_jobErrors; // chat -> what went wrong, while it runs
public:
    // The name a Bot shows: the title Edit Bot gave it, or its name.
    static QString displayName(const HostStore::Bot &bot);
    // When a cron line or "every 30m" fires next after `after`; invalid for anything else.
    static QDateTime nextRun(const QString &schedule, const QDateTime &after);
    // Where skills live; ~/Lookout/Skills beside the Bots' folders by default (tests move it).
    QString skillsHome() const;
    // Backups (hostbackup.cpp): each returns the words of what went wrong, or nothing and what it did in `info`.
    QString backupTo(const QString &file, const QString &password, QJsonObject *info);
    QString restoreFrom(const QString &file, const QString &password, QJsonObject *info);
    QString eraseEverything(bool folders, QJsonObject *info);
    void setSkillsHome(const QString &folder) { m_skillsHome = folder; }
    // How often the clock looks (tests make it quicker).
    void setClockInterval(int ms);
};
