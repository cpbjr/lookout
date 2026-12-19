// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QString>
#include <optional>

// Bot heads (HQ's spec 02 §10): the Shapes theme every saved head uses, drawn as HQ's own renderer draws it, as
// SVG in a 1024 square. A bot with no saved head wears its default, picked from its name, so it looks the same
// in HQ and here. Hats are never drawn (HQ's owner, 2026-10-08); the other six themes draw the default for now.
namespace Heads {

struct Head {
    QString color = QStringLiteral("mint");
    QString form = QStringLiteral("round");
    QString look = QStringLiteral("slits");
    QString specs = QStringLiteral("none");
    QString mouth = QStringLiteral("none");
    QString tile = QStringLiteral("none");
    bool blush = false;
    int seed = 1;
};

// FNV-1a over the name's code points, lowercased and trimmed ("default" when empty); never 0.
quint32 nameHash(const QString &profile);
Head defaultHead(const QString &profile);
// ui_meta['dispatch-head'] as HQ reads it (spec §10.2); nothing when it isn't a Shapes head.
std::optional<Head> parse(const QJsonObject &raw);
// The head a profile row wears: its saved Shapes head, else its default.
Head forProfile(const QString &profile, const QJsonObject &uiMeta);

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
// The picture at `side` pixels, transparent around a bare head.
QImage render(const Head &head, int side, const QString &state, bool dark);
// A number as JavaScript prints it, as HQ's markup has it.
QString js(double value);

} // namespace Heads
