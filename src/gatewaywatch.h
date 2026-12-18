// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

#include "gatewayclient.h"

struct GatewayConfig;

// A saved gateway that isn't the one in the window, kept connected so its approvals still reach you.
// It signs in, binds its bot's chat as the window would (Hermes sends a chat's approvals to the
// clients attached to it), and passes on approvals, questions and prompts, and their withdrawals. It sends no messages.
class GatewayWatch : public QObject {
    Q_OBJECT

public:
    // secret: the password, or a Nous account's tokens as the keyring keeps them.
    GatewayWatch(const GatewayConfig &config, const QString &secret, QObject *parent = nullptr);

    QString name() const { return m_name; }
    QString profile() const { return m_profile; }
    // The bound chat's runtime id, once resumed.
    QString sessionId() const { return m_sessionId; }
    GatewayClient &client() { return m_client; }

signals:
    // Bound and listening: the time to ask for approvals that are already waiting.
    void attached();
    // The resume's result, which names the requests still waiting on an answer (open_requests).
    void resumed(const QJsonObject &result);

private:
    void onReady();

    QString m_name;
    QString m_profile = QStringLiteral("default");
    QString m_sessionId;
    GatewayClient m_client;
};
