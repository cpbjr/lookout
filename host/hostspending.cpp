// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QMap>
#include <QSqlQuery>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>
#include <QVariant>
#include <cmath>

// Spending for Bots on this computer (docs/own-bots.md, step 4c), as HQ 2's host keeps it: every model request is
// counted, with its tokens and what it cost, and a daily or monthly limit, per Bot or for all, stops the next request
// once it is reached. Nothing of the chat is kept here: no words, files or tool arguments.

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostSpending)
};
const QString Gone = QStringLiteral("#gone"); // a deleted Bot's spending: it counts for all, never for a new namesake

bool valid(double n) { return std::isfinite(n) && n >= 0; }

// "" is all Bots: never a null string, which SQLite would keep as NULL.
QVariant who(const QString &bot) { return QVariant(bot.isNull() ? QStringLiteral("") : bot); }

qint64 startOf(const QDate &day) { return QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch(); }

double estimate(const HostStore::Price &p, qint64 input, qint64 cached, qint64 output) {
    return ((input - cached) * p.input + output * p.output + cached * (p.cached >= 0 ? p.cached : p.input)) / 1e6;
}

QJsonValue orNull(double n) { return n < 0 ? QJsonValue() : QJsonValue(n); }

} // namespace

QString HostStore::modelId(const QString &provider, const QString &model) {
    return provider + u'/' + (model.trimmed().isEmpty() ? QStringLiteral("default") : model.trimmed());
}

qint64 HostStore::openSpend(const QString &bot, const QString &chat, const QString &model, qint64 atMs, bool guarded) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT INTO spend (at, bot, chat, model, source, guarded) VALUES (?, ?, ?, ?, 'pending', ?)"));
    for (const QVariant &v : {QVariant(atMs), who(bot), QVariant(chat), QVariant(model), QVariant(guarded ? 1 : 0)})
        q.addBindValue(v);
    return q.exec() ? q.lastInsertId().toLongLong() : 0;
}

void HostStore::settleSpend(qint64 id, qint64 input, qint64 cached, qint64 output, double cost, bool partial) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT model FROM spend WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return;
    input = qMax<qint64>(0, input);
    output = qMax<qint64>(0, output);
    cached = qBound<qint64>(0, cached, input);
    const auto rate = price(q.value(0).toString());
    QVariant charge;
    QString source = QStringLiteral("unknown");
    if (valid(cost)) {
        charge = cost;
        source = QStringLiteral("reported");
    } else if (rate && input + output > 0) {
        charge = estimate(*rate, input, cached, output);
        source = QStringLiteral("estimated");
    }
    if (partial)
        source.prepend(QStringLiteral("partial-"));
    q.prepare(QStringLiteral("UPDATE spend SET input = ?, cached = ?, output = ?, cost = ?, source = ? WHERE id = ?"));
    for (const QVariant &v : {QVariant(input), QVariant(cached), QVariant(output), charge, QVariant(source), QVariant(id)})
        q.addBindValue(v);
    q.exec();
}

void HostStore::dropSpend(qint64 id) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM spend WHERE id = ?"));
    q.addBindValue(id);
    q.exec();
}

void HostStore::unknownSpend(qint64 id) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE spend SET source = 'unknown' WHERE id = ? AND source = 'pending'"));
    q.addBindValue(id);
    q.exec();
}

std::optional<HostStore::Price> HostStore::price(const QString &model) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT input, output, cached FROM prices WHERE model = ?"));
    q.addBindValue(model);
    if (!q.exec() || !q.next())
        return std::nullopt;
    return Price{q.value(0).toDouble(), q.value(1).toDouble(), q.value(2).isNull() ? -1.0 : q.value(2).toDouble()};
}

std::pair<double, double> HostStore::limits(const QString &bot) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT daily, monthly FROM limits WHERE bot = ?"));
    q.addBindValue(who(bot));
    if (!q.exec() || !q.next())
        return {-1, -1};
    return {q.value(0).isNull() ? -1.0 : q.value(0).toDouble(), q.value(1).isNull() ? -1.0 : q.value(1).toDouble()};
}

