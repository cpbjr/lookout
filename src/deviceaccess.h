// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// Device Access (the push add-on's device_access.py, HQ's Settings › Device Access): a bot uses what you share from
// this computer. A bot's request waits on the gateway; Lookout fetches what waits for it (POST
// /device-access/<device>/pending) every few seconds while it shares anything, checks its own switches, does the work
// and posts the answer back. What a computer can share: Music (what the player says is playing, and Play & Pause,
// over MPRIS), Alarms & Timers (rung by Lookout itself, as notifications), Photos (found by date in the Pictures
// folder, and a copy sent), and Email Drafts (they wait in Lookout; nothing is sent until you open one in your mail
// app and send it). Every switch starts off.

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <functional>
#include <optional>

class GatewayClient;

namespace DeviceAccess {
inline const QString Route = QStringLiteral("/api/plugins/hermes-hq-push/device-access/");
// Every kind and switch this computer can share, in the add-on's own names.
const QList<std::pair<QString, QStringList>> &kinds();
using Shares = QHash<QString, QSet<QString>>; // kind → switches on
QJsonObject accessJson(const Shares &shares);
// Whether a request may be answered: its kind shared, and one of the switches it needs on.
bool allows(const Shares &shares, const QString &op);
QString kindOf(const QString &op);
// "2026-12-31T09:30:00-07:00".
QString stamp(const QDateTime &at);

// Alarms: "07:30" and the days a repeat names ("daily", "weekdays", "mon"), and when it next goes off.
std::optional<std::pair<int, int>> alarmTime(const QString &text);
std::optional<QStringList> repeatDays(const QString &word);
QDateTime nextFire(int hour, int minute, const QStringList &days, const QDateTime &now);

struct Answer {
    QString status = QStringLiteral("done"); // done, failed, unavailable
    QJsonObject result;
    QString error;
    QByteArray file; // a photo, sent before the answer
    QString fileType, fileName;
    static Answer done(const QJsonObject &result = {}) { return Answer{QStringLiteral("done"), result, {}, {}, {}, {}}; }
    static Answer failed(const QString &why) { return Answer{QStringLiteral("failed"), {}, why, {}, {}, {}}; }
    static Answer unavailable(const QString &why) { return Answer{QStringLiteral("unavailable"), {}, why, {}, {}, {}}; }
};

struct Alarm {
    QString id, kind, label, time; // kind: "alarm" or "timer"; time: "07:30" for an alarm
    QStringList repeat;
    QDateTime fires;
};
struct Draft {
    QString id, to, cc, subject, body, bot;
    QDateTime created;
};
// mailto: for a draft, which opens it in your mail app.
QString mailto(const Draft &draft);
} // namespace DeviceAccess

class DeviceAccessPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported NOTIFY changed)
    Q_PROPERTY(QVariantList kinds READ kindsView NOTIFY changed)
    Q_PROPERTY(QVariantList drafts READ draftsView NOTIFY changed)
    Q_PROPERTY(QVariantList alarms READ alarmsView NOTIFY changed)
    Q_PROPERTY(QStringList recent READ recent NOTIFY changed)

public:
    DeviceAccessPage(GatewayClient *client, QObject *parent = nullptr);

    bool supported() const { return m_supported; }
    QVariantList kindsView() const;
    QVariantList draftsView() const;
    QVariantList alarmsView() const;
    QStringList recent() const { return m_recent; }

    Q_INVOKABLE void setSwitch(const QString &kind, const QString &key, bool on);
    Q_INVOKABLE void openDraft(const QString &id);
    Q_INVOKABLE void removeDraft(const QString &id);
    Q_INVOKABLE void cancelAlarm(const QString &id);

    // The add-on's GET /status: whether it takes Device Access for every kind.
    void setAddOn(const QJsonObject &status);
    // A new gateway, or none: what waits stays on the gateway it came from.
    void reset();
    // Ask for what waits now (also on a timer while anything is shared).
    void poll();
    QString deviceId() const { return m_deviceId; }

    // The work, swappable in tests.
    struct Music {
        std::function<QJsonObject()> now;                  // {state, item?}, or {} with no player
        std::function<bool(const QString &action)> control; // play, pause, next, previous
    };
    void setMusic(Music music) { m_music = std::move(music); }
    void setPicturesRoot(const QString &root) { m_pictures = root; }
    void setRinger(std::function<void(const QString &title, const QString &body)> ring) { m_ring = std::move(ring); }
    void setOpener(std::function<void(const QString &url)> open) { m_open = std::move(open); }
    void setNow(std::function<QDateTime()> now) { m_now = std::move(now); }
    // Rings what is due (on its own timer too).
    void ringDue();

signals:
    void changed();

private:
    DeviceAccess::Answer answer(const QJsonObject &request);
    DeviceAccess::Answer music(const QString &op, const QJsonObject &args);
    DeviceAccess::Answer alarms(const QString &op, const QJsonObject &args);
    DeviceAccess::Answer photos(const QString &op, const QJsonObject &args);
    DeviceAccess::Answer draft(const QJsonObject &args, const QString &bot);
    void share();
    void load();
    void save();
    void log(const QString &line);
    bool anyShared() const;

    GatewayClient *m_client;
    bool m_supported = false;
    QString m_deviceId;
    DeviceAccess::Shares m_shares;
    QHash<QString, DeviceAccess::Alarm> m_alarms;
    QList<DeviceAccess::Draft> m_drafts;
    QHash<QString, QString> m_photoPaths; // id → file, from the searches made
    // Requests already taken, so a fetch that crossed an answer on its way never answers one twice.
    QSet<QString> m_answering;
    QStringList m_answeredOrder;
    QStringList m_recent;
    QTimer m_pollTimer, m_alarmTimer;
    bool m_shared = false;
    bool m_putting = false, m_dirty = false; // one PUT at a time, so the last switch is the one the gateway keeps
    int m_generation = 0;
    Music m_music;
    QString m_pictures;
    std::function<void(const QString &, const QString &)> m_ring;
    std::function<void(const QString &)> m_open;
    std::function<QDateTime()> m_now = [] { return QDateTime::currentDateTime(); };
};
