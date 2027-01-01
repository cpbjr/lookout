// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUrlQuery>

// Files and tiles for Bots on this computer (docs/own-bots.md, step 4c). The files a Bot makes open in Lookout as any
// gateway's do (/api/fs/list, read-text, download, read-data-url, default-cwd), but only inside the Bots' folders:
// the host shows nothing else of this computer. A Bot makes a tile for the Tiles page with save_tile, a page of its
// own kept in its folder under .lookout/tiles, and ends its reply with the MEDIA line that opens it.

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostFiles)
};

constexpr qint64 TextLimit = 2 * 1024 * 1024;
constexpr qint64 DownloadLimit = 64 * 1024 * 1024;
constexpr qint64 PictureLimit = 12 * 1024 * 1024;
constexpr qint64 TileLimit = 512 * 1024;

QString slug(const QString &name) {
    QString out;
    for (const QChar c : name.toLower()) {
        if (c.isLetterOrNumber())
            out += c;
        else if (!out.endsWith(u'-'))
            out += u'-';
    }
    while (out.endsWith(u'-'))
        out.chop(1);
    while (out.startsWith(u'-'))
        out.remove(0, 1);
    return out.left(60).isEmpty() ? QStringLiteral("tile") : out.left(60);
}

} // namespace

QString HostServer::botsHome() const {
    return m_botsHome.isEmpty() ? QDir::homePath() + QStringLiteral("/Lookout/Bots") : m_botsHome;
}

QString HostServer::tileWords() const {
    return Words::tr("The person has a Tiles page for things they want to see at a glance. When asked for a tile, call save_tile with one "
                     "self-contained HTML page. Load nothing from the network. Fill any size from 160 by 160 to 800 by 600, light and dark. "
                     "Use only real data; never invent a value, say what is missing. To change a tile, call read_tile, then save_tile with "
                     "the same name. End your reply with the MEDIA line save_tile gave you.");
}

// A path the Tiles, Artifacts and Files pages ask for: relative to the Bot's folder, or absolute inside the Bots' folders.
QString HostServer::botFile(const QUrlQuery &query) const {
    const QString profile = query.queryItemValue(QStringLiteral("profile"));
    QString path = query.queryItemValue(QStringLiteral("path"), QUrl::FullyDecoded);
    if (path.startsWith(QLatin1String("file://")))
        path = QUrl(path).toLocalFile();
    QDir().mkpath(botsHome());
    if (!QDir::isAbsolutePath(path)) {
        const QString own = folder(profile.isEmpty() ? defaultBot() : profile);
        QDir().mkpath(own);
        return HostTools::inside(own, path.isEmpty() ? QStringLiteral(".") : path);
    }
    return HostTools::inside(botsHome(), path);
}

