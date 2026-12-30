// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>

#include <deque>
#include <functional>
#include <optional>

// Talk with <bot> (HQ's spec 3x-talk, §4): a spoken conversation in the chat on screen. The microphone hears you, a
// pause sends what you said through the gateway's speech to text as an ordinary message, and the reply is read out in
// the gateway's voice. Every rule here is ported from HQ's TalkLoop, TalkVAD, TalkStopWord, TalkEcho and
// TalkDockState, which follow the Hermes desktop app's own.
namespace Talk {

constexpr double SpeechLevel = 0.075;
constexpr int SilenceDefaultMs = 1250;
constexpr double BargeSettle = 5;           // s: barged-in words wait this long for the stopped turn to end
constexpr double InterruptedLifetime = 120; // s
constexpr int MeterFailureMinMs = 750;
constexpr int MeterFailureLimit = 2;
constexpr int TranscribeFailureLimit = 3;

// The meter's scale: min(1, rms × 128 / 42) of samples in −1…1, so about −32 dBFS reads 0.075.
double level(const qint16 *samples, qsizetype count);

// The config a conversation needs (spec §3.1): missing keys take Hermes' defaults.
struct Config {
    int silenceMs = SilenceDefaultMs; // 1.25 s, unless voice.silence_duration differs from Hermes' 3.0
    bool bargeIn = true;
    std::optional<double> bargeMultiplier;
    std::optional<QStringList> stopPhrases; // unset: the built-in English list; empty: off
    static Config from(const QJsonObject &config);
};

// The clock's scale, for tests: every window in seconds is divided by it.
struct Clock {
    double scale = 1;
    double idleTakeMs() const { return 12000 / scale; }
    double longestTakeMs() const { return 60000 / scale; }
    double stillListening() const { return 30 / scale; }
    double silencePause() const { return 120 / scale; }
};

// Spoken stop phrases: only the whole utterance, optionally addressed to Hermes ("hey hermes, stop").
namespace StopWord {
QString normalize(const QString &text);
bool isStop(const QString &transcript, const std::optional<QStringList> &phrases);
const QStringList &phrases();
} // namespace StopWord

// The echo guard: words the microphone heard while the bot spoke that are the bot's own.
namespace Echo {
double ratio(const QString &a, const QString &b); // difflib's SequenceMatcher.ratio()
bool isEcho(const QString &transcript, const QString &spoken, double threshold = 0.6);
} // namespace Echo

// When one take ends: quiet after speech, nothing said at all, or the longest take.
struct Endpoint {
    enum class Verdict { None, EndOfSpeech, Idle, Cap };
    double silenceMs = SilenceDefaultMs;
    double idleMs = 12000;
    double capMs = 60000;
    bool heardSpeech = false;
    double elapsedMs = 0;
    double quietMs = 0;
    Verdict feed(double level, double ms);
};

// Hears the person start talking while the bot works or speaks, then the end of what they said.
class BargeMonitor {
public:
    enum class Event { None, Speech, UtteranceEnded };
    explicit BargeMonitor(std::optional<double> multiplier = {}, double silenceMs = SilenceDefaultMs);
    double trigger(bool playing) const;
    Event feed(double level, double now, bool playing);
    bool tripped() const { return m_tripped; }

private:
    void pushFloor(double level);
    double m_floorScale;
    double m_playbackMin;
    double m_silenceMs;
    QList<double> m_floor;
    double m_quietFloor = 0;
    std::optional<double> m_calibratedSince;
    bool m_floorLocked = false;
    std::deque<std::pair<bool, double>> m_recent;
    bool m_wasPlaying = false;
    bool m_playbackSeen = false;
    double m_lastPlayingAt = 0;
    double m_graceUntil = 0;
    bool m_tripped = false;
    double m_trippedAt = 0;
    std::optional<double> m_quietSince;
};

enum class Status { Idle, Listening, Transcribing, Thinking, Speaking };
enum class Silence { Ok, Still, Pause };

// What the bar draws (spec §6.2): first match wins.
struct DockView {
    QString phase;  // starting, listening, stillListening, lostSpeech, transcribing, thinking, speaking, muted, reconnecting
    QString title;
    QString hint;
    QString visual; // listen, speak, think, muted, wait
    QString center; // sendNow, spinner, stop, interrupt
    bool centerEnabled = false;
};
DockView view(Status status, bool muted, bool reconnecting, bool lostSpeech, Silence silence, bool listened,
              const QString &name, bool bargeIn = true);
QString elapsed(double seconds); // 0:07, 2:14, 1:02:03

// How a conversation ended.
struct End {
    enum class Kind { User, Said, Paused, Stopped };
    Kind kind = Kind::User;
    QString cause;  // paused: interrupted, silence, routeLost
    QString title;  // stopped
    QString message;
    QString detail;
};

// The paused or stopped card that takes the bar's place (spec §6.3, §6.4).
QVariantMap pausedNotice(const QString &cause, const QString &name, const QString &detail = {});
QVariantMap stoppedNotice(const QString &title, const QString &message, const QString &detail = {});
QString shortReason(const QString &reason); // the reason when it reads as one sentence, or empty

struct Effect {
    enum class Kind {
        BeginTake, FinishTake, CancelTake, Transcribe, Discard, Submit, StopTurn, Speak, StopSpeech,
        ArmBarge, DisarmBarge, Ended
    };
    Kind kind;
    QString file;
    QString text;
    bool interrupted = false;
    int key = 0;
    End end;
};

struct Input {
    enum class Kind {
        Start, MicReady, MicFailed, Level, TakeEnded, Transcript, TranscribeFailed, TurnRunning, Reply,
        SpeechStarted, SpeechFinished, SpeechFailed, BargeSpeech, BargeUtterance, MuteToggled, SpeaksReplies,
        SendNow, StopOrInterrupt, EndIt, Connection, Tick, Interrupted, QuestionWaiting, OtherAudio, ChatClosed
    };
    Kind kind;
    double level = 0;
    QString file;
    bool flag = false;       // heardSpeech, running, open, waiting, playing, speaks, pending, fatal
    bool meterFailed = false;
    int ms = 0;
    QString text;            // transcript, reason, reply text, cause
    QString detail;
    QString title;
    int key = 0;
};

struct State {
    Status status = Status::Idle;
    bool speaksReplies = true;
    bool bargeIn = true;
    std::optional<QStringList> stopPhrases;
    Clock clock;
    bool started = false;
    bool micReady = false;
    bool listened = false;
    bool muted = false;
    bool autoMuted = false;
    bool connectionOpen = true;
    bool lostSpeech = false;
    bool takeOpen = false;
    bool takeTainted = false;
    bool forceSend = false;
    bool turnRunning = false;
    bool bargeArmed = false;
    bool awaitingBargeUtterance = false;
    bool transcribingBarge = false;
    std::optional<double> interruptedAt;
    QString pendingSubmit;
    double pendingSince = 0;
    int transcribeFailures = 0;
    int meterFailures = 0;
    enum class Speech { None, Open, Speaking, Done };
    Speech speech = Speech::None;
    int speechKey = 0;
    int ignoredKey = 0;   // a reply that was there when the prompt went out, or was cut off: never spoken
    int lastReplyKey = 0;
    QString spokenText;   // what the bot has been saying this turn, for the echo guard
    double lastSpeechAt = 0;
    Silence silence = Silence::Ok;
    QString problem;      // one turn's failure, shown until the next change of state
    QString problemDetail;
    bool ended = false;