HostStore::Budget HostStore::budget(const QString &bot, qint64 nowMs, const QSet<qint64> &pending) const {
    const QDate day = QDateTime::fromMSecsSinceEpoch(nowMs).date();
    const qint64 month = startOf(QDate(day.year(), day.month(), 1)), today = startOf(day);
    Budget b;
    std::tie(b.daily, b.monthly) = limits(bot);
    const qint64 from = b.monthly >= 0 ? month : today;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT TOTAL(cost), TOTAL(CASE WHEN at >= ? THEN cost END), "
                             "MAX(CASE WHEN guarded = 1 AND (source IN ('unknown', 'pending') OR source LIKE 'partial-%') AND at >= ? THEN id END) "
                             "FROM spend WHERE at >= ? AND (? = '' OR bot = ?)"));
    for (const QVariant &v : {QVariant(today), QVariant(from), QVariant(month), who(bot), who(bot)})
        q.addBindValue(v);
    if (q.exec() && q.next()) {
        b.month = q.value(0).toDouble();
        b.today = q.value(1).toDouble();
        const qint64 review = q.value(2).toLongLong();
        if ((b.daily >= 0 || b.monthly >= 0) && review && !pending.contains(review))
            b.review = review;
    }
    return b;
}

int HostStore::spendRevision() const {
    QSqlQuery q(db());
    return q.exec(QStringLiteral("SELECT revision FROM spend_meta")) && q.next() ? q.value(0).toInt() : 0;
}

QJsonObject HostStore::spendReport(const QString &bot, qint64 sinceMs, const QSet<qint64> &pending) const {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto budgetJson = [&](const QString &who) {
        const Budget b = budget(who, now, pending);
        QJsonObject out{{"bot", who}, {"today", b.today}, {"month", b.month}, {"daily", orNull(b.daily)}, {"monthly", orNull(b.monthly)}};
        if (b.review)
            out.insert("review", b.review);
        return out;
    };
    QMap<QString, QJsonObject> models;
    double reported = 0, estimated = 0;
    qint64 input = 0, output = 0, unknown = 0;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT model, TOTAL(input), TOTAL(output), "
                             "TOTAL(CASE WHEN source IN ('reported', 'partial-reported') THEN cost END), "
                             "TOTAL(CASE WHEN source IN ('estimated', 'partial-estimated') THEN cost END), "
                             "COUNT(CASE WHEN cost IS NULL OR source LIKE 'partial-%' THEN 1 END), COUNT(*) "
                             "FROM spend WHERE at >= ? AND (? = '' OR bot = ?) GROUP BY model"));
    for (const QVariant &v : {QVariant(sinceMs), who(bot), who(bot)})
        q.addBindValue(v);
    if (q.exec())
        while (q.next()) {
            const QJsonObject row{{"model", q.value(0).toString()}, {"input", q.value(1).toLongLong()}, {"output", q.value(2).toLongLong()},
                                  {"reported", q.value(3).toDouble()}, {"estimated", q.value(4).toDouble()},
                                  {"unknown", q.value(5).toLongLong()}, {"requests", q.value(6).toLongLong()}};
            models.insert(row.value("model").toString(), row);
            input += q.value(1).toLongLong();
            output += q.value(2).toLongLong();
            reported += q.value(3).toDouble();
            estimated += q.value(4).toDouble();
            unknown += q.value(5).toLongLong();
        }
    // Every Bot's model, so a price can be set before the first request.
    const auto include = [&](const QString &model) {
        if (!models.contains(model))
            models.insert(model, QJsonObject{{"model", model}, {"input", 0}, {"output", 0}, {"reported", 0}, {"estimated", 0},
                                             {"unknown", 0}, {"requests", 0}});
    };
    for (const Bot &b : bots())
        include(modelId(b.provider, b.model));
    QSqlQuery p(db());
    if (p.exec(QStringLiteral("SELECT model, input, output, cached FROM prices")))
        while (p.next()) {
            include(p.value(0).toString());
            QJsonObject price{{"input", p.value(1).toDouble()}, {"output", p.value(2).toDouble()}};
            if (!p.value(3).isNull())
                price.insert("cached", p.value(3).toDouble());
            models[p.value(0).toString()].insert("price", price);
        }
    QJsonArray rows;
    for (const QJsonObject &row : std::as_const(models))
        rows << row;
    QJsonObject out{{"revision", spendRevision()}, {"scope", budgetJson(bot)}, {"models", rows}, {"input", input}, {"output", output},
                    {"reported", reported}, {"estimated", estimated}, {"unknown", unknown}};
    if (!bot.isEmpty()) {
        const QJsonObject shared = budgetJson(QString());
        if (!shared.value("daily").isNull() || !shared.value("monthly").isNull())
            out.insert("shared", shared);
    }
    return out;
}

