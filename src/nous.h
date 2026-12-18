// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>
#include <optional>

// A Sign in with Nous session (HQ's spec 01, §6-7): a short-lived access token sent as a bearer, and a
// refresh token that rotates on every use. A spent refresh token presented again ends the session, so
// a rotated pair is kept the moment it arrives. Times are seconds since the epoch.
struct NousTokens {
    QString access;
    QString refresh;
    QString userId;
    qint64 expiresAt = 0;
    qint64 obtainedAt = 0;

    bool valid() const { return !access.isEmpty() && !refresh.isEmpty() && !userId.isEmpty(); }
    // Renew before a request when due: in the last minute of the token's life, or after half of it
    // when it lives under two minutes; never when the lifetime is unknown, where a 401 renews instead.
    bool needsRenewal(qint64 now) const;

    // How the keyring keeps it.
    QByteArray toJson() const;
    static std::optional<NousTokens> fromJson(const QByteArray &json);
    // The gateway's answer to a code exchange or a renewal, when it is one.
    static std::optional<NousTokens> fromAnswer(const QJsonObject &answer, qint64 now);
};

// Sign in with Nous, the RFC 8252 way: a loopback listener on 127.0.0.1 for the redirect, PKCE, and
// the gateway's own /auth/native endpoints. Lookout never sees the Nous password, and never talks to
// Portal itself: the browser does, and the gateway trades its one-time code for tokens.
class NousSignIn : public QObject {
    Q_OBJECT

public:
    explicit NousSignIn(QObject *parent = nullptr);
    ~NousSignIn() override;

    // How long the browser gets to come back (HQ waits 600 seconds).
    void setTimeout(int milliseconds) { m_timeout.setInterval(milliseconds); }
    void start(const QUrl &gateway);
    void cancel();

    // The PKCE pieces, base64url without padding, for tests.
    static QByteArray challengeFor(const QByteArray &verifier);

signals:
    // Open this in the browser: the gateway's authorize page, which sends you on to Nous Portal.
    void openBrowser(const QUrl &url);
    void finished(const NousTokens &tokens);
    // code: "not-hermes", "nous-unavailable", "nous-failed", "cancelled", "timeout", "gateway-error"
    void failed(const QString &code, const QString &message);

private:
    void listen();
    void onConnection();
    void settle(const QString &code, const QString &error, const QString &state);
    void exchange(const QString &code);
    void fail(const QString &code, const QString &message);
    void stopListening();
    QUrl endpoint(const QString &path) const;

    QNetworkAccessManager m_network;
    QTcpServer m_listener;
    QTimer m_timeout;
    QUrl m_gateway;
    QByteArray m_verifier;
    QByteArray m_state;
    QString m_redirect;
    int m_connections = 0;
    bool m_done = false;
};
