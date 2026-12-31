// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "travel.h"

#include "shopping.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

namespace Travel {

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Travel)
};
constexpr int MaxFlights = 12, MaxHotels = 12, MaxImages = 12, MaxSegments = 6, MaxAmenities = 10, MaxWhy = 3, MaxCaution = 2;
constexpr int MaxFollowUps = 3, MaxRelaxed = 4;

// A field's words; a number where words are meant (guests: 2) reads as its digits.
QString trimmed(const QJsonValue &value) {
    if (value.isDouble()) {
        const double n = value.toDouble();
        if (std::isfinite(n) && std::abs(n) < 1e15)
            return n == std::round(n) ? QString::number(qint64(n)) : QString::number(n);
        return {};
    }
    return value.isString() ? value.toString().trimmed() : QString();
}
QString cut(const QString &text, int max) {
    return text.size() <= max ? text : text.left(max - 1).trimmed() + QChar(0x2026);
}
QString line(const QJsonValue &value, int max) {
    return cut(trimmed(value).split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts).join(QLatin1Char(' ')), max);
}
QJsonValue pick(const QJsonObject &o, std::initializer_list<const char *> keys) {
    for (const char *key : keys)
        if (o.contains(QLatin1String(key)))
            return o.value(QLatin1String(key));
    return {};
}
QStringList strings(const QJsonValue &value, int max, int length) {
    const QJsonArray items = value.isArray() ? value.toArray() : value.isString() ? QJsonArray{value} : QJsonArray{};
    QStringList out;
    for (const QJsonValue &item : items)
        if (const QString text = line(item, length); !text.isEmpty() && out.size() < max)
            out << text;
    return out;
}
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
    return std::isfinite(n) && std::abs(n) < 1e12 ? std::optional<double>(n) : std::nullopt;
}
// A fare or a room rate: more than nothing, less than any trip costs.
std::optional<double> fare(const QJsonValue &value) {
    const auto n = amount(value);
    return n && *n > 0 && *n < 1e7 ? n : std::nullopt;
}
std::optional<int> whole(std::optional<double> value, int lo, int hi) {
    if (!value)
        return std::nullopt;
    const double r = std::round(*value);
    return r >= lo && r <= hi ? std::optional<int>(int(r)) : std::nullopt;
}
std::optional<double> above(std::optional<double> was, std::optional<double> price) {
    return was && price && *was > *price ? was : std::nullopt;
}
QString currencyCode(const QJsonValue &value) {
    const QString code = trimmed(value).toUpper();
    static const QRegularExpression letters(QStringLiteral("^[A-Z]{3}$"));
    return letters.match(code).hasMatch() ? code : QStringLiteral("USD");
}
QUrl https(const QString &text) {
    if (text.isEmpty() || text.size() > 2048)
        return {};
    const QUrl url(text, QUrl::StrictMode);
    return Shopping::publicHttps(url) ? url : QUrl();
}
QString hex8(const QStringList &parts) {
    QStringList t;
    for (const QString &p : parts)
        t << p.trimmed();
    return QString::fromLatin1(QCryptographicHash::hash(t.join(QLatin1Char('\n')).toUtf8(), QCryptographicHash::Sha256).left(4).toHex());
}
QString timeRange(const QString &depart, const QString &arrive) {
    if (depart.isEmpty())
        return arrive;
    if (arrive.isEmpty())
        return depart;
    return depart + QStringLiteral(" – ") + arrive;
}
QString named(const Flight &f) {
    const QString times = timeRange(f.departTime, f.arriveTime);
    return f.airline + QLatin1Char(' ') + f.route() + (times.isEmpty() ? QString() : QStringLiteral(" (") + times + QLatin1Char(')'));
}
QString insteadLine(const QString &earlier) {
    return QStringLiteral("Instead of the %1 I asked for before: drop that one.").arg(earlier);
}
QVariantList list(const QStringList &items) {
    QVariantList out;
    for (const QString &item : items)
        out << item;
    return out;
}
} // namespace

bool isTool(const QString &name) {
    return name == FlightsTool || name == HotelsTool;
}

bool cardsUntold(const QJsonObject &status) {
    return status.value("travelCards").toBool() && !status.value("travelCardsShown").toBool();
}

QString Flight::route() const {
    return origin + QStringLiteral(" → ") + destination;
}

QString Flight::stopsLabel() const {
    if (!stopSummary.isEmpty())
        return stopSummary;
    if (!stops)
        return {};
    return *stops == 0 ? Words::tr("Nonstop") : Words::tr("%n stops", nullptr, *stops);
}