void HostServer::filesHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query) {
    if (method != "GET")
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    if (path == u"/api/fs/default-cwd") {
        const QString bot = query.queryItemValue(QStringLiteral("profile"));
        const QString where = folder(bot.isEmpty() ? defaultBot() : bot);
        QDir().mkpath(where);
        return respond(socket, 200, {{"cwd", where}, {"branch", ""}});
    }
    const QString file = botFile(query);
    if (path == u"/api/fs/list") {
        if (file.isEmpty())
            return respond(socket, 200, {{"entries", QJsonArray()}, {"error", "EACCES: permission denied"}});
        const QFileInfo info(file);
        if (!info.isDir())
            return respond(socket, 200, {{"entries", QJsonArray()}, {"error", "ENOENT: no such file or directory"}});
        QJsonArray entries;
        for (const QFileInfo &e : QDir(file).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::DirsFirst | QDir::Name)) {
            if (e.isSymLink() && HostTools::inside(botsHome(), e.canonicalFilePath()).isEmpty())
                continue; // a link out of the Bots' folders shows nothing of where it leads
            entries << QJsonObject{{"name", e.fileName()}, {"path", e.absoluteFilePath()}, {"isDirectory", e.isDir()}};
            if (entries.size() >= 2000)
                break;
        }
        return respond(socket, 200, {{"entries", entries}});
    }
    QFile f(file);
    if (file.isEmpty() || !QFileInfo(file).isFile() || !f.open(QIODevice::ReadOnly))
        return respond(socket, 404, {{"detail", "File not found"}});
    if (path == u"/api/fs/read-text") {
        const QByteArray data = f.read(TextLimit);
        if (data.contains('\0'))
            return respond(socket, 200, {{"path", file}, {"text", ""}, {"binary", true}});
        return respond(socket, 200, {{"path", file}, {"text", QString::fromUtf8(data)}, {"byteSize", f.size()}, {"truncated", f.size() > TextLimit}});
    }
    if (path == u"/api/fs/read-data-url") {
        if (f.size() > PictureLimit)
            return respond(socket, 413, {{"detail", "File too large"}});
        const QString kind = QMimeDatabase().mimeTypeForFile(file).name();
        return respond(socket, 200, {{"dataUrl", QStringLiteral("data:%1;base64,").arg(kind) + QString::fromLatin1(f.readAll().toBase64())}});
    }
    if (path == u"/api/fs/download") {
        if (f.size() > DownloadLimit)
            return respond(socket, 413, {{"detail", "File too large"}});
        const QByteArray data = f.readAll();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + QByteArray::number(data.size())
                      + "\r\n\r\n" + data);
        return;
    }
    respond(socket, 404, {{"detail", "Not Found"}});
}

bool HostServer::tileTool(const QString &chat, const QString &name, const QJsonObject &args, std::function<void(const QJsonObject &result)> done) {
    if (name != u"save_tile" && name != u"read_tile")
        return false;
    const QString bot = m_runs.value(chat).bot;
    const QString tiles = folder(bot) + QStringLiteral("/.lookout/tiles");
    if (name == u"read_tile") {
        const QString wanted = args.value("tile").toString().trimmed();
        if (wanted.isEmpty()) {
            QJsonArray list;
            for (const QFileInfo &e : QDir(tiles).entryInfoList({QStringLiteral("*.html")}, QDir::Files, QDir::Time))
                list << e.completeBaseName();
            done({{"tiles", list}});
            return true;
        }
        QFile f(tiles + u'/' + slug(wanted) + QStringLiteral(".html"));
        if (!f.open(QIODevice::ReadOnly)) {
            done({{"error", Words::tr("There's no tile called that. Call read_tile with no tile to list yours.")}});
            return true;
        }
        done({{"tile", slug(wanted)}, {"html", QString::fromUtf8(f.read(TileLimit))}});
        return true;
    }
    const QString html = args.value("html").toString();
    const QString id = slug(args.value("name").toString());
    if (html.trimmed().isEmpty() || html.toUtf8().size() > TileLimit) {
        done({{"error", Words::tr("Give the tile as one HTML page of up to 512 KB.")}});
        return true;
    }
    const auto save = [tiles, id, html, done] {
        QDir().mkpath(tiles);
        const QString path = tiles + u'/' + id + QStringLiteral(".html");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(html.toUtf8()) < 0)
            return done({{"error", Words::tr("Couldn't save the tile.")}});
        done({{"success", true}, {"tile", id}, {"line", QStringLiteral("MEDIA:\"%1\"").arg(path)}});
    };
    // After a web page in this chat, what the page said may be in the tile: the person says yes first.
    if (m_webChats.contains(chat)) {
        askFirstWith(chat, name, {{"command", Words::tr("Save a tile: %1").arg(id)},
                                  {"description", Words::tr("This chat opened a web page; the tile shows on your Tiles page")}},
                     [save, done](const QString &choice) {
            if (choice == u"once" || choice == u"session" || choice == u"always")
                return save();
            done({{"error", Words::tr("The person said no, so the tile wasn't saved. Don't try another way.")}});
        });
        return true;
    }
    save();
    return true;
}
