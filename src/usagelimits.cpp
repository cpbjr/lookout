// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "usagelimits.h"

#include <QJsonArray>
#include <QLocale>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace UsageLimits {

namespace {
QDateTime parseDate(const QVariant &value) {
    if (value.canConvert<double>() && !value.toString().contains(QLatin1Char('-'))) {
        const double ms = value.toDouble();
        if (std::isfinite(ms) && ms > 0)
            return QDateTime::fromMSecsSinceEpoch(qint64(ms), QTimeZone::utc());
        return {};
    }
    const QString text = value.toString();
    if (text.isEmpty())
        return {};
    QDateTime date = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(text, Qt::ISODate);
    if (date.isValid())
        date.setTimeZone(QTimeZone::utc());
    return date;
}

QString planWord(const QVariantMap &gauge) {
    const QString label = gauge.value("label").toString();
    const QString title = gauge.value("title").toString();
    if (label == QLatin1String("day"))
        return QObject::tr("Today");
    if (label == QLatin1String("week"))
        return QObject::tr("This Week");
    if (label == QLatin1String("month"))
        return QObject::tr("This Month");
    if (label == QLatin1String("top_tier"))
        return QObject::tr("Large Models");
    if (!title.isEmpty())
        return title;
    return label.isEmpty() ? QString() : label.left(1).toUpper() + label.mid(1);
}

bool passed(const QDateTime &date, qint64 nowMs) {
    return date.isValid() && date.toMSecsSinceEpoch() <= nowMs;
}

QVariantList windowsOf(const QVariantMap &owner) {
    return owner.value("windows").toList();
}

struct Pace {
    double elapsed = -1; // -1 when unknown
    QString text;
};

Pace paceFor(double left, const QDateTime &resetsAt, double length, qint64 nowMs, bool hasResets) {
    Pace out;
    double gone = 0;
    double untilReset = 0;
    if (hasResets && length > 0) {
        untilReset = double(resetsAt.toMSecsSinceEpoch() - nowMs) / 1000.0;
        if (untilReset > 0 && untilReset <= length * 1.05) {
            gone = qMax(0.0, length - untilReset);
            out.elapsed = qMin(1.0, gone / length);
        }
    }
    if (left <= 0.005) {
        out.text = QObject::tr("Used up");
        return out;
    }
    if (out.elapsed < 0 || length <= 0)
        return out;
    const double used = 1 - left;
    if (gone < qMax(length * 0.1, 600.0) || used <= 0.02) {
        out.text = QObject::tr("On pace to last until it resets");
        return out;
    }
    const double emptyIn = left * gone / used;
    if (emptyIn < untilReset * 0.8) {
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(nowMs + qint64(emptyIn * 1000), QTimeZone::utc());
        out.text = QObject::tr("Runs out %1 at this pace").arg(until(when, nowMs));
    } else {
        out.text = QObject::tr("On pace to last until it resets");
    }
    return out;
}

QVariantMap makeGauge(const QString &id, const QString &rawTitle, double left, const QDateTime &resetsAt, bool hasResets,
                      qint64 nowMs) {
    const QString title = rawTitle.isEmpty() ? QObject::tr("Allowance") : rawTitle;
    if (hasResets && passed(resetsAt, nowMs)) {
        return QVariantMap{{"id", id}, {"title", title}, {"left", 1.0}, {"leftText", percent(1.0) + QStringLiteral(" left")},
                           {"reset", QObject::tr("refilled")}, {"resetsAtMs", double(resetsAt.toMSecsSinceEpoch())},
                           {"elapsed", -1.0}, {"low", false}, {"warning", false},
                           {"paceText", QString()}};
    }
    const double clamped = std::isfinite(left) ? qMax(0.0, qMin(1.0, left)) : 0.0;
    const QString lower = title.toLower();
    double length = 0;
    if (lower.contains("session") || lower.contains("5-hour") || lower.contains("5 hour") || lower.contains("5h"))
        length = 5 * 3600;
    else if (lower.contains("week"))
        length = 7 * 86400;
    else if (lower.contains("month"))
        length = 30 * 86400;
    else if (lower.contains("today") || lower.contains("daily") || lower == QLatin1String("day"))
        length = 86400;
    const Pace pace = paceFor(clamped, resetsAt, length, nowMs, hasResets);
    const QString reset = hasResets ? QObject::tr("resets %1").arg(until(resetsAt, nowMs)) : QString();
    return QVariantMap{{"id", id},
                       {"title", title},
                       {"left", clamped},
                       {"leftText", percent(clamped) + QStringLiteral(" left")},
                       {"reset", reset},
                       {"resetsAtMs", hasResets ? double(resetsAt.toMSecsSinceEpoch()) : 0.0},
                       {"elapsed", pace.elapsed},
                       {"low", clamped < 0.1},
                       {"warning", clamped < 0.25},
                       {"paceText", pace.text}};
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

QVariantMap waiting(ReadState state, const QString &error, bool offline) {
    switch (state) {
    case ReadState::NotAsked:
        return offline ? QVariantMap{{"kind", "offline"}} : QVariantMap{{"kind", "unavailable"}};
    case ReadState::Pending:
        return offline ? QVariantMap{{"kind", "offline"}} : QVariantMap{{"kind", "checking"}};
    case ReadState::Done:
        return {{"kind", "unavailable"}};
    case ReadState::Failed:
        return offline ? QVariantMap{{"kind", "offline"}} : QVariantMap{{"kind", "failed"}, {"why", error}};
    }
    return {{"kind", "unavailable"}};
}

int rank(const QString &kind) {
    if (kind == "amount" || kind == "unlimited")
        return 5;
    if (kind == "checking")
        return 4;
    if (kind == "failed")
        return 3;
    if (kind == "offline")
        return 2;
    return 1;
}

QString valueText(const QVariantMap &balance) {
    const QString kind = balance.value("kind").toString();
    if (kind == "checking")
        return QObject::tr("Checking…");
    if (kind == "amount")
        return balance.value("amount").toString();
    if (kind == "unlimited")
        return QObject::tr("Unlimited");
    if (kind == "offline")
        return QObject::tr("Offline");
    if (kind == "failed")
        return QObject::tr("Couldn’t check");
    return QObject::tr("Balance not available");
}

bool numberField(const QJsonObject &object, const QString &key, double *out) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble())
        return false;
    const double n = value.toDouble();
    if (!std::isfinite(n))
        return false;
    *out = n;
    return true;
}

