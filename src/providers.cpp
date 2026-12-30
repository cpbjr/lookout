// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "providers.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>
#include <memory>

#include "gatewayclient.h"
#include "modelnames.h"

namespace Providers {

namespace {
QString text(const QJsonValue &value) {
    return value.toString().trimmed();
}

struct Group {
    const char *prefix;
    const char *name;
    int priority;
};
// HQ's PROVIDER_GROUPS: which provider a key is, by its prefix (the longest that fits).
const QList<Group> &groups() {
    static const QList<Group> list{{"NOUS_", "Nous Portal", 0},        {"FIREWORKS_", "Fireworks AI", 1},  {"OPENROUTER_", "OpenRouter", 1},
                                   {"ANTHROPIC_", "Anthropic", 2},     {"XAI_", "xAI", 3},                 {"GOOGLE_", "Gemini", 4},
                                   {"GEMINI_", "Gemini", 4},           {"SOLSTICE_", "Gemini", 4},         {"DEEPSEEK_", "DeepSeek", 5},
                                   {"DASHSCOPE_", "DashScope (Qwen)", 6}, {"HERMES_QWEN_", "DashScope (Qwen)", 6},
                                   {"GLM_", "GLM / Z.AI", 7},          {"ZAI_", "GLM / Z.AI", 7},          {"Z_AI_", "GLM / Z.AI", 7},
                                   {"KIMI_", "Kimi / Moonshot", 8},    {"KIMI_CN_", "Kimi (China)", 9},    {"MINIMAX_", "MiniMax", 10},
                                   {"MINIMAX_CN_", "MiniMax (China)", 11}, {"HF_", "Hugging Face", 12}, {"OPENCODE_ZEN_", "OpenCode Zen", 13},
                                   {"OPENCODE_GO_", "OpenCode Go", 14}, {"NVIDIA_", "NVIDIA NIM", 15},    {"OLLAMA_", "Ollama Cloud", 16},
                                   {"LM_", "LM Studio", 17},           {"STEPFUN_", "StepFun", 18},        {"OPENAI_", "OpenAI", 19}};
    return list;
}
const Group *groupOf(const QString &envKey) {
    const Group *best = nullptr;
    for (const Group &g : groups())
        if (envKey.startsWith(QLatin1String(g.prefix)) && (!best || qstrlen(g.prefix) > qstrlen(best->prefix)))
            best = &g;
    return best;
}
QString host(const QString &url) {
    const QUrl u(url);
    if (!u.isValid() || u.host().isEmpty())
        return url;
    return u.port() > 0 ? QStringLiteral("%1:%2").arg(u.host()).arg(u.port()) : u.host();
}
} // namespace

QList<Key> keys(const QJsonObject &env) {
    QList<Key> out;
    for (auto it = env.begin(); it != env.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Key k;
        k.key = it.key();
        k.description = text(o.value("description"));
        k.category = text(o.value("category"));
        k.isSet = o.value("is_set").toBool();
        k.redacted = text(o.value("redacted_value"));
        k.provider = text(o.value("provider"));
        k.providerLabel = text(o.value("provider_label"));
        k.primary = o.value("provider_primary").toBool();
        k.url = text(o.value("url"));
        out << k;
    }
    std::sort(out.begin(), out.end(), [](const Key &a, const Key &b) { return a.key < b.key; });
    return out;
}

QList<Account> accounts(const QJsonObject &answer) {
    QList<Account> out;
    for (const QJsonValue &value : answer.value("providers").toArray()) {
        const QJsonObject o = value.toObject();
        Account a;
        a.id = text(o.value("id")).isEmpty() ? text(o.value("provider")) : text(o.value("id"));
        if (a.id.isEmpty())
            continue;
        a.name = text(o.value("name")).isEmpty() ? (text(o.value("label")).isEmpty() ? a.id : text(o.value("label"))) : text(o.value("name"));
        const QJsonObject status = o.value("status").toObject();
        a.connected = o.contains("logged_in") ? o.value("logged_in").toBool()
                      : o.contains("connected") ? o.value("connected").toBool() : status.value("logged_in").toBool();
        a.detail = text(o.value("account"));
        if (a.detail.isEmpty())
            a.detail = text(status.value("account_tier"));
        a.canSignOut = a.connected && o.value("disconnectable").toBool();
        a.flow = text(o.value("flow")).toLower();
        if (a.flow.isEmpty())
            a.flow = QStringLiteral("external");
        a.cliCommand = text(o.value("cli_command"));
        out << a;
    }
    return out;
}

QString modeTitle(const QString &mode) {
    if (mode == u"chat_completions")
        return QObject::tr("Chat Completions");
    if (mode == u"codex_responses")
        return QObject::tr("Responses API");
    if (mode == u"anthropic_messages")
        return QObject::tr("Anthropic Messages");
    return QObject::tr("Automatic");
}

QHash<QString, QString> endpointProblems(const QVariantMap &draft) {
    QHash<QString, QString> out;
    if (draft.value("name").toString().trimmed().isEmpty())
        out.insert("name", QObject::tr("Give it a name."));
    const QString address = draft.value("baseUrl").toString().trimmed();
    const QUrl url(address, QUrl::StrictMode);
    if (address.isEmpty())
        out.insert("address", QObject::tr("Enter its address."));
    else if (!url.isValid() || (url.scheme().toLower() != u"http" && url.scheme().toLower() != u"https") || url.host().isEmpty())
        out.insert("address", QObject::tr("Enter the whole address, starting with http:// or https://."));
    if (draft.value("model").toString().trimmed().isEmpty())
        out.insert("model", QObject::tr("Choose or type its default model. Test Connection can find them."));
    const QString context = draft.value("context").toString().trimmed();
    bool number = false;
    const int tokens = context.toInt(&number);
    if (!context.isEmpty() && (!number || tokens <= 0))
        out.insert("context", QObject::tr("Enter a whole number of tokens, like 128000."));
    return out;
}

QJsonObject endpointBody(const QVariantMap &draft, bool hadContext) {
    QString address = draft.value("baseUrl").toString().trimmed();
    while (address.endsWith(QLatin1Char('/')))
        address.chop(1);
    QJsonObject body{{"name", draft.value("name").toString().trimmed()}, {"base_url", address},
                     {"model", draft.value("model").toString().trimmed()}, {"api_mode", draft.value("mode").toString()},
                     {"discover_models", true}, {"make_default", false}};
    const QString id = draft.value("id").toString();
    if (!id.isEmpty())
        body.insert("id", id);
    const QString key = draft.value("key").toString().trimmed();
    if (!key.isEmpty())
        body.insert("api_key", key);
    else if (draft.value("removeKey").toBool())
        body.insert("api_key", QString());
    bool number = false;
    const int tokens = draft.value("context").toString().trimmed().toInt(&number);
    if (number && tokens > 0)
        body.insert("context_length", tokens);
    else if (hadContext && draft.value("context").toString().trimmed().isEmpty())
        body.insert("context_length", QJsonValue::Null);
    return body;
}

QString safeLink(const QString &raw) {
    const QString trimmed = raw.trimmed();
    for (const QChar c : trimmed)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f)
            return {};
    const QUrl url(trimmed, QUrl::StrictMode);
    if (!url.isValid() || url.scheme().toLower() != u"https" || url.host().isEmpty() || !url.userInfo().isEmpty())
        return {};
    return url.toString();
}

