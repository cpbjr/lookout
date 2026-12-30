// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>
#include <optional>

class GatewayClient;
class QMediaPlayer;
class QAudioOutput;

// Voice memos (HQ's spec 1x-voice): hold the mic, talk, let go and it sends; a short touch or a slide up records
// hands-free; a slide left cancels. The gateway sees a normal turn: the memo's path and its transcript as words.
namespace Memo {

// ------------------------------------------------------------------------- the words on the wire (§4.1)

constexpr const char *NoSpeech = "(No speech detected)";
constexpr const char *Off = "(unavailable: speech-to-text is off on the gateway)";
constexpr const char *Failed = "(unavailable)";

struct Parsed {
    QString path;
    QString transcript;          // the words said, when there are some
    QString state;               // "text", "off", "failed" or "pending"
    QString rest;                // what was typed with it
    bool recorded = false;       // named voice-memo.<ext>, so it reads "Voice Memo"
};
bool isMemoPath(const QString &path);
std::optional<Parsed> parse(const QString &text);
// said: the transcript, or "" for no speech; state "off" or "failed" for none.
QString reference(const QString &path, const QString &said, const QString &state = QStringLiteral("text"));
QString prompt(const QString &reference, const QString &typed);
QString optimistic(const QString &localPath, const QString &typed);
bool transcriptMissing(const QString &reference);
// "<text without its trailing period>."
QString sentence(const QString &text);

// "0:04": whole seconds rounded down (a clock that runs). total(): rounded to the nearest second (a finished memo).
QString length(double seconds);
QString total(double seconds);
// count bars from the per-100 ms levels, each its stretch's loudest moment, to three decimals.
QList<double> peaks(const QList<double> &samples, int count = 48);
// A bubble's bar heights (0.12…1) from the memo's peaks: from its quiet level to its loudest, to the power 0.75.
QList<double> bars(const QList<double> &peaks, int count);
double limitSeconds(qint64 limitBytes = 32ll * 1024 * 1024);

// ------------------------------------------------------------------------- the gesture (§3.2)

struct Gesture {
    QString phase = QStringLiteral("idle"); // idle, pressing, holding, locked, ending, review
    double downAt = 0;
    double startedAt = -1;
    double width = 0;
    double dx = 0;
    double dy = 0;
    bool released = false;
    bool canceled = false;
    bool cancelArmed = false;
    bool lockNear = false;
    bool tapLocked = false;
    bool confirmingDelete = false;
    double seconds = 0;
    QString ending;
    bool recording() const { return phase == QLatin1String("holding") || phase == QLatin1String("locked"); }
};

struct Input {
    QString kind; // down, a11y-open, move, up, pointer-cancel, started, begin-failed, tick, stop, send, delete,
                  // delete-confirmed, delete-kept, limit, native-stopped, leave, ended, reset
    double at = 0;
    double width = 0;
    double dx = 0;
    double dy = 0;
    double seconds = -1;
    QString code;
    int granted = -1; // begin-failed after the permission prompt: 1 allowed, 0 refused
    QString message;
    QString action;   // ended's
};

// Effects: "begin", "end:<cancel|review|send|draft>", "send-reviewed", "discard-reviewed", "draft-reviewed",
// "confirm-delete", "tip:<now-hold|hold-to-record>", "failed:<code>", "haptic:<…>", "focus-status".
struct Step {
    Gesture state;
    QStringList effects;
};

constexpr double HoldSendMs = 1000;
constexpr double TapSlop = 12;
constexpr double LockDY = -72;
constexpr double LockNearDY = -40;
constexpr double DeleteConfirmSeconds = 10;
double cancelLine(double width);
Step reduce(const Gesture &state, const Input &input, bool sendOnRelease);

// ------------------------------------------------------------------------- the microphone

// What records: Qt Multimedia here, a stand-in in tests.
class Engine : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // Starts recording into `path`; answers with started() or failed().
    virtual void start(const QString &path, double limitSeconds) = 0;
    // Ends the take; answers with stopped() once the file is written.
    virtual void stop() = 0;
signals:
    void started();
    void failed(const QString &code, const QString &message);
    void level(double level); // 0…1, about 15 times a second
    void stopped(bool ok, const QString &error);
};

// AAC mono, 24 kHz, 48 kbps in an .m4a, as HQ records, with the microphone's level read beside it.
class QtEngine : public Engine {
    Q_OBJECT
public:
    explicit QtEngine(QObject *parent = nullptr);
    ~QtEngine() override;
    void start(const QString &path, double limitSeconds) override;
    void stop() override;

private:
    struct Parts;
    std::unique_ptr<Parts> m_parts;
};

} // namespace Memo