bool intField(const QJsonObject &object, const QString &key, qint64 *out) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble())
        return false;
    const double n = value.toDouble();
    if (!std::isfinite(n) || n < 0)
        return false;
    *out = qint64(n);
    return true;
}

SessionUsage decodeUsage(const QJsonObject &object) {
    SessionUsage u;
    auto setInt = [&](const QString &key, std::optional<qint64> &field) {
        qint64 v = 0;
        if (intField(object, key, &v))
            field = v;
    };
    setInt("total", u.total);
    setInt("input", u.input);
    setInt("output", u.output);
    setInt("context_used", u.contextUsed);
    setInt("context_max", u.contextMax);
    setInt("prompt", u.prompt);
    setInt("reasoning", u.reasoning);
    setInt("calls", u.calls);
    setInt("compressions", u.compressions);
    double d = 0;
    if (numberField(object, "context_percent", &d))
        u.contextPercent = d;
    if (numberField(object, "cost_usd", &d))
        u.costUsd = d;
    if (numberField(object, "cache_hit_pct", &d) && d >= 0)
        u.cacheHitPercent = qMin(100.0, d);
    if (numberField(object, "avg_tps", &d) && d > 0)
        u.tokensPerSecond = d;
    if (numberField(object, "avg_latency_s", &d) && d > 0)
        u.secondsPerCall = d;
    if (numberField(object, "cache_warm_until", &d))
        u.cacheWarmUntil = d;
    else if (numberField(object, "prompt_cache_warm_until", &d))
        u.cacheWarmUntil = d;
    if (object.value("context_estimated").isBool())
        u.contextEstimated = object.value("context_estimated").toBool();
    return u;
}
} // namespace

QString percent(double fraction) {
    return QString::number(qRound(qMax(0.0, qMin(1.0, fraction)) * 100)) + QLatin1Char('%');
}

QString until(const QDateTime &resetsAt, qint64 nowMs) {
    const double diffMin = std::ceil(double(resetsAt.toMSecsSinceEpoch() - nowMs) / 60000.0);
    const qint64 minutes = qint64(diffMin);
    if (minutes <= 0)
        return QObject::tr("soon");
    const qint64 days = minutes / 1440;
    const qint64 hours = (minutes % 1440) / 60;
    const qint64 mins = minutes % 60;
    if (days > 0)
        return hours > 0 ? QObject::tr("in %1d %2h").arg(days).arg(hours) : QObject::tr("in %1d").arg(days);
    if (hours > 0)
        return mins > 0 ? QObject::tr("in %1h %2m").arg(hours).arg(mins) : QObject::tr("in %1h").arg(hours);
    return QObject::tr("in %1m").arg(mins);
}