bool HostStore::setPrice(const QString &model, const std::optional<Price> &price) {
    QSqlDatabase d = db();
    d.transaction();
    QSqlQuery q(d);
    if (!price) {
        q.prepare(QStringLiteral("DELETE FROM prices WHERE model = ?"));
        q.addBindValue(model);
        q.exec();
    } else {
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO prices (model, input, output, cached) VALUES (?, ?, ?, ?)"));
        for (const QVariant &v : {QVariant(model), QVariant(price->input), QVariant(price->output),
                                  price->cached >= 0 ? QVariant(price->cached) : QVariant()})
            q.addBindValue(v);
        if (!q.exec()) {
            d.rollback();
            return false;
        }
        // A price fills the requests nobody could price, once; charges and earlier estimates stay as they were.
        QList<std::tuple<qint64, qint64, qint64, qint64>> gaps;
        q.prepare(QStringLiteral("SELECT id, input, cached, output FROM spend WHERE model = ? AND source = 'unknown' AND input + output > 0"));
        q.addBindValue(model);
        if (q.exec())
            while (q.next())
                gaps.append({q.value(0).toLongLong(), q.value(1).toLongLong(), q.value(2).toLongLong(), q.value(3).toLongLong()});
        for (const auto &[id, input, cached, output] : std::as_const(gaps)) {
            q.prepare(QStringLiteral("UPDATE spend SET cost = ?, source = 'estimated' WHERE id = ?"));
            q.addBindValue(estimate(*price, input, cached, output));
            q.addBindValue(id);
            q.exec();
        }
    }
    q.exec(QStringLiteral("UPDATE spend_meta SET revision = revision + 1"));
    return d.commit();
}

bool HostStore::setLimits(const QString &bot, double daily, double monthly) {
    QSqlQuery q(db());
    if (daily < 0 && monthly < 0) {
        q.prepare(QStringLiteral("DELETE FROM limits WHERE bot = ?"));
        q.addBindValue(who(bot));
    } else {
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO limits (bot, daily, monthly) VALUES (?, ?, ?)"));
        for (const QVariant &v : {who(bot), daily >= 0 ? QVariant(daily) : QVariant(), monthly >= 0 ? QVariant(monthly) : QVariant()})
            q.addBindValue(v);
    }
    if (!q.exec())
        return false;
    return q.exec(QStringLiteral("UPDATE spend_meta SET revision = revision + 1"));
}

bool HostStore::reviewSpend(const QString &bot, qint64 through) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE spend SET guarded = 0 WHERE (source IN ('unknown', 'pending') OR source LIKE 'partial-%') "
                             "AND id <= ? AND (? = '' OR bot = ?)"));
    for (const QVariant &v : {QVariant(through), who(bot), who(bot)})
        q.addBindValue(v);
    return q.exec() && q.exec(QStringLiteral("UPDATE spend_meta SET revision = revision + 1"));
}

