// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include "memo.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include <functional>

// Dictate with Hermes (HQ's spec 3x-talk, §8): the microphone records into the message field. The take is recorded as
// a voice memo is (AAC mono, 24 kHz), sent whole to the gateway's speech to text, and its words are typed where the
// cursor is. Nothing is sent to the bot.
class Dictation : public QObject {
    Q_OBJECT
    // "idle", "starting" (asked the microphone, nothing yet), "recording" or "transcribing".
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QString time READ time NOTIFY tick)
    Q_PROPERTY(bool nearLimit READ nearLimit NOTIFY tick)
    // Five bars, their heights 0…1, from the microphone's level (weights 0.5, 0.78, 1, 0.78, 0.5).
    Q_PROPERTY(QVariantList bars READ bars NOTIFY tick)

public:
    // Turns a recording into words: `done` gets them, or why there are none.
    using Transcribe = std::function<void(const QString &path, std::function<void(const QString &words, const QString &failure)> done)>;

    explicit Dictation(QObject *parent = nullptr);
    ~Dictation() override;

    void setEngine(Memo::Engine *engine);
    void setDirectory(const QString &dir) { m_dir = dir; }
    void setTranscriber(Transcribe transcribe) { m_transcribe = std::move(transcribe); }
    // voice.max_recording_seconds, as the gateway gives it: whole seconds, 1…600, 120 when it's missing.
    void setLimit(const QJsonValue &seconds);
    double limit() const { return m_limit; }
    // Tests: the clock in milliseconds.
    void setClock(std::function<double()> now) { m_now = std::move(now); }

    // Starts in `chat`; its words go back to that chat only.
    void start(const QString &chat);
    Q_INVOKABLE void done();   // stop and transcribe
    Q_INVOKABLE void cancel(); // stop and throw the take away; nothing is typed
    // The chat in the window changed: a take still recording there is thrown away.
    void leave(const QString &chat);

    QString phase() const { return m_phase; }
    bool active() const { return m_phase != QLatin1String("idle"); }
    QString chat() const { return m_chat; }
    QString path() const { return m_path; }
    double seconds() const;
    QString time() const { return Memo::length(seconds()); }
    bool nearLimit() const;
    QVariantList bars() const;
    // The seconds left, when a warning is due: ten before the limit, or half of a shorter one.
    static double warnAt(double limit) { return limit >= 20 ? limit - 10 : limit / 2; }
    static double clampLimit(const QJsonValue &seconds);

signals:
    void changed();
    void tick();
    // The words of a take, for the chat it began in.
    void heard(const QString &chat, const QString &text);
    // A take that couldn't be had: {tone, title, message, detail}; Try Again starts a new one.
    void problem(const QString &tone, const QString &title, const QString &message, const QString &detail);
    // The microphone is about to record: anything playing stops.
    void recordingStarts();
    // The voice is wanted on the gateway (true) or no more (false).
    void lease(bool active);

private:
    void setPhase(const QString &phase);
    void end();
    double nowMs() const { return m_now ? m_now() : double(m_clock.elapsed()); }

    QPointer<Memo::Engine> m_engine;
    Transcribe m_transcribe;
    QString m_dir;
    QString m_phase = QStringLiteral("idle");
    QString m_chat;
    QString m_path;
    QString m_discard; // a cancelled take, removed once the engine has let go of it
    double m_limit = 120;
    double m_startedAt = 0;
    double m_stoppedAt = -1;
    double m_level = 0;
    bool m_warned = false;
    int m_serial = 0;
    QElapsedTimer m_clock;
    QTimer m_ticker;
    std::function<double()> m_now;
};
