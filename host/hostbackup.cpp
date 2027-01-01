// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostarchive.h"
#include "hostserver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>

// Backups of Bots on this computer (docs/own-bots.md, step 4d), as HQ 2 makes them: one encrypted file with every
// Bot, chat, note, job, task, price and limit, the Bots' folders and the skills. Keys stay in your keyring and are
// not in it. A restore goes into a Lookout that keeps nothing yet but its first Bot, and replaces no file: it reads
// the whole backup first, so a wrong password or a damaged file changes nothing. Erase forgets everything the host
// keeps, and puts the Bots' folders in the trash only if you ask.

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostBackup)
};

constexpr int Format = 1;
constexpr qint64 MostFiles = 200000;
constexpr qint64 MostBytes = 64ll * 1024 * 1024 * 1024;
constexpr qint64 Chunk = 1024 * 1024;

QByteArray be16(quint16 n) {
    QByteArray b(2, '\0');
    qToBigEndian(n, b.data());
    return b;
}
QByteArray be64(quint64 n) {
    QByteArray b(8, '\0');
    qToBigEndian(n, b.data());
    return b;
}

// A name in the backup: relative, with no empty, "." or ".." part and no NUL.
bool safeName(const QString &name) {
    if (name.isEmpty() || name.size() > 4000 || name.contains(QChar(0)) || name.startsWith(u'/') || name.contains(u'\\'))
        return false;
    for (const QString &part : name.split(u'/'))
        if (part.isEmpty() || part == u"." || part == u"..")
            return false;
    return true;
}

} // namespace

QString HostServer::backupTo(const QString &file, const QString &password, QJsonObject *info) {
    QString error;
    if (!QDir::isAbsolutePath(file))
        return Words::tr("Choose where to save the backup.");
    HostArchive::Writer out;
    if (!out.open(file, password, &error))
        return error;
    QTemporaryDir scratch(m_dir + QStringLiteral("/.backup-XXXXXX"));
    const QString db = scratch.path() + QStringLiteral("/host.db");
    if (!scratch.isValid() || !m_store.snapshot(db, &error))
        return Words::tr("Couldn't read what the host keeps: %1").arg(error);
    // What goes in: the database, each Bot's folder, the skills. Links and anything else that isn't a file stay out.
    struct Item {
        QString name, path;
        bool folder;
    };
    QList<Item> items{{QStringLiteral("host.db"), db, false}};
    qint64 bytes = QFileInfo(db).size(), skipped = 0;
    const auto add = [&](const QString &prefix, const QString &root) {
        if (!QFileInfo(root).isDir() || QFileInfo(root).isSymLink())
            return;
        items.append({prefix, root, true});
        QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QFileInfo fi(path);
            // A link is never followed, not even into a folder; that folder isn't walked then either.
            bool linked = false;
            for (QFileInfo up = fi; up.absoluteFilePath().startsWith(root + u'/'); up = QFileInfo(up.path()))
                if (up.isSymLink()) {
                    linked = true;
                    break;
                }
            if (linked || (!fi.isDir() && !fi.isFile())) {
                ++skipped;
                continue;
            }
            items.append({prefix + u'/' + QDir(root).relativeFilePath(path), path, fi.isDir()});
            bytes += fi.isFile() ? fi.size() : 0;
        }
    };
    QJsonArray bots;
    for (const HostStore::Bot &b : m_store.bots()) {
        bots << b.name;
        add(QStringLiteral("bots/") + QFileInfo(folder(b.name)).fileName(), folder(b.name));
    }
    add(QStringLiteral("skills"), skillsHome());
    if (items.size() > MostFiles || bytes > MostBytes)
        return Words::tr("This backup is larger than Lookout can keep in one file.");
    const QJsonObject header{{"format", Format}, {"store", HostStore::Version}, {"created", QDateTime::currentMSecsSinceEpoch()},
                             {"bots", bots}, {"items", items.size()}};
    const QByteArray head = QJsonDocument(header).toJson(QJsonDocument::Compact);
    bool ok = out.write("H" + be64(quint64(head.size())) + head);
    qint64 files = 0;
    for (const Item &item : std::as_const(items)) {
        if (!ok)
            break;
        const QByteArray name = item.name.toUtf8();
        if (item.folder) {
            ok = out.write("D" + be16(quint16(name.size())) + name);
            continue;
        }
        QFile f(item.path);
        if (!f.open(QIODevice::ReadOnly)) {
            ++skipped;
            continue;
        }
        const qint64 size = f.size();
        ok = out.write("F" + be16(quint16(name.size())) + name + be64(quint64(size)));
        qint64 left = size;
        while (ok && left > 0) {
            const QByteArray piece = f.read(qMin(Chunk, left));
            if (piece.isEmpty())
                break;
            left -= piece.size();
            ok = out.write(piece);
        }
        // A file that changed while it was read would make a backup that lies.
        if (left != 0 || !f.atEnd())
            return Words::tr("A Bot's files changed during the backup. Try again when they're ready.");
        ++files;
    }
    if (!ok || !out.write("E") || !out.finish(&error))
        return error.isEmpty() ? Words::tr("Couldn't save the backup there. Check the folder and free space.") : error;
    *info = {{"bots", bots.size()}, {"files", files}, {"bytes", bytes}, {"skipped", skipped}};
    return {};
}

