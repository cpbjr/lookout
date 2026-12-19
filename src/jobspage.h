// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantMap>

#include "jobs.h"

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
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY stateChanged)
    Q_PROPERTY(bool showCompleted READ showCompleted WRITE setShowCompleted NOTIFY stateChanged)
    Q_PROPERTY(int completedCount READ completedCount NOTIFY stateChanged)
    Q_PROPERTY(QString openKey READ openKey NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool runsLoading READ runsLoading NOTIFY detailChanged)
    // New Job and Edit Job (HQ's spec 3x-jobs): {open, mode, key, profile, form, targets, models, saving, error}.
    Q_PROPERTY(QVariantMap editor READ editor NOTIFY editorChanged)

public:
    explicit JobsPage(GatewayClient *client, QObject *parent = nullptr);

    JobListModel *jobs() { return &m_list; }
    RunModel *runs() { return &m_runs; }
    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int total() const { return int(m_jobs.size()); }
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    bool showCompleted() const { return m_showCompleted; }
    void setShowCompleted(bool show);
    int completedCount() const;
    QString openKey() const { return m_open; }
    QVariantMap detail() const;
    bool runsLoading() const { return m_runsLoading; }
    QVariantMap editor() const { return m_editor; }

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
    // New Job for a bot (the default one when empty), and Edit Job for one that exists.
    Q_INVOKABLE void beginNew(const QString &profile = {});
    Q_INVOKABLE void beginEdit(const QString &key);
    Q_INVOKABLE void endEdit();
    // Create or Save: {name, prompt, kind, hour, minute, days, dayOfMonth, custom, deliver: [ids], model, provider}.
    Q_INVOKABLE void save(const QVariantMap &form);
    // What the schedule fields come to, in words ("Weekdays at 9:00 AM").
    Q_INVOKABLE QString scheduleSummary(const QVariantMap &form) const;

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
    void editorChanged();

private:
    const Jobs::Job *find(const QString &key) const;
    void redraw();
    void loadRuns();
    void replace(const Jobs::Job &job);
    void setBusy(const QString &key, bool busy);
    QString path(const Jobs::Job &job, const QString &action = {}) const;
    void loadEditorChoices(const QString &profile);
    void setEditor(const QString &key, const QVariant &value);
    static QString reason(int status, const QByteArray &body);

    GatewayClient *m_client;
    JobListModel m_list;
    RunModel m_runs;
    QList<Jobs::Job> m_jobs;
    QSet<QString> m_busy;
    QString m_search;
    QString m_open;
    QString m_error;
    bool m_shown = false;
    bool m_loading = false;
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
