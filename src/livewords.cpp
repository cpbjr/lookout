// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "livewords.h"

#include "gatewayclient.h"
#include "speech.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QIODevice>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>

namespace LiveWords {

bool offered(const QJsonObject &config) {
    const QJsonObject stt = config.value("stt").toObject();
    const QJsonValue streaming = stt.value("streaming");
    const bool on = streaming.toBool(false) || streaming.toString().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
    const QString provider = stt.value("provider").toString().trimmed().toLower();
    return on && !provider.isEmpty() && provider != QLatin1String("local") && provider != QLatin1String("local_command")
           && provider != QLatin1String("none");
}

Split split(const QString &before, const QString &now) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList was = before.split(space, Qt::SkipEmptyParts);
    const QStringList is = now.split(space, Qt::SkipEmptyParts);
    qsizetype same = 0;
    while (same < was.size() && same < is.size() && was.at(same) == is.at(same))
        ++same;
    same = std::min(same, is.size() - 1); // the newest word is never settled
    if (same < 0)
        return {};
    return {is.mid(0, same).join(QLatin1Char(' ')), is.mid(same).join(QLatin1Char(' '))};
}

QUrl socketUrl(const QUrl &base, const QString &profile, const QString &ticket) {
    if (base.scheme() != QLatin1String("http") && base.scheme() != QLatin1String("https"))
        return {};
    QUrl url = base;
    url.setScheme(base.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
    QString prefix = base.path();
    while (prefix.endsWith(QLatin1Char('/')))
        prefix.chop(1);
    url.setPath(prefix + QStringLiteral("/api/audio/transcribe-stream"));
    url.setUserInfo({});
    url.setFragment({});
    url.setQuery(QStringLiteral("profile=%1&ticket=%2")
                     .arg(QString::fromLatin1(QUrl::toPercentEncoding(profile)), QString::fromLatin1(QUrl::toPercentEncoding(ticket))),
                 QUrl::StrictMode);
    return url;
}

} // namespace LiveWords

// ---- The microphone

struct QtLiveWordsMic::Parts {
    QAudioSource *source = nullptr;
    QIODevice *io = nullptr;
};

QtLiveWordsMic::~QtLiveWordsMic() {
    stop();
    delete d;
}