QList<Endpoint> endpoints(const QJsonObject &answer) {
    QList<Endpoint> out;
    for (const QJsonValue &value : answer.value("endpoints").toArray()) {
        const QJsonObject o = value.toObject();
        Endpoint e;
        e.id = text(o.value("id"));
        e.baseUrl = text(o.value("base_url"));
        if (e.id.isEmpty() || e.baseUrl.isEmpty())
            continue;
        e.name = text(o.value("name")).isEmpty() ? e.id : text(o.value("name"));
        const QString model = text(o.value("model"));
        for (const QJsonValue &m : o.value("models").toArray())
            if (!text(m).isEmpty() && !e.models.contains(text(m)))
                e.models << text(m);
        if (!model.isEmpty() && !e.models.contains(model))
            e.models.prepend(model);
        e.isCurrent = o.value("is_current").toBool();
        e.source = o.value("source").toString(QStringLiteral("providers"));
        e.model = model;
        e.mode = text(o.value("api_mode"));
        e.contextLength = qMax(0, o.value("context_length").toInt());
        e.hasKey = o.value("has_api_key").toBool();
        out << e;
    }
    return out;
}

QList<CatalogRow> catalog(const QJsonObject &answer) {
    QList<CatalogRow> out;
    for (const QJsonValue &value : answer.value("providers").toArray()) {
        const QJsonObject o = value.toObject();
        CatalogRow row;
        row.slug = text(o.value("slug"));
        if (row.slug.isEmpty())
            continue;
        row.name = text(o.value("name")).isEmpty() ? row.slug : text(o.value("name"));
        for (const QJsonValue &m : o.value("models").toArray())
            if (!text(m).isEmpty())
                row.models << text(m);
        row.authenticated = o.value("authenticated").toBool(true);
        out << row;
    }
    return out;
}

QString key(const QString &slug) {
    return slug.trimmed().toLower();
}

QString groupName(const QString &envKey) {
    const Group *g = groupOf(envKey);
    return g ? QString::fromUtf8(g->name) : QStringLiteral("Other");
}

bool Provider::hasKey() const {
    return std::any_of(keys.begin(), keys.end(), [](const Key &k) { return k.isSet; });
}

QString Provider::sourceLine() const {
    if (hasEndpoint)
        return QObject::tr("Your own · %1").arg(host(endpoint.baseUrl));
    if (hasAccount && account.connected) {
        const QString who = account.detail.isEmpty() ? QString() : QStringLiteral(" · ") + account.detail;
        return (hasKey() ? QObject::tr("Signed in and key saved") : QObject::tr("Signed in")) + who;
    }
    return listedOnly() ? QObject::tr("Set up in Hermes") : QObject::tr("Built into Hermes · Key saved");
}

QString Provider::removal(QString *why) const {
    if (hasEndpoint) {
        if (endpoint.source == u"direct-config") {
            if (why)
                *why = QObject::tr("This is the default model’s own address, not a saved provider. Change the default model to remove it.");
            return {};
        }
        return QStringLiteral("endpoint");
    }
    if (listedOnly()) {
        if (why)
            *why = QObject::tr("Hermes sets this one up itself, from a plug-in or a sign-in on your gateway, so there is no key here to remove. Turn it off to keep it out of your model menus.");
        return {};
    }
    const bool set = hasKey();
    const bool signOut = hasAccount && account.canSignOut;
    if (set && signOut)
        return QStringLiteral("keysAndSignOut");
    if (set)
        return QStringLiteral("keys");
    if (signOut)
        return QStringLiteral("signOut");
    if (why)
        *why = QObject::tr("This sign-in belongs to another app on your gateway. Sign out of it there.");
    return {};
}