QString flightId(const QString &airline, const QString &origin, const QString &destination, const QString &depart, const QString &url) {
    return QStringLiteral("f-") + hex8({airline, origin, destination, depart, url});
}

QString hotelId(const QString &name, const QString &address, const QString &url) {
    return QStringLiteral("h-") + hex8({name, address, url});
}

std::optional<Flights> flights(const QJsonObject &args) {
    Flights out;
    for (const QJsonValue &value : args.value("flights").toArray()) {
        const QJsonObject o = value.toObject();
        const QString airline = trimmed(o.value("airline"));
        const QString origin = trimmed(pick(o, {"origin", "from"})).toUpper();
        const QString dest = trimmed(pick(o, {"destination", "to"})).toUpper();
        const auto price = fare(o.value("price"));
        const QString link = trimmed(o.value("url"));
        const QUrl url = https(link);
        if (airline.isEmpty() || origin.isEmpty() || dest.isEmpty() || !price || url.isEmpty() || out.flights.size() >= MaxFlights)
            continue;
        Flight f;
        f.departTime = line(pick(o, {"depart_time", "departTime", "depart"}), 40);
        f.arriveTime = line(pick(o, {"arrive_time", "arriveTime", "arrive"}), 40);
        f.id = flightId(airline, origin, dest, f.departTime, link);
        f.airline = cut(airline, 60);
        f.flightNumber = line(pick(o, {"flight_number", "flightNumber"}), 24);
        f.origin = cut(origin, 8);
        f.destination = cut(dest, 8);
        f.duration = line(o.value("duration"), 30);
        for (const QJsonValue &sv : o.value("segments").toArray()) {
            const QJsonObject s = sv.toObject();
            const QString so = trimmed(pick(s, {"origin", "from"})).toUpper(), sd = trimmed(pick(s, {"destination", "to"})).toUpper();
            if (so.isEmpty() || sd.isEmpty() || f.segments.size() >= MaxSegments)
                continue;
            f.segments << Segment{line(s.value("airline"), 60), line(pick(s, {"flight_number", "flightNumber"}), 24), cut(so, 8), cut(sd, 8),
                                  line(pick(s, {"depart_time", "departTime", "depart"}), 40), line(pick(s, {"arrive_time", "arriveTime", "arrive"}), 40),
                                  line(s.value("duration"), 30), line(s.value("layover"), 60)};
        }
        f.stops = whole(amount(o.value("stops")), 0, 9);
        if (!f.stops && f.segments.size() >= 2)
            f.stops = std::min(9, int(f.segments.size()) - 1); // never guessed as nonstop
        f.stopSummary = line(pick(o, {"stop_summary", "stopSummary"}), 60);
        f.cabin = line(o.value("cabin"), 40);
        f.fareTier = line(pick(o, {"fare_tier", "fareTier"}), 40);
        f.price = *price;
        f.was = above(amount(o.value("was")), price);
        f.currency = currencyCode(o.value("currency"));
        f.url = url;
        f.badge = line(o.value("badge"), 28);
        f.carryOn = line(pick(o, {"carry_on", "carryOn"}), 80);
        f.checkedBag = line(pick(o, {"checked_bag", "checkedBag"}), 80);
        f.changeRule = line(pick(o, {"change_rule", "changeRule"}), 120);
        f.refundRule = line(pick(o, {"refund_rule", "refundRule"}), 120);
        f.why = strings(o.value("why"), MaxWhy, 120);
        f.caution = strings(o.value("caution"), MaxCaution, 120);
        out.flights << f;
    }
    if (out.flights.isEmpty())
        return std::nullopt;
    out.note = line(args.value("note"), 200);
    out.trip = line(args.value("trip"), 120);
    out.relaxedFilters = strings(pick(args, {"relaxed_filters", "relaxedFilters"}), MaxRelaxed, 60);
    out.followUps = strings(pick(args, {"follow_ups", "followUps"}), MaxFollowUps, 60);
    return out;
}