    DockView dock(const QString &name) const {
        return view(status, muted, !connectionOpen, lostSpeech, silence, listened, name, bargeIn);
    }
};

// The conversation loop: a pure reducer (spec §4.2). `now` in seconds on a steady clock.
QList<Effect> reduce(State &state, const Input &input, double now);

// The microphone side of a conversation: takes that end by themselves, and the barge-in monitor.
class Capture : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void prepare() = 0;                   // answers ready() or failed()
    virtual void beginTake(int silenceMs) = 0;
    virtual void finishTake() = 0;                // Send Now
    virtual void cancelTake() = 0;
    virtual void armBarge(std::function<bool()> playing, std::optional<double> multiplier, int silenceMs) = 0;
    virtual void disarmBarge() = 0;
    virtual void shutDown() = 0;
signals:
    void ready();
    void failed(const QString &title, const QString &message, const QString &detail);
    void level(double level);
    // A take as a 16 kHz mono WAV file.
    void takeEnded(const QString &path, bool heardSpeech, bool meterFailed, int ms);
    void bargeSpeech();
    void bargeUtterance(const QString &path); // empty: nothing usable
    void interrupted(const QString &cause, const QString &detail);
};

// The microphone through Qt Multimedia: 16 kHz mono 16-bit, levels about 30 times a second, a second of pre-roll so a
// barge-in starts at its first syllable.
class QtCapture : public Capture {
    Q_OBJECT
public:
    explicit QtCapture(const QString &dir, QObject *parent = nullptr);
    ~QtCapture() override;
    void prepare() override;
    void beginTake(int silenceMs) override;
    void finishTake() override;
    void cancelTake() override;
    void armBarge(std::function<bool()> playing, std::optional<double> multiplier, int silenceMs) override;
    void disarmBarge() override;
    void shutDown() override;
    static QByteArray wav(const QByteArray &pcm, int sampleRate = 16000);

private:
    void read();
    void feed(const qint16 *samples, qsizetype count);
    QString writeTake(const QByteArray &pcm);
    struct Parts;
    Parts *d;
};