// The recorder in the composer, its review and the drafts it leaves.
class MemoRecorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(double seconds READ seconds NOTIFY tick)
    Q_PROPERTY(QString time READ time NOTIFY tick)
    Q_PROPERTY(bool nearLimit READ nearLimit NOTIFY tick)
    Q_PROPERTY(bool cancelArmed READ cancelArmed NOTIFY changed)
    Q_PROPERTY(bool lockNear READ lockNear NOTIFY changed)
    Q_PROPERTY(double dx READ dx NOTIFY changed)
    Q_PROPERTY(double dy READ dy NOTIFY changed)
    Q_PROPERTY(bool confirmingDelete READ confirmingDelete NOTIFY changed)
    Q_PROPERTY(double level READ level NOTIFY tick)
    Q_PROPERTY(QVariantList levels READ levels NOTIFY tick)
    // The take waiting in review, and the chat's draft chip.
    Q_PROPERTY(QString reviewPath READ reviewPath NOTIFY changed)
    Q_PROPERTY(QVariantList reviewPeaks READ reviewPeaks NOTIFY changed)
    Q_PROPERTY(bool hasDraft READ hasDraft NOTIFY changed)
    Q_PROPERTY(QString draftPath READ draftPath NOTIFY changed)
    Q_PROPERTY(QString draftLabel READ draftLabel NOTIFY changed)
    // The notice card: {tone, title, message, detail, action}, or empty.
    Q_PROPERTY(QVariantMap notice READ notice NOTIFY changed)
    Q_PROPERTY(QVariantMap tip READ tip NOTIFY changed)
    Q_PROPERTY(bool sendOnRelease READ sendOnRelease WRITE setSendOnRelease NOTIFY changed)

public:
    struct File {
        QString path;
        double seconds = 0;
        QList<double> peaks;
    };
    // Sends a memo into the chat it was recorded in (false: it couldn't start, and the memo is kept as a draft).
    using Sender = std::function<bool(const File &file, const QString &chat, const QString &typed)>;

    explicit MemoRecorder(QObject *parent = nullptr);
    ~MemoRecorder() override;

    void setEngine(Memo::Engine *engine);
    void setDirectory(const QString &dir);
    void setSender(Sender sender) { m_sender = std::move(sender); }
    void setBotName(const QString &name) { m_botName = name; }
    // The chat in the window: a take belongs to the chat it began in.
    void setChat(const QString &chat);
    QString chat() const { return m_chat; }
    // Settings: Send Memo on Release, and the tips done.
    QJsonObject saved() const { return m_saved; }
    void setSaved(const QJsonObject &saved);

    Q_INVOKABLE void down(double width);
    Q_INVOKABLE void open(); // the keyboard's or a screen reader's way in: hands-free from the start
    Q_INVOKABLE void move(double dx, double dy);
    Q_INVOKABLE void up();
    Q_INVOKABLE void pointerCancel();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void send();
    Q_INVOKABLE void remove();
    Q_INVOKABLE void confirmDelete(bool yes);
    Q_INVOKABLE void leave();
    Q_INVOKABLE bool sendDraft(const QString &typed);
    Q_INVOKABLE void removeDraft();
    Q_INVOKABLE void closeNotice();
    Q_INVOKABLE void closeTip();
    Q_INVOKABLE void copyNotice();
    // A memo handed back to its chat (a failed send, one Stop withdrew).
    void addDraft(const QString &chat, const File &file, const QString &text = {});
    void showNotice(const QString &tone, const QString &title, const QString &message, const QString &detail = {},
                    const QString &action = {});

    QString phase() const { return m_state.phase; }
    double seconds() const { return m_state.seconds; }
    QString time() const { return Memo::length(m_state.seconds); }
    bool nearLimit() const { return m_limit - m_state.seconds <= 10; }
    bool cancelArmed() const { return m_state.cancelArmed; }
    bool lockNear() const { return m_state.lockNear; }
    double dx() const { return m_state.dx; }
    double dy() const { return m_state.dy; }
    bool confirmingDelete() const { return m_state.confirmingDelete; }
    double level() const { return m_level; }
    QVariantList levels() const;
    QString reviewPath() const { return m_review ? m_review->path : QString(); }
    QVariantList reviewPeaks() const;
    bool hasDraft() const { return !m_drafts.value(m_chat).isEmpty(); }
    QString draftPath() const { return hasDraft() ? m_drafts.value(m_chat).first().first.path : QString(); }
    QString draftLabel() const;
    QVariantMap notice() const { return m_notice; }
    QVariantMap tip() const { return m_tip; }
    bool sendOnRelease() const { return m_saved.value("sendOnRelease").toBool(true); }
    void setSendOnRelease(bool on);
    // Tests: the clock in milliseconds.
    void setClock(std::function<double()> now) { m_now = std::move(now); }

