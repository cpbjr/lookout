// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "nous.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QUrlQuery>

namespace {

QByteArray base64url(const QByteArray &bytes) {
    return bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QByteArray randomBytes(int count) {
    QByteArray bytes(count, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()), count / 4);
    return bytes;
}

// Compares without stopping at the first difference, so the time taken says nothing about the state.
bool sameInConstantTime(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size())
        return false;
    unsigned char difference = 0;
    for (int i = 0; i < a.size(); ++i)
        difference |= static_cast<unsigned char>(a[i] ^ b[i]);
    return difference == 0;
}

const char SignedInPage[] =
    "<!doctype html><meta charset=utf-8><title>Signed in</title>"
    "<body style=\"font-family:sans-serif;text-align:center;margin-top:20vh\">"
    "<h1>&#10003; Signed in</h1><p>Go back to Lookout to finish connecting. You can close this tab.</p>";

} // namespace

// NousTokens

bool NousTokens::needsRenewal(qint64 now) const {
    if (obtainedAt <= 0)
        return expiresAt > 0 && expiresAt - now < 60;
    const qint64 lifetime = expiresAt - obtainedAt;
    if (expiresAt <= 0 || lifetime <= 0)
        return false;
    return now >= obtainedAt + qMax(lifetime - 60, lifetime / 2);
}

QByteArray NousTokens::toJson() const {
    return QJsonDocument(QJsonObject{{"access_token", access}, {"refresh_token", refresh}, {"user_id", userId},
                                     {"expires_at", expiresAt}, {"obtained_at", obtainedAt}})
        .toJson(QJsonDocument::Compact);
}

std::optional<NousTokens> NousTokens::fromJson(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    NousTokens tokens;
    tokens.access = object.value("access_token").toString();
    tokens.refresh = object.value("refresh_token").toString();
    tokens.userId = object.value("user_id").toString();
    tokens.expiresAt = object.value("expires_at").toInteger();
    tokens.obtainedAt = object.value("obtained_at").toInteger();
    if (!tokens.valid())
        return std::nullopt;
    return tokens;
}

std::optional<NousTokens> NousTokens::fromAnswer(const QJsonObject &answer, qint64 now) {
    NousTokens tokens;
    tokens.access = answer.value("access_token").toString();
    tokens.refresh = answer.value("refresh_token").toString();
    const QJsonValue user = answer.value("user_id");
    tokens.userId = user.isDouble() ? QString::number(user.toInteger()) : user.toString();
    tokens.expiresAt = answer.value("expires_at").toInteger();
    tokens.obtainedAt = now;
    if (answer.value("provider").toString() != QLatin1String("nous") || !tokens.valid())
        return std::nullopt;
    return tokens;
}

// NousSignIn

NousSignIn::NousSignIn(QObject *parent) : QObject(parent) {
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(600 * 1000);
    connect(&m_timeout, &QTimer::timeout, this,
            [this] { fail(QStringLiteral("timeout"), QStringLiteral("the browser didn't come back from Nous in time")); });
    connect(&m_listener, &QTcpServer::newConnection, this, &NousSignIn::onConnection);
}

NousSignIn::~NousSignIn() {
    stopListening();
}

QByteArray NousSignIn::challengeFor(const QByteArray &verifier) {
    return base64url(QCryptographicHash::hash(verifier, QCryptographicHash::Sha256));
}

QUrl NousSignIn::endpoint(const QString &path) const {
    QUrl url = m_gateway;
    QString prefix = url.path();
    while (prefix.endsWith('/'))
        prefix.chop(1);
    url.setPath(prefix + path);
    url.setQuery(QString());
    url.setFragment(QString());
    return url;
}

void NousSignIn::start(const QUrl &gateway) {
    m_gateway = gateway;
    m_done = false;
    // First the public status: is it Hermes, and does it offer Sign in with Nous?
    QNetworkRequest request(endpoint(QStringLiteral("/api/status")));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(5000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QJsonObject status = QJsonDocument::fromJson(reply->readAll()).object();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code != 200 || !status.value("auth_providers").isArray()) {
            fail(QStringLiteral("not-hermes"), code ? QStringLiteral("the address answered, but not as Hermes")
                                                    : reply->errorString());
            return;
        }
        const bool nous = status.value("auth_providers").toArray().contains(QStringLiteral("nous"))
                       && status.value("auth_flows").toArray().contains(QStringLiteral("native_pkce"));
        if (!nous) {
            fail(QStringLiteral("nous-unavailable"), QStringLiteral("this gateway doesn't offer Sign in with Nous"));
            return;
        }
        listen();
    });
}

