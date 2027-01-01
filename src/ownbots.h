// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantMap>
#include <functional>

struct GatewayConfig;

// Run Bots on this computer (docs/own-bots.md), from Lookout's side: starts lookout-host when it isn't running,
// reads its password, and sets the Bot's model and key through it. The host answers on 127.0.0.1 only.
class SecretStore;

class OwnBots : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantMap bot READ bot NOTIFY changed)
    // Always Allow's rules: [{bot, tool, what, words}], newest first.
    Q_PROPERTY(QVariantList allowed READ allowed NOTIFY changed)
    // Which Bot the sheet shows ("default" unless another is picked), and its notes as the host keeps them.
    Q_PROPERTY(QString botName READ botName WRITE setBotName NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    // What this Bot spent (the host's /api/host/spending): {scope: {today, month, daily, monthly, review}, shared,
    // models: [{model, input, output, reported, estimated, unknown, requests, price}], revision}, plus lines to show.
    Q_PROPERTY(QVariantMap spending READ spending NOTIFY changed)

public:
    static constexpr quint16 Port = 18942;
    static inline const QString Name = QStringLiteral("This computer");
    static inline const QString Username = QStringLiteral("lookout");
    explicit OwnBots(QObject *parent = nullptr);
    // Where it keeps its chats and password; and the program, beside Lookout or on PATH.
    void setDataDir(const QString &dir) { m_dir = dir; }
    void setProgram(const QString &program) { m_program = program; }
    // Where lookout-host keeps its password: the desktop's keyring unless set (tests).
    void setSecrets(SecretStore *secrets) { m_secrets = secrets; }
    static inline const QString PasswordEntry = QStringLiteral("lookout-host");
    QString dataDir() const { return m_dir; }
    QString program() const;
    bool available() const { return !program().isEmpty(); }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QVariantMap bot() const { return m_bot; }
    QVariantList allowed() const { return m_allowed; }
    Q_INVOKABLE void loadAllowed();
    QString botName() const { return m_botName; }
    void setBotName(const QString &name);
    QString notes() const { return m_notes; }
    Q_INVOKABLE void loadNotes();
    QVariantMap spending() const { return m_spending; }
    Q_INVOKABLE void loadSpending();
    // Dollar amounts as typed ("5", "$12.50"); empty for none. shared: the limits for all Bots on this computer.
    Q_INVOKABLE void saveLimits(bool shared, const QString &daily, const QString &monthly);
    // USD per million tokens; empty cached: as input. All empty takes the price away.
    Q_INVOKABLE void savePrice(const QString &model, const QString &input, const QString &output, const QString &cached);
    // An encrypted backup of every Bot on this computer, a restore of one into a Lookout that keeps nothing yet, and
    // forgetting everything (the folders put in the trash only with `folders`). Each ends with saved(ok, words).
    Q_INVOKABLE void backUp(const QUrl &file, const QString &password);
    Q_INVOKABLE void restore(const QUrl &file, const QString &password);
    Q_INVOKABLE void erase(bool folders);
    // Lets requests go on after one whose charge nobody knows.
    Q_INVOKABLE void reviewSpending(bool shared);
    // "$12.50" as 12.5; -1 empty; -2 not an amount.
    static double amount(const QString &text);
    // Over the notes as they were shown: a note the Bot saved since isn't lost (saved(false) says so).
    Q_INVOKABLE void saveNotes(const QString &notes);
    // Takes one back: the next time, the Bot asks again.
    Q_INVOKABLE void removeAllowed(const QString &bot, const QString &tool, const QString &what);
    QUrl url() const;
    static bool isOwn(const GatewayConfig &config);

    // Starts the host unless it answers already, then calls back with its password, or empty with error() set.
    void ensureRunning(std::function<void(const QString &password)> done);
    // The Bot's model as the host has it: {name, provider, base_url, model, has_key}.
    Q_INVOKABLE void loadBot();
    // provider "openai" (any OpenAI-compatible address, Ollama's included) or "anthropic"; an empty key keeps the
    // one saved, unless clearKey.
    // Ends the program (teardown, tests).
    void quit();
    Q_INVOKABLE void saveBot(const QString &provider, const QString &address, const QString &model, const QString &key, bool clearKey);
    // What it may do: "ask", "folder" or "full", and Auto-approve all requests, which needs "full". confirmFull and
    // confirmAuto are the person's yes in Lookout's dialog for raising to Full access and for turning Auto-approve on.
    Q_INVOKABLE void saveAccess(const QString &access, bool autoApprove, bool confirmFull, bool confirmAuto);

signals:
    void changed();
    void saved(bool ok, const QString &words);

private:
    QString password() const;
    SecretStore *m_secrets = nullptr;
    void wait(int left, std::function<void(const QString &)> done);
    QNetworkAccessManager m_network;
    QString m_dir, m_program, m_error;
    QVariantMap m_bot;
    QVariantList m_allowed;
    QString m_botName = QStringLiteral("default");
    QString m_notes;
    QVariantMap m_spending;
    void putSpending(const QJsonObject &change, const QString &done);
    void hostPost(const QString &path, const QJsonObject &body, std::function<QString(const QJsonObject &answer)> done);
    bool m_busy = false;
};