QString timeLeft(double warmUntil, qint64 nowMs) {
    const qint64 remaining = qint64(std::floor(warmUntil - double(nowMs) / 1000.0));
    if (remaining < 60)
        return QStringLiteral("<1m");
    const qint64 minutes = (remaining / 60) % 60;
    const qint64 hours = remaining / 3600;
    if (hours > 0)
        return minutes > 0 ? QStringLiteral("%1h %2m").arg(hours).arg(minutes) : QStringLiteral("%1h").arg(hours);
    return QStringLiteral("%1m").arg(minutes);
}

QString clock(const QDateTime &date, qint64 nowMs) {
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(nowMs);
    const QDateTime local = date.toLocalTime();
    QLocale locale;
    if (local.date() == now.date())
        return locale.toString(local.time(), QStringLiteral("h:mm AP"));
    if (now.secsTo(local) < 7 * 86400)
        return locale.toString(local, QStringLiteral("ddd h:mm AP"));
    return locale.toString(local.date(), QStringLiteral("MMM d"));
}

QString freshness(const QDateTime &updatedAt, bool offline, qint64 nowMs) {
    if (!updatedAt.isValid())
        return offline ? QObject::tr("Offline") : QString();
    const qint64 age = (nowMs - updatedAt.toMSecsSinceEpoch()) / 60000;
    QString words;
    if (age < 1)
        words = QObject::tr("Updated just now");
    else if (age < 60)
        words = QObject::tr("Updated %1 min ago").arg(age);
    else
        words = QObject::tr("Updated %1").arg(clock(updatedAt, nowMs));
    if (offline) {
        if (!words.isEmpty())
            words[0] = words.at(0).toLower();
        return QObject::tr("Offline · %1").arg(words);
    }
    return words;
}

QString count(qint64 value) {
    if (value < 1000)
        return QString::number(value);
    double scaled = double(value) / 1000.0;
    for (const char *suffix : {"K", "M", "B", "T"}) {
        if (scaled < 999.95) {
            QString text = QString::number(scaled, 'f', 1);
            if (text.endsWith(QLatin1String(".0")))
                text.chop(2);
            return text + QLatin1String(suffix);
        }
        scaled /= 1000.0;
    }
    return QStringLiteral("999T+");
}

QString cost(double value) {
    return QStringLiteral("$") + QString::number(value, 'f', value < 0.01 ? 4 : 2);
}

QString decimal(double value, int places) {
    QString text = QString::number(value, 'f', places);
    if (places > 0 && text.endsWith(QLatin1String(".") + QString(places, QLatin1Char('0'))))
        text.chop(places + 1);
    return text;
}

QString dollars(const QString &raw) {
    static const QRegularExpression valid(QStringLiteral("^(-\\$|\\$-?)[0-9][0-9,]*(\\.[0-9]+)?$"));
    const QString text = raw.trimmed();
    if (!valid.match(text).hasMatch())
        return {};
    QString digits = text;
    const bool negative = digits.contains(QLatin1Char('-'));
    digits.remove(QLatin1Char('-'));
    digits.remove(QLatin1Char('$'));
    return (negative ? QStringLiteral("-$") : QStringLiteral("$")) + digits;
}

bool SessionUsage::hasAny() const {
    return total || input || output || contextUsed || contextMax || contextPercent || costUsd || prompt || reasoning
           || calls || compressions || cacheHitPercent || tokensPerSecond || secondsPerCall || cacheWarmUntil
           || contextEstimated;
}

bool SessionUsage::same(const SessionUsage &other) const {
    return total == other.total && input == other.input && output == other.output && contextUsed == other.contextUsed
           && contextMax == other.contextMax && contextPercent == other.contextPercent && costUsd == other.costUsd
           && prompt == other.prompt && reasoning == other.reasoning && calls == other.calls
           && compressions == other.compressions && cacheHitPercent == other.cacheHitPercent
           && tokensPerSecond == other.tokensPerSecond && secondsPerCall == other.secondsPerCall
           && cacheWarmUntil == other.cacheWarmUntil && contextEstimated == other.contextEstimated;
}

