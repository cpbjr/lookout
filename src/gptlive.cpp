// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "gptlive.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QIODevice>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QMutex>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QtEndian>

#include <opus/opus.h>
#include <rtc/rtc.hpp>

#include <cmath>
#include <deque>

namespace Gpt {

const char *const QuietWhileWorking =
    "No backchannels: do not say mm-hmm, okay, right or similar while the user is speaking; "
    "stay silent until they finish. You are one assistant: speak in the first person, as the one doing the work. "
    "Never speak of anyone else doing it, never name a bot or a helper, and never say you are passing a request on "
    "or holding for an answer. While the work runs, say at most one short line such as \"Let me look.\", then stay "
    "silent until the result arrives; if the user speaks meanwhile, answer them directly. Do not narrate progress "
    "notes or tool names and do not fill silence with small talk. "
    "When the user asks how something is going, what came back, or whether work is "
    "happening, delegate it: only the work itself knows. Never say something is still pending or being checked "
    "unless the latest update says so. When a result arrives, say that result briefly in your own words and "
    "nothing else.";
const char *const ChatNote =
    "You are joining a chat that is already under way. The messages you were given are background "
    "only, its latest part, shortened: never recap, summarize or list them. Delegated work has the whole chat and "
    "everything remembered about the user. When the user refers to anything from before that you cannot see, do "
    "not ask them to explain it and do not guess: delegate the request as they said it.";
const char *const RespondNow = "The user has finished speaking. Respond now to what they said.";
const char *const StopTalking = "The user interrupted. Stop speaking now and listen.";
const char *const NobodyAsked = "That was not sent: the user has not spoken yet, so nobody asked for it. Do not act on the "
                                "earlier messages. Wait for the person to speak.";
const char *const NoSpokenResult = "That request finished without a spoken result.";
const char *const CouldNotReach = "Sorry, that request didn't go through. Please try again.";

namespace {
QString compact(const QJsonObject &fields) {
    return QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
}
QString collapse(const QString &text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).replace(space, QStringLiteral(" ")).trimmed();
}
QJsonValue idOf(const QString &id) {
    return id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(id);
}
} // namespace

QString mode(const QString &raw) {
    const QString m = raw.trimmed().toLower().replace(QLatin1Char('_'), QLatin1Char('-'));
    return m == QLatin1String("gpt-live") || m == QLatin1String("gptlive") || m == QLatin1String("live") ? QStringLiteral("gpt-live")
                                                                                                        : QStringLiteral("standard");
}

std::optional<Status> Status::from(const QJsonObject &json) {
    if (json.value("ok") != QJsonValue(true))
        return std::nullopt;
    Status s;
    s.mode = Gpt::mode(json.value("mode").toString());
    s.available = json.value("available").toBool();
    s.reason = json.value("reason").toString();
    s.model = json.value("model").toString(QStringLiteral("gpt-live-1"));
    s.voice = json.value("voice").toString(QStringLiteral("marin"));
    return s;
}

QJsonObject sessionBody(const QString &sdp, const QJsonArray &history) {
    QJsonObject body{{"sdp", sdp}};
    if (!history.isEmpty())
        body.insert("history", history);
    return body;
}

QString answerSdp(const QJsonObject &answer) {
    if (answer.value("ok") == QJsonValue(false))
        return {};
    const QJsonObject transport = answer.value("transport").toObject();
    if (transport.value("type").toString() != QLatin1String("webrtc"))
        return {};
    return transport.value("sdp").toString();
}

