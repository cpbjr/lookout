// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include "hosttools.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QTimer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostServer)
};
QString token(int bytes) {
    QByteArray raw(bytes, Qt::Uninitialized);
    for (char &c : raw)
        c = char(QRandomGenerator::system()->bounded(256));
    return QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}
const char *reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 101: return "Switching Protocols";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 422: return "Unprocessable Entity";
    default: return "Error";
    }
}
constexpr qsizetype MaxRequest = 8 * 1024 * 1024;
} // namespace

HostServer::HostServer(const QString &dataDir, QObject *parent) : QObject(parent), m_dir(dataDir) {
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_server.nextPendingConnection()) {
            m_clients.insert(socket, Client{socket, {}, false});
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { readable(socket); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                m_clients.remove(socket);
                socket->deleteLater();
            });
        }
    });
}

HostServer::~HostServer() {
    // A command still running ends here, before the store it would report to: a QObject child outlives the members.
    for (QProcess *process : findChildren<QProcess *>(Qt::FindDirectChildrenOnly)) {
        process->disconnect();
        process->kill();
        process->waitForFinished(2000);
        delete process;
    }
    // Sockets end before the lists they report to.
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        it.key()->disconnect(this);
        it.key()->abort();
        delete it.key();
    }
    m_clients.clear();
    for (const Run &run : std::as_const(m_runs))
        if (run.model)
            run.model->disconnect(this);
}

bool HostServer::start(quint16 port, QString *error) {
    QDir().mkpath(m_dir);
    QFile::setPermissions(m_dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (!m_secrets) {
        m_keyring = std::make_unique<KeyringSecretStore>();
        m_secrets = m_keyring.get();
    }
    // Its password lives in the keyring, as Lookout's gateway passwords do, never in a file.
    if (!moveOldSecrets(error))
        return false;
    QString why;
    m_password = m_secrets->lookup(PasswordEntry, &why).value_or(QString());
    if (m_password.size() < 20) {
        if (!why.isEmpty()) {
            *error = Words::tr("Couldn't reach your keyring, where Bots on this computer keep their password: %1").arg(why);
            return false;
        }
        m_password = token(32);
        if (!m_secrets->store(PasswordEntry, m_password, &why)) {
            *error = Words::tr("Couldn't save the password for Bots on this computer in your keyring: %1").arg(why);
            return false;
        }
    }
    if (!m_store.open(m_dir + QStringLiteral("/host.db"), error))
        return false;
    if (m_store.bots().isEmpty())
        m_store.saveBot({QStringLiteral("default"), QStringLiteral("Lookout"), QStringLiteral("openai"),
                         QStringLiteral("http://127.0.0.1:11434/v1"), QStringLiteral("llama3.2")});
    // A job missed while this program was off runs once, soon after it starts, as HQ's do; then at its times again.
    m_clock = new QTimer(this);
    connect(m_clock, &QTimer::timeout, this, &HostServer::cronTick);
    m_clock->start(20000);
    QTimer::singleShot(2000, this, &HostServer::cronTick);
    // This computer only.
    if (!m_server.listen(QHostAddress::LocalHost, port)) {
        *error = m_server.errorString();
        return false;
    }
    QSaveFile portFile(m_dir + QStringLiteral("/port"));
    if (portFile.open(QIODevice::WriteOnly)) {
        portFile.write(QByteArray::number(m_server.serverPort()));
        portFile.commit();
    }
    return true;
}

QString HostServer::keyFor(const QString &bot) const {
    return m_secrets ? m_secrets->lookup(keyEntry(bot)).value_or(QString()) : QString();
}

namespace {
// A file that held a secret: its bytes overwritten, then gone.
void shred(const QString &path) {
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) {
        file.write(QByteArray(int(file.size()), '\0'));
        file.flush();
        file.close();
    }
    QFile::remove(path);
}
} // namespace

bool HostServer::moveOldSecrets(QString *error) {
    const QString tokenPath = m_dir + QStringLiteral("/token"), keysPath = m_dir + QStringLiteral("/keys.json");
    QString why;
    if (QFile::exists(tokenPath)) {
        QFile file(tokenPath);
        const QString old = file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll()).trimmed() : QString();
        file.close();
        if (old.size() >= 20 && !m_secrets->lookup(PasswordEntry).has_value() && !m_secrets->store(PasswordEntry, old, &why)) {
            *error = Words::tr("Couldn't move the password for Bots on this computer to your keyring: %1").arg(why);
            return false;
        }
        shred(tokenPath);
    }
    if (QFile::exists(keysPath)) {
        QFile file(keysPath);
        const QJsonObject keys = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        file.close();
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            const QString key = it.value().toString();
            if (!key.isEmpty() && !m_secrets->store(keyEntry(it.key()), key, &why)) {
                *error = Words::tr("Couldn't move the Bots' keys to your keyring: %1").arg(why);
                return false;
            }
        }
        shred(keysPath);
    }
    return true;
}

QString HostServer::defaultBot() const {
    const QList<HostStore::Bot> bots = m_store.bots();
    return bots.isEmpty() ? QStringLiteral("default") : bots.first().name;
}

// ---- HTTP

void HostServer::readable(QTcpSocket *socket) {
    auto it = m_clients.find(socket);
    if (it == m_clients.end())
        return;
    Client &client = it.value();
    client.buffer += socket->readAll();
    if (client.websocket)
        return frames(client);
    while (true) {
        const qsizetype end = client.buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (client.buffer.size() > 65536)
                socket->abort();
            return;
        }
        const QList<QByteArray> lines = client.buffer.left(end).split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        QHash<QByteArray, QByteArray> headers;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const qsizetype colon = lines.at(i).indexOf(':');
            if (colon > 0)
                headers.insert(lines.at(i).left(colon).trimmed().toLower(), lines.at(i).mid(colon + 1).trimmed());
        }
        const qsizetype length = headers.value("content-length").toLongLong();
        if (first.size() < 2 || length < 0 || length > MaxRequest) {
            respond(socket, 400, {{"detail", "bad request"}});
            socket->disconnectFromHost();
            return;
        }
        if (client.buffer.size() < end + 4 + length)
            return;
        const QByteArray body = client.buffer.mid(end + 4, length);
        client.buffer.remove(0, end + 4 + length);
        http(socket, first.at(0), QString::fromUtf8(first.at(1)), headers, body);
        if (client.websocket) {
            if (!client.buffer.isEmpty())
                frames(client);
            return;
        }
    }
}