// A conversation in one chat: the loop, its microphone and its clock. The backend does what it asks.
class Session : public QObject {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const QString &path, std::function<void(const QString &words, const QString &failure, const QString &detail)>)> transcribe;
        std::function<bool(const QString &text, bool interrupted)> submit;
        std::function<void()> stopTurn;
        std::function<void(int key)> speak;
        std::function<void()> stopSpeech;
        std::function<bool()> speechAudible;
    };
    Session(Capture *capture, Hooks hooks, const Config &config, bool speaksReplies, Clock clock, QObject *parent = nullptr);
    ~Session() override;

    void start();
    void input(const Input &in);
    const State &state() const { return m_state; }
    double elapsedSeconds() const;
    bool ended() const { return m_state.ended; }
    // Tests: the clock in milliseconds.
    void setClock(std::function<double()> now) { m_now = std::move(now); }
    double now() const;

signals:
    void changed();
    void tick();
    void finished(const Talk::End &end);

private:
    void apply(const QList<Effect> &effects);

    QPointer<Capture> m_capture;
    Hooks m_hooks;
    Config m_config;
    State m_state;
    QElapsedTimer m_clock;
    std::function<double()> m_now;
    double m_startedAt = 0;
    QTimer m_ticker;
};

} // namespace Talk

Q_DECLARE_METATYPE(Talk::End)

// The bar a conversation shows in the composer's place, and the card left when one ends by itself. One conversation at a
// time, in the chat on screen; a paused or stopped card is kept for its chat while Lookout runs.
class LiveTalk;

