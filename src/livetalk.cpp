// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "livetalk.h"

#include <QRegularExpression>

namespace {
QString collapse(const QString &text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).replace(space, QStringLiteral(" ")).trimmed();
}
// A delegation's voice_context: the spoken-only note, then the newest of the exchange that fits 6,000 characters.
QString voiceContext(const QString &exchange) {
    const QString note = QStringLiteral(
        "(From the app, not said by the user: they are talking with you by voice and are not looking at "
        "the screen; the app may be closed. Do not ask with a question card or the clarify tool. If you need to know "
        "something, ask it in your spoken reply in one short sentence, or make the sensible choice and say which you chose.)");
    if (exchange.isEmpty())
        return note;
    return note + QLatin1Char('\n') + exchange.right(6000 - note.size() - 1);
}
} // namespace


LiveTalk::LiveTalk(QObject *parent) : QObject(parent) {
    m_ticker.setInterval(250);
    connect(&m_ticker, &QTimer::timeout, this, [this] {
        // Two minutes with nobody speaking pauses it, as the standard engine does.
        if (m_ready && !m_speaking && !m_turn && m_call.isEmpty() && m_quiet.elapsed() >= 120000 / m_scale) {
            Talk::End e;
            e.kind = Talk::End::Kind::Paused;
            e.cause = QStringLiteral("silence");
            flushRecord();
            stopVoice();
            emit finished(e);
            return;
        }
        maybeNote();
        emit changed();
    });
}

void LiveTalk::begin(const QString &engine, const std::function<void(LiveVoice *)> &open, const Talk::Config &config, bool turnRunning) {
    stopVoice();
    m_engine = engine;
    m_config = config;
    m_ready = m_muted = m_speaking = m_replied = false;
    m_turn = turnRunning;
    m_turnSeen = false;
    m_call.clear();
    m_utterance.clear();
    m_heard.clear();
    m_record.clear();
    m_heardTurns.clear();
    m_awaitingHeard = m_awaitingStarted = false;
    m_level = 0;
    m_voice = m_factory(engine, this);
    m_clock.start();
    m_quiet.start();
    connect(m_voice, &LiveVoice::ready, this, [this] {
        m_ready = true;
        m_quiet.restart();
        m_ticker.start();
        emit changed();
    });
    connect(m_voice, &LiveVoice::failed, this, [this](const QString &reason) {
        flushRecord();
        stopVoice();
        emit fellBack(reason);
    });
    connect(m_voice, &LiveVoice::closed, this, [this](const QString &reason) {
        flushRecord();
        stopVoice();
        emit fellBack(reason);
    });
    connect(m_voice, &LiveVoice::heard, this, &LiveTalk::heard);
    connect(m_voice, &LiveVoice::said, this, [this](const QString &text) {
        if (!m_heard.isEmpty() && m_heard.last().first)
            m_heard.last().second += text;
        else
            m_heard.append({true, text});
        VoiceRecord::add(m_record, false, text);
        touch();
    });
    connect(m_voice, &LiveVoice::askAgent, this, [this](const QString &callId, const QString &request) {
        QStringList people;
        for (const auto &[voice, words] : std::as_const(m_heard))
            if (!voice)
                people << words;
        const QString asked = request.isEmpty() ? collapse(people.join(QLatin1Char(' '))) : request;
        const QString context = voiceContext(exchange());
        m_heard.clear();
        m_utterance.clear();
        if (asked.isEmpty() || !m_hooks.submit || !m_hooks.submit(asked, context)) {
            m_voice->notSent(callId);
            return;
        }
        m_call = callId;
        m_asked = asked;
        m_replied = false;
        m_pendingTool.clear();
        m_submitted.start();
        m_noteAt.invalidate();
        m_turnSeen = m_turn;
        touch();
    });
    connect(m_voice, &LiveVoice::speakingChanged, this, [this](bool speaking) {
        m_speaking = speaking;
        // An answer said to the end was heard: its turn folds into the call's Voice Chat line.
        if (m_awaitingHeard && speaking)
            m_awaitingStarted = true;
        else if (m_awaitingHeard && m_awaitingStarted && m_call.isEmpty()) {
            m_heardTurns << m_awaiting;
            m_awaitingHeard = m_awaitingStarted = false;
        }
        touch();
    });
    connect(m_voice, &LiveVoice::cutOff, this, [this] { m_awaitingHeard = m_awaitingStarted = false; });
    connect(m_voice, &LiveVoice::level, this, [this](double level) { m_level = level; });
    open(m_voice);
    emit changed();
}