std::optional<Hotels> hotels(const QJsonObject &args) {
    Hotels out;
    for (const QJsonValue &value : args.value("hotels").toArray()) {
        const QJsonObject o = value.toObject();
        const QString name = trimmed(pick(o, {"name", "title"}));
        const QUrl url = https(trimmed(o.value("url")));
        if (name.isEmpty() || url.isEmpty() || out.hotels.size() >= MaxHotels)
            continue;
        Hotel h;
        h.id = hotelId(name, trimmed(o.value("address")), trimmed(o.value("url")));
        h.name = cut(name, 140);
        h.neighborhood = line(pick(o, {"neighborhood", "area"}), 80);
        h.address = line(o.value("address"), 200);
        h.stars = whole(amount(o.value("stars")), 1, 5);
        if (const auto r = amount(o.value("rating")); r && *r > 0 && *r <= 10)
            h.rating = *r > 5 ? *r / 2.0 : *r;
        if (const auto n = amount(o.value("reviews")); n && *n >= 0 && *n < 1e9)
            h.reviews = qint64(*n);
        h.pricePerNight = fare(pick(o, {"price_per_night", "pricePerNight", "price"}));
        h.totalPrice = fare(pick(o, {"total_price", "totalPrice", "total"}));
        h.currency = currencyCode(o.value("currency"));
        h.was = above(amount(o.value("was")), h.pricePerNight);
        h.url = url;
        QJsonArray pictures{o.value("image")};
        for (const QJsonValue &image : o.value("images").toArray())
            pictures.append(image);
        for (const QJsonValue &image : std::as_const(pictures))
            if (const QUrl u = https(trimmed(image)); !u.isEmpty() && !h.images.contains(u) && h.images.size() < MaxImages)
                h.images << u;
        h.badge = line(o.value("badge"), 28);
        h.cancellation = line(o.value("cancellation"), 100);
        h.breakfast = line(o.value("breakfast"), 60);
        h.distance = line(o.value("distance"), 60);
        h.amenities = strings(o.value("amenities"), MaxAmenities, 40);
        h.why = strings(o.value("why"), MaxWhy, 120);
        h.caution = strings(o.value("caution"), MaxCaution, 120);
        out.hotels << h;
    }
    if (out.hotels.isEmpty())
        return std::nullopt;
    out.note = line(args.value("note"), 200);
    out.location = line(args.value("location"), 80);
    out.checkIn = line(pick(args, {"check_in", "checkIn"}), 40);
    out.checkOut = line(pick(args, {"check_out", "checkOut"}), 40);
    out.guests = line(args.value("guests"), 40);
    out.followUps = strings(pick(args, {"follow_ups", "followUps"}), MaxFollowUps, 60);
    return out;
}

QString message(Ask ask, const Flight &flight, const QString &trip, const Flight *instead) {
    const QString header = QStringLiteral("[Hermes HQ travel %1: %2]").arg(flight.id, ask == Ask::Book ? QStringLiteral("book") : QStringLiteral("watch price"));
    const QString fareText = Shopping::price(flight.price, flight.currency);
    const QString desc = named(flight) + QStringLiteral(" for ") + fareText;
    const QString tripLine = trip.isEmpty() ? QString() : QStringLiteral("\nTrip: ") + trip + QLatin1Char('.');
    const QString link = flight.url.toString(QUrl::FullyEncoded);
    if (ask == Ask::Book) {
        const QString drop = instead ? QStringLiteral("\n") + insteadLine(named(*instead)) : QString();
        return header + QStringLiteral("\nBook this flight for me: ") + desc + QLatin1Char('.') + drop + tripLine + QLatin1Char('\n') + link
            + QStringLiteral("\nVerify the current fare, bag rules, and seat availability, then stop before final payment and confirm the total with me.");
    }
    return header + QStringLiteral("\nWatch the fare on this flight and tell me if it drops below ") + fareText + QStringLiteral(": ") + desc
        + QLatin1Char('.') + tripLine + QLatin1Char('\n') + link;
}

QString message(Ask ask, const Hotel &hotel, const Hotels *trip, const Hotel *instead) {
    const QString header = QStringLiteral("[Hermes HQ travel %1: %2]").arg(hotel.id, ask == Ask::Book ? QStringLiteral("book") : QStringLiteral("watch price"));
    QString rate;
    if (hotel.pricePerNight)
        rate = QStringLiteral(" at ") + Shopping::price(*hotel.pricePerNight, hotel.currency) + QStringLiteral("/night");
    else if (hotel.totalPrice)
        rate = QStringLiteral(" for ") + Shopping::price(*hotel.totalPrice, hotel.currency) + QStringLiteral(" total");
    QStringList bits;
    if (trip) {
        QStringList dates;
        for (const QString &d : {trip->checkIn, trip->checkOut})
            if (!d.isEmpty())
                dates << d;
        if (!dates.isEmpty())
            bits << dates.join(QStringLiteral(" – "));
        if (!trip->guests.isEmpty())
            bits << trip->guests;
    }
    if (hotel.totalPrice && hotel.pricePerNight)
        bits << Shopping::price(*hotel.totalPrice, hotel.currency) + QStringLiteral(" total");
    const QString context = bits.isEmpty() ? QString() : QStringLiteral(" (") + bits.join(QStringLiteral(", ")) + QLatin1Char(')');
    const QString link = hotel.url.toString(QUrl::FullyEncoded);
    if (ask == Ask::Book) {
        const QString drop = instead ? QStringLiteral("\n") + insteadLine(instead->name) : QString();
        return header + QStringLiteral("\nBook this hotel for me: ") + hotel.name + rate + context + QLatin1Char('.') + drop + QLatin1Char('\n') + link
            + QStringLiteral("\nVerify room availability, taxes, and cancellation terms, then stop before final payment and confirm the total with me.");
    }
    const QString what = hotel.pricePerNight ? QStringLiteral("nightly rate") : QStringLiteral("price");
    return header + QStringLiteral("\nWatch the %1 for this hotel and tell me if it drops: ").arg(what) + hotel.name + rate + context
        + QLatin1Char('.') + QLatin1Char('\n') + link;
}

