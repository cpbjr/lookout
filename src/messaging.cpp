// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "messaging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>

#include "diagnostics.h"
#include "gatewayclient.h"
#include "statuspages.h"

namespace Messaging {

Status statusOf(const QJsonObject &platform) {
    const QString error = platform.value("error_message").toString().trimmed();
    if (!error.isEmpty())
        return {Diagnostics::redact(error), QStringLiteral("error")};
    if (!platform.value("configured").toBool())
        return {QObject::tr("Needs Setup"), QStringLiteral("muted")};
    if (!platform.value("enabled").toBool())
        return {QObject::tr("Off"), QStringLiteral("muted")};
    if (platform.contains("gateway_running") && !platform.value("gateway_running").toBool())
        return {QObject::tr("Not Running"), QStringLiteral("muted")};
    const QString state = platform.value("state").toString();
    if (state.isEmpty() || StatusWords::platformUp(state))
        return {QObject::tr("Connected"), QStringLiteral("ok")};
    return {StatusWords::platformState(state), StatusWords::platformDown(state, {}) ? QStringLiteral("error") : QStringLiteral("muted")};
}

QString scoped(const QString &path, const QString &profile) {
    return profile.isEmpty() || profile == QLatin1String("default") ? path : path + QStringLiteral("?profile=") + QString::fromLatin1(QUrl::toPercentEncoding(profile));
}

} // namespace Messaging

namespace {
QString failure(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString()
                                                            : json.value("message").toString(json.value("error").toString());
    return detail.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : detail;
}

// The gateway's client sends the query itself, so a scoped path is split back into its two parts.
QPair<QString, QUrlQuery> split(const QString &path) {
    const qsizetype q = path.indexOf(u'?');
    if (q < 0)
        return {path, {}};
    return {path.left(q), QUrlQuery(path.mid(q + 1))};
}
} // namespace

QJsonObject MessagingPage::platform(const QString &id) const {
    for (const QJsonObject &p : m_platforms)
        if (p.value("id").toString() == id)
            return p;
    return {};
}

QVariantList MessagingPage::platforms() const {
    QVariantList out;
    for (const QJsonObject &p : m_platforms) {
        const Messaging::Status status = Messaging::statusOf(p);
        out.append(QVariantMap{{"id", p.value("id").toString()}, {"name", p.value("name").toString(p.value("id").toString())},
                               {"status", status.words}, {"statusKind", status.kind}});
    }
    return out;
}

QVariantMap MessagingPage::detail() const {
    const QJsonObject p = platform(m_selected);
    if (p.isEmpty())
        return {};
    QVariantList keys;
    for (const QJsonValue &value : p.value("env_vars").toArray()) {
        const QJsonObject env = value.toObject();
        const QString key = env.value("key").toString();
        if (key.isEmpty())
            continue;
        keys.append(QVariantMap{{"key", key}, {"label", env.value("prompt").toString(key)}, {"description", env.value("description").toString()},
                                {"password", env.value("is_password").toBool()}, {"set", env.value("is_set").toBool()},
                                {"shown", env.value("redacted_value").toString()}, {"advanced", env.value("advanced").toBool()},
                                {"required", env.value("required").toBool()}, {"url", env.value("url").toString()}});
    }
    QVariantList pending, approved;
    for (const QJsonObject &person : m_pending) {
        if (person.value("platform").toString() != m_selected)
            continue;
        const int minutes = person.value("age_minutes").toInt(-1);
        pending.append(QVariantMap{{"userId", person.value("user_id").toVariant().toString()},
                                   {"name", person.value("user_name").toString(person.value("user_id").toVariant().toString())},
                                   {"requestId", person.value("request_id").toVariant().toString()},
                                   {"age", minutes < 0 ? QString() : minutes < 1 ? tr("just now") : tr("%n min ago", "", minutes)}});
    }
    for (const QJsonObject &person : m_approved) {
        if (person.value("platform").toString() != m_selected)
            continue;
        approved.append(QVariantMap{{"userId", person.value("user_id").toVariant().toString()},
                                    {"name", person.value("user_name").toString(person.value("user_id").toVariant().toString())}});
    }
    const Messaging::Status status = Messaging::statusOf(p);
    return {{"id", m_selected}, {"name", p.value("name").toString(m_selected)}, {"description", p.value("description").toString()},
            {"enabled", p.value("enabled").toBool()}, {"configured", p.value("configured").toBool()},
            {"docsUrl", p.value("docs_url").toString()}, {"status", status.words}, {"statusKind", status.kind},
            {"keys", keys}, {"pending", pending}, {"approved", approved}};
}

