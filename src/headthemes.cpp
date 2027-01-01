// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
//
// HQ 2's head themes, ported from Hermes HQ's v2/src/hq/heads (render.ts, hq.ts, robot.ts, parts.ts, matrix.ts;
// GNU GPL v3) so that each picture's markup comes out as HQ's own, byte for byte. hq-art.json is HQ's, unchanged.
// tests/fixtures/heads/reference.json holds HQ's pictures for the tests to hold this to.
#include "heads.h"

#include <QColor>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRectF>
#include <QRegularExpression>
#include <QtMath>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace Heads {

namespace {
constexpr double Tau = 2 * M_PI;
using Point = std::array<double, 2>;
using Points = QList<Point>;

double jsRound(double v) { return std::floor(v + 0.5); }
QString N(double v) { return js(v); }
// parts.ts's n: a whole number. render.ts's n: one decimal.
QString whole(double v) { return js(jsRound(v)); }
QString tenth(double v) { return js(jsRound(v * 10) / 10); }
double sign(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

const QJsonObject &art() {
    static const QJsonObject loaded = [] {
        QFile file(QStringLiteral(":/heads/hq-art.json"));
        file.open(QIODevice::ReadOnly);
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    return loaded;
}

// ---- parts.ts --------------------------------------------------------------------------------------------
const char *Frame = "M350 0h324c101 0 151 0 205 17 60 22 106 68 128 128 17 54 17 104 17 205v324c0 101 0 151-17 205-22 60-68 106-128 128-54 17-104 17-205 17h-324c-101 0-151 0-205-17-60-22-106-68-128-128-17-54-17-104-17-205v-324c0-101 0-151 17-205 22-60 68-106 128-128 54-17 104-17 205-17z";
const char *Panel = "M322 54h380c77 0 116 0 157 13 46 17 81 52 98 98 13 41 13 80 13 157v380c0 77 0 116-13 157-17 46-52 81-98 98-41 13-80 13-157 13h-380c-77 0-116 0-157-13-46-17-81-52-98-98-13-41-13-80-13-157v-380c0-77 0-116 13-157 17-46 52-81 98-98 41-13 80-13 157-13z";
const char *Dome = "M600 199c99 3 198 34 252 123 28 46 41 103 44 156 4 55-2 110-32 158-14 23-34 45-58 61-49 33-147 51-206 60-34 5-67 8-100 10-32 2-64 6-95 5-69-1-95-5-153-44-21-14-41-29-56-48-34-42-47-95-49-148-1-28 0-56 6-84 14-65 40-105 90-148 18-16 35-27 57-38 74-37 217-65 300-63z";
const char *Visor = "M725 364c13-1 22-2 33-1 10 0 21 3 31 7 45 16 69 50 80 95 3 14 6 30 8 45 4 34-1 64-21 92-19 28-48 44-79 55-17 5-41 10-62 15-20 5-41 11-61 15-42 8-83 14-125 18-21 3-46 6-63 6-58 3-109-18-135-72-4-10-7-22-10-31-3-15-6-31-8-46-5-45 7-86 43-116 17-15 36-22 58-27 17-4 42-8 62-11 42-8 83-15 125-22 21-4 41-7 62-11 21-4 45-9 62-11z";
const char *Shoulders = "M205 1034l7-34c7-26 13-51 24-75 15-32 35-60 64-82 26-19 60-33 92-40 61-14 160-13 223-6 19 2 36 4 53 9 78 22 129 76 154 152 5 14 7 28 10 42l8 34z";
const char *Neck = "M410 728c26-20 163-25 186-6 11 9 4 28 6 40 2 9 3 17 6 24 3 7 13 16 10 20-4 7-43-1-63 0-19 1-37 4-55 7-18 3-37 8-55 13-18 6-45 25-53 20-10-6 3-67 6-78 3-14 0-31 12-40z";
const char *ShoulderLights = "M240 968c20-48 36-86 79-118 13-10 27-18 41-26-53 20-87 41-108 96-6 16-9 31-12 48zM352 858c64-25 136-50 205-54 23-1 47 1 71 2-24-4-47-8-71-8-24-1-48 3-72 8-49 11-89 28-133 52zM503 968c9-34 15-72 43-98 12-11 30-18 46-24 17-6 35-10 53-11 17-1 36 1 52 7 16 5 31 17 44 29 13 11 25 26 35 41 9 15 14 33 21 50-5-18-8-37-16-53-9-16-21-32-34-45-13-13-29-26-46-32-36-14-77-9-112 5-17 6-36 15-49 27-12 13-21 32-27 50-6 17-7 36-10 54z";
const char *NeckLightA = "M522 772c9 1 17 1 26 0 41-1 35-9 49 32 1-4 2-9 2-13 0-29-16-30-39-27-13 2-25 4-38 8z";
const char *NeckLightB = "M414 772c-9 14-13 30-11 46 10-14 15-29 11-46z";
const char *Tuft = "M262 302l26-13 16-7 23-12 9-3 28-4-4-13 28 11 18 1-5-14 31 21 18 6 8 3-4-12 30 22 22 9 10 9 14 4 67 34 25 15-4 1-16-4-34 8 8-16-8-2-56 20 14-35-8-3-55 32 17-46-6-2-43 34 13-43-6-2-56 42 14-51-6-1-34 35 10-38-6-1-38 32 10-30-6 1-33 20 9-14-36 7z";
const char *DomeLights = "M278 293c-7 4-15 7-22 11-36 20-66 55-82 93-6 15-9 32-12 48 6-15 12-31 19-45 22-43 61-76 97-107zM268 330c-9 7-18 14-26 22-22 27-32 61-38 94 13-30 26-61 45-89 6-9 13-18 19-27zM296 346c-32 26-50 57-62 96 20-33 41-64 62-96zM455 241c48-2 92-7 141 0 15 3 31 6 46 9-72-27-113-27-187-9zM566 252c39 10 77 18 115 33 9 4 18 8 27 12 9 4 18 9 26 14 18 9 34 21 50 33-15-14-29-27-46-39-9-5-18-10-27-15-52-28-87-33-145-38zM738 240c20 10 41 18 58 32 52 42 69 116 79 178 0-38-2-64-14-101-12-33-29-65-59-85-19-13-42-18-64-24zM860 634c-9 9-18 19-27 27-16 14-36 25-53 37 40-12 61-25 80-64z";
const Point Left{-115, 31}, Right{162, -18};

Points around(int count, const std::function<Point(double)> &at) {
    Points points;
    for (int i = 0; i < count; ++i)
        points << at(double(i) / count * Tau - M_PI / 2);
    return points;
}

Points cloud() {
    const double puffs[4][3] = {{-.58, -.02, .44}, {-.14, -.36, .5}, {.4, -.26, .44}, {.72, .08, .36}};
    const Point origin{0, .12};
    return around(72, [&](double t) {
        const Point d{std::cos(t), std::sin(t)};
        double reach = 1 / std::sqrt(std::pow(d[0] / .98, 2) + std::pow(d[1] / .4, 2));
        for (const auto &puff : puffs) {
            const double x = puff[0] - origin[0], y = puff[1] - origin[1], b = d[0] * x + d[1] * y, q = b * b - (x * x + y * y - puff[2] * puff[2]);
            if (q >= 0)
                reach = std::max(reach, b + std::sqrt(q));
        }
        return Point{origin[0] + d[0] * reach, origin[1] + d[1] * reach};
    });
}

Points superellipse(double w, double h, double power, int count = 40) {
    return around(count, [=](double t) {
        const double c = std::cos(t), s = std::sin(t);
        return Point{sign(c) * std::pow(std::abs(c), power) * w, sign(s) * std::pow(std::abs(s), power) * h};
    });
}

Points wobble(const Points &points, int seed, double amount) {
    const double a = double(seed % 997) / 997 * Tau, b = double(seed % 613) / 613 * Tau;
    Points out;
    for (const Point &p : points) {
        const double t = std::atan2(p[1], p[0]), k = 1 + amount * (std::sin(3 * t + a) * .6 + std::sin(5 * t + b) * .4);
        out << Point{p[0] * k, p[1] * k};
    }
    return out;
}

// A closed Catmull-Rom spline through the points, as a path and as a dense outline.
QString spline(const Points &p, Points *dense = nullptr) {
    const int count = int(p.size());
    QString d = u'M' + whole(p[0][0]) + u' ' + whole(p[0][1]);
    for (int i = 0; i < count; ++i) {
        const Point &p0 = p[(i - 1 + count) % count], &p1 = p[i], &p2 = p[(i + 1) % count], &p3 = p[(i + 2) % count];
        const Point c1{p1[0] + (p2[0] - p0[0]) / 6, p1[1] + (p2[1] - p0[1]) / 6}, c2{p2[0] - (p3[0] - p1[0]) / 6, p2[1] - (p3[1] - p1[1]) / 6};
        d += u'C' + whole(c1[0]) + u' ' + whole(c1[1]) + u' ' + whole(c2[0]) + u' ' + whole(c2[1]) + u' ' + whole(p2[0]) + u' ' + whole(p2[1]);
        if (dense)
            for (int step = 0; step < 6; ++step) {
                const double t = step / 6.0, u = 1 - t;
                *dense << Point{u * u * u * p1[0] + 3 * u * u * t * c1[0] + 3 * u * t * t * c2[0] + t * t * t * p2[0],
                                u * u * u * p1[1] + 3 * u * u * t * c1[1] + 3 * u * t * t * c2[1] + t * t * t * p2[1]};
            }
    }
    return d + u'Z';
}

struct Paint {
    QString accent, light, deep;
};
QString iconEyes(const Paint &c) {
    return QStringLiteral("<g transform=\"translate(-595 -534)\"><path d=\"M553 556a73 111-7 1 1-145 18 73 111-7 1 1 145-18z\" fill=\"") + c.accent
        + QStringLiteral("\"/><path d=\"M454 458a73 111-7 0 1 97 90 260 260 0 0 1-97-90z\" fill=\"") + c.light
        + QStringLiteral("\"/><path d=\"M554 584a73 111-7 1 1-142-70 73 111-7 0 0 142 70z\" fill=\"") + c.deep
        + QStringLiteral("\"/><ellipse cx=\"446\" cy=\"516\" rx=\"25\" ry=\"31\" fill=\"#FFF\"/><ellipse cx=\"480\" cy=\"554\" rx=\"10\" ry=\"11\" fill=\"#FFF\"/>"
                         "<ellipse cx=\"533\" cy=\"614\" rx=\"10\" ry=\"11\" fill=\"#FFF\"/><path d=\"M817 509a60 110-7 1 1-120 14 60 110-7 1 1 120-14z\" fill=\"")
        + c.accent + QStringLiteral("\"/><path d=\"M730 412a60 110-7 0 1 85 86 240 240 0 0 1-85-86z\" fill=\"") + c.light
        + QStringLiteral("\"/><path d=\"M818 543a60 110-7 1 1-117-86 60 110-7 0 0 117 86z\" fill=\"") + c.deep
        + QStringLiteral("\"/><ellipse cx=\"730\" cy=\"466\" rx=\"22\" ry=\"29\" fill=\"#FFF\"/><ellipse cx=\"763\" cy=\"504\" rx=\"9\" ry=\"10\" fill=\"#FFF\"/>"
                         "<ellipse cx=\"801\" cy=\"568\" rx=\"10\" ry=\"11\" fill=\"#FFF\"/></g>");
}

// ---- robot.ts --------------------------------------------------------------------------------------------
const QString Ink = QStringLiteral("#0A0A0A");
struct Tone {
    QString panel, accent, light, deep;
};
const QHash<QString, Tone> &tones() {
    static const QHash<QString, Tone> all{
        {"ink", {"#F7F5F0", "#2EC4B6", "#A8F0E8", "#148F86"}},     {"mint", {"#BDEEDF", "#078267", "#B4F8E4", "#045845"}},
        {"teal", {"#AEE6EE", "#057E93", "#B8F2FB", "#005564"}},    {"sky", {"#BCD9FF", "#2770D9", "#CBE0FF", "#0048A2"}},
        {"lilac", {"#D7CCFF", "#795CDF", "#DDD3FF", "#5321B5"}},   {"pink", {"#FFC7E1", "#CC3582", "#FFD3E8", "#9C025D"}},
        {"coral", {"#FFC4B6", "#CD422C", "#FFD5CB", "#9F1B04"}},   {"peach", {"#FFDAB6", "#C15003", "#FFE3C4", "#8E3901"}},
        {"butter", {"#FFDAB6", "#C15003", "#FFE3C4", "#8E3901"}},  {"lime", {"#B3E8C6", "#03843C", "#C2ECD1", "#065B28"}},
        {"paper", {"#E7E1D3", "#EFE9DB", "#FFFFFF", "#8F8672"}},   {"red", {"#F9B8B7", "#DE2627", "#FAC6C5", "#9B1B1A"}},
        {"grass", {"#B3E8C6", "#03843C", "#C2ECD1", "#065B28"}},   {"forest", {"#B0CEBF", "#23784E", "#BFD8CC", "#195437"}},
        {"cobalt", {"#B4C4FF", "#2E5BFF", "#C2CFFF", "#2040B3"}},  {"denim", {"#B8C4E0", "#3A5BA8", "#C6CFE6", "#294076"}},
        {"grape", {"#D0B8F9", "#7C3AED", "#D9C6FA", "#5729A6"}},   {"plum", {"#D5BAD9", "#8A3F96", "#DDC7E1", "#612C69"}},
        {"magenta", {"#F4AFD5", "#D91585", "#F6BFDD", "#980F5C"}}, {"rose", {"#FFC7E1", "#CC3582", "#FFD3E8", "#9C025D"}},
        {"wine", {"#E3B4C2", "#B03055", "#E8C3CE", "#7B223C"}},    {"caramel", {"#D5C2B7", "#8A5638", "#DDCEC5", "#613C27"}},
        {"cocoa", {"#D5C2B7", "#8A5638", "#DDCEC5", "#613C27"}},   {"slate", {"#CACED4", "#6B7688", "#D4D7DC", "#4B535F"}},
    };
    return all;
}

double degrees(double t) { return t * 180 / M_PI; }
double turned(double a, double b) { return std::abs(std::fmod(std::fmod(a - b, 360) + 540, 360) - 180); }

Points corners(const Points &list, double cut) {
    Points out;
    const int count = int(list.size());
    for (int i = 0; i < count; ++i) {
        const Point &p = list[i], &a = list[(i + count - 1) % count], &b = list[(i + 1) % count];
        out << Point{p[0] + (a[0] - p[0]) * cut, p[1] + (a[1] - p[1]) * cut} << Point{p[0] + (b[0] - p[0]) * cut, p[1] + (b[1] - p[1]) * cut};
    }
    return out;
}

struct Model {
    std::function<Points()> points;
    double size;
    Point at;
    Point eyes;
    std::optional<Point> up;
    std::optional<double> tilt;
    bool soft = false;
};
const QHash<QString, Model> &models() {
    static const QHash<QString, Model> all{
        {"blob", {[] { return around(40, [](double t) { const double r = 1 + .04 * std::sin(2 * t + 1.3) + .025 * std::sin(3 * t + .4); return Point{r * std::cos(t) * 1.12, r * std::sin(t) * .92}; }); },
                  .86, {522, 486}, {.14, .78}, {}, {}, true}},
        {"puff", {[] { return superellipse(1.1, .86, .42, 48); }, .86, {522, 506}, {.1, .8}}},
        {"pebble", {[] { return superellipse(1.2, .72, .6, 48); }, .86, {522, 548}, {.04, .78}}},
        {"shield", {[] {
                        Points out;
                        for (const Point &p : superellipse(1, .88, .4, 48))
                            out << Point{p[0] * (1 - .17 * p[1]), p[1]};
                        return out;
                    },
                    .88, {522, 500}, {.02, .78}}},
        {"diamond", {[] { return corners(around(6, [](double t) { return Point{std::cos(t + M_PI / 2) * 1.08, std::sin(t + M_PI / 2) * .98}; }), .22); }, .9, {522, 478}, {.06, .78}}},
        {"cat", {[] {
                     return around(96, [](double t) {
                         const double a = degrees(t), ear = std::max(0.0, 1 - std::min(turned(a, -134), turned(a, -46)) / 21);
                         return Point{std::cos(t) * (1 + .46 * ear) * 1.06, std::sin(t) * (.86 + .6 * ear) + .1};
                     });
                 },
                 .8, {522, 526}, {.22, .78}, Point{0, -1}}},
        {"ghost", {[] {
                       Points out;
                       for (int i = 0; i < 9; ++i) {
                           const double t = M_PI + i / 8.0 * M_PI;
                           out << Point{std::cos(t) * .9, std::sin(t) * .88 - .12};
                       }
                       out << Point{.92, .35} << Point{.92, .86} << Point{.61, .66} << Point{.3, .9} << Point{0, .7} << Point{-.3, .9} << Point{-.61, .66}
                           << Point{-.92, .86} << Point{-.92, .35};
                       return out;
                   },
                   .86, {522, 510}, {-.1, .78}, {}, -3.0}},
        {"cloud", {cloud, .94, {506, 524}, {.2, .7}, {}, 0.0, true}},
        {"heart", {[] {
                       return around(48, [](double t) {
                           const double u = t + M_PI / 2;
                           return Point{std::pow(std::sin(u), 3) * 1.08, -(13 * std::cos(u) - 5 * std::cos(2 * u) - 2 * std::cos(3 * u) - std::cos(4 * u)) / 16 + .1};
                       });
                   },
                   .9, {522, 474}, {-.22, .7}, {}, 0.0}},
        {"star", {[] {
                      return around(10, [](double t) {
                          const double r = int(jsRound((t + M_PI / 2) / Tau * 10)) % 2 ? .66 : 1.1;
                          return Point{std::cos(t) * r, std::sin(t) * r + .06};
                      });
                  },
                  .86, {522, 548}, {.14, .78}, {}, 0.0}},
        {"drop", {[] { return Points{{0, -1.04}, {.3, -.62}, {.7, -.1}, {.86, .36}, {.64, .8}, {0, .98}, {-.64, .8}, {-.86, .36}, {-.7, -.1}, {-.3, -.62}}; },
                  .8, {522, 540}, {.36, .8}, {}, 0.0}},
    };
    return all;
}

struct Geometry {
    QString d, inset, lights;
    Point antenna, antenna2, ear;
    QString tuft;
    Point at;
    double k;
};
Geometry geometry(const QString &shape, int seed) {
    const auto found = models().find(shape);
    if (found == models().end())
        return {QLatin1String(Dome), QLatin1String(Dome), QLatin1String(DomeLights), {0, 0}, {742, 262}, {0, 0}, {}, {595, 534}, 1};
    const Model &model = *found;
    const double r = 370 * model.size, cx = model.at[0], cy = model.at[1], tilt = model.tilt.value_or(-5) * M_PI / 180;
    const auto turn = [tilt](const Point &p) { return Point{p[0] * std::cos(tilt) - p[1] * std::sin(tilt), p[0] * std::sin(tilt) + p[1] * std::cos(tilt)}; };
    Points flat = model.points();
    if (model.soft)
        flat = wobble(flat, seed, .02);
    // The visor takes the head's width where the eyes sit.
    Points outline;
    spline(flat, &outline);
    double left = INFINITY, right = -INFINITY, lowest = -INFINITY, highest = INFINITY;
    for (const Point &p : std::as_const(outline)) {
        if (std::abs(p[1] - model.eyes[0]) < .1) {
            left = std::min(left, p[0]);
            right = std::max(right, p[0]);
        }
        lowest = std::max(lowest, p[1]);
        highest = std::min(highest, p[1]);
    }
    const double tall = lowest - highest;
    const double k = std::min((right - left) * r * model.eyes[1] / 564, tall * r * .6 / 344);
    const Point eye = turn({right - (right - left) * .035 - 564 * k / r / 2, model.eyes[0]});
    Points unit, placed, inset;
    for (const Point &p : std::as_const(flat))
        unit << turn(p);
    for (const Point &p : std::as_const(unit)) {
        placed << Point{cx + p[0] * r, cy + p[1] * r};
        inset << Point{cx + p[0] * (r - 24), cy + p[1] * (r - 24)};
    }
    Points dense;
    const QString d = spline(placed, &dense);
    const auto pull = [cx, cy](const Point &p, double by) {
        const double dx = p[0] - cx, dy = p[1] - cy, length = std::hypot(dx, dy) ? std::hypot(dx, dy) : 1;
        return Point{p[0] - dx / length * by, p[1] - dy / length * by};
    };
    const auto bearing = [cx, cy](const Point &p) { return degrees(std::atan2(p[1] - cy, p[0] - cx)); };
    // A tapered white cut just inside the edge, between two bearings (0 = right, -90 = top).
    const auto crescent = [&](double from, double to, double gap, double thick) -> QString {
        struct At {
            Point p;
            double a;
        };
        QList<At> span;
        for (const Point &p : std::as_const(dense)) {
            const double a = std::fmod(std::fmod(bearing(p) - from, 360) + 360, 360);
            if (a <= to - from)
                span << At{p, a};
        }
        std::stable_sort(span.begin(), span.end(), [](const At &x, const At &y) { return x.a < y.a; });
        if (span.size() < 3)
            return {};
        Points all;
        for (const At &o : std::as_const(span))
            all << pull(o.p, gap);
        for (qsizetype i = span.size() - 1; i >= 0; --i)
            all << pull(span[i].p, gap + thick * std::pow(std::max(0.0, std::sin(M_PI * double(i) / double(span.size() - 1))), .6));
        QStringList parts;
        for (const Point &p : std::as_const(all))
            parts << whole(p[0]) + u' ' + whole(p[1]);
        return u'M' + parts.join(u'L') + u'Z';
    };
    const QString lights = crescent(-182, -132, 26, 26) + crescent(-172, -140, 66, 16) + crescent(-100, -66, 30, 15) + crescent(-54, -8, 26, 28)
                         + crescent(18, 54, 22, 14) + crescent(70, 112, 40, 9);
    const auto furthest = [&](double dx, double dy) {
        Point best = dense[0];
        for (qsizetype i = 1; i < dense.size(); ++i)
            if ((dense[i][0] - cx) * dx + (dense[i][1] - cy) * dy > (best[0] - cx) * dx + (best[1] - cy) * dy)
                best = dense[i];
        return best;
    };
    const Point up = model.up.value_or(Point{-.42, -.9});
    const Point top = pull(furthest(up[0], up[1]), 26), top2 = pull(furthest(-up[0] ? -up[0] : .42, up[1]), 26), side = furthest(-1, .25);
    const Point brow = furthest(-.34, -.94);
    Geometry result;
    result.d = d;
    result.inset = spline(inset);
    result.lights = lights;
    result.antenna = {top[0] - 362, top[1] - 268};
    result.antenna2 = top2;
    result.ear = {side[0] + 44 - 207, side[1] - 598};
    result.tuft = QStringLiteral("translate(") + whole(brow[0] + 6) + u' ' + whole(brow[1] + 60) + QStringLiteral(") scale(") + N(jsRound(model.size * 100) / 100)
                + QStringLiteral(") translate(-392 -262)");
    result.at = {cx + eye[0] * r, cy + eye[1] * r};
    result.k = k;
    return result;
}

// The glass the eyes sit behind, around 0,0 at the icon's size. `line` keeps the keyline's weight.
QString visorMarkup(const QString &kind, const Tone &tone, double line, const QString &id) {
    const QString key = QStringLiteral("fill=\"") + Ink + QStringLiteral("\" stroke=\"#FFF\" stroke-width=\"") + N(line) + u'"';
    if (kind == u"goggles") {
        const auto lens = [&](const Point &at, double rx, double ry) {
            return QStringLiteral("<g transform=\"translate(") + N(at[0]) + u' ' + N(at[1]) + QStringLiteral(") rotate(-7)\"><ellipse rx=\"") + N(rx + 22)
                 + QStringLiteral("\" ry=\"") + N(ry + 22) + QStringLiteral("\" ") + key + QStringLiteral("/><ellipse rx=\"") + N(rx) + QStringLiteral("\" ry=\"")
                 + N(ry) + QStringLiteral("\" fill=\"") + tone.deep + QStringLiteral("\" opacity=\".36\"/><ellipse rx=\"") + N(rx) + QStringLiteral("\" ry=\"") + N(ry)
                 + QStringLiteral("\" fill=\"none\" stroke=\"#FFF\" stroke-width=\"") + whole(line * .7) + QStringLiteral("\" opacity=\".55\"/><path d=\"M")
                 + N(-rx * .8) + u' ' + N(-ry * .2) + u'A' + N(rx) + u' ' + N(ry) + QStringLiteral(" 0 0 1 ") + N(-rx * .1) + u' ' + N(-ry * .92)
                 + QStringLiteral("\" fill=\"none\" stroke=\"#FFF\" stroke-width=\"") + N(line * 1.4) + QStringLiteral("\" stroke-linecap=\"round\" opacity=\".5\"/></g>");
        };
        const QString bar = QStringLiteral("M") + N(Left[0]) + u' ' + N(Left[1]) + u'L' + N(Right[0]) + u' ' + N(Right[1]);
        return QStringLiteral("<path d=\"") + bar + QStringLiteral("\" stroke=\"#FFF\" stroke-width=\"") + N(46 + line * 2) + QStringLiteral("\"/><path d=\"") + bar
             + QStringLiteral("\" stroke=\"") + Ink + QStringLiteral("\" stroke-width=\"46\"/>") + lens(Left, 104, 132) + lens(Right, 90, 116);
    }
    if (kind == u"screen")
        return QStringLiteral("<g transform=\"rotate(-7)\"><rect x=\"-272\" y=\"-164\" width=\"544\" height=\"328\" rx=\"78\" ") + key
             + QStringLiteral("/><rect x=\"-246\" y=\"-138\" width=\"492\" height=\"276\" rx=\"54\" fill=\"") + tone.deep
             + QStringLiteral("\" opacity=\".4\"/><path d=\"M-246 -30L-96 -138H24L-246 60Z\" fill=\"#FFF\" opacity=\".1\"/></g>");
    if (kind == u"none")
        return {};
    return QStringLiteral("<g transform=\"translate(-595 -534)\"><clipPath id=\"") + id + QStringLiteral("g\"><path d=\"") + QLatin1String(Visor)
         + QStringLiteral("\"/></clipPath><path d=\"") + QLatin1String(Visor) + QStringLiteral("\" fill=\"") + Ink
         + QStringLiteral("\"/><path d=\"M300 560L640 330H760L300 650Z\" fill=\"#FFF\" opacity=\".08\" clip-path=\"url(#") + id + QStringLiteral("g)\"/><path d=\"")
         + QLatin1String(Visor) + QStringLiteral("\" fill=\"none\" stroke=\"#FFF\" stroke-width=\"") + N(line) + QStringLiteral("\"/></g>");
}

QString robotMarkup(const Head &head, const Tone &tone, const QString &id, bool forward) {
    const Geometry geo = geometry(head.shape, head.seed);
    const bool dome = !models().contains(head.shape);
    const Paint paint{tone.accent, tone.light, tone.deep};
    const auto moved = [](const Point &by, const QString &inner) {
        return by[0] || by[1] ? QStringLiteral("<g transform=\"translate(") + whole(by[0]) + u' ' + whole(by[1]) + QStringLiteral(")\">") + inner + QStringLiteral("</g>")
                              : inner;
    };
    // The shell: ink like the icon, painted in the bot's colour (all of it, or just the head), or chrome.
    const bool painted = head.shell != u"ink", chrome = head.shell == u"chrome";
    const QString skin = chrome ? QStringLiteral("url(#") + id + QStringLiteral("m)") : tone.accent, under = chrome ? QStringLiteral("#7C8592") : tone.deep;
    const QString coat = painted && head.shell != u"duo" ? skin : Ink;
    const QString defs = QStringLiteral("<clipPath id=\"") + id + QStringLiteral("n\"><rect y=\"700\" width=\"1024\" height=\"92\"/></clipPath>")
                       + (chrome ? QStringLiteral("<linearGradient id=\"") + id
                                       + QStringLiteral("m\" x1=\".2\" y1=\"0\" x2=\".7\" y2=\"1\"><stop offset=\"0\" stop-color=\"#FFFFFF\"/><stop offset=\".5\" "
                                                        "stop-color=\"#C9D0DA\"/><stop offset=\"1\" stop-color=\"#7C8592\"/></linearGradient>")
                                 : QString())
                       + (painted ? QStringLiteral("<clipPath id=\"") + id + QStringLiteral("s\"><path d=\"") + geo.d + QStringLiteral("\"/></clipPath>") : QString());
    const QString edge = QStringLiteral("stroke=\"") + Ink + QStringLiteral("\" stroke-width=\"14\" stroke-linejoin=\"round\"");
    const QString skull = painted ? QStringLiteral("<path d=\"") + geo.d + QStringLiteral("\" fill=\"") + under + QStringLiteral("\" ") + edge
                                        + QStringLiteral("/><g clip-path=\"url(#") + id + QStringLiteral("s)\"><path d=\"") + geo.d + QStringLiteral("\" fill=\"") + skin
                                        + QStringLiteral("\" transform=\"translate(-22 -28)\"/></g><path d=\"") + geo.d + QStringLiteral("\" fill=\"none\" ") + edge
                                        + QStringLiteral("/>")
                                  : QStringLiteral("<path d=\"") + geo.d + QStringLiteral("\" fill=\"") + Ink + QStringLiteral("\"/>");
    const auto torso = [&](const QString &clip) {
        return QStringLiteral("<path d=\"") + (clip.isEmpty() ? QLatin1String(Shoulders) + QLatin1String(Neck) : QString(QLatin1String(Neck)))
             + QStringLiteral("\" fill=\"") + coat + u'"' + (coat == Ink ? QString() : u' ' + edge) + clip + QStringLiteral("/>");
    };

    // On top: the icon's bulb, two of them, a bolt, or a halo.
    const QString stem = QStringLiteral("M284 160q56 26 78 108"), bolt = QStringLiteral("M286 56L384 150L338 164L392 276L282 172L330 158Z");
    const QHash<QString, std::pair<QString, QString>> kinds{
        {"bulb",
         {QStringLiteral("<path d=\"") + stem + QStringLiteral("\" fill=\"none\" stroke=\"") + tone.panel
              + QStringLiteral("\" stroke-width=\"56\" stroke-linecap=\"round\"/><circle cx=\"270\" cy=\"147\" r=\"62\" fill=\"") + tone.panel + QStringLiteral("\"/>"),
          QStringLiteral("<path d=\"") + stem + QStringLiteral("\" fill=\"none\" stroke=\"") + Ink
              + QStringLiteral("\" stroke-width=\"40\" stroke-linecap=\"round\"/><path d=\"M322 181q30 19 46 63\" fill=\"none\" stroke=\"#FFF\" stroke-width=\"9\" "
                               "stroke-linecap=\"round\"/><circle cx=\"270\" cy=\"147\" r=\"54\" fill=\"")
              + Ink + QStringLiteral("\"/><g class=\"dh-bulb\"><circle cx=\"270\" cy=\"147\" r=\"42\" fill=\"") + tone.accent
              + QStringLiteral("\"/><path d=\"M306 168a42 42 0 0 1-72 0a60 60 0 0 0 72 0z\" fill=\"") + tone.deep
              + QStringLiteral("\"/><circle cx=\"254\" cy=\"130\" r=\"11\" fill=\"#FFF\"/></g>")}},
        {"bolt",
         {QStringLiteral("<path d=\"") + bolt + QStringLiteral("\" fill=\"") + tone.panel + QStringLiteral("\" stroke=\"") + tone.panel
              + QStringLiteral("\" stroke-width=\"44\" stroke-linejoin=\"round\"/>"),
          QStringLiteral("<path d=\"") + bolt + QStringLiteral("\" fill=\"") + Ink + QStringLiteral("\" stroke=\"") + Ink
              + QStringLiteral("\" stroke-width=\"28\" stroke-linejoin=\"round\"/><g class=\"dh-bulb\"><path d=\"") + bolt + QStringLiteral("\" fill=\"") + tone.accent
              + QStringLiteral("\"/><path d=\"M286 56L384 150L338 164L310 110Z\" fill=\"") + tone.light + QStringLiteral("\"/></g>")}},
        {"ring",
         {QStringLiteral("<ellipse cx=\"400\" cy=\"168\" rx=\"150\" ry=\"44\" transform=\"rotate(-9 400 168)\" fill=\"none\" stroke=\"") + tone.panel
              + QStringLiteral("\" stroke-width=\"58\"/>"),
          QStringLiteral("<g transform=\"rotate(-9 400 168)\" fill=\"none\"><ellipse cx=\"400\" cy=\"168\" rx=\"150\" ry=\"44\" stroke=\"") + Ink
              + QStringLiteral("\" stroke-width=\"42\"/><g class=\"dh-bulb\"><ellipse cx=\"400\" cy=\"168\" rx=\"150\" ry=\"44\" stroke=\"") + tone.accent
              + QStringLiteral("\" stroke-width=\"22\"/><path d=\"M262 150a150 44 0 0 1 150-26\" stroke=\"") + tone.light
              + QStringLiteral("\" stroke-width=\"9\" stroke-linecap=\"round\"/></g></g>")}},
    };
    const auto kind = kinds.find(head.antenna == u"twin" ? QStringLiteral("bulb") : head.antenna);
    const auto second = [&](const QString &inner) {
        return head.antenna == u"twin" ? QStringLiteral("<g transform=\"translate(") + whole(geo.antenna2[0] + 362 * .8) + u' ' + whole(geo.antenna2[1] - 268 * .8)
                                             + QStringLiteral(") scale(-.8 .8)\">") + inner + QStringLiteral("</g>")
                                       : QString();
    };
    // A halo floats over the crown, so it is drawn over the head; the rest grow from behind it.
    const bool floats = head.antenna == u"ring";
    const QString antennaHalo = kind != kinds.end() ? moved(geo.antenna, kind->first) + second(kind->first) : QString();
    const QString antenna = kind != kinds.end() ? moved(geo.antenna, kind->second) + second(kind->second) : QString();

    // At the near ear: the icon's headset, a bolt, or a fin.
    QString ear;
    if (head.ears == u"headset")
        ear = QStringLiteral("<path d=\"M246 594a58 95-4 1 1-116 8 58 95-4 1 1 116-8zm27 6a66 109 2 1 1-132-4 66 109 2 1 1 132 4z\" fill=\"") + tone.panel
            + QStringLiteral("\" stroke=\"") + tone.panel + QStringLiteral("\" stroke-width=\"16\" stroke-linejoin=\"round\"/><path d=\"M273 600a66 109 2 1 1-132-4 66 109 2 1 1 132 4z\" fill=\"")
            + Ink + QStringLiteral("\"/><path d=\"M246 594a58 95-4 1 1-116 8 58 95-4 1 1 116-8z\" fill=\"") + Ink
            + QStringLiteral("\"/><path d=\"M148 539a51 88-4 1 1 61 142 51 88-4 0 0-61-142z\" fill=\"#FFF\"/>");
    else if (head.ears == u"bolts")
        ear = QStringLiteral("<g transform=\"rotate(-6 190 600)\"><rect x=\"118\" y=\"548\" width=\"112\" height=\"104\" rx=\"26\" fill=\"") + tone.panel
            + QStringLiteral("\" stroke=\"") + tone.panel + QStringLiteral("\" stroke-width=\"16\"/><rect x=\"118\" y=\"548\" width=\"112\" height=\"104\" rx=\"26\" fill=\"") + Ink
            + QStringLiteral("\"/><rect x=\"96\" y=\"574\" width=\"46\" height=\"52\" rx=\"14\" fill=\"") + Ink + QStringLiteral("\" stroke=\"") + tone.panel
            + QStringLiteral("\" stroke-width=\"8\"/><path d=\"M158 566v68M186 566v68\" stroke=\"#FFF\" stroke-width=\"9\" stroke-linecap=\"round\"/><circle cx=\"119\" cy=\"600\" r=\"9\" fill=\"")
            + tone.accent + QStringLiteral("\"/></g>");
    else if (head.ears == u"fins")
        ear = QStringLiteral("<path d=\"M236 520L74 452Q116 596 226 676Z\" fill=\"") + tone.panel + QStringLiteral("\" stroke=\"") + tone.panel
            + QStringLiteral("\" stroke-width=\"30\" stroke-linejoin=\"round\"/><path d=\"M236 520L74 452Q116 596 226 676Z\" fill=\"") + Ink + QStringLiteral("\" stroke=\"") + Ink
            + QStringLiteral("\" stroke-width=\"12\" stroke-linejoin=\"round\"/><path d=\"M214 532L112 490Q140 572 206 636Z\" fill=\"") + tone.accent
            + QStringLiteral("\"/><path d=\"M196 528L118 494Q128 528 150 560Z\" fill=\"") + tone.light + QStringLiteral("\"/>");
    if (!ear.isEmpty())
        ear = moved(geo.ear, ear);
    const QString faded = painted ? QStringLiteral(" opacity=\".85\"") : QString();
    const QString lights = dome ? QStringLiteral("<path d=\"") + QLatin1String(Tuft) + geo.lights + QStringLiteral("\" fill=\"#FFF\"") + faded + QStringLiteral("/>")
                                : QStringLiteral("<clipPath id=\"") + id + QStringLiteral("h\"><path d=\"") + geo.inset + QStringLiteral("\"/></clipPath><path d=\"")
                                      + geo.lights + QStringLiteral("\" fill=\"#FFF\"") + faded + QStringLiteral("/><g clip-path=\"url(#") + id + QStringLiteral("h)\"") + faded
                                      + QStringLiteral("><path d=\"") + QLatin1String(Tuft) + QStringLiteral("\" transform=\"") + geo.tuft
                                      + QStringLiteral("\" fill=\"#FFF\"/></g>");
    const QString face = (dome ? QStringLiteral("<g>") : QStringLiteral("<clipPath id=\"") + id + QStringLiteral("v\"><path d=\"") + geo.d
                                                             + QStringLiteral("\"/></clipPath><g clip-path=\"url(#") + id + QStringLiteral("v)\">"))
                       + QStringLiteral("<g transform=\"translate(") + whole(geo.at[0]) + u' ' + whole(geo.at[1]) + QStringLiteral(") scale(") + N(jsRound(geo.k * 100) / 100)
                       + QStringLiteral(")\">") + visorMarkup(head.visor, tone, jsRound(8 / geo.k * 1.15), id) + QStringLiteral("<g transform=\"translate(")
                       + (forward ? QStringLiteral("0") : QStringLiteral("22")) + QStringLiteral(" 0)\"><g class=\"dh-face\">") + iconEyes(paint)
                       + QStringLiteral("</g></g></g></g>");
    return defs + torso({}) + QStringLiteral("<path d=\"") + QLatin1String(ShoulderLights) + QStringLiteral("\" fill=\"#FFF\"")
         + (painted && head.shell != u"duo" ? QStringLiteral(" opacity=\".8\"") : QString()) + QStringLiteral("/>") + QStringLiteral("<g class=\"dh-body\">")
         + (floats ? QString() : antennaHalo) + QStringLiteral("<path d=\"") + geo.d + QStringLiteral("\" fill=\"") + tone.panel + QStringLiteral("\" stroke=\"") + tone.panel
         + QStringLiteral("\" stroke-width=\"") + (painted ? QStringLiteral("30") : QStringLiteral("16")) + QStringLiteral("\" stroke-linejoin=\"round\"/>")
         + (floats ? QString() : antenna) + torso(QStringLiteral(" clip-path=\"url(#") + id + QStringLiteral("n)\"")) + skull + QStringLiteral("<path d=\"")
         + QLatin1String(NeckLightA) + QStringLiteral("\" fill=\"") + (coat == Ink ? tone.panel : QStringLiteral("#FFF")) + QStringLiteral("\"/><path d=\"")
         + QLatin1String(NeckLightB) + QStringLiteral("\" fill=\"#FFF\"/>") + lights + ear + face + (floats ? antennaHalo + antenna : QString()) + QStringLiteral("</g>");
}

// ---- hq.ts -----------------------------------------------------------------------------------------------
QStringList hqPalette(const QString &color) {
    const QJsonArray light = art().value("palettes").toObject().value(color).toArray(), dark = art().value("darkPalettes").toObject().value(color).toArray();
    QStringList stops;
    for (qsizetype i = 0; i < light.size(); ++i)
        stops << QStringLiteral("light-dark(") + light.at(i).toString() + QStringLiteral(", ") + dark.at(i).toString() + u')';
    static const QHash<QString, QString> more{{"lilac", "--more-indigo"}, {"sky", "--blue"}, {"teal", "--more-teal"},
                                              {"grass", "--positive"},    {"peach", "--more-orange"}, {"pink", "--more-pink"}};
    if (more.contains(color) && stops.size() > 2) {
        // The live More icon tint; a picture drawn without the app's colours uses the shared palette.
        const QString fallback = stops[1];
        const QString tint = QStringLiteral("color-mix(in srgb, var(") + more.value(color) + QStringLiteral(", ") + fallback + QStringLiteral(") 88%, var(--text, ")
                           + fallback + QStringLiteral("))");
        stops[1] = stops[2] = tint;
    }
    return stops;
}

QString hqMarkup(const Head &head, const QString &id, int size, bool front, const QString &pose) {
    const QJsonObject form = art().value("forms").toObject().value(head.form).toObject();
    const double eyeX = form.value("eyeX").toDouble(), eyeY = form.value("eyeY").toDouble(), eyeTilt = form.value("eyeTilt").toDouble();
    const double eyeScale = form.value("eyeScale").toDouble(), dotX = form.value("dotX").toDouble(), dotY = form.value("dotY").toDouble();
    const bool monochrome = head.color == u"ink";
    const QStringList colors = hqPalette(head.color);
    const QStringList dotColors = monochrome ? hqPalette(form.value("inkAccent").toString()) : colors;
    const QString eyes = monochrome ? QStringLiteral("light-dark(#ffffff, #000000)")
                       : head.color == u"paper" ? QStringLiteral("#171520") : QStringLiteral("light-dark(#ffffff, #171520)");
    const QString outline = head.color == u"paper" ? QStringLiteral(" stroke=\"#B8AD95\" stroke-width=\"6\"") : QString();
    // The same pair of capsule eyes through every activity, set back at rest.
    const double y = form.contains("centerY") ? form.value("centerY").toDouble() : 506 + .69 * (eyeY - 447);
    const QString rest = !front && pose.isEmpty() ? QStringLiteral("translate(") + N((eyeX - 506) / eyeScale) + u' ' + N((eyeY - y) / eyeScale) + QStringLiteral(") rotate(")
                                                        + N(eyeTilt) + QStringLiteral(") ")
                                                  : QString();
    const auto eye = [&](double x) {
        return QStringLiteral("<rect x=\"-30\" y=\"-68\" width=\"60\" height=\"136\" rx=\"30\" transform=\"") + rest + QStringLiteral("translate(") + N(x) + QStringLiteral(" 0)\"/>");
    };
    const bool dot = size >= 32 && head.accentDot;
    const QString gradient = QStringLiteral("<linearGradient id=\"") + id + QStringLiteral("body\" x1=\".32\" y1=\"0\" x2=\".85\" y2=\"1\"><stop stop-color=\"")
                           + colors.value(0) + QStringLiteral("\"/><stop offset=\".32\" stop-color=\"") + colors.value(1) + QStringLiteral("\"/><stop offset=\".79\" stop-color=\"")
                           + colors.value(2) + QStringLiteral("\"/><stop offset=\"1\" stop-color=\"") + colors.value(3) + QStringLiteral("\"/></linearGradient>");
    // The gap is cut out of the shell, so the same picture works on a selected row or a plain background.
    const QString cutout = !dot ? QString()
                                : QStringLiteral("<mask id=\"") + id + QStringLiteral("gap\" maskUnits=\"userSpaceOnUse\" width=\"1024\" height=\"1024\">")
                                      + QStringLiteral("<rect width=\"1024\" height=\"1024\" fill=\"white\"/><circle cx=\"") + N(dotX) + QStringLiteral("\" cy=\"") + N(dotY)
                                      + QStringLiteral("\" r=\"83\" fill=\"black\"/></mask><linearGradient id=\"") + id
                                      + QStringLiteral("dot\" x1=\"0\" y1=\".2\" x2=\"1\" y2=\".8\"><stop stop-color=\"") + dotColors.value(4)
                                      + QStringLiteral("\"/><stop offset=\"1\" stop-color=\"") + dotColors.value(5) + QStringLiteral("\"/></linearGradient>");
    return QStringLiteral("<defs>") + gradient + cutout + QStringLiteral("</defs><g transform=\"scale(") + N(1024.0 / 638) + QStringLiteral(") translate(-188 -192)\">")
         + QStringLiteral("<g class=\"dh-body\"><g") + (dot ? QStringLiteral(" mask=\"url(#") + id + QStringLiteral("gap)\"") : QString()) + u'>'
         + QStringLiteral("<path class=\"dh-shell\" d=\"") + form.value("path").toString() + QStringLiteral("\" transform=\"rotate(") + N(form.value("rotation").toDouble())
         + QStringLiteral(" 506 512)\" fill=\"url(#") + id + QStringLiteral("body)\"") + outline + QStringLiteral("/></g>") + QStringLiteral("<g transform=\"translate(506 ") + N(y)
         + QStringLiteral(") scale(") + N(eyeScale) + QStringLiteral(")\">") + QStringLiteral("<g class=\"dh-face\" fill=\"") + eyes + QStringLiteral("\" style=\"--blink:-")
         + N(std::fmod(dotX * 53, 5100)) + QStringLiteral("ms\">") + eye(-67.5) + eye(67.5) + QStringLiteral("</g></g>")
         + (dot ? QStringLiteral("<circle class=\"dh-accent\" cx=\"") + N(dotX) + QStringLiteral("\" cy=\"") + N(dotY) + QStringLiteral("\" r=\"61\" fill=\"url(#") + id
                      + QStringLiteral("dot)\"/>")
                : QString())
         + QStringLiteral("</g></g>");
}

// ---- matrix.ts -------------------------------------------------------------------------------------------
struct Silhouette {
    int eyes[3];
    QList<int> small, large;
};
const QHash<QString, Silhouette> &silhouettes() {
    static const QHash<QString, Silhouette> all{
        {"round", {{6, 10, 6}, {0x03e0, 0x0ff8, 0x1ffc, 0x3ffe, 0x3ffe, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x3ffe, 0x1ffc, 0x0ff8, 0x03e0},
                   {0x01f80, 0x07fe0, 0x0fff0, 0x1fff8, 0x3fffc, 0x7fffe, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x7fffe, 0x3fffc, 0x1fff8, 0x0fff0, 0x07fe0, 0x01f80}}},
        {"square", {{6, 10, 6}, {0x0000, 0x0ff8, 0x1ffc, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x1ffc, 0x0ff8, 0x0000},
                    {0x00000, 0x07fe0, 0x0fff0, 0x1fff8, 0x3fffc, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x3fffc, 0x1fff8, 0x0fff0, 0x07fe0, 0x00000}}},
        {"tall", {{5, 9, 7}, {0x01c0, 0x07f0, 0x0ff8, 0x0ff8, 0x1ffc, 0x1ffc, 0x1ffc, 0x1ffc, 0x1ffc, 0x1ffc, 0x1ffc, 0x0ff8, 0x0ff8, 0x07f0, 0x01c0},
                  {0x00f00, 0x03fc0, 0x07fe0, 0x0fff0, 0x0fff0, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x1fff8, 0x0fff0, 0x0fff0, 0x07fe0, 0x03fc0, 0x00f00}}},
        {"wide", {{5, 9, 6}, {0x0000, 0x0000, 0x07f0, 0x1ffc, 0x3ffe, 0x3ffe, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x3ffe, 0x1ffc, 0x07f0, 0x0000, 0x0000},
                  {0x00000, 0x00000, 0x00000, 0x07fe0, 0x1fff8, 0x3fffc, 0x7fffe, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x7fffe, 0x3fffc, 0x1fff8, 0x07fe0, 0x00000, 0x00000, 0x00000}}},
        {"pebble", {{6, 10, 6}, {0x0000, 0x00f8, 0x03fe, 0x0ffe, 0x1fff, 0x3fff, 0x7fff, 0x7fff, 0x7fff, 0x7ffe, 0x7ffc, 0x3ff8, 0x1ff0, 0x07c0, 0x0000},
                    {0x00000, 0x001e0, 0x00ff8, 0x03ffc, 0x0fffe, 0x1fffe, 0x3ffff, 0x7ffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xffffe, 0xffffc, 0x7fff8, 0x3fff0, 0x1ffe0, 0x0ff80, 0x01e00, 0x00000}}},
        {"cloud", {{6, 10, 7}, {0x0000, 0x003c, 0x1c7e, 0x3efe, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x0ff8, 0x0000},
                   {0x00000, 0x00070, 0x000fc, 0x1e3fc, 0x3f7fe, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x1fff8, 0x07fe0, 0x00000}}},
        {"arch", {{6, 10, 7}, {0x03e0, 0x0ff8, 0x1ffc, 0x1ffc, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x1ffc},
                  {0x01f80, 0x07fe0, 0x0fff0, 0x1fff8, 0x3fffc, 0x3fffc, 0x3fffc, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x3fffc, 0x3fffc, 0x1fff8}}},
        {"shield", {{6, 10, 5}, {0x3ffe, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x3ffe, 0x1ffc, 0x0ff8, 0x07f0, 0x03e0, 0x01c0},
                    {0x3fffc, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x7fffe, 0x3fffc, 0x3fffc, 0x1fff8, 0x0fff0, 0x07fe0, 0x03fc0, 0x01f80, 0x00f00}}},
        {"drop", {{5, 9, 9}, {0x0080, 0x01c0, 0x03e0, 0x07f0, 0x0ff8, 0x1ffc, 0x3ffe, 0x3ffe, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x3ffe, 0x1ffc, 0x07f0},
                  {0x00000, 0x00600, 0x00f00, 0x01f80, 0x07fe0, 0x0fff0, 0x0fff0, 0x1fff8, 0x3fffc, 0x7fffe, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x7fffe, 0x3fffc, 0x3fffc, 0x0fff0, 0x03fc0}}},
        {"leaf", {{6, 10, 6}, {0x0000, 0x01fe, 0x07fe, 0x0ffe, 0x1ffe, 0x1ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffc, 0x3ffc, 0x3ff8, 0x3ff0, 0x3fc0, 0x0000},
                  {0x00000, 0x007f8, 0x01ffc, 0x07ffe, 0x0fffe, 0x1fffe, 0x1fffe, 0x3fffe, 0x3fffe, 0x7fffe, 0x7fffe, 0x7fffc, 0x7fffc, 0x7fff8, 0x7fff8, 0x7fff0, 0x7ffe0, 0x3ff80, 0x1fe00, 0x00000}}},
        {"hex", {{6, 10, 6}, {0x0080, 0x03e0, 0x0ff8, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x3ffe, 0x0ff8, 0x03e0, 0x0080},
                 {0x00000, 0x00f00, 0x03fc0, 0x0fff0, 0x3fffc, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x7fffe, 0x3fffc, 0x0fff0, 0x03fc0, 0x00f00, 0x00000}}},
        {"octagon", {{6, 10, 7}, {0x03e0, 0x07f0, 0x0ff8, 0x1ffc, 0x3ffe, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x1ffc, 0x0ff8, 0x07f0, 0x03e0},
                     {0x01f80, 0x03fc0, 0x07fe0, 0x0fff0, 0x1fff8, 0x3fffc, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x3fffc, 0x1fff8, 0x0fff0, 0x07fe0, 0x03fc0, 0x01f80}}},
        {"heart", {{5, 9, 6}, {0x0000, 0x1e3c, 0x3f7e, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x3ffe, 0x3ffe, 0x1ffc, 0x0ff8, 0x07f0, 0x03e0, 0x01c0, 0x0080},
                   {0x00000, 0x0e070, 0x3f9fc, 0x7fffe, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0xfffff, 0x7fffe, 0x7fffe, 0x3fffc, 0x1fff8, 0x0fff0, 0x0fff0, 0x07fe0, 0x01f80, 0x00f00, 0x00600, 0x00000}}},
    };
    return all;
}

QString matrixEffect(const QString &pose) {
    if (pose == u"thinking")
        return QStringLiteral("<circle class=\"dh-orbit\" cx=\"10\" cy=\"10\" r=\"7.5\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"3\" stroke-dasharray=\"8 42\" stroke-linecap=\"round\"/>");
    if (pose == u"searching")
        return QStringLiteral("<path class=\"dh-orbit\" d=\"M10 10L5 -2H11Z\"/>");
    if (pose == u"reading")
        return QStringLiteral("<rect class=\"dh-scan\" y=\"-2\" width=\"20\" height=\"2\"/>");
    if (pose == u"running")
        return QStringLiteral("<path class=\"dh-rain\" d=\"M1 -5v3M3 -14v5M5 -7v4M7 -18v6M9 -10v4M11 -6v3M13 -16v5M15 -8v4M17 -12v5M19 -18v3\" stroke=\"currentColor\"/>");
    if (pose == u"writing")
        return QStringLiteral("<path class=\"dh-type\" d=\"M4 12.5H16M5 14.5H15\" stroke=\"currentColor\" stroke-dasharray=\"22 22\"/>");
    if (pose == u"browsing")
        return QStringLiteral("<circle class=\"dh-cursor\" cx=\"6\" cy=\"13.5\" r=\"2.5\"/>");
    if (pose == u"messaging" || pose == u"success")
        return QStringLiteral("<circle class=\"dh-wave\" cx=\"") + (pose == u"messaging" ? QStringLiteral("2") : QStringLiteral("10"))
             + QStringLiteral("\" cy=\"10\" r=\"10\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\"/>");
    if (pose == u"creating")
        return QStringLiteral("<path class=\"dh-twinkle\" d=\"M6 4h0M14 5h0M4 10h0M17 12h0M8 15h0M13 16h0\" stroke=\"currentColor\" stroke-linecap=\"round\" stroke-width=\"3\"/>");
    return QStringLiteral("<rect class=\"dh-pulse\" width=\"20\" height=\"20\"/>");
}

// `plain`: the same picture without masks, each lamp a circle, for an SVG renderer that draws no zero-length round
// caps in a mask (Qt's): the lamps that the eyes cut out are left out, and the gradients span the grid as before.
QString matrixMarkup(const Head &head, const QString &accent, const QString &id, int size, bool forward, const QString &pose,
                     bool plain = false) {
    static const QHash<QString, std::array<int, 3>> gaze{
        {"thinking", {1, -1, 4}}, {"reading", {-1, 0, 3}}, {"searching", {0, 0, 5}}, {"running", {0, 1, 3}},
        {"writing", {-1, 1, 3}},  {"browsing", {-1, 1, 4}}, {"messaging", {2, 0, 4}}, {"creating", {-1, -1, 4}},
        {"replying", {0, 0, 4}},  {"asking", {1, 0, 5}},   {"success", {0, -1, 4}},   {"failure", {0, 1, 2}},
    };
    const auto shapeFound = silhouettes().find(head.form);
    const Silhouette &shape = shapeFound != silhouettes().end() ? *shapeFound : *silhouettes().find(QStringLiteral("round"));
    const bool small = size < 30;
    const QList<int> &rows = small ? shape.small : shape.large;
    const int grid = int(rows.size());
    const auto smooth = [](double x) { const double t = std::max(0.0, std::min(1.0, x)); return t * t * (3 - 2 * t); };
    const double full = small ? .86 : .74 + .16 * smooth((44 - double(size) / grid * 15) / 22);
    QString lamps;
    for (int y = 0; y < grid; ++y)
        for (int x = 0; x < grid; ++x)
            if (rows[y] & (1 << (grid - x - 1)))
                lamps += u'M' + N(x + .5) + u' ' + N(y + .5) + QStringLiteral("h0");
    const int left = shape.eyes[0], right = shape.eyes[1], line = shape.eyes[2];
    const std::array<int, 3> look = !pose.isEmpty() ? gaze.value(pose, {0, 0, 4}) : std::array<int, 3>{forward ? 0 : 1, 0, 4};
    const int x = look[0], y = look[1], height = look[2];
    const double top = small ? line - 1 + std::min(y, 0) : jsRound((line + .5) * 4 / 3) + 2 - height + y;
    const int width = small ? 2 : 1;
    const auto eye = [&](int col) {
        const double start = small ? col + std::min(x, 1) - (col == left ? 1 : 0) : std::floor((col + .5) * 4 / 3) + x;
        return QStringLiteral("<rect x=\"") + N(start) + QStringLiteral("\" y=\"") + N(top) + QStringLiteral("\" width=\"") + N(width) + QStringLiteral("\" height=\"")
             + N(small ? std::max(1, height - 1) : height) + QStringLiteral("\"/>");
    };
    const bool ink = head.color == u"ink";
    const QString lit = ink ? QStringLiteral("light-dark(#212121,#eff0f0)")
                            : QStringLiteral("light-dark(oklch(from ") + accent + QStringLiteral(" clamp(.55,l,.64) max(.11,c) h),oklch(from ") + accent
                                  + QStringLiteral(" clamp(.68,l,.8) max(.11,c) h))");
    const QString dim = QStringLiteral("color-mix(in oklab,") + lit + u' ' + (small ? QStringLiteral("85") : QStringLiteral("12")) + QStringLiteral("%,light-dark(#bebebe,#535353))");
    const QString highlight = QStringLiteral("color-mix(in oklab,") + lit + QStringLiteral(" 70%,white)");
    const QString hole = ink ? QStringLiteral("none") : QStringLiteral("light-dark(#1b1b23,transparent)");
    const QString flare = QStringLiteral("color-mix(in oklab,") + lit + QStringLiteral(" 40%,light-dark(black,white))");
    if (plain) {
        // Which cells the eyes take, as the eyes mask cuts them.
        QList<QRectF> cut;
        for (const int col : {left, right}) {
            const double start = small ? col + std::min(x, 1) - (col == left ? 1 : 0) : std::floor((col + .5) * 4 / 3) + x;
            cut << QRectF(start, top, width, small ? std::max(1, height - 1) : height);
        }
        // Every lamp shows the hole's colour; the lit ones, all but the eyes', the lamps' light over it.
        QString circles, all;
        for (int y = 0; y < grid; ++y)
            for (int x = 0; x < grid; ++x) {
                if (!(rows[y] & (1 << (grid - x - 1))))
                    continue;
                const QPointF at(x + .5, y + .5);
                const QString lamp = QStringLiteral("<circle cx=\"") + N(at.x()) + QStringLiteral("\" cy=\"") + N(at.y()) + QStringLiteral("\" r=\"")
                                   + N(full / 2) + QStringLiteral("\"/>");
                all += lamp;
                if (std::none_of(cut.begin(), cut.end(), [&at](const QRectF &r) { return r.contains(at); }))
                    circles += lamp;
            }
        const auto user = [&](double cx, double cy, double r) {
            return QStringLiteral(" gradientUnits=\"userSpaceOnUse\" cx=\"") + N(cx * grid) + QStringLiteral("\" cy=\"") + N(cy * grid)
                 + QStringLiteral("\" r=\"") + N(r * grid) + u'"';
        };
        return QStringLiteral("<g transform=\"scale(") + N(1024.0 / grid) + QStringLiteral(")\"><defs><radialGradient id=\"") + id + QStringLiteral("lamp\"")
             + user(.75, .1, 1.02) + QStringLiteral("><stop offset=\".6\" stop-color=\"") + lit + QStringLiteral("\"/><stop offset=\".97\" stop-color=\"") + dim
             + QStringLiteral("\"/></radialGradient><radialGradient id=\"") + id + QStringLiteral("hot\"") + user(.66, .25, .31)
             + QStringLiteral("><stop offset=\"0\" stop-color=\"") + highlight + QStringLiteral("\"/><stop offset=\"1\" stop-color=\"") + highlight
             + QStringLiteral("\" stop-opacity=\"0\"/></radialGradient></defs>")
             + (hole == u"none" ? QString() : QStringLiteral("<g fill=\"") + hole + QStringLiteral("\">") + all + QStringLiteral("</g>"))
             + QStringLiteral("<g fill=\"url(#") + id + QStringLiteral("lamp)\">") + circles + QStringLiteral("</g><g fill=\"url(#") + id
             + QStringLiteral("hot)\">") + circles + QStringLiteral("</g></g>");
    }
    const QString g = N(grid);
    const QString box = QStringLiteral("maskUnits=\"userSpaceOnUse\" x=\"0\" y=\"0\" width=\"") + g + QStringLiteral("\" height=\"") + g + u'"';
    return QStringLiteral("<g class=\"dh-body\"><g transform=\"scale(") + N(1024.0 / grid) + QStringLiteral(")\">\n    <defs>\n      <mask id=\"") + id + QStringLiteral("led\" ")
         + box + QStringLiteral("><path d=\"") + lamps + QStringLiteral("\" stroke=\"#fff\" stroke-linecap=\"round\" stroke-width=\"") + N(full)
         + QStringLiteral("\" fill=\"none\"/></mask>\n      <mask id=\"") + id + QStringLiteral("eyes\" ") + box + QStringLiteral(">\n        <rect width=\"") + g
         + QStringLiteral("\" height=\"") + g + QStringLiteral("\" fill=\"#fff\"/>\n        <g class=\"dh-slits\" fill=\"#000\">") + eye(left) + eye(right)
         + QStringLiteral("</g>\n      </mask>\n      <radialGradient id=\"") + id + QStringLiteral("lamp\" cx=\".75\" cy=\".1\" r=\"1.02\">\n        <stop offset=\".6\" stop-color=\"")
         + lit + QStringLiteral("\"/><stop offset=\".97\" stop-color=\"") + dim + QStringLiteral("\"/>\n      </radialGradient>\n      <radialGradient id=\"") + id
         + QStringLiteral("hot\" cx=\".66\" cy=\".25\" r=\".31\">\n        <stop stop-color=\"") + highlight + QStringLiteral("\"/><stop offset=\"1\" stop-color=\"") + highlight
         + QStringLiteral("\" stop-opacity=\"0\"/>\n      </radialGradient>\n      <radialGradient id=\"") + id + QStringLiteral("halo\">\n        <stop stop-color=\"") + lit
         + QStringLiteral("\" stop-opacity=\".18\"/><stop offset=\"1\" stop-color=\"") + lit + QStringLiteral("\" stop-opacity=\"0\"/>\n      </radialGradient>\n    </defs>\n    <rect width=\"")
         + g + QStringLiteral("\" height=\"") + g + QStringLiteral("\" fill=\"url(#") + id + QStringLiteral("halo)\" opacity=\"var(--matrix-glow,0)\"/>\n    <g mask=\"url(#") + id
         + QStringLiteral("led)\">\n      <rect width=\"") + g + QStringLiteral("\" height=\"") + g + QStringLiteral("\" fill=\"") + hole + QStringLiteral("\"/>\n      <g mask=\"url(#")
         + id + QStringLiteral("eyes)\">\n        <rect width=\"") + g + QStringLiteral("\" height=\"") + g + QStringLiteral("\" fill=\"url(#") + id
         + QStringLiteral("lamp)\"/>\n        <rect class=\"dh-glint\" width=\"") + g + QStringLiteral("\" height=\"") + g + QStringLiteral("\" fill=\"url(#") + id
         + QStringLiteral("hot)\"/>\n        ")
         + (!pose.isEmpty() ? QStringLiteral("<g class=\"dh-flare\" transform=\"scale(") + N(grid / 20.0) + QStringLiteral(")\" color=\"") + flare
                                  + QStringLiteral("\" fill=\"currentColor\">") + matrixEffect(pose) + QStringLiteral("</g>")
                            : QString())
         + QStringLiteral("\n      </g>\n    </g>\n  </g></g>");
}

// ---- render.ts -------------------------------------------------------------------------------------------
struct Made {
    QString frame, panel, defs, body;
};
struct Ground {
    QString frame, panel, mark;
    bool dark;
    QString defs;
};
// The tile for the themes that offer Dark, Light or Color. A dark tile is lit from above.
Ground ground(const Head &avatar, const Tone &tone, const QString &id) {
    if (avatar.tile == u"light")
        return {Ink, QStringLiteral("#F7F5F0"), Ink, false, {}};
    if (avatar.tile == u"color")
        return {Ink, tone.panel, Ink, false, {}};
    return {QStringLiteral("#000"), QStringLiteral("url(#") + id + QStringLiteral("k)"), QStringLiteral("#FFFFFF"), true,
            QStringLiteral("<radialGradient id=\"") + id
                + QStringLiteral("k\" cx=\".5\" cy=\".12\" r=\"1\"><stop offset=\"0\" stop-color=\"#2B2B33\"/><stop offset=\".6\" stop-color=\"#121216\"/><stop offset=\"1\" "
                                 "stop-color=\"#08080A\"/></radialGradient>")};
}

Made dots(const Head &avatar, const Tone &tone, const QString &id, bool small, const QString &pose) {
    const Ground g = ground(avatar, tone, id);
    const QJsonArray mask = art().value("dots").toObject().value(avatar.pattern).toObject().value(small ? QLatin1String("small") : QLatin1String("large")).toArray();
    const double pitch = small ? 158 : 90, mid = (mask.size() - 1) / 2.0;
    const bool plain = avatar.color == u"ink" || avatar.color == u"paper";
    const QString accent = plain ? g.mark : g.dark ? tone.accent : tone.deep;
    QString dim, lit, hot;
    for (qsizetype r = 0; r < mask.size(); ++r) {
        const QString row = mask.at(r).toString();
        for (qsizetype c = 0; c < row.size(); ++c) {
            const QString xy = QStringLiteral("cx=\"") + N(512 + (c - mid) * pitch) + QStringLiteral("\" cy=\"") + N(512 + (r - mid) * pitch) + u'"';
            if (row.at(c) == u'.') {
                dim += QStringLiteral("<circle ") + xy + QStringLiteral(" r=\"") + tenth(pitch * .08) + QStringLiteral("\"/>");
                continue;
            }
            // Thinking ripples out from the middle. Replying raises each column in turn.
            const double delay = pose == u"replying" ? double(c) : jsRound(std::hypot(c - mid, r - mid) * (small ? 2 : 1));
            const QString lamp = QStringLiteral("<circle ") + xy + QStringLiteral(" r=\"") + (small ? QStringLiteral("63") : QStringLiteral("36.5")) + u'"'
                               + (!pose.isEmpty() ? QStringLiteral(" style=\"--i:") + N(delay) + u'"' : QString()) + QStringLiteral("/>");
            if (row.at(c) == u'o')
                hot += lamp;
            else
                lit += lamp;
        }
    }
    const QString glow = g.dark && !plain ? QStringLiteral("<g fill=\"") + accent + QStringLiteral("\" filter=\"url(#") + id + QStringLiteral("g)\" opacity=\".75\">") + hot
                                                + QStringLiteral("</g>")
                                          : QString();
    const QString body = QStringLiteral("<g fill=\"") + g.mark + QStringLiteral("\" opacity=\"") + (g.dark ? QStringLiteral("0.16") : QStringLiteral("0.13"))
                       + QStringLiteral("\">") + dim + QStringLiteral("</g>") + QStringLiteral("<g class=\"dh-face\">") + glow
                       + QStringLiteral("<g class=\"dh-lamps\" fill=\"") + g.mark + QStringLiteral("\">") + lit + QStringLiteral("</g>")
                       + QStringLiteral("<g class=\"dh-lamps\" fill=\"") + accent + QStringLiteral("\">") + hot + QStringLiteral("</g></g>");
    return {g.frame, g.panel,
            g.defs + QStringLiteral("<filter id=\"") + id + QStringLiteral("g\" x=\"-20%\" y=\"-20%\" width=\"140%\" height=\"140%\"><feGaussianBlur stdDeviation=\"20\"/></filter>"),
            body};
}

Made orb(const Head &avatar, const Tone &tone, const QString &id, bool forward) {
    // A Shapes head's own colour, carried over to an orb, glows in its own shades.
    static const QHash<QString, QStringList> neighbour{
        {"ink", {"#2EC4B6", "#2770D9", "#795CDF"}},   {"mint", {"#078267", "#2770D9", "#D7F36B"}},  {"teal", {"#057E93", "#795CDF", "#6BF3C8"}},
        {"sky", {"#2770D9", "#795CDF", "#22D8C8"}},   {"lilac", {"#795CDF", "#CC3582", "#2770D9"}}, {"pink", {"#CC3582", "#C15003", "#795CDF"}},
        {"coral", {"#CD422C", "#C15003", "#CC3582"}}, {"peach", {"#C15003", "#CC3582", "#FF8A3D"}}, {"butter", {"#C15003", "#CC3582", "#FF8A3D"}},
        {"paper", {"#D9D2C2", "#FFFFFF", "#A39A86"}},
    };
    const Ground g = ground(avatar, tone, id);
    Random random(quint32(avatar.seed));
    const QStringList hues = neighbour.value(avatar.color, {tone.accent, tone.light, tone.deep});
    QString blobs;
    // Two broad drifts of the neighbouring colours, placed opposite each other so they never turn to mud.
    const double turn = random.next() * Tau;
    for (int i = 0; i < 4; ++i) {
        const double angle = turn + i * Tau / 4 + (random.next() - .5) * .8;
        const double reach = 150 + random.next() * 130;
        const double rx = 190 + random.next() * 90;
        const double ry = 140 + random.next() * 70;
        const double rotate = random.next() * 180;
        blobs += QStringLiteral("<ellipse cx=\"") + tenth(512 + std::cos(angle) * reach) + QStringLiteral("\" cy=\"") + tenth(512 + std::sin(angle) * reach)
               + QStringLiteral("\" rx=\"") + tenth(rx) + QStringLiteral("\" ry=\"") + tenth(ry) + QStringLiteral("\" transform=\"rotate(") + tenth(rotate)
               + QStringLiteral(" 512 512)\" fill=\"") + hues.value(1 + i % 2) + QStringLiteral("\" opacity=\".9\"/>");
    }
    const auto filter = [&](const char *name, int deviation) {
        return QStringLiteral("<filter id=\"") + id + QLatin1String(name) + QStringLiteral("\" x=\"-60%\" y=\"-60%\" width=\"220%\" height=\"220%\"><feGaussianBlur stdDeviation=\"")
             + N(deviation) + QStringLiteral("\"/></filter>");
    };
    const QString defs = g.defs + QStringLiteral("<clipPath id=\"") + id + QStringLiteral("c\"><circle cx=\"512\" cy=\"512\" r=\"340\"/></clipPath>") + filter("b", 78)
                       + filter("f", 16) + filter("w", 46) + QStringLiteral("<radialGradient id=\"") + id
                       + QStringLiteral("e\" cx=\".4\" cy=\".34\" r=\".72\"><stop offset=\".62\" stop-color=\"#000\" stop-opacity=\"0\"/><stop offset=\"1\" stop-color=\"#000\" "
                                        "stop-opacity=\".5\"/></radialGradient>")
                       + QStringLiteral("<radialGradient id=\"") + id
                       + QStringLiteral("r\" cx=\".36\" cy=\".3\" r=\".78\"><stop offset=\".8\" stop-color=\"#FFF\" stop-opacity=\"0\"/><stop offset=\".95\" stop-color=\"#FFF\" "
                                        "stop-opacity=\".5\"/><stop offset=\"1\" stop-color=\"#FFF\" stop-opacity=\".1\"/></radialGradient>");
    const auto eye = [](const QString &fill, int dy, double opacity) {
        return QStringLiteral("<g fill=\"") + fill + QStringLiteral("\" opacity=\"") + N(opacity) + QStringLiteral("\" transform=\"translate(0 ") + N(dy)
             + QStringLiteral(")\"><rect x=\"412\" y=\"462\" width=\"54\" height=\"140\" rx=\"27\"/><rect x=\"558\" y=\"462\" width=\"54\" height=\"140\" rx=\"27\"/></g>");
    };
    const QString body = (g.dark ? QStringLiteral("<circle cx=\"512\" cy=\"512\" r=\"350\" fill=\"") + hues.value(0) + QStringLiteral("\" filter=\"url(#") + id
                                       + QStringLiteral("w)\" opacity=\".6\"/>")
                                 : QStringLiteral("<ellipse cx=\"512\" cy=\"892\" rx=\"250\" ry=\"30\" fill=\"") + Ink + QStringLiteral("\" filter=\"url(#") + id
                                       + QStringLiteral("f)\" opacity=\".22\"/>"))
                       + QStringLiteral("<g clip-path=\"url(#") + id + QStringLiteral("c)\"><rect width=\"1024\" height=\"1024\" fill=\"") + hues.value(0)
                       + QStringLiteral("\"/><g filter=\"url(#") + id + QStringLiteral("b)\"><g class=\"dh-drift\">") + blobs
                       + QStringLiteral("</g></g><circle cx=\"512\" cy=\"512\" r=\"340\" fill=\"url(#") + id
                       + QStringLiteral("e)\"/><circle cx=\"512\" cy=\"512\" r=\"340\" fill=\"url(#") + id + QStringLiteral("r)\"/>")
                       + QStringLiteral("<ellipse cx=\"408\" cy=\"330\" rx=\"150\" ry=\"74\" transform=\"rotate(-30 408 330)\" fill=\"#FFF\" filter=\"url(#") + id
                       + QStringLiteral("f)\" opacity=\".85\"/></g>")
                       + QStringLiteral("<ellipse cx=\"372\" cy=\"322\" rx=\"46\" ry=\"26\" transform=\"rotate(-30 372 322)\" fill=\"#FFF\" opacity=\".95\"/>")
                       + (avatar.eyes ? QStringLiteral("<g transform=\"translate(") + (forward ? QStringLiteral("0") : QStringLiteral("34"))
                                            + QStringLiteral(" 0)\"><g class=\"dh-face\">") + eye(Ink, 10, .22) + eye(QStringLiteral("#FFF"), 0, 1)
                                            + QStringLiteral("</g></g>")
                                      : QString());
    return {g.frame, g.panel, defs, body};
}

Made pixel(const Head &avatar, const Tone &tone, const QString &id) {
    static const QList<QList<int>> bodies{{2, 3, 4, 4, 4, 4, 4, 3}, {3, 4, 4, 4, 4, 4, 4, 4}, {3, 4, 4, 4, 4, 4, 3}, {3, 4, 5, 5, 5, 5, 4}, {2, 3, 3, 3, 3, 3, 3, 3, 2}};
    const Ground g = ground(avatar, tone, id);
    Random random(quint32(avatar.seed));
    const auto pick = [&random](int count) { return int(std::floor(random.next() * count)); };
    constexpr int size = 17, cell = 48, origin = 512 - size * cell / 2, mid = 8;
    bool on[size][size] = {};
    const auto put = [&on](int row, int col) {
        if (row >= 0 && row < size && col >= 0 && col <= mid)
            on[row][mid - col] = on[row][mid + col] = true;
    };
    const QList<int> &body = bodies.at(pick(int(bodies.size())));
    const int top = 5, bottom = top + int(body.size()) - 1;
    for (int i = 0; i < body.size(); ++i)
        for (int col = 0; col <= body[i]; ++col)
            put(top + i, col);
    const int wide = body[1];
    switch (pick(5)) { // on top
    case 0: put(top - 1, 0); put(top - 2, 0); put(top - 3, 0); put(top - 3, 1); break;
    case 1: put(top - 1, 2); put(top - 2, 3); put(top - 3, 3); break;
    case 2: put(top - 1, wide); put(top - 1, wide - 1); put(top - 2, wide); break;
    case 3: put(top - 1, wide - 1); put(top - 1, wide - 2); put(top - 2, wide - 1); put(top - 2, wide - 2); break;
    }
    const int arm = top + 4, reach = body[4];
    switch (pick(4)) { // arms
    case 0: put(arm, reach + 1); put(arm, reach + 2); break;
    case 1: put(arm, reach + 1); put(arm - 1, reach + 2); put(arm - 2, reach + 2); break;
    case 2: put(arm, reach + 1); put(arm + 1, reach + 2); break;
    }
    const int feet = body.last();
    switch (pick(4)) { // underneath
    case 0: put(bottom + 1, 1); put(bottom + 2, 1); put(bottom + 2, 2); break;
    case 1: for (int col = 0; col <= feet; col += 2) put(bottom + 1, col); break;
    case 2: put(bottom + 1, 0); put(bottom + 1, 2); put(bottom + 1, feet); put(bottom + 2, feet); break;
    case 3: put(bottom + 1, 2); put(bottom + 1, 1); break;
    }
    const QString ink = g.dark ? QStringLiteral("#000") : Ink, fill = tone.accent;
    const int eyeRow = top + 2, eyeCol = 2;
    // The same seed sequence as older Pixel designs.
    random.next();
    random.next();
    const bool belly = random.next() < .5;
    QString outline, cells, light, shade, tummy;
    const auto box = [](int col, int row, int w = 1, int h = 1) {
        return u'M' + N(origin + col * cell) + u' ' + N(origin + row * cell) + u'h' + N(cell * w) + u'v' + N(cell * h) + u'h' + N(-cell * w) + u'z';
    };
    const auto at = [&on](int row, int col) { return row >= 0 && row < size && col >= 0 && col < size && on[row][col]; };
    for (int row = -1; row <= size; ++row)
        for (int col = -1; col <= size; ++col) {
            if (at(row, col)) {
                cells += box(col, row);
                const bool thick = (at(row, col - 1) && at(row, col + 1)) || (at(row - 1, col) && at(row + 1, col) && (at(row, col - 1) || at(row, col + 1)));
                if (!thick)
                    continue;
                if ((!at(row - 1, col) && at(row + 1, col)) || (!at(row, col - 1) && col < mid && at(row - 1, col)))
                    light += box(col, row);
                else if ((!at(row + 1, col) && at(row - 1, col)) || (!at(row, col + 1) && col > mid))
                    shade += box(col, row);
                else if (belly && row > eyeRow + 2 && row < bottom && std::abs(col - mid) <= 1)
                    tummy += box(col, row);
            } else {
                bool near = false;
                for (int dy = -1; dy <= 1 && !near; ++dy)
                    for (int dx = -1; dx <= 1 && !near; ++dx)
                        near = at(row + dy, col + dx);
                if (near)
                    outline += box(col, row);
            }
        }
    const auto eye = [&](int col) {
        return QStringLiteral("<path d=\"") + box(col, eyeRow, 1, 2) + QStringLiteral("\" fill=\"") + ink + QStringLiteral("\"/><rect x=\"") + N(origin + (col + 1) * cell - 25)
             + QStringLiteral("\" y=\"") + N(origin + eyeRow * cell + 8) + QStringLiteral("\" width=\"17\" height=\"17\" fill=\"#FFF\"/>");
    };
    // The creature sits in the middle of the tile whatever parts it has.
    int first = -1, last = -1;
    for (int row = 0; row < size; ++row)
        for (int col = 0; col < size; ++col)
            if (on[row][col]) {
                if (first < 0)
                    first = row;
                last = row;
                break;
            }
    const double lift = (size - 1 - first - last) * cell / 2.0;
    return {g.frame, g.panel, g.defs,
            QStringLiteral("<g shape-rendering=\"crispEdges\" transform=\"translate(0 ") + tenth(lift) + QStringLiteral(")\">")
                + (g.dark ? QString() : QStringLiteral("<path d=\"") + outline + QStringLiteral("\" fill=\"") + ink + QStringLiteral("\"/>")) + QStringLiteral("<path d=\"")
                + cells + QStringLiteral("\" fill=\"") + fill + QStringLiteral("\"/><path d=\"") + light + QStringLiteral("\" fill=\"") + tone.light
                + QStringLiteral("\" opacity=\".62\"/><path d=\"") + shade + QStringLiteral("\" fill=\"") + tone.deep + QStringLiteral("\"/><path d=\"") + tummy
                + QStringLiteral("\" fill=\"") + tone.light + QStringLiteral("\" opacity=\".7\"/>") + QStringLiteral("<g class=\"dh-face\">") + eye(mid - eyeCol)
                + eye(mid + eyeCol) + QStringLiteral("</g></g>")};
}

QString escapeText(const QString &text) {
    QString out;
    for (const QChar c : text)
        out += QStringLiteral("&\"'<>").contains(c) ? QStringLiteral("&#%1;").arg(c.unicode()) : QString(c);
    return out;
}

Made glyph(const Head &avatar, const Tone &tone, const QString &id) {
    const Ground g = ground(avatar, tone, id);
    const QString text = cleanGlyph(avatar.glyph);
    const bool emoji = isEmoji(text);
    const QString top = avatar.tile == u"color" ? tone.light : QStringLiteral("#FFFFFF"), bottom = avatar.tile == u"color" ? tone.accent : QStringLiteral("#E9E4D8");
    const QString defs = g.defs + QStringLiteral("<linearGradient id=\"") + id + QStringLiteral("t\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"") + top
                       + QStringLiteral("\"/><stop offset=\"1\" stop-color=\"") + bottom + QStringLiteral("\"/></linearGradient><filter id=\"") + id
                       + QStringLiteral("s\" x=\"-50%\" y=\"-50%\" width=\"200%\" height=\"200%\"><feGaussianBlur stdDeviation=\"18\"/></filter>");
    const QString body = (g.dark ? QString() : QStringLiteral("<rect width=\"1024\" height=\"1024\" fill=\"url(#") + id + QStringLiteral("t)\"/>"))
                       + QStringLiteral("<ellipse cx=\"512\" cy=\"838\" rx=\"220\" ry=\"26\" fill=\"#000\" filter=\"url(#") + id + QStringLiteral("s)\" opacity=\"")
                       + (g.dark ? QStringLiteral("0.6") : QStringLiteral("0.2")) + QStringLiteral("\"/>") + QStringLiteral("<g class=\"dh-body\">")
                       + (emoji ? QStringLiteral("<text x=\"512\" y=\"500\" text-anchor=\"middle\" dominant-baseline=\"central\" font-size=\"520\">") + escapeText(text)
                                      + QStringLiteral("</text>")
                                : QStringLiteral("<text x=\"512\" y=\"524\" text-anchor=\"middle\" dominant-baseline=\"central\" font-family=\"ui-rounded,-apple-system,system-ui,sans-serif\" "
                                                 "font-weight=\"800\" font-size=\"")
                                      + (text.toUcs4().size() > 1 ? QStringLiteral("400") : QStringLiteral("560")) + QStringLiteral("\" letter-spacing=\"-12\" fill=\"")
                                      + (g.dark ? (avatar.color == u"ink" ? QStringLiteral("#FFF") : tone.accent) : Ink) + QStringLiteral("\">") + escapeText(text)
                                      + QStringLiteral("</text>"))
                       + QStringLiteral("</g>");
    return {g.frame, g.panel, defs, body};
}
} // namespace

namespace {
// ---- CSS colours, worked out ----------------------------------------------------------------------------
struct Rgba {
    double r = 0, g = 0, b = 0, a = 1;
};
struct Lab {
    double l, a, b;
};
double linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double encoded(double c) { return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }
Lab toOklab(const Rgba &c) {
    const double r = linear(c.r), g = linear(c.g), b = linear(c.b);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}
Rgba fromOklab(const Lab &c, double alpha = 1) {
    const double l = std::pow(c.l + 0.3963377774 * c.a + 0.2158037573 * c.b, 3);
    const double m = std::pow(c.l - 0.1055613458 * c.a - 0.0638541728 * c.b, 3);
    const double s = std::pow(c.l - 0.0894841775 * c.a - 1.2914855480 * c.b, 3);
    const auto clip = [](double v) { return std::clamp(encoded(v), 0.0, 1.0); };
    return {clip(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s), clip(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
            clip(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s), alpha};
}

QStringList arguments(const QString &inside) {
    QStringList out;
    int depth = 0, from = 0;
    for (int i = 0; i < inside.size(); ++i) {
        const QChar c = inside.at(i);
        if (c == u'(')
            ++depth;
        else if (c == u')')
            --depth;
        else if (c == u',' && depth == 0) {
            out << inside.mid(from, i - from).trimmed();
            from = i + 1;
        }
    }
    out << inside.mid(from).trimmed();
    return out;
}
// Splits on spaces outside brackets.
QStringList words(const QString &text) {
    QStringList out;
    int depth = 0;
    QString word;
    for (const QChar c : text) {
        if (c == u'(')
            ++depth;
        else if (c == u')')
            --depth;
        if (c.isSpace() && depth == 0) {
            if (!word.isEmpty())
                out << word;
            word.clear();
        } else
            word += c;
    }
    if (!word.isEmpty())
        out << word;
    return out;
}

struct Value {
    std::optional<Rgba> color;
    std::optional<double> number;
};
Value evaluate(const QString &raw, bool dark);

std::optional<Rgba> colorOf(const QString &text, bool dark) { return evaluate(text, dark).color; }

// A channel of a relative colour: a number, the channel's keyword, or clamp, min and max of those.
double channel(const QString &text, const QHash<QString, double> &named) {
    const QString t = text.trimmed();
    if (named.contains(t))
        return named.value(t);
    const auto call = [&t](const char *name) { return t.startsWith(QLatin1String(name) + u'(') && t.endsWith(u')'); };
    const auto args = [&t, &named] {
        QList<double> out;
        for (const QString &a : arguments(t.mid(t.indexOf(u'(') + 1).chopped(1)))
            out << channel(a, named);
        return out;
    };
    if (call("clamp")) {
        const QList<double> a = args();
        return a.size() == 3 ? std::max(a[0], std::min(a[1], a[2])) : 0;
    }
    if (call("max")) {
        const QList<double> a = args();
        return a.isEmpty() ? 0 : *std::max_element(a.begin(), a.end());
    }
    if (call("min")) {
        const QList<double> a = args();
        return a.isEmpty() ? 0 : *std::min_element(a.begin(), a.end());
    }
    if (t.endsWith(u'%'))
        return t.chopped(1).toDouble() / 100;
    return t.toDouble();
}

Value evaluate(const QString &raw, bool dark) {
    const QString text = raw.trimmed();
    const auto inside = [&text] { return text.mid(text.indexOf(u'(') + 1).chopped(1); };
    const auto is = [&text](const char *name) { return text.startsWith(QLatin1String(name) + u'(') && text.endsWith(u')'); };
    if (is("light-dark")) {
        const QStringList a = arguments(inside());
        return a.size() == 2 ? evaluate(a.at(dark ? 1 : 0), dark) : Value{};
    }
    if (is("var")) {
        // No page colours here: a variable is always its fallback.
        const QStringList a = arguments(inside());
        return a.size() > 1 ? evaluate(QStringList(a.mid(1)).join(u','), dark) : Value{};
    }
    if (is("color-mix")) {
        const QStringList a = arguments(inside());
        if (a.size() != 3)
            return {};
        const bool oklab = a.at(0).contains(QLatin1String("oklab"));
        static const QRegularExpression percent(QStringLiteral("\\s+([0-9.]+)%$"));
        QList<double> shares;
        QList<Rgba> colors;
        for (int i = 1; i < 3; ++i) {
            QString part = a.at(i);
            const QRegularExpressionMatch m = percent.match(part);
            shares << (m.hasMatch() ? m.captured(1).toDouble() / 100 : -1);
            if (m.hasMatch())
                part.chop(m.capturedLength());
            const auto c = colorOf(part, dark);
            if (!c)
                return {};
            colors << *c;
        }
        if (shares[0] < 0 && shares[1] < 0)
            shares = {.5, .5};
        else if (shares[0] < 0)
            shares[0] = 1 - shares[1];
        else if (shares[1] < 0)
            shares[1] = 1 - shares[0];
        const double sum = shares[0] + shares[1];
        if (sum <= 0)
            return {};
        const double p = shares[0] / sum, q = shares[1] / sum, scale = std::min(sum, 1.0);
        const double alpha = colors[0].a * p + colors[1].a * q;
        if (alpha <= 0)
            return {Rgba{0, 0, 0, 0}, {}};
        if (oklab) {
            const Lab x = toOklab(colors[0]), y = toOklab(colors[1]);
            const Lab mixed{(x.l * colors[0].a * p + y.l * colors[1].a * q) / alpha, (x.a * colors[0].a * p + y.a * colors[1].a * q) / alpha,
                            (x.b * colors[0].a * p + y.b * colors[1].a * q) / alpha};
            return {fromOklab(mixed, alpha * scale), {}};
        }
        const auto mix = [&](double Rgba::*c) { return (colors[0].*c * colors[0].a * p + colors[1].*c * colors[1].a * q) / alpha; };
        return {Rgba{mix(&Rgba::r), mix(&Rgba::g), mix(&Rgba::b), alpha * scale}, {}};
    }
    if (is("oklch")) {
        const QStringList w = words(inside());
        if (w.size() == 5 && w.at(0) == u"from") {
            const auto base = colorOf(w.at(1), dark);
            if (!base)
                return {};
            const Lab lab = toOklab(*base);
            double hue = std::atan2(lab.b, lab.a) * 180 / M_PI;
            if (hue < 0)
                hue += 360;
            const QHash<QString, double> named{{"l", lab.l}, {"c", std::hypot(lab.a, lab.b)}, {"h", hue}};
            const double l = channel(w.at(2), named), c = channel(w.at(3), named), h = channel(w.at(4), named) * M_PI / 180;
            return {fromOklab({l, c * std::cos(h), c * std::sin(h)}, base->a), {}};
        }
        if (w.size() == 3) {
            const QHash<QString, double> none;
            const double l = channel(w.at(0), none), c = channel(w.at(1), none), h = channel(w.at(2), none) * M_PI / 180;
            return {fromOklab({l, c * std::cos(h), c * std::sin(h)}), {}};
        }
        return {};
    }
    if (text == u"transparent" || text == u"none")
        return {Rgba{0, 0, 0, 0}, {}};
    if (text.startsWith(u'#') || text == u"white" || text == u"black") {
        const QColor c(text);
        if (!c.isValid())
            return {};
        return {Rgba{c.redF(), c.greenF(), c.blueF(), c.alphaF()}, {}};
    }
    bool ok = false;
    const double number = text.toDouble(&ok);
    if (ok)
        return {{}, number};
    return {};
}

QString written(const Rgba &c) {
    if (c.a <= 0)
        return QStringLiteral("none");
    return QColor::fromRgbF(float(c.r), float(c.g), float(c.b)).name(QColor::HexRgb);
}
} // namespace

QString resolveColors(const QString &markup, bool dark) {
    static const QRegularExpression attribute(QStringLiteral("([a-z-]+)=\"([^\"]*(?:light-dark|color-mix|oklch|var)\\([^\"]*)\""));
    QString out;
    qsizetype from = 0;
    QRegularExpressionMatchIterator it = attribute.globalMatch(markup);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += markup.mid(from, m.capturedStart() - from);
        from = m.capturedEnd();
        const Value value = evaluate(m.captured(2), dark);
        QString result;
        QString extra;
        if (value.color) {
            result = written(*value.color);
            // A colour that is see-through keeps its alpha as the attribute's own opacity.
            if (value.color->a > 0 && value.color->a < 1) {
                const QString name = m.captured(1);
                const QString opacity = name == u"stop-color" ? QStringLiteral("stop-opacity") : name == u"fill" ? QStringLiteral("fill-opacity")
                                      : name == u"stroke" ? QStringLiteral("stroke-opacity") : QString();
                if (!opacity.isEmpty())
                    extra = u' ' + opacity + QStringLiteral("=\"") + js(value.color->a) + u'"';
            }
        } else if (value.number)
            result = js(*value.number);
        else
            result = QStringLiteral("none");
        out += m.captured(1) + QStringLiteral("=\"") + result + u'"' + extra;
    }
    return out + markup.mid(from);
}

QString drawable(const Head &head, const QString &instance, int size, const QString &pose) {
    if (head.theme != u"matrix" || !tones().contains(head.color))
        return markup(head, instance, size, pose);
    static const QRegularExpression unsafe(QStringLiteral("[^a-z0-9_-]"), QRegularExpression::CaseInsensitiveOption);
    const QString id = QStringLiteral("dh") + QString(instance).remove(unsafe) + u'-';
    return matrixMarkup(head, tones().find(head.color)->accent, id, size, !pose.isEmpty(), pose, true);
}

QString headInk(const Head &head) {
    if (head.color == u"ink")
        return Ink;
    const auto tone = tones().find(head.color);
    if (tone == tones().end())
        return Ink;
    return head.color == u"paper" ? tone->panel : tone->accent;
}

QString markup(const Head &raw, const QString &instance, int size, const QString &pose, bool front) {
    const Head head = raw.theme == u"persona" || !tones().contains(raw.color) ? defaultHead(QStringLiteral("default")) : raw;
    static const QRegularExpression unsafe(QStringLiteral("[^a-z0-9_-]"), QRegularExpression::CaseInsensitiveOption);
    const QString id = QStringLiteral("dh") + QString(instance).remove(unsafe) + u'-';
    const Tone &tone = *tones().find(head.color);
    if (head.theme == u"shape") {
        // Lookout's Shapes heads keep the looks of HQ's first renderer; see heads.cpp.
        const QString svg = draw(head, pose.isEmpty() ? QStringLiteral("idle") : QStringLiteral("thinking"), size < 64, std::nullopt).svg;
        return svg.mid(svg.indexOf(u'>') + 1).chopped(6);
    }
    const bool forward = front || !pose.isEmpty();
    const bool compact = size < 64;
    if (head.theme == u"hq")
        return hqMarkup(head, id, size, front, pose);
    if (head.theme == u"matrix")
        return matrixMarkup(head, tone.accent, id, size, forward, pose);
    Made made;
    if (head.theme == u"dots")
        made = dots(head, tone, id, compact, pose);
    else if (head.theme == u"orb")
        made = orb(head, tone, id, forward);
    else if (head.theme == u"pixel")
        made = pixel(head, tone, id);
    else if (head.theme == u"glyph")
        made = glyph(head, tone, id);
    else
        made = {Ink, tone.panel, {}, robotMarkup(head, tone, id + u'r', forward)};
    const QString body = head.theme == u"robot" || head.theme == u"glyph" || head.theme == u"shape" ? made.body
                                                                                                       : QStringLiteral("<g class=\"dh-body\">") + made.body + QStringLiteral("</g>");
    return QStringLiteral("<defs><clipPath id=\"") + id + QStringLiteral("p\"><path d=\"") + QLatin1String(Panel) + QStringLiteral("\"/></clipPath>") + made.defs
         + QStringLiteral("</defs><path d=\"") + QLatin1String(Frame) + QStringLiteral("\" fill=\"") + made.frame + QStringLiteral("\"/><path d=\"") + QLatin1String(Panel)
         + QStringLiteral("\" fill=\"") + made.panel + QStringLiteral("\"/><g clip-path=\"url(#") + id + QStringLiteral("p)\">") + body + QStringLiteral("</g>");
}

} // namespace Heads
