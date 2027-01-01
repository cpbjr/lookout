// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "ownbots.h"

#include <cmath>

#include <QUrlQuery>

#include "backend.h"
#include "secretstore.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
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

void OwnBots::saveAccess(const QString &access, bool autoApprove, bool confirmFull, bool confirmAuto) {
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/bot/access")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    m_busy = true;
    emit changed();
    const QJsonObject body{{"name", m_botName}, {"access", access}, {"auto_approve", autoApprove}, {"confirm_full", confirmFull},
                           {"confirm_auto_approve", confirmAuto}};
    QNetworkReply *reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_busy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString said = QJsonDocument::fromJson(reply->readAll()).object().value("detail").toString();
        if (status == 200) {
            m_error.clear();
            loadBot();
            emit saved(true, tr("Saved. It counts from its next request."));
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

double OwnBots::amount(const QString &text) {
    QString t = text.trimmed();
    if (t.isEmpty())
        return -1;
    if (t.startsWith(u'$'))
        t.remove(0, 1);
    t.remove(u',');
    bool ok = false;
    const double n = t.toDouble(&ok);
    return ok && std::isfinite(n) && n >= 0 && n <= 1e6 ? n : -2;
}

void OwnBots::loadSpending() {
    QUrl address(url().toString() + QStringLiteral("/api/host/spending"));
    address.setQuery(QUrlQuery{{QStringLiteral("bot"), m_botName}});
    QNetworkRequest request(address);
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        QVariantMap s = QJsonDocument::fromJson(reply->readAll()).object().toVariantMap();
        const auto money = [](const QVariant &v) { return v.isNull() ? QString() : QStringLiteral("$") + QString::number(v.toDouble(), 'f', 2); };
        const auto words = [&](const QVariantMap &b, bool shared) {
            QString line = shared ? tr("All Bots: %1 today, %2 this month").arg(money(b.value("today")), money(b.value("month")))
                                  : tr("%1 today, %2 this month").arg(money(b.value("today")), money(b.value("month")));
            QStringList caps;
            if (!b.value("daily").isNull())
                caps << tr("daily limit %1").arg(money(b.value("daily")));
            if (!b.value("monthly").isNull())
                caps << tr("monthly limit %1").arg(money(b.value("monthly")));
            return caps.isEmpty() ? line : line + QStringLiteral(" · ") + caps.join(QStringLiteral(", "));
        };
        const QVariantMap scope = s.value("scope").toMap();
        s.insert("line", words(scope, false));
        s.insert("sharedLine", s.contains("shared") ? words(s.value("shared").toMap(), true) : QString());
        s.insert("daily", scope.value("daily").isNull() ? QString() : QString::number(scope.value("daily").toDouble()));
        s.insert("monthly", scope.value("monthly").isNull() ? QString() : QString::number(scope.value("monthly").toDouble()));
        s.insert("review", scope.contains("review") || s.value("shared").toMap().contains("review"));
        QVariantList models;
        for (const QVariant &v : s.value("models").toList()) {
            QVariantMap m = v.toMap();
            const QVariantMap price = m.value("price").toMap();
            m.insert("input", price.contains("input") ? QString::number(price.value("input").toDouble()) : QString());
            m.insert("output", price.contains("output") ? QString::number(price.value("output").toDouble()) : QString());
            m.insert("cached", price.contains("cached") ? QString::number(price.value("cached").toDouble()) : QString());
            const double spent = m.value("reported").toDouble() + m.value("estimated").toDouble();
            m.insert("used", m.value("requests").toLongLong() == 0 ? tr("Not used yet")
                             : m.value("unknown").toLongLong() > 0 ? tr("%1, %n without a price", "", m.value("unknown").toInt()).arg(money(spent))
                                                                   : money(spent));
            models << m;
        }
        s.insert("models", models);
        m_spending = s;
        emit changed();
    });
}

void OwnBots::putSpending(const QJsonObject &change, const QString &done) {
    QJsonObject body = change;
    body.insert("revision", m_spending.value("revision").toInt());
    QNetworkRequest request(QUrl(url().toString() + QStringLiteral("/api/host/spending")));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_network.sendCustomRequest(request, "PUT", QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString detail = QJsonDocument::fromJson(reply->readAll()).object().value("detail").toString();
        loadSpending();
        emit saved(status == 200, status == 200 ? done : detail.isEmpty() ? tr("Couldn't save the spending settings.") : detail);
    });
}

