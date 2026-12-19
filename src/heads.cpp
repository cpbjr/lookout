// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "heads.h"

#include <QHash>
#include <QPainter>
#include <QSvgRenderer>
#include <QtMath>
#include <algorithm>
#include <functional>

namespace Heads {

namespace {
constexpr double Unit = 300;
constexpr double Tau = 2 * M_PI;

double jsRound(double v) { return std::floor(v + 0.5); }
double n1(double v) { return jsRound(v * 10) / 10; }
double n3(double v) { return jsRound(v * 1000) / 1000; }

// HQ's tones (robot.ts TONES): the panel and the accent of each colour; retired ones draw as their stand-ins.
struct Tone { quint32 panel, accent; };
const QHash<QString, Tone> &tones() {
    static const QHash<QString, Tone> table{
        {"ink", {0xF7F5F0, 0x2EC4B6}}, {"mint", {0xBDEEDF, 0x078267}}, {"teal", {0xAEE6EE, 0x057E93}},
        {"sky", {0xBCD9FF, 0x2770D9}}, {"lilac", {0xD7CCFF, 0x795CDF}}, {"pink", {0xFFC7E1, 0xCC3582}},
        {"coral", {0xFFC4B6, 0xCD422C}}, {"peach", {0xFFDAB6, 0xC15003}}, {"butter", {0xFFDAB6, 0xC15003}},
        {"lime", {0xB3E8C6, 0x03843C}}, {"paper", {0xE7E1D3, 0xEFE9DB}}, {"red", {0xF9B8B7, 0xDE2627}},
        {"grass", {0xB3E8C6, 0x03843C}}, {"forest", {0xB0CEBF, 0x23784E}}, {"cobalt", {0xB4C4FF, 0x2E5BFF}},
        {"denim", {0xB8C4E0, 0x3A5BA8}}, {"grape", {0xD0B8F9, 0x7C3AED}}, {"plum", {0xD5BAD9, 0x8A3F96}},
        {"magenta", {0xF4AFD5, 0xD91585}}, {"rose", {0xFFC7E1, 0xCC3582}}, {"wine", {0xE3B4C2, 0xB03055}},
        {"caramel", {0xD5C2B7, 0x8A5638}}, {"cocoa", {0xD5C2B7, 0x8A5638}}, {"slate", {0xCACED4, 0x6B7688}}};
    return table;
}
QString hex(quint32 rgb) { return QStringLiteral("#%1").arg(rgb, 6, 16, QLatin1Char('0')).toUpper(); }

const QStringList Forms{"round", "blob", "square", "pill", "triangle", "hex", "cloud", "drop", "star", "heart"};
const QStringList Looks{"slits", "dots", "ovals", "googly", "happy", "sleepy", "stars", "hearts"};
const QStringList Specs{"none", "shades", "aviators", "round", "monocle"};
const QStringList Mouths{"none", "smile", "open", "cat", "grille"};
const QStringList Tiles{"dark", "light", "color", "none"};

using Points = QList<QPointF>;
Points around(int count, const std::function<QPointF(double)> &at) {
    Points out;
    for (int i = 0; i < count; ++i)
        out << at(double(i) / count * Tau - M_PI / 2);
    return out;
}
Points sampled(int count, const std::function<QPointF(double)> &at) {
    Points out;
    for (int i = 0; i < count; ++i)
        out << at(double(i) / count * Tau);
    return out;
}
Points ring(int count, const std::function<double(int)> &reach, double dy = 0) {
    Points out;
    for (int i = 0; i < count; ++i) {
        const double a = -M_PI / 2 + i * Tau / count;
        out << QPointF(std::cos(a) * reach(i), std::sin(a) * reach(i) + dy);
    }
    return out;
}
Points rounded(const Points &corners, double cut) {
    Points out;
    const int n = int(corners.size());
    for (int i = 0; i < n; ++i) {
        const QPointF p = corners[i], a = corners[(i + n - 1) % n], b = corners[(i + 1) % n];
        out << p + (a - p) * cut << p + (b - p) * cut;
    }
    return out;
}
Points superellipse(double w, double h, double power, int count) {
    return around(count, [=](double t) {
        const double c = std::cos(t), s = std::sin(t);
        const auto sgn = [](double v) { return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0; };
        return QPointF(sgn(c) * std::pow(std::abs(c), power) * w, sgn(s) * std::pow(std::abs(s), power) * h);
    });
}
Points wobble(const Points &points, int seed, double amount) {
    const double a = (seed % 997) / 997.0 * Tau, b = (seed % 613) / 613.0 * Tau;
    Points out;
    for (const QPointF &p : points) {
        const double t = std::atan2(p.y(), p.x()), k = 1 + amount * (std::sin(3 * t + a) * 0.6 + std::sin(5 * t + b) * 0.4);
        out << p * k;
    }
    return out;
}
Points cloud() {
    struct Puff { double cx, cy, r; };
    const Puff puffs[] = {{-0.58, -0.02, 0.44}, {-0.14, -0.36, 0.5}, {0.4, -0.26, 0.44}, {0.72, 0.08, 0.36}};
    const QPointF origin(0, 0.12);
    return around(72, [&](double t) {
        const double dx = std::cos(t), dy = std::sin(t);
        double reach = 1 / std::sqrt((dx / 0.98) * (dx / 0.98) + (dy / 0.4) * (dy / 0.4));
        for (const Puff &puff : puffs) {
            const double x = puff.cx - origin.x(), y = puff.cy - origin.y(), b = dx * x + dy * y, q = b * b - (x * x + y * y - puff.r * puff.r);
            if (q >= 0)
                reach = std::max(reach, b + std::sqrt(q));
        }
        return QPointF(origin.x() + dx * reach, origin.y() + dy * reach);
    });
}

struct Shape {
    Points outline;
    double fx, fy, size;
};
Shape form(const QString &name, int seed) {
    if (name == QLatin1String("blob"))
        return {wobble(around(40, [](double t) { return QPointF(std::cos(t) * 1.05, std::sin(t) * 0.9 + 0.03); }), seed, 0.08), 0, -0.04, 1};
    if (name == QLatin1String("square"))
        return {superellipse(0.93, 0.93, 0.3, 48), 0, -0.04, 1};
    if (name == QLatin1String("pill")) {
        Points out;
        for (const double side : {-1.0, 1.0})
            for (int i = 0; i <= 12; ++i) {
                const double a = side * M_PI / 2 + i * M_PI / 12;
                out << QPointF(-side * 0.42 + std::cos(a) * 0.66, std::sin(a) * 0.66);
            }
        return {out, 0, -0.02, 0.92};
    }
    if (name == QLatin1String("triangle"))
        return {rounded({QPointF(0, -1.04), QPointF(1.06, 0.78), QPointF(-1.06, 0.78)}, 0.24), 0, 0.3, 0.86};
    if (name == QLatin1String("hex"))
        return {rounded(ring(6, [](int) { return 1.0; }), 0.2), 0, -0.02, 1};
    if (name == QLatin1String("cloud")) {
        Points out;
        for (const QPointF &p : cloud())
            out << QPointF(p.x() * 1.04 - 0.06, p.y() * 1.04 + 0.14);
        return {out, -0.02, 0.1, 0.92};
    }
    if (name == QLatin1String("drop"))
        return {sampled(48, [](double t) { return QPointF(1.04 * std::sin(t) * std::pow(std::sin(t / 2), 0.8), -std::cos(t) * 1.06 - 0.08); }),
                0, 0.34, 0.9};
    if (name == QLatin1String("star"))
        return {rounded(ring(10, [](int i) { return i % 2 == 1 ? 0.58 : 1.08; }, 0.08), 0.18), 0, 0.12, 0.78};
    if (name == QLatin1String("heart"))
        return {sampled(48, [](double t) {
                    const double s = std::sin(t);
                    return QPointF(s * s * s * 1.02, -(13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t)) / 16 - 0.12);
                }),
                -0.04, 0.08, 0.9};
    return {around(40, [](double t) { return QPointF(std::cos(t), std::sin(t)); }), 0, -0.04, 1};
}

// A closed Catmull-Rom spline through the points: its path data (integer coordinates, as HQ writes it) and a dense
// outline, six samples a segment, for the placement.
QString spline(const Points &p, Points *dense) {
    const int count = int(p.size());
    const auto r = [](double v) { return js(jsRound(v)); };
    QString d = QStringLiteral("M") + r(p[0].x()) + QLatin1Char(' ') + r(p[0].y());
    for (int i = 0; i < count; ++i) {
        const QPointF p0 = p[(i - 1 + count) % count], p1 = p[i], p2 = p[(i + 1) % count], p3 = p[(i + 2) % count];
        const QPointF c1 = p1 + (p2 - p0) / 6, c2 = p2 - (p3 - p1) / 6;
        d += QStringLiteral("C%1 %2 %3 %4 %5 %6").arg(r(c1.x()), r(c1.y()), r(c2.x()), r(c2.y()), r(p2.x()), r(p2.y()));
        if (dense)
            for (int step = 0; step < 6; ++step) {
                const double t = step / 6.0, u = 1 - t;
                *dense << p1 * (u * u * u) + c1 * (3 * u * u * t) + c2 * (3 * u * t * t) + p2 * (t * t * t);
            }
    }
    return d + QLatin1Char('Z');
}

QString pathData(const Points &points) {
    QStringList parts;
    for (const QPointF &p : points)
        parts << js(n1(p.x())) + QLatin1Char(' ') + js(n1(p.y()));
    return QStringLiteral("M") + parts.join(QLatin1Char('L')) + QLatin1Char('Z');
}
const QString &starPath() {
    static const QString d = [] {
        Points points;
        for (int i = 0; i < 10; ++i) {
            const double a = -M_PI / 2 + i * M_PI / 5, r = i % 2 == 1 ? 24.0 : 54.0;
            points << QPointF(std::cos(a) * r, std::sin(a) * r);
        }
        return pathData(points);
    }();
    return d;
}
const QString &heartPath() {
    static const QString d = pathData(sampled(28, [](double t) {
        const double s = std::sin(t);
        return QPointF(s * s * s * 51, 3 - (13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t)) / 16 * 51);
    }));
    return d;
}

