// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostapps.h"

#include "hosttools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(AppRun)
};
const QStringList ClaudeTools{QStringLiteral("Read"), QStringLiteral("Edit"), QStringLiteral("Write"), QStringLiteral("Glob"), QStringLiteral("Grep"),
                              QStringLiteral("Bash"), QStringLiteral("WebFetch"), QStringLiteral("WebSearch"), QStringLiteral("TodoWrite")};
QString resultText(const QJsonValue &content) {
    if (content.isString())
        return content.toString();
    QStringList parts;
    for (const QJsonValue &v : content.toArray())
        parts << v.toObject().value("text").toString();
    return parts.join(u'\n');
}
} // namespace

AppRun::AppRun(Kind kind, const QString &program, QObject *parent) : QObject(parent), m_kind(kind), m_program(program) {
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        m_buffer += m_process.readAllStandardOutput();
        qsizetype at;
        while ((at = m_buffer.indexOf('\n')) >= 0) {
            const QByteArray l = m_buffer.left(at).trimmed();
            m_buffer.remove(0, at + 1);
            if (!l.isEmpty())
                line(l);
        }
    });
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] { m_errors = (m_errors + QString::fromUtf8(m_process.readAllStandardError())).right(2000); });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            end(m_kind == Kind::Claude ? Words::tr("Couldn't start Claude Code. Check that it is installed and signed in.")
                                       : Words::tr("Couldn't start Codex. Check that it is installed and signed in."));
    });
    connect(&m_process, &QProcess::finished, this, [this] {
        if (!m_done)
            end(m_stopped ? QString()
                          : (m_kind == Kind::Claude ? Words::tr("Claude Code stopped before it answered.") : Words::tr("Codex stopped before it answered."))
                                + (m_errors.trimmed().isEmpty() ? QString() : u' ' + m_errors.trimmed().section(u'\n', -1).left(300)));
    });
}

