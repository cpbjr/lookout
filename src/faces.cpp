// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "faces.h"

#include <QHash>
#include <QJsonObject>
#include <QRandomGenerator>

#include "sessions.h"

// HQ 2's labels (v2/src/hq/heads/labels.ts), in the window's language.
QHash<QString, QHash<QString, QString>> Faces::words() const {
    const QHash<QString, QHash<QString, QString>> all{
        {"theme", {{"hq", tr("HQ")}, {"robot", tr("Robot")}, {"persona", tr("Character")}, {"dots", tr("Dots")}, {"orb", tr("Orb")}, {"pixel", tr("Pixel")},
                   {"glyph", tr("Emoji")}, {"shape", tr("Shapes")}, {"matrix", tr("Matrix")}}},
        {"shape", {{"dome", tr("Dome")}, {"blob", tr("Round")}, {"puff", tr("Block")}, {"pebble", tr("Wide")}, {"shield", tr("Bucket")}, {"diamond", tr("Hex")},
                   {"cat", tr("Cat")}, {"ghost", tr("Ghost")}, {"cloud", tr("Cloud")}, {"heart", tr("Heart")}, {"star", tr("Star")}, {"drop", tr("Drop")}}},
        {"visor", {{"band", tr("Visor")}, {"goggles", tr("Goggles")}, {"screen", tr("Screen")}, {"none", tr("None")}}},
        {"shell", {{"ink", tr("Ink")}, {"color", tr("Color")}, {"duo", tr("Two-Tone")}, {"chrome", tr("Chrome")}}},
        {"color", {{"ink", tr("Ink")}, {"mint", tr("Mint")}, {"teal", tr("Teal")}, {"sky", tr("Sky")}, {"lilac", tr("Lilac")}, {"pink", tr("Bubblegum")},
                   {"coral", tr("Coral")}, {"peach", tr("Orange")}, {"butter", tr("Butter")}, {"lime", tr("Lime")}, {"paper", tr("Paper")}, {"red", tr("Red")},
                   {"grass", tr("Grass")}, {"forest", tr("Forest")}, {"cobalt", tr("Cobalt")}, {"denim", tr("Denim")}, {"grape", tr("Grape")}, {"plum", tr("Plum")},
                   {"magenta", tr("Magenta")}, {"rose", tr("Rose")}, {"wine", tr("Wine")}, {"caramel", tr("Caramel")}, {"cocoa", tr("Cocoa")}, {"slate", tr("Slate")}}},
        {"antenna", {{"none", tr("None")}, {"bulb", tr("Bulb")}, {"twin", tr("Twin")}, {"bolt", tr("Bolt")}, {"ring", tr("Halo")}}},
        {"ears", {{"none", tr("None")}, {"headset", tr("Headset")}, {"bolts", tr("Bolts")}, {"fins", tr("Fins")}}},
        {"pattern", {{"face", tr("Classic")}, {"grid", tr("Happy")}, {"bloom", tr("Blush")}, {"ring", tr("Curious")}, {"spark", tr("Wink")}, {"wave", tr("Sleepy")}}},
        {"tile", {{"dark", tr("Dark")}, {"light", tr("Light")}, {"color", tr("Color")}, {"none", tr("None")}}},
        {"form", {{"flower", tr("Flower")}, {"sparkle", tr("Sparkle")}, {"clover", tr("Clover")}, {"sun", tr("Sun")}, {"house", tr("House")}, {"cat", tr("Cat")},
                  {"bear", tr("Bear")}, {"bunny", tr("Bunny")}, {"ghost", tr("Ghost")}, {"crown", tr("Crown")}, {"flame", tr("Flame")}, {"mushroom", tr("Mushroom")},
                  {"tall", tr("Tall")}, {"wide", tr("Wide")}, {"pebble", tr("Pebble")}, {"arch", tr("Arch")}, {"shield", tr("Shield")}, {"leaf", tr("Leaf")},
                  {"octagon", tr("Octagon")}, {"round", tr("Round")}, {"blob", tr("Blob")}, {"square", tr("Square")}, {"pill", tr("Pill")},
                  {"triangle", tr("Triangle")}, {"hex", tr("Hex")}, {"cloud", tr("Cloud")}, {"drop", tr("Drop")}, {"star", tr("Star")}, {"heart", tr("Heart")}}},
    };
    return all;
}

QVariantMap Faces::toMap(const Heads::Head &head) { return Heads::toJson(head).toVariantMap(); }

Heads::Head Faces::fromMap(const QVariantMap &map) {
    QJsonObject raw = QJsonObject::fromVariantMap(map);
    if (!raw.contains("v"))
        raw.insert("v", 6);
    return Heads::parse(raw).value_or(Heads::defaultHead(QStringLiteral("default")));
}

QString Faces::label(const QString &field, const QString &value) const {
    const QString found = words().value(field).value(value);
    return found.isEmpty() ? value : found;
}

QString Faces::source(const QVariantMap &head) const { return Heads::source(fromMap(head)); }

QVariantMap Faces::with(const QVariantMap &map, const QString &field, const QVariant &value) const {
    Heads::Head head = fromMap(map);
    if (field == u"theme")
        return toMap(Heads::themed(head, value.toString()));
    QVariantMap next = toMap(head);
    next.insert(field, field == u"glyph" ? QVariant(Heads::cleanGlyph(value.toString())) : value);
    return toMap(fromMap(next));
}

