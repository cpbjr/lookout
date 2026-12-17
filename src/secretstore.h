// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QString>
#include <optional>

// Where a gateway's password lives. Lookout keeps none on disk: the desktop's
// keyring (gnome-keyring on Omarchy, through the Secret Service) holds it,
// under the gateway's name.
class SecretStore {
public:
    virtual ~SecretStore() = default;
    virtual bool store(const QString &gateway, const QString &secret, QString *error = nullptr) = 0;
    // Nothing when there's no secret for that gateway, or the keyring can't be reached (error says which).
    virtual std::optional<QString> lookup(const QString &gateway, QString *error = nullptr) = 0;
    virtual bool remove(const QString &gateway, QString *error = nullptr) = 0;
};

// The Secret Service, with attributes application=lookout and gateway=<name>.
class KeyringSecretStore : public SecretStore {
public:
    bool store(const QString &gateway, const QString &secret, QString *error = nullptr) override;
    std::optional<QString> lookup(const QString &gateway, QString *error = nullptr) override;
    bool remove(const QString &gateway, QString *error = nullptr) override;
    static bool available();
};

// For tests.
class MemorySecretStore : public SecretStore {
public:
    bool store(const QString &gateway, const QString &secret, QString * = nullptr) override {
        m_secrets.insert(gateway, secret);
        return true;
    }
    std::optional<QString> lookup(const QString &gateway, QString * = nullptr) override {
        if (!m_secrets.contains(gateway))
            return std::nullopt;
        return m_secrets.value(gateway);
    }
    bool remove(const QString &gateway, QString * = nullptr) override { return m_secrets.remove(gateway) > 0; }

private:
    QHash<QString, QString> m_secrets;
};
