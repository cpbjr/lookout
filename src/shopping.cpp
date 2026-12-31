// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "shopping.h"

#include <QDateTime>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

namespace Shopping {

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Shopping)
};

constexpr int MaxProducts = 12, MaxImages = 8, MaxWhy = 3, MaxCaution = 2, MaxOptions = 4, MaxSpecs = 8, MaxOffers = 5;
constexpr int MaxFollowUps = 3, MaxItems = 20, MaxCharges = 6;

QString trimmed(const QJsonValue &value) {
    return value.isString() ? value.toString().trimmed() : QString();
}

QString cut(const QString &text, int max) {
    return text.size() <= max ? text : text.left(max - 1).trimmed() + QChar(0x2026);
}

// A one-line string of at most `max` characters.
QString line(const QJsonValue &value, int max) {
    return cut(trimmed(value).split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts).join(QLatin1Char(' ')), max);
}

QStringList strings(const QJsonValue &value, int max, int length) {
    QJsonArray items = value.isArray() ? value.toArray() : value.isString() ? QJsonArray{value} : QJsonArray{};
    QStringList out;
    for (const QJsonValue &item : items) {
        const QString text = line(item, length);
        if (!text.isEmpty() && out.size() < max)
            out << text;
    }
    return out;
}

QList<std::pair<QString, QString>> pairs(const QJsonValue &value, const char *a, const char *b, int max) {
    QList<std::pair<QString, QString>> out;
    for (const QJsonValue &item : value.toArray()) {
        const QJsonObject o = item.toObject();
        const QString first = line(o.value(QLatin1String(a)), 40), second = line(o.value(QLatin1String(b)), 80);
        if (!first.isEmpty() && !second.isEmpty() && out.size() < max)
            out.append({first, second});
    }
    return out;
}

// A number, or a plain numeric string ("129.99").
std::optional<double> amount(const QJsonValue &value) {
    double n = 0;
    if (value.isDouble()) {
        n = value.toDouble();
    } else if (value.isString()) {
        bool ok = false;
        n = value.toString().trimmed().remove(QLatin1Char(',')).toDouble(&ok);
        if (!ok)
            return std::nullopt;
    } else {
        return std::nullopt;
    }
    if (!std::isfinite(n) || std::abs(n) >= 1e12)
        return std::nullopt;
    return n;
}
std::optional<double> nonNegative(const QJsonValue &value) {
    const auto n = amount(value);
    return n && *n >= 0 ? n : std::nullopt;
}
std::optional<double> above(std::optional<double> was, std::optional<double> price) {
    return was && price && *was > *price ? was : std::nullopt;
}

QString currencyCode(const QJsonValue &value) {
    const QString code = trimmed(value).toUpper();
    static const QRegularExpression letters(QStringLiteral("^[A-Z]{3}$"));
    return letters.match(code).hasMatch() ? code : QStringLiteral("USD");
}

Stock stock(const QJsonValue &value) {
    const QString s = trimmed(value).toLower();
    return s == QLatin1String("out") ? Stock::Out : s == QLatin1String("preorder") ? Stock::Preorder
         : s == QLatin1String("backorder") ? Stock::Backorder : Stock::In;
}

QUrl https(const QString &text) {
    if (text.isEmpty() || text.size() > 2048)
        return {};
    const QUrl url(text, QUrl::StrictMode);
    return publicHttps(url) ? url : QUrl();
}

QString hex8(const QString &text) {
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).left(4).toHex());
}

bool publicAddress(const QHostAddress &address) {
    QHostAddress a = address;
    bool v4 = false;
    const quint32 mapped = a.toIPv4Address(&v4);
    if (v4)
        a = QHostAddress(mapped);
    if (a.protocol() == QAbstractSocket::IPv4Protocol) {
        const quint32 ip = a.toIPv4Address();
        const int x = ip >> 24, y = (ip >> 16) & 0xff, z = (ip >> 8) & 0xff;
        return !(x == 0 || x == 10 || x == 127 || x >= 224 || (x == 100 && y >= 64 && y <= 127) || (x == 169 && y == 254)
                 || (x == 172 && y >= 16 && y <= 31) || (x == 192 && y == 168) || (x == 192 && y == 0 && (z == 0 || z == 2))
                 || (x == 198 && (y == 18 || y == 19)) || (x == 198 && y == 51 && z == 100) || (x == 203 && y == 0 && z == 113));
    }
    const Q_IPV6ADDR b = a.toIPv6Address();
    return !((b[0] & 0xfe) == 0xfc || (b[0] == 0xfe && (b[1] & 0x80)) || b[0] == 0xff || a.isLoopback() || a.isNull()
             || (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8));
}
} // namespace

