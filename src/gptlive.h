// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include "echo.h"
#include "livevoice.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

// GPT-Live (HQ's spec 3x-gpt-live): OpenAI's full-duplex voice holds the conversation over WebRTC, straight from this
// computer, and hands every real request to the bot as a turn in the chat. The OpenAI key stays on the gateway, which
// trades this computer's SDP offer for OpenAI's answer. Events go both ways on the data channel `oai-events`.
namespace Gpt {

inline const QString StatusPath = QStringLiteral("/api/audio/voice-live/status");
inline const QString SessionPath = QStringLiteral("/api/audio/voice-live/session");
constexpr int AppendLimit = 1400;

struct Status {
    QString mode; // "gpt-live" or "standard", from voice.voice_chat_mode
    bool available = false;
    QString reason, model, voice;
    static std::optional<Status> from(const QJsonObject &json); // nothing for anything but an ok answer
};
// voice.voice_chat_mode as the gateway spells it: gpt-live (or gpt_live, gptlive, live), else standard.
QString mode(const QString &raw);

QJsonObject sessionBody(const QString &sdp, const QJsonArray &history);
QString answerSdp(const QJsonObject &answer); // empty when it isn't one

struct Event {
    enum class Kind { Started, Heard, Said, Delegation, BargeIn, Error, Closed, Other };
    Kind kind = Kind::Other;
    QString text, id;
    static Event parse(const QString &raw);
};

// What goes on the data channel.
QStringList commentary(const QString &delegationId, const QString &content); // one per piece of 1,400 characters at most
QString thinking(const QString &delegationId, const QString &content);
QString instructions(const QString &content);
QString mute(bool muted);
QString close();
QStringList chunks(const QString &text, int limit = AppendLimit); // cut on sentence ends

extern const char *const QuietWhileWorking;
extern const char *const ChatNote;
extern const char *const RespondNow;
extern const char *const StopTalking;
extern const char *const NobodyAsked;
extern const char *const NoSpokenResult;
extern const char *const CouldNotReach;

// Opus in RTP (RFC 7587): what goes out and what comes back on the audio track.
QByteArray rtpPacket(const QByteArray &payload, quint16 sequence, quint32 timestamp, quint32 ssrc, quint8 type = 111);
QByteArray rtpPayload(const QByteArray &packet); // empty for RTCP and anything that isn't RTP

} // namespace Gpt

// One GPT-Live session: the WebRTC peer, the microphone at 48 kHz in Opus, and the voice's Opus on the speaker.
class GptVoice : public LiveVoice {
    Q_OBJECT
public:
    // Posts the offer to the gateway: the answer's SDP, or why there's none.
    using Exchange = std::function<void(const QString &offer, std::function<void(const QString &answer, const QString &why)> done)>;
    explicit GptVoice(QObject *parent = nullptr);
    ~GptVoice() override;

    void open(Exchange exchange, bool seeded);
    void answer(const QString &id, const QString &text) override;
    void noWords(const QString &id) override;
    void notSent(const QString &id) override;
    void setMuted(bool muted) override;
    void sendNow() override;
    void interrupt() override;
    void close() override;
    bool speaking() const override { return m_speaking; }
    bool streams() const override { return true; }
    void progress(const QString &id, const QString &note) override;
    void setSilent(bool silent) override { m_silent = silent; }
    void feedMicrophone(const QByteArray &pcm) override;
    // Tests: the ICE wait, kept short.
    static void setGatherWaits(int firstMs, int allMs);

private:
    struct Peer;
    void event(const QString &raw);
    void send(const QString &event);
    void sendAll(const QStringList &events);
    void heardAudio(const QByteArray &payload);
    void offerReady();
    void fail(const QString &reason);
    void startAudio();
    void stopAudio();

    std::shared_ptr<Peer> m_peer;
    Exchange m_exchange;
    bool m_seeded = false;
    bool m_ready = false;
    bool m_closing = false;
    bool m_offered = false;
    bool m_muted = false;
    bool m_silent = false;
    bool m_speaking = false;
    bool m_personSpoke = false;
    std::unique_ptr<EchoCanceller> m_echo; // the voice taken out of the microphone
    QByteArray m_mic;
    QTimer m_gather;    // the offer goes when gathering is done, or 1.5 s in (0.3 s after the first candidate)
    QTimer m_openWait;  // session.started within 20 s of the answer
    QTimer m_settle;    // the person's words settle 1.5 s after the last piece
    QTimer m_quiet;     // still speaking 0.3 s after the voice's last loud piece
    QElapsedTimer m_gatherClock;
    struct Audio;
    Audio *d = nullptr;
};
