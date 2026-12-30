// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "talk.h"
#include "voicerecord.h"

#include <functional>
#include <optional>

class QWebSocket;

// Grok Live (HQ's spec 3x-grok-live): a third engine for Talk. xAI's realtime Grok voice holds the conversation over a
// WebSocket, straight from this computer; every real request comes back as a call to its one tool and becomes an
// ordinary turn in the chat, and the turn's reply goes back for Grok to say. HQ's push add-on (0.9.26 or later) keeps
// the xAI login or key and hands out a short-lived secret for one session.
namespace Grok {

inline const QString Route = QStringLiteral("/api/plugins/hermes-hq-push/voice/grok-live");
constexpr int SampleRate = 24000;
constexpr int AnswerLimit = 4000;
inline const QString ToolName = QStringLiteral("ask_agent");

struct Status {
    bool available = false;
    QString auth, reason, model, voice;
    static std::optional<Status> from(const QJsonObject &json); // nothing for anything but an ok answer
};

struct Session {
    QString clientSecret;
    QUrl url;
    QString voice, instructions, auth;
    // Only wss://api.x.ai, with no user, password or other port.
    static bool allowedUrl(const QUrl &url);
    static std::optional<Session> from(const QJsonObject &json);
};
// Tests: the realtime socket's host and scheme that are allowed in its place.
void allowForTests(const QString &scheme, const QString &host, int port);

struct Event {
    enum class Kind { SessionCreated, SessionUpdated, InputTranscript, OutputTranscript, Audio, SpeechStarted, ResponseCreated,
                      ResponseDone, FunctionCall, Error, Other };
    Kind kind = Kind::Other;
    QString itemId, text, callId, name, arguments, code;
    bool final = false;
    QByteArray audio;
    static Event parse(const QString &raw);
};

// What goes to xAI.
QString sessionUpdate(const QString &voice, const QString &instructions, bool seeded);
QStringList historyItems(const QJsonArray &history);
QString append(const QByteArray &pcm);
QString functionOutput(const QString &callId, const QString &answer, const QString &note = {});
QString agentSays(const QString &text);
QString responseCreate(const QString &instructions = {});
QString responseCancel();
QString responseWithoutTools();
QString request(const QString &arguments); // {"request": "..."} → the request, or empty
QString collapse(const QString &text);
bool benignError(const QString &message, const QString &code);
extern const char *const OneVoiceNote;
extern const char *const ChatNote;
extern const char *const SayResultNote;
extern const char *const NoWordsNote;
extern const char *const NotSentNote;
extern const char *const ReplacedNote;
extern const char *const NobodyAskedNote;
extern const char *const SpokenOnlyNote;

// The chat's text turns as a session's seed, newest kept: at most 40 messages and 12,000 characters (1,500 a turn).
QJsonArray history(const QList<std::pair<bool, QString>> &turns, int messages = 40, int chars = 12000, int perTurn = 1500);
// A delegation's voice_context: the spoken-only note, then the newest of the exchange that fits 6,000 characters.
QString voiceContext(const QString &exchange);

// The session's bookkeeping, apart from audio and the socket.
struct Calls {
    struct Action {
        enum class Kind { Send, Play, Flush, Ready, Heard, Said, AskAgent, Error };
        Action(Kind k, QString t = {}, QString c = {}, QByteArray a = {})
            : kind(k), text(std::move(t)), callId(std::move(c)), audio(std::move(a)) {}
        Kind kind;
        QString text; // send: the event; heard/said: words; askAgent: request; error: message
        QString callId;
        QByteArray audio;
        bool final = false; // heard: the end of what the person said
    };
    QStringList open;
    bool responseInFlight = false;
    bool ready = false;
    bool personSpoke = false;
    QHash<QString, QString> heardItems;

    QList<Action> receive(const Event &event);
    QList<Action> answer(const QString &callId, const QString &text); // the turn's reply, or news when no call waits
    QList<Action> noWords(const QString &callId);
    QList<Action> notSent(const QString &callId);
};

} // namespace Grok

// One Grok Live session: the socket, the microphone at 24 kHz and the voice's audio on the speaker.
class GrokVoice : public QObject {
    Q_OBJECT
public:
    explicit GrokVoice(QObject *parent = nullptr);
    ~GrokVoice() override;

