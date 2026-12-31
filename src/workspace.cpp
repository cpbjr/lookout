// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "workspace.h"
#include "sheets.h"
#include "workbook.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrlQuery>
#include <algorithm>

#include "attachments.h"
#include "diagnostics.h"
#include "gatewayclient.h"

namespace Workspace {

QString folder(const QString &raw) {
    QString path = raw.trimmed();
    if (!path.startsWith(u'/'))
        return {};
    while (path.size() > 1 && path.endsWith(u'/'))
        path.chop(1);
    return path;
}

Root resolve(const QString &chosen, const QString &chatFolder, const QString &gatewayDefault) {
    if (!folder(chosen).isEmpty())
        return {folder(chosen), QStringLiteral("chosen")};
    if (!folder(chatFolder).isEmpty())
        return {folder(chatFolder), QStringLiteral("chat")};
    if (!folder(gatewayDefault).isEmpty())
        return {folder(gatewayDefault), QStringLiteral("gateway")};
    return {};
}

QString display(const QString &path, const QString &home) {
    QString value = path.trimmed();
    while (value.size() > 1 && value.endsWith(u'/'))
        value.chop(1);
    if (home.isEmpty() || !value.startsWith(u'/'))
        return value;
    if (value == home)
        return QStringLiteral("~");
    return value.startsWith(home + u'/') ? QStringLiteral("~") + value.mid(home.size()) : value;
}

QString home(const QString &defaultProfilePath) {
    const QString path = defaultProfilePath.trimmed();
    const qsizetype at = path.indexOf(QLatin1String("/.hermes"));
    if (!path.startsWith(u'/') || at <= 0)
        return {};
    const QString after = path.mid(at + 8);
    if (!after.isEmpty() && !after.startsWith(u'/'))
        return {};
    return path.left(at);
}

QString parent(const QString &path) {
    const QString f = folder(path);
    if (f.isEmpty() || f == QLatin1String("/"))
        return {};
    const qsizetype slash = f.lastIndexOf(u'/');
    return slash <= 0 ? QStringLiteral("/") : f.left(slash);
}

QString name(const QString &path) {
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    return parts.isEmpty() ? QStringLiteral("/") : parts.last();
}

QList<Entry> sorted(const QList<Entry> &entries) {
    QList<Entry> out;
    QSet<QString> seen;
    for (const Entry &e : entries)
        if (!e.path.isEmpty() && !seen.contains(e.path)) {
            seen.insert(e.path);
            out.append(e);
        }
    std::stable_sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        if (a.folder != b.folder)
            return a.folder;
        return QString::localeAwareCompare(a.name.toLower(), b.name.toLower()) < 0;
    });
    return out;
}

QVariantMap folderError(const QString &code, bool chatFolder) {
    const QString reason = code.trimmed();
    const auto starts = [&](const QString &word) {
        if (!reason.startsWith(word))
            return false;
        if (reason.size() == word.size())
            return true;
        const QChar next = reason.at(word.size());
        return !(next.isLetterOrNumber() || next == u'_');
    };
    const QString host = QObject::tr("the computer running Hermes");
    if (starts(QStringLiteral("ENOENT")))
        return {{"title", QObject::tr("Folder Not Found")},
                {"body", chatFolder ? QObject::tr("This chat’s folder no longer exists on %1.").arg(host)
                                    : QObject::tr("This folder no longer exists on %1.").arg(host)}};
    if (starts(QStringLiteral("EACCES")) || starts(QStringLiteral("EPERM")))
        return {{"title", QObject::tr("Can’t Open This Folder")},
                {"body", chatFolder ? QObject::tr("The computer running Hermes doesn’t allow Lookout to read this chat’s folder.")
                                    : QObject::tr("The computer running Hermes doesn’t allow Lookout to read this folder.")}};
    if (starts(QStringLiteral("ENOTDIR")))
        return {{"title", QObject::tr("Not a Folder")},
                {"body", chatFolder ? QObject::tr("This chat’s folder is a file on %1, not a folder.").arg(host)
                                    : QObject::tr("This folder is a file on %1, not a folder.").arg(host)}};
    return {{"title", QObject::tr("Couldn’t Read This Folder")},
            {"body", reason.isEmpty() ? QObject::tr("The computer running Hermes did not say why.") : reason}};
}

