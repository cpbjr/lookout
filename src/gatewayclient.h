// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>

class QHttpMultiPart;
#include <QUrlQuery>
#include <QWebSocket>
#include <functional>
#include <optional>

#include "nous.h"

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
    // A Sign in with Nous account instead of a password: requests carry its bearer, cookies stay off,
    // and the pair is renewed as HQ's spec 01, §7 says. Each rotated pair comes out of nousTokensChanged
    // before it is used, so it can be kept: the old refresh token is spent from then on.
    void setNousEndpoint(const QUrl &base, const NousTokens &tokens);
    bool usesNous() const { return m_nous.has_value(); }
    // Server requests the app answers itself; any other is declined at once.
    void setServerRequestMethods(const QSet<QString> &methods) { m_serverMethods = methods; }
    // Tests shorten the wait between tries: the ladder becomes first, doubling, up to max.
    void setRetryDelays(int firstMs, int maxMs);
    // Dials now instead of waiting out the countdown, without climbing the ladder: a failed try
    // waits the same rung again (HQ's spec 3x-offline, §3.7). Nothing inside a 429's Retry-After
    // window, or when no retry is waiting. True when it dialled.
    bool retryNow();

    void start();
    void stop();

    Status status() const { return m_status; }
    QString lastError() const { return m_lastError; }
    // Why the gateway can't be reached, for the offline screen: "timeout", "tls", "rate-limited",
    // "host-rejected", "not-hermes", "unavailable" or "unreachable". Empty once connected.
    QString reason() const { return m_reason; }
    // When the next try is due; invalid while a try is running, or when none is waiting.
    QDateTime nextRetry() const { return m_nextRetry; }
    QUrl base() const { return m_base; }
    // Counts the sockets that have come up, so an answer can be tied to the socket that carried it.
    int epoch() const { return m_epoch; }

    // Returns the request id, or -1 when not connected (the callback then runs at once with an error).
    // A timeoutMs above 0 answers with code -2, "timed out", if no answer comes in time.
    int call(const QString &method, const QJsonObject &params, Callback callback = {}, int timeoutMs = 0);
    // False, with nothing sent, while no socket is up.
    bool respond(const QJsonValue &id, const QJsonObject &result);
    // A REST read on the signed-in session, such as a chat's stored messages. The callback gets the
    // HTTP status (0 when the gateway could not be reached) and the body. Dropped, unanswered, by stop().
    using GetCallback = std::function<void(int status, const QByteArray &body)>;
    void get(const QString &path, const QUrlQuery &query, GetCallback callback);
    // A REST post of a JSON body on the signed-in session, answered the same way.
    void post(const QString &path, const QUrlQuery &query, const QJsonObject &body, GetCallback callback);
    // An upload (multipart/form-data), which the client takes and deletes when it's done.
    void upload(const QString &path, const QUrlQuery &query, QHttpMultiPart *body, GetCallback callback);
    // A request of another verb, such as DELETE, with a JSON body.
    void send(const QByteArray &verb, const QString &path, const QUrlQuery &query, const QJsonObject &body, GetCallback callback);
    // A download of at most `limit` bytes; past that it stops, and answers 413 with nothing.
    void download(const QString &path, const QUrlQuery &query, qint64 limit, GetCallback callback);
    void respondError(const QJsonValue &id, int code, const QString &message);

    static QUrl socketUrl(const QUrl &base, const QString &ticket);
    // A plain-http gateway on a Tailscale address (100.64.0.0/10, fd7a:115c:a1e0::/48, or a *.ts.net
    // name) is reached only through Tailscale, so nothing is sent toward it while Tailscale is off
    // (HQ's spec 01, §2.5). HTTPS gateways are never held back.
    static bool tailnetOnly(const QUrl &url);
    // Tailscale is up when some interface other than loopback holds a tailnet address.
    static bool tailscaleUp();
    // For tests: how Tailscale's state is read.
    void setTailscaleProbe(std::function<bool()> probe) { m_tailscaleUp = std::move(probe); }

signals:
    void statusChanged(GatewayClient::Status status);
    void ready();
    void retryChanged();
    void nousTokensChanged(const NousTokens &tokens);
    void event(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void serverRequest(const QJsonValue &id, const QString &method, const QJsonObject &params);

private:
    void setStatus(Status status, const QString &error = {});
    void signIn();
    void postPassword(const QString &provider);
    void requestTicket(bool freshSignIn);
    void openSocket(const QString &ticket);
    void scheduleRetry(bool needsSignIn, int retryAfterMs = 0);
    void dial();
    // False, with a retry waiting, when nothing may go toward the gateway now (Tailscale is off).
    bool admitted(bool needsSignIn);
    void checkNousSession(bool renewed);
    // One renewal at a time; each caller hears whether it worked.
    void renewNous(std::function<void(bool ok)> then);
    void authorize(QNetworkRequest &request) const;
    // Sorts a failed sign-in or ticket request: true when it is worth trying again (the gateway, or
    // something on the way, didn't check the password), with m_reason set.
    bool retryable(QNetworkReply *reply, int code, const QByteArray &body, int *retryAfterMs);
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
    // HQ's retry ladder in milliseconds, the last rung repeating (spec 3x-offline, §3.6).
    QList<int> m_ladder{3000, 6000, 12000, 24000, 30000};
    int m_rung = 0;       // the next rung to wait
    int m_lastRung = 0;   // the rung the last wait used, which a failed Try Again repeats
    bool m_extraDial = false;
    QDateTime m_nextRetry;
    QDateTime m_quietUntil; // a 429's Retry-After: no dial before this
    QString m_reason;
    std::optional<NousTokens> m_nous;
    bool m_renewing = false;
    QList<std::function<void(bool)>> m_afterRenewal;
    bool m_declinesNotShown = false; // from client.capabilities: whether a 4404 decline is counted
    std::function<bool()> m_tailscaleUp = &GatewayClient::tailscaleUp;
    int m_nextId = 1;
    int m_epoch = 0;
    QHash<int, Callback> m_pending;
    QHash<int, QTimer *> m_deadlines;
    QSet<QString> m_serverMethods;
};
