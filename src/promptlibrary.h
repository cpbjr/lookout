// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

// HQ's prompt library (PromptLibrary.swift): prompts kept on this computer for every bot and chat. One goes in the
// message box; your own message's menu saves it here. Kept as HQ keeps them, so they travel in HQ's "library"
// document: the JSON of [{id, title, text, updated}], `updated` in seconds since 2001 as Swift writes a date.
class PromptLibrary : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)

public:
    struct Prompt {
        QString id; // a UUID, in capitals as HQ writes it
        QString title; // optional
        QString text;
        QDateTime updated;
        // Its title, else its first line with words (80 characters at most), else "Untitled Prompt".
        QString displayTitle() const;
        // Under the title: the text on one line, its first line left out when that is the title already.
        QString preview() const;
        bool operator==(const Prompt &o) const { return id == o.id && title == o.title && text == o.text && updated == o.updated; }
    };
    struct Deleted {
        int index;
        Prompt prompt;
    };
    enum Role { IdRole = Qt::UserRole + 1, TitleRole, TextRole, DisplayTitleRole, PreviewRole };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_prompts.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_prompts.size()); }
    const QList<Prompt> &prompts() const { return m_prompts; }

    // A new prompt at the top; blank text saves nothing, and the same text twice keeps one, moved to the top.
    Q_INVOKABLE QString add(const QString &title, const QString &text);
    // Edits one in place; blank text deletes it.
    Q_INVOKABLE void update(const QString &id, const QString &title, const QString &text);
    // Deletes it, kept for Undo until the next delete.
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void undoRemove();
    Q_INVOKABLE bool canUndo() const { return !m_deleted.isEmpty(); }
    Q_INVOKABLE void move(int from, int to);
    Q_INVOKABLE bool contains(const QString &text) const;
    Q_INVOKABLE QString textOf(const QString &id) const;
    Q_INVOKABLE QString titleOf(const QString &id) const; // as the list names it
    Q_INVOKABLE QString titleOfRaw(const QString &id) const; // as you wrote it, maybe empty

    // HQ's own data for the list, and the list from it (nullopt-like: false when it can't be read).
    QByteArray toData() const;
    bool fromData(const QByteArray &data);
    void setPrompts(const QList<Prompt> &prompts);

signals:
    void changed();

private:
    QList<Prompt> m_prompts;
    QList<Deleted> m_deleted;
};
