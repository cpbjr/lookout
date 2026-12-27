// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "jobs.h"
#include "croninbox.h"

class GatewayClient;

// The Jobs list: sections in HQ's order, each job's title and second line.
class JobListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString key;
        QString title;
        QString subtitle;
        QString section;     // its heading
        int sectionCount = 0;
        bool first = false;  // the first row of its section
        bool paused = false;
        bool failed = false;
        bool busy = false;
        bool folded = false; // a completed job while Completed is folded
        bool running = false;
    };
    enum Role { KeyRole = Qt::UserRole + 1, TitleRole, SubtitleRole, SectionRole, SectionCountRole, FirstRole, PausedRole,
                FailedRole, BusyRole, FoldedRole, RunningRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    void set(const QList<Row> &rows);
    const QList<Row> &rows() const { return m_rows; }

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

// A job's run history.
class RunModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString id;
        QString title;
        QString detail;
        QString opens; // "chat", "document" or ""
        QString profile;
    };
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, DetailRole, OpensRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    void set(const QList<Row> &rows);
    const QList<Row> &rows() const { return m_rows; }

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

// The Jobs page (HQ's spec 1x-pages §3): every bot's jobs from GET /api/cron/jobs, in sections, searched as you type;
// a job's detail with its run history; Run Now, Pause, Resume and Delete. Read again on cron.changed while it shows.
class JobsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(JobListModel *jobs READ jobs CONSTANT)
    Q_PROPERTY(RunModel *runs READ runs CONSTANT)
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(int total READ total NOTIFY stateChanged)
    // Job templates for the Blueprints section and the editor's Start from (HQ's spec 3x-jobs §6.6).
    Q_PROPERTY(QVariantList blueprints READ blueprints NOTIFY stateChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY stateChanged)
    Q_PROPERTY(bool showCompleted READ showCompleted WRITE setShowCompleted NOTIFY stateChanged)
    Q_PROPERTY(int completedCount READ completedCount NOTIFY stateChanged)
    Q_PROPERTY(QString openKey READ openKey NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool runsLoading READ runsLoading NOTIFY detailChanged)
    // New Job and Edit Job (HQ's spec 3x-jobs): {open, mode, key, profile, form, targets, models, saving, error}.
    Q_PROPERTY(QVariantMap editor READ editor NOTIFY editorChanged)
    // Cron Inbox (Hermes v0.23.6): hidden until inbox.list answers; items, unread count and filter.
    Q_PROPERTY(bool inboxSupported READ inboxSupported NOTIFY inboxChanged)
    Q_PROPERTY(bool inboxShown READ inboxShown NOTIFY inboxChanged)
    Q_PROPERTY(bool inboxLoading READ inboxLoading NOTIFY inboxChanged)
    Q_PROPERTY(QString inboxError READ inboxError NOTIFY inboxChanged)
    Q_PROPERTY(QVariantList inboxItems READ inboxItems NOTIFY inboxChanged)
    Q_PROPERTY(int inboxUnread READ inboxUnread NOTIFY inboxChanged)
    Q_PROPERTY(QString inboxFilter READ inboxFilter WRITE setInboxFilter NOTIFY inboxChanged)