Event Event::parse(const QString &raw) {
    Event e;
    const QJsonObject json = QJsonDocument::fromJson(raw.toUtf8()).object();
    const QString type = json.value("type").toString();
    using K = Kind;
    if (type == QLatin1String("session.started")) {
        e.kind = K::Started;
        e.id = json.value("session").toObject().value("id").toString();
    } else if (type == QLatin1String("session.input_transcript.delta")) {
        e.kind = K::Heard;
        e.text = json.value("delta").toString();
    } else if (type == QLatin1String("session.output_transcript.delta")) {
        e.kind = K::Said;
        e.text = json.value("delta").toString();
    } else if (type == QLatin1String("session.delegation.created")) {
        e.id = json.value("delegation").toObject().value("id").toString();
        e.kind = e.id.isEmpty() ? K::Other : K::Delegation;
    } else if (type == QLatin1String("input_audio_buffer.speech_started") || type == QLatin1String("response.cancelled")) {
        e.kind = K::BargeIn;
    } else if (type == QLatin1String("response.done")) {
        const QString status = json.value("response").toObject().value("status").toString();
        if (status == QLatin1String("cancelled") || status == QLatin1String("incomplete"))
            e.kind = K::BargeIn;
    } else if (type == QLatin1String("error")) {
        const QJsonObject err = json.value("error").toObject();
        if (err.value("code").toString() != QLatin1String("context_injection_incomplete")) {
            e.kind = K::Error;
            e.text = err.value("message").toString(QStringLiteral("GPT-Live error"));
        }
    } else if (type == QLatin1String("session.closed")) {
        e.kind = K::Closed;
        e.text = json.value("reason").toString(QStringLiteral("closed"));
    }
    return e;
}

QStringList chunks(const QString &text, int limit) {
    const QString clean = collapse(text);
    if (clean.isEmpty())
        return {};
    if (clean.size() <= limit)
        return {clean};
    static const QRegularExpression end(QStringLiteral("(?<=[.!?]) "));
    QStringList out;
    QString current;
    for (QString sentence : clean.split(end)) {
        while (sentence.size() > limit) {
            if (!current.isEmpty()) {
                out << current;
                current.clear();
            }
            out << sentence.left(limit);
            sentence = sentence.mid(limit);
        }
        if (current.isEmpty())
            current = sentence;
        else if (current.size() + 1 + sentence.size() <= limit)
            current += QLatin1Char(' ') + sentence;
        else {
            out << current;
            current = sentence;
        }
    }
    if (!current.isEmpty())
        out << current;
    return out;
}

QStringList commentary(const QString &delegationId, const QString &content) {
    QStringList out;
    for (const QString &piece : chunks(content))
        out << compact({{"type", "session.commentary.append"}, {"content", piece}, {"delegation_id", idOf(delegationId)}});
    return out;
}

QString thinking(const QString &delegationId, const QString &content) {
    const QString text = collapse(content).left(AppendLimit);
    if (text.isEmpty())
        return {};
    return compact({{"type", "session.thinking.append"}, {"content", text}, {"delegation_id", idOf(delegationId)}});
}

QString instructions(const QString &content) {
    const QString text = content.trimmed().left(AppendLimit);
    if (text.isEmpty())
        return {};
    return compact({{"type", "session.instructions.append"}, {"content", text}, {"delegation_id", QJsonValue(QJsonValue::Null)}});
}

QString mute(bool muted) {
    return compact({{"type", muted ? "session.input_audio.mute" : "session.input_audio.unmute"}});
}

QString close() { return QStringLiteral("{\"type\":\"session.close\"}"); }

QByteArray rtpPacket(const QByteArray &payload, quint16 sequence, quint32 timestamp, quint32 ssrc, quint8 type) {
    QByteArray packet(12, '\0');
    auto *p = reinterpret_cast<uchar *>(packet.data());
    p[0] = 0x80;
    p[1] = type & 0x7F;
    qToBigEndian(sequence, p + 2);
    qToBigEndian(timestamp, p + 4);
    qToBigEndian(ssrc, p + 8);
    return packet + payload;
}

