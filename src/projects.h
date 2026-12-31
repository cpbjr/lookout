// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include "sessions.h"

class BotModel;
class GatewayClient;

// A bot's projects (HQ's spec 3x-sessions §3.4 and §4.4). A project is a folder on the computer running Hermes; a chat
// belongs to the project whose folder holds the chat's folder (the longest match), and to none (Home) otherwise.
namespace Projects {

inline const QString HomeKey = QStringLiteral("home");

struct Project {
    QString id;
    QString label;
    QString root;    // its folder; empty for a project without one
    QString profile;
    bool isAuto = false; // a git folder Hermes found, not one someone saved
    // A saved project with no folder of its own (HQ, Dec 26): its id is what it is, and its chats are those the
    // gateway names as members (or that name it), not those that happen to work in a folder of it.
    bool byId = false;
    QSet<QString> members; // chat ids the gateway lists in it (sessionIds), when it lists them
    // Its folder without a trailing slash; a project without a folder "id:<profile>/<id>". Two bots' projects on one
    // folder are one project in the list.
    QString key() const;
};

// A project's own choices (HQ's spec 3x-sessions §3.4): kept here, per gateway and project key, in settings.json.
struct Prefs {
    bool pinsLocal = false; // Pins Stay in Project
    bool keepChats = false; // Keep Chats in This Project
    QString sort;           // "date" (the default), "newest" or "status"
    QString defaultBot;     // a profile, "ask" for Ask Every Time, or empty when nothing was chosen
    QHash<QString, QSet<QString>> pins; // profile -> chat ids pinned in this project only
};

// projects.tree's answer: every project but Home.
QList<Project> fromTree(const QJsonObject &answer, const QString &profile);
// The id of the project that holds `cwd`: the longest folder match, or empty.
QString ownerOf(const QString &cwd, const QList<Project> &projects);
// The project a chat is in: the one the gateway names for it, then a saved project that lists it, then a found one
// that lists it, then the folder (HQ's SessionProjects.owner); null for Home.
const Project *owner(const Sessions::Row &row, const QList<Project> &projects);
// "~/Projects/<slug>" for New Project with no folder typed, and "-2", "-3", … when that's taken.
QString autoFolder(const QString &name, int attempt = 1);
// Case-insensitive, numbers in order ("Site 2" before "Site 10").
bool lessByLabel(const QString &a, const QString &b);

} // namespace Projects

// The Projects list in the sidebar: one row per project, by name, with how many listed chats it holds.
class ProjectModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Row {
        QString key;
        QString label;
        QString root;
        int chats = 0;
        bool selected = false;
    };
    enum Role { KeyRole = Qt::UserRole + 1, LabelRole, RootRole, ChatsRole, SelectedRole };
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

