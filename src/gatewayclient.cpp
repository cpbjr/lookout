// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gatewayclient.h"

#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

GatewayClient::GatewayClient(QObject *parent) : QObject(parent) {
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (m_running)
            dial();
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &GatewayClient::handleText);
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        failPending(QStringLiteral("the connection closed"));
        if (!m_running)
            return;
        m_reason = QStringLiteral("unreachable");
        setStatus(Status::Unreachable, QStringLiteral("lost the connection to the gateway"));
        scheduleRetry(false);
    });
}

GatewayClient::~GatewayClient() {
    blockSignals(true);
    stop();
}

void GatewayClient::setEndpoint(const QUrl &base, const QString &username, const QString &password) {
    m_base = base;
    m_username = username;
    m_password = password;
}

void GatewayClient::setRetryDelays(int firstMs, int maxMs) {
    m_ladder.clear();
    for (int wait = firstMs; m_ladder.size() < 5; wait *= 2)
        m_ladder.append(qMin(wait, maxMs));
}

void GatewayClient::dial() {
    m_nextRetry = {};
    emit retryChanged();
    if (m_retryNeedsSignIn)
        signIn();
    else
        requestTicket(false);
}

bool GatewayClient::retryNow() {
    if (!m_running || !m_retry.isActive())
        return false;
    if (m_quietUntil.isValid() && QDateTime::currentDateTimeUtc() < m_quietUntil)
        return false; // the gateway asked for this wait, and the countdown shows it
    m_retry.stop();
    m_extraDial = true;
    dial();
    return true;
}

void GatewayClient::start() {
    if (m_running)
        return;
    if (!m_base.isValid() || m_base.host().isEmpty()) {
        setStatus(Status::Disconnected, QStringLiteral("no gateway address"));
        return;
    }
    m_running = true;
    m_rung = 0;
    m_extraDial = false;
    m_quietUntil = {};
    signIn();
}

void GatewayClient::stop() {
    m_running = false;
    m_retry.stop();
    m_nextRetry = {};
    m_quietUntil = {};
    emit retryChanged();
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
    for (const QPointer<QNetworkReply> &read : std::as_const(m_reads)) {
        if (!read)
            continue;
        read->disconnect(this);
        read->abort();
        read->deleteLater();
    }
    m_reads.clear();
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    failPending(QStringLiteral("stopped"));
    if (m_status != Status::SignInFailed)
        setStatus(Status::Disconnected);
}

void GatewayClient::setStatus(Status status, const QString &error) {
    m_lastError = error;
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged(status);
}

void GatewayClient::get(const QString &path, const QUrlQuery &query, GetCallback callback) {
    QUrl url = endpoint(path);
    url.setQuery(query);
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(status, reply->readAll());
    });
}

QUrl GatewayClient::endpoint(const QString &path) const {
    QUrl url = m_base;
    QString prefix = url.path();
    while (prefix.endsWith('/'))
        prefix.chop(1);
    url.setPath(prefix + path);
    url.setQuery(QString());
    url.setFragment(QString());
    return url;
}