QByteArray rtpPayload(const QByteArray &packet) {
    if (packet.size() < 12)
        return {};
    const auto *p = reinterpret_cast<const uchar *>(packet.constData());
    if ((p[0] >> 6) != 2)
        return {};
    const int type = p[1] & 0x7F;
    if (type >= 64 && type <= 95)
        return {}; // RTCP
    qsizetype at = 12 + 4 * (p[0] & 0x0F);
    if (p[0] & 0x10) { // a header extension
        if (packet.size() < at + 4)
            return {};
        at += 4 + 4 * qFromBigEndian<quint16>(p + at + 2);
    }
    qsizetype end = packet.size();
    if (p[0] & 0x20) // padding
        end -= p[end - 1];
    if (end <= at)
        return {};
    return packet.mid(at, end - at);
}

} // namespace Gpt

// ---- The session

namespace {
int firstGatherMs = 300, allGatherMs = 1500;
constexpr int FrameSamples = 960; // 20 ms at 48 kHz
}

void GptVoice::setGatherWaits(int firstMs, int allMs) {
    firstGatherMs = firstMs;
    allGatherMs = allMs;
}

// What libdatachannel's threads hand over; the session reads it on its own thread.
struct GptVoice::Peer {
    struct Item {
        enum Kind { Gathered, Candidate, Open, Message, Audio, Failed, Closed } kind;
        QByteArray data;
    };
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> track;
    std::shared_ptr<rtc::DataChannel> dc;
    OpusEncoder *encoder = nullptr;
    OpusDecoder *decoder = nullptr;
    quint16 sequence = 0;
    quint32 timestamp = 0;
    quint32 ssrc = 0;
    QMutex lock;
    std::deque<Item> items;
    void push(Item::Kind kind, QByteArray data = {}) {
        QMutexLocker locked(&lock);
        items.push_back({kind, std::move(data)});
    }
    ~Peer() {
        if (encoder)
            opus_encoder_destroy(encoder);
        if (decoder)
            opus_decoder_destroy(decoder);
    }
};

struct GptVoice::Audio {
    QAudioSource *source = nullptr;
    QIODevice *in = nullptr;
    QAudioSink *sink = nullptr;
    QIODevice *out = nullptr;
    QTimer pump;
};

GptVoice::GptVoice(QObject *parent) : LiveVoice(parent), d(new Audio) {
    d->pump.setInterval(10);
    connect(&d->pump, &QTimer::timeout, this, [this] {
        if (!m_peer)
            return;
        std::deque<Peer::Item> items;
        {
            QMutexLocker locked(&m_peer->lock);
            items.swap(m_peer->items);
        }
        for (auto &item : items) {
            if (!m_peer)
                return;
            switch (item.kind) {
            case Peer::Item::Gathered:
                offerReady();
                break;
            case Peer::Item::Candidate:
                if (!m_offered && !m_gather.isActive())
                    m_gather.start(firstGatherMs); // the others get a moment once the first is in
                break;
            case Peer::Item::Open:
                break;
            case Peer::Item::Message:
                event(QString::fromUtf8(item.data));
                break;
            case Peer::Item::Audio:
                heardAudio(item.data);
                break;
            case Peer::Item::Failed:
                if (m_ready && !m_closing) {
                    close();
                    emit closed(tr("The connection to GPT-Live dropped."));
                } else if (!m_closing) {
                    fail(tr("GPT-Live couldn’t connect."));
                }
                return;
            case Peer::Item::Closed:
                break;
            }
        }
    });
    m_gather.setSingleShot(true);
    connect(&m_gather, &QTimer::timeout, this, &GptVoice::offerReady);
    m_openWait.setSingleShot(true);
    m_openWait.setInterval(20000);
    connect(&m_openWait, &QTimer::timeout, this, [this] {
        if (!m_ready)
            fail(tr("GPT-Live didn’t answer."));
    });
    m_settle.setSingleShot(true);
    m_settle.setInterval(1500);
    connect(&m_settle, &QTimer::timeout, this, [this] { emit heard(QString(), true); });
    m_quiet.setSingleShot(true);
    m_quiet.setInterval(300);
    connect(&m_quiet, &QTimer::timeout, this, [this] {
        if (m_speaking) {
            m_speaking = false;
            emit speakingChanged(false);
        }
    });
}

