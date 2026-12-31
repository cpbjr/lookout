// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <optional>

// Travel cards (HQ's TravelCards): two tools of the Hermes HQ add-on, show_flights and show_hotels, drawn in the chat
// like the shopping cards. Book and Watch Price go back as ordinary messages whose first line names the option:
//
//     [Hermes HQ travel f-1a2b3c4d: book]
//
// so a card reads the same after a restart. Nothing is booked from here: the bot takes a booking to the last step
// and confirms the total before it pays.
namespace Travel {
inline const QString FlightsTool = QStringLiteral("show_flights");
inline const QString HotelsTool = QStringLiteral("show_hotels");
bool isTool(const QString &name);
constexpr int MaxArgsBytes = 256000;
inline const QString CardsPath = QStringLiteral("/api/plugins/hermes-hq-push/travel/cards");
bool cardsUntold(const QJsonObject &status);

struct Segment {
    QString airline, flightNumber, origin, destination, departTime, arriveTime, duration, layover;
};
struct Flight {
    QString id, airline, flightNumber, origin, destination, departTime, arriveTime, duration;
    std::optional<int> stops; // unknown when the bot didn't say and the segments don't tell
    QString stopSummary, cabin, fareTier;
    double price = 0;
    std::optional<double> was;
    QString currency = QStringLiteral("USD");
    QUrl url;
    QString badge, carryOn, checkedBag, changeRule, refundRule;
    QList<Segment> segments;
    QStringList why, caution;
    QString route() const;
    QString stopsLabel() const;
};
struct Flights {
    QString note, trip;
    QStringList relaxedFilters;
    QList<Flight> flights;
    QStringList followUps;
};
struct Hotel {
    QString id, name, neighborhood, address;
    std::optional<int> stars;
    std::optional<double> rating, pricePerNight, totalPrice, was;
    std::optional<qint64> reviews;
    QString currency = QStringLiteral("USD");
    QUrl url;
    QList<QUrl> images;
    QString badge, cancellation, breakfast, distance;
    QStringList amenities, why, caution;
};
struct Hotels {
    QString note, location, checkIn, checkOut, guests;
    QList<Hotel> hotels;
    QStringList followUps;
};

std::optional<Flights> flights(const QJsonObject &args);
std::optional<Hotels> hotels(const QJsonObject &args);
QString flightId(const QString &airline, const QString &origin, const QString &destination, const QString &depart, const QString &url);
QString hotelId(const QString &name, const QString &address, const QString &url);

enum class Ask { Book, WatchPrice };
// `instead`: the option of the same card you asked to book before, which this one replaces.
QString message(Ask ask, const Flight &flight, const QString &trip = {}, const Flight *instead = nullptr);
QString message(Ask ask, const Hotel &hotel, const Hotels *trip = nullptr, const Hotel *instead = nullptr);

struct Answer {
    QString id;
    Ask ask;
};
std::optional<Answer> answer(const QString &text);
// Your bubble's words: "Book: Example Air SFO → JFK (08:15 – 16:45) for $348", "Watch price: Harbor Inn …".
QString bubbleWords(const QString &text);

struct Row {
    bool user = false;
    QString text;
    struct Call {
        QString id, name;
        QJsonObject args;
    };
    QList<Call> calls;
};
struct Answers {
    // Card call id → option id → what you asked of it on that card; option id → the newest Book.
    QMap<QString, QMap<QString, QSet<Ask>>> asked;
    QStringList booked; // option ids you asked to book, oldest first
    int lastUserRow = -1;
};
Answers answers(const QList<Row> &rows);

QVariantMap flightsView(const Flights &shown, const QString &callId, const Answers &answers, bool followUpsLive);
QVariantMap hotelsView(const Hotels &shown, const QString &callId, const Answers &answers, bool followUpsLive);
} // namespace Travel