class TalkDock : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString hint READ hint NOTIFY changed)
    Q_PROPERTY(QString visual READ visual NOTIFY changed)
    Q_PROPERTY(QString center READ center NOTIFY changed)
    Q_PROPERTY(bool centerEnabled READ centerEnabled NOTIFY changed)
    Q_PROPERTY(QString centerLabel READ centerLabel NOTIFY changed)
    Q_PROPERTY(bool muted READ muted NOTIFY changed)
    Q_PROPERTY(bool speaksReplies READ speaksReplies NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(QString elapsed READ elapsed NOTIFY tick)
    Q_PROPERTY(QVariantList bars READ bars NOTIFY tick)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    // The paused or stopped card for the chat on screen: {kind, title, message, detail, action}, or empty.
    Q_PROPERTY(QVariantMap notice READ notice NOTIFY changed)
    // "Voice chat ended · m:ss", for a moment after the person ended it.
    Q_PROPERTY(QString endedCaption READ endedCaption NOTIFY changed)
    // "standard", "grok-live" or "gpt-live": the engine of the conversation that runs.
    Q_PROPERTY(QString engine READ engine NOTIFY changed)

public:
    using CaptureFactory = std::function<Talk::Capture *(QObject *parent)>;
    explicit TalkDock(QObject *parent = nullptr);
    ~TalkDock() override;

    void setHooks(Talk::Session::Hooks hooks) { m_hooks = std::move(hooks); }
    void setCaptureFactory(CaptureFactory factory) { m_factory = std::move(factory); }
    void setClock(Talk::Clock clock, std::function<double()> nowMs = {}) { m_clockScale = clock; m_now = std::move(nowMs); }
    void setChat(const QString &chat, const QString &name);
    // Starts here, with the gateway's voice settings; one in another chat ends first.
    void begin(const Talk::Config &config, bool speaksReplies);
    // A notice before anything starts (Speech to Text off, no microphone).
    void refuse(const QVariantMap &notice);
    // A live voice (Grok Live, GPT-Live) holds this conversation: the bar shows its state, and its buttons reach it.
    void setLive(LiveTalk *live);
    void beginLive();
    // A line under the bar for a moment, such as why the standard voice took over.
    void showNote(const QString &note);
    QString engine() const;

    // What the chat tells the conversation.
    void feed(const Talk::Input &in);
    Talk::Session *session() const { return m_session; }

    bool active() const { return (m_session && !m_session->ended()) || liveRunning(); }
    bool liveRunning() const;
    QString phase() const { return m_view.phase; }
    QString title() const { return m_view.title; }
    QString hint() const;
    QString visual() const { return m_view.visual; }
    QString center() const { return m_view.center; }
    bool centerEnabled() const { return m_view.centerEnabled; }
    QString centerLabel() const;
    bool muted() const;
    bool speaksReplies() const { return m_speaks; }
    QString problem() const { return m_session ? m_session->state().problem : QString(); }
    QString elapsed() const;
    QVariantList bars() const;
    QString name() const { return m_name; }
    QVariantMap notice() const { return m_notices.value(m_chat); }
    QString endedCaption() const { return m_caption; }
    QString chat() const { return m_sessionChat; }

    Q_INVOKABLE void mute();
    Q_INVOKABLE void pressCenter();
    Q_INVOKABLE void end();
    Q_INVOKABLE void setSpeaksReplies(bool on);
    Q_INVOKABLE void closeNotice();
    Q_INVOKABLE void copyNotice();
    Q_INVOKABLE void copyProblem();

signals:
    void changed();
    void tick();
    // Resume or Try Again on a card: the backend starts a new conversation with fresh settings.
    void startAsked();
    void settingsAsked();

private:
    void refresh();
    void finished(const Talk::End &end);

    Talk::Session::Hooks m_hooks;
    CaptureFactory m_factory;
    Talk::Clock m_clockScale;
    std::function<double()> m_now;
    QPointer<Talk::Session> m_session;
    QPointer<LiveTalk> m_live;
    QPointer<Talk::Capture> m_capture;
    QString m_chat;
    QString m_sessionChat;
    QString m_name;
    QString m_sessionName;
    bool m_speaks = true;
    Talk::DockView m_view;
    double m_level = 0;
    QHash<QString, QVariantMap> m_notices;
    QString m_caption;
    QTimer m_captionTimer;
};
