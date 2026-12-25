// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "delegation.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <QUrl>

#include "gatewayclient.h"
#include "modelnames.h"

namespace Delegation {

namespace {
QString text(const QJsonValue &value) {
    return value.toString().trimmed();
}
QString pretty(const QString &raw) {
    QString out = raw;
    out.replace(QLatin1Char('_'), QLatin1Char(' ')).replace(QLatin1Char('-'), QLatin1Char(' '));
    if (!out.isEmpty())
        out[0] = out[0].toUpper();
    return out;
}
} // namespace

QString normalized(const QString &mode) {
    const QString trimmed = mode.trimmed().toLower();
    return trimmed.isEmpty() ? QString::fromLatin1(DefaultMode) : trimmed;
}

bool isPluginMode(const QString &mode) {
    return mode == QLatin1String(ModelMap) || mode == QLatin1String(ProfileRoutes);
}

QString title(const QString &mode, const QString &label) {
    if (mode == QLatin1String(DefaultMode))
        return QObject::tr("Default");
    if (mode == QLatin1String(ModelMap))
        return QObject::tr("Model routes");
    if (mode == QLatin1String(ProfileRoutes))
        return QObject::tr("Profile routes");
    return label.trimmed().isEmpty() ? pretty(mode) : label.trimmed();
}

QString blurb(const QString &mode, const QString &description) {
    if (!description.trimmed().isEmpty())
        return description.trimmed();
    if (mode == QLatin1String(DefaultMode))
        return QObject::tr("Every subagent uses the bot’s subagent model, else its main model.");
    if (mode == QLatin1String(ModelMap))
        return QObject::tr("Name a few models. The agent picks one for each subagent.");
    if (mode == QLatin1String(ProfileRoutes))
        return QObject::tr("Subagents run as one of your Hermes profiles, with its own model, skills and keys.");
    return QObject::tr("From a plugin. Its settings live with that plugin.");
}

QStringList efforts() {
    return {QString(), "none", "minimal", "low", "medium", "high", "xhigh", "max", "ultra"};
}

QStringList tiers() {
    return {QString(), "normal", "fast", "ultrafast"};
}

QString effortLabel(const QString &effort) {
    const QString e = effort.trimmed().toLower();
    if (e.isEmpty())
        return QObject::tr("Subagent default");
    if (e == u"none")
        return QObject::tr("None");
    if (e == u"minimal")
        return QObject::tr("Minimal");
    if (e == u"low")
        return QObject::tr("Low");
    if (e == u"medium")
        return QObject::tr("Medium");
    if (e == u"high")
        return QObject::tr("High");
    if (e == u"xhigh")
        return QObject::tr("Extra high");
    if (e == u"max")
        return QObject::tr("Max");
    if (e == u"ultra")
        return QObject::tr("Ultra");
    return pretty(e);
}

QString tierLabel(const QString &tier) {
    const QString t = tier.trimmed().toLower();
    if (t.isEmpty())
        return QObject::tr("Subagent default");
    if (t == u"normal")
        return QObject::tr("Normal");
    if (t == u"fast")
        return QObject::tr("Fast");
    if (t == u"ultrafast")
        return QObject::tr("Ultrafast");
    return pretty(t);
}

Routing read(const QJsonObject &answer) {
    Routing out;
    out.configured = normalized(answer.value("configured").toString());
    out.blocked = text(answer.value("blocked_reason"));
    for (const QJsonValue &value : answer.value("backends").toArray()) {
        const QJsonObject row = value.toObject();
        if (text(row.value("name")).isEmpty())
            continue;
        Backend b;
        b.name = normalized(row.value("name").toString());
        b.label = text(row.value("label"));
        b.description = text(row.value("description"));
        b.available = row.value("available").toBool(true);
        b.reason = text(row.value("reason"));
        b.builtin = row.value("builtin").toBool(b.name == QLatin1String(DefaultMode));
        out.backends << b;
    }
    const QJsonObject map = answer.value(ModelMap).toObject();
    QStringList names;
    for (const QJsonValue &value : map.value("options").toArray()) {
        const QJsonObject route = value.toObject();
        if (text(route.value("name")).isEmpty())
            continue;
        out.routes << route;
        names << text(route.value("name"));
    }
    out.defaultRoute = names.contains(text(map.value("default"))) ? text(map.value("default")) : QString();
    const QJsonObject routes = answer.value(ProfileRoutes).toObject();
    QStringList allowed;
    for (const QJsonValue &value : routes.value("profiles").toArray()) {
        const QJsonObject row = value.toObject();
        if (text(row.value("name")).isEmpty())
            continue;
        out.profileRoutes << row;
        allowed << text(row.value("name"));
    }
    out.defaultProfile = allowed.contains(text(routes.value("default"))) ? text(routes.value("default")) : QString();
    for (const QJsonValue &value : answer.value("profiles").toArray())
        if (!value.toString().trimmed().isEmpty() && !out.profiles.contains(value.toString().trimmed()))
            out.profiles << value.toString().trimmed();
    return out;
}

QStringList modes(const Routing &routing) {
    QStringList out{DefaultMode, ModelMap, ProfileRoutes};
    for (const Backend &b : routing.backends)
        if (!b.builtin && !out.contains(b.name))
            out << b.name;
    if (!out.contains(routing.configured))
        out << routing.configured;
    return out;
}

const Backend *backend(const Routing &routing, const QString &mode) {
    for (const Backend &b : routing.backends)
        if (b.name == mode)
            return &b;
    return nullptr;
}

QString summary(const QJsonObject &route, const std::function<QString(const QString &)> &providerName,
                const std::function<QString(const QString &, const QString &)> &modelName) {
    QStringList parts;
    const QString provider = text(route.value("provider"));
    const QString baseUrl = text(route.value("base_url"));
    if (!provider.isEmpty())
        parts << providerName(provider);
    else if (!baseUrl.isEmpty())
        parts << (QUrl(baseUrl).host().isEmpty() ? baseUrl : QUrl(baseUrl).host());
    const QString model = text(route.value("model"));
    if (!model.isEmpty())
        parts << modelName(provider, model);
    if (!text(route.value("reasoning_effort")).isEmpty())
        parts << effortLabel(text(route.value("reasoning_effort")));
    if (!text(route.value("service_tier")).isEmpty())
        parts << tierLabel(text(route.value("service_tier")));
    if (route.value("daybreak").toBool())
        parts << QStringLiteral("Daybreak");
    const QJsonValue fallbacks = route.value("fallback_providers");
    if (fallbacks.isArray() && !fallbacks.toArray().isEmpty())
        parts << QObject::tr("+%n fallbacks", nullptr, int(fallbacks.toArray().size()));
    else if (fallbacks.isArray())
        parts << QObject::tr("No fallback");
    return parts.join(QStringLiteral(" · "));
}

QHash<QString, QString> problems(const QVariantMap &draft, const QStringList &taken) {
    QHash<QString, QString> out;
    const QString name = draft.value("name").toString().trimmed();
    if (name.isEmpty())
        out.insert("name", QObject::tr("Enter a route name."));
    else if (name.contains(QRegularExpression(QStringLiteral("\\s"))))
        out.insert("name", QObject::tr("Route names can’t contain spaces."));
    else if (std::any_of(taken.begin(), taken.end(), [&](const QString &t) { return t.compare(name, Qt::CaseInsensitive) == 0; }))
        out.insert("name", QObject::tr("Another route already uses that name."));
    if (draft.value("description").toString().trimmed().isEmpty())
        out.insert("description", QObject::tr("Add a short description so the agent knows when to pick this route."));
    if (draft.value("provider").toString().trimmed().isEmpty() && draft.value("endpoint").toString().trimmed().isEmpty())
        out.insert("provider", QObject::tr("Choose a provider."));
    if (draft.value("model").toString().trimmed().isEmpty())
        out.insert("model", QObject::tr("Choose or enter a model."));
    return out;
}

QJsonObject apply(const QJsonObject &previous, const QVariantMap &draft) {
    QJsonObject out = previous;
    out.remove("original_name");
    const auto set = [&out](const char *key, const QString &value) {
        if (value.trimmed().isEmpty())
            out.remove(QLatin1String(key));
        else
            out.insert(QLatin1String(key), value.trimmed());
    };
    set("name", draft.value("name").toString());
    set("description", draft.value("description").toString());
    set("provider", draft.value("provider").toString());
    set("model", draft.value("model").toString());
    set("reasoning_effort", draft.value("effort").toString());
    set("service_tier", draft.value("tier").toString());
    // Fallbacks it has stay; with none, "No fallback" saves an empty list so it doesn't inherit the subagent chain.
    const QJsonArray fallbacks = previous.value("fallback_providers").toArray();
    if (fallbacks.isEmpty()) {
        if (draft.value("noFallbacks").toBool())
            out.insert("fallback_providers", QJsonArray());
        else
            out.remove("fallback_providers");
    }
    if (!text(previous.value("name")).isEmpty())
        out.insert("original_name", text(previous.value("name")));
    return out;
}

QJsonObject modelMap(const QList<QJsonObject> &routes, const QString &defaultRoute) {
    QJsonArray options;
    for (const QJsonObject &route : routes)
        options.append(route);
    return {{"options", options}, {"default", defaultRoute.isEmpty() ? QJsonValue() : QJsonValue(defaultRoute)}};
}

QJsonObject profileMap(const QList<QJsonObject> &profiles, const QString &defaultProfile) {
    QJsonArray rows;
    for (const QJsonObject &row : profiles)
        rows.append(row);
    return {{"profiles", rows}, {"default", defaultProfile.isEmpty() ? QJsonValue() : QJsonValue(defaultProfile)}};
}

} // namespace Delegation