    // Opens the session, seeded with the chat's latest part. ready() or failed() follows.
    void open(const Grok::Session &session, const QJsonArray &seed);
    void answer(const QString &callId, const QString &text);
    void noWords(const QString &callId);
    void notSent(const QString &callId);
    void setMuted(bool muted);
    void sendNow();
    void interrupt();
    void close();
    bool speaking() const;
    // Tests: the microphone and speaker are left out, and sound is fed by hand.
    void setSilent(bool silent) { m_silent = silent; }
    void feedMicrophone(const QByteArray &pcm);

signals:
    void ready();
    void failed(const QString &reason);  // before it was ready: Talk carries on with the standard engine
    void closed(const QString &reason);  // dropped once ready, without being asked
    void heard(const QString &text, bool final); // the person's words
    void said(const QString &text);      // the voice's words
    void askAgent(const QString &callId, const QString &request);
    void speakingChanged(bool speaking);
    void level(double level);
    void problem(const QString &message);

private:
    void run(const QList<Grok::Calls::Action> &actions);
    void send(const QString &event);
    void play(const QByteArray &pcm);
    void flush();
    void startAudio();
    void stopAudio();

    QWebSocket *m_socket = nullptr;
    Grok::Calls m_calls;
    Grok::Session m_session;
    QJsonArray m_seed;
    bool m_muted = false;
    bool m_silent = false;
    bool m_closing = false;
    bool m_speaking = false;
    QByteArray m_mic;    // microphone pieces waiting for ~100 ms
    QTimer m_openWait;   // session.created within 15 s
    QTimer m_setupWait;  // session.updated within 5 s of the setup
    QTimer m_speechTail; // still speaking 0.3 s after the last queued audio ends
    QElapsedTimer m_playClock;
    double m_queuedMs = 0;
    struct Audio;
    Audio *d = nullptr;
};

// Talk with Grok Live: the conversation's state for the dock, the chat's turns for each request, and the fall back to
// the standard engine when the session can't open or drops (spec 3x-grok-live, §4).
class GrokTalk : public QObject {
    Q_OBJECT
public:
    using VoiceFactory = std::function<GrokVoice *(QObject *parent)>;
    struct Hooks {
        std::function<bool(const QString &text, const QString &context)> submit; // a turn in the chat
        std::function<void()> stopTurn;
    };
    explicit GrokTalk(QObject *parent = nullptr);
    void setVoiceFactory(VoiceFactory factory) { m_factory = std::move(factory); }
    void setHooks(Hooks hooks) { m_hooks = std::move(hooks); }
    void setClockScale(double scale) { m_scale = scale; }

    void begin(const Grok::Session &session, const QJsonArray &seed, const Talk::Config &config, bool turnRunning);
    bool running() const { return m_voice != nullptr; }
    GrokVoice *voice() const { return m_voice; }
    Talk::DockView view(const QString &name) const;
    bool muted() const { return m_muted; }
    double level() const { return m_level; }
    double elapsedSeconds() const;
    QString exchange() const;

    // What the chat tells the conversation.
    void turnRunning(bool running);
    void reply(const QString &speech); // a reply finished, cleaned for speech
    void mute();
    void pressCenter();
    void end();

signals:
    void changed();
    void fellBack(const QString &reason); // the session couldn't open or dropped: the standard engine goes on
    void finished(const Talk::End &end);
    // What was said, for the chat to keep: sent as the conversation ends or falls back (VoiceRecord).
    void recorded(const QString &message);

private:
    void stopVoice();
    void flushRecord();
    void heard(const QString &text, bool final);
    void touch();

    VoiceFactory m_factory;
    Hooks m_hooks;
    QPointer<GrokVoice> m_voice;
    Talk::Config m_config;
    double m_scale = 1;
    bool m_ready = false;
    bool m_muted = false;
    bool m_speaking = false;
    bool m_turn = false;
    bool m_turnSeen = false;
    bool m_replied = false;
    QString m_call;
    QString m_utterance;
    double m_level = 0;
    QList<std::pair<bool, QString>> m_heard; // since the last request: (the voice?, words)
    QList<VoiceRecord::Turn> m_record;       // everything said in this session
    QElapsedTimer m_clock;
    QElapsedTimer m_quiet;
    QTimer m_ticker;
};