bool isTool(const QString &name) {
    return name == ProductsTool || name == OrderTool;
}

bool cardsUntold(const QJsonObject &status) {
    return status.value("shoppingCards").toBool() && !status.value("shoppingCardsShown").toBool();
}

bool publicHttps(const QUrl &url) {
    if (!url.isValid() || url.scheme().toLower() != QLatin1String("https") || !url.userInfo().isEmpty()
        || (url.port() != -1 && url.port() != 443))
        return false;
    QString host = url.host().toLower();
    if (host.contains(QLatin1Char(':')))
        return false; // a bracketed IPv6 literal
    while (host.endsWith(QLatin1Char('.')))
        host.chop(1);
    if (!host.contains(QLatin1Char('.')) || host.startsWith(QLatin1Char('.')) || host.contains(QLatin1String("..")))
        return false;
    for (const char *suffix : {".local", ".localhost", ".internal", ".lan", ".home.arpa", ".ts.net"})
        if (host.endsWith(QLatin1String(suffix)))
            return false;
    static const QRegularExpression numeric(QStringLiteral("^(0x[0-9a-f]*|[0-9]+)$"));
    const QStringList labels = host.split(QLatin1Char('.'));
    if (!numeric.match(labels.last()).hasMatch())
        return true;
    // A numeric last label is an address: only a plain public dotted quad is read.
    if (labels.size() != 4)
        return false;
    for (const QString &label : labels) {
        bool ok = false;
        const int n = label.toInt(&ok);
        if (!ok || n > 255 || label.size() > 3 || (label.size() > 1 && label.startsWith(QLatin1Char('0'))))
            return false;
    }
    return publicAddress(QHostAddress(host));
}

QString approvalService(const QUrl &url) {
    if (!url.isValid() || url.scheme().toLower() != QLatin1String("https") || !url.userInfo().isEmpty())
        return {};
    QString host = url.host().toLower();
    while (host.endsWith(QLatin1Char('.')))
        host.chop(1);
    const QString path = url.path();
    const QString raw = QString::fromLatin1(url.toEncoded(QUrl::RemoveScheme | QUrl::RemoveAuthority | QUrl::RemoveQuery | QUrl::RemoveFragment)).toLower();
    const QStringList segments = path.split(QLatin1Char('/'));
    if (segments.contains(QLatin1String("..")) || segments.contains(QLatin1String(".")) || raw.contains(QLatin1String("%2e"))
        || raw.contains(QLatin1String("%2f")) || raw.contains(QLatin1String("%5c")))
        return {};
    if (host == QLatin1String("app.link.com")) {
        const QString lead = QStringLiteral("/activity/approve/");
        if (!path.startsWith(lead))
            return {};
        const QString tail = path.mid(lead.size());
        return tail.isEmpty() || tail.contains(QLatin1Char('/')) ? QString() : QStringLiteral("Link");
    }
    if (host == QLatin1String("www.paypal.com")) {
        const QString lower = path.toLower();
        const bool allowed = lower == QLatin1String("/checkoutnow") || lower.startsWith(QLatin1String("/checkoutnow/"))
            || lower == QLatin1String("/agreements/approve") || lower.startsWith(QLatin1String("/agreements/approve/"))
            || lower == QLatin1String("/cgi-bin/webscr");
        return allowed ? QStringLiteral("PayPal") : QString();
    }
    return {};
}

QString productId(const QString &title, const QString &store, const QString &url) {
    return QStringLiteral("p-") + hex8(title.trimmed() + QLatin1Char('\n') + store.trimmed() + QLatin1Char('\n') + url.trimmed());
}