using namespace Delegation;

void DelegationPage::setProfile(const QString &profile, const QString &botName) {
    const QString p = profile.trimmed() == u"default" ? QString() : profile.trimmed();
    if (p == m_profile && botName == m_botName)
        return;
    const bool moved = p != m_profile;
    m_profile = p;
    m_botName = botName;
    if (moved) {
        ++m_generation;
        m_loaded = false;
        m_routing = {};
    }
    emit changed();
}

void DelegationPage::setCatalog(const QVariantList &catalog) {
    if (catalog == m_catalog)
        return;
    m_catalog = catalog;
    emit changed();
}

QUrlQuery DelegationPage::query() const {
    QUrlQuery q;
    if (!m_profile.isEmpty())
        q.addQueryItem(QStringLiteral("profile"), m_profile);
    return q;
}

QVariantList DelegationPage::modes() const {
    QVariantList out;
    for (const QString &mode : Delegation::modes(m_routing)) {
        const Backend *b = backend(m_routing, mode);
        // A backend the gateway didn't list isn't running there; Default always is.
        const bool available = mode == QLatin1String(DefaultMode) || (b && b->available);
        QString reason;
        if (!available)
            reason = isPluginMode(mode) ? tr("Needs the Advanced Delegation plugin.") : b && !b->reason.isEmpty() ? b->reason : tr("Not on this gateway.");
        out.append(QVariantMap{{"name", mode}, {"title", title(mode, b ? b->label : QString())},
                               {"blurb", blurb(mode, b ? b->description : QString())}, {"available", available},
                               {"reason", reason}, {"plugin", isPluginMode(mode)}});
    }
    return out;
}

