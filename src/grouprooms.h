// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>

#include "groups.h"

class BotModel;
class GatewayClient;

// The group chats in the chats list, newest first.
class RoomListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString key;
        QString name;
        QString line;
        QString time;
        QStringList faces; // up to three members' heads
        bool unread = false;
        bool working = false;
        bool current = false;
        double lastAt = 0;
    };
    enum Role { KeyRole = Qt::UserRole + 1, NameRole, LineRole, TimeRole, FacesRole, UnreadRole, WorkingRole, CurrentRole };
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

// The open group chat: your messages and each member's, with its name and head.
class RoomMessageModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString id;
        QString kind; // "user", "member" or "scheduled"
        QString name; // who said it, as the room shows it
        QString head; // a member's head
        QString text; // Markdown for a member, plain words for you
        QString time;
        QString undelivered; // why your send didn't go, if it didn't
        bool first = true;   // the first of a run from one speaker
    };
    enum Role { IdRole = Qt::UserRole + 1, KindRole, NameRole, HeadRole, TextRole, TimeRole, UndeliveredRole, FirstRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    // New rows after the old ones are added; anything else redraws the list.
    void set(const QList<Row> &rows);
    const QList<Row> &rows() const { return m_rows; }

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

// One gateway's group chats, as HQ's HostedRooms keeps them: listed per bot profile (`groups.list`), each room's
// log read from its cursor (`groups.log`), who is working read while a room is open or busy (`groups.state`),
// every 2 s as Hermes Desktop polls, sooner when `groups.changed` says a room moved.
class GroupRooms : public QObject {
    Q_OBJECT
    Q_PROPERTY(RoomListModel *rooms READ rooms CONSTANT)
    Q_PROPERTY(RoomMessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(QString openKey READ openKey NOTIFY openChanged)
    Q_PROPERTY(QString openName READ openName NOTIFY openChanged)
    Q_PROPERTY(QStringList openFaces READ openFaces NOTIFY openChanged)
    Q_PROPERTY(QStringList openMembers READ openMembers NOTIFY openChanged)
    Q_PROPERTY(QString openLine READ openLine NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool creating READ creating NOTIFY creatingChanged)
    // What waits on you in the open room: [{id, name, head, command, description, canAllow, canDeny, approval}].
    Q_PROPERTY(QVariantList openPending READ openPending NOTIFY stateChanged)
    // The bots stopped at the room's round limit; Continue lets them go on.
    Q_PROPERTY(bool openPaused READ openPaused NOTIFY stateChanged)
    Q_PROPERTY(QString openPurpose READ openPurpose NOTIFY openChanged)
    Q_PROPERTY(QString openNotes READ openNotes NOTIFY openChanged)

public:
    GroupRooms(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);

    RoomListModel *rooms() { return &m_list; }
    RoomMessageModel *messages() { return &m_messages; }
    QString openKey() const { return m_open; }
    QString openName() const;
    QStringList openFaces() const;
    QStringList openMembers() const;
    QString openLine() const;
    bool running() const;
    bool creating() const { return m_creating; }
    QVariantList openPending() const;
    bool openPaused() const { return !m_runtime.value(m_open).pausedAt.isEmpty(); }
    QString openPurpose() const { return m_runtime.value(m_open).context.purpose; }
    QString openNotes() const { return m_runtime.value(m_open).context.notes; }

    // A new socket: every bot's rooms are listed again (a gateway that said "no such method" may have been updated).
    void connectionReady();
    // Another gateway, or none: the rooms go.
    void reset();
    // A `groups.changed` broadcast.
    void changed(const QJsonObject &payload);
    // The bots were read again: the list's names and heads follow.
    void botsChanged();
    // Lists every bot profile's rooms, at most once a minute unless forced.
    void refresh(bool force = false);

    Q_INVOKABLE void open(const QString &key);
    Q_INVOKABLE void close();
    // Your words to the open room. False when nothing was sent.
    Q_INVOKABLE bool send(const QString &text);
    // Try Again on a send that didn't go, under its first id, so one that did reach the room isn't posted twice.
    Q_INVOKABLE void retry(const QString &id);
    // A send that didn't go leaves the room.
    Q_INVOKABLE void discard(const QString &id);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void rename(const QString &key, const QString &name);
    // Delete Group Chat: the gateway disbands it, for every device.
    Q_INVOKABLE void remove(const QString &key);
    // New Group Chat on the gateway, owned by the default bot, with 2 to 6 of these profiles.
    Q_INVOKABLE void create(const QString &name, const QStringList &profiles);
    Q_INVOKABLE void setUnread(const QString &key, bool unread);
    // Allow Once or Deny for a member's approval in the open room (groups.approve).
    Q_INVOKABLE void approve(const QString &id, bool allow);
    // Lets the bots go on after the room's round limit (groups.continue).
    Q_INVOKABLE void continueRound();
    // What the open room is for and its shared notes (groups.context): 500 characters and 4,096 bytes at most.
    Q_INVOKABLE bool setContext(const QString &purpose, const QString &notes);
    Q_INVOKABLE QString nameOf(const QString &key) const;

    // For tests: how often an open or busy room is read.
    void setPollInterval(int ms) { m_poll.setInterval(ms); }

signals:
    void openChanged();
    void stateChanged();
    void creatingChanged();
    void created(const QString &key);
    // Something the app tried and the gateway refused, in words for a notice.
    void failed(const QString &words);
    // A member's reply in a room that isn't on screen.
    void replied(const QString &room, const QString &speaker, const QString &text);

private:
    struct Runtime {
        bool running = false;
        QString turn; // the member on turn
        QHash<QString, QString> undelivered;
        bool unread = false;
        bool reading = false; // a groups.log read is going
        bool readOnce = false;
        QList<Groups::PendingAction> pending;
        QString pausedAt;
        Groups::Context context;
    };
    void list(const QStringList &owners, int generation);
    void upsert(const Groups::Room &fresh);
    void pull(const QString &key);
    void readState(const QString &key);
    void deliver(const QString &key, const QString &id, const QString &text, const QString &thread);
    void tick();
    void updatePolling();
    void redrawList();
    void redrawOpen();
    QString speakerName(const QString &profile, const QList<Groups::Member> &members) const;
    QString headOf(const QString &profile) const;
    static QString words(const QJsonObject &error);

    GatewayClient *m_client;
    BotModel *m_bots;
    RoomListModel m_list;
    RoomMessageModel m_messages;
    QHash<QString, Groups::Room> m_rooms;
    QHash<QString, Runtime> m_runtime;
    QSet<QString> m_unsupported;
    QHash<QString, QString> m_pendingCreates; // name + profiles -> the room id asked for
    QString m_open;
    QTimer m_poll;
    qint64 m_listedAt = 0;
    bool m_listing = false;
    bool m_creating = false;
    int m_generation = 0;
};