QString HostServer::restoreFrom(const QString &file, const QString &password, QJsonObject *info) {
    if (!m_runs.isEmpty() || !m_store.fresh())
        return Words::tr("Restore into a Lookout that keeps nothing yet: this computer already has chats, jobs, tasks or more than one Bot.");
    QString error;
    HostArchive::Reader in;
    if (!in.open(file, password, &error))
        return error;
    // All of it is read and checked before anything changes.
    QTemporaryDir staging(m_dir + QStringLiteral("/.restore-XXXXXX"));
    if (!staging.isValid())
        return Words::tr("Couldn't make room to read the backup.");
    QByteArray kind, bytes;
    if (!in.read(1, &kind) || kind != "H" || !in.read(8, &bytes))
        return in.error().isEmpty() ? Words::tr("Check the password and make sure the backup is complete.") : in.error();
    const quint64 headSize = qFromBigEndian<quint64>(bytes.constData());
    if (headSize > 1024 * 1024 || !in.read(qint64(headSize), &bytes))
        return Words::tr("Check the password and make sure the backup is complete.");
    const QJsonObject header = QJsonDocument::fromJson(bytes).object();
    if (header.value("format").toInt() != Format || header.value("store").toInt() > HostStore::Version)
        return Words::tr("Update Lookout before opening this backup.");
    QStringList names;
    bool database = false;
    for (;;) {
        if (!in.read(1, &kind))
            return in.error();
        if (kind == "E")
            break;
        if (kind != "D" && kind != "F")
            return Words::tr("Check the password and make sure the backup is complete.");
        if (!in.read(2, &bytes))
            return in.error();
        QByteArray raw;
        if (!in.read(qFromBigEndian<quint16>(bytes.constData()), &raw))
            return in.error();
        const QString name = QString::fromUtf8(raw);
        if (!safeName(name) || (name != u"host.db" && !name.startsWith(u"bots/") && name != u"skills" && !name.startsWith(u"skills/")))
            return Words::tr("The backup holds a name that can't be restored safely.");
        if (names.size() >= MostFiles)
            return Words::tr("This backup is larger than Lookout can restore.");
        names << (kind == "D" ? name + u'/' : name);
        const QString target = staging.path() + u'/' + name;
        if (kind == "D") {
            QDir().mkpath(target);
            continue;
        }
        if (!in.read(8, &bytes))
            return in.error();
        qint64 left = qint64(qFromBigEndian<quint64>(bytes.constData()));
        if (left < 0 || left > MostBytes)
            return Words::tr("This backup is larger than Lookout can restore.");
        QDir().mkpath(QFileInfo(target).path());
        QFile f(target);
        if (!f.open(QIODevice::NewOnly | QIODevice::WriteOnly))
            return Words::tr("The backup holds a name that can't be restored safely.");
        while (left > 0) {
            if (!in.read(qMin(Chunk, left), &bytes))
                return in.error();
            if (f.write(bytes) != bytes.size())
                return Words::tr("Couldn't make room to read the backup.");
            left -= bytes.size();
        }
        database = database || name == u"host.db";
    }
    if (!in.atEnd() || !database)
        return Words::tr("Check the password and make sure the backup is complete.");
    // Now the host's rows, then the files that aren't there yet; a file that is, stays as it is.
    if (!m_store.replaceWith(staging.path() + QStringLiteral("/host.db"), &error))
        return error == u"newer" ? Words::tr("Update Lookout before opening this backup.") : Words::tr("Couldn't restore the Bots: %1").arg(error);
    // Auto-approve all requests is a yes given on this computer; a backup never brings one back.
    m_store.clearAutoApprovals();
    qint64 placed = 0, kept = 0;
    for (const QString &name : std::as_const(names)) {
        if (name == u"host.db" || name.endsWith(u'/'))
            continue;
        const QString rest = name.startsWith(u"bots/") ? name.mid(5) : name.mid(7);
        const QString target = (name.startsWith(u"bots/") ? botsHome() : skillsHome()) + u'/' + rest;
        if (QFileInfo::exists(target) || QFileInfo(target).isSymLink()) {
            ++kept;
            continue;
        }
        QDir().mkpath(QFileInfo(target).path());
        if (QFile::rename(staging.path() + u'/' + name, target) || QFile::copy(staging.path() + u'/' + name, target))
            ++placed;
    }
    for (const QString &name : std::as_const(names))
        if (name.endsWith(u'/') && name.startsWith(u"bots/"))
            QDir().mkpath(botsHome() + u'/' + name.mid(5));
    QJsonArray needKeys;
    for (const HostStore::Bot &b : m_store.bots())
        if (b.provider != u"claude-code" && b.provider != u"codex" && !b.baseUrl.startsWith(QLatin1String("http://127.0.0.1")))
            needKeys << b.name;
    *info = {{"bots", m_store.bots().size()}, {"files", placed}, {"kept", kept}, {"need_keys", needKeys}};
    return {};
}

