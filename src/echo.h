// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QElapsedTimer>

#include <functional>

struct SpeexEchoState_;
struct SpeexPreprocessState_;

// Echo cancellation for the live voices (Grok Live, GPT-Live), with speexdsp: the voice that plays from the speaker is
// taken out of what the microphone hears, so the voice doesn't hear itself and cut itself off. HQ leaves this to the
// phone's own voice processing; a computer's speaker and microphone have none of their own.
//
// played() is handed the voice's audio as it's queued for the speaker, and capture() each piece of the microphone:
// both 16-bit mono at one rate. The voice's audio is lined up with the microphone by when it should be heard.
class EchoCanceller {
public:
    // rate: 24,000 (Grok Live) or 48,000 (GPT-Live); tailMs: the longest echo it follows.
    explicit EchoCanceller(int rate, int tailMs = 300);
    ~EchoCanceller();
    EchoCanceller(const EchoCanceller &) = delete;
    EchoCanceller &operator=(const EchoCanceller &) = delete;

    void played(const QByteArray &pcm);
    QByteArray capture(const QByteArray &pcm); // the microphone without the echo, in whole 20 ms frames
    void flush();                              // the voice stopped: what was queued won't be heard
    // Tests: the clock, in milliseconds, and how long the speaker takes to start a piece.
    void setClock(std::function<double()> nowMs) { m_now = std::move(nowMs); }
    void setOutputDelay(double ms) { m_outputDelayMs = ms; }

private:
    double now() const;
    int m_rate;
    int m_frame; // samples in 20 ms
    SpeexEchoState_ *m_echo = nullptr;
    SpeexPreprocessState_ *m_pre = nullptr;
    QByteArray m_far;      // the voice's audio still to be heard, in play order
    double m_farAt = 0;    // when the first sample of m_far is heard
    QByteArray m_near;     // microphone samples short of a frame
    double m_outputDelayMs = 40;
    QElapsedTimer m_clock;
    std::function<double()> m_now;
};