std::optional<Answer> answer(const QString &text) {
    static const QRegularExpression mark(QStringLiteral("^\\s*\\[Hermes HQ travel ([fh]-[0-9a-f]{8}): (book|watch price)\\]"));
    const auto m = mark.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    return Answer{m.captured(1), m.captured(2) == QLatin1String("book") ? Ask::Book : Ask::WatchPrice};
}

QString bubbleWords(const QString &text) {
    const auto found = answer(text);
    if (!found)
        return {};
    QString body;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString l = lines.at(i).trimmed();
        if (!l.isEmpty() && !l.toLower().startsWith(QLatin1String("https://")) && !l.toLower().startsWith(QLatin1String("http://"))) {
            body = l;
            break;
        }
    }
    const QString prefix = found->ask == Ask::Book ? Words::tr("Book") : Words::tr("Watch price");
    const qsizetype colon = body.indexOf(QLatin1Char(':'));
    if (colon >= 0) {
        QString tail = body.mid(colon + 1).trimmed();
        while (tail.endsWith(QLatin1Char('.')))
            tail.chop(1);
        if (!tail.isEmpty())
            return prefix + QStringLiteral(": ") + cut(tail, 72);
    }
    return prefix;
}

Answers answers(const QList<Row> &rows) {
    Answers out;
    QMap<QString, QStringList> cardsForOption; // option id → every card showing it before the ask
    for (int r = 0; r < rows.size(); ++r) {
        const Row &row = rows.at(r);
        if (row.user) {
            out.lastUserRow = r;
            if (const auto found = answer(row.text)) {
                for (const QString &card : cardsForOption.value(found->id))
                    out.asked[card][found->id].insert(found->ask);
                if (found->ask == Ask::Book) {
                    out.booked.removeAll(found->id);
                    out.booked << found->id;
                }
            }
            continue;
        }
        for (const Row::Call &call : row.calls) {
            if (call.name == FlightsTool) {
                if (const auto shown = flights(call.args)) {
                    out.asked[call.id];
                    for (const Flight &f : shown->flights)
                        cardsForOption[f.id] << call.id;
                }
            } else if (call.name == HotelsTool) {
                if (const auto shown = hotels(call.args)) {
                    out.asked[call.id];
                    for (const Hotel &h : shown->hotels)
                        cardsForOption[h.id] << call.id;
                }
            }
        }
    }
    return out;
}

namespace {
QString askedText(const QSet<Ask> &asks) {
    if (asks.contains(Ask::Book))
        return Words::tr("Asked to book");
    if (asks.contains(Ask::WatchPrice))
        return Words::tr("Watching the price");
    return {};
}
// The option of this card you asked to book last, which a new Book on the card replaces.
template <typename T>
const T *lastBooked(const QList<T> &options, const Answers &answers) {
    for (qsizetype i = answers.booked.size() - 1; i >= 0; --i)
        for (const T &o : options)
            if (o.id == answers.booked.at(i))
                return &o;
    return nullptr;
}
} // namespace

