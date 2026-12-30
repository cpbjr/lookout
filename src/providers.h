// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

class GatewayClient;

// Settings › Providers (HQ's provider manager, HermesKit/Settings/ProviderList.swift): one row for each provider you
// actually have: your own endpoints, Hermes' built-in providers with a key saved, accounts Hermes is signed in to, and
// anything else the model catalog lists. Each can be turned off (out of every model menu), renamed here, or removed
// (its key, its sign-in or the endpoint); Add Provider saves a built-in provider's key.
namespace Providers {

struct Key {
    QString key;
    QString description;
    QString category;
    bool isSet = false;
    QString redacted;
    QString provider;
    QString providerLabel;
    bool primary = false;
    QString url;
};
struct Account {
    QString id;
    QString name;
    bool connected = false;
    QString detail;
    bool canSignOut = false;
    QString flow;       // "pkce" (a browser sign-in with a code to paste back), "device_code", or "external"
    QString cliCommand; // the command that signs in on the gateway's computer, for an external one
};
// An address Lookout opens for a sign-in: https, with a host and no name or password in it; "" otherwise.
QString safeLink(const QString &url);
struct Endpoint {
    QString id;
    QString name;
    QString baseUrl;
    QString model;
    QStringList models;
    bool isCurrent = false;
    QString source;
    QString mode;        // api_mode: "" (automatic), "chat_completions", "codex_responses", "anthropic_messages"
    int contextLength = 0;
    bool hasKey = false;
};
struct CatalogRow {
    QString slug;
    QString name;
    QStringList models;
    bool authenticated = true;
};

QList<Key> keys(const QJsonObject &env);
QList<Account> accounts(const QJsonObject &answer);
QList<Endpoint> endpoints(const QJsonObject &answer);
QList<CatalogRow> catalog(const QJsonObject &answer);

// A catalog id as the app keys it: trimmed, lower case.
QString key(const QString &slug);
// The provider a key belongs to, by its prefix ("ANTHROPIC_API_KEY" → "Anthropic"); "Other" when none fits.
QString groupName(const QString &envKey);

struct Provider {
    QString id;
    QString originalName;
    bool hasEndpoint = false;
    Endpoint endpoint;
    QList<Key> keys;
    bool hasAccount = false;
    Account account;
    bool listed = false;
    bool listedOnly() const { return !hasEndpoint && keys.isEmpty() && !hasAccount; }
    bool hasKey() const;
    // Under its name: "Your own · 192.168.1.5:8080", "Built into Hermes · Key saved", "Signed in · Pro plan".
    QString sourceLine() const;
    // What Remove does: "endpoint", "keys", "signOut", "keysAndSignOut", or "" with `why` when it can't be removed.
    QString removal(QString *why = nullptr) const;
};
// Your own endpoint's form (HQ's CustomProviderDraft): what's wrong with it, by field (name, address, model,
// context); empty when it can be saved.
QHash<QString, QString> endpointProblems(const QVariantMap &draft);
// The body of POST /api/providers/custom-endpoints and of …/validate. A key goes only when one was typed, "" when
// Remove Key was ticked; an emptied context window is sent as null only when the endpoint had one.
QJsonObject endpointBody(const QVariantMap &draft, bool hadContext);
// "Automatic", "Chat Completions", "Responses API", "Anthropic Messages".
QString modeTitle(const QString &mode);

// Every provider you have, one row each, A to Z by the name shown.
QList<Provider> merge(const QList<Endpoint> &custom, const QList<Key> &keys, const QList<Account> &accounts,
                      const QList<CatalogRow> &catalog, const QHash<QString, QString> &names = {});
// The models it offers: the catalog's, then the endpoint's.
QStringList models(const Provider &provider, const QList<CatalogRow> &catalog);
// "12 models", "1 model", "No models".
QString count(int models);
// Remove's question.
QString removeMessage(const Provider &provider, const QString &shown);

} // namespace Providers

class ProvidersPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // [{id, name, count, source, off, none, removable, own, warn, cli}]; warn is set while its sign-in has gone stale.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    // "6 on · 2 off", or "" while none is off.
    Q_PROPERTY(QString onOff READ onOff NOTIFY changed)
    // Built-in providers with no key yet, for Add Provider: [{name, key, url, description}].
    Q_PROPERTY(QVariantList addable READ addable NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString rechecking READ rechecking NOTIFY changed)
    // Accounts Hermes can sign in to and isn't yet: [{id, name, flow, cli}].
    Q_PROPERTY(QVariantList signIns READ signIns NOTIFY changed)
    // A sign-in under way: its provider, "starting", "waiting", "submitting" or "failed", the page to open, the code
    // to type there, and why it failed.
    Q_PROPERTY(QString signInId READ signInId NOTIFY signInChanged)
    Q_PROPERTY(QString signInName READ signInName NOTIFY signInChanged)
    Q_PROPERTY(QString signInPhase READ signInPhase NOTIFY signInChanged)
    Q_PROPERTY(QString signInFlow READ signInFlow NOTIFY signInChanged)
    Q_PROPERTY(QString signInLink READ signInLink NOTIFY signInChanged)
    Q_PROPERTY(QString signInCode READ signInCode NOTIFY signInChanged)
    Q_PROPERTY(QString signInError READ signInError NOTIFY signInChanged)
    // Your own endpoint's Test Connection: busy, and what it found ({ok, message, models, address, mode}).
    Q_PROPERTY(bool testing READ testing NOTIFY endpointChanged)
    Q_PROPERTY(QVariantMap tested READ tested NOTIFY endpointChanged)
    Q_PROPERTY(bool savingEndpoint READ savingEndpoint NOTIFY endpointChanged)
    Q_PROPERTY(QString endpointError READ endpointError NOTIFY endpointChanged)
    // [{value, label}] for How It Connects.
    Q_PROPERTY(QVariantList modeChoices READ modeChoices CONSTANT)

public:
    explicit ProvidersPage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }

    // What settings.json keeps under "providers": each gateway name → {off: [ids], names: {id: name}}.
    void setSaved(const QJsonObject &byGateway);
    QJsonObject saved() const { return m_saved; }
    // The "providers" document HQ syncs: {providers: {id: name}, models, hidden: ["id::*" for one turned off, ...],
    // extra}. adoptSynced's merge: 0 replace, 1 first contact (both kept), 2 rebase (this device's changes on top).
    QJsonObject syncDocument() const;
    void adoptSynced(const QJsonObject &document, int merge, const QJsonObject &base);
    void setScope(const QString &gateway);
    // Off: in no model menu.
    bool isOff(const QString &slug) const { return m_off.contains(Providers::key(slug)); }
    // The name chosen here, else "".
    QString nameOf(const QString &slug) const { return m_names.value(Providers::key(slug)); }

    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QVariantList rows() const;
    QString onOff() const;
    QVariantList addable() const;
    bool busy() const { return m_busy; }
    QString rechecking() const { return m_rechecking; }
    QVariantList signIns() const;
    QString signInId() const { return m_signIn.provider; }
    QString signInName() const { return m_signIn.name; }
    QString signInPhase() const { return m_signIn.phase; }
    QString signInFlow() const { return m_signIn.flow; }
    QString signInLink() const { return m_signIn.link; }
    QString signInCode() const { return m_signIn.userCode; }
    QString signInError() const { return m_signIn.error; }
    bool testing() const { return m_testing; }
    QVariantMap tested() const { return m_tested; }
    bool savingEndpoint() const { return m_savingEndpoint; }
    QString endpointError() const { return m_endpointError; }
    QVariantList modeChoices() const;
    // Tests shorten the wait between checks on a sign-in.
    void setSignInPollInterval(int ms) { m_signInPoll.setInterval(ms); }

    Q_INVOKABLE void load();
    Q_INVOKABLE void setOn(const QString &id, bool on);
    // An empty name gives it back the one Hermes uses.
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE QString removeMessage(const QString &id) const;
    Q_INVOKABLE void remove(const QString &id);
    // Add Provider: a built-in provider's key, saved on the gateway and never kept here.
    Q_INVOKABLE void addKey(const QString &envKey, const QString &value);
    // Checks a stale sign-in again (Hermes 1.1's provider.auth.refresh).
    Q_INVOKABLE void recheck(const QString &id);
    Q_INVOKABLE void copy(const QString &text) const;
    // Sign In (HQ's provider sign-in sheet): starts it on the gateway, then checks every 2 seconds until Hermes says
    // it went through. A browser sign-in can also finish with the code or callback address pasted back.
    Q_INVOKABLE void startSignIn(const QString &id);
    Q_INVOKABLE void submitSignInCode(const QString &code);
    // Closing the sheet before it finished ends the sign-in on the gateway too.
    Q_INVOKABLE void cancelSignIn();

    // Your own endpoint (HQ's Your Providers): its fields for the form ({} for a new one), what's wrong with them,
    // Test Connection, Save and Make Default. A key typed here goes to the gateway, which keeps it in its .env.
    Q_INVOKABLE QVariantMap endpointDraft(const QString &id) const;
    Q_INVOKABLE QVariantMap checkEndpoint(const QVariantMap &draft) const;
    Q_INVOKABLE void testEndpoint(const QVariantMap &draft);
    Q_INVOKABLE bool saveEndpoint(const QVariantMap &draft);
    Q_INVOKABLE void makeDefault(const QString &id);
    Q_INVOKABLE void clearEndpointForm();

