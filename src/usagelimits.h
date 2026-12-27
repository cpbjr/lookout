// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariantList>
#include <QVariantMap>
#include <optional>

// ⋯ › Usage & Limits (HQ's spec 1x-menus, §2.1 and §4.8, UsageLimits.swift): what is left on each signed-in plan from
// model.options' usage, plan_usage and limit fields, each pay-as-you-go login's balance where Hermes reports one
// (/usage, billing.state), the chat's own tokens and cost (session.usage), and the gateway's /usage report.
namespace UsageLimits {

QString percent(double fraction);
// "in 6d 3h", "in 2h 14m", "in 5m", "soon" (under a minute or past).
QString until(const QDateTime &resetsAt, qint64 nowMs);
// "4m", "1h 5m", "2h", "<1m" left on a prompt cache.
QString timeLeft(double warmUntil, qint64 nowMs);
// "Updated just now", "Updated 4 min ago", "Updated 10:00 AM", with "Offline · " first while offline.
QString freshness(const QDateTime &updatedAt, bool offline, qint64 nowMs);
// "4:10 PM" today, "Tue 1:00 PM" within seven days, "Nov 5" further off.
QString clock(const QDateTime &date, qint64 nowMs);
// Below 1,000 as is; then K/M/B/T with one decimal ("15.4K", "1.5M"), capped at "999T+".
QString count(qint64 value);
// "$0.34"; four decimals below a cent ("$0.0042").
QString cost(double value);
QString decimal(double value, int places);
// "$12.34", "$1,234.50", "$7"; a Python debt "$-1.23" turned round to "-$1.23"; anything else is no amount.
QString dollars(const QString &text);

// What session.usage / message.complete / session.info reports for this chat.
struct SessionUsage {
    std::optional<qint64> total, input, output, contextUsed, contextMax, prompt, reasoning, calls, compressions;
    std::optional<double> contextPercent, costUsd, cacheHitPercent, tokensPerSecond, secondsPerCall, cacheWarmUntil;
    std::optional<bool> contextEstimated;
    bool hasAny() const;
    bool same(const SessionUsage &other) const;
};

SessionUsage parseUsage(const QJsonObject &payload);
// Partial ticks (no calls) keep a known cacheWarmUntil; complete payloads replace or clear it.
SessionUsage mergeUsage(const SessionUsage &previous, const SessionUsage &next);
// session.context_breakdown's answer as usage with only the context fields; false without a context_max.
bool contextEstimate(const QJsonObject &answer, SessionUsage *usage);
// The chat's rows: Context, Tokens, Cache, Prompt Cache, Speed/Calls and Cost, each only when the gateway sent it.
QVariantList chatRows(const SessionUsage &usage, const QString &price, qint64 nowMs);

// Every signed-in provider that reports a plan, a window or a limit; the chat's provider first.
// Each block: {id, provider, title, account, current, gauges: [{id, title, left, leftText, reset, resetsAtMs,
// elapsed, low, warning, paceText}], notes: [...]}.
QVariantList blocks(const QVariantList &catalog, const QString &currentProvider, qint64 nowMs);
// The chat's provider's tightest allowance: {block, gauge}, or {} when it has none.
QVariantMap headline(const QVariantList &catalog, const QString &currentProvider, qint64 nowMs);
// "Weekly · 86% left", "Rate limited · back in 2h", or "".
QString menuSubtitle(const QVariantList &catalog, const QString &provider, qint64 nowMs);
bool worthAskingAgain(const QVariantList &catalog);

// Hermes' /usage output: the chat provider's "Credits balance: $12.34" / "unlimited" under "Provider: <slug>" and
// Nous's "Total usable: $7.50". Each figure: {kind: "amount"|"unlimited", amount?}.
QVariantMap reportedBalances(const QString &text);
QStringList creditLines(const QJsonObject &answer);
// billing.state -> {kind: "amount"|"unlimited"|"unavailable"|"failed", amount?, why?}.
QVariantMap nousBalance(const QJsonObject &state);

enum class ReadState { NotAsked, Pending, Done, Failed };
struct BalanceRead {
    ReadState state = ReadState::NotAsked;
    QString error;
    QVariantMap figures; // provider -> figure
};
struct BillingRead {
    ReadState state = ReadState::NotAsked;
    QString error;
    QVariantMap balance; // nousBalance's shape
};
// Pay-as-you-go rows for providers with no plan/window/limit, the chat's first: {provider, title, label, current,
// balanceKind, value, note, quiet}.
QVariantList balanceRows(const QVariantList &catalog, const QVariantList &blocks, const QString &currentProvider,
                         const BalanceRead &report, const BillingRead &billing, bool offline);
QString balanceFooter();
QString balanceElsewhereNote();
QString balanceNotStartedNote();
bool balanceInItsOwnChat(const QString &slug);

} // namespace UsageLimits