void HostServer::respond(QTcpSocket *socket, int status, const QJsonObject &body, const QList<QByteArray> &extra) {
    const QByteArray data = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason(status) + "\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(data.size()) + "\r\n";
    for (const QByteArray &h : extra)
        head += h + "\r\n";
    socket->write(head + "\r\n" + data);
}

bool HostServer::signedIn(const QHash<QByteArray, QByteArray> &headers) const {
    // Lookout's own setup on this computer reads the token file and asks with it.
    if (!m_password.isEmpty() && headers.value("authorization") == "Bearer " + m_password.toLatin1())
        return true;
    for (const QByteArray &part : headers.value("cookie").split(';')) {
        const QByteArray p = part.trimmed();
        if (p.startsWith("hermes_session_at=") && m_sessions.contains(QString::fromLatin1(p.mid(18))))
            return true;
    }
    return false;
}

void HostServer::http(QTcpSocket *socket, const QByteArray &method, const QString &target, const QHash<QByteArray, QByteArray> &headers,
                      const QByteArray &body) {
    const QUrl url(QStringLiteral("http://localhost") + target);
    const QString path = url.path();
    const QUrlQuery query(url);
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    if (method == "GET" && path == u"/api/auth/providers")
        return respond(socket, 200, {{"providers", QJsonArray{QJsonObject{{"name", "lookout"}, {"supports_password", true}}}}});
    if (method == "POST" && path == u"/auth/password-login") {
        if (json.value("username").toString() != QLatin1String(Username) || json.value("password").toString() != m_password
            || m_password.isEmpty())
            return respond(socket, 401, {{"detail", "invalid credentials"}});
        const QString session = token(24);
        m_sessions.insert(session);
        return respond(socket, 200, {{"ok", true}},
                       {"Set-Cookie: hermes_session_at=" + session.toLatin1() + "; Path=/; HttpOnly; SameSite=Strict"});
    }
    if (path == u"/auth/logout")
        return respond(socket, 200, {{"ok", true}});
    if (!signedIn(headers) && !(path == u"/api/ws" && m_tickets.contains(query.queryItemValue(QStringLiteral("ticket")))))
        return respond(socket, 401, {{"detail", "unauthorized"}});
    if (method == "GET" && path == u"/api/auth/me")
        return respond(socket, 200, {{"username", Username}});
    if (method == "POST" && path == u"/api/auth/ws-ticket") {
        const QString ticket = token(16);
        m_tickets.insert(ticket);
        return respond(socket, 200, {{"ticket", ticket}});
    }
    if (method == "GET" && path == u"/api/ws" && headers.value("upgrade").toLower() == "websocket") {
        m_tickets.remove(query.queryItemValue(QStringLiteral("ticket"))); // once
        const QByteArray accept = QCryptographicHash::hash(headers.value("sec-websocket-key") + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
                                                           QCryptographicHash::Sha1).toBase64();
        socket->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n");
        m_clients[socket].websocket = true;
        sendText(socket, QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"method", "event"},
                                                   {"params", QJsonObject{{"type", "gateway.ready"}, {"payload", QJsonObject{{"heartbeat", true}}}}}})
                             .toJson(QJsonDocument::Compact));
        return;
    }
    // Lookout's teardown, or its tests, end the program.
    if (method == "POST" && path == u"/api/host/quit") {
        respond(socket, 200, {{"ok", true}});
        socket->flush();
        QMetaObject::invokeMethod(this, [this] { emit quitAsked(); }, Qt::QueuedConnection);
        return;
    }
    // Always Allow, as Lookout's Bots on this computer sheet lists it: each Bot's rules, and taking one back.
    if (path == u"/api/host/allowed") {
        if (method == "GET") {
            QJsonArray rows;
            for (const HostStore::Allowed &a : m_store.allowed())
                rows << QJsonObject{{"bot", a.bot}, {"tool", a.tool}, {"what", a.what}, {"created", a.created}};
            return respond(socket, 200, {{"allowed", rows}});
        }
        if (method == "POST") {
            const bool removed = m_store.disallow(json.value("bot").toString(), json.value("tool").toString(), json.value("what").toString());
            return respond(socket, removed ? 200 : 404, removed ? QJsonObject{{"ok", true}} : QJsonObject{{"detail", "Not found"}});
        }
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    }
    if (path.startsWith(u"/api/cron/"))
        return cron(socket, method, path, query, json);
    if (path == u"/api/host/backup" || path == u"/api/host/restore" || path == u"/api/host/erase")
        return backupHttp(socket, method, path, json);
    if (path.startsWith(u"/api/fs/"))
        return filesHttp(socket, method, path, query);
    if (path.startsWith(u"/api/plugins/hermes-hq-push/"))
        return tasksHttp(socket, method, path, query, json);
    if (path == u"/api/host/spending" || path == u"/api/analytics/usage")
        return spendingHttp(socket, method, path, query, json);
    if (path == u"/api/host/notes")
        return notesHttp(socket, method, query, json);
    if (path == u"/api/skills" || path == u"/api/skills/content")
        return skillsHttp(socket, method, path, query);
    if (path == u"/api/profiles" || (path.startsWith(u"/api/profiles/") && !path.startsWith(u"/api/profiles/sessions")))
        return profileHttp(socket, method, path, json);
    // What a Bot may do without asking. Full access, and Auto-approve all requests on top of it, each take a yes of their
    // own that Lookout asks in its own dialog; a lower level takes the grant away at once, also from a reply under way.
    if (path == u"/api/host/bot/access") {
        if (method != "POST")
            return respond(socket, 405, {{"detail", "Method not allowed"}});
        const QString name = json.value("name").toString().trimmed();
        const auto b = m_store.bot(name.isEmpty() ? defaultBot() : name);
        if (!b)
            return respond(socket, 404, {{"detail", Words::tr("This Bot is gone.")}});
        const QString access = json.value("access").toString();
        const bool autoApprove = json.value("auto_approve").toBool();
        if (access != u"ask" && access != u"folder" && access != u"full")
            return respond(socket, 422, {{"detail", Words::tr("Choose what this Bot may do.")}});
        if (autoApprove && access != u"full")
            return respond(socket, 422, {{"detail", Words::tr("Auto-approval requires Full access.")}});
        if ((access == u"full" && b->access != u"full" && !json.value("confirm_full").toBool())
            || (autoApprove && !b->autoApprove && !json.value("confirm_auto_approve").toBool()))
            return respond(socket, 403, {{"detail", Words::tr("Full access wasn't given, so nothing changed.")}});
        if (!m_store.setBotAccess(b->name, access, autoApprove))
            return respond(socket, 500, {{"detail", Words::tr("Couldn't save the Bot. Check that the disk has room.")}});
        // Turning it on again mid-reply never brings back a grant that reply lost.
        if (!autoApprove)
            for (auto it = m_runs.begin(); it != m_runs.end(); ++it)
                if (it->bot == b->name)
                    it->autoApprove = false;
        // Allow for this chat was said about the old arrangement.
        if (access != b->access || autoApprove != b->autoApprove)
            for (const bool hidden : {false, true})
                for (const QJsonValue &chat : m_store.chats(b->name, hidden)) {
                    const QString prefix = chat.toObject().value("id").toString() + u'\x1F';
                    m_allowed.removeIf([&](const QString &key) { return key.startsWith(prefix); });
                }
        emitEvent(QStringLiteral("profiles.changed"), QString());
        return respond(socket, 200, {{"ok", true}, {"name", b->name}, {"access", access}, {"auto_approve", autoApprove}});
    }
    // A Bot's model and key, from Lookout's Bots on this computer sheet. The key is never sent back.
    if (path == u"/api/host/bot") {
        const QString name = (method == "GET" ? query.queryItemValue(QStringLiteral("name")) : json.value("name").toString()).trimmed();
        const QString bot = name.isEmpty() ? defaultBot() : name;
        if (method == "GET") {
            const auto b = m_store.bot(bot);
            if (!b)
                return respond(socket, 404, {{"detail", "This Bot is gone."}});
            return respond(socket, 200, {{"name", b->name}, {"display_name", b->displayName}, {"provider", b->provider},
                                         {"base_url", b->baseUrl}, {"model", b->model}, {"has_key", !keyFor(b->name).isEmpty()},
                                         {"access", b->access}, {"auto_approve", b->autoApprove},
                                         {"apps", QJsonObject{{"claude-code", !appProgram(QStringLiteral("claude-code")).isEmpty()},
                                                              {"codex", !appProgram(QStringLiteral("codex")).isEmpty()}}}});
        }
        if (method == "POST") {
            const QString provider = json.value("provider").toString();
            const QString base = json.value("base_url").toString().trimmed();
            const QString model = json.value("model").toString().trimmed();
            const QUrl address(base);
            const bool app = AppRun::kindOf(provider).has_value();
            if ((provider != u"openai" && provider != u"anthropic" && !app) || (model.isEmpty() && !app) || model.size() > 200
                || (!base.isEmpty() && (!address.isValid() || (address.scheme() != u"https" && address.scheme() != u"http") || address.host().isEmpty())))
                return respond(socket, 422, {{"detail", "Choose a provider, a model and an http or https address."}});
            const auto old = m_store.bot(bot);
            HostStore::Bot b{bot, json.value("display_name").toString().trimmed().left(80), provider, app ? QString() : base,
                             model.isEmpty() ? QStringLiteral("default") : model};
            if (b.displayName.isEmpty())
                b.displayName = old ? old->displayName : QStringLiteral("Lookout");
            if (!m_store.saveBot(b))
                return respond(socket, 500, {{"detail", "Couldn't save the Bot. Check that the disk has room."}});
            if (json.contains("key")) {
                // The key goes to the keyring; an empty one takes it out.
                const QString key = json.value("key").toString().trimmed();
                QString why;
                const bool ok = key.isEmpty() ? (m_secrets->remove(keyEntry(bot), &why) || why.isEmpty())
                                              : m_secrets->store(keyEntry(bot), key, &why);
                if (!ok)
                    return respond(socket, 500, {{"detail", Words::tr("Couldn't save the key in your keyring: %1").arg(why)}});
            }
            return respond(socket, 200, {{"ok", true}, {"name", bot}, {"has_key", !keyFor(bot).isEmpty()}});
        }
    }
    if (method == "GET" && path == u"/api/status")
        return respond(socket, 200, {{"gateway", "lookout-host"}, {"version", "1"}});
    if (method == "GET" && path == u"/api/profiles/sessions") {
        const QString archived = query.queryItemValue(QStringLiteral("archived"));
        QJsonArray rows;
        for (const QJsonValue &v : m_store.chats(query.queryItemValue(QStringLiteral("profile"))))
            if (archived == u"include" || (archived == u"only") == v.toObject().value("archived").toBool())
                rows << v;
        const int limit = query.hasQueryItem(QStringLiteral("limit")) ? query.queryItemValue(QStringLiteral("limit")).toInt() : 50;
        QJsonArray shown;
        for (qsizetype i = 0; i < rows.size() && i < limit; ++i)
            shown << rows.at(i);
        return respond(socket, 200, {{"sessions", shown}, {"total", rows.size()}});
    }
    if (path.startsWith(u"/api/sessions/")) {
        QString rest = QUrl::fromPercentEncoding(path.mid(14).toUtf8());
        const bool messages = rest.endsWith(u"/messages");
        if (messages)
            rest.chop(9);
        if (m_store.chat(rest).isEmpty())
            return respond(socket, 404, {{"detail", "Session not found"}});
        if (method == "GET" && messages) {
            const bool latest = query.queryItemValue(QStringLiteral("order")) != u"oldest";
            const int limit = std::clamp(query.hasQueryItem(QStringLiteral("limit")) ? query.queryItemValue(QStringLiteral("limit")).toInt() : 500, 1, 500);
            const int offset = std::max(0, query.queryItemValue(QStringLiteral("offset")).toInt());
            const QJsonArray rows = m_store.rows(rest, limit, offset, latest);
            return respond(socket, 200, {{"session_id", rest}, {"profile", m_store.chat(rest).value("profile")}, {"messages", rows},
                                         {"pagination", QJsonObject{{"limit", limit}, {"offset", offset}, {"order", latest ? "latest" : "oldest"},
                                                                    {"returned", rows.size()}}}});
        }
        if (method == "GET")
            return respond(socket, 200, m_store.chat(rest));
        if (method == "PATCH") {
            if (json.contains("title"))
                m_store.renameChat(rest, json.value("title").toString());
            if (json.contains("archived"))
                m_store.archiveChat(rest, json.value("archived").toBool());
            return respond(socket, 200, m_store.chat(rest));
        }
        if (method == "DELETE") {
            if (m_runs.contains(rest) && m_runs.value(rest).model) {
                m_runs.value(rest).model->stop();
                endSpend(m_runs.value(rest).spend, m_runs.value(rest).model->usage(), -1, SpendEnd::Stopped);
            }
            m_runs.remove(rest);
            m_store.removeChat(rest);
            return respond(socket, 200, {{"ok", true}});
        }
    }
    respond(socket, 404, {{"detail", "Bots on this computer can't do this yet."}});
}

