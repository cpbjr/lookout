// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSaveFile>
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
// A file only you can read, made that way before anything is written to it.
bool writePrivate(const QString &path, const QByteArray &data, QString *error) {
    const QString temp = path + QStringLiteral(".new");
    QFile::remove(temp);
    QFile out(temp);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner) || out.write(data) != data.size()
        || !out.flush()) {
        if (error)
            *error = out.errorString();
        out.remove();
        return false;
    }
    out.close();
    QFile::remove(path);
    if (!QFile::rename(temp, path)) {
        if (error)
            *error = QStringLiteral("Couldn't save %1.").arg(path);
        return false;
    }
    return true;
}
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
    QFile tokenFile(m_dir + QStringLiteral("/token"));
    if (tokenFile.open(QIODevice::ReadOnly))
        m_password = QString::fromLatin1(tokenFile.readAll()).trimmed();
    tokenFile.close();
    if (m_password.size() < 20) {
        m_password = token(32);
        if (!writePrivate(m_dir + QStringLiteral("/token"), m_password.toLatin1(), error))
            return false;
    }
    QFile::setPermissions(m_dir + QStringLiteral("/token"), QFile::ReadOwner | QFile::WriteOwner);
    if (!m_store.open(m_dir + QStringLiteral("/host.db"), error))
        return false;
    if (m_store.bots().isEmpty())
        m_store.saveBot({QStringLiteral("default"), QStringLiteral("Lookout"), QStringLiteral("openai"),
                         QStringLiteral("http://127.0.0.1:11434/v1"), QStringLiteral("llama3.2")});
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
    QFile file(m_dir + QStringLiteral("/keys.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object().value(bot).toString();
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
    // A Bot's model and key, from Lookout's Bots on this computer sheet. The key is never sent back.
    if (path == u"/api/host/bot") {
        const QString name = (method == "GET" ? query.queryItemValue(QStringLiteral("name")) : json.value("name").toString()).trimmed();
        const QString bot = name.isEmpty() ? defaultBot() : name;
        if (method == "GET") {
            const auto b = m_store.bot(bot);
            if (!b)
                return respond(socket, 404, {{"detail", "This Bot is gone."}});
            return respond(socket, 200, {{"name", b->name}, {"display_name", b->displayName}, {"provider", b->provider},
                                         {"base_url", b->baseUrl}, {"model", b->model}, {"has_key", !keyFor(b->name).isEmpty()}});
        }
        if (method == "POST") {
            const QString provider = json.value("provider").toString();
            const QString base = json.value("base_url").toString().trimmed();
            const QString model = json.value("model").toString().trimmed();
            const QUrl address(base);
            if ((provider != u"openai" && provider != u"anthropic") || model.isEmpty() || model.size() > 200
                || (!base.isEmpty() && (!address.isValid() || (address.scheme() != u"https" && address.scheme() != u"http") || address.host().isEmpty())))
                return respond(socket, 422, {{"detail", "Choose a provider, a model and an http or https address."}});
            const auto old = m_store.bot(bot);
            HostStore::Bot b{bot, json.value("display_name").toString().trimmed().left(80), provider, base, model};
            if (b.displayName.isEmpty())
                b.displayName = old ? old->displayName : QStringLiteral("Lookout");
            if (!m_store.saveBot(b))
                return respond(socket, 500, {{"detail", "Couldn't save the Bot. Check that the disk has room."}});
            if (json.contains("key")) {
                QFile file(m_dir + QStringLiteral("/keys.json"));
                QJsonObject keys;
                if (file.open(QIODevice::ReadOnly))
                    keys = QJsonDocument::fromJson(file.readAll()).object();
                file.close();
                const QString key = json.value("key").toString().trimmed();
                if (key.isEmpty())
                    keys.remove(bot);
                else
                    keys.insert(bot, key);
                if (!writePrivate(m_dir + QStringLiteral("/keys.json"), QJsonDocument(keys).toJson(QJsonDocument::Compact), nullptr))
                    return respond(socket, 500, {{"detail", "Couldn't save the key."}});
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
            if (m_runs.contains(rest) && m_runs.value(rest).model)
                m_runs.value(rest).model->stop();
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
    const QByteArray text = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"method", "event"},
                                                      {"params", QJsonObject{{"type", type}, {"session_id", session}, {"payload", payload}}}})
                                .toJson(QJsonDocument::Compact);
    for (const Client &c : std::as_const(m_clients))
        if (c.websocket)
            sendText(c.socket, text);
}

void HostServer::rpc(QTcpSocket *socket, const QJsonObject &message) {
    if (!message.contains("id") || !message.value("method").isString())
        return; // an answer to nothing, or an event: nothing asked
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
        out << QJsonObject{{"name", b.name}, {"is_active", b.name == active}, {"model", b.model}, {"description", ""},
                           {"sessions", m_store.chats(b.name)},
                           {"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"display_name", b.displayName.isEmpty() ? b.name : b.displayName}}}}}};
    return {{"active", active}, {"profiles", out}};
}

QJsonObject HostServer::call(const QString &method, const QJsonObject &params, int *code, QString *error) {
    const auto refuse = [&](int c, const QString &words) {
        *code = c;
        *error = words;
        return QJsonObject();
    };
    if (method == u"client.capabilities")
        return {{"server_requests", QJsonArray()}, {"declines_not_shown", true}};
    if (method == u"gateway.ping")
        return {{"ok", true}};
    if (method == u"profiles.list")
        return profiles();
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
            m_runs.insert(id, Run{nullptr, chat.value("profile").toString(), {}});
            QMetaObject::invokeMethod(this, [this, id] { answer(id); }, Qt::QueuedConnection);
        }
        m_receipts.insert(submission, receipt);
        return receipt;
    }
    if (method == u"session.interrupt") {
        const QString id = params.value("session_id").toString();
        if (m_runs.contains(id)) {
            m_runs[id].waiting.clear();
            if (ModelRun *run = m_runs.value(id).model) {
                const QString partial = run->text();
                run->stop();
                if (!partial.isEmpty())
                    m_store.addRow(id, QStringLiteral("assistant"), partial);
                m_runs.remove(id);
                emitEvent(QStringLiteral("message.complete"), id, {{"text", partial}, {"status", "interrupted"}});
                emitEvent(QStringLiteral("session.info"), id, {{"running", false}});
            }
        }
        return {{"status", "interrupted"}};
    }
    if (method == u"session.events.since")
        return {{"events", QJsonArray()}, {"latest_seq", 0}, {"truncated", false}, {"count", 0}, {"open_requests", QJsonArray()}};
    if (method == u"approval.pending")
        return {{"pending", QJsonArray()}};
    return refuse(-32601, Words::tr("Bots on this computer can't do this yet."));
}

void HostServer::answer(const QString &chat) {
    if (!m_runs.contains(chat))
        return;
    const QString bot = m_runs.value(chat).bot;
    const auto b = m_store.bot(bot);
    if (!b) {
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", Words::tr("This Bot is gone.")}});
        return;
    }
    QJsonArray messages;
    const QJsonArray rows = m_store.rows(chat, 200, 0, true);
    for (const QJsonValue &v : rows) {
        const QJsonObject r = v.toObject();
        if (r.value("role").toString() == u"user" || r.value("role").toString() == u"assistant")
            messages << QJsonObject{{"role", r.value("role")}, {"content", r.value("content")}};
    }
    auto *run = new ModelRun(&m_network, this);
    m_runs[chat].model = run;
    emitEvent(QStringLiteral("session.info"), chat, {{"running", true}});
    emitEvent(QStringLiteral("message.start"), chat);
    connect(run, &ModelRun::delta, this, [this, chat](const QString &text) { emitEvent(QStringLiteral("message.delta"), chat, {{"text", text}}); });
    const auto next = [this, chat, run] {
        run->deleteLater();
        if (!m_runs.contains(chat))
            return;
        if (m_runs[chat].waiting.isEmpty()) {
            m_runs.remove(chat);
            emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
            return;
        }
        m_runs[chat].waiting.clear(); // they are saved already; one reply answers them all
        m_runs[chat].model = nullptr;
        answer(chat);
    };
    connect(run, &ModelRun::finished, this, [this, chat, next](const QString &text) {
        m_store.addRow(chat, QStringLiteral("assistant"), text);
        emitEvent(QStringLiteral("message.complete"), chat, {{"text", text}});
        next();
    });
    connect(run, &ModelRun::failed, this, [this, chat](const QString &words) {
        m_runs.remove(chat);
        emitEvent(QStringLiteral("error"), chat, {{"message", words}});
        emitEvent(QStringLiteral("session.info"), chat, {{"running", false}});
    });
    run->start({b->provider, b->baseUrl, b->model, keyFor(bot)},
               Words::tr("You are %1, a helpful assistant running on this computer through Lookout.").arg(b->displayName.isEmpty() ? b->name : b->displayName),
               messages);
}