QJsonObject HostStore::analytics(int days, qint64 nowMs) const {
    const QDate last = QDateTime::fromMSecsSinceEpoch(nowMs).date();
    const qint64 since = startOf(last.addDays(1 - days));
    struct Sum {
        qint64 input = 0, output = 0;
        double cost = 0;
        QSet<QString> chats;
    };
    QMap<QString, Sum> byDay, byModel;
    Sum total;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT at, model, input, output, cost, chat FROM spend WHERE at >= ?"));
    q.addBindValue(since);
    if (q.exec())
        while (q.next()) {
            const QString day = QDateTime::fromMSecsSinceEpoch(q.value(0).toLongLong()).date().toString(Qt::ISODate);
            for (Sum *s : {&byDay[day], &byModel[q.value(1).toString()], &total}) {
                s->input += q.value(2).toLongLong();
                s->output += q.value(3).toLongLong();
                s->cost += q.value(4).toDouble();
                if (!q.value(5).toString().isEmpty())
                    s->chats.insert(q.value(5).toString());
            }
        }
    QJsonArray daily, models;
    for (auto it = byDay.cbegin(); it != byDay.cend(); ++it)
        daily << QJsonObject{{"day", it.key()}, {"input_tokens", it->input}, {"output_tokens", it->output}, {"sessions", it->chats.size()},
                             {"estimated_cost", it->cost}};
    for (auto it = byModel.cbegin(); it != byModel.cend(); ++it)
        models << QJsonObject{{"model", it.key()}, {"input_tokens", it->input}, {"output_tokens", it->output}, {"sessions", it->chats.size()},
                              {"estimated_cost", it->cost}};
    return {{"period_days", days}, {"daily", daily}, {"by_model", models},
            {"totals", QJsonObject{{"total_input", total.input}, {"total_output", total.output}, {"total_tokens", total.input + total.output},
                                   {"total_estimated_cost", total.cost}, {"total_sessions", total.chats.size()}}}};
}

// --- the host ---------------------------------------------------------------------------------------------------

