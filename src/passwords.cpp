// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "passwords.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QUrl>
#include <algorithm>

#include "gatewayclient.h"

namespace Passwords {

namespace {
QString text(const QJsonValue &value) {
    return value.toString().trimmed();
}
const QStringList &order() {
    static const QStringList kinds{"login", "payment", "address"};
    return kinds;
}
} // namespace

QList<Item> items(const QJsonObject &answer) {
    QList<Item> out;
    for (const QJsonValue &value : answer.value("items").toArray()) {
        const QJsonObject row = value.toObject();
        if (text(row.value("id")).isEmpty())
            continue;
        Item item;
        item.id = text(row.value("id"));
        item.kind = text(row.value("kind")).isEmpty() ? QStringLiteral("login") : text(row.value("kind"));
        item.label = text(row.value("label")).isEmpty() ? item.id : text(row.value("label"));
        item.origin = text(row.value("origin"));
        item.identifier = text(row.value("identifier"));
        out << item;
    }
    return out;
}

QList<Source> sources(const QJsonObject &answer) {
    QList<Source> out;
    for (const QJsonValue &value : answer.value("sources").toArray()) {
        const QJsonObject row = value.toObject();
        if (text(row.value("name")).isEmpty() || !row.value("needs_unlock").toBool())
            continue;
        Source s;
        s.name = text(row.value("name"));
        s.title = text(row.value("display_name")).isEmpty() ? s.name : text(row.value("display_name"));
        s.enabled = row.value("enabled").toBool();
        s.needsUnlock = true;
        s.unlocked = row.value("unlocked").toBool();
        s.installed = row.value("installed").toBool();
        out << s;
    }
    return out;
}

QString kindTitle(const QString &kind) {
    if (kind == u"login")
        return QObject::tr("Logins");
    if (kind == u"payment")
        return QObject::tr("Cards");
    if (kind == u"address")
        return QObject::tr("Addresses");
    return kind;
}

QString itemLine(const Item &item) {
    QStringList parts;
    if (!item.identifier.isEmpty())
        parts << item.identifier;
    const QString host = QUrl(item.origin).host();
    if (!host.isEmpty())
        parts << host;
    else if (!item.origin.isEmpty())
        parts << item.origin;
    return parts.join(QStringLiteral(" · "));
}

QString sourceLine(const Source &source) {
    if (!source.installed)
        return QObject::tr("Not installed on your gateway");
    if (!source.enabled)
        return QObject::tr("Off: bots don’t fill logins from it.");
    return source.unlocked ? QObject::tr("On: bots fill logins from it. Unlocked.") : QObject::tr("On, but locked: unlock it so bots can fill logins.");
}

bool validOrigin(const QString &text) {
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    return url.isValid() && (scheme == u"https" || scheme == u"http") && !url.host().isEmpty();
}

QJsonObject secret(const QString &kind, const QVariantMap &fields, QString *problem) {
    const auto field = [&fields](const char *name) { return fields.value(QLatin1String(name)).toString(); };
    if (kind == u"login") {
        const QString identifier = field("identifier").trimmed();
        if (identifier.isEmpty() || field("password").isEmpty()) {
            if (problem)
                *problem = QObject::tr("A login needs an email or username and a password.");
            return {};
        }
        return {{"identifier_type", identifier.contains(QLatin1Char('@')) ? "email" : "username"}, {"identifier", identifier},
                {"password", field("password")}};
    }
    if (kind == u"payment") {
        QString number = field("cardNumber");
        number.remove(QLatin1Char(' ')).remove(QLatin1Char('-'));
        const QStringList expiry = field("expiry").split(QLatin1Char('/'));
        if (number.isEmpty() || expiry.size() != 2) {
            if (problem)
                *problem = QObject::tr("A card needs its number and its expiry, as MM/YY.");
            return {};
        }
        return {{"card_number", number}, {"cardholder_name", field("cardName").trimmed()}, {"exp_month", expiry.at(0).trimmed()},
                {"exp_year", expiry.at(1).trimmed()}, {"cvc", field("cvc").trimmed()}, {"billing_postal_code", field("postal").trimmed()}};
    }
    if (field("line1").trimmed().isEmpty()) {
        if (problem)
            *problem = QObject::tr("An address needs its street.");
        return {};
    }
    return {{"address_line1", field("line1").trimmed()}, {"city", field("city").trimmed()}, {"postal_code", field("postal").trimmed()},
            {"country", field("country").trimmed()}};
}

} // namespace Passwords

using namespace Passwords;

void PasswordsPage::setProfile(const QString &profile) {
    const QString p = profile.trimmed() == u"default" ? QString() : profile.trimmed();
    if (p == m_profile)
        return;
    m_profile = p;
    ++m_generation;
    m_loaded = false;
    m_items.clear();
    m_sources.clear();
    emit changed();
}

QString PasswordsPage::keyCount(int n) {
    if (n < 0)
        return QString();
    return n == 0 ? tr("None set") : tr("%1 set").arg(n);
}

QJsonObject PasswordsPage::params(QJsonObject extra) const {
    if (!m_profile.isEmpty())
        extra.insert("profile", m_profile);
    return extra;
}