QString fileSize(qint64 bytes) {
    if (bytes >= 1024 * 1024) {
        QString text = QString::number(double(bytes) / 1048576.0, 'f', 1);
        if (text.endsWith(QLatin1String(".0")))
            text.chop(2);
        return text + QStringLiteral(" MB");
    }
    return QString::number(qRound(double(bytes) / 1024.0)) + QStringLiteral(" KB");
}

QString truncatedNotice(qint64 byteSize) {
    if (byteSize > 512 * 1024)
        return QObject::tr("Showing the first %1 KB of %2.").arg(512).arg(fileSize(byteSize));
    return QObject::tr("Showing the first %1 KB.").arg(512);
}

QString counts(int added, int removed) {
    const int add = std::max(0, added), remove = std::max(0, removed);
    if (add > 0 && remove > 0)
        return QStringLiteral("+%1 −%2").arg(add).arg(remove);
    if (remove > 0)
        return QStringLiteral("−%1").arg(remove);
    return QStringLiteral("+%1").arg(add);
}

QString statusLetter(const QString &status) {
    const QString letter = status.trimmed().toUpper();
    static const QStringList known{"M", "A", "D", "R", "C", "U", "?"};
    return known.contains(letter) ? letter : QStringLiteral("M");
}

bool isNotGit(const QString &reason) {
    const QString text = reason.toLower();
    return text.contains(QLatin1String("not a git repository")) || text.contains(QLatin1String("not a git repo"));
}

bool opensAsText(const QString &fileName) {
    const QString base = name(fileName);
    const qsizetype dot = base.lastIndexOf(u'.');
    if (dot <= 0 || dot == base.size() - 1)
        return true; // Makefile, LICENSE, .bashrc
    static const QSet<QString> text{"md", "markdown", "mdx", "txt", "text", "log", "json", "jsonl", "yaml", "yml", "toml",
                                    "ini", "cfg", "conf", "xml", "py", "js", "mjs", "cjs", "ts", "tsx", "jsx", "sh", "zsh",
                                    "bash", "swift", "rb", "go", "rs", "java", "kt", "c", "h", "cc", "cpp", "hpp", "css",
                                    "scss", "sql", "html", "htm", "csv", "tsv", "env", "gitignore", "lock", "qml", "cmake"};
    return text.contains(base.mid(dot + 1).toLower());
}

QVariantList worktrees(const QJsonObject &answer) {
    QVariantList out;
    for (const QJsonValue &value : answer.value("worktrees").toArray()) {
        const QJsonObject item = value.toObject();
        const QString path = item.value("path").toString().trimmed();
        const QString repo = item.value("repo").toString().trimmed();
        if (path.isEmpty() || repo.isEmpty())
            continue;
        out.append(QVariantMap{{"path", path},
                               {"branch", item.value("branch").toString().trimmed()},
                               {"repo", repo},
                               {"subagentId", item.value("subagent_id").toString().trimmed()},
                               {"goal", item.value("goal").toString().trimmed()}});
    }
    return out;
}

} // namespace Workspace

namespace {
QUrlQuery query(std::initializer_list<QPair<QString, QString>> items, const QString &profile) {
    QUrlQuery q;
    for (const auto &[k, v] : items)
        q.addQueryItem(k, v);
    if (!profile.isEmpty() && profile != QLatin1String("default"))
        q.addQueryItem(QStringLiteral("profile"), profile);
    return q;
}
QString detail(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString words = json.value("detail").isString() ? json.value("detail").toString() : json.value("error").toString();
    return words.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : words;
}
} // namespace

void WorkspacePage::setStore(const QString &directory) {
    m_store = directory;
    m_chosen.clear();
    if (m_store.isEmpty())
        return;
    QFile in(m_store + QStringLiteral("/files-roots.json"));
    if (!in.open(QIODevice::ReadOnly))
        return;
    const QJsonObject json = QJsonDocument::fromJson(in.readAll()).object();
    for (auto it = json.begin(); it != json.end(); ++it)
        if (!Workspace::folder(it.value().toString()).isEmpty())
            m_chosen.insert(it.key(), Workspace::folder(it.value().toString()));
}

