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

// Shopping (HQ's spec 3x-shopping): two tools of the Hermes HQ add-on, show_products and order_card, whose arguments
// the chat draws as cards. The tools wait for nothing: the card is the tool call, and what the person taps goes back
// as an ordinary message whose first line names the product or the order:
//
//     [Hermes HQ shopping p-1a2b3c4d: buy]
//     [Hermes HQ order o-1a2b3c4d: pay]
//
// Everything is read from the chat alone, so a card shows the same state after a restart and on another device. Ids
// are made from the call's own words (the add-on makes the same ones). Reading is lenient: the add-on checks strictly
// and tells the bot what to fix; here a wrong value is left out, and a product without a title, store or link is
// dropped.
namespace Shopping {
inline const QString ProductsTool = QStringLiteral("show_products");
inline const QString OrderTool = QStringLiteral("order_card");
bool isTool(const QString &name);
// Their arguments are kept whole up to this size (twelve products with photos and offers run past the 4 KB kept of
// every other call): the cards draw them.
constexpr int MaxArgsBytes = 256000;
// PUT under the add-on's route says an app that draws these cards uses this computer; until then the add-on keeps
// both tools from its bots. Untold: the add-on has them (shoppingCards) and hasn't heard (shoppingCardsShown).
inline const QString CardsPath = QStringLiteral("/api/plugins/hermes-hq-push/shopping/cards");
bool cardsUntold(const QJsonObject &status);

// A public https link by its spelling: no user, port 443, a dotted name that isn't local, Tailscale or reserved,
// and for a numeric host a public address (HQ's PublicHostPolicy.publicHTTPS).
bool publicHttps(const QUrl &url);
// A payment service's page where the person approves a payment: "Link" or "PayPal", or empty.
QString approvalService(const QUrl &url);
// "Approve in Link": what an approval page's button or link reads.
QString approveLabel(const QString &service);

enum class Stock { In, Out, Preorder, Backorder };

struct Option {
    QString name, value;
};
struct Spec {
    QString label, value;
};
struct Offer {
    QString store;
    QUrl url;
    std::optional<double> price, was;
    Stock stock = Stock::In;
    QString delivery;
};
struct Product {
    QString id, title, store;
    QUrl url;
    std::optional<double> price, was;
    QString currency = QStringLiteral("USD");
    QList<QUrl> images;
    QString brand;
    std::optional<double> rating;
    std::optional<qint64> reviews;
    QString badge;
    Stock stock = Stock::In;
    QString delivery;
    QStringList why, caution;
    QList<Option> options;
    QList<Spec> specs;
    QList<Offer> offers;
    bool buyable() const { return stock != Stock::Out; }
};
struct Products {
    QString note;
    QList<Product> products;
    QStringList followUps;
};
struct Item {
    QString title, detail;
    int qty = 1;
    std::optional<double> price;
    QUrl image, url;
};
struct Charge {
    QString label;
    double amount = 0;
};
struct Order {
    QString id, store;
    QUrl site;
    QList<Item> items;
    QList<Charge> charges;
    double total = 0;
    QString currency = QStringLiteral("USD");
    QString shipName, shipAddress, payWith, arrives, note;
    QUrl approveUrl; // a Link or PayPal page where the person approves it; empty otherwise
    QString approveService() const { return approvalService(approveUrl); }
};

std::optional<Products> products(const QJsonObject &args);
std::optional<Order> order(const QJsonObject &args);

// "p-" and the first 8 hex digits of SHA-256 over title\nstore\nurl, each trimmed.
QString productId(const QString &title, const QString &store, const QString &url);
// "o-" and the first 8 hex digits of SHA-256 over store\ntotal\ncurrency\n and each item's "qty x title".
QString orderId(const QString &store, double total, const QString &currency, const QList<Item> &items);

// "$129.99", as the bot reads it; `display` drops a whole amount's ".00" for a card's label.
QString price(double amount, const QString &currency, bool display = false);

enum class Ask { Buy, WatchStock, WatchPrice };
enum class Answer { Pay, Cancel };
// Expired: an order card left waiting a day (HQ's lapse); the add-on has lapsed it, so a Pay would place nothing.
enum class State { Waiting, Approved, Cancelled, Replaced, Expired };
constexpr double OrderLapse = 24 * 60 * 60;

QString buyMessage(const Product &p);
QString watchStockMessage(const Product &p);
QString watchPriceMessage(const Product &p); // empty for a product with no price
QString payMessage(const Order &o);
QString cancelMessage(const Order &o);

struct ProductAnswer {
    QString id;
    Ask ask;
};
struct OrderAnswer {
    QString id;
    Answer answer;
};
std::optional<ProductAnswer> productAnswer(const QString &text);
std::optional<OrderAnswer> orderAnswer(const QString &text);
// Your bubble's words for an answer (the card above it shows the rest): "Buy: Trail Runner 2", "Pay $140.39".
QString bubbleWords(const QString &text);

// One message of the chat, as the answers are read from it.
struct Row {
    bool user = false;
    bool streaming = false;
    QString text;
    // An assistant row's calls of the two tools, in order: {id, name, args}.
    struct Call {
        QString id, name;
        QJsonObject args;
    };
    QList<Call> calls;
    double at = 0; // seconds since 1970, 0 when unknown
};
struct Answers {
    QMap<QString, QSet<Ask>> asked;      // product id → what you asked for it
    QMap<QString, State> orderStates;    // order call id → how its card stands
    int lastUserRow = -1;
    QList<Product> shown;                // every product the chat has shown, oldest first
};
// A Buy counts as asked only while it's in flight: once a finished reply follows it with no order card waiting, Buy
// is offered again. A watch stays asked. Each Pay or Cancel answers the newest matching order card before it; a
// waiting card with a newer order card after it is replaced.
// `now` in seconds since 1970; 0 reads the clock.
Answers answers(const QList<Row> &rows, double now = 0);

// The product page an order line opens, as HQ picks it: the shown product at the line's own link; else the shown
// product of that name from that store (at the line's link, if it has one); else a page made from the line's own
// link; else, when the line has no link, a shown product of that name where the order or the product names no store.
// The line's price and options (from its detail, "Navy, M" or "Color: Navy") go on the page. The order's checkout
// is not the line's page: a line with neither opens nothing.
std::optional<Product> lineProduct(const Item &item, const Order &order, const QList<Product> &shown);

// The line a settled order card shows; empty while it waits.
QString status(State state, const Order &o);
// The quiet line on a product's page once you asked for it.
QString askedText(const QSet<Ask> &asks);

// What QML draws: a products card or an order card, with the messages its buttons send.
QVariantMap productsView(const Products &shown, const QString &callId, const Answers &answers, bool followUpsLive);
QVariantMap orderView(const Order &o, const QString &callId, const Answers &answers);
} // namespace Shopping