void OwnBots::saveLimits(bool shared, const QString &daily, const QString &monthly) {
    const double d = amount(daily), m = amount(monthly);
    if (d == -2 || m == -2 || (d >= 0 && d < 0.01) || (m >= 0 && m < 0.01))
        return emit saved(false, tr("Type an amount in dollars, at least $0.01, or leave it empty for no limit."));
    putSpending({{"kind", "limits"}, {"bot", shared ? QString() : m_botName}, {"daily", d < 0 ? QJsonValue() : QJsonValue(d)},
                 {"monthly", m < 0 ? QJsonValue() : QJsonValue(m)}},
                tr("Limits saved."));
}

void OwnBots::savePrice(const QString &model, const QString &input, const QString &output, const QString &cached) {
    const double i = amount(input), o = amount(output), c = amount(cached);
    if (i == -1 && o == -1 && c == -1)
        return putSpending({{"kind", "price"}, {"model", model}, {"price", QJsonValue()}}, tr("Price taken away."));
    if (i < 0 || o < 0 || c == -2)
        return emit saved(false, tr("Type what a million tokens in and out cost, in dollars."));
    QJsonObject price{{"input", i}, {"output", o}};
    if (c >= 0)
        price.insert("cached", c);
    putSpending({{"kind", "price"}, {"model", model}, {"price", price}}, tr("Price saved."));
}

void OwnBots::reviewSpending(bool shared) {
    const QVariantMap scope = (shared ? m_spending.value("shared") : m_spending.value("scope")).toMap();
    putSpending({{"kind", "review"}, {"bot", shared ? QString() : m_botName}, {"through", scope.value("review").toLongLong()}},
                tr("Requests can go on."));
}

void OwnBots::hostPost(const QString &path, const QJsonObject &body, std::function<QString(const QJsonObject &answer)> done) {
    QNetworkRequest request(QUrl(url().toString() + path));
    request.setRawHeader("Authorization", "Bearer " + password().toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(30 * 60 * 1000); // a big backup takes a while
    m_busy = true;
    emit changed();
    QNetworkReply *reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        m_busy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        emit changed();
        if (status != 200)
            return emit saved(false, answer.value("detail").toString().isEmpty() ? tr("Couldn't reach Bots on this computer.")
                                                                                 : answer.value("detail").toString());
        emit saved(true, done(answer));
    });
}

void OwnBots::backUp(const QUrl &file, const QString &password) {
    QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (!path.endsWith(QLatin1String(".lookout-backup")))
        path += QStringLiteral(".lookout-backup");
    hostPost(QStringLiteral("/api/host/backup"), {{"file", path}, {"password", password}}, [](const QJsonObject &a) {
        return tr("Backed up %n Bots. Keep the password: without it the backup can't be opened, and their keys aren't in it.", "",
                  a.value("bots").toInt());
    });
}

void OwnBots::restore(const QUrl &file, const QString &password) {
    hostPost(QStringLiteral("/api/host/restore"), {{"file", file.isLocalFile() ? file.toLocalFile() : file.toString()}, {"password", password}},
             [this](const QJsonObject &a) {
        loadBot();
        loadNotes();
        loadSpending();
        const int keys = a.value("need_keys").toArray().size();
        return keys > 0 ? tr("Restored %n Bots. Add their keys again: keys aren't in backups.", "", a.value("bots").toInt())
                        : tr("Restored %n Bots.", "", a.value("bots").toInt());
    });
}

void OwnBots::erase(bool folders) {
    hostPost(QStringLiteral("/api/host/erase"), {{"confirm", "erase"}, {"folders", folders}}, [this, folders](const QJsonObject &) {
        loadBot();
        loadNotes();
        loadSpending();
        return folders ? tr("Erased. The Bots' folders are in the trash.") : tr("Erased. The Bots' folders are still in ~/Lookout/Bots.");
    });
}