// ---- WebSocket (RFC 6455, text frames from Lookout; each one JSON-RPC)

void HostServer::frames(Client &client) {
    QByteArray &b = client.buffer;
    while (b.size() >= 2) {
        const quint8 first = quint8(b.at(0)), second = quint8(b.at(1));
        const int opcode = first & 0x0F;
        quint64 length = second & 0x7F;
        qsizetype at = 2;
        if (length == 126) {
            if (b.size() < 4)
                return;
            length = qFromBigEndian<quint16>(b.constData() + 2);
            at = 4;
        } else if (length == 127) {
            if (b.size() < 10)
                return;
            length = qFromBigEndian<quint64>(b.constData() + 2);
            at = 10;
        }
        if (length > quint64(MaxRequest)) {
            client.socket->abort();
            return;
        }
        const bool masked = second & 0x80;
        if (b.size() < at + (masked ? 4 : 0) + qsizetype(length))
            return;
        QByteArray mask = masked ? b.mid(at, 4) : QByteArray(4, 0);
        at += masked ? 4 : 0;
        QByteArray data = b.mid(at, qsizetype(length));
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(data.at(i) ^ mask.at(i % 4));
        b.remove(0, at + qsizetype(length));
        if (opcode == 8) {
            client.socket->write(QByteArray("\x88\x00", 2));
            client.socket->disconnectFromHost();
            return;
        }
        if (opcode == 9) {
            client.socket->write(QByteArray(1, char(0x8A)) + QByteArray(1, char(data.size())) + data);
            continue;
        }
        if (opcode == 1)
            rpc(client.socket, QJsonDocument::fromJson(data).object());
    }
}

