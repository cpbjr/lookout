// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <functional>

#include "kanban.h"

class BotModel;
class GatewayClient;

// The status chips over the board: each status in HQ's order with its count.
class KanbanChipModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString status;
        QString label;
        int count = 0;
        bool selected = false;
    };
    enum Role { StatusRole = Qt::UserRole + 1, LabelRole, CountRole, SelectedRole };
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

// The cards of the chosen status: title, who runs it and the meta bits under it. Done is grouped by when it finished.
class KanbanTaskModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString id;
        QString title;
        QString head;    // the head of who runs it, "" for no one
        QVariantList bits; // [{text, alert}]
        QString spoken;
        QString heading; // its group's heading
        bool first = false;
    };
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, HeadRole, BitsRole, SpokenRole, HeadingRole, FirstRole };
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

// The Kanban page (HQ's spec 1x-pages §4): a board's tasks by status, searched as you type, with Move To, Assign To,
// Archive (with Undo), Delete and New Task. Every write shows at once and is put back, on its own task, if the
// gateway refuses it. Read every 30 s while it shows; nothing polls off screen.
class KanbanPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(KanbanChipModel *chips READ chips CONSTANT)
    Q_PROPERTY(KanbanTaskModel *tasks READ tasks CONSTANT)
    // The gateway has the Kanban plugin (its boards route answers).
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString heading READ heading NOTIFY stateChanged)
    Q_PROPERTY(QString board READ board NOTIFY stateChanged)
    Q_PROPERTY(QString boardTitle READ boardTitle NOTIFY stateChanged)
    Q_PROPERTY(QVariantList boards READ boards NOTIFY stateChanged)
    // The board shown can be deleted (not the default one).
    Q_PROPERTY(bool boardDeletable READ canDeleteBoard NOTIFY stateChanged)
    // [{profile, name, head}] from the plugin's bots.
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY stateChanged)
    // The bot New Task picks first.
    Q_PROPERTY(QString defaultAssignee READ defaultAssignee NOTIFY stateChanged)
    // The archive that can be undone: {id, title}, empty when none.
    Q_PROPERTY(QVariantMap undo READ undo NOTIFY undoChanged)
    Q_PROPERTY(bool creating READ creating NOTIFY creatingChanged)
    Q_PROPERTY(QString createError READ createError NOTIFY creatingChanged)
    // The task sheet: which task is open, and what it shows (see detail()).
    Q_PROPERTY(QString openTask READ openTask NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool detailLoading READ detailLoading NOTIFY detailChanged)
    Q_PROPERTY(QString detailError READ detailError NOTIFY detailChanged)
    // The sheet's writes under way, one per kind at a time: "body", "priority", "comment", "upload",
    // "estimate", or "attachment-<id>" while a file opens.
    Q_PROPERTY(QStringList busy READ busy NOTIFY detailChanged)
    // The open task's worker log: whether there is one, its tail, and whether older lines were cut.
    Q_PROPERTY(bool logExists READ logExists NOTIFY logChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(bool logTruncated READ logTruncated NOTIFY logChanged)

public:
    KanbanPage(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);

    KanbanChipModel *chips() { return &m_chips; }
    KanbanTaskModel *tasks() { return &m_tasks; }
    bool available() const { return m_available; }
    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    QString status() const { return m_status; }
    QString heading() const;
    QString board() const { return m_board; }
    QString boardTitle() const;
    QVariantList boards() const;
    QVariantList profiles() const;
    QString defaultAssignee() const { return m_resolvedDefault; }
    QVariantMap undo() const { return m_undo; }
    bool creating() const { return m_creating; }
    QString createError() const { return m_createError; }
    QString openTask() const { return m_openTask; }
    QVariantMap detail() const;
    bool detailLoading() const { return m_detailLoading; }
    QString detailError() const { return m_detailError; }
    QStringList busy() const { return QStringList(m_busy.begin(), m_busy.end()); }
    bool logExists() const { return m_logExists; }
    QString log() const { return m_log; }
    bool logTruncated() const { return m_logTruncated; }

    Q_INVOKABLE void show();
    // The board, with New Task open (from Ctrl+K).
    Q_INVOKABLE void askNewTask() {
        show();
        emit newTaskAsked();
    }
    Q_INVOKABLE void hide();
    Q_INVOKABLE void refresh();
    // "" for the server's current board.
    Q_INVOKABLE void pickBoard(const QString &slug);
    Q_INVOKABLE void pickStatus(const QString &status);
    // A card's hold menu: {id, title, status, assignee, quick: {to, label} or null, targets: [{status, label}], done}.
    Q_INVOKABLE QVariantMap menuFor(const QString &id) const;
    Q_INVOKABLE QString titleOf(const QString &id) const;
    Q_INVOKABLE QString label(const QString &status) const { return Kanban::label(status); }
    Q_INVOKABLE QString help(const QString &status) const { return Kanban::help(status); }
    Q_INVOKABLE bool locked(const QString &status) const { return Kanban::locked(status); }
    Q_INVOKABLE QString deleteMessage(const QString &id) const { return Kanban::deleteMessage(titleOf(id)); }
    // Where New Task starts: Ready while the board shows Ready, else Triage.
    Q_INVOKABLE QString newTaskStart() const;
    Q_INVOKABLE void move(const QString &id, const QString &to);
    Q_INVOKABLE void assign(const QString &id, const QString &profile);
    Q_INVOKABLE void archive(const QString &id);
    Q_INVOKABLE void undoArchive();
    Q_INVOKABLE void remove(const QString &id);
    // New Task: {title, body, assignee, start ("triage" or "ready"), priority, skills, goalMode}.
    Q_INVOKABLE void create(const QVariantMap &form);
    Q_INVOKABLE void clearCreateError();
    // The board shown: rename it (its slug never changes), or delete it, which the gateway archives. Not the default.
    Q_INVOKABLE void renameBoard(const QString &name);
    Q_INVOKABLE void deleteBoard();
    Q_INVOKABLE QString deleteBoardMessage() const;
    Q_INVOKABLE bool canDeleteBoard() const;
    // The task sheet: open (another task replaces the one shown), close, and its own writes.
    Q_INVOKABLE void openTaskSheet(const QString &id);
    Q_INVOKABLE void closeTask();
    Q_INVOKABLE void setBody(const QString &body);
    Q_INVOKABLE void setPriority(int priority);
    // A comment; `restart` posts it and starts the running task over with it (Post and Start Over).
    Q_INVOKABLE void comment(const QString &text, bool restart = false);
    // A problem note's action: "reclaim" puts the task back in the queue, "unblock" moves it to Ready, and
    // "cli_hint" copies its command (the page copies; this only says so).
    Q_INVOKABLE void runAction(const QString &kind);
    // Attachments: upload a file to the task (POST tasks/<id>/attachments), open one through the gateway.
    Q_INVOKABLE void addAttachment(const QUrl &file);
    Q_INVOKABLE void openAttachment(const QString &id);
    // Estimate Effort: POST tasks/<id>/estimate, a model call only on an explicit tap.
    Q_INVOKABLE void runEstimate();
    // While the sheet's Log tab shows, the log is read every 3 s for a running task and every 15 s otherwise.
    Q_INVOKABLE void watchLog(bool on);

    // Probe whether the gateway has Kanban (after sign-in), and read again if the page shows.
    void connectionReady();
    void reset();
    // For tests: the clock and zone the words are said in, and how long Undo stays.
    void setClock(std::function<QDateTime()> now, const QTimeZone &zone);
    // For tests: where opened attachments are saved, and how they are handed to the desktop.
    void setDownloads(const QString &directory) { m_downloads = directory; }
    void setOpener(std::function<void(const QUrl &)> opener) { m_opener = std::move(opener); }
    void setUndoInterval(int ms) { m_undoTimer.setInterval(ms); }

signals:
    void newTaskAsked();
    void availableChanged();
    void shownChanged();
    void stateChanged();
    void undoChanged();
    void creatingChanged();
    // New Task added: its sheet closes.
    void created();
    // A sheet write the gateway took: the editor or the comment box can clear.
    void sheetSaved(const QString &key);
    void detailChanged();
    void logChanged();
    void notice(const QString &text);
    // A write the gateway refused: "Couldn't Move the Task", with its reason.
    void failed(const QString &title, const QString &reason);

private:
    QString path(const QString &rest) const;
    QString shownBoard() const { return m_board.isEmpty() ? m_boardList.current : m_board; }
    QUrlQuery boardQuery(const QString &board) const;
    void loadBoards();
    void loadProfiles();
    void redraw();
    QString botName(const QString &profile) const;
    QString headOf(const QString &profile) const;
    QString fallback() const { return m_defaultAssignee; }
    // An optimistic write: apply `after`, send, then re-read; on failure put back only this task.
    void write(const QString &id, const Kanban::Board &after, const QByteArray &verb, const QString &rest,
               const QJsonObject &body, const QString &failTitle, std::function<void()> done = {});
    void nudge();
    void loadDetail();
    void loadLog();
    void sheetWrite(const QString &key, const QByteArray &verb, const QString &rest, const QJsonObject &body,
                    const QString &failTitle, std::function<void()> then = {});
    static QString reason(int status, const QByteArray &body);

    GatewayClient *m_client;
    BotModel *m_bots;
    KanbanChipModel m_chips;
    KanbanTaskModel m_tasks;
    Kanban::Board m_snapshot;
    Kanban::Boards m_boardList;
    struct Profile {
        QString name;
        bool isDefault = false;
    };
    QList<Profile> m_profiles;
    QString m_defaultAssignee;  // the board's fallback bot, "" when unset
    QString m_resolvedDefault;  // New Task's first pick
    QString m_board;            // "" is the server's current board
    QHash<QString, QString> m_picks; // the chosen status per board
    QString m_status;
    QString m_search;
    QString m_error;
    QVariantMap m_undo;
    QString m_undoBoard;
    QString m_undoStatus;
    QString m_createError;
    bool m_available = false;
    bool m_shown = false;
    bool m_loading = false;
    bool m_loaded = false;
    bool m_creating = false;
    int m_generation = 0;  // a new gateway or board
    int m_reads = 0;       // a board read in flight is dropped when a write starts
    int m_boardsReads = 0; // the boards read now on screen: an older one is dropped, as the board read is
    int m_tokens = 0;
    qint64 m_profilesAt = 0;
    QTimer m_poll;
    QTimer m_nudge;
    QTimer m_undoTimer;
    QTimer m_detailPoll;
    QString m_openTask;
    QString m_openBoard;
    std::optional<Kanban::Detail> m_detail;
    bool m_detailLoading = false;
    QString m_detailError;
    QString m_estimate;
    int m_opened = 0; // moves whenever the sheet leaves a task, so a late answer can't show the wrong one
    QSet<QString> m_busy;
    QTimer m_logPoll;
    bool m_watchingLog = false;
    bool m_logExists = false;
    bool m_logTruncated = false;
    QString m_log;
    QString m_downloads;
    std::function<void(const QUrl &)> m_opener;
    std::function<QDateTime()> m_now;
    QTimeZone m_zone;
};