void WorkspacePage::saveStore() const {
    if (m_store.isEmpty())
        return;
    QDir().mkpath(m_store);
    QJsonObject json;
    for (auto it = m_chosen.begin(); it != m_chosen.end(); ++it)
        json.insert(it.key(), it.value());
    QSaveFile out(m_store + QStringLiteral("/files-roots.json"));
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(json).toJson());
        out.commit();
    }
}

void WorkspacePage::setChat(const QString &profile, const QString &cwd, const QString &title, const QString &sessionId) {
    m_chatProfile = profile.isEmpty() ? QStringLiteral("default") : profile;
    m_chatCwd = cwd;
    m_chatTitle = title;
    m_chatSession = sessionId;
}

QString WorkspacePage::chatFolderFor(const QString &profile) const {
    return m_chatProfile == profile ? Workspace::folder(m_chatCwd) : QString();
}

QString WorkspacePage::rootLine() const {
    if (m_root.source == QLatin1String("chosen"))
        return tr("Folder you chose");
    if (m_root.source == QLatin1String("chat"))
        return m_chatTitle.trimmed().isEmpty() ? tr("The folder of your last chat") : tr("The folder of “%1”").arg(m_chatTitle.trimmed());
    if (m_root.source == QLatin1String("gateway"))
        return tr("The default folder on the computer running Hermes");
    if (m_root.source == QLatin1String("worktree"))
        return tr("Session worktree");
    return {};
}

bool WorkspacePage::canGoUp() const {
    return !m_dir.isEmpty() && m_dir != m_root.path && m_dir.startsWith(m_root.path);
}

QVariantList WorkspacePage::entries() const {
    QVariantList out;
    for (const Workspace::Entry &e : m_entries)
        out.append(QVariantMap{{"name", e.name}, {"path", e.path}, {"folder", e.folder}});
    return out;
}

void WorkspacePage::open(const QString &mode, const QString &profile) {
    m_forChat = false;
    m_mode = mode == QLatin1String("review") ? QStringLiteral("review") : QStringLiteral("files");
    if (!profile.isEmpty())
        m_profile = profile;
    closeFile();
    cancelPick();
    readWorktrees();
    start();
}

void WorkspacePage::openForChat(const QString &mode, const QString &profile, const QString &cwd, const QString &title,
                                const QString &sessionId) {
    m_forChat = true;
    m_mode = mode == QLatin1String("review") ? QStringLiteral("review") : QStringLiteral("files");
    m_profile = profile.isEmpty() ? QStringLiteral("default") : profile;
    m_chatProfile = m_profile;
    m_chatCwd = cwd;
    m_chatTitle = title;
    m_chatSession = sessionId;
    closeFile();
    cancelPick();
    readWorktrees();
    start();
}

void WorkspacePage::openWorktree(const QString &path) {
    const QString folder = Workspace::folder(path);
    if (folder.isEmpty() || !m_client)
        return;
    m_mode = QStringLiteral("files");
    m_root = {folder, QStringLiteral("worktree")};
    m_dir = folder;
    m_problem.clear();
    m_entries.clear();
    m_changes.clear();
    m_notGit = false;
    closeFile();
    emit changed();
    emit listChanged();
    readDir(folder);
}

void WorkspacePage::refresh() {
    if (m_root.path.isEmpty())
        return start();
    if (m_mode == QLatin1String("review"))
        readReview();
    else
        readDir(m_dir.isEmpty() ? m_root.path : m_dir);
}