const char *Frame = "M350 0h324c101 0 151 0 205 17 60 22 106 68 128 128 17 54 17 104 17 205v324c0 101 0 151-17 205-22 60-68 106-128 128-54 17-104 17-205 17h-324c-101 0-151 0-205-17-60-22-106-68-128-128-17-54-17-104-17-205v-324c0-101 0-151 17-205 22-60 68-106 128-128 54-17 104-17 205-17z";
const char *Panel = "M322 54h380c77 0 116 0 157 13 46 17 81 52 98 98 13 41 13 80 13 157v380c0 77 0 116-13 157-17 46-52 81-98 98-41 13-80 13-157 13h-380c-77 0-116 0-157-13-46-17-81-52-98-98-13-41-13-80-13-157v-380c0-77 0-116 13-157 17-46 52-81 98-98 41-13 80-13 157-13z";
} // namespace

QString js(double value) {
    if (value == 0)
        return QStringLiteral("0");
    if (value == std::round(value) && std::abs(value) < 1e15)
        return QString::number(qint64(value));
    return QString::number(value, 'g', 15);
}

quint32 nameHash(const QString &profile) {
    QString key = profile.trimmed().toLower();
    if (key.isEmpty())
        key = QStringLiteral("default");
    quint32 h = 2166136261u;
    for (const char32_t c : key.toUcs4()) {
        h ^= quint32(c);
        h *= 16777619u;
    }
    return h ? h : 1;
}

