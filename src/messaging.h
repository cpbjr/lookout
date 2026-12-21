// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QDateTime>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QUrlQuery>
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

// "Set Up with Telegram" (HQ's spec 3x-morepages §12): Hermes makes the bot through Telegram itself. Pure parts.
namespace Telegram {

// `payload` as a QR code, black on white, as an SVG data address for an Image; "" when it can't be drawn.
QString qrImage(const QString &payload);
// The link Open Telegram follows: Telegram's own scheme and web links only; "" otherwise.
QString openable(const QString &link);
// Telegram user ids are whole numbers.
bool isUserId(const QString &text);
// "42, 43" → {"42","43"}; empty when any piece isn't a user id or nothing is left.
QStringList userIds(const QString &typed);
// An ISO 8601 time (no zone reads as UTC) or epoch seconds; invalid when it can't be read.
QDateTime time(const QJsonValue &value);
// "Connected to @demo_bot", or "Connected to Telegram" with no name.
QString connectedWords(const QString &bot);

} // namespace Telegram

// One run of "Set Up with Telegram": start → waiting (read every 2 s until it expires) → ready → applying → applied.
// Closing it before Finish gives the pairing back.
class TelegramSetup : public QObject {
    Q_OBJECT
    // "idle", "starting", "waiting", "ready", "applying", "applied", "expired" or "failed".
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString link READ link NOTIFY changed)
    Q_PROPERTY(QString qr READ qr NOTIFY changed)
    Q_PROPERTY(QString connected READ connected NOTIFY changed)
    Q_PROPERTY(QString owner READ owner NOTIFY changed)
    // A read that failed while waiting, a refused Finish, or why it couldn't start.
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    // "9:41" left on the link; "" with no time.
    Q_PROPERTY(QString remaining READ remaining NOTIFY tick)

public:
    explicit TelegramSetup(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    void setProfile(const QString &profile) { m_profile = profile; }
    void setPollInterval(int ms) { m_poll.setInterval(ms); }

    QString phase() const { return m_phase; }
    QString link() const { return m_link; }
    QString qr() const { return m_qr; }
    QString connected() const { return Telegram::connectedWords(m_bot); }
    QString owner() const { return m_owner; }
    QString notice() const { return m_notice; }
    QString remaining() const;

    Q_INVOKABLE void start();
    // Finish, with the people who may message the bot: the owner Telegram named, or the ids typed.
    Q_INVOKABLE void finish(const QString &typedIds);
    // The window closed.
    Q_INVOKABLE void close();

signals:
    void changed();
    void tick();
    // Finished: whether the gateway still needs a restart for it.
    void applied(bool needsRestart);

private:
    void poll();
    void expire();
    void forget();
    void setPhase(const QString &phase, const QString &notice = {});
    QPair<QString, QUrlQuery> where(const QString &tail) const;

    QPointer<GatewayClient> m_client;
    QString m_profile = QStringLiteral("default");
    QString m_phase = QStringLiteral("idle");
    QString m_pairing;
    QString m_link;
    QString m_qr;
    QString m_bot;
    QString m_owner;
    QString m_notice;
    QDateTime m_expires;
    int m_generation = 0;
    QTimer m_poll;
    QTimer m_tick;
};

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
    Q_PROPERTY(TelegramSetup *telegram READ telegram CONSTANT)

public:
    explicit MessagingPage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) {
        m_client = client;
        m_telegram.setClient(client);
    }
    TelegramSetup *telegram() { return &m_telegram; }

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
    TelegramSetup m_telegram;
};