void WorkspacePage::start() {
    if (!m_client)
        return;
    m_problem.clear();
    m_entries.clear();
    m_changes.clear();
    m_notGit = false;
    const QString chosenFolder = m_forChat ? QString() : chosenFor(m_profile);
    const QString chat = chatFolderFor(m_profile);
    const int generation = ++m_generation;
    const auto go = [this](const Workspace::Root &root) {
        m_root = root;
        m_dir = root.path;
        if (root.path.isEmpty()) {
            m_loading = false;
            if (m_forChat) {
                m_problem = {{"title", tr("No Folder Yet")},
                             {"body", m_mode == QLatin1String("review")
                                          ? tr("This chat has no folder on your gateway yet. Its changes show here once it has one.")
                                          : tr("This chat has no folder on your gateway yet. Its files show here once it has one.")}};
            } else {
                m_problem = {{"title", tr("No Folder")}, {"body", tr("Choose a folder on the computer running Hermes to look in.")}};
            }
            emit changed();
            emit listChanged();
            return;
        }
        emit changed();
        if (m_mode == QLatin1String("review"))
            readReview();
        else
            readDir(root.path);
    };
    if (m_forChat) {
        if (!chat.isEmpty())
            return go(Workspace::resolve({}, chat, {}));
        return go({});
    }
    if (!chosenFolder.isEmpty() || !chat.isEmpty())
        return go(Workspace::resolve(chosenFolder, chat, {}));
    m_loading = true;
    emit changed();
    m_client->get(QStringLiteral("/api/fs/default-cwd"), query({}, m_profile), [this, generation, go](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        go(Workspace::resolve({}, {}, status == 200 ? QJsonDocument::fromJson(body).object().value("cwd").toString() : QString()));
    });
}

void WorkspacePage::readDir(const QString &path) {
    if (!m_client)
        return;
    m_loading = true;
    m_problem.clear();
    emit changed();
    const int generation = ++m_generation;
    m_client->get(QStringLiteral("/api/fs/list"), query({{QStringLiteral("path"), path}}, m_profile),
                  [this, generation, path](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const bool chatFolder = m_root.source == QLatin1String("chat") && path == m_root.path;
        if (status != 200 || json.contains("error")) {
            m_entries.clear();
            const QString code = json.value("error").isString() ? json.value("error").toString() : detail(status, body);
            m_problem = Workspace::folderError(Diagnostics::redact(code), chatFolder);
            emit changed();
            emit listChanged();
            return;
        }
        QList<Workspace::Entry> entries;
        for (const QJsonValue &value : json.value("entries").toArray()) {
            const QJsonObject e = value.toObject();
            entries.append({e.value("name").toString(), e.value("path").toString(), e.value("isDirectory").toBool()});
        }
        m_dir = path;
        m_entries = Workspace::sorted(entries);
        emit changed();
        emit listChanged();
    });
}

void WorkspacePage::readWorktrees() {
    const int generation = ++m_worktreeGeneration;
    if (!m_client || m_chatSession.isEmpty() || m_chatProfile != m_profile) {
        if (!m_worktrees.isEmpty()) {
            m_worktrees.clear();
            emit worktreesChanged();
        }
        return;
    }
    if (!m_worktrees.isEmpty()) {
        m_worktrees.clear();
        emit worktreesChanged();
    }
    m_client->call(QStringLiteral("session.worktrees"), QJsonObject{{"session_id", m_chatSession}, {"profile", m_chatProfile}},
                   [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_worktreeGeneration)
            return;
        const QVariantList next = error.isEmpty() ? Workspace::worktrees(result.toObject()) : QVariantList{};
        if (next != m_worktrees) {
            m_worktrees = next;
            emit worktreesChanged();
        }
    });
}

void WorkspacePage::openDir(const QString &path) {
    if (!Workspace::folder(path).isEmpty())
        readDir(Workspace::folder(path));
}

void WorkspacePage::up() {
    if (canGoUp())
        readDir(Workspace::parent(m_dir));
}

void WorkspacePage::readReview() {
    if (!m_client)
        return;
    m_loading = true;
    m_problem.clear();
    m_notGit = false;
    emit changed();
    const int generation = ++m_generation;
    m_client->get(QStringLiteral("/api/git/review/list"),
                  query({{QStringLiteral("path"), m_root.path}, {QStringLiteral("scope"), QStringLiteral("uncommitted")}}, m_profile),
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        m_changes.clear();
        if (status != 200) {
            const QString reason = detail(status, body);
            m_notGit = Workspace::isNotGit(reason);
            if (!m_notGit)
                m_problem = {{"title", tr("Couldn’t Read Changes")}, {"body", Diagnostics::redact(reason)}};
            emit changed();
            emit listChanged();
            return;
        }
        QSet<QString> seen;
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("files").toArray()) {
            const QJsonObject f = value.toObject();
            const bool staged = f.value("staged").toBool();
            const QString path = f.value("path").toString();
            const QString key = (staged ? QStringLiteral("1|") : QStringLiteral("0|")) + path;
            if (path.isEmpty() || seen.contains(key))
                continue;
            seen.insert(key);
            m_changes.append(QVariantMap{{"path", path}, {"counts", Workspace::counts(f.value("added").toInt(), f.value("removed").toInt())},
                                         {"letter", Workspace::statusLetter(f.value("status").toString())}, {"staged", staged}});
        }
        emit changed();
        emit listChanged();
    });
}