QList<Provider> merge(const QList<Endpoint> &custom, const QList<Key> &envKeys, const QList<Account> &accountList,
                      const QList<CatalogRow> &catalogRows, const QHash<QString, QString> &names) {
    QList<Provider> rows;
    QHash<QString, int> index;
    const auto add = [&](const Provider &row) {
        if (index.contains(row.id)) {
            Provider &kept = rows[index.value(row.id)];
            if (kept.keys.isEmpty())
                kept.keys = row.keys;
            if (!kept.hasAccount && row.hasAccount) {
                kept.hasAccount = true;
                kept.account = row.account;
            }
            if (!kept.hasEndpoint && row.hasEndpoint) {
                kept.hasEndpoint = true;
                kept.endpoint = row.endpoint;
                kept.originalName = row.originalName;
            }
            kept.listed = kept.listed || row.listed;
            return;
        }
        index.insert(row.id, int(rows.size()));
        rows << row;
    };
    QSet<QString> slugs;
    for (const CatalogRow &row : catalogRows)
        slugs.insert(key(row.slug));
    for (const Endpoint &e : custom) {
        // Hermes names one "custom:<id>", or on some versions the bare id.
        const QString prefixed = QStringLiteral("custom:") + key(e.id);
        Provider p;
        p.id = !slugs.contains(prefixed) && slugs.contains(key(e.id)) ? key(e.id) : prefixed;
        p.originalName = e.name;
        p.hasEndpoint = true;
        p.endpoint = e;
        add(p);
    }
    // Built-in providers' keys, by provider; only those with one saved.
    QMap<QString, QList<Key>> byGroup;
    for (const Key &k : envKeys)
        if (k.category == u"provider")
            byGroup[groupName(k.key)] << k;
    for (auto it = byGroup.cbegin(); it != byGroup.cend(); ++it) {
        if (!std::any_of(it->begin(), it->end(), [](const Key &k) { return k.isSet; }))
            continue;
        Provider p;
        QString own;
        for (const Key &k : *it)
            if (!k.provider.isEmpty()) {
                own = k.provider;
                break;
            }
        if (own.isEmpty()) {
            const QString first = it->first().key;
            const Group *g = groupOf(first);
            own = g ? QString::fromLatin1(g->prefix).chopped(1) : first.section(u'_', 0, 0);
            own = own.toLower().replace(u'_', u'-');
        }
        p.id = key(own);
        p.originalName = it.key();
        p.keys = *it;
        add(p);
    }
    for (const Account &a : accountList) {
        if (!a.connected)
            continue;
        Provider p;
        QString id = key(a.id);
        if (!slugs.contains(id))
            for (const CatalogRow &row : catalogRows)
                if (row.name.compare(a.name, Qt::CaseInsensitive) == 0)
                    id = key(row.slug);
        p.id = id;
        p.originalName = a.name;
        p.hasAccount = true;
        p.account = a;
        add(p);
    }
    // Whatever else the model menus list: a row of its own, so it can be turned off.
    for (const CatalogRow &row : catalogRows) {
        if (!row.authenticated || row.models.isEmpty())
            continue;
        Provider p;
        p.id = key(row.slug);
        p.originalName = ModelNames::plainProviderName(row.name);
        p.listed = true;
        add(p);
    }
    const auto shown = [&](const Provider &p) { return names.value(p.id).isEmpty() || p.hasEndpoint ? p.originalName : names.value(p.id); };
    std::sort(rows.begin(), rows.end(), [&](const Provider &a, const Provider &b) {
        const int order = shown(a).compare(shown(b), Qt::CaseInsensitive);
        return order == 0 ? a.id < b.id : order < 0;
    });
    return rows;
}

QStringList models(const Provider &provider, const QList<CatalogRow> &catalogRows) {
    QStringList out;
    for (const CatalogRow &row : catalogRows)
        if (key(row.slug) == provider.id)
            out = row.models;
    if (provider.hasEndpoint)
        for (const QString &m : provider.endpoint.models)
            if (!out.contains(m))
                out << m;
    return out;
}

QString count(int models) {
    return models == 0 ? QObject::tr("No models") : QObject::tr("%n models", nullptr, models);
}

QString removeMessage(const Provider &provider, const QString &shown) {
    const QString kind = provider.removal();
    QString what;
    if (kind == u"endpoint")
        what = QObject::tr("%1 is deleted from your gateway.").arg(shown);
    else if (kind == u"keys")
        what = QObject::tr("%1’s key is removed from your gateway.").arg(shown);
    else if (kind == u"signOut")
        what = QObject::tr("Hermes signs out of %1.").arg(shown);
    else if (kind == u"keysAndSignOut")
        what = QObject::tr("%1’s key is removed from your gateway and Hermes signs out of it.").arg(shown);
    else
        return {};
    return what + QLatin1Char(' ') + QObject::tr("Bots that use it stop working until you add it again.");
}

} // namespace Providers

using namespace Providers;

void ProvidersPage::setSaved(const QJsonObject &byGateway) {
    m_saved = byGateway;
    const QString scope = m_scope;
    m_scope.clear();
    setScope(scope);
}

void ProvidersPage::setScope(const QString &gateway) {
    if (gateway == m_scope && !m_scope.isEmpty())
        return;
    m_scope = gateway;
    m_off.clear();
    m_names.clear();
    m_syncOther = {};
    const QJsonObject mine = m_saved.value(gateway).toObject();
    for (const QJsonValue &id : mine.value("off").toArray())
        if (!id.toString().isEmpty())
            m_off.insert(key(id.toString()));
    const QJsonObject names = mine.value("names").toObject();
    for (auto it = names.begin(); it != names.end(); ++it)
        if (!it.value().toString().trimmed().isEmpty())
            m_names.insert(key(it.key()), it.value().toString().trimmed());
    emit changed();
}