QString orderId(const QString &store, double total, const QString &currency, const QList<Item> &items) {
    QStringList lines;
    for (const Item &item : items)
        lines << QStringLiteral("%1 x %2").arg(item.qty).arg(item.title.trimmed());
    const QString head = store.trimmed() + QLatin1Char('\n') + QString::number(total, 'f', 2) + QLatin1Char('\n') + currency.trimmed();
    return QStringLiteral("o-") + hex8(head + QLatin1Char('\n') + lines.join(QLatin1Char('\n')));
}

std::optional<Products> products(const QJsonObject &args) {
    Products out;
    for (const QJsonValue &value : args.value("products").toArray()) {
        const QJsonObject o = value.toObject();
        const QString title = trimmed(o.value("title")), store = trimmed(o.value("store")), link = trimmed(o.value("url"));
        const QUrl url = https(link);
        if (title.isEmpty() || store.isEmpty() || url.isEmpty())
            continue;
        Product p;
        p.id = productId(title, store, link);
        p.title = cut(title, 160);
        p.store = cut(store, 60);
        p.url = url;
        p.price = nonNegative(o.value("price"));
        p.currency = currencyCode(o.value("currency"));
        p.was = above(nonNegative(o.value("was")), p.price);
        QJsonArray pictures{o.value("image")};
        for (const QJsonValue &image : o.value("images").toArray())
            pictures.append(image);
        for (const QJsonValue &image : std::as_const(pictures)) {
            const QUrl picture = https(trimmed(image));
            if (!picture.isEmpty() && !p.images.contains(picture) && p.images.size() < 1 + MaxImages)
                p.images << picture;
        }
        p.brand = line(o.value("brand"), 60);
        if (const auto rating = amount(o.value("rating")))
            p.rating = std::clamp(*rating, 0.0, 5.0);
        if (const auto reviews = amount(o.value("reviews")); reviews && *reviews >= 0)
            p.reviews = qint64(*reviews);
        p.badge = line(o.value("badge"), 24);
        p.stock = stock(o.value("stock"));
        p.delivery = line(o.value("delivery"), 80);
        p.why = strings(o.value("why"), MaxWhy, 120);
        p.caution = strings(o.value("caution"), MaxCaution, 120);
        for (const auto &[name, v] : pairs(o.value("options"), "name", "value", MaxOptions))
            p.options << Option{name, v};
        for (const auto &[label, v] : pairs(o.value("specs"), "label", "value", MaxSpecs))
            p.specs << Spec{label, v};
        for (const QJsonValue &offerValue : o.value("offers").toArray()) {
            const QJsonObject f = offerValue.toObject();
            const QString offerStore = trimmed(f.value("store"));
            const QUrl offerUrl = https(trimmed(f.value("url")));
            if (offerStore.isEmpty() || offerUrl.isEmpty() || p.offers.size() >= MaxOffers)
                continue;
            Offer offer;
            offer.store = cut(offerStore, 60);
            offer.url = offerUrl;
            offer.price = nonNegative(f.value("price"));
            offer.was = above(nonNegative(f.value("was")), offer.price);
            offer.stock = stock(f.value("stock"));
            offer.delivery = line(f.value("delivery"), 80);
            p.offers << offer;
        }
        if (out.products.size() < MaxProducts)
            out.products << p;
    }
    if (out.products.isEmpty())
        return std::nullopt;
    out.note = line(args.value("note"), 200);
    out.followUps = strings(args.contains("follow_ups") ? args.value("follow_ups") : args.value("followUps"), MaxFollowUps, 60);
    return out;
}