signals:
    void changed();
    void tick();
    void settingsChanged();
    // A take is about to record: anything playing stops.
    void recordingStarts();
    // The take's file, as it starts and as it ends (cancelled: thrown away).
    void takeBegins(const QString &path);
    void takeEnds(const QString &path, bool cancelled);

private:
    void dispatch(const Memo::Input &input);
    void run(const QString &effect);
    void finish(const QString &action);
    void deliver(const File &file, const QString &chat, bool send);
    void loadDrafts();
    void saveDrafts();
    QString newPath() const;
    double nowMs() const { return m_now ? m_now() : double(m_clock.elapsed()); }

    QPointer<Memo::Engine> m_engine;
    Sender m_sender;
    QString m_dir;
    QString m_chat;
    QString m_take;      // the chat the take began in
    QString m_takePath;
    QString m_botName;
    QJsonObject m_saved;
    Memo::Gesture m_state;
    QElapsedTimer m_clock;
    std::function<double()> m_now;
    QTimer m_ticker;
    double m_limit = 600;
    double m_level = 0;
    double m_windowMax = 0;
    double m_lastSample = 0;
    QList<double> m_samples;
    QList<double> m_recent;
    std::optional<File> m_review;
    QHash<QString, QList<QPair<File, QString>>> m_drafts; // chat -> newest first, with words typed
    QVariantMap m_notice;
    QVariantMap m_tip;
    int m_generation = 0;
};

// Plays memos: one at a time, from a file on this computer, a gateway memo fetched whole first.
class MemoPlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(double position READ position NOTIFY progress)
    Q_PROPERTY(double duration READ duration NOTIFY progress)
    Q_PROPERTY(double speed READ speed NOTIFY changed)
    Q_PROPERTY(QString speedLabel READ speedLabel NOTIFY changed)
    Q_PROPERTY(int shapesVersion READ shapesVersion NOTIFY shapesChanged)

public:
    explicit MemoPlayer(GatewayClient *client, QObject *parent = nullptr);
    ~MemoPlayer() override;
    void setDirectory(const QString &dir);
    void setProfile(const QString &profile) { m_profile = profile; }
    void setSpeed(double speed);
    // Tests: no sound card, so playing only pretends.
    void setSilent(bool silent) { m_silent = silent; }

    Q_INVOKABLE void toggle(const QString &path);
    Q_INVOKABLE void play(const QString &path, double fraction = -1);
    Q_INVOKABLE void pause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void seek(const QString &path, double fraction);
    Q_INVOKABLE void cycleSpeed();
    Q_INVOKABLE bool failedFor(const QString &path) const { return m_failed.contains(path); }
    Q_INVOKABLE void retry(const QString &path);
    // A memo's shape: its peaks (empty until known) and length in seconds (0 until known).
    Q_INVOKABLE QVariantList peaksFor(const QString &path);
    Q_INVOKABLE double secondsFor(const QString &path) const;
    Q_INVOKABLE QVariantList barsFor(const QString &path, int count);
    Q_INVOKABLE QString timeFor(const QString &path) const;
    void rememberShape(const QString &path, const QList<double> &peaks, double seconds);
    // A memo sent: its gateway path plays the same local file.
    void alias(const QString &gatewayPath, const QString &localPath);
    QString localFor(const QString &path) const;

    QString current() const { return m_current; }
    bool playing() const { return m_playing; }
    bool loading() const { return m_loading; }
    double position() const;
    double duration() const;
    double speed() const { return m_speed; }
    QString speedLabel() const;
    int shapesVersion() const { return m_shapesVersion; }

signals:
    void changed();
    void progress();
    void shapesChanged();
    void speedChanged(double speed);

private:
    void start(const QString &file, double fraction);
    void fetch(const QString &path, std::function<void(const QString &file)> then);
    void measure(const QString &path, const QString &file);
    void saveShapes();
    QString cachePath(const QString &path) const;

    GatewayClient *m_client;
    QString m_dir;
    QString m_profile = QStringLiteral("default");
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_output = nullptr;
    QString m_current;
    bool m_playing = false;
    bool m_loading = false;
    bool m_silent = false;
    double m_speed = 1;
    double m_fakePosition = 0;
    QElapsedTimer m_fakeClock;
    QTimer m_progress;
    QHash<QString, QString> m_local;         // gateway path -> file here
    QHash<QString, QJsonObject> m_shapes;    // path -> {peaks, seconds}
    QSet<QString> m_measuring;
    QSet<QString> m_failed;
    int m_shapesVersion = 0;
    int m_generation = 0;
};
