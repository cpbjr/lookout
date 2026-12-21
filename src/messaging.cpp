// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "messaging.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <QTimeZone>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>

#include "diagnostics.h"
#include "gatewayclient.h"
#include "statuspages.h"
#include "../third_party/qrcodegen/qrcodegen.hpp"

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

namespace Telegram {

QString qrImage(const QString &payload) {
    if (payload.isEmpty())
        return {};
    try {
        const QByteArray utf8 = payload.toUtf8();
        const auto code = qrcodegen::QrCode::encodeText(utf8.constData(), qrcodegen::QrCode::Ecc::MEDIUM);
        const int size = code.getSize();
        const int border = 4;
        QString path;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                if (code.getModule(x, y))
                    path += QStringLiteral("M%1,%2h1v1h-1z").arg(x + border).arg(y + border);
        const int side = size + 2 * border;
        const QString svg = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %1 %1\" shape-rendering=\"crispEdges\">"
                                           "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/><path d=\"%2\" fill=\"#000000\"/></svg>")
                                .arg(side).arg(path);
        return QStringLiteral("data:image/svg+xml;base64,") + QString::fromLatin1(svg.toUtf8().toBase64());
    } catch (const std::exception &) {
        return {}; // too long for a QR code
    }
}

QString openable(const QString &link) {
    const QUrl url(link.trimmed(), QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("https") && scheme != QLatin1String("tg")))
        return {};
    return url.toString();
}

bool isUserId(const QString &text) {
    if (text.isEmpty() || text.size() > 20)
        return false;
    for (const QChar c : text)
        if (c < u'0' || c > u'9')
            return false;
    return true;
}

QStringList userIds(const QString &typed) {
    QStringList out;
    for (const QString &piece : typed.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts)) {
        if (!isUserId(piece))
            return {};
        if (!out.contains(piece))
            out << piece;
    }
    return out;
}

QDateTime time(const QJsonValue &value) {
    if (value.isDouble() && value.toDouble() > 0)
        return QDateTime::fromMSecsSinceEpoch(qint64(value.toDouble() * 1000), QTimeZone::utc());
    QString text = value.toString().trimmed();
    if (text.isEmpty())
        return {};
    bool number = false;
    const double seconds = text.toDouble(&number);
    if (number)
        return seconds > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(seconds * 1000), QTimeZone::utc()) : QDateTime();
    if (!text.endsWith(u'Z') && !QRegularExpression(QStringLiteral("[+-]\\d{2}:?\\d{2}$")).match(text).hasMatch())
        text += u'Z';
    QDateTime at = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!at.isValid())
        at = QDateTime::fromString(text, Qt::ISODate);
    return at;
}

QString connectedWords(const QString &bot) {
    QString name = bot.trimmed();
    while (name.startsWith(u'@'))
        name.remove(0, 1);
    return name.isEmpty() ? QObject::tr("Connected to Telegram") : QObject::tr("Connected to @%1").arg(name);
}

} // namespace Telegram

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

TelegramSetup::TelegramSetup(QObject *parent) : QObject(parent) {
    m_poll.setInterval(2000);
    m_poll.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &TelegramSetup::poll);
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (m_phase == QLatin1String("waiting") && m_expires.isValid() && QDateTime::currentDateTimeUtc() >= m_expires)
            expire();
        emit tick();
    });
}

QPair<QString, QUrlQuery> TelegramSetup::where(const QString &tail) const {
    return split(Messaging::scoped(QStringLiteral("/api/messaging/telegram/onboarding") + tail, m_profile));
}

void TelegramSetup::setPhase(const QString &phase, const QString &notice) {
    m_phase = phase;
    m_notice = notice;
    if (phase != QLatin1String("waiting")) {
        m_poll.stop();
        m_tick.stop();
    }
    emit changed();
    emit tick();
}