std::optional<Order> order(const QJsonObject &args) {
    Order o;
    const QString store = trimmed(args.value("store"));
    const auto total = amount(args.value("total"));
    if (store.isEmpty() || !total || *total <= 0)
        return std::nullopt;
    for (const QJsonValue &value : args.value("items").toArray()) {
        const QJsonObject i = value.toObject();
        const QString title = trimmed(i.value("title"));
        if (title.isEmpty() || o.items.size() >= MaxItems)
            continue;
        Item item;
        item.title = title;
        item.detail = line(i.value("detail"), 120);
        const auto qty = amount(i.value("qty"));
        item.qty = qty && *qty >= 1 ? int(std::min(*qty, 999.0)) : 1;
        item.price = nonNegative(i.value("price"));
        item.image = https(trimmed(i.value("image")));
        item.url = https(trimmed(i.value("url")));
        o.items << item;
    }
    if (o.items.isEmpty())
        return std::nullopt;
    for (const QJsonValue &value : args.value("charges").toArray()) {
        const QJsonObject c = value.toObject();
        const auto charge = amount(c.value("amount"));
        const QString label = trimmed(c.value("label"));
        if (charge && !label.isEmpty() && o.charges.size() < MaxCharges)
            o.charges << Charge{cut(label, 40), *charge};
    }
    const QJsonObject ship = args.value(args.contains("ship_to") ? "ship_to" : "shipTo").toObject();
    o.store = cut(store, 60);
    o.total = *total;
    o.currency = currencyCode(args.value("currency"));
    o.id = orderId(store, o.total, o.currency, o.items);
    o.site = https(trimmed(args.value("site")));
    o.shipName = line(ship.value("name"), 80);
    o.shipAddress = line(ship.value("address"), 200);
    o.payWith = line(args.value(args.contains("pay_with") ? "pay_with" : "payWith"), 60);
    o.arrives = line(args.value("arrives"), 60);
    o.note = line(args.value("note"), 160);
    const QString approve = trimmed(args.value(args.contains("approve_url") ? "approve_url" : "approveUrl"));
    if (!approve.contains(QRegularExpression(QStringLiteral("\\s")))) {
        const QUrl page = https(approve);
        if (!page.isEmpty() && !approvalService(page).isEmpty())
            o.approveUrl = page;
    }
    return o;
}

QString price(double value, const QString &currency, bool display) {
    static const QMap<QString, QString> symbols{
        {"USD", "$"}, {"EUR", QStringLiteral("€")}, {"GBP", QStringLiteral("£")}, {"JPY", QStringLiteral("¥")}, {"CAD", "CA$"},
        {"AUD", "A$"}, {"NZD", "NZ$"}, {"INR", QStringLiteral("₹")}, {"CNY", QStringLiteral("CN¥")}, {"MXN", "MX$"},
        {"BRL", "R$"}, {"KRW", QStringLiteral("₩")}, {"HKD", "HK$"}, {"ILS", QStringLiteral("₪")}, {"TWD", "NT$"}};
    const bool whole = currency == QLatin1String("JPY") || currency == QLatin1String("KRW");
    const double size = std::abs(value);
    const int decimals = whole || (display && size == std::round(size)) ? 0 : 2;
    const QString digits = QLocale(QLocale::English, QLocale::UnitedStates).toString(size, 'f', decimals);
    const QString symbol = symbols.value(currency);
    const QString text = symbol.isEmpty() ? currency + QChar(0x00a0) + digits : symbol + digits;
    return value < 0 ? QStringLiteral("-") + text : text;
}

namespace {
QString optionsText(const Product &p) {
    QStringList out;
    for (const Option &o : p.options)
        out << o.name + QStringLiteral(": ") + o.value;
    return out.join(QStringLiteral(", "));
}
QString named(const Product &p) {
    const QString options = optionsText(p);
    return options.isEmpty() ? p.title : p.title + QStringLiteral(" (") + options + QLatin1Char(')');
}
const QString WatchJob = QStringLiteral("Set up a scheduled job that checks every 6 hours (use your price watch job if you have one)");
const QString ApproveLead = QStringLiteral("Approve this order");
} // namespace

QString buyMessage(const Product &p) {
    const QString cost = p.price ? QStringLiteral(" for ") + price(*p.price, p.currency) : QString();
    return QStringList{QStringLiteral("[Hermes HQ shopping %1: buy]").arg(p.id),
                       QStringLiteral("Buy this for me: %1 from %2%3.").arg(named(p), p.store, cost),
                       p.url.toString(QUrl::FullyEncoded),
                       QStringLiteral("Check the price and that it is in stock, take it to the last step of checkout, then show me "
                                      "the order with order_card and wait for my answer before you pay.")}.join(QLatin1Char('\n'));
}

QString watchStockMessage(const Product &p) {
    return QStringList{QStringLiteral("[Hermes HQ shopping %1: watch stock]").arg(p.id),
                       QStringLiteral("Tell me when this is back in stock: %1 at %2.").arg(named(p), p.store),
                       p.url.toString(QUrl::FullyEncoded),
                       WatchJob + QStringLiteral(" and tells me once when it is available, then removes the job.")}.join(QLatin1Char('\n'));
}