void MessagingPage::load(const QString &profile) {
    if (!m_client)
        return;
    const QString chosen = profile.isEmpty() ? QStringLiteral("default") : profile;
    if (chosen != m_profile) {
        m_profile = chosen;
        m_selected.clear();
        m_platforms.clear();
        m_loaded = false;
    }
    const int generation = ++m_generation;
    const auto [path, query] = split(Messaging::scoped(QStringLiteral("/api/messaging/platforms"), m_profile));
    m_client->get(path, query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loaded = true;
        if (status != 200) {
            m_error = failure(status, body);
            emit changed();
            return;
        }
        m_error.clear();
        m_platforms.clear();
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("platforms").toArray())
            if (!value.toObject().value("id").toString().isEmpty())
                m_platforms.append(value.toObject());
        emit changed();
    });
    readPairing();
}

void MessagingPage::readPairing() {
    const int generation = m_generation;
    const auto [path, query] = split(Messaging::scoped(QStringLiteral("/api/pairing"), m_profile));
    m_client->get(path, query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || status != 200)
            return;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_pending.clear();
        m_approved.clear();
        for (const QJsonValue &value : json.value("pending").toArray())
            m_pending.append(value.toObject());
        for (const QJsonValue &value : json.value("approved").toArray())
            m_approved.append(value.toObject());
        emit changed();
    });
}

void MessagingPage::open(const QString &id) {
    m_selected = id;
    m_testWords.clear();
    m_testing = false;
    emit testChanged();
    emit changed();
}

void MessagingPage::back() {
    m_selected.clear();
    emit changed();
}

void MessagingPage::write(const QJsonObject &body, const QString &failedWords) {
    if (!m_client || m_selected.isEmpty())
        return;
    const QString id = m_selected;
    const auto [path, query] = split(Messaging::scoped(QStringLiteral("/api/messaging/platforms/") + QString::fromLatin1(QUrl::toPercentEncoding(id)), m_profile));
    m_client->send("PUT", path, query, body, [this, failedWords](int status, const QByteArray &answer) {
        if (status != 200) {
            emit notice(Diagnostics::failed(failedWords.arg(failure(status, answer))));
            load(m_profile); // what the gateway has, again
            return;
        }
        if (!QJsonDocument::fromJson(answer).object().value("hot_served").toBool())
            m_needsRestart = true;
        load(m_profile);
    });
}

void MessagingPage::setEnabled(bool on) {
    for (QJsonObject &p : m_platforms)
        if (p.value("id").toString() == m_selected)
            p.insert("enabled", on); // at once; the read after the write says what stuck
    emit changed();
    write(QJsonObject{{"enabled", on}}, on ? tr("Couldn’t turn it on: %1") : tr("Couldn’t turn it off: %1"));
}

void MessagingPage::saveKey(const QString &key, const QString &value) {
    if (key.isEmpty() || value.trimmed().isEmpty())
        return;
    write(QJsonObject{{"env", QJsonObject{{key, value.trimmed()}}}}, tr("Couldn’t save the key: %1"));
}

void MessagingPage::clearKey(const QString &key) {
    if (!key.isEmpty())
        write(QJsonObject{{"clear_env", QJsonArray{key}}}, tr("Couldn’t remove the key: %1"));
}

void MessagingPage::test() {
    if (!m_client || m_selected.isEmpty() || m_testing)
        return;
    m_testing = true;
    m_testWords.clear();
    emit testChanged();
    const auto [path, query] = split(Messaging::scoped(QStringLiteral("/api/messaging/platforms/%1/test").arg(QString::fromLatin1(QUrl::toPercentEncoding(m_selected))), m_profile));
    m_client->post(path, query, QJsonObject{}, [this](int status, const QByteArray &body) {
        m_testing = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        m_testOk = status == 200 && json.value("ok").toBool();
        m_testWords = status == 200 ? json.value("message").toString(m_testOk ? tr("It works.") : tr("It didn’t work.")) : failure(status, body);
        m_testWords = Diagnostics::redact(m_testWords);
        emit testChanged();
    });
}

void MessagingPage::approve(const QString &requestId) {
    if (!m_client)
        return;
    // The profile goes in the body here, not the address.
    QJsonObject body{{"platform", m_selected}, {"request_id", requestId}};
    if (m_profile != QLatin1String("default"))
        body.insert("profile", m_profile);
    m_client->post(QStringLiteral("/api/pairing/approve"), QUrlQuery(), body, [this](int status, const QByteArray &answer) {
        if (status != 200)
            emit notice(Diagnostics::failed(tr("Couldn’t approve them: %1").arg(failure(status, answer))));
        readPairing();
    });
}

void MessagingPage::revoke(const QString &userId) {
    if (!m_client)
        return;
    QJsonObject body{{"platform", m_selected}, {"user_id", userId}};
    if (m_profile != QLatin1String("default"))
        body.insert("profile", m_profile);
    m_client->post(QStringLiteral("/api/pairing/revoke"), QUrlQuery(), body, [this](int status, const QByteArray &answer) {
        if (status != 200)
            emit notice(Diagnostics::failed(tr("Couldn’t remove them: %1").arg(failure(status, answer))));
        readPairing();
    });
}