public:
    explicit JobsPage(GatewayClient *client, QObject *parent = nullptr);

    JobListModel *jobs() { return &m_list; }
    RunModel *runs() { return &m_runs; }
    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int total() const { return int(m_jobs.size()); }
    QVariantList blueprints() const;
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    bool showCompleted() const { return m_showCompleted; }
    void setShowCompleted(bool show);
    int completedCount() const;
    QString openKey() const { return m_open; }
    QVariantMap detail() const;
    bool runsLoading() const { return m_runsLoading; }
    QVariantMap editor() const { return m_editor; }
    bool inboxSupported() const { return m_inboxSupported; }
    bool inboxShown() const { return m_inboxShown; }
    bool inboxLoading() const { return m_inboxLoading; }
    QString inboxError() const { return m_inboxError; }
    QVariantList inboxItems() const;
    int inboxUnread() const { return m_inboxUnread; }
    QString inboxFilter() const { return m_inboxFilter; }
    void setInboxFilter(const QString &filter);

    Q_INVOKABLE void show();
    Q_INVOKABLE void hide();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void open(const QString &key);
    Q_INVOKABLE void closeDetail();
    // Run Now's question for a job: {title, description}.
    Q_INVOKABLE QVariantMap runQuestion(const QString &key) const;
    Q_INVOKABLE QString titleOf(const QString &key) const;
    Q_INVOKABLE void runNow(const QString &key);
    Q_INVOKABLE void setPaused(const QString &key, bool paused);
    Q_INVOKABLE void remove(const QString &key);
    Q_INVOKABLE bool isPaused(const QString &key) const;
    // A run of the open job: its chat opens.
    Q_INVOKABLE void openRun(int row);
    // New Job for a bot (the default one when empty), optionally from a blueprint, and Edit Job for one that exists.
    Q_INVOKABLE void beginNew(const QString &profile = {}, const QString &blueprintKey = {});
    Q_INVOKABLE void beginEdit(const QString &key);
    Q_INVOKABLE void endEdit();
    // Create or Save: {name, prompt, kind, hour, minute, days, dayOfMonth, custom, deliver: [ids], model, provider}.
    Q_INVOKABLE void save(const QVariantMap &form);
    // What the schedule fields come to, in words ("Weekdays at 9:00 AM").
    Q_INVOKABLE QString scheduleSummary(const QVariantMap &form) const;
    // Cron Inbox: open, close, refresh, filter, mark read/unread optimistically, and open a run's chat.
    Q_INVOKABLE void openInbox();
    Q_INVOKABLE void closeInbox();
    Q_INVOKABLE void refreshInbox();
    Q_INVOKABLE void setInboxItemRead(const QString &sessionId, bool read);
    Q_INVOKABLE void openInboxItem(const QString &sessionId);

    // cron.changed: read again soon while the page shows, else once it shows.
    void changed();
    void connectionReady();
    void reset();
    // For tests: the clock and the zone the words are said in.
    void setClock(std::function<QDateTime()> now, const QTimeZone &zone);

signals:
    void shownChanged();
    void stateChanged();
    void detailChanged();
    // A result out of sight: "Run Started".
    void notice(const QString &text);
    // An action the gateway refused: "Couldn't Run Job", with the reason.
    void failed(const QString &title, const QString &reason);
    void openChat(const QString &profile, const QString &id);
    // A Cron Inbox run opened from the inbox: its chat opens, view-only while it is still running.
    void openInboxChat(const QString &profile, const QString &id, const QString &title, bool running);
    void editorChanged();
    void inboxChanged();

private:
    const Jobs::Job *find(const QString &key) const;
    void redraw();
    void loadRuns();
    void replace(const Jobs::Job &job);
    void setBusy(const QString &key, bool busy);
    QString path(const Jobs::Job &job, const QString &action = {}) const;
    void loadEditorChoices(const QString &profile);
    void loadPageBlueprints();
    void loadEditorBlueprints(const QString &profile);
    QVariantMap serializedBlueprint(const Jobs::Blueprint &blueprint) const;
    QVariantList serializedBlueprints(const QList<Jobs::Blueprint> &list) const;
    void saveBlueprint(const QString &key, const QVariantMap &slotValues);
    void setEditor(const QString &key, const QVariant &value);
    static QString reason(int status, const QByteArray &body);
    void applyInboxPage(const CronInbox::Page &page);
    void applyInboxUnread(const QString &sessionId, bool unread);

    GatewayClient *m_client;
    JobListModel m_list;
    RunModel m_runs;
    QList<Jobs::Job> m_jobs;
    QList<Jobs::Blueprint> m_blueprints;       // the Blueprints section, read for the default bot
    QList<Jobs::Blueprint> m_editorBlueprints; // the blueprints New Job offers for the chosen bot
    QSet<QString> m_busy;
    QString m_search;
    QString m_open;
    QString m_error;
    bool m_shown = false;
    bool m_loading = false;
    QList<CronInbox::Item> m_inbox;
    bool m_inboxSupported = false;
    bool m_inboxShown = false;
    bool m_inboxLoading = false;
    QString m_inboxError;
    QString m_inboxFilter = QStringLiteral("all");
    int m_inboxUnread = 0;
    int m_inboxGeneration = 0;
    int m_nextReadToken = 0;
    struct PendingRead { bool unread = false; int token = 0; };
    QHash<QString, PendingRead> m_pendingReads;
    bool m_dirty = true;
    bool m_showCompleted = false;
    bool m_runsLoading = false;
    QVariantMap m_editor;
    int m_generation = 0;
    QTimer m_soon;   // cron.changed fires on every scheduler tick: one read per 2 s at most
    QTimer m_minute; // "in 12 min" becomes "in 11 min"
    QTimer m_backstop;
    std::function<QDateTime()> m_now;
    QTimeZone m_zone;
};
