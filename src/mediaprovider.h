// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QQuickAsyncImageProvider>

class Backend;

// image://gateway/<path>: a photo kept on the gateway, read through the signed-in session and kept for a
// while, so a chat's photos draw without each going to disk (spec 1x-attachments, §7.3).
class MediaProvider : public QQuickAsyncImageProvider {
public:
    explicit MediaProvider(Backend *backend) : m_backend(backend) {}
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    Backend *m_backend;
};
