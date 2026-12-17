// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "controlserver.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>

#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr qsizetype MaxLine = 64 * 1024;

} // namespace

ControlServer::ControlServer(Handler handler, QObject *parent) : QObject(parent), m_handler(std::move(handler)) {
    connect(&m_server, &QLocalServer::newConnection, this, &ControlServer::serve);
}

ControlServer::~ControlServer() {
    if (m_server.isListening()) {
        m_server.close();
        QFile::remove(m_path);
    }
}

QString ControlServer::defaultPath() {
    QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty())
        runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return runtime + QStringLiteral("/lookout/control.sock");
}

bool ControlServer::listen(const QString &path, QString *error) {
    auto failed = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const QString folder = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(folder))
        return failed(QStringLiteral("can't make %1").arg(folder));
    // The folder must be this user's and closed to everyone else, or anyone
    // could put a socket there or connect to ours.
    struct stat info {};
    if (::lstat(QFile::encodeName(folder).constData(), &info) != 0 || !S_ISDIR(info.st_mode))
        return failed(QStringLiteral("%1 isn't a folder").arg(folder));
    if (info.st_uid != ::getuid())
        return failed(QStringLiteral("%1 belongs to another user").arg(folder));
    if ((info.st_mode & 0077) && ::chmod(QFile::encodeName(folder).constData(), 0700) != 0)
        return failed(QStringLiteral("can't make %1 private").arg(folder));

    if (QFileInfo::exists(path)) {
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(500))
            return failed(QStringLiteral("another Lookout is already running"));
        QLocalServer::removeServer(path);
    }
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(path))
        return failed(m_server.errorString());
    m_path = path;
    ::chmod(QFile::encodeName(path).constData(), 0600);
    return true;
}

void ControlServer::serve() {
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
            if (!socket->canReadLine()) {
                if (socket->bytesAvailable() > MaxLine)
                    socket->abort();
                return;
            }
            const QJsonDocument request = QJsonDocument::fromJson(socket->readLine(MaxLine).trimmed());
            const QJsonObject answer = request.isObject()
                                           ? m_handler(request.object())
                                           : QJsonObject{{"ok", false}, {"error", "not a JSON object"}};
            socket->write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
            socket->flush();
            socket->disconnectFromServer();
        });
    }
}

std::optional<QJsonObject> ControlServer::ask(const QString &path, const QJsonObject &request, int timeoutMs,
                                              QString *error) {
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(timeoutMs)) {
        if (error)
            *error = socket.errorString();
        return std::nullopt;
    }
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    socket.flush();
    QByteArray line;
    while (!line.endsWith('\n')) {
        if (!socket.bytesAvailable() && !socket.waitForReadyRead(timeoutMs))
            break;
        line += socket.readAll();
        if (line.size() > MaxLine)
            break;
    }
    const QJsonDocument answer = QJsonDocument::fromJson(line.trimmed());
    if (!answer.isObject()) {
        if (error)
            *error = QStringLiteral("no answer from Lookout");
        return std::nullopt;
    }
    return answer.object();
}