SessionUsage parseUsage(const QJsonObject &payload) {
    const double topWarm = [&]() {
        double value = 0;
        if (numberField(payload, "cache_warm_until", &value) || numberField(payload, "prompt_cache_warm_until", &value))
            return value;
        return qQNaN();
    }();
    if (payload.value("usage").isObject()) {
        SessionUsage nested = decodeUsage(payload.value("usage").toObject());
        if (!nested.cacheWarmUntil && std::isfinite(topWarm))
            nested.cacheWarmUntil = topWarm;
        if (nested.hasAny())
            return nested;
    }
    SessionUsage direct = decodeUsage(payload);
    if (direct.hasAny())
        return direct;
    if (std::isfinite(topWarm)) {
        SessionUsage warm;
        warm.cacheWarmUntil = topWarm;
        return warm;
    }
    return {};
}

SessionUsage mergeUsage(const SessionUsage &previous, const SessionUsage &next) {
    SessionUsage out = previous;
    if (next.total) out.total = next.total;
    if (next.input) out.input = next.input;
    if (next.output) out.output = next.output;
    if (next.contextUsed) out.contextUsed = next.contextUsed;
    if (next.contextMax) out.contextMax = next.contextMax;
    if (next.contextPercent) out.contextPercent = next.contextPercent;
    if (next.contextEstimated) out.contextEstimated = next.contextEstimated;
    if (next.costUsd) out.costUsd = next.costUsd;
    if (next.prompt) out.prompt = next.prompt;
    if (next.reasoning) out.reasoning = next.reasoning;
    if (next.calls) out.calls = next.calls;
    if (next.compressions) out.compressions = next.compressions;
    if (next.cacheHitPercent) out.cacheHitPercent = next.cacheHitPercent;
    if (next.tokensPerSecond) out.tokensPerSecond = next.tokensPerSecond;
    if (next.secondsPerCall) out.secondsPerCall = next.secondsPerCall;
    if (next.calls)
        out.cacheWarmUntil = next.cacheWarmUntil;
    else if (next.cacheWarmUntil)
        out.cacheWarmUntil = next.cacheWarmUntil;
    return out;
}

bool contextEstimate(const QJsonObject &answer, SessionUsage *usage) {
    SessionUsage decoded = decodeUsage(answer);
    if (!decoded.contextMax || *decoded.contextMax <= 0)
        return false;
    SessionUsage out;
    out.contextMax = decoded.contextMax;
    out.contextUsed = decoded.contextUsed;
    out.contextPercent = decoded.contextPercent;
    out.contextEstimated = decoded.contextEstimated ? decoded.contextEstimated : std::optional<bool>(true);
    if (usage)
        *usage = out;
    return true;
}

