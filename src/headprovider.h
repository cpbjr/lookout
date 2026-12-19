// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QQuickImageProvider>

// image://head/shape?color=…&dark=1: a bot's head, drawn for the page it's on at the size asked (spec 02 §10).
// The window adds dark=1 on a dark page, so a theme change draws the heads again.
class HeadProvider : public QQuickImageProvider {
public:
    HeadProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