void ProvidersPage::storeScope() {
    if (m_scope.isEmpty())
        return;
    QJsonObject mine;
    QStringList off(m_off.cbegin(), m_off.cend());
    off.sort();
    if (!off.isEmpty())
        mine.insert("off", QJsonArray::fromStringList(off));
    QJsonObject names;
    for (auto it = m_names.cbegin(); it != m_names.cend(); ++it)
        names.insert(it.key(), it.value());
    if (!names.isEmpty())
        mine.insert("names", names);
    if (mine.isEmpty())
        m_saved.remove(m_scope);
    else
        m_saved.insert(m_scope, mine);
    emit settingsChanged();
}

const Provider *ProvidersPage::find(const QString &id) const {
    for (const Provider &p : m_rows)
        if (p.id == id)
            return &p;
    return nullptr;
}

QString ProvidersPage::shown(const Provider &p) const {
    return p.hasEndpoint || m_names.value(p.id).isEmpty() ? p.originalName : m_names.value(p.id);
}

QVariantList ProvidersPage::rows() const {
    QVariantList out;
    for (const Provider &p : m_rows) {
        const bool off = m_off.contains(p.id);
        const int n = int(Providers::models(p, m_catalog).size());
        QString source = p.sourceLine();
        if (p.hasEndpoint && p.endpoint.isCurrent)
            source += QStringLiteral(" · ") + tr("Default");
        const Health *health = healthOf(p);
        const bool stale = health && health->status == u"stale";
        QString warn;
        if (stale)
            warn = (health->reason.isEmpty() ? tr("Hermes’ sign-in to %1 has expired.").arg(shown(p))
                                             : tr("Hermes’ sign-in to %1 has expired: %2").arg(shown(p), health->reason))
                   + QLatin1Char(' ') + (health->cli.isEmpty() ? tr("Sign in again on your gateway.") : tr("To sign in again, run this on your gateway:"));
        out.append(QVariantMap{{"id", p.id}, {"name", shown(p)}, {"count", off ? tr("Off") : count(n)}, {"source", source},
                               {"off", off}, {"none", !off && n == 0 && !stale}, {"removable", !p.removal().isEmpty()}, {"own", p.hasEndpoint},
                               {"isDefault", p.hasEndpoint && p.endpoint.isCurrent}, {"endpointId", p.hasEndpoint ? p.endpoint.id : QString()},
                               {"warn", warn}, {"cli", stale ? health->cli : QString()}});
    }
    return out;
}

QString ProvidersPage::onOff() const {
    int off = 0;
    for (const Provider &p : m_rows)
        off += m_off.contains(p.id) ? 1 : 0;
    return off == 0 ? QString() : tr("%1 on · %2 off").arg(m_rows.size() - off).arg(off);
}

QVariantList ProvidersPage::addable() const {
    // One row per built-in provider with no key saved yet, by its main key.
    QMap<QString, QList<Key>> byGroup;
    for (const Key &k : m_keys)
        if (k.category == u"provider")
            byGroup[groupName(k.key)] << k;
    QVariantList out;
    for (auto it = byGroup.cbegin(); it != byGroup.cend(); ++it) {
        if (std::any_of(it->begin(), it->end(), [](const Key &k) { return k.isSet; }))
            continue;
        const Key *primary = &it->first();
        for (const Key &k : *it)
            if (k.primary) {
                primary = &k;
                break;
            }
        const QString name = it.key() == u"Other" && !primary->providerLabel.isEmpty() ? primary->providerLabel : it.key();
        out.append(QVariantMap{{"name", name}, {"key", primary->key}, {"url", primary->url}, {"description", primary->description}});
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString().compare(b.toMap().value("name").toString(), Qt::CaseInsensitive) < 0;
    });
    return out;
}

const ProvidersPage::Health *ProvidersPage::healthOf(const Provider &provider) const {
    auto it = m_health.constFind(provider.id);
    if (it == m_health.cend() && provider.hasAccount)
        it = m_health.constFind(key(provider.account.id));
    return it == m_health.cend() ? nullptr : &it.value();
}

void ProvidersPage::readHealth(const QJsonObject &row) {
    const QString provider = key(row.value("provider").toString());
    if (provider.isEmpty())
        return;
    const QString status = row.value("status").toString();
    if (status == u"absent") {
        m_health.remove(provider);
        return;
    }
    m_health.insert(provider, Health{status, row.value("cli_command").toString().trimmed(), row.value("reason").toString().trimmed()});
}

void ProvidersPage::load() {
    if (!m_client)
        return;
    const int generation = ++m_generation;
    m_pending = 5;
    const auto done = [this, generation] {
        if (generation != m_generation || --m_pending > 0)
            return;
        m_rows = merge(m_endpoints, m_keys, m_accounts, m_catalog, m_names);
        m_loaded = true;
        emit changed();
    };
    const auto failed = [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
        m_error = status == 0 ? tr("Your gateway didn’t answer.") : !detail.isEmpty() ? detail : tr("Your gateway answered %1.").arg(status);
    };
    m_error.clear();
    m_client->get(QStringLiteral("/api/env"), {}, [this, done, failed](int status, const QByteArray &body) {
        if (status == 200)
            m_keys = keys(QJsonDocument::fromJson(body).object());
        else
            failed(status, body);
        done();
    });
    // A Hermes without sign-ins or your own endpoints has none: nothing to show for them.
    m_client->get(QStringLiteral("/api/providers/oauth"), {}, [this, done](int status, const QByteArray &body) {
        m_accounts = status == 200 ? accounts(QJsonDocument::fromJson(body).object()) : QList<Account>();
        done();
    });
    m_client->get(QStringLiteral("/api/providers/custom-endpoints"), {}, [this, done](int status, const QByteArray &body) {
        m_endpoints = status == 200 ? endpoints(QJsonDocument::fromJson(body).object()) : QList<Endpoint>();
        done();
    });
    // Which sign-ins have gone stale (Hermes 1.1); an older Hermes doesn't say.
    m_client->call(QStringLiteral("provider.auth.status"), {}, [this, done](const QJsonValue &result, const QJsonObject &error) {
        m_health.clear();
        if (error.isEmpty())
            for (const QJsonValue &row : result.toObject().value("providers").toArray())
                readHealth(row.toObject());
        done();
    });
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("explicit_only"), QStringLiteral("1"));
    m_client->get(QStringLiteral("/api/model/options"), query, [this, done](int status, const QByteArray &body) {
        m_catalog = status == 200 ? catalog(QJsonDocument::fromJson(body).object()) : QList<CatalogRow>();
        done();
    });
}