// Reads each bot's projects, makes new ones and moves chats into them. A project is a folder: two bots' projects on
// one folder are one project, and any bot's chat in that folder is in it.
class ProjectList : public QObject {
    Q_OBJECT
    Q_PROPERTY(ProjectModel *model READ model CONSTANT)
    // The project whose chats the list shows, or empty for every chat.
    Q_PROPERTY(QString selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(QString selectedLabel READ selectedLabel NOTIFY selectedChanged)
    Q_PROPERTY(QString selectedRoot READ selectedRoot NOTIFY selectedChanged)
    // How many listed chats are in no project (Home).
    Q_PROPERTY(int homeCount READ homeCount NOTIFY changed)
    Q_PROPERTY(bool creating READ creating NOTIFY creatingChanged)
    Q_PROPERTY(QString createError READ createError NOTIFY creatingChanged)
    // Moves whenever a project choice changes, so QML bindings read them again.
    Q_PROPERTY(int settingsRevision READ settingsRevision NOTIFY settingsChanged)

public:
    ProjectList(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);

    ProjectModel *model() { return &m_model; }
    QString selected() const { return m_selected; }
    QString selectedLabel() const;
    QString selectedRoot() const;
    int homeCount() const { return m_homeCount; }
    bool creating() const { return m_creating; }
    QString createError() const { return m_createError; }
    int settingsRevision() const { return m_settingsRevision; }

    // What settings.json keeps under "projects": each gateway name -> project key -> its choices and pins.
    void setSaved(const QJsonObject &byGateway);
    QJsonObject saved() const { return m_saved; }
    // Which saved gateway's choices are in use.
    void setScope(const QString &gateway);
    // The project choices in HQ's synced "sessions" document, the rest of `remote` kept as it came; and taking them in.
    QJsonObject syncDocument(const QJsonObject &remote) const;
    void adoptSynced(const QJsonObject &doc, int merge);
    bool hasSyncedChoices() const;
    // A project's own choices, and its name (by key).
    Q_INVOKABLE bool pinsLocal(const QString &key) const;
    Q_INVOKABLE bool keepChats(const QString &key) const;
    Q_INVOKABLE QString sort(const QString &key) const;
    Q_INVOKABLE QString defaultBot(const QString &key) const;
    Q_INVOKABLE void setPinsLocal(const QString &key, bool on);
    Q_INVOKABLE void setKeepChats(const QString &key, bool on);
    Q_INVOKABLE void setSort(const QString &key, const QString &sort);
    // A profile, or "ask" for Ask Every Time.
    Q_INVOKABLE void setDefaultBot(const QString &key, const QString &profile);
    // The bot a project's New chat starts with, or "" to ask. With nothing chosen, a gateway with one visible bot
    // has nothing to ask; several bots keep the chooser.
    Q_INVOKABLE QString resolvedDefaultBot(const QString &key) const;
    // The visible bots, then Ask Every Time, as {profile, name} for the Default Bot picker.
    Q_INVOKABLE QVariantList botChoices() const;
    // A chat pinned on this project's page only.
    bool isProjectPinned(const QString &key, const QString &profile, const QString &id) const;
    Q_INVOKABLE void setProjectPinned(const QString &key, const QString &profile, const QString &id, bool pinned);
    // Whether this chat's project keeps its chats off the other lists, and whether any project does.
    bool keepChatOf(const QString &profile, const QString &id) const;
    bool anyKeepChats() const;
    // A project's label by key: Home or its label, or the key itself when it isn't loaded.
    QString labelOf(const QString &key) const;

    // projects.tree for each of these bots, at most once a minute each unless forced.
    void load(const QStringList &profiles, bool force = false);
    // The listed chats, to count each project's and to say where each one is.
    void setRows(const QList<Sessions::Row> &rows);
    // The key of the project a chat is in: Home when none holds its folder.
    QString keyOf(const Sessions::Row &row) const;
    QString keyOf(const QString &profile, const QString &cwd) const;
    // A project by key, any bot's: a project is a folder the bots share.
    const Projects::Project *find(const QString &key) const;
    void reset();

    Q_INVOKABLE void select(const QString &key);
    Q_INVOKABLE void clearSelection() { select({}); }
    // Move to Project's list for a chat: every saved project (not the folders Hermes found), as {key, label, current}.
    Q_INVOKABLE QVariantList targets(const QString &profile, const QString &chatId) const;
    // The question before a move: {title, message}.
    Q_INVOKABLE QVariantMap moveQuestion(const QString &profile, const QString &chatId, const QString &key) const;
    Q_INVOKABLE void move(const QString &profile, const QString &chatId, const QString &key);
    // New Project: the name and folder as typed (Hermes expands ~). With no folder, ~/Projects/<name> is made first.
    // `chatId`, when given, is the chat to move into it once it's made.
    Q_INVOKABLE void create(const QString &profile, const QString &name, const QString &folder, const QString &chatId = {});
    Q_INVOKABLE void clearCreateError();

signals:
    void changed();
    void selectedChanged();
    void creatingChanged();
    void settingsChanged();
    void created(const QString &profile, const QString &key, const QString &chatId);
    void moved(const QString &profile, const QString &chatId, const QString &cwd);
    void notice(const QString &text);

private:
    void rebuild();
    void createAt(const QString &profile, const QString &name, const QString &folder, const QString &chatId, int attempt);
    void createFailed(const QString &reason);
    const Sessions::Row *row(const QString &profile, const QString &chatId) const;
    void reloadScope();
    // Keeps one project's choices in m_saved and tells everyone who reads them.
    void storePrefs(const QString &key, const Projects::Prefs &prefs);
    void syncSaved();

    GatewayClient *m_client;
    BotModel *m_bots;
    ProjectModel m_model;
    QJsonObject m_saved;
    QHash<QString, Projects::Prefs> m_prefs;
    QString m_scope;
    int m_settingsRevision = 0;
    QHash<QString, QList<Projects::Project>> m_byProfile;
    QHash<QString, QDateTime> m_readAt;
    QSet<QString> m_unsupported;
    QList<Sessions::Row> m_rows;
    QString m_selected;
    int m_homeCount = 0;
    bool m_creating = false;
    QString m_createError;
    int m_generation = 0;
};
