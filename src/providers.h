// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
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
};
struct Endpoint {
    QString id;
    QString name;
    QString baseUrl;
    QStringList models;
    bool isCurrent = false;
    QString source;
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

public:
    explicit ProvidersPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }

    // What settings.json keeps under "providers": each gateway name → {off: [ids], names: {id: name}}.
    void setSaved(const QJsonObject &byGateway);
    QJsonObject saved() const { return m_saved; }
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

signals:
    void changed();
    // Choices kept in settings.json changed.
    void settingsChanged();
    // The model menus have to be read again.
    void catalogChanged();
    void notice(const QString &text);
    void failed(const QString &title, const QString &reason);
    void added(const QString &name);

private:
    const Providers::Provider *find(const QString &id) const;
    QString shown(const Providers::Provider &provider) const;
    void storeScope();

    QPointer<GatewayClient> m_client;
    QJsonObject m_saved;
    QString m_scope;
    QSet<QString> m_off;
    QHash<QString, QString> m_names;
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
    const Health *healthOf(const Providers::Provider &provider) const;
    void readHealth(const QJsonObject &row);
};
