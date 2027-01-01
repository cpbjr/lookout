// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "ownbots.h"

#include <QUrlQuery>

#include "backend.h"
#include "secretstore.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTimer>

OwnBots::OwnBots(QObject *parent) : QObject(parent) {
    m_dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lookout/host");
}

QString OwnBots::program() const {
    if (!m_program.isEmpty())
        return m_program;
    const QString beside = QStandardPaths::findExecutable(QStringLiteral("lookout-host"), {QCoreApplication::applicationDirPath()});
    return beside.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("lookout-host")) : beside;
}

QUrl OwnBots::url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(Port)); }

bool OwnBots::isOwn(const GatewayConfig &config) {
    return config.username == Username && config.url.host() == u"127.0.0.1" && config.url.port() == Port;
}

// The password lookout-host keeps in the keyring (never in a file), as Lookout keeps a gateway's.
QString OwnBots::password() const {
    if (!m_secrets) {
        static KeyringSecretStore keyring;
        return keyring.lookup(PasswordEntry).value_or(QString());
    }
    return m_secrets->lookup(PasswordEntry).value_or(QString());
}

void OwnBots::ensureRunning(std::function<void(const QString &)> done) {
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, Port);
    if (probe.waitForConnected(300) && !password().isEmpty()) {
        done(password());
        return;
    }
    if (program().isEmpty()) {
        m_error = tr("Lookout's Bots program isn't installed. Install Lookout again to run Bots on this computer.");
        emit changed();
        done({});
        return;
    }
    if (!m_secrets && !KeyringSecretStore::available()) {
        m_error = tr("Bots on this computer keep their password and keys in your keyring, and it can't be reached. Check that gnome-keyring is running.");
        emit changed();
        done({});
        return;
    }
    if (!QProcess::startDetached(program(), {QStringLiteral("--data"), m_dir, QStringLiteral("--port"), QString::number(Port)})) {
        m_error = tr("Couldn't start Bots on this computer.");
        emit changed();
        done({});
        return;
    }
    wait(30, std::move(done));
}

void OwnBots::wait(int left, std::function<void(const QString &)> done) {
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, Port);
    if (probe.waitForConnected(100) && !password().isEmpty()) {
        m_error.clear();
        emit changed();
        done(password());
        return;
    }
    if (left <= 0) {
        m_error = tr("Bots on this computer didn't start. Another program may be using port %1.").arg(Port);
        emit changed();
        done({});
        return;
    }
    QTimer::singleShot(200, this, [this, left, done = std::move(done)]() mutable { wait(left - 1, std::move(done)); });
}

void OwnBots::quit() {
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/quit")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    QNetworkReply *reply = m_network.post(request, QByteArray());
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void OwnBots::loadBot() {
    QUrl address(url().toString() + QStringLiteral("/api/host/bot"));
    address.setQuery(QUrlQuery{{QStringLiteral("name"), m_botName}});
    QNetworkRequest request(address);
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
            m_bot = QJsonDocument::fromJson(reply->readAll()).object().toVariantMap();
        emit changed();
    });
}

void OwnBots::saveBot(const QString &provider, const QString &address, const QString &model, const QString &key, bool clearKey) {
    QJsonObject body{{"name", m_botName}, {"provider", provider}, {"base_url", address.trimmed()}, {"model", model.trimmed()}};
    if (!key.trimmed().isEmpty() || clearKey)
        body.insert("key", clearKey ? QString() : key.trimmed());
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/bot")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    m_busy = true;
    emit changed();
    QNetworkReply *reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_busy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString said = QJsonDocument::fromJson(reply->readAll()).object().value("detail").toString();
        if (status == 200) {
            m_error.clear();
            loadBot();
            emit saved(true, tr("Saved. Your next message goes to this model."));
        } else {
            m_error = status == 0 ? tr("Bots on this computer aren't running. Open Lookout again to start them.")
                                  : said.isEmpty() ? tr("Couldn't save this Bot.") : said;
            emit changed();
            emit saved(false, m_error);
        }
    });
}

void OwnBots::loadAllowed() {
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/allowed")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        QVariantList rows;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).object().value("allowed").toArray()) {
            QVariantMap row = v.toObject().toVariantMap();
            const QString tool = row.value("tool").toString();
            // In words: what it does, then the exact command, file or page.
            const QString kind = tool == u"run_command" || tool == u"terminal" || tool == u"Bash" ? tr("Run")
                                 : tool == u"write_file" || tool == u"patch" || tool == u"Write" || tool == u"Edit" ? tr("Change")
                                 : tool == u"fetch_url" || tool == u"WebFetch" ? tr("Open") : tool;
            row.insert("words", kind + u' ' + row.value("what").toString());
            rows << row;
        }
        m_allowed = rows;
        emit changed();
    });
}

void OwnBots::removeAllowed(const QString &bot, const QString &tool, const QString &what) {
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/allowed")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.post(request, QJsonDocument(QJsonObject{{"bot", bot}, {"tool", tool}, {"what", what}}).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        loadAllowed();
    });
}

void OwnBots::setBotName(const QString &name) {
    const QString chosen = name.isEmpty() ? QStringLiteral("default") : name;
    if (chosen == m_botName)
        return;
    m_botName = chosen;
    m_bot.clear();
    m_notes.clear();
    emit changed();
}

void OwnBots::loadNotes() {
    QUrl address(url().toString() + QStringLiteral("/api/host/notes"));
    address.setQuery(QUrlQuery{{QStringLiteral("name"), m_botName}});
    QNetworkRequest request(address);
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        m_notes = QJsonDocument::fromJson(reply->readAll()).object().value("notes").toString();
        emit changed();
    });
}

void OwnBots::saveNotes(const QString &notes) {
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/notes")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.sendCustomRequest(request, "PUT",
        QJsonDocument(QJsonObject{{"name", m_botName}, {"notes", notes}, {"base", m_notes}}).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, notes] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        if (status == 200) {
            m_notes = notes;
            emit changed();
            emit saved(true, tr("Notes saved."));
            return;
        }
        if (status == 409)
            m_notes = answer.value("notes").toString();
        emit changed();
        emit saved(false, answer.value("detail").toString().isEmpty() ? tr("Couldn't save the notes.") : answer.value("detail").toString());
    });
}
