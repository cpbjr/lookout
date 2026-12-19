// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "headprovider.h"

#include <QUrlQuery>

#include "sessions.h"

QImage HeadProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QString state;
    const Heads::Head head = Heads::fromSource(id, &state);
    const bool dark = QUrlQuery(id.section(QLatin1Char('?'), 1)).queryItemValue(QStringLiteral("dark")) == QLatin1String("1");
    const int side = requestedSize.isValid() ? qMax(requestedSize.width(), requestedSize.height()) : 64;
    const QImage image = Heads::render(head, side, state.isEmpty() ? QStringLiteral("idle") : state, dark);
    if (size)
        *size = image.size();
    return image;
}
