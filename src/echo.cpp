// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "echo.h"

#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>

#include <algorithm>

EchoCanceller::EchoCanceller(int rate, int tailMs) : m_rate(rate), m_frame(rate / 50) {
    m_clock.start();
    m_echo = speex_echo_state_init(m_frame, rate * tailMs / 1000);
    int r = rate;
    speex_echo_ctl(m_echo, SPEEX_ECHO_SET_SAMPLING_RATE, &r);
    m_pre = speex_preprocess_state_init(m_frame, rate);
    speex_preprocess_ctl(m_pre, SPEEX_PREPROCESS_SET_ECHO_STATE, m_echo);
    int off = 0;
    speex_preprocess_ctl(m_pre, SPEEX_PREPROCESS_SET_DENOISE, &off); // the voice models do their own
    speex_preprocess_ctl(m_pre, SPEEX_PREPROCESS_SET_AGC, &off);
}

EchoCanceller::~EchoCanceller() {
    speex_preprocess_state_destroy(m_pre);
    speex_echo_state_destroy(m_echo);
}

double EchoCanceller::now() const {
    return m_now ? m_now() : double(m_clock.elapsed());
}

void EchoCanceller::played(const QByteArray &pcm) {
    if (pcm.isEmpty())
        return;
    const double t = now();
    if (m_far.isEmpty() || m_farAt + m_far.size() / 2.0 * 1000 / m_rate < t)
        m_far.clear(), m_farAt = t + m_outputDelayMs; // nothing queued: this is heard once the speaker starts it
    m_far.append(pcm);
}

void EchoCanceller::flush() {
    m_far.clear();
}

QByteArray EchoCanceller::capture(const QByteArray &pcm) {
    m_near.append(pcm);
    const qsizetype bytes = m_frame * 2;
    QByteArray out;
    const double t = now();
    // What the speaker has played since the last frame, and so can't be in the microphone from now on, goes; the
    // frames this capture holds were heard over the last stretch of time.
    const qsizetype frames = m_near.size() / bytes;
    const double heardFrom = t - frames * 20.0;
    if (!m_far.isEmpty() && m_farAt < heardFrom) {
        const qsizetype late = std::min<qsizetype>(m_far.size(), qsizetype((heardFrom - m_farAt) * m_rate / 1000) * 2);
        m_far.remove(0, late);
        m_farAt += late / 2.0 * 1000 / m_rate;
    }
    QByteArray far(bytes, '\0');
    QByteArray clean(bytes, '\0');
    for (qsizetype f = 0; f < frames; ++f) {
        const double frameAt = heardFrom + f * 20.0;
        far.fill('\0');
        if (!m_far.isEmpty() && m_farAt <= frameAt + 20.0) {
            // The part of this frame's stretch the voice played, at its place in the frame.
            const qsizetype skip = std::max<qsizetype>(0, qsizetype((m_farAt - frameAt) * m_rate / 1000)) * 2;
            const qsizetype take = std::min(bytes - skip, m_far.size());
            if (take > 0) {
                std::copy_n(m_far.constData(), take, far.data() + skip);
                m_far.remove(0, take);
                m_farAt = frameAt + 20.0;
            }
        }
        speex_echo_cancellation(m_echo, reinterpret_cast<const spx_int16_t *>(m_near.constData() + f * bytes),
                                reinterpret_cast<const spx_int16_t *>(far.constData()), reinterpret_cast<spx_int16_t *>(clean.data()));
        speex_preprocess_run(m_pre, reinterpret_cast<spx_int16_t *>(clean.data()));
        out.append(clean);
    }
    m_near.remove(0, frames * bytes);
    return out;
}