QVariantMap Faces::shuffle(const QVariantMap &map) const {
    Heads::Random random(QRandomGenerator::global()->generate());
    return toMap(Heads::rollHead(random, fromMap(map).theme));
}

QVariantMap Faces::remix(const QVariantMap &map) const {
    QVariantMap next = map;
    next.insert("seed", 1 + int(QRandomGenerator::global()->bounded(1000000)));
    return toMap(fromMap(next));
}

QVariantList Faces::sections(const QVariantMap &map) const {
    using namespace Heads::Words;
    const Heads::Head head = fromMap(map);
    const QString theme = head.theme;
    const auto picture = [](const Heads::Head &h) { return Heads::source(h); };
    QVariantList out;

    QVariantList themes;
    for (const QString &each : OfferedThemes) {
        const Heads::Head next = Heads::themed(head, each);
        themes.append(QVariantMap{{"value", each}, {"label", label("theme", each)}, {"source", picture(next)}, {"selected", each == theme}});
    }
    out.append(QVariantMap{{"kind", "themes"}, {"options", themes}});

    const auto variants = [&](const QString &title, const char *field, const QStringList &options, const QString &labelsOf) {
        QVariantList list;
        const QString current = toMap(head).value(QLatin1String(field)).toString();
        for (const QString &option : options) {
            Heads::Head next = fromMap(with(map, QLatin1String(field), option));
            if (head.accentDot && current != option)
                next.accentDot = false;
            list.append(QVariantMap{{"value", option}, {"label", label(labelsOf, option)}, {"source", picture(next)}, {"selected", current == option}});
        }
        out.append(QVariantMap{{"kind", "variants"}, {"title", title}, {"field", QLatin1String(field)}, {"current", label(labelsOf, current)},
                               {"options", list}});
    };
    const auto select = [&](const QString &title, const char *field, const QStringList &values, const QString &labelsOf) {
        QVariantList list;
        for (const QString &value : values)
            list.append(QVariantMap{{"value", value}, {"label", label(labelsOf, value)}});
        out.append(QVariantMap{{"kind", "select"}, {"title", title}, {"field", QLatin1String(field)},
                               {"value", toMap(head).value(QLatin1String(field))}, {"options", list}});
    };
    const bool wide = theme == u"hq" || theme == u"shape" || theme == u"matrix";
    if (theme == u"glyph")
        out.append(QVariantMap{{"kind", "glyph"}, {"value", head.glyph}});
    if (wide)
        variants(tr("Shape"), "form", theme == u"hq" ? HqForms : theme == u"matrix" ? Outlines : ShapeForms, QStringLiteral("form"));
    if (theme == u"robot") {
        QStringList shapes = OfferedShapes;
        if (!shapes.contains(head.shape))
            shapes << head.shape;
        variants(tr("Head"), "shape", shapes, QStringLiteral("shape"));
    }
    if (theme == u"dots")
        variants(tr("Expression"), "pattern", Patterns, QStringLiteral("pattern"));

    const QString current = Heads::offeredColor(head.color);
    QStringList colors;
    for (const QString &color : theme == u"hq" ? HqColors : wide ? ShapeColors : ThemeColors)
        if (Heads::offeredColor(color) == color)
            colors << color;
    if (!colors.contains(current))
        colors << current;
    QVariantList swatches;
    for (const QString &color : std::as_const(colors)) {
        Heads::Head tinted = head;
        tinted.color = color;
        swatches.append(QVariantMap{{"value", color}, {"label", label("color", color)}, {"swatch", Heads::headInk(tinted)}, {"selected", color == current}});
    }
    out.append(QVariantMap{{"kind", "colors"}, {"current", label("color", current)}, {"options", swatches}});

    if (theme == u"robot") {
        variants(tr("Visor"), "visor", Visors, QStringLiteral("visor"));
        variants(tr("Shell"), "shell", Shells, QStringLiteral("shell"));
    }
    if (theme != u"matrix") {
        if (theme == u"hq")
            out.append(QVariantMap{{"kind", "toggle"}, {"title", tr("Accent dot")}, {"field", "accentDot"}, {"on", head.accentDot}});
        else if (theme == u"robot") {
            select(tr("Antenna"), "antenna", Antennas, QStringLiteral("antenna"));
            select(tr("Ears"), "ears", Ears, QStringLiteral("ears"));
        } else if (theme == u"shape")
            select(tr("Backdrop"), "tile", {"none", "dark", "light", "color"}, QStringLiteral("tile"));
        else
            select(tr("Tile"), "tile", {"dark", "light", "color"}, QStringLiteral("tile"));
        if (theme == u"orb")
            out.append(QVariantMap{{"kind", "toggle"}, {"title", tr("Eyes")}, {"field", "eyes"}, {"on", head.eyes}});
        const QString remix = theme == u"pixel" ? tr("New creature") : theme == u"orb" ? tr("New light")
                            : theme == u"shape" && head.form == u"blob" ? tr("New blob") : QString();
        if (!remix.isEmpty())
            out.append(QVariantMap{{"kind", "remix"}, {"title", remix}});
    }
    return out;
}
