// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QString>
#include <optional>

// Bot heads (HQ's spec 02 §10, and HQ 2's heads): a saved head in any of HQ 2's eight themes, drawn as HQ's own
// renderer draws it, as SVG in a 1024 square. A bot with no saved head wears its default, picked from its name,
// so it looks the same in HQ and here. Hats are never drawn (HQ's owner, 2026-10-08). Shapes heads keep the
// looks, specs and mouths of HQ's first renderer; HQ, Robot, Matrix, Dots, Orb, Pixel and Emoji heads are HQ 2's.
namespace Heads {

struct Head {
    // hq, shape, matrix, robot, dots, orb, pixel or glyph. A head made here with no theme named is a Shapes head.
    QString theme = QStringLiteral("shape");
    QString color = QStringLiteral("mint");
    QString form = QStringLiteral("round");
    QString look = QStringLiteral("slits");
    QString specs = QStringLiteral("none");
    QString mouth = QStringLiteral("none");
    QString tile = QStringLiteral("none");
    bool blush = false;
    int seed = 1;
    // A robot's parts (shape, face, visor, shell, antenna, ears); a character's hair, a Dots face's pattern, an orb's
    // eyes, an Emoji head's glyph, a Shapes head's retired hat, and the HQ head's accent dot.
    QString shape = QStringLiteral("blob");
    QString face = QStringLiteral("pill");
    QString visor = QStringLiteral("band");
    QString shell = QStringLiteral("ink");
    QString antenna = QStringLiteral("none");
    QString ears = QStringLiteral("none");
    QString hair = QStringLiteral("bob");
    QString pattern = QStringLiteral("face");
    QString glyph = QStringLiteral("✨");
    QString hat = QStringLiteral("none");
    bool eyes = true;
    bool accentDot = false;
    bool operator==(const Head &other) const;
};

// FNV-1a over the name's code points, lowercased and trimmed ("default" when empty); never 0.
quint32 nameHash(const QString &profile);
// HQ 2's default: an HQ head in one of the More icon colours, the main profile's with its accent dot.
Head defaultHead(const QString &profile);
// HQ's first default, a plain Shapes head (spec 02 §10.3).
Head defaultShapeHead(const QString &profile);
// HQ's seeded numbers (mulberry32).
struct Random {
    explicit Random(quint32 seed) : state(seed) {}
    double next();
    quint32 state;
};
// ui_meta['dispatch-head'] as HQ 2 reads it: every field checked against its words, anything unknown falling back,
// older heads brought up to date. Nothing when it isn't a head.
std::optional<Head> parse(const QJsonObject &raw);
// The head as it is stored, every field, at HQ 2's version.
QJsonObject toJson(const Head &head);
// The head a profile row wears: its saved head, else its default.
Head forProfile(const QString &profile, const QJsonObject &uiMeta);
// What HQ 2 writes to the gateway (storedHead): the head at its version, no hat, a Matrix head with no robot parts,
// and `headset` for older builds.
QJsonObject storedHead(const Head &head);
// The head carried into another theme, as HQ 2's face editor carries it (themed).
Head themed(const Head &head, const QString &theme);
// A fresh head in a theme, as HQ 2's Shuffle rolls one (rollHead).
Head rollHead(Random &random, const QString &theme);
// A colour still offered in the editor: retired ones read as their nearest.
QString offeredColor(const QString &color);
// The head's colour as one CSS colour, for the bot's accent (headInk).
QString headInk(const Head &head);
// Every value a head's parts can take, as HQ 2's editor offers them.
namespace Words {
extern const QStringList OfferedThemes, HqColors, ShapeColors, ThemeColors, HqForms, ShapeForms, Outlines, OfferedShapes, Visors, Shells,
    Antennas, Ears, Patterns;
}
// One emoji, or up to two letters or digits: all an Emoji head draws.
QString cleanGlyph(const QString &text);
bool isEmoji(const QString &text);

// "idle", "thinking", "speaking", "done" or "offline".
struct Picture {
    QString svg;
    QString placement; // "k 0 0 k tx ty", or empty on a board
    QString outline;   // the outline's path data
    QStringList eyes;  // each eye's markup, for the tests
};
// `compact`: drawn under 64 px, with bolder eyes. `dark`: the page is dark; unknown draws an ink head's rim.
Picture draw(const Head &head, const QString &state = QStringLiteral("idle"), bool compact = true,
             std::optional<bool> dark = false);
// HQ 2's markup for a head that isn't a Shapes head (render.ts headMarkup), as HQ writes it, CSS colours and all:
// `instance` keeps its ids apart, `size` is the picture's size in points, `pose` an activity such as "thinking".
QString markup(const Head &head, const QString &instance, int size, const QString &pose = {}, bool front = false);
// The markup as Lookout draws it: HQ's, except a Matrix head's lamps, which are circles rather than masked caps.
QString drawable(const Head &head, const QString &instance, int size, const QString &pose = {});
// The markup with its CSS colours (light-dark, color-mix, oklch relative colours, var fallbacks) worked out for a
// light or dark page, as plain colours an SVG renderer draws.
QString resolveColors(const QString &markup, bool dark);
// HQ's pose for one of Lookout's states: thinking, replying, success, failure, or none at rest.
QString poseFor(const QString &state);
// The picture at `side` pixels, transparent around a bare head.
QImage render(const Head &head, int side, const QString &state, bool dark);
// A number as JavaScript prints it, as HQ's markup has it.
QString js(double value);

} // namespace Heads