void ProvidersPage::setOn(const QString &id, bool on) {
    const QString k = key(id);
    if (k.isEmpty() || m_off.contains(k) == !on)
        return;
    if (on)
        m_off.remove(k);
    else
        m_off.insert(k);
    storeScope();
    emit changed();
    emit catalogChanged();
}

void ProvidersPage::rename(const QString &id, const QString &name) {
    const Provider *p = find(key(id));
    if (!p || p->hasEndpoint)
        return;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed == p->originalName)
        m_names.remove(p->id);
    else
        m_names.insert(p->id, trimmed);
    storeScope();
    m_rows = merge(m_endpoints, m_keys, m_accounts, m_catalog, m_names);
    emit changed();
    emit catalogChanged();
}

QString ProvidersPage::removeMessage(const QString &id) const {
    const Provider *p = find(key(id));
    return p ? Providers::removeMessage(*p, shown(*p)) : QString();
}

void ProvidersPage::remove(const QString &id) {
    const Provider *found = find(key(id));
    if (!m_client || !found || m_busy || found->removal().isEmpty())
        return;
    const Provider p = *found;
    const QString name = shown(p);
    const QString kind = p.removal();
    // The steps, one after another: its keys, its sign-in, or the endpoint.
    auto steps = std::make_shared<QList<std::function<void(std::function<void(bool, QString)>)>>>();
    if (kind == u"keys" || kind == u"keysAndSignOut")
        for (const Key &k : p.keys)
            if (k.isSet)
                steps->append([this, k](std::function<void(bool, QString)> next) {
                    m_client->send("DELETE", QStringLiteral("/api/env"), {}, QJsonObject{{"key", k.key}}, [next](int status, const QByteArray &body) {
                        next(status == 200 && QJsonDocument::fromJson(body).object().value("ok") != QJsonValue(false),
                             QJsonDocument::fromJson(body).object().value("detail").toString());
                    });
                });
    if (kind == u"signOut" || kind == u"keysAndSignOut")
        steps->append([this, p](std::function<void(bool, QString)> next) {
            m_client->send("DELETE", QStringLiteral("/api/providers/oauth/") + QString::fromLatin1(QUrl::toPercentEncoding(p.account.id)), {}, {},
                           [next](int status, const QByteArray &body) {
                next(status == 200 && QJsonDocument::fromJson(body).object().value("ok") != QJsonValue(false),
                     QJsonDocument::fromJson(body).object().value("detail").toString());
            });
        });
    if (kind == u"endpoint")
        steps->append([this, p](std::function<void(bool, QString)> next) {
            m_client->send("DELETE", QStringLiteral("/api/providers/custom-endpoints/") + QString::fromLatin1(QUrl::toPercentEncoding(p.endpoint.id)),
                           {}, {}, [next](int status, const QByteArray &body) {
                next(status == 200 && QJsonDocument::fromJson(body).object().value("ok") != QJsonValue(false),
                     QJsonDocument::fromJson(body).object().value("detail").toString());
            });
        });
    m_busy = true;
    emit changed();
    auto run = std::make_shared<std::function<void(int)>>();
    *run = [this, steps, run, name](int at) {
        if (at >= steps->size()) {
            m_busy = false;
            emit notice(tr("Removed %1").arg(name));
            emit catalogChanged();
            load();
            return;
        }
        steps->at(at)([this, run, at, name](bool ok, const QString &reason) {
            if (!ok) {
                m_busy = false;
                emit failed(tr("Couldn’t Remove %1").arg(name), reason.isEmpty() ? tr("Your gateway refused it.") : reason);
                load();
                return;
            }
            (*run)(at + 1);
        });
    };
    (*run)(0);
}

void ProvidersPage::addKey(const QString &envKey, const QString &value) {
    const QString trimmed = value.trimmed();
    if (!m_client || m_busy || trimmed.isEmpty())
        return;
    QString name = groupName(envKey);
    for (const Key &k : m_keys)
        if (k.key == envKey && name == u"Other" && !k.providerLabel.isEmpty())
            name = k.providerLabel;
    m_busy = true;
    emit changed();
    m_client->send("PUT", QStringLiteral("/api/env"), {}, QJsonObject{{"key", envKey}, {"value", trimmed}, {"provider_setup", true}},
                   [this, name](int status, const QByteArray &body) {
        m_busy = false;
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        if (status != 200 || json.value("ok") == QJsonValue(false)) {
            emit changed();
            emit failed(tr("Couldn’t Add %1").arg(name), json.value("detail").toString(status == 0 ? tr("Your gateway didn’t answer.") : tr("Your gateway refused it.")));
            return;
        }
        emit added(name);
        emit notice(tr("Added %1").arg(name));
        emit catalogChanged();
        load();
    });
}

