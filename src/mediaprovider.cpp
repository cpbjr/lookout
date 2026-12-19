// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "mediaprovider.h"

#include <QBuffer>
#include <QImageReader>
#include <QQuickTextureFactory>
#include <QUrl>

#include "backend.h"

namespace {
class MediaResponse : public QQuickImageResponse {
public:
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }

    // On the window's thread, once the bytes are in (or aren't). The engine keeps the response until
    // finished, cancelled or not, so this always ends in it.
    void deliver(const QByteArray &data, const QString &error, const QSize &requested) {
        if (error.isEmpty()) {
            QBuffer buffer;
            buffer.setData(data);
            QImageReader reader(&buffer);
            reader.setAutoTransform(true);
            if (requested.isValid() && reader.size().isValid())
                reader.setScaledSize(reader.size().scaled(requested, Qt::KeepAspectRatio));
            m_image = reader.read();
            if (m_image.isNull())
                m_error = QStringLiteral("Photo not available");
        } else {
            m_error = error;
        }
        emit finished();
    }

private:
    QImage m_image;
    QString m_error;
};
} // namespace

QQuickImageResponse *MediaProvider::requestImageResponse(const QString &id, const QSize &requestedSize) {
    auto *response = new MediaResponse;
    const QString path = QUrl::fromPercentEncoding(id.toUtf8());
    Backend *backend = m_backend;
    QMetaObject::invokeMethod(backend, [backend, response, path, requestedSize] {
        backend->fetchMedia(path, [response, requestedSize](const QByteArray &data, const QString &error) {
            response->deliver(data, error, requestedSize);
        });
    }, Qt::QueuedConnection);
    return response;
}
