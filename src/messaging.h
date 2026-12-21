// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>

class GatewayClient;

// Messaging, under Settings (HQ's spec 3x-morepages §12): the apps a bot can be messaged through, such as Telegram,
// each with its switch, its keys, a test, and who may message the bot there.
namespace Messaging {

// What a platform's row says, and its colour: "ok" (green), "error" (red), or "muted".
struct Status {
    QString words;
    QString kind;
};
Status statusOf(const QJsonObject &platform);
// "?profile=" for a bot other than the default one.
QString scoped(const QString &path, const QString &profile);

} // namespace Messaging

class MessagingPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // [{id, name, status, statusKind}]
    Q_PROPERTY(QVariantList platforms READ platforms NOTIFY changed)
    // The platform open: "" for the list.
    Q_PROPERTY(QString selected READ selected NOTIFY changed)
    // {id, name, description, enabled, configured, docsUrl, keys: [{key, label, description, password, set, shown,
    // advanced, url}], pending: [{userId, name, requestId, age}], approved: [{userId, name}]}
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY changed)
    Q_PROPERTY(bool testing READ testing NOTIFY testChanged)
    Q_PROPERTY(QString testWords READ testWords NOTIFY testChanged)
    Q_PROPERTY(bool testOk READ testOk NOTIFY testChanged)
    // A change the gateway doesn't serve until it restarts.
    Q_PROPERTY(bool needsRestart READ needsRestart NOTIFY changed)

public:
    explicit MessagingPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }

    QString profile() const { return m_profile; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QVariantList platforms() const;
    QString selected() const { return m_selected; }
    QVariantMap detail() const;
    bool testing() const { return m_testing; }
    QString testWords() const { return m_testWords; }
    bool testOk() const { return m_testOk; }
    bool needsRestart() const { return m_needsRestart; }

    // The platforms and who may message the bot, for one bot.
    Q_INVOKABLE void load(const QString &profile);
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void back();
    Q_INVOKABLE void setEnabled(bool on);
    // A key is sent once and never kept or shown again.
    Q_INVOKABLE void saveKey(const QString &key, const QString &value);
    Q_INVOKABLE void clearKey(const QString &key);
    Q_INVOKABLE void test();
    Q_INVOKABLE void approve(const QString &requestId);
    Q_INVOKABLE void revoke(const QString &userId);
    // The restart was asked for; the notice can go.
    Q_INVOKABLE void restartDone() {
        m_needsRestart = false;
        emit changed();
    }

signals:
    void changed();
    void testChanged();
    void notice(const QString &text);

private:
    void readPairing();
    void write(const QJsonObject &body, const QString &failedWords);
    QJsonObject platform(const QString &id) const;

    QPointer<GatewayClient> m_client;
    QString m_profile = QStringLiteral("default");
    int m_generation = 0;
    bool m_loaded = false;
    QString m_error;
    QList<QJsonObject> m_platforms;
    QList<QJsonObject> m_pending;
    QList<QJsonObject> m_approved;
    QString m_selected;
    bool m_testing = false;
    QString m_testWords;
    bool m_testOk = false;
    bool m_needsRestart = false;
};