AppRun::~AppRun() {
    m_done = true;
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

std::optional<AppRun::Kind> AppRun::kindOf(const QString &provider) {
    if (provider == u"claude-code")
        return Kind::Claude;
    if (provider == u"codex")
        return Kind::Codex;
    return std::nullopt;
}

QString AppRun::claudeOverrides() {
    const QJsonObject settings{
        {"disableAllHooks", true},
        {"disableSkillShellExecution", true},
        {"disableAutoMode", "disable"},
        {"autoMemoryEnabled", false},
        {"permissions", QJsonObject{{"defaultMode", "default"}, {"disableBypassPermissionsMode", "disable"}, {"disableAutoMode", "disable"},
                                    {"ask", QJsonArray{"Bash", "Read", "Edit", "Write", "NotebookEdit", "Glob", "Grep", "WebFetch", "WebSearch"}}}},
        {"sandbox", QJsonObject{{"autoAllowBashIfSandboxed", false}}},
        {"env", QJsonObject{{"CLAUDE_CODE_DISABLE_BACKGROUND_TASKS", "1"}, {"CLAUDE_CODE_DISABLE_AUTO_MEMORY", "1"},
                            {"CLAUDE_CODE_DISABLE_ATTACHMENTS", "1"}, {"CLAUDE_BASH_MAINTAIN_PROJECT_WORKING_DIR", "1"},
                            {"ENABLE_CLAUDEAI_MCP_SERVERS", "false"}, {"ENABLE_TOOL_SEARCH", "false"}}}};
    return QString::fromUtf8(QJsonDocument(settings).toJson(QJsonDocument::Compact));
}

void AppRun::start(const QString &folder, const QString &model, const QString &token, const QString &text, const QString &instructions, Ask ask) {
    m_folder = folder;
    m_model = model;
    m_token = token;
    m_prompt = text;
    m_instructions = instructions;
    m_ask = std::move(ask);
    QDir().mkpath(folder);
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    m_process.setWorkingDirectory(folder);
    if (m_kind == Kind::Claude) {
        QStringList args{QStringLiteral("-p"), QStringLiteral("--input-format"), QStringLiteral("stream-json"), QStringLiteral("--output-format"),
                         QStringLiteral("stream-json"), QStringLiteral("--verbose"), QStringLiteral("--include-partial-messages"),
                         QStringLiteral("--permission-prompt-tool"), QStringLiteral("stdio"), QStringLiteral("--permission-mode"), QStringLiteral("default"),
                         QStringLiteral("--setting-sources"), QStringLiteral("user"), QStringLiteral("--safe-mode"), QStringLiteral("--settings"),
                         claudeOverrides(), QStringLiteral("--strict-mcp-config"), QStringLiteral("--disable-slash-commands"), QStringLiteral("--no-chrome"),
                         QStringLiteral("--tools"), ClaudeTools.join(u','), QStringLiteral("--append-system-prompt"), instructions};
        const bool resume = !QUuid::fromString(token).isNull();
        if (resume)
            args << QStringLiteral("--resume") << token;
        else {
            m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
            args << QStringLiteral("--session-id") << m_token;
        }
        if (!model.isEmpty() && model != u"default")
            args << QStringLiteral("--model") << model;
        m_process.start(m_program, args);
        send({{"type", "user"}, {"message", QJsonObject{{"role", "user"}, {"content", text}}}, {"parent_tool_use_id", QJsonValue()},
              {"session_id", m_token}});
        return;
    }
    m_process.start(m_program, {QStringLiteral("app-server"), QStringLiteral("-c"), QStringLiteral("notify=[]"), QStringLiteral("-c"),
                                QStringLiteral("approvals_reviewer=\"user\"")});
    codexRequest(QStringLiteral("initialize"),
                 {{"clientInfo", QJsonObject{{"name", "lookout"}, {"title", "Lookout"}, {"version", "1"}}},
                  {"capabilities", QJsonObject{{"experimentalApi", false}}}},
                 [this](const QJsonObject &) {
        send({{"method", "initialized"}});
        // Its own MCP servers stay off, as HQ 2 keeps them: only what is asked here runs.
        codexRequest(QStringLiteral("config/read"), {}, [this](const QJsonObject &read) {
            QJsonObject servers;
            for (const QString &name : read.value("config").toObject().value("mcp_servers").toObject().keys())
                servers.insert(name, QJsonObject{{"enabled", false}});
            QJsonObject projects;
            for (const QString &f : QStringList{m_folder, QFileInfo(m_folder).canonicalFilePath()})
                if (!f.isEmpty())
                    projects.insert(f, QJsonObject{{"trust_level", "untrusted"}});
            const QJsonObject config{
                {"skills", QJsonObject{{"include_instructions", false}, {"bundled", QJsonObject{{"enabled", false}}}}},
                {"mcp_servers", servers},
                {"agents", QJsonObject{{"enabled", false}}},
                // An unknown name is ignored, so older and newer versions both take these.
                {"features", QJsonObject{{"hooks", false}, {"apps", false}, {"plugins", false}, {"goals", false}, {"memories", false},
                                         {"tool_suggest", false}, {"browser_use", false}, {"computer_use", false}, {"in_app_browser", false},
                                         {"unbounded_connection_retries", false}}},
                // Lookout has already put the Bot's instructions together.
                {"project_doc_max_bytes", 0},
                // Codex doesn't ask before it opens a page, so it keeps to what is saved already.
                {"web_search", "cached"},
                // A folder can bring a `.codex` folder with programs to start; nobody said to trust it.
                {"projects", projects},
                {"sandbox_workspace_write", QJsonObject{{"network_access", false}, {"writable_roots", QJsonArray()}}}};
            startThread(config);
        });
    });
}

void AppRun::startThread(const QJsonObject &config) {
    {
        // Codex keeps its saved chats beside the ChatGPT app's; a Bot's chat belongs in Lookout only.
        codexRequest(QStringLiteral("thread/start"),
                     {{"cwd", m_folder}, {"approvalPolicy", "untrusted"}, {"sandbox", "workspace-write"}, {"ephemeral", true},
                      {"developerInstructions", m_instructions}, {"config", config}},
                     [this](const QJsonObject &result) {
            m_token = result.value("thread").toObject().value("id").toString();
            QJsonObject turn{{"threadId", m_token}, {"input", QJsonArray{QJsonObject{{"type", "text"}, {"text", m_prompt}, {"text_elements", QJsonArray()}}}},
                             {"cwd", m_folder}, {"approvalPolicy", "untrusted"}, {"summary", "auto"},
                             {"sandboxPolicy", QJsonObject{{"type", "workspaceWrite"}, {"writableRoots", QJsonArray{m_folder}}, {"networkAccess", false},
                                                           {"excludeTmpdirEnvVar", false}, {"excludeSlashTmp", true}}}};
            if (!m_model.isEmpty() && m_model != u"default")
                turn.insert("model", m_model);
            codexRequest(QStringLiteral("turn/start"), turn, [this](const QJsonObject &started) {
                m_turn = started.value("turn").toObject().value("id").toString();
            });
        });
    }
}

void AppRun::stop() {
    m_stopped = true;
    if (m_kind == Kind::Codex && !m_token.isEmpty())
        codexRequest(QStringLiteral("turn/interrupt"), {{"threadId", m_token}, {"turnId", m_turn}}, [](const QJsonObject &) {});
    if (m_process.state() != QProcess::NotRunning) {
        m_process.closeWriteChannel();
        m_process.terminate();
    }
}

void AppRun::send(const QJsonObject &message) {
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void AppRun::codexRequest(const QString &method, const QJsonObject &params, std::function<void(const QJsonObject &)> then) {
    const int id = ++m_next;
    m_waiting.insert(id, std::move(then));
    send({{"id", id}, {"method", method}, {"params", params}});
}

void AppRun::end(const QString &failure) {
    if (m_done)
        return;
    m_done = true;
    if (m_process.state() != QProcess::NotRunning) {
        m_process.closeWriteChannel();
        m_process.terminate();
    }
    if (!failure.isEmpty())
        emit failed(failure);
    else if (!m_stopped)
        // Codex's thread is ephemeral and ends with its process, so the next turn hands it the chat again.
        emit finished(m_text, m_kind == Kind::Claude ? m_token : QString());
}

void AppRun::line(const QByteArray &l) {
    const QJsonObject message = QJsonDocument::fromJson(l).object();
    if (message.isEmpty() || m_done)
        return;
    if (m_kind == Kind::Claude)
        claudeLine(message);
    else
        codexLine(message);
}

// Reading inside the Bot's folder needs no question, as for Lookout's own Bots.
bool AppRun::readOnly(const QString &tool, const QJsonObject &input) const {
    if (tool == u"TodoWrite")
        return true;
    if (tool != u"Read" && tool != u"Glob" && tool != u"Grep")
        return false;
    const QString path = input.value("file_path").toString().isEmpty() ? input.value("path").toString() : input.value("file_path").toString();
    return !HostTools::inside(m_folder, path.isEmpty() ? QStringLiteral(".") : path).isEmpty();
}

void AppRun::claudeLine(const QJsonObject &m) {
    const QString type = m.value("type").toString();
    if (type == u"stream_event") {
        const QJsonObject event = m.value("event").toObject();
        const QJsonObject d = event.value("delta").toObject();
        if (event.value("type") == QJsonValue(QStringLiteral("content_block_delta")) && d.value("type").toString() == u"text_delta") {
            const QString piece = d.value("text").toString();
            m_text += piece;
            emit delta(piece);
        }
        return;
    }
    if (type == u"assistant") {
        for (const QJsonValue &v : m.value("message").toObject().value("content").toArray()) {
            const QJsonObject block = v.toObject();
            if (block.value("type").toString() == u"tool_use") {
                const QJsonObject input = block.value("input").toObject();
                const QString name = block.value("name").toString();
                const QString context = input.value("command").toString().isEmpty()
                                            ? (input.value("file_path").toString().isEmpty() ? input.value("url").toString() : input.value("file_path").toString())
                                            : input.value("command").toString();
                emit toolStarted(block.value("id").toString(), name, context.left(300), input);
            }
        }
        return;
    }
    if (type == u"user") {
        for (const QJsonValue &v : m.value("message").toObject().value("content").toArray()) {
            const QJsonObject block = v.toObject();
            if (block.value("type").toString() == u"tool_result")
                emit toolFinished(block.value("tool_use_id").toString(), QString(),
                                  {{block.value("is_error").toBool() ? "error" : "output", resultText(block.value("content")).left(20000)}});
        }
        return;
    }
    if (type == u"control_request") {
        const QString id = m.value("request_id").toString();
        const QJsonObject request = m.value("request").toObject();
        const auto reply = [this, id](const QJsonObject &response) {
            send({{"type", "control_response"}, {"response", QJsonObject{{"subtype", "success"}, {"request_id", id}, {"response", response}}}});
        };
        if (request.value("subtype").toString() != u"can_use_tool") {
            send({{"type", "control_response"}, {"response", QJsonObject{{"subtype", "error"}, {"request_id", id}, {"error", "Lookout doesn't answer this."}}}});
            return;
        }
        const QString tool = request.value("tool_name").toString();
        const QJsonObject input = request.value("input").toObject();
        if (readOnly(tool, input))
            return reply({{"behavior", "allow"}, {"updatedInput", input}});
        const QString what = input.value("command").toString().isEmpty()
                                 ? (input.value("file_path").toString().isEmpty() ? input.value("url").toString() : input.value("file_path").toString())
                                 : input.value("command").toString();
        const QJsonObject words{{"command", what.isEmpty() ? tool : what.left(2000)},
                                {"description", Words::tr("Claude Code wants to use %1").arg(tool)}};
        m_ask(tool, words, [reply, input](const QString &choice) {
            if (choice == u"once" || choice == u"session")
                reply({{"behavior", "allow"}, {"updatedInput", input}});
            else
                reply({{"behavior", "deny"}, {"message", choice == u"timeout" ? QStringLiteral("Nobody answered within 30 minutes, so this was not done.")
                                                                              : QStringLiteral("The person said no. Don't try another way.")}});
        });
        return;
    }
    if (type == u"result") {
        // The whole run's tokens. A plan isn't charged by the message, so its price is left to the one you set.
        const QJsonObject used = m.value("usage").toObject();
        if (!used.isEmpty()) {
            const qint64 read = used.value("cache_read_input_tokens").toInteger();
            m_usage.input = used.value("input_tokens").toInteger() + read + used.value("cache_creation_input_tokens").toInteger();
            m_usage.cached = read;
            m_usage.output = used.value("output_tokens").toInteger();
        }
        if (m.value("is_error").toBool() || m.value("subtype").toString() != u"success")
            return end(m.value("result").toString().isEmpty() ? Words::tr("Claude Code couldn't answer.") : m.value("result").toString().left(500));
        if (m_text.isEmpty())
            m_text = m.value("result").toString();
        if (!m.value("session_id").toString().isEmpty())
            m_token = m.value("session_id").toString();
        end(QString());
    }
}

void AppRun::codexLine(const QJsonObject &m) {
    const QString method = m.value("method").toString();
    // An answer to one of ours.
    if (method.isEmpty() && m.contains("id")) {
        const int id = m.value("id").toInt();
        auto then = m_waiting.take(id);
        if (m.contains("error"))
            return end(Words::tr("Codex refused: %1").arg(m.value("error").toObject().value("message").toString().left(300)));
        if (then)
            then(m.value("result").toObject());
        return;
    }
    const QJsonObject params = m.value("params").toObject();
    // A question from Codex.
    if (m.contains("id")) {
        const QJsonValue id = m.value("id");
        const auto answer = [this, id](const QJsonObject &result) { send({{"id", id}, {"result", result}}); };
        if (method == u"item/commandExecution/requestApproval" || method == u"item/fileChange/requestApproval") {
            const bool command = method.startsWith(u"item/commandExecution");
            const QString what = command ? params.value("command").toString() : Words::tr("Change files in its folder");
            m_ask(command ? QStringLiteral("terminal") : QStringLiteral("patch"),
                  {{"command", what.left(2000)}, {"description", params.value("reason").toString().isEmpty()
                                                                     ? (command ? Words::tr("Codex wants to run this") : Words::tr("Codex wants to change files"))
                                                                     : params.value("reason").toString().left(300)}},
                  [answer](const QString &choice) { answer({{"decision", choice == u"once" || choice == u"session" ? "accept" : "decline"}}); });
            return;
        }
        // Everything else is refused, as HQ 2 refuses it.
        if (method == u"execCommandApproval" || method == u"applyPatchApproval")
            return answer({{"decision", "denied"}});
        if (method == u"item/permissions/requestApproval")
            return answer({{"permissions", QJsonObject()}, {"scope", "turn"}});
        if (method == u"item/tool/requestUserInput")
            return answer({{"answers", QJsonObject()}});
        if (method == u"mcpServer/elicitation/request")
            return answer({{"action", "decline"}, {"content", QJsonValue()}, {"_meta", QJsonValue()}});
        send({{"id", id}, {"error", QJsonObject{{"code", -32601}, {"message", "not supported"}}}});
        return;
    }
    if (method == u"item/agentMessage/delta") {
        const QString piece = params.value("delta").toString();
        m_text += piece;
        emit delta(piece);
    } else if (method == u"item/started" || method == u"item/completed") {
        const QJsonObject item = params.value("item").toObject();
        const QString type = item.value("type").toString();
        const QString name = type == u"commandExecution" ? QStringLiteral("terminal") : type == u"fileChange" ? QStringLiteral("patch") : QString();
        if (name.isEmpty())
            return;
        if (method == u"item/started")
            emit toolStarted(item.value("id").toString(), name, item.value("command").toString().left(300), item);
        else
            emit toolFinished(item.value("id").toString(), name,
                              {{"output", item.value("aggregatedOutput").toString().left(20000)}, {"exit_code", item.value("exitCode")},
                               {"status", item.value("status")}});
    } else if (method == u"thread/tokenUsage/updated") {
        // The thread's totals: what came before this reply was counted then.
        const QJsonObject usage = params.value("tokenUsage").toObject(), total = usage.value("total").toObject(), last = usage.value("last").toObject();
        if (m_before.isEmpty())
            for (const QString &key : total.keys())
                m_before.insert(key, total.value(key).toInteger() - last.value(key).toInteger());
        const auto since = [&](const char *key) { return total.value(QLatin1String(key)).toInteger() - m_before.value(QLatin1String(key)).toInteger(); };
        m_usage.input = since("inputTokens");
        m_usage.cached = since("cachedInputTokens");
        m_usage.output = since("outputTokens");
    } else if (method == u"turn/completed") {
        const QJsonObject turn = params.value("turn").toObject();
        if (turn.value("status").toString() == u"failed")
            return end(turn.value("error").toObject().value("message").toString().isEmpty() ? Words::tr("Codex couldn't answer.")
                                                                                             : turn.value("error").toObject().value("message").toString().left(500));
        end(QString());
    } else if (method == u"error" && !params.value("willRetry").toBool()) {
        m_errors = params.value("error").toObject().value("message").toString();
    }
}
