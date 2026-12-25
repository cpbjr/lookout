// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrlQuery>
#include <QVariantList>
#include <functional>

class GatewayClient;

// Settings › Subagents (HQ's Delegation Backend, HermesKit/Settings/DelegationRouting.swift): how a bot's subagents
// pick their model. Default gives every subagent the same model; the Advanced Delegation plugin adds Model routes
// (named models the agent picks from by name and description) and Profile routes (subagents run as one of your
// Hermes profiles). Everything is kept on the gateway, per bot profile.
namespace Delegation {

inline constexpr auto DefaultMode = "default";
inline constexpr auto ModelMap = "model_map";
inline constexpr auto ProfileRoutes = "profile_routes";
inline constexpr auto PluginCommand = "hermes plugins install NousResearch/hermes-official-plugins#advanced-delegation --enable";

// Trimmed, lower case; "" is Default.
QString normalized(const QString &mode);
bool isPluginMode(const QString &mode);
// "Default", "Model routes", "Profile routes", else the backend's own label.
QString title(const QString &mode, const QString &label = {});
// One line on what the mode does; a backend's own description wins.
QString blurb(const QString &mode, const QString &description = {});

// The choices a route offers ("" inherits the subagent's own), and their words.
QStringList efforts();
QStringList tiers();
QString effortLabel(const QString &effort);
QString tierLabel(const QString &tier);

struct Backend {
    QString name;
    QString label;
    QString description;
    bool available = true;
    QString reason;
    bool builtin = false;
};
struct Routing {
    QString configured = DefaultMode;
    QString blocked;
    QList<Backend> backends;
    QList<QJsonObject> routes;   // model_map.options, as the gateway keeps them: keys Lookout doesn't edit stay
    QString defaultRoute;
    QList<QJsonObject> profileRoutes;
    QString defaultProfile;
    QStringList profiles;   // every Hermes profile on the gateway
};
Routing read(const QJsonObject &answer);
// The backends the picker lists: Default, Model routes, Profile routes, any other a plugin registered, and the saved one.
QStringList modes(const Routing &routing);
const Backend *backend(const Routing &routing, const QString &mode);

// "Anthropic · Claude Sonnet 5 · High · Fast · +1 fallback".
QString summary(const QJsonObject &route, const std::function<QString(const QString &)> &providerName,
                const std::function<QString(const QString &, const QString &)> &modelName);
// What's wrong with a route before it's saved, by field (name, description, provider, model); empty when it's fine.
QHash<QString, QString> problems(const QVariantMap &draft, const QStringList &taken);
// The route to save: `previous` with the edited fields set, the others kept, and original_name so Hermes keeps its key.
QJsonObject apply(const QJsonObject &previous, const QVariantMap &draft);
// The body of PUT /api/delegation/backends/model_map.
QJsonObject modelMap(const QList<QJsonObject> &routes, const QString &defaultRoute);
QJsonObject profileMap(const QList<QJsonObject> &profiles, const QString &defaultProfile);

} // namespace Delegation

class DelegationPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    // Why the saved backend can't run, or "".
    Q_PROPERTY(QString blocked READ blocked NOTIFY changed)
    // [{name, title, blurb, available, reason, plugin}]
    Q_PROPERTY(QVariantList modes READ modes NOTIFY changed)
    // Model routes and Profile routes need the Advanced Delegation plugin, which this gateway hasn't loaded.
    Q_PROPERTY(bool pluginMissing READ pluginMissing NOTIFY changed)
    // [{name, description, summary, isDefault}]
    Q_PROPERTY(QVariantList routes READ routes NOTIFY changed)
    Q_PROPERTY(QString defaultRoute READ defaultRoute NOTIFY changed)
    // [{name, allowed, description, isDefault}], every Hermes profile.
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QString defaultProfile READ defaultProfile NOTIFY changed)
    // The bot these settings belong to.
    Q_PROPERTY(QString scope READ scope NOTIFY changed)
    Q_PROPERTY(QString pluginCommand READ pluginCommand CONSTANT)
    // [{value, label}] for a route's Reasoning Effort and Speed menus.
    Q_PROPERTY(QVariantList effortChoices READ effortChoices CONSTANT)
    Q_PROPERTY(QVariantList tierChoices READ tierChoices CONSTANT)

public:
    explicit DelegationPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }
    // The bot profile whose subagents these are ("" or "default" is the main bot).
    void setProfile(const QString &profile, const QString &botName);
    // The model catalog ([{slug, name, models: [{id, name}]}]), for the provider and model names in each summary.
    void setCatalog(const QVariantList &catalog);

    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool busy() const { return m_busy; }
    QString mode() const { return m_routing.configured; }
    QString blocked() const { return m_routing.blocked; }
    QVariantList modes() const;
    bool pluginMissing() const;
    QVariantList routes() const;
    QString defaultRoute() const { return m_routing.defaultRoute; }
    QVariantList profiles() const;
    QString defaultProfile() const { return m_routing.defaultProfile; }
    QString scope() const { return m_botName; }
    QString pluginCommand() const { return QString::fromLatin1(Delegation::PluginCommand); }
    QVariantList effortChoices() const;
    QVariantList tierChoices() const;

    Q_INVOKABLE void load();
    Q_INVOKABLE void selectMode(const QString &mode);

    // A route's fields for its editor ({} for a new one): name, description, provider, model, effort, tier,
    // noFallbacks, fallbacks (how many it has), endpoint (its own base URL, kept as it is).
    Q_INVOKABLE QVariantMap draft(const QString &name) const;
    // {field: message}; empty when the route can be saved.
    Q_INVOKABLE QVariantMap check(const QString &original, const QVariantMap &draft) const;
    // Saves a new route (original "") or the one named `original`. Returns false when check() finds a problem.
    Q_INVOKABLE bool saveRoute(const QString &original, const QVariantMap &draft);
    Q_INVOKABLE QString removeRouteMessage(const QString &name) const;
    Q_INVOKABLE void removeRoute(const QString &name);
    // "" clears it.
    Q_INVOKABLE void makeDefaultRoute(const QString &name);
    Q_INVOKABLE void moveRoute(const QString &name, int by);
    // [{slug, name}] and [{id, name}] for the route editor.
    Q_INVOKABLE QVariantList providerChoices() const;
    Q_INVOKABLE QVariantList modelChoices(const QString &provider) const;

    Q_INVOKABLE void allowProfile(const QString &name, bool allowed);
    Q_INVOKABLE void describeProfile(const QString &name, const QString &description);
    Q_INVOKABLE void makeDefaultProfile(const QString &name);

    Q_INVOKABLE void copy(const QString &text) const;

signals:
    void changed();
    void notice(const QString &text);
    void failed(const QString &title, const QString &reason);

private:
    QUrlQuery query() const;
    int routeIndex(const QString &name) const;
    QString providerName(const QString &slug) const;
    QString modelName(const QString &provider, const QString &model) const;
    void saveRoutes(const QList<QJsonObject> &routes, const QString &defaultRoute, const QString &done);
    void saveProfiles(const QList<QJsonObject> &profiles, const QString &defaultProfile, const QString &done);
    // PUT `path` with `body`; `apply` takes the answer when the gateway took it.
    void put(const QString &path, const QJsonObject &body, const QString &title, std::function<void(const QJsonObject &)> apply);

    QPointer<GatewayClient> m_client;
    QString m_profile;
    QString m_botName;
    QVariantList m_catalog;
    Delegation::Routing m_routing;
    bool m_loaded = false;
    QString m_error;
    bool m_busy = false;
    int m_generation = 0;
};
