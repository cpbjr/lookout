// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <functional>

class GatewayClient;

// Settings › Passwords (HQ's Passwords page, App/Settings/Config/PasswordsPage.swift and VaultBillingPages.swift):
// every secret by where it's kept. The vault on the gateway (logins, cards and addresses the bots fill in Hermes'
// browser without seeing them), the password managers there the bots may fill from, and how many provider and tool
// keys Hermes' settings hold. A secret typed here goes straight to the gateway; Lookout keeps none.
namespace Passwords {

struct Item {
    QString id;
    QString kind;
    QString label;
    QString origin;
    QString identifier;
};
struct Source {
    QString name;
    QString title;
    bool enabled = false;
    bool needsUnlock = false;
    bool unlocked = false;
    bool installed = false;
};

QList<Item> items(const QJsonObject &answer);
// Only the managers that need unlocking: the gateway's own store needs no row.
QList<Source> sources(const QJsonObject &answer);
// "Logins", "Cards", "Addresses", else the kind itself.
QString kindTitle(const QString &kind);
// The line under a saved item: "ana@example.com · bank.example".
QString itemLine(const Item &item);
// The line under a password manager: what its switch does, then whether it can fill now.
QString sourceLine(const Source &source);
// "https://bank.example" is a website; anything else isn't.
bool validOrigin(const QString &text);
// What vault.add sends as `secret` for a kind, from the form's fields; `problem` says what's missing.
QJsonObject secret(const QString &kind, const QVariantMap &fields, QString *problem);

} // namespace Passwords

class PasswordsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // [{kind, title, items: [{id, label, line}]}], Logins first.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    // [{name, title, line, enabled, unlocked, installed}]
    Q_PROPERTY(QVariantList managers READ managers NOTIFY changed)
    // "3 set" or "None set", from the gateway's keys.
    Q_PROPERTY(QString providerKeys READ providerKeys NOTIFY changed)
    Q_PROPERTY(QString toolKeys READ toolKeys NOTIFY changed)
    // Why the last save didn't go through, or "".
    Q_PROPERTY(QString failure READ failure NOTIFY changed)

public:
    explicit PasswordsPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }
    void setProfile(const QString &profile);

    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool busy() const { return m_busy; }
    QVariantList groups() const;
    int count() const { return int(m_items.size()); }
    QVariantList managers() const;
    QString providerKeys() const { return keyCount(m_providerKeys); }
    QString toolKeys() const { return keyCount(m_toolKeys); }
    QString failure() const { return m_failure; }

    Q_INVOKABLE void load();
    // Add to Vault: kind is login, payment or address; fields are the form's (identifier, password, cardNumber, cardName,
    // expiry, cvc, postal, line1, city, country). Returns the problem when something is missing, else "" and sends it.
    Q_INVOKABLE QString add(const QString &kind, const QString &label, const QString &origin, const QVariantMap &fields);
    Q_INVOKABLE QString labelOf(const QString &id) const;
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void setManagerOn(const QString &name, bool on);
    // The master password goes to the gateway once, to unlock it, and is never kept.
    Q_INVOKABLE void unlock(const QString &name, const QString &password);
    Q_INVOKABLE void lock(const QString &name);
    Q_INVOKABLE void dismissFailure();

signals:
    void changed();
    void notice(const QString &text);
    // Add to Vault went through.
    void added(const QString &label);
    void unlocked(const QString &name);

private:
    static QString keyCount(int n);
    QJsonObject params(QJsonObject extra = {}) const;
    void write(const QString &method, const QJsonObject &params, const QString &done, std::function<void()> after = {});

    QPointer<GatewayClient> m_client;
    QString m_profile;
    QList<Passwords::Item> m_items;
    QList<Passwords::Source> m_sources;
    int m_providerKeys = -1;
    int m_toolKeys = -1;
    bool m_loaded = false;
    QString m_error;
    QString m_failure;
    bool m_busy = false;
    int m_generation = 0;
};