QVariantMap flightsView(const Flights &shown, const QString &callId, const Answers &answers, bool followUpsLive) {
    const auto asked = answers.asked.value(callId);
    const Flight *booked = lastBooked(shown.flights, answers);
    QString header = shown.trip;
    if (header.isEmpty() && !shown.flights.isEmpty()) {
        header = shown.flights.first().route();
        for (const Flight &f : shown.flights)
            if (f.route() != header)
                header.clear();
    }
    QVariantList rows;
    for (const Flight &f : shown.flights) {
        QVariantList segments;
        for (const Segment &s : f.segments)
            segments << QVariantMap{{"airline", s.airline}, {"flightNumber", s.flightNumber}, {"route", s.origin + QStringLiteral(" → ") + s.destination},
                                    {"times", timeRange(s.departTime, s.arriveTime)}, {"duration", s.duration}, {"layover", s.layover}};
        const bool other = booked && booked->id != f.id;
        rows << QVariantMap{
            {"id", f.id}, {"airline", f.airline}, {"flightNumber", f.flightNumber}, {"route", f.route()},
            {"times", timeRange(f.departTime, f.arriveTime)}, {"duration", f.duration}, {"stops", f.stopsLabel()},
            {"cabin", f.cabin}, {"fareTier", f.fareTier}, {"priceText", Shopping::price(f.price, f.currency, true)},
            {"wasText", f.was ? Shopping::price(*f.was, f.currency, true) : QString()}, {"badge", f.badge},
            {"carryOn", f.carryOn}, {"checkedBag", f.checkedBag}, {"changeRule", f.changeRule}, {"refundRule", f.refundRule},
            {"segments", segments}, {"why", list(f.why)}, {"caution", list(f.caution)}, {"url", f.url.toString(QUrl::FullyEncoded)},
            {"host", f.url.host()}, {"asked", askedText(asked.value(f.id))},
            {"bookLabel", other ? Words::tr("Book This Instead") : Words::tr("Book")},
            {"bookMessage", message(Ask::Book, f, shown.trip, other ? booked : nullptr)},
            {"watchMessage", message(Ask::WatchPrice, f, shown.trip)}};
    }
    QVariantList follow;
    if (followUpsLive)
        follow = list(shown.followUps);
    return {{"kind", "flights"}, {"callId", callId}, {"note", shown.note}, {"header", header},
            {"relaxed", list(shown.relaxedFilters)}, {"options", rows}, {"followUps", follow}};
}

QVariantMap hotelsView(const Hotels &shown, const QString &callId, const Answers &answers, bool followUpsLive) {
    const auto asked = answers.asked.value(callId);
    const Hotel *booked = lastBooked(shown.hotels, answers);
    QStringList head{shown.location};
    QStringList dates;
    for (const QString &d : {shown.checkIn, shown.checkOut})
        if (!d.isEmpty())
            dates << d;
    head << dates.join(QStringLiteral(" – ")) << shown.guests;
    head.removeAll(QString());
    QVariantList rows;
    for (const Hotel &h : shown.hotels) {
        QVariantList images;
        for (const QUrl &u : h.images)
            images << u.toString(QUrl::FullyEncoded);
        const bool other = booked && booked->id != h.id;
        const QLocale locale;
        rows << QVariantMap{
            {"id", h.id}, {"name", h.name}, {"neighborhood", h.neighborhood}, {"address", h.address},
            {"stars", h.stars ? *h.stars : 0},
            {"ratingText", h.rating ? QStringLiteral("%1/5").arg(locale.toString(*h.rating, 'f', 1))
                                        + (h.reviews && *h.reviews > 0 ? QStringLiteral(" (") + locale.toString(*h.reviews) + QLatin1Char(')') : QString())
                                    : QString()},
            {"nightlyText", h.pricePerNight ? Words::tr("%1/night").arg(Shopping::price(*h.pricePerNight, h.currency, true)) : QString()},
            {"totalText", h.totalPrice ? Words::tr("%1 total").arg(Shopping::price(*h.totalPrice, h.currency, true)) : QString()},
            {"wasText", h.was ? Shopping::price(*h.was, h.currency, true) : QString()},
            {"images", images}, {"image", images.isEmpty() ? QString() : images.first().toString()}, {"badge", h.badge},
            {"cancellation", h.cancellation}, {"freeCancel", h.cancellation.toLower().startsWith(QLatin1String("free cancel"))},
            {"breakfast", h.breakfast}, {"distance", h.distance}, {"amenities", list(h.amenities)},
            {"why", list(h.why)}, {"caution", list(h.caution)}, {"url", h.url.toString(QUrl::FullyEncoded)}, {"host", h.url.host()},
            {"asked", askedText(asked.value(h.id))},
            {"bookLabel", other ? Words::tr("Book This Instead") : Words::tr("Book")},
            {"bookMessage", message(Ask::Book, h, &shown, other ? booked : nullptr)},
            {"watchMessage", message(Ask::WatchPrice, h, &shown)}};
    }
    QVariantList follow;
    if (followUpsLive)
        follow = list(shown.followUps);
    return {{"kind", "hotels"}, {"callId", callId}, {"note", shown.note}, {"header", head.join(QStringLiteral(" · "))},
            {"options", rows}, {"followUps", follow}};
}

} // namespace Travel