Head defaultHead(const QString &profile) {
    static const QStringList colours{"red", "coral", "peach", "butter", "lime", "grass", "mint", "teal", "sky", "cobalt", "lilac",
                                     "grape", "rose", "pink", "magenta", "plum", "denim", "forest", "wine", "cocoa", "caramel"};
    const quint32 hash = nameHash(profile);
    // HQ's mulberry32: the first number picks the form.
    quint32 state = hash;
    state += 0x6D2B79F5u;
    quint32 t = (state ^ (state >> 15)) * (1u | state);
    t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
    const double rand = double(t ^ (t >> 14)) / 4294967296.0;
    static const QStringList forms{"round", "blob", "square", "pill", "hex", "cloud"};
    Head head;
    head.color = colours.at(int(hash % 21));
    head.seed = int(hash % 2147483647u);
    if (head.seed == 0)
        head.seed = 1;
    head.form = forms.at(int(std::floor(rand * 6)));
    return head;
}

std::optional<Head> parse(const QJsonObject &raw) {
    const QString theme = raw.value("theme").toString();
    if (theme != QLatin1String("shape"))
        return std::nullopt;
    const auto pick = [&raw](const char *key, const QStringList &allowed, const QString &fallback) {
        const QString value = raw.value(QLatin1String(key)).toString();
        return allowed.contains(value) ? value : fallback;
    };
    Head head;
    const QString colour = raw.value("color").toString();
    head.color = tones().contains(colour) ? colour : QStringLiteral("mint");
    head.form = pick("form", Forms, QStringLiteral("round"));
    head.look = pick("look", Looks, QStringLiteral("slits"));
    head.specs = pick("specs", Specs, QStringLiteral("none"));
    head.mouth = pick("mouth", Mouths, QStringLiteral("none"));
    head.tile = pick("tile", Tiles, QStringLiteral("dark"));
    head.blush = raw.value("blush").toBool() && raw.value("blush").isBool();
    const double seed = raw.value("seed").toDouble(1);
    head.seed = int(std::clamp(std::floor(seed), 1.0, 2147483647.0));
    // Older saved heads: no mouth or blush before v5, no board before v6.
    const int version = raw.value("v").toInt(0);
    if (version < 5) {
        head.mouth = QStringLiteral("none");
        head.blush = false;
    }
    if (version < 6)
        head.tile = QStringLiteral("none");
    return head;
}

