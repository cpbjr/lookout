// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

class GatewayClient;

// Status & Maintenance and Usage, under Settings (HQ's spec 3x-morepages §15): what the gateway's computer reports,
// its recent logs, the doctor, and its usage over 7, 30 or 90 days. Fields a gateway leaves out read "—".
namespace StatusWords {
QString platformName(const QString &id);
QString platformState(const QString &state);
bool platformUp(const QString &state);
bool platformDown(const QString &state, const QString &error);
// "Up to Date", "3 Updates Available", "Update Available", "Couldn’t Check".
QString update(const QJsonObject &check);
// 950 → "950", 12,340 → "12.3K", 1,234,567 → "1.2M".
QString compact(qint64 value);
// 12.3456 → "$12.35", 0.004 → "<$0.01".
QString cost(double value, bool known);
// Whether a log line was stamped as an error or a warning: "error", "warning" or "".
QString logLevel(const QString &line);
} // namespace StatusWords

class StatusPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString gatewayWords READ gatewayWords NOTIFY changed)
    Q_PROPERTY(bool gatewayRunning READ gatewayRunning NOTIFY changed)
    Q_PROPERTY(QString sessionsWords READ sessionsWords NOTIFY changed)
    Q_PROPERTY(QVariantList platforms READ platforms NOTIFY changed)
    Q_PROPERTY(QString updateWords READ updateWords NOTIFY changed)
    Q_PROPERTY(QStringList logs READ logs NOTIFY logsChanged)
    Q_PROPERTY(QString logLevel READ logLevel NOTIFY logsChanged)
    Q_PROPERTY(bool logsLoading READ logsLoading NOTIFY logsChanged)
    Q_PROPERTY(QString logsError READ logsError NOTIFY logsChanged)
    Q_PROPERTY(QString doctorWords READ doctorWords NOTIFY doctorChanged)
    Q_PROPERTY(bool doctorBusy READ doctorBusy NOTIFY doctorChanged)
    Q_PROPERTY(bool doctorFailed READ doctorFailed NOTIFY doctorChanged)
    Q_PROPERTY(QStringList doctorLines READ doctorLines NOTIFY doctorChanged)

public:
    explicit StatusPage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    // Tests shorten the wait between reads of a running action.
    void setPollInterval(int ms) { m_poll.setInterval(ms); }

    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString version() const { return m_version; }
    QString gatewayWords() const { return m_gatewayWords; }
    bool gatewayRunning() const { return m_gatewayRunning; }
    QString sessionsWords() const { return m_sessionsWords; }
    QVariantList platforms() const { return m_platforms; }
    QString updateWords() const { return m_updateWords; }
    QStringList logs() const { return m_logs; }
    QString logLevel() const { return m_logLevel; }
    bool logsLoading() const { return m_logsLoading; }
    QString logsError() const { return m_logsError; }
    QString doctorWords() const { return m_doctorWords; }
    bool doctorBusy() const { return m_doctorBusy; }
    bool doctorFailed() const { return m_doctorFailed; }
    QStringList doctorLines() const { return m_doctorLines; }

    // The status and the update check.
    Q_INVOKABLE void refresh();
    // The last 200 lines of the agent's log: "all", "errors" or "warnings" (warnings and errors).
    Q_INVOKABLE void loadLogs(const QString &level);
    Q_INVOKABLE void runDoctor();
    // Leaving the page stops following the doctor; what it found stays.
    void stop() { m_poll.stop(); }

signals:
    void changed();
    void logsChanged();
    void doctorChanged();

private:
    void pollDoctor();
    void doctorDone(bool ok, const QString &words);

    QPointer<GatewayClient> m_client;
    bool m_loading = false;
    QString m_error;
    QString m_version;
    QString m_gatewayWords;
    bool m_gatewayRunning = false;
    QString m_sessionsWords;
    QVariantList m_platforms;
    QString m_updateWords;
    QStringList m_logs;
    QString m_logLevel = QStringLiteral("all");
    bool m_logsLoading = false;
    QString m_logsError;
    int m_logsGeneration = 0;
    QString m_doctorWords;
    bool m_doctorBusy = false;
    bool m_doctorFailed = false;
    QStringList m_doctorLines;
    QString m_doctorName;
    bool m_doctorSeenRunning = false;
    qint64 m_doctorStarted = 0;
    QTimer m_poll;
};

class UsagePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(int days READ days NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool empty READ empty NOTIFY changed)
    Q_PROPERTY(QString tokens READ tokens NOTIFY changed)
    Q_PROPERTY(QString sessions READ sessions NOTIFY changed)
    Q_PROPERTY(QString cost READ cost NOTIFY changed)
    Q_PROPERTY(QVariantList daily READ daily NOTIFY changed)
    Q_PROPERTY(QString peak READ peak NOTIFY changed)
    Q_PROPERTY(QVariantList models READ models NOTIFY changed)
    Q_PROPERTY(QVariantList skills READ skills NOTIFY changed)

public:
    explicit UsagePage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }

    int days() const { return m_days; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    bool empty() const { return m_empty; }
    QString tokens() const { return m_tokens; }
    QString sessions() const { return m_sessions; }
    QString cost() const { return m_cost; }
    QVariantList daily() const { return m_daily; }
    QString peak() const { return m_peak; }
    QVariantList models() const { return m_models; }
    QVariantList skills() const { return m_skills; }

    // Reads the gateway's usage for the last 7, 30 or 90 days.
    Q_INVOKABLE void load(int days);
    // The answer as the page shows it (public for tests).
    void read(const QJsonObject &answer, int asked);

signals:
    void changed();

private:
    QPointer<GatewayClient> m_client;
    int m_days = 30;
    int m_generation = 0;
    bool m_loading = false;
    QString m_error;
    bool m_empty = false;
    QString m_tokens = QStringLiteral("—");
    QString m_sessions = QStringLiteral("—");
    QString m_cost = QStringLiteral("—");
    QVariantList m_daily;
    QString m_peak;
    QVariantList m_models;
    QVariantList m_skills;
};
