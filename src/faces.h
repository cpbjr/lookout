// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include "heads.h"

// HQ 2's face editor (BotEditor's Edit Face, FaceChoices): the choices a head offers in its theme, worked out here
// so the sheet only draws them. A head travels to and from QML as the map HQ stores (Heads::toJson).
class Faces : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    static QVariantMap toMap(const Heads::Head &head);
    static Heads::Head fromMap(const QVariantMap &map);

    // The picture of a head, for an Image: at rest, or facing you as the editor shows it.
    Q_INVOKABLE QString source(const QVariantMap &head) const;
    // The head with one part changed: "theme" carries it over as HQ 2 does, anything else is that field.
    Q_INVOKABLE QVariantMap with(const QVariantMap &head, const QString &field, const QVariant &value) const;
    // Shuffle: a fresh head in the same theme. Remix: a new creature, light or blob from another seed.
    Q_INVOKABLE QVariantMap shuffle(const QVariantMap &head) const;
    Q_INVOKABLE QVariantMap remix(const QVariantMap &head) const;
    // The editor's sections for the head's theme, in HQ 2's order:
    //   {kind: "themes", options: [{value, label, source, selected}]}
    //   {kind: "variants", title, field, current (its label), options: [{value, label, source, selected}]}
    //   {kind: "colors", current, options: [{value, label, swatch, selected}]}
    //   {kind: "select", title, field, value, options: [{value, label}]}
    //   {kind: "toggle", title, field, on}
    //   {kind: "remix", title}
    //   {kind: "glyph", value}
    Q_INVOKABLE QVariantList sections(const QVariantMap &head) const;
    // What a head's theme, part or colour is called in the editor.
    Q_INVOKABLE QString label(const QString &field, const QString &value) const;

private:
    QHash<QString, QHash<QString, QString>> words() const;
};