QUrl GatewayClient::socketUrl(const QUrl &base, const QString &ticket) {
    QUrl url = base;
    url.setScheme(base.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
    QString prefix = url.path();
    while (prefix.endsWith('/'))
        prefix.chop(1);
    url.setPath(prefix + QStringLiteral("/api/ws"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("ticket"), QString::fromLatin1(QUrl::toPercentEncoding(ticket)));
    url.setQuery(query);
    url.setFragment(QString());
    return url;
}

void GatewayClient::signIn() {
    setStatus(Status::SigningIn);
    QNetworkRequest request(endpoint(QStringLiteral("/auth/password-login")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(20000);
    const QByteArray body = QJsonDocument(QJsonObject{{"username", m_username}, {"password", m_password}}).toJson(QJsonDocument::Compact);
    m_reply = m_network.post(request, body);
    QNetworkReply *reply = m_reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (!m_running)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        int retryAfter = 0;
        if (code >= 200 && code < 300) {
            requestTicket(true);
        } else if (retryable(reply, code, reply->readAll(), &retryAfter)) {
            // No answer from Hermes on the password itself, so nothing was refused: try again later.
            setStatus(Status::Unreachable, code ? QStringLiteral("HTTP %1 for the sign-in").arg(code) : reply->errorString());
            scheduleRetry(true, retryAfter);
        } else {
            // The gateway answered and said no. Posting the same password again
            // can only lock the account, so stop until someone changes it.
            m_running = false;
            setStatus(Status::SignInFailed, code == 401 || code == 403
                                                ? QStringLiteral("the gateway refused the username or password")
                                                : QStringLiteral("the gateway answered the sign-in with HTTP %1").arg(code));
        }
    });
}

void GatewayClient::requestTicket(bool freshSignIn) {
    setStatus(Status::Connecting);
    QNetworkRequest request(endpoint(QStringLiteral("/api/auth/ws-ticket")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(20000);
    m_reply = m_network.post(request, QByteArray("{}"));
    QNetworkReply *reply = m_reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, freshSignIn] {
        reply->deleteLater();
        if (!m_running)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code >= 200 && code < 300) {
            const QString ticket = QJsonDocument::fromJson(reply->readAll()).object().value("ticket").toString();
            if (ticket.isEmpty()) {
                m_running = false;
                setStatus(Status::SignInFailed, QStringLiteral("the gateway gave no socket ticket"));
                return;
            }
            openSocket(ticket);
        } else if (code == 401 || code == 403) {
            if (freshSignIn) {
                // Refused straight after a good sign-in: something is off, and
                // signing in again would only repeat it.
                m_running = false;
                setStatus(Status::SignInFailed, QStringLiteral("the gateway refused its own session"));
            } else {
                signIn(); // The session expired; one fresh sign-in.
            }
        } else {
            int retryAfter = 0;
            if (!retryable(reply, code, reply->readAll(), &retryAfter))
                m_reason = QStringLiteral("unavailable"); // an odd answer to a ticket checks no password either
            setStatus(Status::Unreachable, code ? QStringLiteral("HTTP %1 for a socket ticket").arg(code) : reply->errorString());
            scheduleRetry(false, retryAfter);
        }
    });
}

void GatewayClient::openSocket(const QString &ticket) {
    m_socket.open(QNetworkRequest(socketUrl(m_base, ticket)));
}

bool GatewayClient::retryable(QNetworkReply *reply, int code, const QByteArray &body, int *retryAfterMs) {
    *retryAfterMs = 0;
    if (code == 0) {
        switch (reply->error()) {
        case QNetworkReply::TimeoutError:
        case QNetworkReply::OperationCanceledError: m_reason = QStringLiteral("timeout"); break;
        case QNetworkReply::SslHandshakeFailedError: m_reason = QStringLiteral("tls"); break;
        default: m_reason = QStringLiteral("unreachable"); break;
        }
        return true;
    }
    if (code == 429) {
        m_reason = QStringLiteral("rate-limited");
        bool number = false;
        const int seconds = QString::fromLatin1(reply->rawHeader("Retry-After")).trimmed().toInt(&number);
        if (number && seconds > 0)
            *retryAfterMs = seconds * 1000;
        return true;
    }
    if (code == 400 && body.contains("Invalid Host header")) {
        m_reason = QStringLiteral("host-rejected"); // Hermes turning the address away, not the password
        return true;
    }
    if (code == 404 || code == 405) {
        m_reason = QStringLiteral("not-hermes"); // something answered at the address, but not Hermes
        return true;
    }
    if (code == 502 || code == 503 || code == 504) {
        m_reason = QStringLiteral("unavailable");
        return true;
    }
    return false;
}

void GatewayClient::scheduleRetry(bool needsSignIn, int retryAfterMs) {
    m_retryNeedsSignIn = needsSignIn;
    int rung = qMin(m_rung, int(m_ladder.size()) - 1);
    if (m_extraDial) {
        rung = m_lastRung; // a failed Try Again waits the rung it was on, and the ladder doesn't climb
        m_extraDial = false;
    } else {
        m_lastRung = rung;
        ++m_rung;
    }
    // A 429's Retry-After stretches the wait, up to two minutes, so the countdown never promises a
    // dial the gateway asked us not to make.
    const int wait = qMin(120000, qMax(m_ladder.at(rung), retryAfterMs));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_quietUntil = retryAfterMs > 0 ? now.addMSecs(qMin(retryAfterMs, 120000)) : QDateTime();
    m_nextRetry = now.addMSecs(wait);
    m_retry.start(wait);
    emit retryChanged();
}

void GatewayClient::send(const QJsonObject &frame) {
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(frame).toJson(QJsonDocument::Compact)));
}

int GatewayClient::call(const QString &method, const QJsonObject &params, Callback callback) {
    if (m_socket.state() != QAbstractSocket::ConnectedState) {
        if (callback)
            callback(QJsonValue(), QJsonObject{{"code", -1}, {"message", "not connected"}});
        return -1;
    }
    const int id = m_nextId++;
    if (callback)
        m_pending.insert(id, std::move(callback));
    send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}});
    return id;
}

void GatewayClient::respond(const QJsonValue &id, const QJsonObject &result) {
    if (m_socket.state() == QAbstractSocket::ConnectedState)
        send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
}

void GatewayClient::respondError(const QJsonValue &id, int code, const QString &message) {
    if (m_socket.state() == QAbstractSocket::ConnectedState)
        send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", message}}}});
}

void GatewayClient::failPending(const QString &message) {
    const auto pending = std::exchange(m_pending, {});
    for (const Callback &callback : pending)
        callback(QJsonValue(), QJsonObject{{"code", -1}, {"message", message}});
}

void GatewayClient::handleText(const QString &text) {
    const QJsonObject frame = QJsonDocument::fromJson(text.toUtf8()).object();
    if (frame.isEmpty())
        return;
    if (frame.contains("method")) {
        const QString method = frame.value("method").toString();
        const QJsonObject params = frame.value("params").toObject();
        if (method == QLatin1String("event")) {
            const QString type = params.value("type").toString();
            if (type == QLatin1String("gateway.ready") && m_status != Status::Connected) {
                call(QStringLiteral("client.capabilities"), QJsonObject{{"server_requests", true}});
                m_rung = 0;
                m_extraDial = false;
                m_reason.clear();
                setStatus(Status::Connected);
                emit ready();
            }
            emit event(type, params.value("session_id").toString(), params.value("payload").toObject());
        } else if (frame.contains("id")) {
            if (m_serverMethods.contains(method))
                emit serverRequest(frame.value("id"), method, params);
            else
                respondError(frame.value("id"), -32601, QStringLiteral("Lookout doesn't handle %1").arg(method));
        }
        return;
    }
    const QJsonValue id = frame.value("id");
    if (!id.isDouble())
        return;
    const Callback callback = m_pending.take(id.toInt());
    if (callback)
        callback(frame.value("result"), frame.value("error").toObject());
}