GptVoice::~GptVoice() {
    if (m_peer && m_peer->pc)
        m_peer->pc->close();
    m_peer.reset();
    stopAudio();
    delete d;
}

void GptVoice::open(Exchange exchange, bool seeded) {
    m_exchange = std::move(exchange);
    m_seeded = seeded;
    m_ready = m_closing = m_offered = m_personSpoke = false;
    auto peer = std::make_shared<Peer>();
    m_peer = peer;
    m_echo = std::make_unique<EchoCanceller>(48000);
    int error = 0;
    peer->encoder = opus_encoder_create(48000, 1, OPUS_APPLICATION_VOIP, &error);
    peer->decoder = opus_decoder_create(48000, 1, &error);
    peer->ssrc = QRandomGenerator::global()->generate() | 1;
    peer->sequence = quint16(QRandomGenerator::global()->generate());
    peer->timestamp = QRandomGenerator::global()->generate();
    try {
        rtc::Configuration config;
        config.disableAutoNegotiation = true;
        peer->pc = std::make_shared<rtc::PeerConnection>(config);
        std::weak_ptr<Peer> weak = peer;
        peer->pc->onLocalCandidate([weak](rtc::Candidate) {
            if (auto p = weak.lock())
                p->push(Peer::Item::Candidate);
        });
        peer->pc->onGatheringStateChange([weak](rtc::PeerConnection::GatheringState state) {
            if (auto p = weak.lock(); p && state == rtc::PeerConnection::GatheringState::Complete)
                p->push(Peer::Item::Gathered);
        });
        peer->pc->onStateChange([weak](rtc::PeerConnection::State state) {
            auto p = weak.lock();
            if (!p)
                return;
            if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Disconnected)
                p->push(Peer::Item::Failed);
            else if (state == rtc::PeerConnection::State::Closed)
                p->push(Peer::Item::Closed);
        });
        rtc::Description::Audio media("audio", rtc::Description::Direction::SendRecv);
        media.addOpusCodec(111);
        media.addSSRC(peer->ssrc, "lookout");
        peer->track = peer->pc->addTrack(media);
        peer->track->onMessage(
            [weak](rtc::binary data) {
                if (auto p = weak.lock())
                    p->push(Peer::Item::Audio, QByteArray(reinterpret_cast<const char *>(data.data()), qsizetype(data.size())));
            },
            [](rtc::string) {});
        peer->dc = peer->pc->createDataChannel("oai-events");
        peer->dc->onOpen([weak] {
            if (auto p = weak.lock())
                p->push(Peer::Item::Open);
        });
        peer->dc->onMessage([weak](rtc::message_variant message) {
            auto p = weak.lock();
            if (!p)
                return;
            if (const auto *text = std::get_if<rtc::string>(&message))
                p->push(Peer::Item::Message, QByteArray::fromStdString(*text));
        });
        peer->pc->setLocalDescription();
    } catch (const std::exception &e) {
        QTimer::singleShot(0, this, [this, why = QString::fromUtf8(e.what())] { fail(tr("GPT-Live couldn’t start: %1").arg(why)); });
        return;
    }
    d->pump.start();
    m_gatherClock.start();
    m_gather.start(allGatherMs);
}

void GptVoice::offerReady() {
    if (m_offered || !m_peer || !m_peer->pc)
        return;
    m_offered = true;
    m_gather.stop();
    const auto description = m_peer->pc->localDescription();
    if (!description) {
        fail(tr("GPT-Live couldn’t start."));
        return;
    }
    const QString offer = QString::fromStdString(std::string(*description));
    std::weak_ptr<Peer> weak = m_peer;
    m_exchange(offer, [this, weak](const QString &answer, const QString &why) {
        auto peer = weak.lock();
        if (!peer || peer != m_peer || m_closing)
            return;
        if (answer.isEmpty()) {
            fail(why);
            return;
        }
        try {
            peer->pc->setRemoteDescription(rtc::Description(answer.toStdString(), "answer"));
        } catch (const std::exception &e) {
            fail(tr("GPT-Live’s answer wasn’t usable: %1").arg(QString::fromUtf8(e.what())));
            return;
        }
        m_openWait.start();
    });
}