void HostServer::sendText(QTcpSocket *socket, const QByteArray &text) {
    QByteArray frame(1, char(0x81));
    if (text.size() < 126)
        frame += char(text.size());
    else if (text.size() < 65536) {
        frame += char(126);
        frame += char((text.size() >> 8) & 0xFF);
        frame += char(text.size() & 0xFF);
    } else {
        frame += char(127);
        for (int i = 7; i >= 0; --i)
            frame += char((quint64(text.size()) >> (8 * i)) & 0xFF);
    }
    socket->write(frame + text);
}

void HostServer::emitEvent(const QString &type, const QString &session, const QJsonObject &payload) {
    // A job's run ends when its chat stops running; what went wrong on the way is its error.
    if (m_jobRuns.contains(session)) {
        if (type == u"error")
            m_jobErrors.insert(session, payload.value("message").toString());
        else if (type == u"session.info" && !payload.value("running").toBool(true))
            QMetaObject::invokeMethod(this, [this, session] { jobEnded(session); }, Qt::QueuedConnection);
    }
    const QByteArray text = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"method", "event"},
                                                      {"params", QJsonObject{{"type", type}, {"session_id", session}, {"payload", payload}}}})
                                .toJson(QJsonDocument::Compact);
    for (const Client &c : std::as_const(m_clients))
        if (c.websocket)
            sendText(c.socket, text);
}

void HostServer::rpc(QTcpSocket *socket, const QJsonObject &message) {
    // An answer to an approval card this program sent: {"id": srq, "result": {"choice": ...}}.
    if (message.contains("id") && !message.contains("method")) {
        const QString srq = message.value("id").toString();
        for (auto it = m_asks.cbegin(); it != m_asks.cend(); ++it)
            if (it.value().srq == srq) {
                const QString choice = message.value("result").toObject().value("choice").toString();
                settle(it.key(), choice.isEmpty() ? QStringLiteral("deny") : choice, QStringLiteral("resolved"));
                break;
            }
        return;
    }
    if (!message.contains("id") || !message.value("method").isString())
        return; // an event: nothing asked
    int code = 0;
    QString error;
    const QJsonObject result = call(message.value("method").toString(), message.value("params").toObject(), &code, &error);
    QJsonObject out{{"jsonrpc", "2.0"}, {"id", message.value("id")}};
    if (code)
        out.insert("error", QJsonObject{{"code", code}, {"message", error}});
    else
        out.insert("result", result);
    sendText(socket, QJsonDocument(out).toJson(QJsonDocument::Compact));
}

QJsonObject HostServer::info(const QString &bot) const {
    const auto b = m_store.bot(bot);
    return {{"model", b ? b->model : QString()}, {"provider", b ? b->provider : QString()}, {"reasoning_effort", ""}, {"fast", false},
            {"running", false}};
}

