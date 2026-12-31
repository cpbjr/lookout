// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include "livevoice.h"
#include "talk.h"
#include "voicerecord.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>

#include <functional>

// Talk with a live voice (Grok Live, GPT-Live): the conversation's state for the dock, the chat's turns for each request,
// what was said for the chat to keep, and the fall back to the standard engine when the session can't open or drops
// (HQ's specs 3x-grok-live §4 and 3x-gpt-live §4).
class LiveTalk : public QObject {
    Q_OBJECT
public:
    using VoiceFactory = std::function<LiveVoice *(const QString &engine, QObject *parent)>;
    struct Hooks {
        std::function<bool(const QString &text, const QString &context)> submit; // a turn in the chat
        std::function<void()> stopTurn;
        // The heard turns' fold tokens, from each one's prompt and the key of its reply (VoiceRecord::FoldedTurn).
        std::function<QStringList(const QList<std::pair<QString, int>> &heard)> foldTokens;
    };
    explicit LiveTalk(QObject *parent = nullptr);
    void setVoiceFactory(VoiceFactory factory) { m_factory = std::move(factory); }
    void setHooks(Hooks hooks) { m_hooks = std::move(hooks); }
    void setClockScale(double scale) { m_scale = scale; }

    // engine: "grok-live" or "gpt-live"; open starts the voice the factory made.
    void begin(const QString &engine, const std::function<void(LiveVoice *)> &open, const Talk::Config &config, bool turnRunning);
    QString engine() const { return m_engine; }
    bool running() const { return m_voice != nullptr; }
    LiveVoice *voice() const { return m_voice; }
    Talk::DockView view(const QString &name) const;
    bool muted() const { return m_muted; }
    double level() const { return m_level; }
    double elapsedSeconds() const;
    QString exchange() const;

    // What the chat tells the conversation.
    void turnRunning(bool running);
    void reply(int key, const QString &speech);   // a reply finished, cleaned for speech
    void partial(int key, const QString &speech); // a reply so far, while it streams
    void tool(const QString &title);              // the running turn's newest tool
    // Tests: when a long turn's first progress note goes, and how often the next ones may.
    void setNoteWaits(int firstMs, int everyMs) {
        m_noteFirstMs = firstMs;
        m_noteEveryMs = everyMs;
    }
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
    void maybeNote();

    VoiceFactory m_factory;
    Hooks m_hooks;
    QPointer<LiveVoice> m_voice;
    QString m_engine;
    Talk::Config m_config;
    double m_scale = 1;
    bool m_ready = false;
    bool m_muted = false;
    bool m_speaking = false;
    bool m_turn = false;
    bool m_turnSeen = false;
    bool m_replied = false;
    QString m_call;
    QString m_pendingTool;     // the newest tool not yet passed on
    QElapsedTimer m_submitted; // when the delegation's turn went
    QElapsedTimer m_noteAt;    // when a progress note last went
    int m_noteFirstMs = 20000;
    int m_noteEveryMs = 45000;
    QString m_asked;                          // the running delegation's prompt, as the chat shows it
    std::pair<QString, int> m_awaiting;       // the turn whose answer is being said
    bool m_awaitingHeard = false;
    bool m_awaitingStarted = false;
    QList<std::pair<QString, int>> m_heardTurns; // turns whose answers were said to the end
    int m_streamKey = 0;   // the reply whose sentences have gone out while it streamed
    QString m_streamSent;  // what of it went
    QString m_utterance;
    double m_level = 0;
    QList<std::pair<bool, QString>> m_heard; // since the last request: (the voice?, words)
    QList<VoiceRecord::Turn> m_record;       // everything said in this session
    QElapsedTimer m_clock;
    QElapsedTimer m_quiet;
    QTimer m_ticker;
};
