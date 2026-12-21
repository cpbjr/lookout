// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>

class GatewayClient;

// Webhooks, under Settings (HQ's spec 3x-morepages §13): the gateway's webhook receiver and its subscriptions, each
// switched on or off, copied, deleted, or made, with its secret shown once.
namespace Webhooks {

// "log" → "Log", "github_comment" → "GitHub Comment".
QString deliverLabel(const QString &deliver);
// The chat platforms, which also need a chat to deliver to.
bool needsChat(const QString &deliver);
// What New Webhook sends: lists split on commas, trimmed, empties dropped; a key with nothing in it isn't sent.
QJsonObject payload(const QString &name, const QString &description, const QString &events, const QString &skills,
                    const QString &deliver, const QString &chatId, bool payloadOnly, const QString &prompt);

} // namespace Webhooks

class WebhooksPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool receiverOn READ receiverOn NOTIFY changed)
    Q_PROPERTY(bool turningOn READ turningOn NOTIFY changed)
    Q_PROPERTY(bool needsRestart READ needsRestart NOTIFY changed)
    // [{name, line, description, on, url}]
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool creating READ creating NOTIFY createdChanged)
    Q_PROPERTY(QString createError READ createError NOTIFY createdChanged)
    // The new webhook's address and its secret, shown once and held only until Done.
    Q_PROPERTY(QString createdUrl READ createdUrl NOTIFY createdChanged)
    Q_PROPERTY(QString createdSecret READ createdSecret NOTIFY createdChanged)

public:
    explicit WebhooksPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }

    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool receiverOn() const { return m_receiverOn; }
    bool turningOn() const { return m_turningOn; }
    bool needsRestart() const { return m_needsRestart; }
    QVariantList rows() const;
    bool creating() const { return m_creating; }
    QString createError() const { return m_createError; }
    QString createdUrl() const { return m_createdUrl; }
    QString createdSecret() const { return m_createdSecret; }

    Q_INVOKABLE void load();
    Q_INVOKABLE void turnOn();
    Q_INVOKABLE void setOn(const QString &name, bool on);
    Q_INVOKABLE void remove(const QString &name);
    Q_INVOKABLE void create(const QString &name, const QString &description, const QString &events, const QString &skills,
                            const QString &deliver, const QString &chatId, bool payloadOnly, const QString &prompt);
    // Done on the created sheet: the secret is forgotten.
    Q_INVOKABLE void forgetCreated();
    Q_INVOKABLE void copy(const QString &text) const;
    Q_INVOKABLE QString deliverLabel(const QString &deliver) const { return Webhooks::deliverLabel(deliver); }
    Q_INVOKABLE bool needsChat(const QString &deliver) const { return Webhooks::needsChat(deliver); }

signals:
    void changed();
    void createdChanged();
    void notice(const QString &text);

private:
    struct Hook {
        QString name;
        QString description;
        QStringList events;
        QString deliver;
        QString url;
        bool on = true;
    };
    QPointer<GatewayClient> m_client;
    bool m_loaded = false;
    QString m_error;
    bool m_receiverOn = false;
    bool m_turningOn = false;
    bool m_needsRestart = false;
    QList<Hook> m_hooks;
    bool m_creating = false;
    QString m_createError;
    QString m_createdUrl;
    QString m_createdSecret;
};