QJsonObject HostServer::profiles() const {
    QJsonArray out;
    const QString active = defaultBot();
    for (const HostStore::Bot &b : m_store.bots())
    {
        QJsonObject meta = b.meta;
        if (!meta.contains("display_name"))
            meta.insert("display_name", displayName(b));
        out << QJsonObject{{"name", b.name}, {"is_active", b.name == active}, {"model", b.model}, {"description", b.description},
                           {"sessions", m_store.chats(b.name)}, {"ui_meta", QJsonObject{{"hermes-bots", meta}}}};
    }
    return {{"active", active}, {"profiles", out}};
}

QJsonObject HostServer::call(const QString &method, const QJsonObject &params, int *code, QString *error) {
    const auto refuse = [&](int c, const QString &words) {
        *code = c;
        *error = words;
        return QJsonObject();
    };
    if (method == u"client.capabilities")
        return {{"server_requests", QJsonArray{"approval"}}, {"declines_not_shown", true}};
    if (method == u"gateway.ping")
        return {{"ok", true}};
    if (method == u"profiles.list")
        return profiles();
    if (method == u"profiles.create" || method == u"profiles.configure" || method == u"setup.runtime_check")
        return profileCall(method, params, code, error);
    if (method == u"model.options") {
        const auto b = m_store.bot(params.value("profile").toString().isEmpty() ? defaultBot() : params.value("profile").toString());
        if (!b)
            return refuse(4040, Words::tr("This Bot is gone."));
        return {{"providers", QJsonArray{QJsonObject{{"slug", b->provider}, {"name", b->provider == u"anthropic" ? "Anthropic" : "OpenAI-compatible"},
                                                     {"models", QJsonArray{b->model}}, {"is_current", true}, {"authenticated", true}}}},
                {"model", b->model}, {"provider", b->provider}};
    }
    if (method == u"session.create") {
        const QString bot = params.value("profile").toString().isEmpty() ? defaultBot() : params.value("profile").toString();
        if (!m_store.bot(bot))
            return refuse(4040, Words::tr("This Bot is gone."));
        const QString id = m_store.createChat(bot, params.value("title").toString(), params.value("hidden").toBool());
        for (const QJsonValue &m : params.value("messages").toArray()) {
            const QJsonObject row = m.toObject();
            if ((row.value("role").toString() == u"user" || row.value("role").toString() == u"assistant") && !row.value("content").toString().trimmed().isEmpty())
                m_store.addRow(id, row.value("role").toString(), row.value("content").toString());
        }
        return {{"session_id", id}, {"stored_session_id", id}, {"lazy", true}, {"messages", QJsonArray()}, {"info", info(bot)}};
    }
    if (method == u"session.resume") {
        QString id = params.value("session_id").toString();
        if (id.isEmpty()) {
            const QString bot = params.value("profile").toString().isEmpty() ? defaultBot() : params.value("profile").toString();
            const QJsonArray chats = m_store.chats(bot);
            id = chats.isEmpty() ? m_store.createChat(bot, QString(), false) : chats.first().toObject().value("id").toString();
        }
        const QJsonObject chat = m_store.chat(id);
        if (chat.isEmpty())
            return refuse(4041, QStringLiteral("session %1 not found").arg(id));
        const bool running = m_runs.contains(id);
        QJsonObject i = info(chat.value("profile").toString());
        i.insert("running", running);
        return {{"session_id", id}, {"resumed", id}, {"messages", QJsonArray()}, {"status", running ? "running" : "idle"},
                {"running", running}, {"info", i}, {"revision", 0}, {"execution_generation", 1}};
    }
    if (method == u"prompt.submit") {
        const QString id = params.value("session_id").toString(), text = params.value("text").toString();
        const QString submission = params.value("submission_id").toString();
        if (id.isEmpty() || !params.value("text").isString())
            return refuse(4000, QStringLiteral("prompt.submit needs session_id and text"));
        if (submission.isEmpty())
            return refuse(4001, QStringLiteral("invalid_params"));
        if (m_receipts.contains(submission))
            return m_receipts.value(submission); // the same send twice runs once
        const QJsonObject chat = m_store.chat(id);
        if (chat.isEmpty())
            return refuse(4041, QStringLiteral("session %1 not found").arg(id));
        const qint64 row = m_store.addRow(id, QStringLiteral("user"), text);
        if (row < 0)
            return refuse(5000, Words::tr("Couldn't save the message. Check that the disk has room."));
        QJsonObject receipt{{"status", "streaming"}, {"user_row_id", row}};
        if (m_runs.contains(id)) {
            m_runs[id].waiting << text;
            receipt.insert("status", "queued");
        } else {
            m_runs.insert(id, newRun(chat.value("profile").toString()));
            QMetaObject::invokeMethod(this, [this, id] { answer(id); }, Qt::QueuedConnection);
        }
        m_receipts.insert(submission, receipt);
        return receipt;
    }
    if (method == u"session.interrupt") {
        const QString id = params.value("session_id").toString();
        if (m_runs.contains(id)) {
            Run &run = m_runs[id];
            run.waiting.clear();
            run.stopped = true;
            const QString partial = run.model ? run.model->text() : run.app ? run.app->text() : QString();
            if (run.model) {
                run.model->stop();
                endSpend(run.spend, run.model->usage(), -1, SpendEnd::Stopped);
                run.model->deleteLater();
            }
            if (run.app) {
                run.app->stop();
                endSpend(run.spend, run.app->usage(), -1, SpendEnd::Stopped);
            }
            if (!partial.isEmpty())
                m_store.addRow(id, QStringLiteral("assistant"), partial);
            const QString said = run.text + partial;
            m_runs.remove(id);
            // A card that waits for this chat ends as a no.
            for (const QString &r : m_asks.keys())
                if (m_asks.value(r).chat == id)
                    settle(r, QStringLiteral("deny"), QStringLiteral("stopped"));
            emitEvent(QStringLiteral("message.complete"), id, {{"text", said}, {"status", "interrupted"}});
            emitEvent(QStringLiteral("session.info"), id, {{"running", false}});
        }
        return {{"status", "interrupted"}};
    }
    if (method == u"session.events.since")
        return {{"events", QJsonArray()}, {"latest_seq", 0}, {"truncated", false}, {"count", 0}, {"open_requests", QJsonArray()}};
    if (method == u"approval.pending") {
        QJsonArray approvals;
        for (const Ask &a : std::as_const(m_asks))
            if (params.value("session_id").toString().isEmpty() || a.chat == params.value("session_id").toString())
                approvals << a.params;
        return {{"approvals", approvals}};
    }
    if (method == u"approval.respond") {
        const QString id = params.value("request_id").toString();
        QStringList targets;
        if (!id.isEmpty())
            targets << id;
        else if (!m_asks.isEmpty())
            targets << m_asks.cbegin().key();
        int resolved = 0;
        for (const QString &t : targets)
            if (m_asks.contains(t)) {
                settle(t, params.value("choice").toString().isEmpty() ? QStringLiteral("deny") : params.value("choice").toString(),
                       QStringLiteral("resolved"));
                ++resolved;
            }
        return {{"resolved", resolved}};
    }
    return refuse(-32601, Words::tr("Bots on this computer can't do this yet."));
}

