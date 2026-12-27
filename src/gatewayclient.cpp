// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gatewayclient.h"

#include <QHostAddress>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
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
    m_nous.reset();
}

void GatewayClient::setNousEndpoint(const QUrl &base, const NousTokens &tokens) {
    m_base = base;
    m_username = QStringLiteral("nous:") + tokens.userId;
    m_password.clear();
    m_nous = tokens;
}

void GatewayClient::authorize(QNetworkRequest &request) const {
    if (!m_nous)
        return;
    request.setRawHeader("Authorization", "Bearer " + m_nous->access.toUtf8());
    // A Nous account is the bearer alone; no cookie goes with it, and none is kept.
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
}

void GatewayClient::renewNous(std::function<void(bool ok)> then) {
    m_afterRenewal.append(std::move(then));
    if (m_renewing)
        return;
    m_renewing = true;
    QNetworkRequest request(endpoint(QStringLiteral("/auth/native/refresh")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(15000);
    const QByteArray body = QJsonDocument(QJsonObject{{"refresh_token", m_nous->refresh}, {"provider", "nous"}})
                                .toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_network.post(request, body);
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        m_renewing = false;
        const auto callers = std::exchange(m_afterRenewal, {});
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        bool ok = false;
        if (code == 200) {
            const auto tokens = NousTokens::fromAnswer(answer, QDateTime::currentSecsSinceEpoch());
            // Never take on another account's session.
            if (tokens && tokens->userId == m_nous->userId) {
                m_nous = *tokens;
                emit nousTokensChanged(*m_nous); // kept before it is used
                ok = true;
            } else {
                m_running = false;
                setStatus(Status::SignInFailed, QStringLiteral("the gateway answered the renewal for another account"));
            }
        } else if (code == 400 || code == 401 || code == 403) {
            // The session is over: the refresh token expired, or was refused. Only a new sign-in helps.
            m_running = false;
            setStatus(Status::SignInFailed, QStringLiteral("the Nous sign-in has ended; sign in with Nous again"));
        } else {
            int retryAfter = 0;
            if (!retryable(reply, code, {}, &retryAfter))
                m_reason = QStringLiteral("unavailable");
            if (m_running) {
                setStatus(Status::Unreachable, code ? QStringLiteral("HTTP %1 renewing the Nous sign-in").arg(code)
                                                    : reply->errorString());
                scheduleRetry(true, retryAfter);
            }
        }
        for (const auto &caller : callers)
            caller(ok);
    });
}

// A Nous account's sign-in: renew when due, then ask who we are with the bearer. A 401 renews once.
void GatewayClient::checkNousSession(bool renewed) {
    setStatus(Status::SigningIn);
    if (!renewed && m_nous->needsRenewal(QDateTime::currentSecsSinceEpoch())) {
        renewNous([this](bool ok) {
            if (ok && m_running)
                checkNousSession(true);
        });
        return;
    }
    QNetworkRequest request(endpoint(QStringLiteral("/api/auth/me")));
    authorize(request);
    request.setTransferTimeout(20000);
    m_reply = m_network.get(request);
    QNetworkReply *reply = m_reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, renewed] {
        reply->deleteLater();
        if (!m_running)
            return;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        int retryAfter = 0;
        if (code >= 200 && code < 300) {
            requestTicket(true);
        } else if ((code == 401 || code == 403) && !renewed) {
            renewNous([this](bool ok) {
                if (ok && m_running)
                    checkNousSession(true);
            });
        } else if (code == 401 || code == 403) {
            m_running = false;
            setStatus(Status::SignInFailed, QStringLiteral("the gateway refused the Nous sign-in"));
        } else if (retryable(reply, code, reply->readAll(), &retryAfter)) {
            setStatus(Status::Unreachable, code ? QStringLiteral("HTTP %1 checking the Nous sign-in").arg(code) : reply->errorString());
            scheduleRetry(true, retryAfter);
        } else {
            m_running = false;
            setStatus(Status::SignInFailed, QStringLiteral("the gateway answered the Nous sign-in with HTTP %1").arg(code));
        }
    });
}