void NousSignIn::listen() {
    // IPv4 loopback only, on a port the system picks, waiting before the browser opens.
    if (!m_listener.listen(QHostAddress::LocalHost, 0)) {
        fail(QStringLiteral("nous-failed"), m_listener.errorString());
        return;
    }
    m_redirect = QStringLiteral("http://127.0.0.1:%1/callback").arg(m_listener.serverPort());
    m_verifier = base64url(randomBytes(64)); // 86 characters
    m_state = base64url(randomBytes(32));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("provider"), QStringLiteral("nous"));
    query.addQueryItem(QStringLiteral("code_challenge"), QString::fromLatin1(challengeFor(m_verifier)));
    query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    query.addQueryItem(QStringLiteral("redirect_uri"), m_redirect);
    query.addQueryItem(QStringLiteral("state"), QString::fromLatin1(m_state));
    QUrl authorize = endpoint(QStringLiteral("/auth/native/authorize"));
    authorize.setQuery(query.query(QUrl::FullyEncoded).replace(QLatin1Char('+'), QLatin1String("%2B")), QUrl::StrictMode);
    m_timeout.start();
    emit openBrowser(authorize);
}

void NousSignIn::onConnection() {
    while (QTcpSocket *socket = m_listener.nextPendingConnection()) {
        // A few connections at most (the browser may also ask for an icon), each with ten seconds to
        // send its request, and each answered with the same page.
        if (++m_connections > 4 || m_done) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        auto *deadline = new QTimer(socket);
        deadline->setSingleShot(true);
        connect(deadline, &QTimer::timeout, socket, &QTcpSocket::abort);
        deadline->start(10000);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            QByteArray head = socket->property("head").toByteArray() + socket->readAll();
            socket->setProperty("head", head);
            if (head.size() > 8192) {
                socket->abort();
                return;
            }
            if (!head.contains("\r\n\r\n"))
                return;
            const QList<QByteArray> line = head.left(head.indexOf("\r\n")).split(' ');
            const QByteArray body(SignedInPage);
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
                          "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
            if (line.size() < 2 || line.at(0) != "GET")
                return;
            const QUrl target(QString::fromLatin1(line.at(1)));
            const QUrlQuery query(target);
            if (target.path() == QLatin1String("/callback")
                && (query.hasQueryItem(QStringLiteral("code")) || query.hasQueryItem(QStringLiteral("error"))))
                settle(query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded),
                       query.queryItemValue(QStringLiteral("error"), QUrl::FullyDecoded),
                       query.queryItemValue(QStringLiteral("state"), QUrl::FullyDecoded));
        });
    }
}

void NousSignIn::settle(const QString &code, const QString &error, const QString &state) {
    if (m_done)
        return;
    stopListening();
    if (!sameInConstantTime(state.toLatin1(), m_state)) {
        fail(QStringLiteral("nous-failed"), QStringLiteral("the sign-in came back for another request"));
        return;
    }
    if (!error.isEmpty() || code.isEmpty()) {
        fail(error == QLatin1String("access_denied") ? QStringLiteral("cancelled") : QStringLiteral("nous-failed"),
             error.isEmpty() ? QStringLiteral("Nous sent no code") : QStringLiteral("Nous answered %1").arg(error));
        return;
    }
    exchange(code);
}

void NousSignIn::exchange(const QString &code) {
    QNetworkRequest request(endpoint(QStringLiteral("/auth/native/token")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(15000);
    const QByteArray body =
        QJsonDocument(QJsonObject{{"code", code}, {"code_verifier", QString::fromLatin1(m_verifier)}}).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_network.post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        if (status == 200) {
            if (const auto tokens = NousTokens::fromAnswer(answer, QDateTime::currentSecsSinceEpoch())) {
                m_done = true;
                m_verifier.clear();
                emit finished(*tokens);
                return;
            }
            fail(QStringLiteral("gateway-error"), QStringLiteral("the gateway's answer held no Nous session"));
        } else if (status == 400 || status == 401 || status == 403) {
            fail(QStringLiteral("nous-failed"), answer.value("detail").toString(QStringLiteral("the gateway refused the sign-in")));
        } else {
            fail(QStringLiteral("gateway-error"), status ? QStringLiteral("HTTP %1 for the sign-in").arg(status) : reply->errorString());
        }
    });
}

void NousSignIn::cancel() {
    fail(QStringLiteral("cancelled"), QStringLiteral("the sign-in was cancelled"));
}

void NousSignIn::fail(const QString &code, const QString &message) {
    if (m_done)
        return;
    m_done = true;
    stopListening();
    m_verifier.clear();
    emit failed(code, message);
}

void NousSignIn::stopListening() {
    m_timeout.stop();
    if (m_listener.isListening())
        m_listener.close();
}