bool DelegationPage::pluginMissing() const {
    if (!m_loaded)
        return false;
    for (const char *mode : {ModelMap, ProfileRoutes}) {
        const Backend *b = backend(m_routing, QLatin1String(mode));
        if (!b || !b->available)
            return true;
    }
    return false;
}

QString DelegationPage::providerName(const QString &slug) const {
    for (const QVariant &value : m_catalog) {
        const QVariantMap row = value.toMap();
        if (row.value("slug").toString().compare(slug, Qt::CaseInsensitive) == 0)
            return row.value("name").toString();
    }
    return ModelNames::plainProviderName(slug);
}

QString DelegationPage::modelName(const QString &provider, const QString &model) const {
    for (const QVariant &value : m_catalog) {
        const QVariantMap row = value.toMap();
        if (!provider.isEmpty() && row.value("slug").toString().compare(provider, Qt::CaseInsensitive) != 0)
            continue;
        for (const QVariant &m : row.value("models").toList())
            if (m.toMap().value("id").toString() == model)
                return m.toMap().value("name").toString();
    }
    return model;
}

QVariantList DelegationPage::routes() const {
    QVariantList out;
    const auto provider = [this](const QString &slug) { return providerName(slug); };
    const auto model = [this](const QString &p, const QString &m) { return modelName(p, m); };
    for (const QJsonObject &route : m_routing.routes) {
        const QString name = route.value("name").toString().trimmed();
        out.append(QVariantMap{{"name", name}, {"description", route.value("description").toString().trimmed()},
                               {"summary", summary(route, provider, model)}, {"isDefault", name == m_routing.defaultRoute}});
    }
    return out;
}