QString HostServer::folder(const QString &bot) const {
    const QString home = m_botsHome.isEmpty() ? QDir::homePath() + QStringLiteral("/Lookout/Bots") : m_botsHome;
    QString name = bot;
    name.replace(u'/', u'_');
    return home + u'/' + (name.isEmpty() || name.startsWith(u'.') ? QStringLiteral("default") : name);
}

void HostServer::answer(const QString &chat) {
    if (!m_runs.contains(chat) || m_runs.value(chat).stopped)
        return;
    const QString bot = m_runs.value(chat).bot;
    const auto b = m_store.bot(bot);
    if (!b) {
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", Words::tr("This Bot is gone.")}});
        return;
    }
    // Under a spending limit, each request is let through only while there's room, and counted when it ends.
    qint64 spend = 0;
    bool wait = false;
    if (const auto no = admitSpend(bot, chat, HostStore::modelId(b->provider, b->model), &spend, &wait)) {
        const bool first = m_runs.value(chat).steps == 0;
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", *no}, {"kind", "budget"}});
        if (!first)
            emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
        return;
    }
    if (wait) {
        QTimer::singleShot(300, this, [this, chat] { answer(chat); });
        return;
    }
    if (AppRun::kindOf(b->provider))
        return answerWithApp(chat, *b, spend);
    // The chat so far, tool steps included, as the model heard it.
    QJsonArray messages;
    for (const QJsonValue &v : m_store.rows(chat, 400, 0, true)) {
        const QJsonObject r = v.toObject();
        const QString role = r.value("role").toString();
        if (role == u"tool")
            messages << QJsonObject{{"role", "tool"}, {"tool_call_id", r.value("tool_call_id")}, {"content", r.value("content")}};
        else if (role == u"assistant" && r.contains("tool_calls"))
            messages << QJsonObject{{"role", "assistant"}, {"content", r.value("content")}, {"tool_calls", r.value("tool_calls")}};
        else if (role == u"user" || role == u"assistant")
            messages << QJsonObject{{"role", role}, {"content", r.value("content")}};
    }
    // A reply that ends with tool calls leaves their results for the model: a call that had none (a stop, a crash)
    // reads as not done, so the model never waits on it.
    auto *run = new ModelRun(&m_network, this);
    Run &state = m_runs[chat];
    state.model = run;
    state.spend = spend;
    const bool first = state.steps == 0;
    ++state.steps;
    if (first) {
        emitEvent(QStringLiteral("session.info"), chat, {{"running", true}});
        emitEvent(QStringLiteral("message.start"), chat);
    }
    auto started = std::make_shared<bool>(false);
    connect(run, &ModelRun::delta, this, [this, chat, started](const QString &text) {
        if (!m_runs.contains(chat))
            return;
        QString piece = text;
        // A later step's words start a paragraph of their own.
        if (!*started && !m_runs[chat].text.isEmpty() && !m_runs[chat].text.endsWith(QStringLiteral("\n\n")))
            piece.prepend(QStringLiteral("\n\n"));
        *started = true;
        m_runs[chat].text += piece;
        emitEvent(QStringLiteral("message.delta"), chat, {{"text", piece}});
    });
    connect(run, &ModelRun::finished, this, [this, chat, run, spend](const QString &text) {
        run->deleteLater();
        endSpend(spend, run->usage(), -1, SpendEnd::Done);
        if (!m_runs.contains(chat) || m_runs[chat].stopped)
            return;
        const QJsonArray calls = run->toolCalls();
        if (!calls.isEmpty() && m_runs[chat].steps < MaxSteps) {
            QJsonArray wire;
            for (const QJsonValue &c : calls) {
                const QJsonObject call = c.toObject();
                wire << QJsonObject{{"id", call.value("id")}, {"type", "function"},
                                    {"function", QJsonObject{{"name", call.value("name")},
                                                             {"arguments", QString::fromUtf8(QJsonDocument(call.value("arguments").toObject()).toJson(QJsonDocument::Compact))}}}};
            }
            m_store.addRow(chat, QStringLiteral("assistant"), text, {{"tool_calls", wire}});
            m_runs[chat].model = nullptr;
            return step(chat, calls, 0);
        }
        m_store.addRow(chat, QStringLiteral("assistant"), text);
        if (!calls.isEmpty())
            m_runs[chat].text += (m_runs[chat].text.isEmpty() ? QString() : QStringLiteral("\n\n"))
                                 + Words::tr("I stopped after %1 steps. Tell me to go on if there's more to do.").arg(MaxSteps);
        emitEvent(QStringLiteral("message.complete"), chat, {{"text", m_runs[chat].text}});
        if (m_runs[chat].waiting.isEmpty()) {
            m_runs.remove(chat);
            emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
            return;
        }
        // What was sent meanwhile is saved already: one more reply answers it.
        const QString bot = m_runs[chat].bot;
        m_runs[chat] = newRun(bot);
        answer(chat);
    });
    connect(run, &ModelRun::failed, this, [this, chat, run, spend](const QString &words) {
        run->deleteLater();
        // Refused with nothing said: not charged. Cut off midway: what was counted, and perhaps more.
        endSpend(spend, run->usage(), -1, run->text().isEmpty() ? SpendEnd::Refused : SpendEnd::Cut);
        if (!m_runs.contains(chat))
            return;
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", words}});
        emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
    });
    // Its SOUL.md first, then how this computer works.
    const QString soul = b->soul.trimmed().isEmpty() ? QString() : b->soul.trimmed() + QStringLiteral("\n\n");
    run->start({b->provider, b->baseUrl, b->model, keyFor(bot)},
               soul + Words::tr("You are %1, a helpful assistant running on this computer through Lookout. You work in the folder %2.")
                          .arg(displayName(*b), folder(bot)) + u' ' + accessWords(*b)
                   + QStringLiteral("\n\n") + notesAndSkills(*b),
               messages, HostTools::definitions());
}

