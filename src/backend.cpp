// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include "notifier.h"
#include "secretstore.h"

namespace {
// The newest messages kept for a chat: enough to fill a window in HQ's sizing (spec 03, §7.2.1).
constexpr int CacheMessages = 40;

// A gateway's name, safe to put in a file name.
QString cacheFile(const QString &directory, const QString &gateway) {
    QString name;
    for (const QChar character : gateway)
        name += character.isLetterOrNumber() || character == QLatin1Char('-') || character == QLatin1Char('_')
                    ? character : QLatin1Char('-');
    if (name.isEmpty())
        name = QStringLiteral("gateway");
    return directory + QLatin1Char('/') + name + QStringLiteral(".json");
}
} // namespace

// MessageModel

QVariant MessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size())
        return {};
    const Message &message = m_messages.at(index.row());
    switch (role) {
    case KindRole: return message.kind;
    case TextRole: return message.text;
    case StreamingRole: return message.streaming;
    default: return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{KindRole, "kind"}, {TextRole, "text"}, {StreamingRole, "streaming"}};
}

void MessageModel::append(const Message &message) {
    beginInsertRows({}, int(m_messages.size()), int(m_messages.size()));
    m_messages.append(message);
    endInsertRows();
    emit countChanged();
}

int MessageModel::streamingRow() const {
    for (int row = int(m_messages.size()) - 1; row >= 0; --row)
        if (m_messages.at(row).streaming)
            return row;
    return -1;
}

void MessageModel::update(int row, const QString &text, bool streaming) {
    if (row < 0 || row >= m_messages.size())
        return;
    m_messages[row].text = text;
    m_messages[row].streaming = streaming;
    emit dataChanged(index(row), index(row), {TextRole, StreamingRole});
}

void MessageModel::remove(int row) {
    if (row < 0 || row >= m_messages.size())
        return;
    beginRemoveRows({}, row, row);
    m_messages.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

// ApprovalModel

QVariant ApprovalModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Approval &item = m_items.at(index.row());
    switch (role) {
    case NumberRole: return item.number;
    case CommandRole: return item.command;
    case DescriptionRole: return item.description;
    default: return {};
    }
}

QHash<int, QByteArray> ApprovalModel::roleNames() const {
    return {{NumberRole, "number"}, {CommandRole, "command"}, {DescriptionRole, "description"}};
}

void ApprovalModel::append(const Approval &approval) {
    beginInsertRows({}, int(m_items.size()), int(m_items.size()));
    m_items.append(approval);
    endInsertRows();
    emit countChanged();
}

void ApprovalModel::removeAt(int row) {
    if (row < 0 || row >= m_items.size())
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

int ApprovalModel::rowOfNumber(int number) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (m_items.at(row).number == number)
            return row;
    return -1;
}

int ApprovalModel::rowOfRequest(const QString &requestId) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (!requestId.isEmpty() && m_items.at(row).requestId == requestId)
            return row;
    return -1;
}

int ApprovalModel::rowOfServerRequest(const QJsonValue &id) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (!id.isUndefined() && !id.isNull() && m_items.at(row).serverRequestId == id)
            return row;
    return -1;
}

// Backend

Backend::Backend(SecretStore *secrets, Notifier *notifier, QObject *parent)
    : QObject(parent), m_secrets(secrets), m_notifier(notifier), m_messages(this), m_approvals(this),
      m_missing(QStringLiteral("no-gateway")) {
    m_client.setServerRequestMethods({QStringLiteral("approval")});
    connect(&m_client, &GatewayClient::statusChanged, this, [this](GatewayClient::Status status) {
        if (status != GatewayClient::Status::Connected) {
            setBusy(false);
            // The socket that asked is gone; the gateway still holds the
            // approval, and approval.respond answers it once we're back.
            for (int row = 0; row < m_approvals.count(); ++row)
                m_approvals[row].serverRequestId = QJsonValue();
        }
        emit statusChanged();
        emit readyChanged();
    });
    connect(&m_client, &GatewayClient::ready, this, &Backend::onReady);
    connect(&m_client, &GatewayClient::event, this, &Backend::onEvent);
    connect(&m_client, &GatewayClient::serverRequest, this, &Backend::onServerRequest);
}

Backend::~Backend() {
    // The client's pending calls finish as it stops, and they reach into the models.
    m_client.stop();
}