QVariantList DelegationPage::profiles() const {
    QStringList names = m_routing.profiles;
    for (const QJsonObject &row : m_routing.profileRoutes)
        if (!names.contains(row.value("name").toString().trimmed()))
            names << row.value("name").toString().trimmed();
    QVariantList out;
    for (const QString &name : names) {
        const QJsonObject *entry = nullptr;
        for (const QJsonObject &row : m_routing.profileRoutes)
            if (row.value("name").toString().trimmed() == name)
                entry = &row;
        out.append(QVariantMap{{"name", name}, {"allowed", entry != nullptr},
                               {"description", entry ? entry->value("description").toString().trimmed() : QString()},
                               {"isDefault", name == m_routing.defaultProfile}});
    }
    return out;
}

QVariantList DelegationPage::effortChoices() const {
    QVariantList out;
    for (const QString &e : efforts())
        out.append(QVariantMap{{"value", e}, {"label", effortLabel(e)}});
    return out;
}

QVariantList DelegationPage::tierChoices() const {
    QVariantList out;
    for (const QString &t : tiers())
        out.append(QVariantMap{{"value", t}, {"label", tierLabel(t)}});
    return out;
}

void DelegationPage::load() {
    if (!m_client)
        return;
    const int generation = ++m_generation;
    m_client->get(QStringLiteral("/api/delegation/routing"), query(), [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status == 200) {
            m_routing = read(answer);
            m_error.clear();
        } else if (status == 404) {
            m_routing = {};
            m_error = tr("This Hermes is too old for subagent routing. Update Hermes, then open this page again.");
        } else {
            const QString detail = answer.value("detail").toString();
            m_error = status == 0 ? tr("Your gateway didn’t answer.") : !detail.isEmpty() ? detail : tr("Your gateway answered %1.").arg(status);
        }
        m_loaded = true;
        emit changed();
    });
}