// One tool call after another, each shown as a step, each that changes something asked first.
void HostServer::step(const QString &chat, const QJsonArray &calls, int at) {
    if (!m_runs.contains(chat) || m_runs[chat].stopped)
        return;
    if (at >= calls.size())
        return answer(chat); // the model reads the results and goes on
    const QJsonObject call = calls.at(at).toObject();
    const QString id = call.value("id").toString(), name = call.value("name").toString();
    const QJsonObject args = call.value("arguments").toObject();
    const QString where = folder(m_runs[chat].bot);
    emitEvent(QStringLiteral("tool.start"), chat, {{"tool_id", id}, {"name", name}, {"context", HostTools::context(name, args)}, {"args", args}});
    auto finish = [this, chat, calls, at, id, name, args](const QJsonObject &result, qint64 started) {
        if (!m_runs.contains(chat))
            return;
        emitEvent(QStringLiteral("tool.complete"), chat, {{"tool_id", id}, {"name", name}, {"args", args},
                                                           {"duration_s", (QDateTime::currentMSecsSinceEpoch() - started) / 1000.0}, {"result", result}});
        m_store.addRow(chat, QStringLiteral("tool"), QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)),
                       {{"tool_call_id", id}, {"tool_name", name}});
        step(chat, calls, at + 1);
    };
    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    if (name == u"fetch_url")
        m_webChats.insert(chat);
    if (ownTool(chat, name, args, [finish, started](const QJsonObject &result) { finish(result, started); }))
        return;
    const auto go = [this, where, name, args, finish, started] {
        HostTools::run(&m_network, where, name, args, this, [finish, started](const QJsonObject &result) { finish(result, started); });
    };
    if (!HostTools::asks(name))
        return go();
    const QString what = HostTools::context(name, args), bot = m_runs.value(chat).bot;
    const QString key = chat + u'\x1F' + name + u'\x1F' + what;
    // Its access level lets it, or it's allowed for this chat, or always for this Bot: the same tool and the exact same
    // command, file or page.
    if (withoutAsking(bot, name, args) || m_allowed.contains(key) || m_store.isAllowed(bot, name, what))
        return go();
    askFirst(chat, name, args, [this, key, bot, name, what, go, finish, started](const QString &choice) {
        if (choice == u"once" || choice == u"session" || choice == u"always") {
            if (choice == u"session")
                m_allowed.insert(key);
            if (choice == u"always")
                m_store.allow(bot, name, what);
            return go();
        }
        finish({{"error", choice == u"timeout" ? Words::tr("Nobody answered within %1 minutes, so this was not done. Don't try another way; "
                                                           "finish what you can and say what is left.").arg(AskMinutes)
                                               : Words::tr("The person said no, so this was not done. Don't try another way.")}},
               started);
    });
}

void HostServer::askFirst(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QString &)> done) {
    askFirstWith(chat, name, HostTools::request(name, args), std::move(done));
}

void HostServer::askFirstWith(const QString &chat, const QString &name, const QJsonObject &words, std::function<void(const QString &)> done) {
    // Auto-approve all requests: this once, never remembered for the chat; a question still waits for the person.
    if (autoApproves(chat))
        return done(QStringLiteral("once"));
    const QString requestId = token(12), srq = QStringLiteral("srq-") + token(9);
    // Some asks are only ever for this once: a skill, say, which every Bot follows afterwards.
    const bool once = words.value("once_only").toBool();
    const QJsonObject params{{"session_id", chat}, {"request_id", requestId}, {"command", words.value("command")},
                             {"description", words.value("description")}, {"pattern_key", name}, {"allow_permanent", !once},
                             {"allow_session", !once}, {"smart_denied", false},
                             {"choices", once ? QJsonArray{"once", "deny"} : QJsonArray{"once", "session", "always", "deny"}}, {"tool_name", name}};
    m_asks.insert(requestId, Ask{srq, chat, params, std::move(done)});
    const QByteArray frame = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", srq}, {"method", "approval"}, {"params", params}})
                                 .toJson(QJsonDocument::Compact);
    for (const Client &c : std::as_const(m_clients))
        if (c.websocket)
            sendText(c.socket, frame);
    // Silence is never a yes.
    QTimer::singleShot(AskMinutes * 60 * 1000, this, [this, requestId] { settle(requestId, QStringLiteral("timeout"), QStringLiteral("timeout")); });
}

void HostServer::settle(const QString &requestId, const QString &choice, const QString &reason) {
    if (!m_asks.contains(requestId))
        return;
    const Ask ask = m_asks.take(requestId);
    emitEvent(QStringLiteral("request.cancel"), ask.chat, {{"id", ask.srq}, {"method", "approval"}, {"reason", reason}});
    if (ask.done)
        ask.done(choice == u"once" || choice == u"session" || choice == u"always" || choice == u"timeout" ? choice : QStringLiteral("deny"));
}

QString HostServer::appProgram(const QString &provider) const {
    if (m_apps.contains(provider))
        return m_apps.value(provider);
    return QStandardPaths::findExecutable(provider == u"codex" ? QStringLiteral("codex") : QStringLiteral("claude"));
}

