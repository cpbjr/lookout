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

// The Update Hermes sheet (HQ's update flow, App/Pages/More/CommandCenter/HermesUpdate.swift): it names what it
// updates, from which version, with What's New and the update channel, and asks first. Its steps tick off from the
// update's own log (Check, Wait for Bots, Install, Restart, Confirm), and it ends in words that are true: "Updated to"
// only once the gateway reports the new version.
namespace HermesUpdate {

struct Commit {
    QString sha;
    QString summary;
    QString author;
};

// GET /api/hermes/update/check; older gateways leave the newer keys out.
struct Check {
    bool hasBehind = false;
    int behind = 0; // 0 up to date, -1 behind by an unknown count
    bool updateAvailable = false;
    bool canApply = false;
    bool channelSelectable = false;
    QString message;
    QString currentVersion;
    QString command;
    QString installMethod;
    QString channel;
    QString sourceVersion;
    QString rollbackTo;
    QList<Commit> commits;
};
Check check(const QJsonObject &json);
// "Up to Date", "3 Updates Available", "Update Available", "Couldn’t Check".
QString words(const Check &check);
// It answered, but its check didn't run.
bool couldNotCheck(const Check &check);
// "docker" → "Hermes runs in a Docker container here"; "" for one that updates in place or isn't known.
QString methodWords(const QString &code);
// "stable" → "Stable"; the channels a source install can switch between.
QStringList channels();
QString channelTitle(const QString &channel);

// The bots an update waits on before it may stop their gateway.
struct Drain {
    bool found = false;
    QStringList profiles;
    int budget = 0; // seconds
    int left = -1;  // the newest "s left", or -1
    bool over = false;
};
// A gateway's label in a drain line → its profile ("ai.hermes.gateway-finance" → "finance"; the bare one → "default").
QString profileOf(const QString &label);
Drain drain(const QStringList &lines);

enum Stage { Checking = 0, Draining, Installing, Restarting, Done };
// The furthest stage the update's lines show.
Stage stage(const QStringList &lines);
// "✓ Update complete! (v0.22.2 → v0.22.5)" → its two versions.
bool completed(const QStringList &lines, QString *from, QString *to);
// Why a run failed, in Hermes' own words: its last ✗ line, else its last line.
QString failure(const QStringList &lines);

// A run of status reads turned into the steps.
struct Progress {
    Stage stage = Checking;
    Drain drain;
    bool sawGap = false;
    bool finished = false;
    bool hasExit = false;
    int exitCode = 0;
    QString outcome; // the receipt's: success, partial, failed, refused, interrupted
    QString owed;    // what the receipt says is still to do
    // Structured wait and cancel state from GET /api/actions/hermes-update/status.
    QString actionId;
    bool waitingForIdle = false;
    bool canCancel = false;
    bool cancelling = false;
    bool cancelled = false;
    QStringList lines;
    // One status answer: its lines, whether it runs, its exit code (if any) and receipt.
    void read(const QJsonObject &status);
    // A read that got no answer: the gateway restarting.
    void unanswered();
    bool drainSkipped() const { return !drain.found && stage >= Installing; }
    // "waiting", "active", "done", "skipped" or "failed", for check, drain, install, restart and confirm.
    QString state(const QString &step) const;
    bool succeeded() const;
    bool finishedCancelled() const { return finished && cancelled; }
};

// How a finished update ended: "updated", "unchanged", "unconfirmed" or "failed", with the version or the reason.
struct End {
    QString kind;
    QString version;
    QString reason;
};
End gatewayEnd(const Progress &progress, const QString &before, const QString &after);
// Whether to stop reading the version early: only when Hermes said the update failed.
bool stopsReading(int attempt, const Progress &progress);

// "v0.22.5" and "0.22.5" are the same.
QString normalized(const QString &version);
bool versionsMatch(const QString &a, const QString &b);
// "Finance", "Finance and Gym", "Finance, Gym and Home".
QString list(const QStringList &names);
// "32 min", "1 hr 5 min", "under a minute".
QString minutes(int seconds);
// "0.22.5 → 0.23.0"; either side may be missing.
QString versions(const QString &from, const QString &to);

} // namespace HermesUpdate