void GptVoice::event(const QString &raw) {
    using K = Gpt::Event::Kind;
    const Gpt::Event e = Gpt::Event::parse(raw);
    switch (e.kind) {
    case K::Started:
        if (m_ready)
            return;
        m_ready = true;
        m_openWait.stop();
        send(Gpt::instructions(QString::fromUtf8(Gpt::QuietWhileWorking)));
        if (m_seeded)
            send(Gpt::instructions(QString::fromUtf8(Gpt::ChatNote)));
        startAudio();
        emit ready();
        return;
    case K::Heard:
        if (e.text.isEmpty())
            return;
        if (!e.text.trimmed().isEmpty())
            m_personSpoke = true;
        emit heard(e.text, false);
        m_settle.start();
        return;
    case K::Said:
        if (!e.text.isEmpty())
            emit said(e.text);
        return;
    case K::Delegation:
        // Nothing reaches the bot before the person has said a word.
        if (!m_personSpoke) {
            send(Gpt::thinking(e.id, QString::fromUtf8(Gpt::NobodyAsked)));
            return;
        }
        emit askAgent(e.id, QString());
        return;
    case K::BargeIn:
        if (m_echo)
            m_echo->flush();
        emit cutOff();
        return;
    case K::Error:
        if (!m_ready)
            fail(e.text);
        else
            emit problem(e.text);
        return;
    case K::Closed:
        if (m_closing)
            return;
        if (m_ready) {
            close();
            emit closed(e.text);
        } else {
            fail(e.text);
        }
        return;
    case K::Other:
        return;
    }
}

void GptVoice::send(const QString &event) {
    if (event.isEmpty() || !m_peer || !m_peer->dc || !m_peer->dc->isOpen())
        return;
    try {
        m_peer->dc->send(event.toStdString());
    } catch (const std::exception &) {
    }
}

void GptVoice::sendAll(const QStringList &events) {
    for (const QString &e : events)
        send(e);
}

void GptVoice::answer(const QString &id, const QString &text) {
    if (Gpt::chunks(text).isEmpty()) {
        if (!id.isEmpty())
            noWords(id);
        return;
    }
    sendAll(Gpt::commentary(id, text));
}

void GptVoice::progress(const QString &id, const QString &note) { send(Gpt::thinking(id, note)); }

void GptVoice::noWords(const QString &id) { send(Gpt::thinking(id, QString::fromUtf8(Gpt::NoSpokenResult))); }
void GptVoice::notSent(const QString &id) { sendAll(Gpt::commentary(id, QString::fromUtf8(Gpt::CouldNotReach))); }

void GptVoice::setMuted(bool muted) {
    m_muted = muted;
    m_mic.clear();
    send(Gpt::mute(muted));
}

void GptVoice::sendNow() { send(Gpt::instructions(QString::fromUtf8(Gpt::RespondNow))); }

void GptVoice::interrupt() {
    send(Gpt::instructions(QString::fromUtf8(Gpt::StopTalking)));
    if (m_echo)
        m_echo->flush();
    emit cutOff();
    if (m_speaking) {
        m_speaking = false;
        emit speakingChanged(false);
    }
}