void DelegationPage::put(const QString &path, const QJsonObject &body, const QString &title, std::function<void(const QJsonObject &)> apply) {
    if (!m_client || m_busy)
        return;
    m_busy = true;
    emit changed();
    // A read still on its way would bring back the routes from before this change.
    const int generation = ++m_generation;
    m_client->send("PUT", path, query(), body, [this, generation, title, apply](int status, const QByteArray &raw) {
        m_busy = false;
        if (generation != m_generation) {
            emit changed();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(raw).object();
        if (status == 200 && answer.value("ok") != QJsonValue(false)) {
            apply(answer);
            emit changed();
            return;
        }
        QString reason = answer.value("error").toString().trimmed();
        if (reason.isEmpty())
            reason = answer.value("detail").toString().trimmed();
        if (reason.isEmpty())
            reason = answer.value("message").toString().trimmed();
        if (reason.isEmpty())
            reason = status == 0 ? tr("Your gateway didn’t answer.") : tr("Your gateway didn’t take the change.");
        emit failed(title, reason);
        // What the gateway has now.
        load();
    });
}

void DelegationPage::selectMode(const QString &mode) {
    const QString m = normalized(mode);
    if (m == m_routing.configured && m_routing.blocked.isEmpty())
        return;
    const QString shown = title(m, backend(m_routing, m) ? backend(m_routing, m)->label : QString());
    put(QStringLiteral("/api/delegation/backend"), {{"backend", m}}, tr("Couldn’t switch to %1").arg(shown), [this, m, shown](const QJsonObject &answer) {
        m_routing.configured = normalized(answer.value("backend").toString(m));
        m_routing.blocked.clear();
        emit notice(tr("Subagents use %1 from their next chat.").arg(shown));
        load();
    });
}

int DelegationPage::routeIndex(const QString &name) const {
    for (int i = 0; i < m_routing.routes.size(); ++i)
        if (m_routing.routes.at(i).value("name").toString().trimmed() == name)
            return i;
    return -1;
}

QVariantMap DelegationPage::draft(const QString &name) const {
    const int at = routeIndex(name);
    if (at < 0)
        return {{"name", QString()}, {"description", QString()}, {"provider", QString()}, {"model", QString()}, {"effort", QString()},
                {"tier", QString()}, {"noFallbacks", false}, {"fallbacks", 0}, {"endpoint", QString()}};
    const QJsonObject route = m_routing.routes.at(at);
    const QJsonValue fallbacks = route.value("fallback_providers");
    return {{"name", name}, {"description", route.value("description").toString().trimmed()}, {"provider", route.value("provider").toString().trimmed()},
            {"model", route.value("model").toString().trimmed()}, {"effort", route.value("reasoning_effort").toString().trimmed()},
            {"tier", route.value("service_tier").toString().trimmed()},
            {"noFallbacks", fallbacks.isArray() && fallbacks.toArray().isEmpty()}, {"fallbacks", int(fallbacks.toArray().size())},
            {"endpoint", route.value("base_url").toString().trimmed()}};
}

QVariantMap DelegationPage::check(const QString &original, const QVariantMap &draft) const {
    QStringList taken;
    for (const QJsonObject &route : m_routing.routes)
        if (route.value("name").toString().trimmed() != original)
            taken << route.value("name").toString().trimmed();
    QVariantMap out;
    const QHash<QString, QString> found = problems(draft, taken);
    for (auto it = found.cbegin(); it != found.cend(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

bool DelegationPage::saveRoute(const QString &original, const QVariantMap &draft) {
    if (!check(original, draft).isEmpty() || m_busy)
        return false;
    const int at = routeIndex(original);
    QList<QJsonObject> next = m_routing.routes;
    const QJsonObject route = apply(at >= 0 ? next.at(at) : QJsonObject(), draft);
    const QString name = route.value("name").toString();
    QString defaultRoute = m_routing.defaultRoute;
    if (at >= 0) {
        next[at] = route;
        if (defaultRoute == original)
            defaultRoute = name;
    } else {
        next << route;
    }
    saveRoutes(next, defaultRoute, at >= 0 ? tr("Saved %1.").arg(name) : tr("Added %1.").arg(name));
    return true;
}

QString DelegationPage::removeRouteMessage(const QString &name) const {
    return name == m_routing.defaultRoute ? tr("This is your default route. Subagents that don’t pick one will use your main model.")
                                          : tr("Subagents won’t be able to pick this route any more.");
}

void DelegationPage::removeRoute(const QString &name) {
    const int at = routeIndex(name);
    if (at < 0)
        return;
    QList<QJsonObject> next = m_routing.routes;
    next.removeAt(at);
    saveRoutes(next, m_routing.defaultRoute == name ? QString() : m_routing.defaultRoute, tr("Deleted %1.").arg(name));
}

void DelegationPage::makeDefaultRoute(const QString &name) {
    if (name == m_routing.defaultRoute || (!name.isEmpty() && routeIndex(name) < 0))
        return;
    saveRoutes(m_routing.routes, name, QString());
}

void DelegationPage::moveRoute(const QString &name, int by) {
    const int at = routeIndex(name);
    const int to = at + by;
    if (at < 0 || to < 0 || to >= m_routing.routes.size())
        return;
    QList<QJsonObject> next = m_routing.routes;
    next.move(at, to);
    saveRoutes(next, m_routing.defaultRoute, QString());
}

void DelegationPage::saveRoutes(const QList<QJsonObject> &routes, const QString &defaultRoute, const QString &done) {
    // Routes nobody edited go back as they came, so Hermes keeps their keys and anything Lookout doesn't show.
    QList<QJsonObject> wire;
    for (QJsonObject route : routes) {
        if (!route.contains("original_name") && routeIndex(route.value("name").toString().trimmed()) >= 0)
            route.insert("original_name", route.value("name"));
        wire << route;
    }
    put(QStringLiteral("/api/delegation/backends/model_map"), modelMap(wire, defaultRoute), tr("Couldn’t save the model routes"),
        [this, done](const QJsonObject &answer) {
            Routing fresh = read(QJsonObject{{ModelMap, answer.value(ModelMap)}});
            m_routing.routes = fresh.routes;
            m_routing.defaultRoute = fresh.defaultRoute;
            if (!done.isEmpty())
                emit notice(done);
        });
}

QVariantList DelegationPage::providerChoices() const {
    QVariantList out;
    for (const QVariant &value : m_catalog) {
        const QVariantMap row = value.toMap();
        out.append(QVariantMap{{"slug", row.value("slug")}, {"name", row.value("name")}});
    }
    return out;
}

QVariantList DelegationPage::modelChoices(const QString &provider) const {
    QVariantList out;
    for (const QVariant &value : m_catalog) {
        const QVariantMap row = value.toMap();
        if (row.value("slug").toString().compare(provider, Qt::CaseInsensitive) != 0)
            continue;
        for (const QVariant &m : row.value("models").toList())
            out.append(QVariantMap{{"id", m.toMap().value("id")}, {"name", m.toMap().value("name")}});
    }
    return out;
}

void DelegationPage::allowProfile(const QString &name, bool allowed) {
    QList<QJsonObject> next;
    bool had = false;
    for (const QJsonObject &row : m_routing.profileRoutes) {
        if (row.value("name").toString().trimmed() == name) {
            had = true;
            if (!allowed)
                continue;
        }
        next << row;
    }
    if (had == allowed)
        return;
    if (allowed)
        next << QJsonObject{{"name", name}};
    saveProfiles(next, !allowed && m_routing.defaultProfile == name ? QString() : m_routing.defaultProfile, QString());
}

void DelegationPage::describeProfile(const QString &name, const QString &description) {
    QList<QJsonObject> next = m_routing.profileRoutes;
    bool found = false;
    for (QJsonObject &row : next)
        if (row.value("name").toString().trimmed() == name) {
            found = true;
            if (description.trimmed().isEmpty())
                row.remove("description");
            else
                row.insert("description", description.trimmed());
        }
    if (!found) {
        QJsonObject row{{"name", name}};
        if (!description.trimmed().isEmpty())
            row.insert("description", description.trimmed());
        next << row;
    }
    saveProfiles(next, m_routing.defaultProfile, tr("Saved %1.").arg(name));
}

void DelegationPage::makeDefaultProfile(const QString &name) {
    if (name == m_routing.defaultProfile)
        return;
    QList<QJsonObject> next = m_routing.profileRoutes;
    if (!name.isEmpty() && std::none_of(next.begin(), next.end(), [&](const QJsonObject &row) { return row.value("name").toString().trimmed() == name; }))
        next << QJsonObject{{"name", name}};
    saveProfiles(next, name, QString());
}

void DelegationPage::saveProfiles(const QList<QJsonObject> &profiles, const QString &defaultProfile, const QString &done) {
    put(QStringLiteral("/api/delegation/backends/profile_routes"), profileMap(profiles, defaultProfile), tr("Couldn’t save the profile routes"),
        [this, done](const QJsonObject &answer) {
            Routing fresh = read(QJsonObject{{ProfileRoutes, answer.value(ProfileRoutes)}});
            m_routing.profileRoutes = fresh.profileRoutes;
            m_routing.defaultProfile = fresh.defaultProfile;
            if (!done.isEmpty())
                emit notice(done);
        });
}

void DelegationPage::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}