// Codex or Claude Code answers: the app keeps the chat's thread or session itself, and hears only what is new.
void HostServer::answerWithApp(const QString &chat, const HostStore::Bot &bot, qint64 spend) {
    const AppRun::Kind kind = *AppRun::kindOf(bot.provider);
    const QString program = appProgram(bot.provider);
    if (program.isEmpty()) {
        endSpend(spend, {}, -1, SpendEnd::Refused);
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", kind == AppRun::Kind::Claude
                                                                 ? Words::tr("Claude Code isn't installed on this computer. Install it and sign in, then try again.")
                                                                 : Words::tr("Codex isn't installed on this computer. Install it and sign in, then try again.")}});
        emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
        return;
    }
    // What was said since the app last answered: the newest messages of yours, oldest first.
    QStringList said;
    const QJsonArray rows = m_store.rows(chat, 50, 0, true);
    for (qsizetype i = rows.size() - 1; i >= 0; --i) {
        const QJsonObject r = rows.at(i).toObject();
        if (r.value("role").toString() != u"user")
            break;
        said.prepend(r.value("content").toString());
    }
    // The token is the app's own: a chat that Codex answered last has nothing Claude Code can resume, and the other way round.
    const QString kept = m_store.appToken(chat), mine = bot.provider + u':';
    QString token = kept.startsWith(mine) ? kept.mid(mine.size()) : QString();
    // A chat that another model answered before: the app gets the recent turns first, as HQ 2 hands a chat over.
    if (token.isEmpty() && rows.size() > said.size()) {
        QStringList before;
        for (qsizetype i = std::max<qsizetype>(0, rows.size() - said.size() - 20); i < rows.size() - said.size(); ++i) {
            const QJsonObject r = rows.at(i).toObject();
            if (r.value("role").toString() == u"user" || r.value("role").toString() == u"assistant")
                before << (r.value("role").toString() == u"user" ? QStringLiteral("Person: ") : QStringLiteral("You: ")) + r.value("content").toString().left(4000);
        }
        if (!before.isEmpty())
            said.prepend(QStringLiteral("[The chat so far]\n") + before.join(QStringLiteral("\n\n")) + QStringLiteral("\n[The new message]"));
    }
    auto *run = new AppRun(kind, program, this);
    m_runs[chat].app = run;
    m_runs[chat].spend = spend;
    ++m_runs[chat].steps;
    emitEvent(QStringLiteral("session.info"), chat, {{"running", true}});
    emitEvent(QStringLiteral("message.start"), chat);
    connect(run, &AppRun::delta, this, [this, chat](const QString &text) {
        if (!m_runs.contains(chat))
            return;
        m_runs[chat].text += text;
        emitEvent(QStringLiteral("message.delta"), chat, {{"text", text}});
    });
    connect(run, &AppRun::toolStarted, this, [this, chat](const QString &id, const QString &name, const QString &context, const QJsonObject &args) {
        emitEvent(QStringLiteral("tool.start"), chat, {{"tool_id", id}, {"name", name}, {"context", context}, {"args", args}});
    });
    connect(run, &AppRun::toolFinished, this, [this, chat](const QString &id, const QString &name, const QJsonObject &result) {
        emitEvent(QStringLiteral("tool.complete"), chat, {{"tool_id", id}, {"name", name}, {"result", result}});
    });
    connect(run, &AppRun::finished, this, [this, chat, run, spend, provider = bot.provider](const QString &text, const QString &token) {
        run->deleteLater();
        endSpend(spend, run->usage(), run->cost(), SpendEnd::Done);
        if (!m_runs.contains(chat) || m_runs[chat].stopped)
            return;
        m_store.setAppToken(chat, token.isEmpty() ? QString() : provider + u':' + token);
        m_store.addRow(chat, QStringLiteral("assistant"), text);
        emitEvent(QStringLiteral("message.complete"), chat, {{"text", text}});
        const bool more = !m_runs[chat].waiting.isEmpty();
        const QString bot = m_runs[chat].bot;
        if (!more) {
            m_runs.remove(chat);
            emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
            return;
        }
        m_runs[chat] = newRun(bot);
        answer(chat);
    });
    connect(run, &AppRun::failed, this, [this, chat, run, spend](const QString &words) {
        run->deleteLater();
        endSpend(spend, run->usage(), run->cost(), run->text().isEmpty() && !run->usage().known() ? SpendEnd::Refused : SpendEnd::Cut);
        if (!m_runs.contains(chat))
            return;
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", words}});
        emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
    });
    const QString where = folder(bot.name);
    run->start(where, bot.model, token, said.join(QStringLiteral("\n\n")),
               (bot.soul.trimmed().isEmpty() ? QString() : bot.soul.trimmed() + QStringLiteral("\n\n"))
                   + (bot.access == u"full" ? Words::tr("You are %1, running on this computer through Lookout, in the folder %2.").arg(displayName(bot), where)
                                                  + u' ' + accessWords(bot)
                                            : Words::tr("You are %1, running on this computer through Lookout, in the folder %2. Anything that changes a file or runs a "
                                                        "command is asked first; a no is final: don't try another way.")
                                                  .arg(displayName(bot), where)),
               [this, chat, botName = bot.name](const QString &tool, const QJsonObject &words, std::function<void(const QString &)> answer) {
        const QString what = words.value("command").toString(), key = chat + u'\x1F' + tool + u'\x1F' + what;
        // With Full access the app asks nothing of the person; Lookout answers for it.
        if (accessOf(botName) == u"full")
            return answer(QStringLiteral("once"));
        if (m_allowed.contains(key) || m_store.isAllowed(botName, tool, what))
            return answer(QStringLiteral("session"));
        askFirstWith(chat, tool, words, [this, key, botName, tool, what, answer](const QString &choice) {
            if (choice == u"session")
                m_allowed.insert(key);
            if (choice == u"always")
                m_store.allow(botName, tool, what);
            answer(choice == u"always" ? QStringLiteral("session") : choice);
        });
    });
}