QString Backend::status() const {
    if (!m_missing.isEmpty())
        return m_missing;
    switch (m_client.status()) {
    case GatewayClient::Status::Disconnected: return QStringLiteral("unreachable");
    case GatewayClient::Status::SigningIn: return QStringLiteral("signing-in");
    case GatewayClient::Status::Connecting: return QStringLiteral("connecting");
    case GatewayClient::Status::Connected: return QStringLiteral("connected");
    case GatewayClient::Status::SignInFailed: return QStringLiteral("sign-in-failed");
    case GatewayClient::Status::Unreachable: return QStringLiteral("unreachable");
    }
    return QStringLiteral("unreachable");
}

void Backend::start(const GatewayConfig &config) {
    std::optional<QString> password;
    if (m_secrets)
        password = m_secrets->lookup(config.name);
    if (!password) {
        m_config = config;
        m_missing = QStringLiteral("no-password");
        // Even without a password, the chat that was here last time is worth showing.
        paintCache();
        emit gatewayChanged();
        emit statusChanged();
        return;
    }
    start(config, *password);
}

void Backend::start(const GatewayConfig &config, const QString &password) {
    m_client.stop();
    m_config = config;
    m_missing.clear();
    // Before the socket: the last transcript is what the window has to show if this takes a while.
    paintCache();
    m_client.setEndpoint(config.url, config.username, password);
    emit gatewayChanged();
    m_client.start();
    emit statusChanged();
}

void Backend::reconnect() {
    if (!m_missing.isEmpty()) {
        if (!m_config.name.isEmpty())
            start(m_config);
        return;
    }
    m_client.stop();
    m_client.start();
}

void Backend::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void Backend::onReady() {
    m_client.call(QStringLiteral("profiles.list"), {}, [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        const QJsonObject list = result.toObject();
        const QString active = list.value("active").toString();
        QJsonObject chosen;
        for (const QJsonValue &value : list.value("profiles").toArray()) {
            const QJsonObject profile = value.toObject();
            if (chosen.isEmpty() || profile.value("name").toString() == active || profile.value("is_active").toBool())
                chosen = profile;
        }
        if (chosen.isEmpty())
            return;
        m_profile = chosen.value("name").toString(QStringLiteral("default"));
        const QString display = chosen.value("ui_meta").toObject().value("hermes-bots").toObject().value("display_name").toString();
        m_botName = display.isEmpty() ? m_profile : display;
        emit botChanged();
        const QString stored = chosen.value("canonical_session").toObject().value("id").toString();
        QJsonObject params{{"profile", m_profile}};
        if (!stored.isEmpty())
            params.insert("session_id", stored);
        m_client.call(QStringLiteral("session.resume"), params, [this](const QJsonValue &resumed, const QJsonObject &failed) {
            if (failed.isEmpty())
                m_sessionId = resumed.toObject().value("session_id").toString();
            emit readyChanged();
            syncPending();
        });
    });
}

void Backend::syncPending() {
    m_client.call(QStringLiteral("approval.pending"), {}, [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        QSet<QString> live;
        for (const QJsonValue &value : result.toObject().value("approvals").toArray()) {
            const QJsonObject params = value.toObject();
            live.insert(params.value("request_id").toString());
            if (m_approvals.rowOfRequest(params.value("request_id").toString()) < 0)
                addApproval(QJsonValue(), params);
        }
        // Answered elsewhere, or withdrawn, while we were away.
        for (int row = m_approvals.count() - 1; row >= 0; --row) {
            const QJsonValue asked = m_approvals[row].serverRequestId;
            if ((asked.isUndefined() || asked.isNull()) && !live.contains(m_approvals[row].requestId))
                m_approvals.removeAt(row);
        }
    });
}

bool Backend::send(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !ready() || m_busy)
        return false;
    // A new message is a new turn, so whatever the last stop left behind is done.
    m_interrupted = false;
    m_stopPending = false;
    m_messages.append({QStringLiteral("user"), trimmed, false});
    saveCache();
    setBusy(true);
    m_client.call(QStringLiteral("prompt.submit"),
                  QJsonObject{{"session_id", m_sessionId}, {"text", trimmed}, {"profile", m_profile}},
                  [this](const QJsonValue &, const QJsonObject &error) {
                      if (error.isEmpty())
                          return;
                      setBusy(false);
                      m_messages.append({QStringLiteral("error"), error.value("message").toString(), false});
                  });
    return true;
}

bool Backend::stop() {
    if (!m_busy || m_sessionId.isEmpty())
        return false;
    // Sealed here first, as HQ does: the gateway takes a moment to end the turn, and the composer
    // should come back the moment someone presses Stop.
    sealReply();
    m_interrupted = true;
    setBusy(false);
    interrupt();
    return true;
}

