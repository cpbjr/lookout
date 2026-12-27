// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Model Prices (HQ's spec 1x-menus, §3.1, §4.8 and ModelPrices.swift): what each model of the signed-in providers costs
// per million tokens. The gateway's prices come from model.options' `pricing`; a provider it has none for (a direct
// provider such as Anthropic) takes models.dev's list prices; subscriptions say "Included".
namespace ModelPrices {

struct Price {
    QString input;
    QString output;
    QString cache;
    bool free = false;

    bool known() const { return free || !input.isEmpty() || !output.isEmpty(); }
    // "$3.00 in · $15.00 out · $0.30 cached", "Free".
    QString line() const;
    static Price parse(const QVariantMap &json);
    // "$3.00"; "free" at 0; below a cent, as many places as it takes to show a digit ("$0.0042").
    static QString format(double perMillion);
};

// Plans paid by subscription, not by the token: their models say "Included".
bool isSubscription(const QString &slug);
// Hermes's provider ids as models.dev names them.
QString catalogId(const QString &slug);
// The models.dev reduced catalog: {provider: {model: {input, output, cache_read, context}}}.
// Parse https://models.dev/api.json; ok is false when it isn't one.
QJsonObject parseModelsDev(const QByteArray &data, bool *ok = nullptr);
bool hasContextWindows(const QJsonObject &costs);
QHash<QString, Price> fallbackPrices(const QJsonObject &costs, const QString &slug, const QStringList &models);

// The catalog as the page shows it: [{id, title, rows: [{id, model, name, detail, priced, current}], footer}].
// `catalog` is Backend's decoded model.options rows, with pricing, plan, aliases and authenticated.
QVariantList sections(const QVariantList &catalog, const QString &currentModel, const QString &currentProvider,
                      const QJsonObject &fallback, bool fallbackFailed = false, const QString &query = QString());
// Providers whose prices only models.dev knows (so the page asks it).
bool needsFallback(const QVariantList &catalog);
// The gateway warms its prices in the background after a read: ask once more a moment later.
bool worthAskingAgain(const QVariantList &catalog);
// The model panel's Price fact: "$5.00 in · $25.00 out", "Included", "Free", or empty.
QString menuSubtitle(const QVariantList &catalog, const QString &model, const QString &provider,
                     const QJsonObject &fallback = QJsonObject());

} // namespace ModelPrices