QVariantList chatRows(const SessionUsage &usage, const QString &price, qint64 nowMs) {
    QVariantList rows;
    auto add = [&](const QString &label, const QString &value, const QString &note, double bar = -1) {
        rows.append(QVariantMap{{"label", label}, {"value", value}, {"note", note}, {"bar", bar}});
    };
    if (usage.contextMax && *usage.contextMax > 0) {
        const qint64 max = *usage.contextMax;
        const qint64 used = qMin(usage.contextUsed.value_or(0), max);
        const double percentValue = usage.contextPercent.value_or(double(used) / double(max) * 100);
        const int shown = int(qRound(qMax(0.0, qMin(100.0, std::isfinite(percentValue) ? percentValue : 0.0))));
        QString note = QObject::tr("%1 of %2 · %3 left").arg(count(used), count(max), count(max - used));
        if (usage.compressions && *usage.compressions > 0)
            note += QObject::tr(" · compressed %1×").arg(*usage.compressions);
        add(QObject::tr("Context"), (usage.contextEstimated.value_or(false) ? QStringLiteral("~") : QString()) + QString::number(shown) + QLatin1Char('%'),
            note, double(shown) / 100.0);
    }
    if (usage.total && *usage.total > 0) {
        const qint64 sent = (usage.prompt && *usage.prompt > 0) ? *usage.prompt : usage.input.value_or(0);
        const qint64 output = usage.output.value_or(0);
        QStringList parts;
        if (sent > 0 || output > 0)
            parts << QObject::tr("%1 in · %2 out").arg(count(sent), count(output));
        if (usage.reasoning && *usage.reasoning > 0)
            parts << QObject::tr("%1 reasoning").arg(count(*usage.reasoning));
        add(QObject::tr("Tokens"), count(*usage.total), parts.join(QStringLiteral(" · ")));
    }
    if (usage.cacheHitPercent && usage.prompt && *usage.prompt > 0) {
        const double hit = *usage.cacheHitPercent;
        const int shown = int(qRound(hit));
        QStringList parts;
        parts << QObject::tr("~%1 from cache").arg(count(qint64(std::round(double(*usage.prompt) * hit / 100.0))));
        if (usage.input && *usage.input > 0)
            parts << QObject::tr("%1 new").arg(count(*usage.input));
        add(QObject::tr("Cache"), QString::number(shown) + QLatin1Char('%'), parts.join(QStringLiteral(" · ")), double(shown) / 100.0);
    }
    if (usage.cacheWarmUntil) {
        const double warm = *usage.cacheWarmUntil;
        const bool live = double(nowMs) / 1000.0 < warm;
        const QString value = live ? QObject::tr("Live · %1").arg(timeLeft(warm, nowMs)) : QObject::tr("Cold");
        const QString note = live ? QObject::tr("Warm until %1").arg(clock(QDateTime::fromMSecsSinceEpoch(qint64(warm * 1000), QTimeZone::utc()), nowMs))
                                  : QObject::tr("Next message re-processes the prompt");
        add(QObject::tr("Prompt Cache"), value, note);
    }
    if (usage.tokensPerSecond) {
        const double speed = *usage.tokensPerSecond;
        QStringList note;
        if (usage.secondsPerCall)
            note << QObject::tr("%1 s a call").arg(decimal(*usage.secondsPerCall, 1));
        if (usage.calls && *usage.calls > 0)
            note << (*usage.calls == 1 ? QObject::tr("1 call") : QObject::tr("%1 calls").arg(*usage.calls));
        add(QObject::tr("Speed"), QObject::tr("%1 tokens/s").arg(decimal(speed, speed < 10 ? 1 : 0)),
            note.join(QStringLiteral(" · ")));
    } else if (usage.calls && *usage.calls > 0) {
        add(QObject::tr("Calls"), QString::number(*usage.calls),
            usage.secondsPerCall ? QObject::tr("%1 s a call").arg(decimal(*usage.secondsPerCall, 1)) : QString());
    }
    if (usage.costUsd && *usage.costUsd > 0 && std::isfinite(*usage.costUsd)) {
        QStringList parts;
        if (!price.trimmed().isEmpty()) {
            if (price.trimmed() == QObject::tr("Included"))
                parts << QObject::tr("Included in your plan");
            else if (price.trimmed() == QObject::tr("Free"))
                parts << QObject::tr("Free model");
            else
                parts << QObject::tr("%1 per 1M").arg(price.trimmed());
        }
        add(QObject::tr("Cost"), cost(*usage.costUsd), parts.join(QStringLiteral(" · ")));
    }
    return rows;
}

