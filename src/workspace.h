// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class GatewayClient;

// Files and Review, under Settings (HQ's spec 3x-morepages §11): a bot's folder on the gateway's computer to browse
// and read, and what changed in it since the last commit. Read-only. Pure parts first, ported from HQ's
// MoreWorkspaceRoot.
namespace Workspace {

struct Entry {
    QString name;
    QString path;
    bool folder = false;
};

// An absolute folder path, trimmed, with no slash at the end ("/" stays "/"); "" for anything else.
QString folder(const QString &raw);
// The folder to show and where it came from: "chosen" here, the "chat" on screen, or the "gateway"'s default.
struct Root {
    QString path;
    QString source;
};
Root resolve(const QString &chosen, const QString &chatFolder, const QString &gatewayDefault);
// "~/Projects/app" inside the gateway user's home; any other folder keeps its whole path.
QString display(const QString &path, const QString &home);
// The home out of the default profile's folder ("/home/me/.hermes" → "/home/me"); "" when it can't tell.
QString home(const QString &defaultProfilePath);
QString parent(const QString &path);
QString name(const QString &path);
// Folders first, then files, by name; a path listed twice is shown once.
QList<Entry> sorted(const QList<Entry> &entries);
// Why a folder can't be read, in words: {title, body}.
QVariantMap folderError(const QString &code, bool chatFolder);
// "Showing the first 512 KB of 2.5 MB."
QString truncatedNotice(qint64 byteSize);
QString fileSize(qint64 bytes);
// "+12 −3"; a zero side left out.
QString counts(int added, int removed);
QString statusLetter(const QString &status);
bool isNotGit(const QString &reason);
// A file read as text first (a text extension, or none); anything else is opened in its app.
bool opensAsText(const QString &name);
// The session's git worktrees from session.worktrees (Hermes 1.0): [{path, branch, repo, subagentId, goal}].
// A row without a path and repo is left out.
QVariantList worktrees(const QJsonObject &answer);

} // namespace Workspace

class WorkspacePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    // "files" or "review".
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(QString root READ root NOTIFY changed)
    Q_PROPERTY(QString rootShown READ rootShown NOTIFY changed)
    // Where the root came from, in words, and "chosen", "chat", "gateway" or "worktree".
    Q_PROPERTY(QString rootLine READ rootLine NOTIFY changed)
    Q_PROPERTY(QString rootSource READ rootSource NOTIFY changed)
    Q_PROPERTY(bool forChat READ forChat NOTIFY changed)
    Q_PROPERTY(bool chosen READ chosen NOTIFY changed)
    // The open chat's git worktrees (Hermes 1.0, session.worktrees), empty on older gateways.
    Q_PROPERTY(QVariantList worktrees READ worktrees NOTIFY worktreesChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    // Files: the folder being looked at, and what's in it.
    Q_PROPERTY(QString dir READ dir NOTIFY changed)
    Q_PROPERTY(QString dirShown READ dirShown NOTIFY changed)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY listChanged)
    // {title, body} when the folder can't be read or there's no folder at all.
    Q_PROPERTY(QVariantMap problem READ problem NOTIFY changed)
    // Review: the changed files [{path, counts, letter, staged}], and whether it's a Git folder at all.
    Q_PROPERTY(QVariantList changes READ changes NOTIFY listChanged)
    Q_PROPERTY(bool notGit READ notGit NOTIFY changed)
    // A file or diff open: {name, path, text, notice, diff, status: "loading" | "ok" | "failed", reason}.
    Q_PROPERTY(QVariantMap file READ file NOTIFY fileChanged)
    Q_PROPERTY(QString opening READ opening NOTIFY fileChanged)
    // Choose Folder…: the folder being looked at and its folders.
    Q_PROPERTY(bool picking READ picking NOTIFY pickChanged)
    Q_PROPERTY(QString pickDir READ pickDir NOTIFY pickChanged)
    Q_PROPERTY(QString pickShown READ pickShown NOTIFY pickChanged)
    Q_PROPERTY(QVariantList pickFolders READ pickFolders NOTIFY pickChanged)
    Q_PROPERTY(QString pickError READ pickError NOTIFY pickChanged)