void Backend::interrupt() {
    m_client.call(QStringLiteral("session.interrupt"),
                  QJsonObject{{"session_id", m_sessionId}, {"profile", m_profile}},
                  [this](const QJsonValue &, const QJsonObject &error) {
                      // 5032: the agent was still starting, so nothing was cancelled. Ask again when
                      // the turn starts, and keep dropping its frames until then.
                      if (error.value("code").toInt() == 5032)
                          m_stopPending = true;
                  });
}

void Backend::sealReply() {
    const int row = m_messages.streamingRow();
    if (row < 0)
        return;
    if (m_messages.at(row).text.isEmpty())
        m_messages.remove(row); // A bubble with nothing in it is not worth keeping.
    else
        m_messages.update(row, m_messages.at(row).text, false);
}

void Backend::onEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    if (!sessionId.isEmpty() && !m_sessionId.isEmpty() && sessionId != m_sessionId)
        return;
    if (type == QLatin1String("message.start")) {
        if (m_stopPending) {
            // The agent is ready now, so the stop the gateway refused will land this time.
            m_stopPending = false;
            interrupt();
        }
        if (m_interrupted)
            return;
        setBusy(true);
        if (m_messages.streamingRow() < 0)
            m_messages.append({QStringLiteral("assistant"), QString(), true});
    } else if (type == QLatin1String("message.delta")) {
        if (m_interrupted)
            return;
        int row = m_messages.streamingRow();
        if (row < 0) {
            m_messages.append({QStringLiteral("assistant"), QString(), true});
            row = m_messages.count() - 1;
        }
        m_messages.update(row, m_messages.at(row).text + payload.value("text").toString(), true);
    } else if (type == QLatin1String("message.complete")) {
        // A stopped turn ends with the part it had already sent, and that part belongs in the bubble
        // the stop sealed. A completed reply is never dropped, even when a stop did not reach it.
        const QString text = payload.value("text").toString();
        const int row = m_messages.streamingRow();
        const int last = m_messages.count() - 1;
        if (row >= 0)
            m_messages.update(row, text.isEmpty() ? m_messages.at(row).text : text, false);
        else if (m_interrupted && last >= 0 && m_messages.at(last).kind == QLatin1String("assistant"))
            m_messages.update(last, text.isEmpty() ? m_messages.at(last).text : text, false);
        else if (!text.isEmpty())
            m_messages.append({QStringLiteral("assistant"), text, false});
        m_interrupted = false;
        m_stopPending = false;
        setBusy(false);
        saveCache();
    } else if (type == QLatin1String("session.info")) {
        if (!payload.value("running").toBool(true)) {
            m_stopPending = false;
            if (m_interrupted) {
                // The turn went without a message.complete of its own: settle where it stands.
                m_interrupted = false;
                sealReply();
            }
            setBusy(false);
            saveCache();
        }
    } else if (type == QLatin1String("error")) {
        // Stopping a turn before the agent was ready ends here, and it is a stop, not a failure.
        static const QRegularExpression cancelled(
            QStringLiteral("^(Turn cancelled|Session no longer running) before the agent was ready"),
            QRegularExpression::CaseInsensitiveOption);
        if (cancelled.match(payload.value("message").toString()).hasMatch()) {
            m_interrupted = false;
            m_stopPending = false;
            sealReply();
            setBusy(false);
            saveCache();
        }
    } else if (type == QLatin1String("request.cancel")) {
        m_approvals.removeAt(m_approvals.rowOfServerRequest(payload.value("id")));
    } else if (type == QLatin1String("approval.cancelled")) {
        m_approvals.removeAt(m_approvals.rowOfRequest(payload.value("request_id").toString()));
    }
}

void Backend::onServerRequest(const QJsonValue &id, const QString &method, const QJsonObject &params) {
    if (method != QLatin1String("approval"))
        return;
    const int row = m_approvals.rowOfRequest(params.value("request_id").toString());
    if (row >= 0)
        m_approvals[row].serverRequestId = id;
    else
        addApproval(id, params);
}

void Backend::addApproval(const QJsonValue &serverRequestId, const QJsonObject &params) {
    ApprovalModel::Approval approval;
    approval.number = m_nextNumber++;
    approval.serverRequestId = serverRequestId;
    approval.requestId = params.value("request_id").toString();
    approval.sessionId = params.value("session_id").toString();
    approval.command = params.value("command").toString();
    approval.description = params.value("description").toString();
    m_approvals.append(approval);
    if (m_notifier)
        m_notifier->approval(approval.number, m_config.name, approval.command);
}

