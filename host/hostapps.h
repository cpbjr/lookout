// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include "hostmodel.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <functional>

// Codex and Claude Code as Bots on this computer (docs/own-bots.md, step 3), as HQ 2 drives them
// (v2/electron/hqHost/drivers/codex.ts, claude.ts): the app you installed and signed in to, run in the Bot's folder.
// Each command it wants to run and each file it wants to change comes to Lookout's approval card first; reading in the
// Bot's folder doesn't. Claude Code talks stream-json on stdin and stdout; Codex its app-server's JSON-RPC.
class AppRun : public QObject {
    Q_OBJECT
public:
    enum class Kind { Claude, Codex };
    // How a question reaches you: the card's words, then "once", "session", "deny" or "timeout" back.
    using Ask = std::function<void(const QString &tool, const QJsonObject &words, std::function<void(const QString &)> answer)>;
    AppRun(Kind kind, const QString &program, QObject *parent = nullptr);
    ~AppRun() override;
    static std::optional<Kind> kindOf(const QString &provider);
    // `token` is what the chat kept from its last reply (Claude Code's session, Codex's thread), empty for a new one.
    void start(const QString &folder, const QString &model, const QString &token, const QString &text, const QString &instructions, Ask ask);
    void stop();
    QString text() const { return m_text; }
    // The tokens the app counted for this reply, and for Claude Code with an API key, what it charged (-1: nothing said).
    ModelRun::Usage usage() const { return m_usage; }
    double cost() const { return m_cost; }
    // Claude Code's settings for this process only: hooks, auto mode and bypassing questions off; every tool asks.
    static QString claudeOverrides();

signals:
    void delta(const QString &text);
    void toolStarted(const QString &id, const QString &name, const QString &context, const QJsonObject &args);
    void toolFinished(const QString &id, const QString &name, const QJsonObject &result);
    void finished(const QString &text, const QString &token);
    void failed(const QString &words);

private:
    void line(const QByteArray &line);
    void claudeLine(const QJsonObject &message);
    void codexLine(const QJsonObject &message);
    void send(const QJsonObject &message);
    void codexRequest(const QString &method, const QJsonObject &params, std::function<void(const QJsonObject &)> then);
    void end(const QString &failure);
    void startThread(const QJsonObject &config);
    bool readOnly(const QString &tool, const QJsonObject &input) const;

    Kind m_kind;
    ModelRun::Usage m_usage;
    double m_cost = -1;
    QJsonObject m_before; // Codex's thread totals before this reply
    QString m_program, m_folder, m_model, m_text, m_token, m_prompt, m_instructions, m_turn, m_errors;
    Ask m_ask;
    QProcess m_process;
    QByteArray m_buffer;
    int m_next = 0;
    QHash<int, std::function<void(const QJsonObject &)>> m_waiting;
    bool m_done = false, m_stopped = false;
};