QString HostServer::eraseEverything(bool folders, QJsonObject *info) {
    for (auto it = m_runs.begin(); it != m_runs.end(); ++it) {
        if (it->model)
            it->model->stop();
        if (it->app)
            it->app->stop();
    }
    m_runs.clear();
    m_pendingSpend.clear();
    const QList<HostStore::Bot> bots = m_store.bots();
    int trashed = 0;
    for (const HostStore::Bot &b : bots) {
        QString why;
        if (m_secrets)
            m_secrets->remove(keyEntry(b.name), &why);
        // Only a Bot's own folder under ~/Lookout/Bots, never what a link points to.
        const QString own = folder(b.name);
        if (folders && QFileInfo(own).isDir() && !QFileInfo(own).isSymLink() && QFileInfo(own).path() == QDir::cleanPath(botsHome()))
            trashed += QFile::moveToTrash(own) ? 1 : 0;
    }
    if (!m_store.eraseAll())
        return Words::tr("Couldn't erase what the host keeps.");
    m_store.saveBot({QStringLiteral("default"), QStringLiteral("Lookout"), QStringLiteral("openai"), QStringLiteral("http://127.0.0.1:11434/v1"),
                     QStringLiteral("llama3.2")});
    m_allowed.clear();
    m_webChats.clear();
    *info = {{"bots", bots.size()}, {"trashed", trashed}};
    return {};
}

void HostServer::backupHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QJsonObject &json) {
    if (method != "POST")
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    QJsonObject info;
    QString problem;
    if (path == u"/api/host/backup")
        problem = backupTo(json.value("file").toString(), json.value("password").toString(), &info);
    else if (path == u"/api/host/restore")
        problem = restoreFrom(json.value("file").toString(), json.value("password").toString(), &info);
    else if (json.value("confirm").toString() != u"erase")
        problem = Words::tr("Say erase to erase everything.");
    else
        problem = eraseEverything(json.value("folders").toBool(), &info);
    if (!problem.isEmpty())
        return respond(socket, 400, {{"detail", problem}});
    info.insert("ok", true);
    respond(socket, 200, info);
}
