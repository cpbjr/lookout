// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWebSocket>
#include <optional>

#include "gatewayclient.h"

// Presence (HQ's spec 3x-presence): what a bot is doing outside its chat. Screen tools mark a bot as
// using its computer for 90 seconds or until its reply finishes, and the browser plugin's activity list
// says when a bot's browser needs you, is held by you, is being handed over, or is browsing a site.
namespace Presence {

constexpr int QuietMs = 90000;

struct BrowserRow {
    QString id;
    QString profile;
    QString sessionId;
    QStringList sessionIds;
    QString url;
    int busy = 0;
    QString control = QStringLiteral("bot"); // bot, waiting or person
    QString ask;
    double agentAt = 0;
    bool active = false;

    // A bot using it, asking for the person, or the person holding it: news. An idle bot Chrome shows nothing.
    bool inUse() const { return active || !ask.isEmpty() || control != QLatin1String("bot"); }
    bool operator==(const BrowserRow &other) const {
        return id == other.id && profile == other.profile && sessionId == other.sessionId && sessionIds == other.sessionIds
            && url == other.url && busy == other.busy && control == other.control && ask == other.ask
            && agentAt == other.agentAt && active == other.active;
    }
};

bool isScreenTool(const QString &name);
bool isBrowserTool(const QString &name);
// The browser plugin's whole list (dispatch-browser.list.v3), or nothing when the frame is not one.
std::optional<QList<BrowserRow>> parseList(const QJsonObject &frame, qint64 nowMs);
// The bot's newest browser that is news, or null.
const BrowserRow *newestInUse(const QList<BrowserRow> &rows, const QString &profile);
enum class BrowserStatus { None, Asking, Person, Waiting, Browsing, Using };
BrowserStatus statusOf(const BrowserRow *row, QString *host = nullptr);
// The site a web address names ("example.com"), or empty for anything that is not a web page with a host.
QString webHost(const QString &url);

// Port of the web's computer-activity: profile -> when it last started a screen tool.
struct ComputerActivity {
    void started(const QString &profile, qint64 nowMs);
    // message.complete: true when the profile was active.
    bool replyFinished(const QString &profile);
    bool active(const QString &profile, qint64 nowMs, int quietMs = QuietMs) const;
    // Drops expired profiles; returns whether any went.
    bool prune(qint64 nowMs, int quietMs = QuietMs);
    QSet<QString> activeProfiles(qint64 nowMs, int quietMs = QuietMs) const;
    // The earliest moment a profile's window ends, or -1 when none is active.
    qint64 nextExpiry(int quietMs = QuietMs) const;
    bool isEmpty() const { return m_lastAt.isEmpty(); }
    void clear() { m_lastAt.clear(); }
    int size() const { return int(m_lastAt.size()); }

private:
    QHash<QString, qint64> m_lastAt;
};

} // namespace Presence

// One gateway's presence: the browser plugin's activity socket and the screen-activity clock.
class PresencePage : public QObject {
    Q_OBJECT

public:
    explicit PresencePage(QObject *parent = nullptr);

    void setClient(GatewayClient *client);
    // A gateway socket came up, went away, or the gateway changed.
    void connectionReady();
    void connectionClosed();
    void reset();
    void setQuietMs(int ms) { m_quietMs = ms; }
    int quietMs() const { return m_quietMs; }

    // Events from the gateway for a profile already resolved by the owner's session id.
    void toolStarted(const QString &profile, const QString &toolName);
    void replyFinished(const QString &profile);

    // What shows for a bot.
    bool usingComputer(const QString &profile) const;
    bool browserInUse(const QString &profile) const;
    QString browserLine(const QString &profile) const;
    QSet<QString> activeComputers() const;

    // For tests.
    void setBrowserRows(const QList<Presence::BrowserRow> &rows);
    QList<Presence::BrowserRow> rows() const { return m_browserRows; }

signals:
    void changed();

private:
    void startBrowser();
    void checkHealth(const QStringList &candidates, int index, int generation);
    void openBrowserSocket(int generation);
    void scheduleBrowserRetry(int generation);
    void armComputerTimer();
    void expireComputers();

    GatewayClient *m_client = nullptr;
    QWebSocket m_socket;
    QTimer m_retryTimer;
    QTimer m_computerTimer;
    Presence::ComputerActivity m_computer;
    QList<Presence::BrowserRow> m_browserRows;
    QString m_pluginPath;
    int m_quietMs = Presence::QuietMs;
    int m_generation = 0;
    int m_attempt = 0;
    bool m_connected = false;
    bool m_pluginMissing = false;
    bool m_socketOpening = false;
};