QVariantList blocks(const QVariantList &catalog, const QString &currentProvider, qint64 nowMs) {
    QVariantList out;
    for (const QVariant &value : catalog) {
        const QVariantMap row = value.toMap();
        if (!row.value("authenticated", true).toBool())
            continue;
        const QString slug = row.value("slug").toString();
        const QString title = row.value("name").toString().isEmpty() ? slug : row.value("name").toString();
        const bool current = providerMatches(row, currentProvider);
        QStringList limitNotes;
        const QVariantMap limit = row.value("limit").toMap();
        if (!limit.isEmpty() && limit.contains("scope")) {
            const QDateTime resets = parseDate(limit.value("resets_at"));
            if (!passed(resets, nowMs)) {
                const QString when = resets.isValid() && resets.toMSecsSinceEpoch() > nowMs
                                         ? QObject::tr(" · back %1").arg(until(resets, nowMs)) : QString();
                if (limit.value("scope").toString() == QLatin1String("account")) {
                    limitNotes << QObject::tr("Rate limited%1").arg(when);
                } else {
                    const int models = limit.value("models").toMap().size();
                    limitNotes << (models == 1 ? QObject::tr("1 model rate limited%1").arg(when)
                                               : QObject::tr("%1 models rate limited%2").arg(models).arg(when));
                }
            }
        }
        const QVariantMap plan = row.value("planUsage").toMap();
        const QVariantMap usage = row.value("usage").toMap();
        auto appendBlock = [&](const QVariantMap &block) { out.append(block); };
        if (!plan.isEmpty()) {
            QStringList notes = limitNotes;
            const QString paused = plan.value("paused_reason").toString();
            if (!paused.isEmpty())
                notes << paused;
            QVariantList gauges;
            const QVariantList planGauges = plan.value("gauges").toList();
            for (int i = 0; i < planGauges.size(); ++i) {
                const QVariantMap g = planGauges.at(i).toMap();
                const double left = g.value("left_fraction").toDouble();
                const QVariant resetValue = g.value("resets_at_ms");
                const bool hasResets = resetValue.isValid() && !resetValue.isNull() && resetValue.toDouble() > 0;
                const QDateTime resets = hasResets ? QDateTime::fromMSecsSinceEpoch(qint64(resetValue.toDouble()), QTimeZone::utc()) : QDateTime();
                gauges.append(makeGauge(QStringLiteral("%1.plan.%2").arg(slug).arg(i), planWord(g), left, resets, hasResets, nowMs));
            }
            appendBlock({{"id", slug + QStringLiteral(".plan")}, {"provider", slug}, {"title", title},
                         {"account", plan.value("plan").toString()}, {"current", current},
                         {"gauges", gauges}, {"notes", notes}});
        } else if (usage.contains("accounts") && !usage.value("accounts").toList().isEmpty()) {
            const QVariantList accounts = usage.value("accounts").toList();
            for (int i = 0; i < accounts.size(); ++i) {
                const QVariantMap account = accounts.at(i).toMap();
                QStringList notes;
                if (i == 0)
                    notes = limitNotes;
                const QString state = account.value("state").toString();
                const QVariantList windows = windowsOf(account);
                const QDateTime resets = parseDate(account.value("resets_at"));
                if (state == QLatin1String("unavailable"))
                    notes << QObject::tr("Signed out");
                else if (state == QLatin1String("unknown") && windows.isEmpty())
                    notes << QObject::tr("Not reported yet");
                else if (state == QLatin1String("limited") && windows.isEmpty() && passed(resets, nowMs))
                    notes << QObject::tr("Refilled");
                else if (state == QLatin1String("limited") && windows.isEmpty()) {
                    const QString when = resets.isValid() && resets.toMSecsSinceEpoch() > nowMs
                                             ? QObject::tr(" · resets %1").arg(until(resets, nowMs)) : QString();
                    notes << QObject::tr("Used up%1").arg(when);
                }
                const QString label = account.value("label").toString().trimmed();
                const QString id = slug + QLatin1Char('.') + account.value("id").toString();
                QVariantList gauges;
                for (int w = 0; w < windows.size(); ++w) {
                    const QVariantMap window = windows.at(w).toMap();
                    const QDateTime windowReset = parseDate(window.value("resets_at"));
                    gauges.append(makeGauge(QStringLiteral("%1.%2").arg(id).arg(w), window.value("label").toString(),
                                           1.0 - window.value("used_percent").toDouble() / 100.0, windowReset,
                                           windowReset.isValid(), nowMs));
                }
                appendBlock({{"id", id}, {"provider", slug}, {"title", title},
                             {"account", label.isEmpty() ? QObject::tr("Account %1").arg(i + 1) : label},
                             {"current", current}, {"gauges", gauges}, {"notes", notes}});
            }
        } else if (!windowsOf(usage).isEmpty()) {
            QVariantList gauges;
            const QVariantList windows = windowsOf(usage);
            for (int w = 0; w < windows.size(); ++w) {
                const QVariantMap window = windows.at(w).toMap();
                const QDateTime windowReset = parseDate(window.value("resets_at"));
                gauges.append(makeGauge(QStringLiteral("%1.%2").arg(slug).arg(w), window.value("label").toString(),
                                       1.0 - window.value("used_percent").toDouble() / 100.0, windowReset,
                                       windowReset.isValid(), nowMs));
            }
            appendBlock({{"id", slug}, {"provider", slug}, {"title", title}, {"account", QString()},
                         {"current", current}, {"gauges", gauges}, {"notes", limitNotes}});
        } else if (!limitNotes.isEmpty()) {
            appendBlock({{"id", slug}, {"provider", slug}, {"title", title}, {"account", QString()},
                         {"current", current}, {"gauges", QVariantList()}, {"notes", limitNotes}});
        }
    }
    QVariantList first;
    QVariantList rest;
    for (const QVariant &value : out) {
        const QVariantMap block = value.toMap();
        if (block.value("current").toBool())
            first.append(block);
        else
            rest.append(block);
    }
    return first + rest;
}