void ProvidersPage::recheck(const QString &id) {
    const Provider *p = find(key(id));
    if (!m_client || !p || !m_rechecking.isEmpty())
        return;
    const QString provider = p->hasAccount ? p->account.id : p->id;
    const QString name = shown(*p);
    m_rechecking = p->id;
    emit changed();
    m_client->call(QStringLiteral("provider.auth.refresh"), QJsonObject{{"provider", provider}},
                   [this, name](const QJsonValue &result, const QJsonObject &error) {
        m_rechecking.clear();
        if (!error.isEmpty()) {
            emit changed();
            emit failed(tr("Couldn’t Check %1").arg(name), error.value("message").toString());
            return;
        }
        const QJsonObject health = result.toObject().value("health").toObject();
        readHealth(health);
        emit changed();
        if (health.value("status").toString() == u"healthy") {
            emit notice(tr("%1 is signed in again").arg(name));
            emit catalogChanged();
        }
    });
}

void ProvidersPage::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

ProvidersPage::ProvidersPage(QObject *parent) : QObject(parent) {
    m_signInPoll.setInterval(2000);
    connect(&m_signInPoll, &QTimer::timeout, this, &ProvidersPage::pollSignIn);
}

QVariantList ProvidersPage::signIns() const {
    QVariantList out;
    for (const Account &a : m_accounts)
        if (!a.connected)
            out.append(QVariantMap{{"id", a.id}, {"name", a.name}, {"flow", a.flow}, {"cli", a.cliCommand}});
    std::sort(out.begin(), out.end(), [](const QVariant &x, const QVariant &y) {
        return x.toMap().value("name").toString().compare(y.toMap().value("name").toString(), Qt::CaseInsensitive) < 0;
    });
    return out;
}

namespace {
QString encoded(const QString &segment) {
    return QString::fromLatin1(QUrl::toPercentEncoding(segment));
}
QString reasonOf(const QJsonObject &answer, const QString &fallback) {
    for (const char *key : {"message", "detail", "error"})
        if (!answer.value(QLatin1String(key)).toString().trimmed().isEmpty())
            return answer.value(QLatin1String(key)).toString().trimmed();
    return fallback;
}
} // namespace

void ProvidersPage::startSignIn(const QString &id) {
    if (!m_client)
        return;
    const auto found = std::find_if(m_accounts.cbegin(), m_accounts.cend(), [&](const Account &a) { return a.id == id; });
    if (found == m_accounts.cend() || found->connected || (found->flow != u"pkce" && found->flow != u"device_code"))
        return;
    if (!m_signIn.session.isEmpty())
        cancelSignIn();
    const int generation = ++m_signInGeneration;
    m_signIn = {found->id, found->name, {}, QStringLiteral("starting"), found->flow, {}, {}, {}};
    emit signInChanged();
    m_client->post(QStringLiteral("/api/providers/oauth/") + encoded(id) + QStringLiteral("/start"), {}, {},
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_signInGeneration)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        const QString session = answer.value("session_id").toString().trimmed();
        QString raw = answer.value("auth_url").toString();
        if (raw.trimmed().isEmpty())
            raw = answer.value("verification_uri_complete").toString();
        if (raw.trimmed().isEmpty())
            raw = answer.value("verification_uri").toString();
        const QString link = safeLink(raw);
        if (status != 200 || session.isEmpty() || (!raw.trimmed().isEmpty() && link.isEmpty())) {
            m_signIn.phase = QStringLiteral("failed");
            m_signIn.error = status == 200 ? tr("Hermes sent a sign-in page Lookout won’t open.")
                                           : reasonOf(answer, status == 0 ? tr("Your gateway didn’t answer.") : tr("Your gateway answered %1.").arg(status));
            emit signInChanged();
            return;
        }
        m_signIn.session = session;
        m_signIn.flow = answer.value("flow").toString(m_signIn.flow).toLower();
        m_signIn.link = link;
        m_signIn.userCode = answer.value("user_code").toString().trimmed();
        m_signIn.phase = QStringLiteral("waiting");
        emit signInChanged();
        m_signInPoll.start();
    });
}

void ProvidersPage::pollSignIn() {
    if (!m_client || m_signIn.session.isEmpty() || m_signIn.phase != u"waiting") {
        m_signInPoll.stop();
        return;
    }
    const int generation = m_signInGeneration;
    m_client->get(QStringLiteral("/api/providers/oauth/") + encoded(m_signIn.provider) + QStringLiteral("/poll/") + encoded(m_signIn.session), {},
                  [this, generation](int status, const QByteArray &body) {
        if (generation != m_signInGeneration || m_signIn.phase != u"waiting")
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        const QString state = answer.value("status").toString().trimmed().toLower();
        if (state == u"approved" || state == u"ok" || (state.isEmpty() && answer.value("ok").toBool())) {
            signInDone();
            return;
        }
        if (status == 0 || state == u"pending")
            return; // still waiting, or a dropped answer: the next check asks again
        m_signInPoll.stop();
        m_signIn.phase = QStringLiteral("failed");
        m_signIn.error = reasonOf(answer, tr("The sign-in didn’t go through."));
        emit signInChanged();
    });
}

void ProvidersPage::submitSignInCode(const QString &code) {
    const QString trimmed = code.trimmed();
    if (!m_client || trimmed.isEmpty() || m_signIn.session.isEmpty() || m_signIn.phase == u"submitting")
        return;
    const int generation = m_signInGeneration;
    m_signIn.phase = QStringLiteral("submitting");
    m_signIn.error.clear();
    emit signInChanged();
    m_client->post(QStringLiteral("/api/providers/oauth/") + encoded(m_signIn.provider) + QStringLiteral("/submit"), {},
                   QJsonObject{{"session_id", m_signIn.session}, {"code", trimmed}}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_signInGeneration)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        const QString state = answer.value("status").toString().trimmed().toLower();
        if (status == 200 && (state == u"approved" || state == u"ok" || (state.isEmpty() && answer.value("ok").toBool()))) {
            signInDone();
            return;
        }
        // A code that wasn't taken leaves the sign-in waiting, so another can be pasted.
        m_signIn.phase = state == u"expired" || status == 404 ? QStringLiteral("failed") : QStringLiteral("waiting");
        m_signIn.error = reasonOf(answer, tr("That code wasn’t accepted."));
        emit signInChanged();
    });
}