QString TelegramSetup::remaining() const {
    if (!m_expires.isValid() || m_phase != QLatin1String("waiting"))
        return {};
    const qint64 seconds = QDateTime::currentDateTimeUtc().secsTo(m_expires);
    if (seconds <= 0)
        return {};
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

void TelegramSetup::start() {
    if (!m_client || !(m_phase == QLatin1String("idle") || m_phase == QLatin1String("expired") || m_phase == QLatin1String("failed")))
        return;
    forget();
    m_link.clear();
    m_qr.clear();
    m_bot.clear();
    m_owner.clear();
    m_expires = {};
    setPhase(QStringLiteral("starting"));
    const int generation = ++m_generation;
    const auto [path, query] = where(QStringLiteral("/start"));
    m_client->post(path, query, QJsonObject{}, [this, generation](int status, const QByteArray &body) {
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const QString pairing = json.value("pairing_id").toVariant().toString();
        if (generation != m_generation) {
            // Closed while starting: the pairing just made is given back.
            if (status == 200 && !pairing.isEmpty() && m_client) {
                const auto [gone, query] = where(QStringLiteral("/") + QString::fromLatin1(QUrl::toPercentEncoding(pairing)));
                m_client->send("DELETE", gone, query, QJsonObject{}, [](int, const QByteArray &) {});
            }
            return;
        }
        const QString deep = json.value("deep_link").toString();
        const QString payload = json.value("qr_payload").toString();
        if (status != 200 || pairing.isEmpty() || (deep.isEmpty() && payload.isEmpty())) {
            setPhase(QStringLiteral("failed"), status == 200 ? tr("Telegram’s setup service gave an answer that couldn’t be read.")
                                                             : Diagnostics::redact(failure(status, body)));
            return;
        }
        m_pairing = pairing;
        m_link = Telegram::openable(deep.isEmpty() ? payload : deep);
        m_qr = Telegram::qrImage(payload.isEmpty() ? deep : payload);
        m_expires = Telegram::time(json.value("expires_at"));
        setPhase(QStringLiteral("waiting"));
        m_poll.start();
        m_tick.start();
    });
}

void TelegramSetup::poll() {
    if (m_phase != QLatin1String("waiting") || !m_client)
        return;
    if (m_expires.isValid() && QDateTime::currentDateTimeUtc() >= m_expires)
        return expire();
    const int generation = m_generation;
    const auto [path, query] = where(QStringLiteral("/") + QString::fromLatin1(QUrl::toPercentEncoding(m_pairing)));
    m_client->get(path, query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_phase != QLatin1String("waiting"))
            return;
        if (status == 404 || status == 410)
            return expire();
        if (status != 200) {
            m_notice = tr("Still waiting for Telegram. %1").arg(Diagnostics::redact(failure(status, body)));
            emit changed();
            m_poll.start();
            return;
        }
        m_notice.clear();
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (json.value("status").toString() == QLatin1String("ready")) {
            m_bot = json.value("bot_username").toString();
            const QString owner = json.value("owner_user_id").toVariant().toString();
            m_owner = Telegram::isUserId(owner) ? owner : QString();
            setPhase(QStringLiteral("ready"));
            return;
        }
        emit changed();
        m_poll.start();
    });
}

void TelegramSetup::expire() {
    // The gateway has already dropped it, or will on its own: nothing to give back.
    m_pairing.clear();
    ++m_generation;
    setPhase(QStringLiteral("expired"));
}

void TelegramSetup::finish(const QString &typedIds) {
    if (m_phase != QLatin1String("ready") || m_pairing.isEmpty() || !m_client)
        return;
    const QStringList allowed = m_owner.isEmpty() ? Telegram::userIds(typedIds) : QStringList{m_owner};
    if (allowed.isEmpty()) {
        m_notice = tr("Add at least one Telegram user ID.");
        emit changed();
        return;
    }
    setPhase(QStringLiteral("applying"));
    QJsonObject body{{"allowed_user_ids", QJsonArray::fromStringList(allowed)}};
    if (m_profile != QLatin1String("default"))
        body.insert("profile", m_profile);
    const int generation = m_generation;
    const auto [path, query] = where(QStringLiteral("/") + QString::fromLatin1(QUrl::toPercentEncoding(m_pairing)) + QStringLiteral("/apply"));
    m_client->post(path, query, body, [this, generation](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        if (status == 404 || status == 410)
            return expire();
        if (status != 200) {
            setPhase(QStringLiteral("ready"), Diagnostics::redact(failure(status, answer)));
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(answer).object();
        if (!json.value("bot_username").toString().isEmpty())
            m_bot = json.value("bot_username").toString();
        m_pairing.clear();
        setPhase(QStringLiteral("applied"));
        emit applied(json.value("needs_restart").toBool() && !json.value("restart_started").toBool());
    });
}

void TelegramSetup::close() {
    if (m_phase == QLatin1String("applying"))
        return; // Finish is on its way: let it land.
    ++m_generation;
    forget();
    setPhase(QStringLiteral("idle"));
}

void TelegramSetup::forget() {
    if (m_pairing.isEmpty() || !m_client)
        return;
    const auto [path, query] = where(QStringLiteral("/") + QString::fromLatin1(QUrl::toPercentEncoding(m_pairing)));
    m_pairing.clear();
    m_client->send("DELETE", path, query, QJsonObject{}, [](int, const QByteArray &) {});
}

MessagingPage::MessagingPage(QObject *parent) : QObject(parent) {
    connect(&m_telegram, &TelegramSetup::applied, this, [this](bool restart) {
        if (restart)
            m_needsRestart = true;
        load(m_profile);
    });
}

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
    m_telegram.setProfile(m_profile);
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