QString watchPriceMessage(const Product &p) {
    if (!p.price)
        return {};
    const QString cost = price(*p.price, p.currency);
    return QStringList{QStringLiteral("[Hermes HQ shopping %1: watch price]").arg(p.id),
                       QStringLiteral("Tell me when the price of this drops below %1: %2 at %3.").arg(cost, p.title, p.store),
                       p.url.toString(QUrl::FullyEncoded),
                       WatchJob + QStringLiteral(" and tells me once when it drops below %1, then removes the job.").arg(cost)}
        .join(QLatin1Char('\n'));
}

QString payMessage(const Order &o) {
    const QString total = price(o.total, o.currency);
    if (o.approveUrl.isEmpty())
        return QStringLiteral("[Hermes HQ order %1: pay]\nPlace this order now: %2, total %3. Pay exactly this total. If the total "
                              "on the page is different now, stop and show me a new order card.").arg(o.id, o.store, total);
    const QString service = o.approveService();
    const QString at = service.isEmpty() ? QString() : QStringLiteral(" in ") + service;
    return QStringLiteral("[Hermes HQ order %1: pay]\n%2%3: %4, total %5. I'm approving it%6. Once it says approved, place the "
                          "order at exactly this total.")
        .arg(o.id, ApproveLead, at, o.store, total, at.isEmpty() ? QStringLiteral(" now") : at + QStringLiteral(" now"));
}

QString cancelMessage(const Order &o) {
    return QStringLiteral("[Hermes HQ order %1: cancel]\nDon't place this order. Nothing should be charged.").arg(o.id);
}

std::optional<ProductAnswer> productAnswer(const QString &text) {
    static const QRegularExpression mark(QStringLiteral("^\\s*\\[Hermes HQ shopping (p-[0-9a-f]{8}): (buy|watch stock|watch price)\\]"));
    const auto m = mark.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    const QString ask = m.captured(2);
    return ProductAnswer{m.captured(1), ask == QLatin1String("buy") ? Ask::Buy : ask == QLatin1String("watch stock") ? Ask::WatchStock : Ask::WatchPrice};
}

std::optional<OrderAnswer> orderAnswer(const QString &text) {
    static const QRegularExpression mark(QStringLiteral("^\\s*\\[Hermes HQ order (o-[0-9a-f]{8}): (pay|cancel)\\]"));
    const auto m = mark.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    return OrderAnswer{m.captured(1), m.captured(2) == QLatin1String("pay") ? Answer::Pay : Answer::Cancel};
}

namespace {
QString secondLine(const QString &text) {
    const QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    return lines.size() > 1 ? lines.at(1) : QString();
}
// What lies after `lead` and before the last `end` of `line`.
QString between(const QString &line, const QString &lead, const QString &end) {
    if (!line.startsWith(lead))
        return {};
    const qsizetype stop = line.lastIndexOf(end);
    if (stop < lead.size())
        return {};
    return line.mid(lead.size(), stop - lead.size()).trimmed();
}
} // namespace