Head forProfile(const QString &profile, const QJsonObject &uiMeta) {
    if (const auto saved = parse(uiMeta.value("dispatch-head").toObject()))
        return *saved;
    return defaultHead(profile);
}

Picture draw(const Head &head, const QString &state, bool compact, std::optional<bool> dark) {
    const bool darkBoard = head.tile == QLatin1String("dark"), bare = head.tile == QLatin1String("none");
    const Tone tone = tones().value(head.color, tones().value("mint"));
    quint32 fill = tone.accent;
    if (head.color == QLatin1String("ink"))
        fill = darkBoard || (bare && dark == true) ? 0xF4F4F2 : 0x0A0A0A;
    else if (head.color == QLatin1String("paper"))
        fill = darkBoard || bare ? 0xEFE9DB : head.tile == QLatin1String("color") ? 0xFFFDF8 : 0xD9D0BD;
    std::optional<quint32> rim;
    if (bare && (head.color == QLatin1String("paper") || (head.color == QLatin1String("ink") && !dark.has_value())))
        rim = head.color == QLatin1String("ink") ? 0x636366u : 0xB8AD95u;

    const Shape shape = form(head.form, head.seed);
    Points mapped;
    for (const QPointF &p : shape.outline)
        mapped << QPointF(512 + p.x() * Unit, 512 + p.y() * Unit);
    Picture picture;
    Points dense;
    picture.outline = spline(mapped, &dense);

    // The pose: where the eyes look and how they lean.
    double atX = 0.3, atY = -0.28, leanL = -20, leanR = -20;
    if (state == QLatin1String("thinking") || state == QLatin1String("speaking")) {
        atX = 0; atY = 0.02; leanL = leanR = 0;
    } else if (state == QLatin1String("done")) {
        atX = 0; atY = -0.08; leanL = 24; leanR = -24;
    } else if (state == QLatin1String("offline")) {
        atX = 0; atY = 0.1; leanL = leanR = 90;
    }
    const bool flat = state == QLatin1String("offline");
    const QString look = flat ? QStringLiteral("slits") : head.look;
    const double narrow = state == QLatin1String("thinking") || state == QLatin1String("speaking") ? 0.86 : 1;
    const double bold = compact ? 1.2 : 1, size = shape.size, s = Unit * size;
    const bool googly = look == QLatin1String("googly"), glasses = head.specs != QLatin1String("none");
    const double gap = (glasses ? 0.26 : googly ? 0.24 : 0.2) * s;
    const double cx = 512 + (shape.fx + atX * size) * Unit, cy = 512 + (shape.fy + atY * size) * Unit;
    const quint32 ink = dark == true || head.color == QLatin1String("paper") || fill == 0xF4F4F2 ? 0x1A1A1A : 0xFFFFFF;
    const QString inkHex = hex(ink);

    const auto place = [](double x, double y, double k, const QString &body, double turn = 0) {
        QString steps = QStringLiteral("translate(%1 %2) scale(%3)").arg(js(n1(x)), js(n1(y)), js(n3(k)));
        if (turn != 0)
            steps += QStringLiteral(" rotate(%1)").arg(js(n1(turn)));
        return QStringLiteral("<g transform=\"%1\">%2</g>").arg(steps, body);
    };
    const auto eye = [&](double side) {
        const double x = n1(cx + side * gap), y = n1(cy), lean = side < 0 ? leanL : leanR;
        const double w = 0.15 * s * bold, h = (flat ? 0.28 : 0.38 * narrow) * s;
        if (look == QLatin1String("dots"))
            return QStringLiteral("<circle cx=\"%1\" cy=\"%2\" r=\"%3\"/>").arg(js(x), js(y), js(n1(0.11 * s * bold)));
        if (look == QLatin1String("ovals"))
            return QStringLiteral("<ellipse cx=\"%1\" cy=\"%2\" rx=\"%3\" ry=\"%4\" transform=\"rotate(%5 %1 %2)\"/>")
                .arg(js(x), js(y), js(n1(0.11 * s * bold)), js(n1(0.19 * s * narrow)), js(lean / 2));
        if (googly)
            return place(x, y, size,
                         QStringLiteral("<circle r=\"51\" fill=\"#FFFFFF\" stroke=\"%1\" stroke-width=\"%2\"/>"
                                        "<circle cx=\"%3\" cy=\"%4\" r=\"%5\" fill=\"#1A1A1A\"/>")
                             .arg(inkHex, js(9 * bold), js(n1(atX * 60)), js(n1(atY * 60)), js(n1(25.5 * bold))));
        if (look == QLatin1String("happy"))
            return place(x, y, size * bold, QStringLiteral("<path d=\"M-39 15Q0-48 39 15\" fill=\"none\" stroke=\"%1\" stroke-width=\"24\" "
                                                           "stroke-linecap=\"round\"/>").arg(inkHex));
        if (look == QLatin1String("sleepy"))
            return place(x, y, size * bold, QStringLiteral("<path d=\"M-42-9A42 33 0 0 0 42-9Z\"/>"));
        if (look == QLatin1String("stars"))
            return place(x, y, size * bold, QStringLiteral("<path d=\"%1\"/>").arg(starPath()), lean / 2);
        if (look == QLatin1String("hearts"))
            return place(x, y, size * bold, QStringLiteral("<path d=\"%1\" fill=\"#FF4D8D\"/>").arg(heartPath()));
        return QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"%5\" transform=\"rotate(%6 %7 %8)\"/>")
            .arg(js(n1(x - w / 2)), js(n1(y - h / 2)), js(n1(w)), js(n1(h)), js(n1(w / 2)), js(lean), js(x), js(y));
    };
    const auto bridge = [](const QString &colour) {
        return QStringLiteral("<path d=\"M-18-30Q0-48 18-30\" fill=\"none\" stroke=\"%1\" stroke-width=\"16.5\" stroke-linecap=\"round\"/>").arg(colour);
    };
    QString face;
    if (head.specs == QLatin1String("shades")) {
        face = place(cx, cy, size, QStringLiteral("<path d=\"M-144-45H-12V6Q-12 51-63 51H-93Q-144 51-144 6ZM12-45H144V6Q144 51 93 51H63Q12 51 12 6Z\" "
                                                  "fill=\"#111318\"/><path d=\"M-117-18l24-16.5M39-18l24-16.5\" stroke=\"#FFFFFF\" "
                                                  "stroke-opacity=\".6\" stroke-width=\"12\" stroke-linecap=\"round\"/>") + bridge("#111318"));
    } else if (head.specs == QLatin1String("aviators")) {
        face = place(cx, cy, size, QStringLiteral("<path d=\"M18-42H138Q147 36 87 57Q21 51 18-42ZM-18-42H-138Q-147 36-87 57Q-21 51-18-42Z\" "
                                                  "fill=\"#26323F\" stroke=\"#F5C542\" stroke-width=\"10.5\" stroke-linejoin=\"round\"/>"
                                                  "<path d=\"M-48-21l-18-12M48-21l18-12\" stroke=\"#FFFFFF\" stroke-opacity=\".5\" "
                                                  "stroke-width=\"10.5\" stroke-linecap=\"round\"/>") + bridge("#F5C542"));
    } else {
        picture.eyes << eye(-1) << eye(1);
        face = picture.eyes.join(QString());
    }
    const auto lens = [](double x, const QString &colour) {
        return QStringLiteral("<circle cx=\"%1\" r=\"66\" fill=\"#FFFFFF\" fill-opacity=\".18\" stroke=\"%2\" stroke-width=\"15\"/>").arg(js(x), colour);
    };
    QString under;
    if (head.blush) {
        const double cheek = n1(gap / size + 42);
        under += place(cx, cy, size, QStringLiteral("<g fill=\"#FF7FA8\" opacity=\".8\"><ellipse cx=\"%1\" cy=\"66\" rx=\"30\" ry=\"18\"/>"
                                                    "<ellipse cx=\"%2\" cy=\"66\" rx=\"30\" ry=\"18\"/></g>").arg(js(-cheek), js(cheek)));
    }
    if (head.mouth != QLatin1String("none")) {
        const QString line = QStringLiteral("fill=\"none\" stroke=\"%1\" stroke-width=\"%2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"")
                                 .arg(inkHex, js(n1(19.5 * bold)));
        QString body = head.mouth == QLatin1String("smile") ? QStringLiteral("<path d=\"M-48 0Q0 48 48 0\" %1/>").arg(line)
                     : head.mouth == QLatin1String("open")  ? QStringLiteral("<ellipse cy=\"9\" rx=\"22.5\" ry=\"27\" fill=\"%1\"/>").arg(inkHex)
                     : head.mouth == QLatin1String("cat")   ? QStringLiteral("<path d=\"M-48 0Q-24 30 0 0Q24 30 48 0\" %1/>").arg(line)
                                                           : QStringLiteral("<path d=\"M-30 6h60\" %1/>").arg(line);
        under += place(cx, cy + (googly || glasses ? 0.36 : 0.32) * s, size, body);
    }
    if (head.specs == QLatin1String("round"))
        under += place(cx, cy, size, lens(-78, inkHex) + lens(78, inkHex)
                                         + QStringLiteral("<path d=\"M-15-30Q0-48 15-30\" fill=\"none\" stroke=\"%1\" stroke-width=\"15\" "
                                                          "stroke-linecap=\"round\"/>").arg(inkHex));
    else if (head.specs == QLatin1String("monocle"))
        under += place(cx, cy, size, lens(78, QStringLiteral("#F5C542"))
                                         + QStringLiteral("<path d=\"M123 48q42 78 6 144\" fill=\"none\" stroke=\"#F5C542\" stroke-width=\"7.5\"/>"));

    // Bare: scaled to fill the square; on a board, drawn as it is (hats, which would shrink it, aren't drawn).
    QString body = QStringLiteral("<path d=\"%1\" fill=\"%2\"%3/>%4<g fill=\"%5\">%6</g>")
                       .arg(picture.outline, hex(fill),
                            rim ? QStringLiteral(" stroke=\"%1\" stroke-width=\"14\"").arg(hex(*rim)) : QString(), under, inkHex, face);
    if (bare) {
        double left = dense[0].x(), right = left, top = dense[0].y(), bottom = top;
        for (const QPointF &p : std::as_const(dense)) {
            left = std::min(left, p.x()); right = std::max(right, p.x());
            top = std::min(top, p.y()); bottom = std::max(bottom, p.y());
        }
        const double k = std::min(984 / (right - left), 984 / (bottom - top));
        picture.placement = QStringLiteral("%1 0 0 %1 %2 %3").arg(js(n3(k)), js(n1(512 - k * (left + right) / 2)), js(n1(512 - k * (top + bottom) / 2)));
        body = QStringLiteral("<g transform=\"matrix(%1)\">%2</g>").arg(picture.placement, body);
    } else {
        const QString panel = darkBoard ? QStringLiteral("#1C1C1E") : head.tile == QLatin1String("color") ? hex(tone.panel) : QStringLiteral("#F7F5F0");
        body = QStringLiteral("<path d=\"%1\" fill=\"%2\"/><path d=\"%3\" fill=\"%4\"/><clipPath id=\"panel\"><path d=\"%3\"/></clipPath>"
                              "<g clip-path=\"url(#panel)\">%5</g>")
                   .arg(QLatin1String(Frame), darkBoard ? QStringLiteral("#000000") : QStringLiteral("#0A0A0A"), QLatin1String(Panel), panel, body);
    }
    picture.svg = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1024 1024\">%1</svg>").arg(body);
    return picture;
}

QImage render(const Head &head, int side, const QString &state, bool dark) {
    side = std::clamp(side, 8, 1024);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QSvgRenderer renderer(draw(head, state, side < 64, dark).svg.toUtf8());
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, QRectF(0, 0, side, side));
    return image;
}

} // namespace Heads