void GatewayClient::setRetryDelays(int firstMs, int maxMs) {
    m_ladder.clear();
    for (int wait = firstMs; m_ladder.size() < 5; wait *= 2)
        m_ladder.append(qMin(wait, maxMs));
}

bool GatewayClient::tailnetOnly(const QUrl &url) {
    if (url.scheme() != QLatin1String("http"))
        return false;
    const QString host = url.host().toLower();
    if (host.endsWith(QLatin1String(".ts.net")))
        return true;
    const QHostAddress address(host);
    return address.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10)
        || address.isInSubnet(QHostAddress(QStringLiteral("fd7a:115c:a1e0::")), 48);
}

bool GatewayClient::tailscaleUp() {
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        if (!(interface.flags() & QNetworkInterface::IsUp) || (interface.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries())
            if (entry.ip().isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10)
                || entry.ip().isInSubnet(QHostAddress(QStringLiteral("fd7a:115c:a1e0::")), 48))
                return true;
    }
    return false;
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
    QNetworkRequest request(url);
    authorize(request);
    QNetworkReply *reply = m_network.get(request);
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(status, reply->readAll());
    });
}

void GatewayClient::post(const QString &path, const QUrlQuery &query, const QJsonObject &body, GetCallback callback) {
    QUrl url = endpoint(path);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    authorize(request);
    QNetworkReply *reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(status, reply->readAll());
    });
}

void GatewayClient::upload(const QString &path, const QUrlQuery &query, QHttpMultiPart *body, GetCallback callback) {
    QUrl url = endpoint(path);
    url.setQuery(query);
    QNetworkRequest request(url);
    authorize(request);
    QNetworkReply *reply = m_network.post(request, body);
    body->setParent(reply);
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(status, reply->readAll());
    });
}

void GatewayClient::send(const QByteArray &verb, const QString &path, const QUrlQuery &query, const QJsonObject &body,
                         GetCallback callback) {
    QUrl url = endpoint(path);
    url.setQuery(query);
    QNetworkRequest request(url);
    // A request with nothing to say sends no body at all: a stray "{}" on a kept-alive connection would be read
    // as the start of the next request.
    QByteArray payload;
    if (!body.isEmpty()) {
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    }
    authorize(request);
    QNetworkReply *reply = m_network.sendCustomRequest(request, verb, payload);
    m_reads.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(status, reply->readAll());
    });
}