QString bubbleWords(const QString &text) {
    if (const auto found = orderAnswer(text)) {
        if (found->answer == Answer::Cancel)
            return Words::tr("Cancel order");
        const QString l = secondLine(text);
        const qsizetype at = l.lastIndexOf(QStringLiteral(", total "));
        QString total;
        if (at >= 0) {
            total = l.mid(at + 8);
            const qsizetype end = total.indexOf(QStringLiteral(". "));
            if (end >= 0)
                total = total.left(end);
        }
        if (l.startsWith(ApproveLead)) {
            QString words = Words::tr("Approve");
            const QString rest = l.mid(ApproveLead.size());
            if (rest.startsWith(QStringLiteral(" in ")) && rest.indexOf(QLatin1Char(':')) > 4)
                words = Words::tr("Approve in %1").arg(rest.mid(4, rest.indexOf(QLatin1Char(':')) - 4).trimmed());
            return total.isEmpty() ? words : words + QStringLiteral(" · ") + total;
        }
        return total.isEmpty() ? Words::tr("Pay") : Words::tr("Pay %1").arg(total);
    }
    const auto found = productAnswer(text);
    if (!found)
        return {};
    const QString l = secondLine(text);
    switch (found->ask) {
    case Ask::Buy: {
        const QString what = between(l, QStringLiteral("Buy this for me: "), QStringLiteral(" from "));
        return what.isEmpty() ? Words::tr("Buy") : Words::tr("Buy: %1").arg(what);
    }
    case Ask::WatchStock: {
        const QString what = between(l, QStringLiteral("Tell me when this is back in stock: "), QStringLiteral(" at "));
        return what.isEmpty() ? Words::tr("Notify me") : Words::tr("Notify me: %1").arg(what);
    }
    case Ask::WatchPrice: {
        const qsizetype colon = l.indexOf(QStringLiteral(": "));
        const QString what = colon < 0 ? QString() : between(l.mid(colon + 2), QString(), QStringLiteral(" at "));
        return what.isEmpty() ? Words::tr("Notify me of a price drop") : Words::tr("Notify me of a price drop: %1").arg(what);
    }
    }
    return {};
}

Answers answers(const QList<Row> &rows, double now) {
    if (now <= 0)
        now = double(QDateTime::currentSecsSinceEpoch());
    Answers out;
    struct Card {
        QString callId, orderId;
        std::optional<Answer> answer;
        double at = 0;
    };
    QList<Card> cards;
    QSet<QString> buying;
    QList<std::pair<int, QSet<QString>>> held; // buys a reply answered with an order card (its index in `cards`)
    const auto settle = [&](const QSet<QString> &ids) {
        for (const QString &id : ids) {
            out.asked[id].remove(Ask::Buy);
            if (out.asked[id].isEmpty())
                out.asked.remove(id);
        }
    };
    for (int r = 0; r < rows.size(); ++r) {
        const Row &row = rows.at(r);
        if (row.user) {
            out.lastUserRow = r;
            if (const auto found = productAnswer(row.text)) {
                out.asked[found->id].insert(found->ask);
                if (found->ask == Ask::Buy)
                    buying.insert(found->id);
            }
            if (const auto found = orderAnswer(row.text)) {
                for (int i = int(cards.size()) - 1; i >= 0; --i)
                    if (cards.at(i).orderId == found->id) {
                        cards[i].answer = found->answer;
                        break;
                    }
            }
            continue;
        }
        const qsizetype before = cards.size();
        for (const Row::Call &call : row.calls)
            if (call.name == ProductsTool)
                if (const auto p = products(call.args))
                    out.shown += p->products;
        for (const Row::Call &call : row.calls)
            if (call.name == OrderTool)
                if (const auto o = order(call.args))
                    cards.append({call.id, o->id, std::nullopt, row.at});
        if (!row.streaming && !buying.isEmpty()) {
            if (cards.size() > before)
                held.append({int(cards.size()) - 1, buying});
            else
                settle(buying);
            buying.clear();
        }
    }
    for (int i = 0; i < cards.size(); ++i) {
        const Card &card = cards.at(i);
        out.orderStates[card.callId] = card.answer ? (*card.answer == Answer::Pay ? State::Approved : State::Cancelled)
                                     : i < cards.size() - 1 ? State::Replaced
                                     : card.at > 0 && now - card.at > OrderLapse ? State::Expired : State::Waiting;
    }
    QSet<QString> keep = buying;
    for (const auto &[index, ids] : std::as_const(held))
        if (out.orderStates.value(cards.at(index).callId) == State::Waiting)
            keep += ids;
    for (const auto &[index, ids] : std::as_const(held))
        if (out.orderStates.value(cards.at(index).callId) != State::Waiting)
            settle(ids - keep);
    return out;
}

