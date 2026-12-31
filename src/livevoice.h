// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

// A full-duplex voice that holds a Talk conversation itself (Grok Live, GPT-Live): it hears the person, speaks, and hands
// every real request back as a delegation that becomes a turn in the chat (HQ's LiveTalkLoop).
class LiveVoice : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // The delegation's answer: the turn's reply cleaned for speech, or news when no delegation waits (empty id).
    virtual void answer(const QString &id, const QString &text) = 0;
    virtual void noWords(const QString &id) = 0; // the turn ended without a reply
    virtual void notSent(const QString &id) = 0; // the turn couldn't be sent
    virtual void setMuted(bool muted) = 0;
    virtual void sendNow() = 0;
    virtual void interrupt() = 0;
    virtual void close() = 0;
    virtual bool speaking() const = 0;
    // Whether a reply can go out a sentence at a time while it streams (GPT-Live), or only whole (Grok Live).
    virtual bool streams() const { return false; }
    // A long turn's progress, for the voice to know and not to say (GPT-Live); Grok Live keeps it out of its ears.
    virtual void progress(const QString &id, const QString &note) {
        Q_UNUSED(id);
        Q_UNUSED(note);
    }
    // Tests: the microphone and speaker are left out, and sound is fed by hand.
    virtual void setSilent(bool silent) = 0;
    virtual void feedMicrophone(const QByteArray &pcm) = 0;

signals:
    void ready();
    void failed(const QString &reason); // before it was ready: Talk carries on with the standard engine
    void closed(const QString &reason); // dropped once ready, without being asked
    void heard(const QString &text, bool final); // the person's words; final: they've settled
    void said(const QString &text);              // the voice's words
    void askAgent(const QString &id, const QString &request); // request empty: the person's words since the last one
    void speakingChanged(bool speaking);
    void cutOff(); // the voice was stopped before it finished: what it was saying wasn't all heard
    void level(double level);
    void problem(const QString &message);
};