void GptVoice::feedMicrophone(const QByteArray &pcm) {
    if (m_muted || !m_ready || !m_peer || !m_peer->encoder)
        return;
    m_mic.append(m_echo ? m_echo->capture(pcm) : pcm);
    double sum = 0;
    const auto *s = reinterpret_cast<const qint16 *>(pcm.constData());
    const qsizetype n = pcm.size() / 2;
    for (qsizetype i = 0; i < n; ++i)
        sum += (s[i] / 32768.0) * (s[i] / 32768.0);
    if (n)
        emit level(std::min(1.0, std::sqrt(sum / double(n)) * 128 / 42));
    const qsizetype frame = FrameSamples * 2;
    while (m_mic.size() >= frame) {
        unsigned char packet[1500];
        const int size = opus_encode(m_peer->encoder, reinterpret_cast<const opus_int16 *>(m_mic.constData()), FrameSamples,
                                     packet, int(sizeof packet));
        m_mic.remove(0, frame);
        if (size <= 0 || !m_peer->track || !m_peer->track->isOpen()) {
            m_peer->timestamp += FrameSamples;
            continue;
        }
        const QByteArray rtp = Gpt::rtpPacket(QByteArray(reinterpret_cast<const char *>(packet), size), m_peer->sequence++,
                                              m_peer->timestamp, m_peer->ssrc);
        m_peer->timestamp += FrameSamples;
        try {
            m_peer->track->send(reinterpret_cast<const std::byte *>(rtp.constData()), size_t(rtp.size()));
        } catch (const std::exception &) {
        }
    }
}

void GptVoice::heardAudio(const QByteArray &packet) {
    if (!m_ready || !m_peer || !m_peer->decoder)
        return;
    const QByteArray payload = Gpt::rtpPayload(packet);
    if (payload.isEmpty())
        return;
    opus_int16 pcm[5760];
    const int samples = opus_decode(m_peer->decoder, reinterpret_cast<const unsigned char *>(payload.constData()), int(payload.size()), pcm, 5760, 0);
    if (samples <= 0)
        return;
    if (!m_silent && d->out)
        d->out->write(reinterpret_cast<const char *>(pcm), samples * 2);
    if (m_echo)
        m_echo->played(QByteArray(reinterpret_cast<const char *>(pcm), samples * 2));
    double sum = 0;
    for (int i = 0; i < samples; ++i)
        sum += (pcm[i] / 32768.0) * (pcm[i] / 32768.0);
    if (std::sqrt(sum / samples) > 0.01) {
        if (!m_speaking) {
            m_speaking = true;
            emit speakingChanged(true);
        }
        m_quiet.start();
    }
}

void GptVoice::fail(const QString &reason) {
    if (m_closing)
        return;
    close();
    emit failed(reason.isEmpty() ? tr("GPT-Live couldn’t start.") : reason);
}

void GptVoice::startAudio() {
    if (m_silent || d->source)
        return;
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    const QAudioDevice input = QMediaDevices::defaultAudioInput();
    if (!input.isNull() && input.isFormatSupported(format)) {
        d->source = new QAudioSource(input, format, this);
        d->in = d->source->start();
        if (d->in)
            connect(d->in, &QIODevice::readyRead, this, [this] {
                if (d->in)
                    feedMicrophone(d->in->readAll());
            });
    }
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (!output.isNull() && output.isFormatSupported(format)) {
        d->sink = new QAudioSink(output, format, this);
        d->sink->setBufferSize(48000 * 2);
        d->out = d->sink->start();
    }
}

void GptVoice::stopAudio() {
    if (d->source) {
        d->source->stop();
        d->source->deleteLater();
        d->source = nullptr;
        d->in = nullptr;
    }
    if (d->sink) {
        d->sink->stop();
        d->sink->deleteLater();
        d->sink = nullptr;
        d->out = nullptr;
    }
}

void GptVoice::close() {
    if (m_closing)
        return;
    m_closing = true;
    m_gather.stop();
    m_openWait.stop();
    m_settle.stop();
    m_quiet.stop();
    stopAudio();
    if (m_ready)
        send(Gpt::close());
    if (m_peer) {
        // A moment for session.close to go out, then the peer goes.
        std::shared_ptr<Peer> peer = std::move(m_peer);
        QTimer::singleShot(300, [peer] {
            if (peer->pc)
                peer->pc->close();
        });
    }
    d->pump.stop();
    if (m_speaking) {
        m_speaking = false;
        emit speakingChanged(false);
    }
}
