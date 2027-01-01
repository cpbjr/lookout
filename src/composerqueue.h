// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
#include <QString>

// Messages waiting for the running reply to end (HQ's spec 3x-composer, §15 and §16). They go out one at a
// time, oldest first, when the chat is idle. Stop pauses the queue, and Resume, Send now or a new message
// starts it again. One row at a time can be edited, and the queue waits behind it meanwhile.
class QueueModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(QString editingId READ editingId NOTIFY changed)

public:
    enum Role { IdRole = Qt::UserRole + 1, TextRole, SendingRole, EditingRole, SteerableRole, AttachmentCountRole };
    struct Item {
        QString id;
        QString text;
        QJsonArray attachments = {}; // photos and files that go with it, uploaded already (attachments.h)
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_items.size()); }
    bool isEmpty() const { return m_items.isEmpty(); }
    bool paused() const { return m_paused; }
    QString editingId() const { return m_editingId; }
    QString sendingId() const { return m_sendingId; }
    const Item &first() const { return m_items.first(); }
    const QList<Item> &items() const { return m_items; }
    int indexOf(const QString &id) const;
    QString textOf(const QString &id) const;

    // Adds a message at the end, or at the front, and gives its id.
    QString add(const QString &text, bool atFront = false, const QJsonArray &attachments = {});
    void remove(const QString &id);
    Item takeFirst();
    const Item *item(const QString &id) const;
    void moveToFront(const QString &id);
    void move(int from, int to);
    void setText(const QString &id, const QString &text);
    // Pausing an empty queue does nothing: there's nothing to hold back.
    void setPaused(bool paused);
    void setEditingId(const QString &id);
    void setSendingId(const QString &id);
    void clear();

    // The rows, for the file that keeps them across a restart.
    QJsonArray toJson() const;
    void fromJson(const QJsonArray &rows);

    // A slash command: `/` and a word, then a space or the end (`^\/[^\s/]*(?:\s|$)`).
    static bool isSlashCommand(const QString &text);
    // Plain words, with no command: what may go into a running reply.
    static bool steerable(const QString &text);

signals:
    void changed();

private:
    void rowChanged(const QString &id);

    QList<Item> m_items;
    bool m_paused = false;
    QString m_editingId;
    QString m_sendingId;
    int m_next = 1;
};
