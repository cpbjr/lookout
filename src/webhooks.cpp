// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "webhooks.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

#include "diagnostics.h"
#include "gatewayclient.h"

namespace Webhooks {

QString deliverLabel(const QString &deliver) {
    static const QHash<QString, QString> known{{"log", "Log"}, {"telegram", "Telegram"}, {"discord", "Discord"},
                                               {"slack", "Slack"}, {"email", "Email"}, {"github_comment", "GitHub Comment"}};
    const QString key = deliver.trimmed().toLower();
    if (key.isEmpty())
        return QObject::tr("Log");
    if (known.contains(key))
        return known.value(key);
    QString words = deliver;
    words.replace(u'_', u' ');
    return words.left(1).toUpper() + words.mid(1);
}

bool needsChat(const QString &deliver) {
    return QStringList{"telegram", "discord", "slack"}.contains(deliver.trimmed().toLower());
}

namespace {
QJsonArray list(const QString &text) {
    QJsonArray out;
    for (const QString &part : text.split(u','))
        if (!part.trimmed().isEmpty())
            out.append(part.trimmed());
    return out;
}

} // namespace

QString failure(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString()
                                                            : json.value("message").toString(json.value("error").toString());
    return detail.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : detail;
}

QJsonObject payload(const QString &name, const QString &description, const QString &events, const QString &skills,
                    const QString &deliver, const QString &chatId, bool payloadOnly, const QString &prompt) {
    QJsonObject out{{"name", name.trimmed()}};
    if (!description.trimmed().isEmpty())
        out.insert("description", description.trimmed());
    if (!list(events).isEmpty())
        out.insert("events", list(events));
    if (!list(skills).isEmpty())
        out.insert("skills", list(skills));
    if (!deliver.trimmed().isEmpty())
        out.insert("deliver", deliver.trimmed());
    if (needsChat(deliver) && !chatId.trimmed().isEmpty())
        out.insert("deliver_chat_id", chatId.trimmed());
    if (payloadOnly)
        out.insert("deliver_only", true);
    if (!prompt.trimmed().isEmpty())
        out.insert("prompt", prompt.trimmed());
    return out;
}

} // namespace Webhooks

QVariantList WebhooksPage::rows() const {
    QVariantList out;
    for (const Hook &hook : m_hooks) {
        const QString events = hook.events.isEmpty() ? tr("All Events") : hook.events.join(QStringLiteral(", "));
        out.append(QVariantMap{{"name", hook.name}, {"line", events + QStringLiteral(" → ") + Webhooks::deliverLabel(hook.deliver)},
                               {"description", hook.description}, {"on", hook.on}, {"url", hook.url}});
    }
    return out;
}

void WebhooksPage::load() {
    if (!m_client)
        return;
    m_client->get(QStringLiteral("/api/webhooks"), {}, [this](int status, const QByteArray &body) {
        if (status != 200) {
            m_error = Webhooks::failure(status, body);
            m_loaded = true;
            emit changed();
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_error.clear();
        m_receiverOn = json.value("enabled").toBool();
        m_hooks.clear();
        for (const QJsonValue &value : json.value("subscriptions").toArray()) {
            const QJsonObject row = value.toObject();
            Hook hook;
            hook.name = row.value("name").toString();
            if (hook.name.isEmpty())
                continue;
            hook.description = row.value("description").toString();
            for (const QJsonValue &event : row.value("events").toArray())
                if (!event.toString().isEmpty())
                    hook.events << event.toString();
            hook.deliver = row.value("deliver").toString();
            hook.url = row.value("url").toString();
            hook.on = row.contains("enabled") ? row.value("enabled").toBool() : true;
            m_hooks.append(hook);
        }
        m_loaded = true;
        emit changed();
    });
}

void WebhooksPage::turnOn() {
    if (!m_client || m_turningOn)
        return;
    m_turningOn = true;
    emit changed();
    m_client->post(QStringLiteral("/api/webhooks/enable"), {}, QJsonObject{}, [this](int status, const QByteArray &body) {
        m_turningOn = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || json.value("ok") == QJsonValue(false)) {
            emit changed();
            emit notice(Diagnostics::failed(tr("Couldn’t turn on webhooks: %1").arg(Webhooks::failure(status, body))));
            return;
        }
        m_receiverOn = json.value("enabled").toBool(true);
        m_needsRestart = json.value("needs_restart").toBool() && !json.value("restart_started").toBool();
        emit changed();
        load();
    });
}

void WebhooksPage::setOn(const QString &name, bool on) {
    auto it = std::find_if(m_hooks.begin(), m_hooks.end(), [&](const Hook &h) { return h.name == name; });
    if (!m_client || it == m_hooks.end() || it->on == on)
        return;
    it->on = on; // at once, and put back if the gateway refuses
    emit changed();
    const QString path = QStringLiteral("/api/webhooks/%1/enabled").arg(QString::fromLatin1(QUrl::toPercentEncoding(name)));
    m_client->send("PUT", path, {}, QJsonObject{{"enabled", on}}, [this, name, on](int status, const QByteArray &body) {
        if (status == 200)
            return;
        for (Hook &hook : m_hooks)
            if (hook.name == name)
                hook.on = !on;
        emit changed();
        emit notice(Diagnostics::failed((on ? tr("Couldn’t turn “%1” on: %2") : tr("Couldn’t turn “%1” off: %2")).arg(name, Webhooks::failure(status, body))));
    });
}

void WebhooksPage::remove(const QString &name) {
    if (!m_client)
        return;
    const QString path = QStringLiteral("/api/webhooks/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(name)));
    m_client->send("DELETE", path, {}, {}, [this, name](int status, const QByteArray &body) {
        if (status != 200) {
            emit notice(Diagnostics::failed(tr("Couldn’t delete “%1”: %2").arg(name, Webhooks::failure(status, body))));
            return;
        }
        m_hooks.erase(std::remove_if(m_hooks.begin(), m_hooks.end(), [&](const Hook &h) { return h.name == name; }), m_hooks.end());
        emit changed();
    });
}

void WebhooksPage::create(const QString &name, const QString &description, const QString &events, const QString &skills,
                          const QString &deliver, const QString &chatId, bool payloadOnly, const QString &prompt) {
    if (!m_client || m_creating || name.trimmed().isEmpty())
        return;
    m_creating = true;
    m_createError.clear();
    emit createdChanged();
    m_client->post(QStringLiteral("/api/webhooks"), {}, Webhooks::payload(name, description, events, skills, deliver, chatId, payloadOnly, prompt),
                   [this](int status, const QByteArray &body) {
        m_creating = false;
        if (status != 200 && status != 201) {
            m_createError = status == 409 ? tr("A webhook with that name already exists.") : Webhooks::failure(status, body);
            emit createdChanged();
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_createdUrl = json.value("url").toString();
        m_createdSecret = json.value("secret").toString();
        emit createdChanged();
        load();
    });
}

void WebhooksPage::forgetCreated() {
    m_createdSecret.clear();
    m_createdUrl.clear();
    m_createError.clear();
    emit createdChanged();
}

void WebhooksPage::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}
