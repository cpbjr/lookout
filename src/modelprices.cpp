// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "modelprices.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

#include "modelnames.h"

namespace ModelPrices {

namespace {
bool fieldBool(const QVariantMap &map, const QString &key, bool whenMissing) {
    return map.contains(key) ? map.value(key).toBool() : whenMissing;
}

bool providerMatches(const QVariantMap &row, const QString &provider) {
    if (provider.isEmpty())
        return false;
    if (row.value("slug").toString() == provider || row.value("name").toString() == provider)
        return true;
    for (const QVariant &alias : row.value("aliases").toList())
        if (alias.toString() == provider)
            return true;
    return false;
}
} // namespace

QString Price::format(double perMillion) {
    if (!std::isfinite(perMillion) || perMillion <= 0)
        return QStringLiteral("free");
    if (perMillion >= 0.01)
        return QStringLiteral("$") + QString::number(perMillion, 'f', 2);
    int places = 3;
    while (places < 12 && std::round(perMillion * std::pow(10.0, places)) == 0)
        ++places;
    QString text = QString::number(perMillion, 'f', qMin(places + 1, 12));
    while (text.endsWith(QLatin1Char('0')))
        text.chop(1);
    if (text.endsWith(QLatin1Char('.')))
        text.chop(1);
    return QStringLiteral("$") + text;
}

Price Price::parse(const QVariantMap &json) {
    Price price;
    price.input = json.value("input").toString();
    price.output = json.value("output").toString();
    price.cache = json.value("cache").toString();
    price.free = json.value("free").toBool();
    return price;
}

QString Price::line() const {
    if (free)
        return QObject::tr("Free");
    QStringList parts;
    if (!input.isEmpty())
        parts << (input == QLatin1String("free") ? QObject::tr("Free") + QStringLiteral(" in") : input + QStringLiteral(" in"));
    if (!output.isEmpty())
        parts << (output == QLatin1String("free") ? QObject::tr("Free") + QStringLiteral(" out") : output + QStringLiteral(" out"));
    if (!cache.isEmpty())
        parts << cache + QStringLiteral(" cached");
    return parts.join(QStringLiteral(" · "));
}

bool isSubscription(const QString &slug) {
    const QString s = slug.toLower();
    return s == "openai-codex" || s == "copilot" || s == "copilot-acp" || s.endsWith("-oauth")
           || s.startsWith("claude-subscription") || s == "claude-code" || s == "moa";
}

QString catalogId(const QString &slug) {
    static const QHash<QString, QString> ids{
        {"openrouter", "openrouter"}, {"novita", "novita-ai"}, {"anthropic", "anthropic"}, {"openai", "openai"},
        {"openai-api", "openai"}, {"zai", "zai"}, {"kimi", "kimi-for-coding"}, {"kimi-coding", "kimi-for-coding"},
        {"moonshot", "kimi-for-coding"}, {"stepfun", "stepfun"}, {"kimi-coding-cn", "kimi-for-coding"},
        {"minimax", "minimax"}, {"minimax-cn", "minimax-cn"}, {"deepseek", "deepseek"}, {"alibaba", "alibaba"},
        {"ai-gateway", "vercel"}, {"opencode-zen", "opencode"}, {"opencode-go", "opencode-go"}, {"kilocode", "kilo"},
        {"fireworks", "fireworks-ai"}, {"huggingface", "huggingface"}, {"gemini", "google"}, {"google", "google"},
        {"xai", "xai"}, {"xiaomi", "xiaomi"}, {"nvidia", "nvidia"}, {"meta-ai", "meta"}, {"meta", "meta"},
        {"groq", "groq"}, {"mistral", "mistral"}, {"togetherai", "togetherai"}, {"together", "togetherai"},
        {"perplexity", "perplexity"}, {"cohere", "cohere"}, {"ollama-cloud", "ollama-cloud"}};
    return ids.value(slug.toLower());
}

QJsonObject parseModelsDev(const QByteArray &data, bool *ok) {
    if (ok)
        *ok = false;
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    QJsonObject costs;
    for (auto p = root.begin(); p != root.end(); ++p) {
        const QJsonObject models = p.value().toObject().value("models").toObject();
        QJsonObject outModels;
        for (auto m = models.begin(); m != models.end(); ++m) {
            const QJsonObject entry = m.value().toObject();
            const QJsonObject cost = entry.value("cost").toObject();
            const double input = cost.value("input").toDouble(qQNaN());
            const double output = cost.value("output").toDouble(qQNaN());
            const double cacheRead = cost.value("cache_read").toDouble(qQNaN());
            const double context = entry.value("limit").toObject().value("context").toDouble(qQNaN());
            QJsonObject reduced;
            if (std::isfinite(input))
                reduced.insert("input", input);
            if (std::isfinite(output))
                reduced.insert("output", output);
            if (std::isfinite(cacheRead))
                reduced.insert("cache_read", cacheRead);
            if (std::isfinite(context) && context > 0)
                reduced.insert("context", int(context));
            if (!reduced.isEmpty())
                outModels.insert(m.key(), reduced);
        }
        if (!outModels.isEmpty())
            costs.insert(p.key(), outModels);
    }
    if (costs.isEmpty())
        return {};
    if (ok)
        *ok = true;
    return costs;
}

bool hasContextWindows(const QJsonObject &costs) {
    for (auto p = costs.begin(); p != costs.end(); ++p) {
        const QJsonObject models = p.value().toObject();
        for (auto m = models.begin(); m != models.end(); ++m)
            if (m.value().toObject().contains("context"))
                return true;
    }
    return false;
}

QHash<QString, Price> fallbackPrices(const QJsonObject &costs, const QString &slug, const QStringList &models) {
    QHash<QString, Price> out;
    const QString id = catalogId(slug);
    if (id.isEmpty())
        return out;
    const QJsonObject table = costs.value(id).toObject();
    if (table.isEmpty())
        return out;
    QHash<QString, QJsonObject> lower;
    for (auto it = table.begin(); it != table.end(); ++it)
        lower.insert(it.key().toLower(), it.value().toObject());
    static const QRegularExpression contextSuffix(QStringLiteral("\\[[^\\]]*\\]$"));
    for (const QString &model : models) {
        const QString bare = model.section(QLatin1Char('/'), -1);
        QString noSuffix = bare;
        noSuffix.remove(contextSuffix);
        QJsonObject entry;
        for (const QString &key : {model, bare, noSuffix}) {
            const auto it = lower.constFind(key.toLower());
            if (it != lower.constEnd()) {
                entry = it.value();
                break;
            }
        }
        if (entry.isEmpty())
            continue;
        const bool hasInput = entry.contains("input");
        const bool hasOutput = entry.contains("output");
        if (!hasInput && !hasOutput)
            continue;
        const double in = entry.value("input").toDouble(0);
        const double outCost = entry.value("output").toDouble(0);
        const double cacheRead = entry.value("cache_read").toDouble(0);
        Price price;
        if (hasInput)
            price.input = Price::format(in);
        if (hasOutput)
            price.output = Price::format(outCost);
        if (std::isfinite(cacheRead) && cacheRead > 0)
            price.cache = Price::format(cacheRead);
        price.free = hasInput && hasOutput && in == 0 && outCost == 0;
        if (price.known())
            out.insert(model, price);
    }
    return out;
}

QVariantList sections(const QVariantList &catalog, const QString &currentModel, const QString &currentProvider,
                      const QJsonObject &fallback, bool fallbackFailed, const QString &query) {
    QStringList words;
    for (const QString &word : query.toLower().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
        words << word;
    QVariantList out;
    for (const QVariant &value : catalog) {
        const QVariantMap row = value.toMap();
        if (!fieldBool(row, "authenticated", true))
            continue;
        const QString slug = row.value("slug").toString();
        const QStringList models = row.value("models").toStringList();
        if (slug.isEmpty() || models.isEmpty())
            continue;
        const QString title = row.value("name").toString().isEmpty() ? slug : row.value("name").toString();
        const bool hasPlan = row.value("hasPlan").toBool();
        const bool subscription = isSubscription(slug) || hasPlan;
        const QVariantMap gatewayPricing = row.value("pricing").toMap();
        const QHash<QString, Price> listed = (!subscription && gatewayPricing.isEmpty())
                                                ? fallbackPrices(fallback, slug, models)
                                                : QHash<QString, Price>();
        QHash<QString, Price> parsedGateway;
        for (auto it = gatewayPricing.begin(); it != gatewayPricing.end(); ++it)
            parsedGateway.insert(it.key(), Price::parse(it.value().toMap()));

        QHash<QString, int> twins;
        QVariantList rows;
        for (const QString &id : models) {
            const QString name = ModelNames::displayName(id);
            if (!words.isEmpty()) {
                const QString text = (id + QLatin1Char(' ') + name + QLatin1Char(' ') + title + QLatin1Char(' ') + slug).toLower();
                if (!std::all_of(words.cbegin(), words.cend(), [&](const QString &w) { return text.contains(w); }))
                    continue;
            }
            const Price price = parsedGateway.contains(id) ? parsedGateway.value(id) : listed.value(id);
            const QString detail = subscription ? QObject::tr("Included")
                                                : (price.known() ? price.line() : QObject::tr("No price listed"));
            const bool isCurrent = !currentModel.isEmpty() && currentModel == id && providerMatches(row, currentProvider);
            const QVariantMap priceRow{{"id", slug + QStringLiteral("::") + id},
                                       {"model", id},
                                       {"name", name.isEmpty() ? id : name},
                                       {"detail", detail},
                                       {"priced", subscription || price.known()},
                                       {"current", isCurrent}};
            const QStringList keys{QStringLiteral("id:") + id, QStringLiteral("name:") + name.toLower()};
            int twin = -1;
            for (const QString &key : keys) {
                if (twins.contains(key)) {
                    twin = twins.value(key);
                    break;
                }
            }
            if (twin >= 0) {
                const QVariantMap held = rows.at(twin).toMap();
                const bool heldCurrent = held.value("current").toBool();
                const bool heldPriced = held.value("priced").toBool();
                if ((isCurrent && !heldCurrent) || (!heldCurrent && priceRow.value("priced").toBool() && !heldPriced))
                    rows[twin] = priceRow;
            } else {
                for (const QString &key : keys)
                    twins.insert(key, rows.size());
                rows.append(priceRow);
            }
        }
        if (rows.isEmpty())
            continue;
        QString footer;
        if (subscription) {
            footer = hasPlan ? QObject::tr("Included in your plan’s allowance (see Usage & Limits).")
                             : QObject::tr("Included with your subscription.");
        } else if (!gatewayPricing.isEmpty()) {
            footer = QObject::tr("Per million tokens.");
        } else if (!listed.isEmpty()) {
            footer = QObject::tr("Per million tokens. List prices from models.dev.");
        } else if (row.value("pricingPending").toBool()) {
            footer = QObject::tr("Prices are still loading on your gateway.");
        } else if (fallbackFailed && fallback.isEmpty() && !catalogId(slug).isEmpty()) {
            footer = QObject::tr("Couldn’t reach models.dev for list prices.");
        }
        out.append(QVariantMap{{"id", slug}, {"title", title}, {"rows", rows}, {"footer", footer}});
    }
    if (!currentProvider.isEmpty()) {
        QVariantList first;
        QVariantList rest;
        for (const QVariant &section : out) {
            const QVariantMap map = section.toMap();
            const QVariantMap match = [&]() {
                for (const QVariant &value : catalog) {
                    const QVariantMap row = value.toMap();
                    if (providerMatches(row, currentProvider))
                        return row;
                }
                return QVariantMap();
            }();
            if (!match.isEmpty() && match.value("slug").toString() == map.value("id").toString())
                first.append(section);
            else
                rest.append(section);
        }
        out = first + rest;
    }
    return out;
}

bool needsFallback(const QVariantList &catalog) {
    for (const QVariant &value : catalog) {
        const QVariantMap row = value.toMap();
        if (fieldBool(row, "authenticated", true) && !row.value("models").toStringList().isEmpty()
            && row.value("pricing").toMap().isEmpty() && !row.value("hasPlan").toBool()
            && !isSubscription(row.value("slug").toString()) && !catalogId(row.value("slug").toString()).isEmpty())
            return true;
    }
    return false;
}

bool worthAskingAgain(const QVariantList &catalog) {
    for (const QVariant &value : catalog) {
        const QVariantMap row = value.toMap();
        if (!fieldBool(row, "authenticated", true) || !row.value("pricing").toMap().isEmpty()
            || row.value("hasPlan").toBool())
            continue;
        const QString slug = row.value("slug").toString();
        if (row.value("pricingPending").toBool() || slug == "openrouter" || slug == "nous" || slug.startsWith("custom"))
            return true;
    }
    return false;
}

QString menuSubtitle(const QVariantList &catalog, const QString &model, const QString &provider,
                     const QJsonObject &fallback) {
    QVariantMap row;
    for (const QVariant &value : catalog) {
        const QVariantMap candidate = value.toMap();
        if (providerMatches(candidate, provider)) {
            row = candidate;
            break;
        }
    }
    if (row.isEmpty())
        return {};
    const QString slug = row.value("slug").toString();
    if (isSubscription(slug) || row.value("hasPlan").toBool())
        return QObject::tr("Included");
    Price price;
    const QVariantMap gatewayPricing = row.value("pricing").toMap();
    if (gatewayPricing.contains(model)) {
        price = Price::parse(gatewayPricing.value(model).toMap());
    } else if (gatewayPricing.isEmpty()) {
        price = fallbackPrices(fallback, slug, {model}).value(model);
    }
    if (!price.known())
        return {};
    if (price.free)
        return QObject::tr("Free");
    QStringList parts;
    if (!price.input.isEmpty())
        parts << price.input + QStringLiteral(" in");
    if (!price.output.isEmpty())
        parts << price.output + QStringLiteral(" out");
    return parts.join(QStringLiteral(" · "));
}

} // namespace ModelPrices