void ProvidersPage::signInDone() {
    m_signInPoll.stop();
    const QString name = m_signIn.name;
    ++m_signInGeneration;
    m_signIn = {};
    emit signInChanged();
    emit notice(tr("Signed in to %1").arg(name));
    emit signedIn(name);
    emit catalogChanged();
    load();
}

void ProvidersPage::cancelSignIn() {
    m_signInPoll.stop();
    ++m_signInGeneration;
    const bool open = !m_signIn.session.isEmpty() && m_signIn.phase != u"failed";
    const QString session = m_signIn.session;
    m_signIn = {};
    emit signInChanged();
    if (open && m_client)
        m_client->send("DELETE", QStringLiteral("/api/providers/oauth/sessions/") + encoded(session), {}, {}, [](int, const QByteArray &) {});
}

QVariantList ProvidersPage::modeChoices() const {
    QVariantList out;
    for (const char *mode : {"", "chat_completions", "codex_responses", "anthropic_messages"})
        out.append(QVariantMap{{"value", QString::fromLatin1(mode)}, {"label", modeTitle(QString::fromLatin1(mode))}});
    return out;
}

QVariantMap ProvidersPage::endpointDraft(const QString &id) const {
    for (const Endpoint &e : m_endpoints)
        if (e.id == id || QStringLiteral("custom:") + e.id == id)
            return {{"id", e.id}, {"name", e.name}, {"baseUrl", e.baseUrl}, {"model", e.model.isEmpty() && !e.models.isEmpty() ? e.models.first() : e.model},
                    {"models", e.models}, {"mode", e.mode}, {"context", e.contextLength > 0 ? QString::number(e.contextLength) : QString()},
                    {"hasKey", e.hasKey}, {"isCurrent", e.isCurrent}, {"hadContext", e.contextLength > 0}};
    return {{"id", QString()}, {"name", QString()}, {"baseUrl", QString()}, {"model", QString()}, {"models", QStringList()}, {"mode", QString()},
            {"context", QString()}, {"hasKey", false}, {"isCurrent", false}, {"hadContext", false}};
}

QVariantMap ProvidersPage::checkEndpoint(const QVariantMap &draft) const {
    QVariantMap out;
    const QHash<QString, QString> found = endpointProblems(draft);
    for (auto it = found.cbegin(); it != found.cend(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

void ProvidersPage::clearEndpointForm() {
    ++m_endpointGeneration;
    m_testing = false;
    m_savingEndpoint = false;
    m_tested.clear();
    m_endpointError.clear();
    emit endpointChanged();
}

void ProvidersPage::testEndpoint(const QVariantMap &draft) {
    if (!m_client || m_testing || endpointProblems(draft).contains("address"))
        return;
    const int generation = ++m_endpointGeneration;
    m_testing = true;
    m_tested.clear();
    emit endpointChanged();
    m_client->post(QStringLiteral("/api/providers/custom-endpoints/validate"), {}, endpointBody(draft, false),
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_endpointGeneration)
            return;
        m_testing = false;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        QStringList models;
        for (const QJsonValue &m : answer.value("models").toArray())
            if (!m.toString().trimmed().isEmpty() && !models.contains(m.toString().trimmed()))
                models << m.toString().trimmed();
        const bool ok = status == 200 && answer.value("ok").toBool();
        QString message = answer.value("message").toString().trimmed();
        if (message.isEmpty())
            message = ok ? tr("Connected.") : status == 0 ? tr("Your gateway didn’t answer.") : answer.value("detail").toString(tr("Nothing answered at that address."));
        m_tested = {{"ok", ok}, {"message", message}, {"models", models},
                    {"address", answer.value("resolved_base_url").toString().trimmed()}, {"mode", answer.value("transport_checked").toString()}};
        emit endpointChanged();
    });
}

bool ProvidersPage::saveEndpoint(const QVariantMap &draft) {
    if (!m_client || m_savingEndpoint || !endpointProblems(draft).isEmpty())
        return false;
    bool hadContext = false;
    for (const Endpoint &e : m_endpoints)
        if (e.id == draft.value("id").toString())
            hadContext = e.contextLength > 0;
    const int generation = ++m_endpointGeneration;
    m_savingEndpoint = true;
    m_endpointError.clear();
    emit endpointChanged();
    const QString name = draft.value("name").toString().trimmed();
    const bool fresh = draft.value("id").toString().isEmpty();
    m_client->post(QStringLiteral("/api/providers/custom-endpoints"), {}, endpointBody(draft, hadContext),
                   [this, generation, name, fresh](int status, const QByteArray &body) {
        if (generation != m_endpointGeneration)
            return;
        m_savingEndpoint = false;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            m_endpointError = reasonOf(answer, status == 0 ? tr("Your gateway didn’t answer.") : tr("Your gateway didn’t accept the change."));
            emit endpointChanged();
            return;
        }
        m_tested.clear();
        emit endpointChanged();
        emit notice(fresh ? tr("Added %1").arg(name) : tr("Saved %1").arg(name));
        emit endpointSaved(name);
        emit catalogChanged();
        load();
    });
    return true;
}

