// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>

// What a bot is asking you besides a command to run (HQ's spec 1x-questions): its questions (clarify),
// and the prompts for a value: the sudo password, a key, a password manager's master password, a login
// to save, a one-time code. Numbered with the approvals, so each card has a name of its own.
//
// Typed values are never kept here: they go from the field straight to the gateway.
class PromptModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { NumberRole = Qt::UserRole + 1, MethodRole, GatewayRole, ParamsRole, QuestionsRole, SendingRole };
    struct Prompt {
        int number = 0;
        QString gateway;    // the saved gateway that asked
        QJsonValue id;      // the server request's id, which answers it on any of that gateway's sockets
        QString method;     // clarify, sudo, secret, vault.unlock_prompt, vault.save_login or vault.code
        QString sessionId;  // the chat's runtime id
        QJsonObject params;
        QJsonArray questions; // clarify only, normalised
        bool sending = false; // an answer is on its way, so the card takes no second one
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_items.size()); }

    void append(const Prompt &prompt);
    void removeAt(int row);
    // Tells the views that the row's params or sending state changed.
    void touch(int row);
    int rowOfNumber(int number) const;
    int rowOfId(const QString &gateway, const QJsonValue &id) const;
    Prompt &operator[](int row) { return m_items[row]; }
    const QList<Prompt> &items() const { return m_items; }

    // The methods a card answers. Any other server request gets a refusal (or none, for the panes).
    static bool shown(const QString &method);
    // A clarify's questions as HQ keeps them (spec 1x, §4.3): a blank id or question is dropped, a blank
    // choice too, and a question with no choice left is an open one. Each comes back as
    // {qid, question, multi, choices: [{label, recommended}], answer}, where answer is a replay's lock.
    static QJsonArray normalisedQuestions(const QJsonObject &params);

signals:
    void countChanged();

private:
    QList<Prompt> m_items;
};