void LiveTalk::stopVoice() {
    m_ticker.stop();
    if (m_voice) {
        LiveVoice *voice = m_voice;
        m_voice = nullptr;
        voice->disconnect(this);
        voice->close();
        voice->deleteLater();
    }
    m_ready = m_speaking = false;
}

void LiveTalk::flushRecord() {
    const QStringList folded = m_hooks.foldTokens && !m_heardTurns.isEmpty() ? m_hooks.foldTokens(m_heardTurns) : QStringList();
    m_heardTurns.clear();
    m_awaitingHeard = false;
    if (const auto message = VoiceRecord::message(m_record, elapsedSeconds(), m_config.stopPhrases, folded))
        emit recorded(*message);
    m_record.clear();
}

void LiveTalk::touch() {
    m_quiet.restart();
    emit changed();
}

void LiveTalk::heard(const QString &text, bool final) {
    if (!m_heard.isEmpty() && !m_heard.last().first)
        m_heard.last().second += text;
    else
        m_heard.append({false, text});
    VoiceRecord::add(m_record, true, text);
    m_utterance += text;
    if (final) {
        const QString said = m_utterance;
        m_utterance.clear();
        if (Talk::StopWord::isStop(said, m_config.stopPhrases)) {
            Talk::End e;
            e.kind = Talk::End::Kind::Said;
            if (!m_call.isEmpty() && m_hooks.stopTurn && m_turn)
                m_hooks.stopTurn();
            flushRecord();
            stopVoice();
            emit finished(e);
            return;
        }
    }
    touch();
}

QString LiveTalk::exchange() const {
    QStringList lines;
    for (const auto &[voice, words] : m_heard) {
        const QString clean = collapse(words);
        if (!clean.isEmpty())
            lines << (voice ? QStringLiteral("Voice assistant: ") : QStringLiteral("User: ")) + clean;
    }
    return lines.join(QLatin1Char('\n'));
}

double LiveTalk::elapsedSeconds() const {
    return m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0;
}

Talk::DockView LiveTalk::view(const QString &name) const {
    using S = Talk::Status;
    S status = S::Idle;
    if (m_ready)
        status = m_speaking ? S::Speaking : (!m_call.isEmpty() || m_turn) ? S::Thinking : S::Listening;
    const double quiet = m_quiet.isValid() ? m_quiet.elapsed() / 1000.0 : 0;
    const Talk::Silence silence = status == S::Listening && quiet >= 30 / m_scale ? Talk::Silence::Still : Talk::Silence::Ok;
    Talk::DockView v = Talk::view(status, m_muted && m_ready, false, false, silence, m_ready, name);
    if (!m_ready) {
        v.title = tr("Starting…");
        v.hint = m_engine == QLatin1String("gpt-live") ? tr("Connecting to GPT-Live.") : tr("Connecting to Grok Live.");
    }
    return v;
}

void LiveTalk::turnRunning(bool running) {
    if (!m_voice)
        return;
    m_turn = running;
    if (running) {
        m_turnSeen = true;
    } else if (!m_call.isEmpty() && m_turnSeen) {
        // The turn is over: a reply answered the call, or it ended without one.
        const QString call = std::exchange(m_call, {});
        if (!m_replied)
            m_voice->noWords(call);
    }
    touch();
}

// Progress is rare: the newest tool's title 20 s into a turn at the earliest, then at most every 45 s, phrased so the
// voice need not say it (spec 3x-gpt-live, §4).
void LiveTalk::tool(const QString &title) {
    if (!m_voice || m_call.isEmpty() || title.isEmpty())
        return;
    m_pendingTool = title;
    maybeNote();
}

