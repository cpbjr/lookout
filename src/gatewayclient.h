// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QWebSocket>
#include <functional>

class QNetworkReply;

// One connection to one Hermes gateway: sign in with a password, trade the
// session cookie for a socket ticket, then speak Hermes' JSON-RPC over the
// socket. A refused password stops it for good (it never posts the password
// again on its own); a gateway that can't be reached is tried again, waiting
// longer each time.
class GatewayClient : public QObject {
    Q_OBJECT

public:
    enum class Status { Disconnected, SigningIn, Connecting, Connected, SignInFailed, Unreachable };
    Q_ENUM(Status)

    // The result, or an error object with code and message when the call failed.
    using Callback = std::function<void(const QJsonValue &result, const QJsonObject &error)>;

    explicit GatewayClient(QObject *parent = nullptr);
    ~GatewayClient() override;

    void setEndpoint(const QUrl &base, const QString &username, const QString &password);
    // Server requests the app answers itself; any other is declined at once.
    void setServerRequestMethods(const QSet<QString> &methods) { m_serverMethods = methods; }
    // Tests shorten the wait between tries.
    void setRetryDelays(int firstMs, int maxMs);

    void start();
    void stop();

    Status status() const { return m_status; }
    QString lastError() const { return m_lastError; }
    QUrl base() const { return m_base; }

    // Returns the request id, or -1 when not connected (the callback then runs at once with an error).
    int call(const QString &method, const QJsonObject &params, Callback callback = {});
    void respond(const QJsonValue &id, const QJsonObject &result);
    // A REST read on the signed-in session, such as a chat's stored messages. The callback gets the
    // HTTP status (0 when the gateway could not be reached) and the body. Dropped, unanswered, by stop().
    using GetCallback = std::function<void(int status, const QByteArray &body)>;
    void get(const QString &path, const QUrlQuery &query, GetCallback callback);
    void respondError(const QJsonValue &id, int code, const QString &message);

    static QUrl socketUrl(const QUrl &base, const QString &ticket);

signals:
    void statusChanged(GatewayClient::Status status);
    void ready();
    void event(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void serverRequest(const QJsonValue &id, const QString &method, const QJsonObject &params);

private:
    void setStatus(Status status, const QString &error = {});
    void signIn();
    void requestTicket(bool freshSignIn);
    void openSocket(const QString &ticket);
    void scheduleRetry(bool needsSignIn);
    void handleText(const QString &text);
    void failPending(const QString &message);
    void send(const QJsonObject &frame);
    QUrl endpoint(const QString &path) const;

    QNetworkAccessManager m_network;
    QWebSocket m_socket;
    QPointer<QNetworkReply> m_reply;
    QList<QPointer<QNetworkReply>> m_reads;
    QTimer m_retry;
    QUrl m_base;
    QString m_username;
    QString m_password;
    Status m_status = Status::Disconnected;
    QString m_lastError;
    bool m_running = false;
    bool m_retryNeedsSignIn = true;
    int m_firstDelay = 1000;
    int m_maxDelay = 60000;
    int m_delay = 1000;
    int m_nextId = 1;
    QHash<int, Callback> m_pending;
    QSet<QString> m_serverMethods;
};