public:
    explicit WorkspacePage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }
    // Where the chosen folders are kept (per gateway); none keeps them for this run only.
    void setStore(const QString &directory);
    // The chat on screen: its bot, folder, title and session, for "the folder of your chat" and its worktrees.
    void setChat(const QString &profile, const QString &cwd, const QString &title, const QString &sessionId = {});
    void setHome(const QString &home) { m_home = home; }
    // For tests: what opens a downloaded file, and where downloads go.
    void setOpener(std::function<void(const QUrl &)> opener) { m_opener = std::move(opener); }
    void setDownloads(const QString &directory) { m_downloads = directory; }

    QString profile() const { return m_profile; }
    QString mode() const { return m_mode; }
    QString root() const { return m_root.path; }
    QString rootShown() const { return Workspace::display(m_root.path, m_home); }
    QString rootLine() const;
    QString rootSource() const { return m_root.source; }
    bool forChat() const { return m_forChat; }
    bool chosen() const { return m_root.source == QLatin1String("chosen"); }
    QVariantList worktrees() const { return m_worktrees; }
    bool loading() const { return m_loading; }
    QString dir() const { return m_dir; }
    QString dirShown() const { return Workspace::display(m_dir, m_home); }
    bool canGoUp() const;
    QVariantList entries() const;
    QVariantMap problem() const { return m_problem; }
    QVariantList changes() const { return m_changes; }
    bool notGit() const { return m_notGit; }
    QVariantMap file() const { return m_file; }
    QString opening() const { return m_opening; }
    bool picking() const { return m_picking; }
    QString pickDir() const { return m_pickDir; }
    QString pickShown() const { return Workspace::display(m_pickDir, m_home); }
    QVariantList pickFolders() const { return m_pickFolders; }
    QString pickError() const { return m_pickError; }
    QString chosenFor(const QString &profile) const { return m_chosen.value(profile.isEmpty() ? QStringLiteral("default") : profile); }

    // Opens Files or Review for a bot, from its root.
    Q_INVOKABLE void open(const QString &mode, const QString &profile = {});
    // Opens Files or Review for a chat from its menu: that chat's folder only (No Folder Yet when it has none),
    // and returns Back to the chat rather than Settings.
    void openForChat(const QString &mode, const QString &profile, const QString &cwd, const QString &title,
                     const QString &sessionId);
    Q_INVOKABLE void openWorktree(const QString &path);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openDir(const QString &path);
    Q_INVOKABLE void up();
    Q_INVOKABLE void openFile(const QString &path);
    Q_INVOKABLE void openChange(const QString &path, bool staged);
    Q_INVOKABLE void closeFile();
    Q_INVOKABLE void choose();
    Q_INVOKABLE void pickInto(const QString &path);
    Q_INVOKABLE void pickUp();
    Q_INVOKABLE void cancelPick();
    Q_INVOKABLE void useThisFolder();
    Q_INVOKABLE void useChatsFolder();

signals:
    void changed();
    void listChanged();
    void worktreesChanged();
    void fileChanged();
    void pickChanged();
    void notice(const QString &text);

private:
    void start();
    void readDir(const QString &path);
    void readReview();
    void readWorktrees();
    void readPick(const QString &path);
    void downloadAndOpen(const QString &path);
    void openWorkbook(const QString &path);
    void saveStore() const;
    QString chatFolderFor(const QString &profile) const;

    QPointer<GatewayClient> m_client;
    std::function<void(const QUrl &)> m_opener;
    QString m_downloads;
    QString m_store;
    QHash<QString, QString> m_chosen; // profile → folder
    QString m_chatProfile;
    QString m_chatCwd;
    QString m_chatTitle;
    QString m_chatSession;
    bool m_forChat = false;
    QString m_home;
    QString m_profile = QStringLiteral("default");
    QString m_mode = QStringLiteral("files");
    Workspace::Root m_root;
    QVariantList m_worktrees;
    bool m_loading = false;
    QString m_dir;
    QList<Workspace::Entry> m_entries;
    QVariantMap m_problem;
    QVariantList m_changes;
    bool m_notGit = false;
    QVariantMap m_file;
    QString m_opening;
    bool m_picking = false;
    QString m_pickDir;
    QVariantList m_pickFolders;
    QString m_pickError;
    int m_generation = 0;
    int m_worktreeGeneration = 0;
    int m_fileGeneration = 0;
    int m_pickGeneration = 0;
};