signals:
    void changed();
    // Choices kept in settings.json changed.
    void settingsChanged();
    // The model menus have to be read again.
    void catalogChanged();
    void notice(const QString &text);
    void failed(const QString &title, const QString &reason);
    void added(const QString &name);
    void signInChanged();
    void signedIn(const QString &name);
    void endpointChanged();
    void endpointSaved(const QString &name);

private:
    const Providers::Provider *find(const QString &id) const;
    QString shown(const Providers::Provider &provider) const;
    void storeScope();

    QPointer<GatewayClient> m_client;
    QJsonObject m_saved;
    QString m_scope;
    QSet<QString> m_off;
    QHash<QString, QString> m_names;
    // What HQ keeps in the "providers" document that Lookout doesn't show: model names, models left out one by one
    // and models added by hand. Kept so a write from here doesn't lose them.
    QJsonObject m_syncOther;
    bool m_loaded = false;
    QString m_error;
    bool m_busy = false;
    int m_generation = 0;
    int m_pending = 0;
    QList<Providers::Key> m_keys;
    QList<Providers::Account> m_accounts;
    QList<Providers::Endpoint> m_endpoints;
    QList<Providers::CatalogRow> m_catalog;
    QList<Providers::Provider> m_rows;
    // Hermes 1.1's sign-in health, by provider: "healthy" or "stale", the command to sign in again, and why.
    struct Health {
        QString status;
        QString cli;
        QString reason;
    };
    QHash<QString, Health> m_health;
    QString m_rechecking;
    struct SignIn {
        QString provider;
        QString name;
        QString session;
        QString phase;
        QString flow;
        QString link;
        QString userCode;
        QString error;
    };
    SignIn m_signIn;
    bool m_testing = false;
    QVariantMap m_tested;
    bool m_savingEndpoint = false;
    QString m_endpointError;
    int m_endpointGeneration = 0;
    QTimer m_signInPoll;
    int m_signInGeneration = 0;
    void pollSignIn();
    void signInDone();
    const Health *healthOf(const Providers::Provider &provider) const;
    void readHealth(const QJsonObject &row);
};