void ProvidersPage::makeDefault(const QString &id) {
    QString ident = id;
    if (ident.startsWith(QLatin1String("custom:")))
        ident = ident.mid(7);
    const auto found = std::find_if(m_endpoints.cbegin(), m_endpoints.cend(), [&](const Endpoint &e) { return e.id == ident; });
    if (!m_client || found == m_endpoints.cend() || found->isCurrent || m_busy)
        return;
    const QString name = found->name;
    m_busy = true;
    emit changed();
    m_client->post(QStringLiteral("/api/providers/custom-endpoints/") + encoded(ident) + QStringLiteral("/activate"), {}, {},
                   [this, name](int status, const QByteArray &body) {
        m_busy = false;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            emit failed(tr("Couldn’t make %1 the default").arg(name), reasonOf(answer, QString()));
            emit changed();
            return;
        }
        emit notice(tr("%1 is the gateway’s default model now").arg(name));
        emit catalogChanged();
        load();
    });
}

namespace {
// One flat entry per choice, so two devices' changes merge choice by choice (HQ's ProviderPrefs.flat).
QHash<QString, QString> flatPrefs(const QJsonObject &doc) {
    QHash<QString, QString> out;
    const QChar z(0);
    const QJsonObject names = doc.value("providers").toObject();
    for (auto it = names.begin(); it != names.end(); ++it)
        if (!it.value().toString().isEmpty())
            out.insert(QStringLiteral("p") + z + it.key(), it.value().toString());
    const QJsonObject models = doc.value("models").toObject();
    for (auto it = models.begin(); it != models.end(); ++it)
        if (!it.value().toString().isEmpty())
            out.insert(QStringLiteral("m") + z + it.key(), it.value().toString());
    for (const QJsonValue &h : doc.value("hidden").toArray())
        if (!h.toString().isEmpty())
            out.insert(QStringLiteral("h") + z + h.toString(), QStringLiteral("1"));
    const QJsonObject extra = doc.value("extra").toObject();
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        const QJsonArray list = it.value().toArray();
        for (int i = 0; i < list.size(); ++i)
            out.insert(QStringLiteral("x") + z + it.key() + z + list.at(i).toString(), QString::number(i));
    }
    return out;
}

QJsonObject unflatPrefs(const QHash<QString, QString> &flat) {
    QJsonObject names, models;
    QStringList hidden;
    QHash<QString, QList<QPair<int, QString>>> extra;
    for (auto it = flat.cbegin(); it != flat.cend(); ++it) {
        const QStringList parts = it.key().split(QChar(0));
        if (parts.size() < 2)
            continue;
        if (parts.at(0) == u"p")
            names.insert(parts.at(1), it.value());
        else if (parts.at(0) == u"m")
            models.insert(parts.at(1), it.value());
        else if (parts.at(0) == u"h")
            hidden << parts.at(1);
        else if (parts.at(0) == u"x" && parts.size() >= 3)
            extra[parts.at(1)] << QPair<int, QString>{it.value().toInt(), parts.at(2)};
    }
    hidden.sort();
    QJsonObject extras;
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        std::sort(it.value().begin(), it.value().end());
        QJsonArray list;
        for (const auto &e : it.value())
            list << e.second;
        extras.insert(it.key(), list);
    }
    return {{"providers", names}, {"models", models}, {"hidden", QJsonArray::fromStringList(hidden)}, {"extra", extras}};
}
} // namespace

QJsonObject ProvidersPage::syncDocument() const {
    QJsonObject names;
    for (auto it = m_names.cbegin(); it != m_names.cend(); ++it)
        names.insert(it.key(), it.value());
    QStringList hidden;
    for (const QString &id : m_off)
        hidden << id + QStringLiteral("::*");
    for (const QJsonValue &h : m_syncOther.value("hidden").toArray())
        if (!h.toString().endsWith(QLatin1String("::*")))
            hidden << h.toString();
    hidden.sort();
    return {{"providers", names}, {"models", m_syncOther.value("models").toObject()},
            {"hidden", QJsonArray::fromStringList(hidden)}, {"extra", m_syncOther.value("extra").toObject()}};
}

void ProvidersPage::adoptSynced(const QJsonObject &document, int merge, const QJsonObject &base) {
    const QHash<QString, QString> theirs = flatPrefs(document), mine = flatPrefs(syncDocument());
    QHash<QString, QString> next;
    if (merge == 0) {
        next = theirs;
    } else if (merge == 1) {
        next = theirs;
        for (auto it = mine.cbegin(); it != mine.cend(); ++it)
            next.insert(it.key(), it.value());
    } else {
        const QHash<QString, QString> before = flatPrefs(base);
        QSet<QString> keys;
        for (const auto *m : {&mine, &theirs, &before})
            for (auto it = m->cbegin(); it != m->cend(); ++it)
                keys << it.key();
        for (const QString &k : keys) {
            const bool changedHere = mine.value(k) != before.value(k) || mine.contains(k) != before.contains(k);
            const auto &from = changedHere ? mine : theirs;
            if (from.contains(k))
                next.insert(k, from.value(k));
        }
    }
    const QJsonObject doc = unflatPrefs(next);
    m_names.clear();
    const QJsonObject names = doc.value("providers").toObject();
    for (auto it = names.begin(); it != names.end(); ++it)
        m_names.insert(key(it.key()), it.value().toString());
    m_off.clear();
    QJsonArray others;
    for (const QJsonValue &h : doc.value("hidden").toArray()) {
        const QString entry = h.toString();
        if (entry.endsWith(QLatin1String("::*")))
            m_off.insert(key(entry.chopped(3)));
        else
            others << entry;
    }
    m_syncOther = {{"models", doc.value("models")}, {"hidden", others}, {"extra", doc.value("extra")}};
    storeScope();
    emit changed();
    emit catalogChanged();
}