class UpdateSheet : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY changed)
    // "checking", "asking", "working" or "ended".
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString headline READ headline NOTIFY changed)
    Q_PROPERTY(QString versions READ versions NOTIFY changed)
    Q_PROPERTY(QString line READ line NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QString command READ command NOTIFY changed)
    // "updated", "upToDate", "cantUpdate", "unchanged", "unconfirmed", "failed" once ended.
    Q_PROPERTY(QString endKind READ endKind NOTIFY changed)
    // [{sha, summary}], newest first, at most 8; and how many more there are.
    Q_PROPERTY(QVariantList notes READ notes NOTIFY changed)
    Q_PROPERTY(int moreNotes READ moreNotes NOTIFY changed)
    Q_PROPERTY(QString channel READ channel NOTIFY changed)
    Q_PROPERTY(bool canSelectChannel READ canSelectChannel NOTIFY changed)
    Q_PROPERTY(bool changingChannel READ changingChannel NOTIFY changed)
    Q_PROPERTY(QString channelError READ channelError NOTIFY changed)
    // [{id, title, state, detail}]
    Q_PROPERTY(QVariantList steps READ steps NOTIFY changed)
    Q_PROPERTY(QStringList output READ output NOTIFY changed)
    Q_PROPERTY(bool canTryAgain READ canTryAgain NOTIFY changed)
    // Cancel while the update is waiting on bots (before it starts installing).
    Q_PROPERTY(bool canCancelUpdate READ canCancelUpdate NOTIFY changed)
    Q_PROPERTY(bool cancelling READ cancelling NOTIFY changed)
    Q_PROPERTY(QString cancelError READ cancelError NOTIFY changed)

public:
    explicit UpdateSheet(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    // Tests shorten the waits between reads.
    void setPollInterval(int ms) { m_poll.setInterval(ms); }
    void setVersionInterval(int ms) { m_versionTimer.setInterval(ms); }
    // The bots' names, for "Finishing replies on Finance and Gym".
    void setNames(const QHash<QString, QString> &names) { m_names = names; }

    bool isOpen() const { return m_open; }
    QString phase() const { return m_phase; }
    QString headline() const;
    QString versions() const;
    QString line() const;
    QString note() const { return m_note; }
    QString command() const { return m_end.kind == u"cantUpdate" ? m_command : QString(); }
    QString endKind() const { return m_phase == u"ended" ? m_end.kind : QString(); }
    QVariantList notes() const;
    int moreNotes() const { return qMax(0, int(m_commits.size()) - 8); }
    QString channel() const { return HermesUpdate::channelTitle(m_channel); }
    bool canSelectChannel() const { return m_channelSelectable && (m_phase == u"asking" || m_phase == u"ended") && !m_changingChannel; }
    bool changingChannel() const { return m_changingChannel; }
    QString channelError() const { return m_channelError; }
    QVariantList steps() const;
    QStringList output() const { return m_progress.lines; }
    bool canTryAgain() const;
    bool canCancelUpdate() const;
    bool cancelling() const;
    QString cancelError() const { return m_cancelError; }

    // Opens on "Checking…" for the gateway in use, named so it can't be mistaken.
    Q_INVOKABLE void openFor(const QString &gatewayName);
    // Hide while it runs (it keeps going), Not Now while it asks, Done once it ended.
    Q_INVOKABLE void close();
    Q_INVOKABLE void checkAgain();
    Q_INVOKABLE void selectChannel(const QString &channel);
    // Update, after the sheet has asked, and cancelling while it waits on bots.
    Q_INVOKABLE void confirm();
    Q_INVOKABLE void cancelUpdate();
    Q_INVOKABLE void copy(const QString &text) const;
    Q_INVOKABLE QString copyDetails() const;

signals:
    void changed();
    // The gateway's version may have changed: the window reads it again.
    void finished();

private:
    void runCheck(bool force);
    void apply(const HermesUpdate::Check &check);
    void endWith(const QString &kind, const QString &version = {}, const QString &reason = {});
    void poll();
    void readVersion();
    QString botName(const QString &profile) const;

    QPointer<GatewayClient> m_client;
    QHash<QString, QString> m_names;
    bool m_open = false;
    QString m_phase;
    QString m_name;
    int m_generation = 0;
    bool m_checkFailed = false;
    QString m_from;
    QString m_to;
    QString m_note;
    QString m_command;
    QString m_channel;
    bool m_channelSelectable = false;
    bool m_changingChannel = false;
    QString m_channelError;
    QList<HermesUpdate::Commit> m_commits;
    QString m_actionName;
    bool m_cancelSending = false;
    QString m_cancelError;
    HermesUpdate::Progress m_progress;
    qint64 m_drainDeadline = 0;
    int m_versionAttempts = 0;
    QString m_lastVersion;
    HermesUpdate::End m_end;
    QTimer m_poll;
    QTimer m_versionTimer;
};