QVariantMap headline(const QVariantList &catalog, const QString &currentProvider, qint64 nowMs) {
    const QVariantList all = blocks(catalog, currentProvider, nowMs);
    QVariantMap best;
    double lowest = 2.0;
    for (const QVariant &value : all) {
        const QVariantMap block = value.toMap();
        if (!block.value("current").toBool())
            continue;
        for (const QVariant &g : block.value("gauges").toList()) {
            const QVariantMap gauge = g.toMap();
            const double left = gauge.value("left").toDouble();
            if (left < lowest) {
                lowest = left;
                best = {{"block", block}, {"gauge", gauge}};
            }
        }
    }
    return best;
}

QString menuSubtitle(const QVariantList &catalog, const QString &provider, qint64 nowMs) {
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
    const QVariantMap limit = row.value("limit").toMap();
    if (!limit.isEmpty() && limit.value("scope").toString() == QLatin1String("account")) {
        const QDateTime resets = parseDate(limit.value("resets_at"));
        if (resets.isValid() && !passed(resets, nowMs)) {
            return QObject::tr("Rate limited") + QObject::tr(" · back %1").arg(until(resets, nowMs));
        }
    }
    const QVariantList one{row};
    const QVariantList found = blocks(one, provider, nowMs);
    const QVariantMap block = found.isEmpty() ? QVariantMap() : found.first().toMap();
    QVariantMap tightest;
    double lowest = 2.0;
    for (const QVariant &g : block.value("gauges").toList()) {
        const QVariantMap gauge = g.toMap();
        if (gauge.value("left").toDouble() < lowest) {
            lowest = gauge.value("left").toDouble();
            tightest = gauge;
        }
    }
    if (tightest.isEmpty())
        return {};
    return QStringLiteral("%1 · %2").arg(tightest.value("title").toString(), tightest.value("leftText").toString());
}

bool worthAskingAgain(const QVariantList &catalog) {
    for (const QVariant &value : catalog) {
        const QVariantMap row = value.toMap();
        if (!row.value("authenticated", true).toBool() || row.value("models").toStringList().isEmpty())
            continue;
        if (row.value("usage").toMap().contains("accounts")) {
            for (const QVariant &a : row.value("usage").toMap().value("accounts").toList()) {
                const QVariantMap account = a.toMap();
                if (account.value("state").toString() == QLatin1String("unknown")
                    && account.value("windows").toList().isEmpty())
                    return true;
            }
            continue;
        }
        if (!row.contains("usage") && !row.value("planUsage").toMap().size())
            return true;
    }
    return false;
}

QVariantMap reportedBalances(const QString &text) {
    QVariantMap out;
    QString provider;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        QString line = raw;
        line.remove(QStringLiteral("**"));
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("📈"))) {
            provider.clear();
            continue;
        }
        if (line.startsWith(QLatin1String("Provider: "))) {
            provider = line.mid(10).section(QLatin1Char(' '), 0, 0).toLower();
            continue;
        }
        if (provider.isEmpty() || out.contains(provider))
            continue;
        const QString label = provider == QLatin1String("nous") ? QStringLiteral("Total usable:") : QStringLiteral("Credits balance:");
        if (!line.startsWith(label))
            continue;
        const QString value = line.mid(label.size()).trimmed();
        if (provider != QLatin1String("nous") && value == QLatin1String("unlimited")) {
            out.insert(provider, QVariantMap{{"kind", "unlimited"}});
        } else {
            const QString amount = dollars(value);
            if (!amount.isEmpty())
                out.insert(provider, QVariantMap{{"kind", "amount"}, {"amount", amount}});
        }
    }
    return out;
}

QStringList creditLines(const QJsonObject &answer) {
    QJsonArray lines = answer.value("credits_lines").toArray();
    if (lines.isEmpty())
        lines = answer.value("usage").toObject().value("credits_lines").toArray();
    QStringList out;
    for (const QJsonValue &value : lines) {
        const QString line = value.toString().trimmed();
        bool alnum = false;
        for (const QChar c : line)
            if (c.isLetterOrNumber()) {
                alnum = true;
                break;
            }
        if (alnum)
            out << line;
    }
    return out;
}

