// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// Briefs (the Windows HQ's Briefs page, Dec 29): what every scheduled job reported, read from the gateway's own run
// history, grouped by job with the newest first. Runs in a row that say much the same thing fold into one line
// ("Inbox watch · 4 runs · quiet"), and each job keeps a count of the runs you haven't opened.

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariantList>

#include <functional>

class GatewayClient;
class QJsonArray;

namespace Briefs {
constexpr int MaxJobs = 25, MaxRunsPerJob = 5, MaxFullBodies = 12, MaxSeen = 2000;

struct Entry {
    QString id;      // "<profile>|<run session id>"
    QString job;     // the job's title
    QString body;    // the run's report (its preview until the whole one is read)
    double at = 0;   // seconds since 1970
    QString profile, session;
    bool full = false;
};
// Two reports that say much the same thing: equal once spaces and case are set aside, or of a like length with a
// long enough shared start.
bool quietPeers(const QString &a, const QString &b);
// A job's entries, newest first, as rows: a run alone, or two or more quiet runs in a row as one digest.
struct Row {
    QList<Entry> entries; // one for a single run
};
QList<Row> collapse(const QList<Entry> &entries);
// The bot's report in a run's stored rows: the last thing it said that isn't silence, without a delivery wrapper.
QString reportFromRows(const QJsonArray &rows);
} // namespace Briefs

class BriefsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(int unread READ unread NOTIFY changed)

public:
    explicit BriefsPage(GatewayClient *client, QObject *parent = nullptr);

    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QVariantList groups() const;
    int unread() const;

    Q_INVOKABLE void show();
    Q_INVOKABLE void hide();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void toggleJob(const QString &job);
    Q_INVOKABLE void toggleDigest(const QString &key);
    Q_INVOKABLE void markRead(const QString &id);
    Q_INVOKABLE void markJobRead(const QString &job);
    Q_INVOKABLE void markAllRead();
    Q_INVOKABLE void openRun(const QString &id);
    // A new gateway, or a sign-out: what was read stays with the gateway it came from.
    void reset();
    // For tests: the clock the page reads.
    void setNow(std::function<QDateTime()> now) { m_now = std::move(now); }

signals:
    void shownChanged();
    void changed();
    void openChat(const QString &profile, const QString &id);

private:
    void readRuns(const QList<std::pair<QString, QString>> &jobs, int generation); // (path, owner) for each job
    void readFull(int generation);
    QString seenKey() const;
    void loadSeen();
    void saveSeen();
    void addSeen(const QString &id);

    GatewayClient *m_client;
    bool m_shown = false;
    bool m_loading = false;
    QString m_error;
    QHash<QString, Briefs::Entry> m_entries;
    QStringList m_seen; // oldest first
    QSet<QString> m_seenSet;
    bool m_seenLoaded = false;
    bool m_firstSync = false;
    QSet<QString> m_collapsed, m_openDigests;
    QHash<QString, QString> m_titles; // job key → title, while a sync reads runs
    int m_generation = 0;
    int m_waiting = 0;
    std::function<QDateTime()> m_now = [] { return QDateTime::currentDateTime(); };
    QTimeZone m_zone = QTimeZone::systemTimeZone();
};