void WorkspacePage::openFile(const QString &path) {
    if (!m_client || path.isEmpty())
        return;
    if (Workbook::isWorkbook(path))
        return openWorkbook(path);
    if (!Workspace::opensAsText(path))
        return downloadAndOpen(path);
    m_file = {{"name", Workspace::name(path)}, {"path", path}, {"text", QString()}, {"notice", QString()},
              {"diff", false}, {"status", QStringLiteral("loading")}};
    emit fileChanged();
    const int generation = ++m_fileGeneration;
    m_client->get(QStringLiteral("/api/fs/read-text"), query({{QStringLiteral("path"), path}}, m_profile),
                  [this, generation, path](int status, const QByteArray &body) {
        if (generation != m_fileGeneration || m_file.isEmpty())
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status == 200 && json.value("binary").toBool()) {
            closeFile();
            return downloadAndOpen(path);
        }
        if (status != 200) {
            m_file.insert("status", QStringLiteral("failed"));
            m_file.insert("reason", Diagnostics::redact(detail(status, body)));
        } else {
            m_file.insert("status", QStringLiteral("ok"));
            m_file.insert("text", json.value("text").toString());
            if (Sheets::isSheet(path))
                m_file.insert("sheet", Sheets::view(json.value("text").toString(), path));
            if (json.value("truncated").toBool())
                m_file.insert("notice", Workspace::truncatedNotice(qint64(json.value("byteSize").toDouble())));
        }
        emit fileChanged();
    });
}

void WorkspacePage::openChange(const QString &path, bool staged) {
    if (!m_client || path.isEmpty())
        return;
    m_file = {{"name", Workspace::name(path)}, {"path", path}, {"text", QString()}, {"notice", QString()},
              {"diff", true}, {"status", QStringLiteral("loading")}};
    emit fileChanged();
    const int generation = ++m_fileGeneration;
    m_client->get(QStringLiteral("/api/git/review/diff"),
                  query({{QStringLiteral("path"), m_root.path}, {QStringLiteral("file"), path},
                         {QStringLiteral("scope"), QStringLiteral("uncommitted")},
                         {QStringLiteral("staged"), staged ? QStringLiteral("true") : QStringLiteral("false")}}, m_profile),
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_fileGeneration || m_file.isEmpty())
            return;
        if (status != 200) {
            m_file.insert("status", QStringLiteral("failed"));
            m_file.insert("reason", Diagnostics::redact(detail(status, body)));
        } else {
            m_file.insert("status", QStringLiteral("ok"));
            m_file.insert("text", QJsonDocument::fromJson(body).object().value("diff").toString());
        }
        emit fileChanged();
    });
}

void WorkspacePage::closeFile() {
    ++m_fileGeneration;
    if (m_file.isEmpty())
        return;
    m_file.clear();
    emit fileChanged();
}

// A workbook in the grid (HQ 2's workbook preview): fetched whole, read here, never written. One that can't be read
// opens in its own app instead, with the reason said.
void WorkspacePage::openWorkbook(const QString &path) {
    m_file = {{"name", Workspace::name(path)}, {"path", path}, {"text", QString()}, {"notice", QString()},
              {"diff", false}, {"status", QStringLiteral("loading")}};
    emit fileChanged();
    const int generation = ++m_fileGeneration;
    m_client->download(QStringLiteral("/api/fs/download"), query({{QStringLiteral("path"), path}}, m_profile), Workbook::MaxBytes,
                       [this, generation, path](int status, const QByteArray &body) {
        if (generation != m_fileGeneration || m_file.isEmpty())
            return;
        if (status != 200) {
            m_file.insert("status", QStringLiteral("failed"));
            m_file.insert("reason", status == 413 ? Workbook::tooLarge()
                                                  : Diagnostics::redact(detail(status, body)));
            emit fileChanged();
            return;
        }
        const QVariantMap book = Workbook::read(body);
        if (!book.contains("sheets")) {
            m_file.insert("status", QStringLiteral("failed"));
            m_file.insert("reason", book.value("error").toString());
            emit fileChanged();
            return;
        }
        const QVariantList sheets = book.value("sheets").toList();
        m_file.insert("status", QStringLiteral("ok"));
        m_file.insert("workbook", sheets);
        m_file.insert("sheet", sheets.first());
        emit fileChanged();
    });
}

