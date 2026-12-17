// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.

// GLib names a struct member `signals`, which Qt defines as a macro.
#pragma push_macro("signals")
#undef signals
#include <libsecret/secret.h>
#pragma pop_macro("signals")

#include "secretstore.h"

#include <QByteArray>

namespace {

const SecretSchema *schema() {
    static const SecretSchema value = {
        "org.omarchy.Lookout",
        SECRET_SCHEMA_NONE,
        {
            {"application", SECRET_SCHEMA_ATTRIBUTE_STRING},
            {"gateway", SECRET_SCHEMA_ATTRIBUTE_STRING},
            {nullptr, SecretSchemaAttributeType(0)},
        },
        0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    return &value;
}

bool fail(GError *gerror, QString *error) {
    if (!gerror)
        return true;
    if (error)
        *error = QString::fromUtf8(gerror->message);
    g_error_free(gerror);
    return false;
}

} // namespace

bool KeyringSecretStore::store(const QString &gateway, const QString &secret, QString *error) {
    GError *gerror = nullptr;
    const QByteArray name = gateway.toUtf8();
    const QByteArray label = QStringLiteral("Lookout: %1 gateway").arg(gateway).toUtf8();
    const QByteArray value = secret.toUtf8();
    secret_password_store_sync(schema(), SECRET_COLLECTION_DEFAULT, label.constData(), value.constData(), nullptr,
                               &gerror, "application", "lookout", "gateway", name.constData(), nullptr);
    return fail(gerror, error);
}

std::optional<QString> KeyringSecretStore::lookup(const QString &gateway, QString *error) {
    GError *gerror = nullptr;
    const QByteArray name = gateway.toUtf8();
    gchar *value = secret_password_lookup_sync(schema(), nullptr, &gerror, "application", "lookout", "gateway",
                                               name.constData(), nullptr);
    if (!fail(gerror, error))
        return std::nullopt;
    if (!value)
        return std::nullopt;
    const QString result = QString::fromUtf8(value);
    secret_password_free(value);
    return result;
}

bool KeyringSecretStore::remove(const QString &gateway, QString *error) {
    GError *gerror = nullptr;
    const QByteArray name = gateway.toUtf8();
    const bool removed = secret_password_clear_sync(schema(), nullptr, &gerror, "application", "lookout", "gateway",
                                                    name.constData(), nullptr);
    return fail(gerror, error) && removed;
}

bool KeyringSecretStore::available() {
    GError *gerror = nullptr;
    SecretService *service = secret_service_get_sync(SECRET_SERVICE_OPEN_SESSION, nullptr, &gerror);
    if (gerror)
        g_error_free(gerror);
    if (!service)
        return false;
    g_object_unref(service);
    return true;
}
