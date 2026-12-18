// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gatewaywatch.h"

#include <QJsonArray>

#include "backend.h"

GatewayWatch::GatewayWatch(const GatewayConfig &config, const QString &secret, QObject *parent)
    : QObject(parent), m_name(config.name) {
    m_client.setServerRequestMethods({QStringLiteral("approval"), QStringLiteral("clarify"), QStringLiteral("sudo"),
                                      QStringLiteral("secret"), QStringLiteral("vault.unlock_prompt"),
                                      QStringLiteral("vault.save_login"), QStringLiteral("vault.code")});
    if (config.kind == QLatin1String("nous")) {
        if (const auto tokens = NousTokens::fromJson(secret.toUtf8()))
            m_client.setNousEndpoint(config.url, *tokens);
    } else {
        m_client.setEndpoint(config.url, config.username, secret);
    }
    connect(&m_client, &GatewayClient::ready, this, &GatewayWatch::onReady);
    m_client.start();
}

void GatewayWatch::onReady() {
    m_client.call(QStringLiteral("profiles.list"), {}, [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        const QJsonObject list = result.toObject();
        const QString active = list.value("active").toString();
        QJsonObject chosen;
        for (const QJsonValue &value : list.value("profiles").toArray()) {
            const QJsonObject profile = value.toObject();
            if (chosen.isEmpty() || profile.value("name").toString() == active || profile.value("is_active").toBool())
                chosen = profile;
        }
        if (chosen.isEmpty())
            return;
        m_profile = chosen.value("name").toString(QStringLiteral("default"));
        QJsonObject params{{"profile", m_profile}, {"cols", 96}, {"source", "desktop"},
                           {"defer_history", true}, {"omit_messages", true}};
        const QString stored = chosen.value("canonical_session").toObject().value("id").toString();
        if (!stored.isEmpty())
            params.insert("session_id", stored);
        m_client.call(QStringLiteral("session.resume"), params, [this](const QJsonValue &result, const QJsonObject &error) {
            if (error.isEmpty()) {
                m_sessionId = result.toObject().value("session_id").toString();
                emit resumed(result.toObject());
            }
            emit attached();
        });
    });
}