void QtLiveWordsMic::start() {
    if (!d)
        d = new Parts;
    if (d->source)
        return;
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    QAudioFormat format;
    format.setSampleRate(16000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (device.isNull() || !device.isFormatSupported(format)) {
        QTimer::singleShot(0, this, &LiveWordsMic::failed);
        return;
    }
    d->source = new QAudioSource(device, format, this);
    d->io = d->source->start();
    if (!d->io) {
        stop();
        QTimer::singleShot(0, this, &LiveWordsMic::failed);
        return;
    }
    connect(d->io, &QIODevice::readyRead, this, [this] {
        if (d && d->io)
            emit pcm(d->io->readAll());
    });
}

void QtLiveWordsMic::stop() {
    if (!d || !d->source)
        return;
    d->source->stop();
    d->source->deleteLater();
    d->source = nullptr;
    d->io = nullptr;
}

// ---- The socket

GatewayWords::GatewayWords(QObject *parent) : WordsListener(parent) {
    m_openWait.setSingleShot(true);
    m_openWait.setInterval(5000);
    connect(&m_openWait, &QTimer::timeout, this, [this] {
        if (!m_open)
            give_up(); // the socket didn't open within 5 s
    });
    m_finalWait.setSingleShot(true);
    m_finalWait.setInterval(5000);
    connect(&m_finalWait, &QTimer::timeout, this, [this] { finish({}); });
    m_factory = [](QObject *p) -> LiveWordsMic * { return new QtLiveWordsMic(p); };
}

void GatewayWords::start(const QString &profile, const QString &key) {
    cancel();
    ++m_generation;
    m_profile = profile;
    m_key = key;
    m_text.clear();
    m_split = {};
    m_queue.clear();
    m_open = false;
    m_failed = false;
    m_stopping = false;
    m_mic = m_factory ? m_factory(this) : nullptr;
    if (m_mic) {
        connect(m_mic, &LiveWordsMic::pcm, this, [this](const QByteArray &samples) {
            if (m_failed || m_stopping)
                return;
            m_queue.append(samples);
            sendQueued();
        });
        connect(m_mic, &LiveWordsMic::failed, this, &GatewayWords::give_up);
        m_mic->start();
    }
    m_openWait.start();
    dial();
    emit changed();
}

void GatewayWords::dial() {
    if (!m_client)
        return give_up();
    const int generation = m_generation;
    m_client->post(QStringLiteral("/api/auth/ws-ticket"), {}, {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_failed)
            return;
        const QString ticket = QJsonDocument::fromJson(body).object().value("ticket").toString();
        const QUrl url = LiveWords::socketUrl(m_client ? m_client->base() : QUrl(), m_profile, ticket);
        if (status != 200 || ticket.isEmpty() || !url.isValid())
            return give_up();
        m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
        QWebSocket *socket = m_socket;
        connect(socket, &QWebSocket::connected, this, [this, socket] {
            if (socket != m_socket)
                return;
            m_open = true;
            m_openWait.stop();
            socket->sendTextMessage(QStringLiteral("{\"sample_rate\": 16000}"));
            sendQueued();
            if (m_stopping)
                socket->sendTextMessage(QStringLiteral("{\"eos\": true}"));
        });
        connect(socket, &QWebSocket::textMessageReceived, this, [this, socket](const QString &text) {
            if (socket != m_socket)
                return;
            const QJsonObject frame = QJsonDocument::fromJson(text.toUtf8()).object();
            const QString type = frame.value("type").toString();
            if (type == QLatin1String("partial")) {
                if (m_failed)
                    return;
                const QString now = frame.value("text").toString().trimmed();
                m_split = LiveWords::split(m_text, now);
                if (m_tidy) {
                    m_split.settled = m_tidy(m_split.settled);
                    m_split.pending = m_tidy(m_split.pending);
                }
                m_text = now;
                emit changed();
            } else if (type == QLatin1String("final")) {
                finish(frame.value("transcript").toString().trimmed());
            } else if (type == QLatin1String("error")) {
                const QString message = frame.value("message").toString();
                if (!m_open || m_text.isEmpty()) {
                    static const QRegularExpression unsupported(QStringLiteral("live|stream|not (?:available|supported)"),
                                                                QRegularExpression::CaseInsensitiveOption);
                    if (message.contains(unsupported))
                        m_refusedAt = QDateTime::currentDateTimeUtc();
                }
                if (m_stopping)
                    finish({});
                else
                    give_up();
            }
        });
        connect(socket, &QWebSocket::disconnected, this, [this, socket] {
            if (socket != m_socket)
                return;
            if (m_stopping)
                finish({});
            else
                give_up();
        });
        socket->open(QNetworkRequest(url));
    });
}

void GatewayWords::sendQueued() {
    if (!m_open || !m_socket || m_failed)
        return;
    // Pieces of about 100 ms.
    while (m_queue.size() >= 3200) {
        m_socket->sendBinaryMessage(m_queue.left(3200));
        m_queue.remove(0, 3200);
    }
    if (m_stopping && !m_queue.isEmpty())
        m_socket->sendBinaryMessage(std::exchange(m_queue, {}));
}

void GatewayWords::stop() {
    if (m_key.isEmpty() || m_stopping)
        return;
    m_stopping = true;
    if (m_mic)
        m_mic->stop();
    if (m_failed) {
        finish({});
        return;
    }
    m_finalWait.start();
    if (m_open && m_socket) {
        sendQueued();
        m_socket->sendTextMessage(QStringLiteral("{\"eos\": true}"));
    }
}

void GatewayWords::cancel() {
    ++m_generation;
    m_openWait.stop();
    m_finalWait.stop();
    if (m_mic) {
        m_mic->stop();
        m_mic->deleteLater();
        m_mic = nullptr;
    }
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    const bool was = !m_key.isEmpty();
    m_key.clear();
    m_text.clear();
    m_split = {};
    m_queue.clear();
    m_open = false;
    if (was)
        emit changed();
}

void GatewayWords::give_up() {
    if (m_key.isEmpty() || m_failed)
        return;
    m_failed = true;
    m_openWait.stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_text.clear();
    m_split = {};
    emit changed();
    if (m_stopping)
        finish({});
}

void GatewayWords::finish(const QString &words) {
    if (m_key.isEmpty())
        return;
    const QString key = m_key;
    // Only the gateway's final text is the take's words; what was shown while recording never is.
    const QString final = m_failed ? QString() : words;
    cancel();
    emit done(key, final);
}