QVariantList PasswordsPage::groups() const {
    QMap<QString, QList<Item>> byKind;
    for (const Item &item : m_items)
        byKind[item.kind] << item;
    QStringList kinds;
    for (const QString &k : order())
        if (byKind.contains(k))
            kinds << k;
    QStringList others = byKind.keys();
    others.erase(std::remove_if(others.begin(), others.end(), [](const QString &k) { return order().contains(k); }), others.end());
    kinds << others;
    QVariantList out;
    for (const QString &kind : kinds) {
        QList<Item> list = byKind.value(kind);
        std::sort(list.begin(), list.end(), [](const Item &a, const Item &b) { return a.label.compare(b.label, Qt::CaseInsensitive) < 0; });
        QVariantList rows;
        for (const Item &item : list)
            rows.append(QVariantMap{{"id", item.id}, {"label", item.label}, {"line", itemLine(item)}});
        out.append(QVariantMap{{"kind", kind}, {"title", kindTitle(kind)}, {"items", rows}});
    }
    return out;
}

QVariantList PasswordsPage::managers() const {
    QVariantList out;
    for (const Source &s : m_sources)
        out.append(QVariantMap{{"name", s.name}, {"title", s.title}, {"line", sourceLine(s)}, {"enabled", s.enabled},
                               {"unlocked", s.unlocked}, {"installed", s.installed}});
    return out;
}

QString PasswordsPage::labelOf(const QString &id) const {
    for (const Item &item : m_items)
        if (item.id == id)
            return item.label;
    return QString();
}

void PasswordsPage::load() {
    if (!m_client)
        return;
    const int generation = ++m_generation;
    auto pending = std::make_shared<int>(3);
    const auto done = [this, generation, pending] {
        if (generation != m_generation || --*pending > 0)
            return;
        m_loaded = true;
        emit changed();
    };
    m_client->call(QStringLiteral("vault.list"), params(), [this, generation, done](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation)
            return;
        if (error.isEmpty()) {
            m_items = items(result.toObject());
            m_error.clear();
        } else {
            m_items.clear();
            const int code = error.value("code").toInt();
            m_error = code == -32601 ? tr("This Hermes has no vault yet. Update Hermes to save logins, cards and addresses.")
                                     : error.value("message").toString().trimmed();
            if (m_error.isEmpty())
                m_error = tr("Your gateway didn’t answer.");
        }
        done();
    });
    // A Hermes without password managers has none to list.
    m_client->call(QStringLiteral("vault.sources"), params(), [this, generation, done](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation)
            return;
        m_sources = error.isEmpty() ? sources(result.toObject()) : QList<Source>();
        done();
    });
    m_client->get(QStringLiteral("/api/env"), {}, [this, generation, done](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_providerKeys = m_toolKeys = -1;
        if (status == 200) {
            m_providerKeys = m_toolKeys = 0;
            const QJsonObject env = QJsonDocument::fromJson(body).object();
            for (auto it = env.begin(); it != env.end(); ++it) {
                const QJsonObject row = it.value().toObject();
                if (!row.value("is_set").toBool())
                    continue;
                const QString category = row.value("category").toString();
                if (category == u"provider")
                    ++m_providerKeys;
                else if (category == u"tool")
                    ++m_toolKeys;
            }
        }
        done();
    });
}

void PasswordsPage::write(const QString &method, const QJsonObject &p, const QString &doneText, std::function<void()> after) {
    if (!m_client || m_busy)
        return;
    m_busy = true;
    m_failure.clear();
    emit changed();
    m_client->call(method, p, [this, doneText, after](const QJsonValue &, const QJsonObject &error) {
        m_busy = false;
        if (error.isEmpty()) {
            if (!doneText.isEmpty())
                emit notice(doneText);
            if (after)
                after();
            load();
        } else {
            m_failure = error.value("message").toString().trimmed();
            if (m_failure.isEmpty())
                m_failure = tr("Your gateway didn’t accept the change.");
        }
        emit changed();
    });
}

QString PasswordsPage::add(const QString &kind, const QString &label, const QString &origin, const QVariantMap &fields) {
    if (label.trimmed().isEmpty())
        return tr("Give it a name.");
    if (!validOrigin(origin))
        return tr("Type the website’s address, starting with https://.");
    QString problem;
    const QJsonObject s = secret(kind, fields, &problem);
    if (!problem.isEmpty())
        return problem;
    if (m_busy)
        return tr("Still saving the last change.");
    const QString name = label.trimmed();
    write(QStringLiteral("vault.add"), params({{"kind", kind}, {"label", name}, {"origin", origin.trimmed()}, {"secret", s}}),
          tr("Added %1 to the vault.").arg(name), [this, name] { emit added(name); });
    return QString();
}

void PasswordsPage::remove(const QString &id) {
    const QString name = labelOf(id);
    if (name.isEmpty())
        return;
    write(QStringLiteral("vault.remove"), params({{"id", id}}), tr("Deleted %1.").arg(name));
}

void PasswordsPage::setManagerOn(const QString &name, bool on) {
    write(QStringLiteral("vault.source.set"), params({{"name", name}, {"enabled", on}}), QString());
}

void PasswordsPage::unlock(const QString &name, const QString &password) {
    if (password.isEmpty())
        return;
    QString title = name;
    for (const Source &s : m_sources)
        if (s.name == name)
            title = s.title;
    write(QStringLiteral("vault.unlock"), params({{"name", name}, {"password", password}}), tr("%1 is unlocked.").arg(title),
          [this, name] { emit unlocked(name); });
}

void PasswordsPage::lock(const QString &name) {
    write(QStringLiteral("vault.lock"), params({{"name", name}}), QString());
}

void PasswordsPage::dismissFailure() {
    m_failure.clear();
    emit changed();
}