void GatewayClient::download(const QString &path, const QUrlQuery &query, qint64 limit, GetCallback callback) {
    QUrl url = endpoint(path);
    url.setQuery(query);
    QNetworkRequest request(url);
    authorize(request);
    QNetworkReply *reply = m_network.get(request);
    m_reads.append(reply);
    auto *tooBig = new bool(false);
    connect(reply, &QNetworkReply::downloadProgress, this, [reply, limit, tooBig](qint64 received, qint64 total) {
        if (!*tooBig && (received > limit || total > limit)) {
            *tooBig = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, tooBig, callback = std::move(callback)] {
        m_reads.removeAll(reply);
        reply->deleteLater();
        const bool over = *tooBig;
        delete tooBig;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (callback)
            callback(over ? 413 : status, over ? QByteArray() : reply->readAll());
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

bool GatewayClient::admitted(bool needsSignIn) {
    if (!tailnetOnly(m_base) || m_tailscaleUp())
        return true;
    m_reason = QStringLiteral("tailscale-off");
    setStatus(Status::Unreachable, QStringLiteral("Tailscale is off, and the gateway is only reached through it"));
    scheduleRetry(needsSignIn);
    return false;
}

void GatewayClient::signIn() {
    if (!admitted(true))
        return;
    if (m_nous) {
        checkNousSession(false);
        return;
    }
    setStatus(Status::SigningIn);
    // Hermes names the password provider alongside the password ("basic" on the gateway it ships), and
    // refuses a sign-in that leaves it out (422). Ask which one it is; a gateway with no such list is
    // older, and takes the password on its own.
    QNetworkRequest ask(endpoint(QStringLiteral("/api/auth/providers")));
    ask.setTransferTimeout(10000);
    m_reply = m_network.get(ask);
    QNetworkReply *list = m_reply;
    connect(list, &QNetworkReply::finished, this, [this, list] {
        list->deleteLater();
        if (!m_running)
            return;
        QString provider;
        if (list->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() / 100 == 2) {
            const QJsonArray providers = QJsonDocument::fromJson(list->readAll()).object().value("providers").toArray();
            for (const QJsonValue &value : providers) {
                if (value.toObject().value("supports_password").toBool()) {
                    provider = value.toObject().value("name").toString();
                    break;
                }
            }
        }
        postPassword(provider);
    });
}

void GatewayClient::postPassword(const QString &provider) {
    QNetworkRequest request(endpoint(QStringLiteral("/auth/password-login")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(20000);
    QJsonObject body{{"username", m_username}, {"password", m_password}};
    if (!provider.isEmpty())
        body.insert(QStringLiteral("provider"), provider);
    m_reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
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
    if (!admitted(false))
        return;
    setStatus(Status::Connecting);
    QNetworkRequest request(endpoint(QStringLiteral("/api/auth/ws-ticket")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    authorize(request);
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

int GatewayClient::call(const QString &method, const QJsonObject &params, Callback callback, int timeoutMs) {
    if (m_socket.state() != QAbstractSocket::ConnectedState) {
        if (callback)
            callback(QJsonValue(), QJsonObject{{"code", -1}, {"message", "not connected"}});
        return -1;
    }
    const int id = m_nextId++;
    if (callback)
        m_pending.insert(id, std::move(callback));
    if (timeoutMs > 0) {
        auto *timer = new QTimer(this);
        timer->setSingleShot(true);
        m_deadlines.insert(id, timer);
        connect(timer, &QTimer::timeout, this, [this, id] {
            if (QTimer *deadline = m_deadlines.take(id))
                deadline->deleteLater();
            if (const Callback callback = m_pending.take(id))
                callback(QJsonValue(), QJsonObject{{"code", -2}, {"message", "timed out"}});
        });
        timer->start(timeoutMs);
    }
    send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}});
    return id;
}

bool GatewayClient::respond(const QJsonValue &id, const QJsonObject &result) {
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return false;
    send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
    return true;
}

void GatewayClient::respondError(const QJsonValue &id, int code, const QString &message) {
    if (m_socket.state() == QAbstractSocket::ConnectedState)
        send(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", message}}}});
}

void GatewayClient::failPending(const QString &message) {
    for (QTimer *deadline : std::exchange(m_deadlines, {}))
        if (deadline) {
            deadline->stop();
            deadline->deleteLater();
        }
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
                m_declinesNotShown = false; // the mark belongs to this socket
                ++m_epoch;
                call(QStringLiteral("client.capabilities"), QJsonObject{{"server_requests", true}},
                     [this](const QJsonValue &result, const QJsonObject &) {
                         m_declinesNotShown = result.toObject().value("declines_not_shown").toBool();
                     });
                m_rung = 0;
                m_extraDial = false;
                m_reason.clear();
                setStatus(Status::Connected);
                emit ready();
            }
            emit event(type, params.value("session_id").toString(), params.value("payload").toObject());
        } else if (frame.contains("id")) {
            // The first answer settles a request for every client attached, the desktop's and the phone's
            // too, and any error but 4404 counts as an answer (HQ's spec 1x-questions, §2.7). So a request
            // Lookout shows goes up, one for a window's pane Lookout hasn't got is declined with 4404 only
            // when the gateway says such declines are counted, and only one nobody shows is refused.
            static const QSet<QString> panes{"terminal.read", "preview.read", "window.read", "preview.act", "tour"};
            if (m_serverMethods.contains(method))
                emit serverRequest(frame.value("id"), method, params);
            else if (panes.contains(method)) {
                if (m_declinesNotShown)
                    respondError(frame.value("id"), 4404, QStringLiteral("This window is not showing the session."));
            } else
                respondError(frame.value("id"), -32601, QStringLiteral("no handler for server request: %1").arg(method));
        }
        return;
    }
    const QJsonValue id = frame.value("id");
    if (!id.isDouble())
        return;
    if (QTimer *deadline = m_deadlines.take(id.toInt())) {
        deadline->stop();
        deadline->deleteLater();
    }
    const Callback callback = m_pending.take(id.toInt());
    if (callback)
        callback(frame.value("result"), frame.value("error").toObject());
}