namespace {
QList<Option> lineOptions(const Item &item) {
    QList<Option> out;
    int index = 0;
    for (const QString &raw : item.detail.split(QLatin1Char(','))) {
        const QString part = raw.trimmed();
        if (part.isEmpty())
            continue;
        if (out.size() == MaxOptions)
            break;
        const qsizetype colon = part.indexOf(QLatin1Char(':'));
        const QString name = colon > 0 ? part.left(colon).trimmed() : QString();
        const QString value = colon > 0 ? part.mid(colon + 1).trimmed() : QString();
        if (!name.isEmpty() && !value.isEmpty())
            out.append({name, value});
        else
            out.append({index == 0 ? QStringLiteral("Option") : QStringLiteral("Detail"), part});
        ++index;
    }
    return out;
}

Product applying(const Item &item, Product product) {
    if (const QList<Option> options = lineOptions(item); !options.isEmpty())
        product.options = options;
    if (item.price)
        product.price = item.price;
    if (!item.image.isEmpty() && !product.images.contains(item.image))
        product.images.prepend(item.image);
    return product;
}
} // namespace

std::optional<Product> lineProduct(const Item &item, const Order &order, const QList<Product> &shown) {
    if (!item.url.isEmpty())
        for (auto p = shown.crbegin(); p != shown.crend(); ++p)
            if (p->url == item.url)
                return applying(item, *p);
    const auto norm = [](const QString &text) { return text.trimmed().toLower(); };
    const QString title = norm(item.title), store = norm(order.store);
    if (!title.isEmpty()) {
        for (auto p = shown.crbegin(); p != shown.crend(); ++p)
            if (norm(p->title) == title && norm(p->store) == store) {
                Product found = applying(item, *p);
                if (!item.url.isEmpty())
                    found.url = item.url;
                return found;
            }
        if (item.url.isEmpty())
            for (auto p = shown.crbegin(); p != shown.crend(); ++p)
                if (norm(p->title) == title && (store.isEmpty() || norm(p->store).isEmpty()))
                    return applying(item, *p);
    }
    if (item.url.isEmpty())
        return std::nullopt;
    Product made;
    made.id = productId(item.title, order.store, item.url.toString());
    made.title = item.title.left(160);
    made.store = order.store;
    made.url = item.url;
    made.price = item.price;
    made.currency = order.currency;
    if (!item.image.isEmpty())
        made.images = {item.image};
    made.delivery = order.arrives;
    made.options = lineOptions(item);
    return made;
}

QString approveLabel(const QString &service) { return Words::tr("Approve in %1").arg(service); }

QString status(State state, const Order &o) {
    switch (state) {
    case State::Waiting: return {};
    case State::Approved:
        if (const QString service = o.approveService(); !service.isEmpty())
            return Words::tr("Sent to %1 for approval").arg(service);
        return Words::tr("You approved %1").arg(price(o.total, o.currency, true));
    case State::Cancelled: return Words::tr("Cancelled. Nothing was charged.");
    case State::Replaced: return Words::tr("A newer order replaced this one");
    case State::Expired: return Words::tr("Expired. Ask for a fresh total.");
    }
    return {};
}

QString askedText(const QSet<Ask> &asks) {
    if (asks.contains(Ask::Buy))
        return Words::tr("Asked to buy");
    if (asks.contains(Ask::WatchStock) || asks.contains(Ask::WatchPrice))
        return Words::tr("Watching");
    return {};
}

namespace {
QString stockText(Stock stock) {
    switch (stock) {
    case Stock::In: return {};
    case Stock::Out: return Words::tr("Out of stock");
    case Stock::Preorder: return Words::tr("Pre-order");
    case Stock::Backorder: return Words::tr("Back-ordered");
    }
    return {};
}
QString ratingText(std::optional<double> rating, std::optional<qint64> reviews) {
    if (!rating)
        return {};
    const QLocale locale;
    const QString stars = locale.toString(*rating, 'f', 1);
    return reviews && *reviews > 0 ? stars + QStringLiteral(" (") + locale.toString(*reviews) + QLatin1Char(')') : stars;
}
QString host(const QUrl &url) {
    QString h = url.host();
    return h.startsWith(QLatin1String("www.")) ? h.mid(4) : h;
}
} // namespace