LocalWords::LocalWords(QObject *parent) : WordsListener(parent) {
    m_settleWait.setSingleShot(true);
    m_settleWait.setInterval(15000); // HQ's LiveWords.settleLimit, for a 14 s window on a slow computer
    connect(&m_settleWait, &QTimer::timeout, this, [this] { finish({}); });
}

void LocalWords::setModel(SpeechModel *model) {
    m_model = model;
}

void LocalWords::start(const QString &, const QString &key) {
    cancel();
    if (!m_model || !m_model->ready() || !m_factory)
        return;
    m_key = key;
    m_audio.clear();
    m_from = m_heardTo = 0;
    m_settledParts.clear();
    m_pending.clear();
    m_busy = m_stopping = m_failed = false;
    const int generation = ++m_generation;
    m_mic = m_factory(this);
    connect(m_mic, &LiveWordsMic::pcm, this, [this, generation](const QByteArray &samples) {
        if (generation != m_generation || m_stopping)
            return;
        m_audio += Speech::floats(samples);
        hearMore();
    });
    connect(m_mic, &LiveWordsMic::failed, this, [this, generation] {
        if (generation != m_generation)
            return;
        m_failed = true; // no microphone here: the gateway transcribes the recording
        m_pending.clear();
        show();
    });
    m_mic->start();
    show();
}

void LocalWords::hearMore() {
    if (m_busy || m_failed || m_key.isEmpty())
        return;
    const qsizetype unsettled = m_audio.size() - m_from;
    const bool grew = m_audio.size() - m_heardTo >= Speech::Rate / 2;
    if (!m_stopping && (!grew || unsettled <= 0))
        return;
    if (m_stopping && unsettled <= 0) {
        finish(m_settledParts.join(QLatin1Char(' ')));
        return;
    }
    QVector<float> sound = m_audio.mid(m_from);
    qsizetype upTo = m_audio.size();
    bool settles = m_stopping;
    if (sound.size() > Speech::WindowSamples) {
        sound.resize(Speech::WindowSamples);
        const qsizetype at = Speech::cut(sound);
        sound.resize(at);
        upTo = m_from + at;
        settles = true;
    }
    m_busy = true;
    const int generation = m_generation;
    m_model->hear(sound, this, [this, generation, upTo, settles](const QString &words, bool ok) {
        heard(generation, upTo, settles, words, ok);
    });
}

void LocalWords::heard(int generation, qsizetype upTo, bool settles, const QString &words, bool ok) {
    if (generation != m_generation)
        return;
    m_busy = false;
    if (!ok) {
        m_failed = true;
        m_pending.clear();
        show();
        if (m_stopping)
            finish({});
        return;
    }
    if (settles) {
        if (!words.isEmpty())
            m_settledParts << words;
        m_from = upTo;
        m_pending.clear();
    } else {
        m_pending = words;
    }
    m_heardTo = upTo;
    show();
    hearMore();
}

void LocalWords::show() {
    QString settled = m_settledParts.join(QLatin1Char(' '));
    QString pending = m_pending;
    if (m_tidy) {
        settled = m_tidy(settled);
        pending = m_tidy(pending);
    }
    m_shownSettled = settled;
    m_shownPending = pending;
    emit changed();
}

void LocalWords::stop() {
    if (m_key.isEmpty() || m_stopping)
        return;
    m_stopping = true;
    if (m_mic)
        m_mic->stop();
    if (m_failed) {
        finish({});
        return;
    }
    m_settleWait.start();
    hearMore();
}

void LocalWords::cancel() {
    ++m_generation;
    m_settleWait.stop();
    if (m_mic) {
        m_mic->stop();
        m_mic->deleteLater();
    }
    m_mic = nullptr;
    const bool was = !m_key.isEmpty();
    m_key.clear();
    m_audio.clear();
    m_settledParts.clear();
    m_pending.clear();
    m_busy = m_stopping = m_failed = false;
    m_shownSettled.clear();
    m_shownPending.clear();
    if (was)
        emit changed();
}

void LocalWords::finish(const QString &words) {
    if (m_key.isEmpty())
        return;
    const QString key = m_key;
    // The model's words for the whole take; empty when it failed, so the gateway hears the recording.
    const QString final = m_failed ? QString() : words.simplified();
    cancel();
    emit done(key, final);
}