void LiveTalk::maybeNote() {
    if (!m_voice || m_call.isEmpty() || m_pendingTool.isEmpty() || !m_submitted.isValid() || m_submitted.elapsed() < m_noteFirstMs
        || (m_noteAt.isValid() && m_noteAt.elapsed() < m_noteEveryMs))
        return;
    m_voice->progress(m_call, QStringLiteral("Still working on it (%1). Not done yet. Say nothing about this unless the user asks.")
                                  .arg(std::exchange(m_pendingTool, {})));
    m_noteAt.start();
}

void LiveTalk::partial(int key, const QString &speech) {
    // Whole sentences go to a voice that takes them while the reply streams (spec 3x-gpt-live, §4).
    if (!m_voice || !m_ready || m_call.isEmpty() || !m_voice->streams() || VoiceRecord::isSilence(speech))
        return;
    if (key != m_streamKey) {
        m_streamKey = key;
        m_streamSent.clear();
    }
    static const QRegularExpression end(QStringLiteral("[.!?](?=\\s)"));
    qsizetype upto = -1;
    for (auto it = end.globalMatch(speech); it.hasNext();)
        upto = it.next().capturedEnd();
    if (upto <= m_streamSent.size() || !speech.startsWith(m_streamSent))
        return;
    const QString piece = speech.mid(m_streamSent.size(), upto - m_streamSent.size()).trimmed();
    m_streamSent = speech.left(upto);
    if (piece.isEmpty())
        return;
    m_replied = true;
    if (!m_awaitingHeard || m_awaiting.second != key) {
        m_awaiting = {m_asked, key};
        m_awaitingHeard = true;
        m_awaitingStarted = false;
    }
    m_voice->answer(m_call, piece);
}

void LiveTalk::reply(int key, const QString &speech) {
    if (!m_voice || !m_ready)
        return;
    const bool streamed = key != 0 && key == m_streamKey && !m_streamSent.isEmpty();
    const QString sent = streamed ? m_streamSent : QString();
    m_streamKey = 0;
    m_streamSent.clear();
    if (VoiceRecord::isSilence(speech)) {
        // [SILENT] and NO_REPLY say nothing: a delegation's turn ended without words.
        if (!m_call.isEmpty() && !streamed)
            m_replied = false;
        return;
    }
    if (!m_call.isEmpty()) {
        m_awaiting = {m_asked, key};
        m_awaitingHeard = true;
        m_awaitingStarted = m_awaitingStarted && streamed; // a streamed answer may already be playing
        // What streamed already went; the rest goes now.
        const QString rest = streamed ? (speech.startsWith(sent) ? speech.mid(sent.size()) : speech.mid(sent.size())).trimmed() : speech;
        m_replied = true;
        if (!rest.isEmpty() || !streamed)
            m_voice->answer(m_call, rest);
        m_call.clear();
        // A streamed answer the voice has already said to the end was heard.
        if (streamed && rest.isEmpty() && m_awaitingStarted && !m_speaking) {
            m_heardTurns << m_awaiting;
            m_awaitingHeard = m_awaitingStarted = false;
        }
    } else {
        m_voice->answer({}, speech); // news the person didn't ask for this moment
    }
    touch();
}

void LiveTalk::mute() {
    if (!m_voice)
        return;
    m_muted = !m_muted;
    m_voice->setMuted(m_muted);
    touch();
}

void LiveTalk::pressCenter() {
    if (!m_voice || !m_ready)
        return;
    const Talk::DockView v = view({});
    if (v.center == QLatin1String("interrupt"))
        m_voice->interrupt();
    else if (v.center == QLatin1String("stop") && m_hooks.stopTurn)
        m_hooks.stopTurn();
    else if (v.center == QLatin1String("sendNow"))
        m_voice->sendNow();
    touch();
}

void LiveTalk::end() {
    if (!m_voice)
        return;
    flushRecord();
    stopVoice();
    emit finished(Talk::End{});
}