namespace {
QVariantMap productMap(const Product &p, const Answers &answers) {
    QVariantList images, why, caution, options, specs, offers;
    for (const QUrl &image : p.images)
        images << image.toString(QUrl::FullyEncoded);
    for (const QString &w : p.why)
        why << w;
    for (const QString &c : p.caution)
        caution << c;
    for (const Option &o : p.options)
        options << QVariantMap{{"name", o.name}, {"value", o.value}};
    for (const Spec &s : p.specs)
        specs << QVariantMap{{"label", s.label}, {"value", s.value}};
    for (const Offer &f : p.offers)
        offers << QVariantMap{{"store", f.store}, {"url", f.url.toString(QUrl::FullyEncoded)}, {"host", host(f.url)},
                              {"priceText", f.price ? price(*f.price, p.currency, true) : QString()},
                              {"wasText", f.was ? price(*f.was, p.currency, true) : QString()},
                              {"stockText", stockText(f.stock)}, {"delivery", f.delivery}};
    return QVariantMap{
        {"id", p.id}, {"title", p.title}, {"store", p.store}, {"url", p.url.toString(QUrl::FullyEncoded)}, {"host", host(p.url)},
        {"priceText", p.price ? price(*p.price, p.currency, true) : QString()},
        {"wasText", p.was ? price(*p.was, p.currency, true) : QString()},
        {"ratingText", ratingText(p.rating, p.reviews)}, {"badge", p.badge}, {"brand", p.brand},
        {"stockText", stockText(p.stock)}, {"buyable", p.buyable()}, {"delivery", p.delivery},
        {"images", images}, {"image", images.isEmpty() ? QString() : images.first().toString()},
        {"why", why}, {"caution", caution}, {"options", options}, {"optionsText", optionsText(p)}, {"specs", specs},
        {"offers", offers}, {"buyMessage", buyMessage(p)}, {"watchStockMessage", watchStockMessage(p)},
        {"watchPriceMessage", watchPriceMessage(p)}, {"asked", askedText(answers.asked.value(p.id))}};
}
} // namespace

QVariantMap productsView(const Products &shown, const QString &callId, const Answers &answers, bool followUpsLive) {
    QVariantList list;
    for (const Product &p : shown.products) {
        list << productMap(p, answers);
    }
    QVariantList follow;
    if (followUpsLive)
        for (const QString &f : shown.followUps)
            follow << f;
    return {{"kind", "products"}, {"callId", callId}, {"note", shown.note}, {"products", list}, {"followUps", follow}};
}

QVariantMap orderView(const Order &o, const QString &callId, const Answers &answers) {
    const State state = answers.orderStates.value(callId, State::Waiting);
    QVariantList items, charges;
    for (const Item &i : o.items) {
        // A settled card's lines open nothing: its order is done, so a page with a fresh Buy would mislead.
        const auto page = state == State::Waiting ? lineProduct(i, o, answers.shown) : std::nullopt;
        items << QVariantMap{{"title", i.title}, {"detail", i.detail}, {"qty", i.qty},
                             {"priceText", i.price ? price(*i.price * i.qty, o.currency, true) : QString()},
                             {"image", i.image.toString(QUrl::FullyEncoded)},
                             {"page", page ? productMap(*page, answers) : QVariant()}};
    }
    for (const Charge &c : o.charges)
        charges << QVariantMap{{"label", c.label}, {"amountText", price(c.amount, o.currency, true)}};
    const QString service = o.approveService();
    const QString total = price(o.total, o.currency, true);
    return {{"kind", "order"}, {"callId", callId}, {"id", o.id}, {"store", o.store}, {"site", host(o.site)},
            {"items", items}, {"charges", charges}, {"totalText", total}, {"shipName", o.shipName},
            {"shipAddress", o.shipAddress}, {"payWith", o.payWith}, {"arrives", o.arrives}, {"note", o.note},
            {"approveUrl", o.approveUrl.toString(QUrl::FullyEncoded)},
            {"approveTarget", o.approveUrl.isEmpty() ? QString() : o.approveUrl.host().toLower() + o.approveUrl.path()},
            {"waiting", state == State::Waiting}, {"statusText", status(state, o)},
            {"state", state == State::Waiting ? "waiting" : state == State::Approved ? "approved" : state == State::Cancelled ? "cancelled"
                      : state == State::Expired ? "expired" : "replaced"},
            {"payLabel", service.isEmpty() ? Words::tr("Pay %1").arg(total) : approveLabel(service)},
            {"payMessage", payMessage(o)}, {"cancelMessage", cancelMessage(o)}};
}

} // namespace Shopping