QVariantMap nousBalance(const QJsonObject &state) {
    if (state.value("free_tier_account").toBool())
        return {{"kind", "unavailable"}};
    if (state.value("logged_in").toBool()) {
        const QJsonObject usage = state.value("usage").toObject();
        const QString totalText = usage.value("available").toBool() ? usage.value("total_spendable_display").toString() : QString();
        QString amount = dollars(totalText);
        if (amount.isEmpty())
            amount = dollars(state.value("balance_display").toString());
        if (amount.isEmpty()) {
            const QString usd = state.value("balance_usd").toString();
            if (!usd.isEmpty())
                amount = dollars(QStringLiteral("$") + usd);
        }
        if (!amount.isEmpty())
            return {{"kind", "amount"}, {"amount", amount}};
    }
    const QString error = state.value("error").toString().trimmed();
    if (!error.isEmpty())
        return {{"kind", "failed"}, {"why", error}};
    return {{"kind", "unavailable"}};
}

bool balanceInItsOwnChat(const QString &slug) {
    return slug == QLatin1String("openrouter") || slug == QLatin1String("openai-codex");
}

QString balanceFooter() {
    return QObject::tr("Balances as Hermes reports them. A provider paid by API key may not report one.");
}

QString balanceElsewhereNote() {
    return QObject::tr("Shows in a chat that uses it");
}

QString balanceNotStartedNote() {
    return QObject::tr("Shows once this chat has started");
}

QVariantList balanceRows(const QVariantList &catalog, const QVariantList &blocks_, const QString &currentProvider,
                         const BalanceRead &report, const BillingRead &billing, bool offline) {
    QSet<QString> shown;
    for (const QVariant &value : blocks_)
        shown.insert(value.toMap().value("provider").toString());
    QSet<QString> seen;
    const auto ordered = [&]() {
        QVariantList first;
        QVariantList rest;
        for (const QVariant &value : catalog) {
            const QVariantMap row = value.toMap();
            if (providerMatches(row, currentProvider))
                first.append(value);
            else
                rest.append(value);
        }
        return first + rest;
    }();
    QVariantList out;
    for (const QVariant &value : ordered) {
        const QVariantMap row = value.toMap();
        const QString title = row.value("name").toString().isEmpty() ? row.value("slug").toString() : row.value("name").toString();
        const QString slug = row.value("slug").toString();
        if (!row.value("authenticated", true).toBool() || shown.contains(slug) || row.value("models").toStringList().isEmpty()
            || seen.contains(title))
            continue;
        seen.insert(title);
        const bool current = providerMatches(row, currentProvider);
        const bool notStarted = report.state == ReadState::NotAsked && !offline;
        QVariantList reads;
        if (report.state == ReadState::Done && report.figures.contains(slug))
            reads.append(report.figures.value(slug));
        else if ((current && balanceInItsOwnChat(slug)) || slug == QLatin1String("nous"))
            reads.append(waiting(report.state, report.error, offline));
        QVariantMap billed;
        if (slug == QLatin1String("nous") && billing.state != ReadState::NotAsked) {
            if (billing.state == ReadState::Done)
                billed = billing.balance;
            else
                billed = waiting(billing.state, billing.error, offline);
            reads.append(billed);
        }
        QVariantMap balance;
        int bestRank = -1;
        for (const QVariant &r : reads) {
            const QVariantMap candidate = r.toMap();
            const int rankValue = rank(candidate.value("kind").toString());
            if (rankValue > bestRank) {
                bestRank = rankValue;
                balance = candidate;
            }
        }
        if (balance.isEmpty())
            balance = {{"kind", "unavailable"}};
        const QString kind = balance.value("kind").toString();
        QString note;
        if (kind == QLatin1String("failed"))
            note = balance.value("why").toString();
        else if (kind == QLatin1String("unavailable") && !current && balanceInItsOwnChat(slug))
            note = balanceElsewhereNote();
        else if (kind == QLatin1String("unavailable") && notStarted
                 && ((current && balanceInItsOwnChat(slug)) || (slug == QLatin1String("nous") && billed.isEmpty())))
            note = balanceNotStartedNote();
        out.append(QVariantMap{{"provider", slug},
                               {"title", title},
                               {"label", current ? title + QStringLiteral(" · ") + QObject::tr("This Chat") : title},
                               {"current", current},
                               {"balanceKind", kind},
                               {"value", valueText(balance)},
                               {"note", note},
                               {"quiet", kind == QLatin1String("unavailable") && note != balanceNotStartedNote()}});
    }
    return out;
}

} // namespace UsageLimits