std::optional<QString> HostServer::admitSpend(const QString &bot, const QString &chat, const QString &model, qint64 *id, bool *wait) {
    *id = 0;
    *wait = false;
    const auto [sharedDaily, sharedMonthly] = m_store.limits(QString());
    const auto [ownDaily, ownMonthly] = m_store.limits(bot);
    const bool shared = sharedDaily >= 0 || sharedMonthly >= 0, own = ownDaily >= 0 || ownMonthly >= 0;
    // No two requests spend the last of a limit together: under a limit, one waits for the other to be counted.
    QSet<qint64> pending;
    for (auto it = m_pendingSpend.cbegin(); it != m_pendingSpend.cend(); ++it) {
        pending.insert(it.key());
        if ((shared && !m_pendingSpend.isEmpty()) || (own && it.value() == bot)) {
            *wait = true;
            return std::nullopt;
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto check = [&](const QString &who) -> std::optional<QString> {
        const HostStore::Budget b = m_store.budget(who, now, pending);
        if (b.daily < 0 && b.monthly < 0)
            return std::nullopt;
        if (b.review)
            return Words::tr("A provider didn't say what a request cost. Look at Spending in Bots on This Computer before going on.");
        if (b.daily >= 0 && b.today >= b.daily)
            return who.isEmpty() ? Words::tr("Your Bots reached their shared daily spending limit.") : Words::tr("This Bot reached its daily spending limit.");
        if (b.monthly >= 0 && b.month >= b.monthly)
            return who.isEmpty() ? Words::tr("Your Bots reached their shared monthly spending limit.")
                                 : Words::tr("This Bot reached its monthly spending limit.");
        return std::nullopt;
    };
    if (auto no = check(QString()))
        return no;
    if (auto no = check(bot))
        return no;
    if ((shared || own) && !m_store.price(model))
        return Words::tr("Set this model's prices in Spending, in Bots on This Computer, before using it with a spending limit.");
    *id = m_store.openSpend(bot, chat, model, now, shared || own);
    if (*id)
        m_pendingSpend.insert(*id, bot);
    return std::nullopt;
}

void HostServer::endSpend(qint64 id, const ModelRun::Usage &usage, double cost, SpendEnd how) {
    if (!id || !m_pendingSpend.remove(id))
        return;
    if (how == SpendEnd::Refused && !usage.known())
        m_store.dropSpend(id);
    else if (how == SpendEnd::Stopped && !usage.known())
        m_store.unknownSpend(id);
    else
        m_store.settleSpend(id, usage.input, usage.cached, usage.output, cost, how != SpendEnd::Done);
}

void HostServer::spendingHttp(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query, const QJsonObject &json) {
    if (path == u"/api/analytics/usage") {
        if (method != "GET")
            return respond(socket, 405, {{"detail", "Method not allowed"}});
        const int days = qBound(1, query.queryItemValue(QStringLiteral("days")).toInt(), 366);
        return respond(socket, 200, m_store.analytics(query.hasQueryItem(QStringLiteral("days")) ? days : 30, QDateTime::currentMSecsSinceEpoch()));
    }
    QSet<qint64> pending;
    for (auto it = m_pendingSpend.cbegin(); it != m_pendingSpend.cend(); ++it)
        pending.insert(it.key());
    const QString bot = (method == "GET" ? query.queryItemValue(QStringLiteral("bot")) : json.value("bot").toString()).trimmed();
    if (!bot.isEmpty() && !m_store.bot(bot))
        return respond(socket, 404, {{"detail", Words::tr("This Bot is gone.")}});
    if (method == "GET") {
        const int days = qBound(1, query.queryItemValue(QStringLiteral("days")).toInt(), 366);
        const QDate first = QDate::currentDate().addDays(1 - (query.hasQueryItem(QStringLiteral("days")) ? days : 30));
        return respond(socket, 200, m_store.spendReport(bot, startOf(first), pending));
    }
    if (method != "PUT")
        return respond(socket, 405, {{"detail", "Method not allowed"}});
    // A form opened before another change never overwrites it.
    if (json.value("revision").toInt() != m_store.spendRevision())
        return respond(socket, 409, {{"detail", Words::tr("Spending settings changed meanwhile. Look again and try again.")}});
    const QString kind = json.value("kind").toString();
    const auto amount = [](const QJsonValue &v, double *out) {
        if (v.isNull() || v.isUndefined()) {
            *out = -1;
            return true;
        }
        *out = v.toDouble(-1);
        return v.isDouble() && valid(*out) && *out <= 1e6;
    };
    const QString invalid = Words::tr("Check the model, prices and spending limits.");
    if (kind == u"price") {
        const QString model = json.value("model").toString();
        if (model.isEmpty() || model.size() > 400 || !model.contains(u'/'))
            return respond(socket, 400, {{"detail", invalid}});
        if (json.value("price").isNull())
            return respond(socket, 200, {{"ok", m_store.setPrice(model, std::nullopt)}});
        const QJsonObject p = json.value("price").toObject();
        HostStore::Price price;
        if (!amount(p.value("input"), &price.input) || !amount(p.value("output"), &price.output) || !amount(p.value("cached"), &price.cached)
            || price.input < 0 || price.output < 0)
            return respond(socket, 400, {{"detail", invalid}});
        return respond(socket, 200, {{"ok", m_store.setPrice(model, price)}});
    }
    if (kind == u"limits") {
        double daily, monthly;
        if (!amount(json.value("daily"), &daily) || !amount(json.value("monthly"), &monthly) || (daily >= 0 && daily < 0.01)
            || (monthly >= 0 && monthly < 0.01))
            return respond(socket, 400, {{"detail", invalid}});
        return respond(socket, 200, {{"ok", m_store.setLimits(bot, daily, monthly)}});
    }
    if (kind == u"review") {
        const qint64 through = json.value("through").toInteger();
        if (!through || m_store.budget(bot, QDateTime::currentMSecsSinceEpoch(), pending).review != through)
            return respond(socket, 409, {{"detail", Words::tr("Spending settings changed meanwhile. Look again and try again.")}});
        return respond(socket, 200, {{"ok", m_store.reviewSpend(bot, through)}});
    }
    respond(socket, 400, {{"detail", invalid}});
}