bool Backend::answer(int number, const QString &choice) {
    const int row = m_approvals.rowOfNumber(number);
    if (row < 0 || m_client.status() != GatewayClient::Status::Connected)
        return false;
    const ApprovalModel::Approval approval = m_approvals[row];
    if (!approval.serverRequestId.isUndefined() && !approval.serverRequestId.isNull())
        m_client.respond(approval.serverRequestId, QJsonObject{{"choice", choice}});
    else
        m_client.call(QStringLiteral("approval.respond"),
                      QJsonObject{{"session_id", approval.sessionId}, {"profile", m_profile}, {"choice", choice},
                                  {"all", false}, {"request_id", approval.requestId}});
    m_approvals.removeAt(row);
    return true;
}

QJsonObject Backend::control(const QJsonObject &request) {
    const QString command = request.value("command").toString();
    if (command == QLatin1String("open")) {
        emit openRequested();
        return {{"ok", true}};
    }
    if (command == QLatin1String("approve") || command == QLatin1String("deny")) {
        const int number = request.value("number").toInt();
        if (m_approvals.rowOfNumber(number) < 0)
            return {{"ok", false}, {"error", QStringLiteral("no approval %1 is waiting").arg(number)}};
        const bool done = command == QLatin1String("approve") ? approve(number) : deny(number);
        if (!done)
            return {{"ok", false}, {"error", QStringLiteral("not connected to the gateway, so nothing was sent")}};
        return {{"ok", true}};
    }
    if (command == QLatin1String("status")) {
        QJsonArray waiting;
        for (const ApprovalModel::Approval &approval : m_approvals.items())
            waiting.append(QJsonObject{{"number", approval.number}, {"command", approval.command}});
        return {{"ok", true}, {"status", status()}, {"gateway", m_config.name}, {"approvals", waiting},
                {"error", m_client.lastError()}};
    }
    return {{"ok", false}, {"error", QStringLiteral("unknown command")}};
}

QString Backend::configPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/lookout/gateways.json");
}

QString Backend::cachePath() {
    // One chat per gateway today, so its transcript is one file named for the gateway. HQ's several
    // chats per bot (spec 03) will want a file per session under this directory.
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lookout/transcripts");
}

// The last transcript paints first: the gateway may be slow, away or gone, and a chat that shows
// what was already said is still worth something.
void Backend::paintCache() {
    if (m_cachePath.isEmpty() || m_config.name.isEmpty() || m_messages.count() > 0)
        return;
    QFile file(cacheFile(m_cachePath, m_config.name));
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue &value : QJsonDocument::fromJson(file.readAll()).object().value("messages").toArray()) {
        const QJsonObject entry = value.toObject();
        const QString kind = entry.value("kind").toString();
        const QString text = entry.value("text").toString();
        if (!kind.isEmpty() && !text.isEmpty())
            m_messages.append({kind, text, false});
    }
}

// Written once a turn has something worth keeping, never for every delta.
void Backend::saveCache() {
    if (m_cachePath.isEmpty() || m_config.name.isEmpty())
        return;
    QJsonArray messages;
    for (int row = qMax(0, m_messages.count() - CacheMessages); row < m_messages.count(); ++row)
        messages.append(QJsonObject{{"kind", m_messages.at(row).kind}, {"text", m_messages.at(row).text}});
    QDir().mkpath(m_cachePath);
    QSaveFile file(cacheFile(m_cachePath, m_config.name));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"gateway", m_config.name}, {"messages", messages}}).toJson());
    file.commit();
}

QList<GatewayConfig> Backend::readGateways(const QString &path, QString *error) {
    QList<GatewayConfig> gateways;
    QFile file(path);
    if (!file.exists())
        return gateways;
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return gateways;
    }
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError) {
        if (error)
            *error = QStringLiteral("%1 isn't valid JSON: %2").arg(path, parse.errorString());
        return gateways;
    }
    for (const QJsonValue &value : document.object().value("gateways").toArray()) {
        const QJsonObject entry = value.toObject();
        GatewayConfig config{entry.value("name").toString(), QUrl(entry.value("url").toString()),
                             entry.value("username").toString()};
        if (!config.name.isEmpty() && config.url.isValid())
            gateways.append(config);
    }
    return gateways;
}

bool Backend::writeGateways(const QString &path, const QList<GatewayConfig> &gateways, QString *error) {
    QJsonArray list;
    for (const GatewayConfig &config : gateways)
        list.append(QJsonObject{{"name", config.name}, {"url", config.url.toString()}, {"username", config.username}});
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"gateways", list}}).toJson());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}