void WorkspacePage::downloadAndOpen(const QString &path) {
    const QString label = Workspace::name(path);
    m_opening = path;
    emit fileChanged();
    m_client->download(QStringLiteral("/api/fs/download"), query({{QStringLiteral("path"), path}}, m_profile), 32 * 1024 * 1024,
                       [this, path, label](int status, const QByteArray &body) {
        m_opening.clear();
        emit fileChanged();
        if (status != 200) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. %2").arg(label, status == 413 ? tr("It's over 32 MB.") : detail(status, body))));
            return;
        }
        const QString base = m_downloads.isEmpty()
                                 ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lookout/files")
                                 : m_downloads;
        const QString folder = base + u'/' + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
        QDir().mkpath(folder);
        const QString file = folder + u'/' + Attachments::safeName(label);
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. %2").arg(label, out.errorString())));
            return;
        }
        QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
        const QUrl url = QUrl::fromLocalFile(file);
        if (m_opener)
            m_opener(url);
        else
            QDesktopServices::openUrl(url);
    });
}

void WorkspacePage::choose() {
    m_picking = true;
    const QString start = Workspace::parent(m_root.path);
    readPick(start.isEmpty() ? (m_root.path.isEmpty() ? QStringLiteral("/") : m_root.path) : start);
}

void WorkspacePage::readPick(const QString &path) {
    if (!m_client)
        return;
    m_pickDir = path;
    m_pickError.clear();
    emit pickChanged();
    const int generation = ++m_pickGeneration;
    m_client->get(QStringLiteral("/api/fs/list"), query({{QStringLiteral("path"), path}}, m_profile),
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_pickGeneration || !m_picking)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_pickFolders.clear();
        if (status != 200 || json.contains("error")) {
            const QString code = json.value("error").isString() ? json.value("error").toString() : detail(status, body);
            m_pickError = Workspace::folderError(Diagnostics::redact(code), false).value("body").toString();
        } else {
            QList<Workspace::Entry> folders;
            for (const QJsonValue &value : json.value("entries").toArray()) {
                const QJsonObject e = value.toObject();
                if (e.value("isDirectory").toBool())
                    folders.append({e.value("name").toString(), e.value("path").toString(), true});
            }
            for (const Workspace::Entry &e : Workspace::sorted(folders))
                m_pickFolders.append(QVariantMap{{"name", e.name}, {"path", e.path}});
        }
        emit pickChanged();
    });
}

void WorkspacePage::pickInto(const QString &path) {
    if (m_picking && !Workspace::folder(path).isEmpty())
        readPick(Workspace::folder(path));
}

void WorkspacePage::pickUp() {
    if (m_picking && !Workspace::parent(m_pickDir).isEmpty())
        readPick(Workspace::parent(m_pickDir));
}

void WorkspacePage::cancelPick() {
    ++m_pickGeneration;
    if (!m_picking)
        return;
    m_picking = false;
    m_pickFolders.clear();
    emit pickChanged();
}

void WorkspacePage::useThisFolder() {
    if (!m_picking || Workspace::folder(m_pickDir).isEmpty())
        return;
    m_chosen.insert(m_profile, Workspace::folder(m_pickDir));
    saveStore();
    cancelPick();
    start();
}

void WorkspacePage::useChatsFolder() {
    bool removed = false;
    if (!m_forChat) {
        removed = m_chosen.remove(m_profile);
        if (removed)
            saveStore();
    }
    if (removed || m_root.source == QLatin1String("worktree"))
        start();
}
