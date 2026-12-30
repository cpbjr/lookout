// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "talk.h"
#include "grok.h"

#include <QAudioDevice>
#include <QClipboard>
#include <QGuiApplication>
#include <QAudioFormat>
#include <QAudioSource>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QIODevice>
#include <QJsonArray>
#include <QMediaDevices>
#include <QRegularExpression>
#include <QtEndian>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace Talk {

double level(const qint16 *samples, qsizetype count) {
    if (count <= 0)
        return 0;
    double sum = 0;
    for (qsizetype i = 0; i < count; ++i) {
        const double v = samples[i] / 32768.0;
        sum += v * v;
    }
    const double rms = std::sqrt(sum / double(count));
    return std::isfinite(rms) ? std::min(1.0, std::max(0.0, rms * 128 / 42)) : 0;
}

// ---- Config

static std::optional<QStringList> phraseList(const QJsonValue &raw) {
    QJsonArray entries;
    if (raw.isString())
        entries.append(raw);
    else if (raw.isArray())
        entries = raw.toArray();
    else
        return std::nullopt;
    QStringList out;
    for (const QJsonValue &entry : entries) {
        QString text;
        if (entry.isString())
            text = entry.toString().trimmed();
        else if (entry.isDouble()) {
            const double n = entry.toDouble();
            text = std::round(n) == n ? QString::number(qint64(n)) : QString::number(n);
        }
        if (!text.isEmpty())
            out << text;
    }
    return out;
}

Config Config::from(const QJsonObject &config) {
    Config c;
    const QJsonObject voice = config.value("voice").toObject();
    const QJsonValue silence = voice.value("silence_duration");
    if (silence.isDouble() && silence.toDouble() > 0 && std::abs(silence.toDouble() - 3.0) > 1e-9)
        c.silenceMs = int(silence.toDouble() * 1000);
    const QJsonValue barge = voice.value("barge_in");
    c.bargeIn = !(barge == QJsonValue(false) || barge.toString().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0);
    const QJsonValue multiplier = voice.value("barge_in_threshold_multiplier");
    if (multiplier.isDouble() && multiplier.toDouble() > 0)
        c.bargeMultiplier = multiplier.toDouble();
    if (const auto list = phraseList(voice.value("stop_phrases"))) {
        // Hermes' own default ("stop") is the built-in English list; an empty list turns stop phrases off.
        const bool usual = list->size() == 1 && list->first().compare(QLatin1String("stop"), Qt::CaseInsensitive) == 0;
        if (!usual)
            c.stopPhrases = *list;
    }
    return c;
}

// ---- Stop phrases

namespace StopWord {

const QStringList &phrases() {
    static const QStringList list{"stop", "stop listening", "stop it", "stop please", "please stop", "stop stop", "that is all",
                                  "that's all", "never mind", "nevermind", "end conversation", "end the conversation", "goodbye",
                                  "good bye", "bye", "cancel"};
    return list;
}

QString normalize(const QString &text) {
    static const QRegularExpression punctuation(QStringLiteral("\\p{P}+"));
    static const QRegularExpression space(QStringLiteral("\\s+"));
    QString value = text.normalized(QString::NormalizationForm_KC).toLower();
    value.replace(punctuation, QStringLiteral(" "));
    value.replace(space, QStringLiteral(" "));
    return value.trimmed();
}

static QString stripAddress(const QString &text) {
    static const QStringList prefixes{"hey hermes", "hermes", "ok", "okay", "hey"};
    for (const QString &prefix : prefixes)
        if (text != prefix && text.startsWith(prefix + QLatin1Char(' ')))
            return text.mid(prefix.size() + 1).trimmed();
    return text;
}

bool isStop(const QString &transcript, const std::optional<QStringList> &custom) {
    QStringList list;
    for (const QString &p : custom ? *custom : phrases()) {
        const QString n = normalize(p);
        if (!n.isEmpty())
            list << n;
    }
    if (list.isEmpty())
        return false;
    const QString said = normalize(transcript);
    if (said.isEmpty())
        return false;
    return list.contains(said) || list.contains(stripAddress(said));
}

} // namespace StopWord

// ---- Echo

namespace Echo {

static QList<uint> chars(const QString &text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    QString value = text;
    value.replace(space, QStringLiteral(" "));
    value = value.trimmed().toLower();
    QList<uint> out;
    for (uint c : value.toUcs4())
        out << c;
    return out;
}

static double ratioOf(const QList<uint> &a, const QList<uint> &b) {
    const qsizetype total = a.size() + b.size();
    if (total == 0)
        return 1;
    QHash<uint, QList<int>> places;
    for (int i = 0; i < b.size(); ++i)
        places[b.at(i)].append(i);
    if (b.size() >= 200) {
        const qsizetype limit = b.size() / 100 + 1;
        for (auto it = places.begin(); it != places.end();)
            it = it.value().size() > limit ? places.erase(it) : std::next(it);
    }
    const auto longest = [&](int alo, int ahi, int blo, int bhi) {
        int besti = alo, bestj = blo, bestsize = 0;
        QHash<int, int> lengths;
        for (int i = alo; i < ahi; ++i) {
            QHash<int, int> next;
            for (int j : places.value(a.at(i))) {
                if (j < blo)
                    continue;
                if (j >= bhi)
                    break;
                const int k = lengths.value(j - 1) + 1;
                next.insert(j, k);
                if (k > bestsize) {
                    besti = i - k + 1;
                    bestj = j - k + 1;
                    bestsize = k;
                }
            }
            lengths = next;
        }
        while (besti > alo && bestj > blo && a.at(besti - 1) == b.at(bestj - 1)) {
            --besti;
            --bestj;
            ++bestsize;
        }
        while (besti + bestsize < ahi && bestj + bestsize < bhi && a.at(besti + bestsize) == b.at(bestj + bestsize))
            ++bestsize;
        return std::tuple<int, int, int>(besti, bestj, bestsize);
    };
    int matches = 0;
    QList<std::tuple<int, int, int, int>> queue{{0, int(a.size()), 0, int(b.size())}};
    while (!queue.isEmpty()) {
        const auto [alo, ahi, blo, bhi] = queue.takeLast();
        if (alo >= ahi || blo >= bhi)
            continue;
        const auto [i, j, k] = longest(alo, ahi, blo, bhi);
        if (k <= 0)
            continue;
        matches += k;
        if (alo < i && blo < j)
            queue.append({alo, i, blo, j});
        if (i + k < ahi && j + k < bhi)
            queue.append({i + k, ahi, j + k, bhi});
    }
    return double(2 * matches) / double(total);
}

double ratio(const QString &a, const QString &b) {
    return ratioOf(chars(a), chars(b));
}

bool isEcho(const QString &transcript, const QString &spoken, double threshold) {
    const QList<uint> a = chars(transcript), b = chars(spoken);
    if (a.isEmpty() || b.isEmpty())
        return false;
    if (ratioOf(a, b) >= threshold)
        return true;
    if (a.size() < 10 || a.size() >= b.size())
        return false; // fragments under ten characters are never an echo of part of the reply
    const qsizetype step = b.size() > 1500 ? std::max<qsizetype>(1, a.size() / 8) : 1;
    for (qsizetype start = 0; start <= b.size() - a.size(); start += step)
        if (ratioOf(a, b.mid(start, a.size())) >= threshold)
            return true;
    return step > 1 && ratioOf(a, b.mid(b.size() - a.size())) >= threshold;
}

} // namespace Echo

// ---- Endpoint and barge-in

Endpoint::Verdict Endpoint::feed(double level, double ms) {
    elapsedMs += ms;
    if (level >= SpeechLevel) {
        heardSpeech = true;
        quietMs = 0;
    } else {
        quietMs += ms;
    }
    if (elapsedMs >= capMs)
        return heardSpeech ? Verdict::Cap : Verdict::Idle;
    if (heardSpeech && quietMs >= silenceMs)
        return Verdict::EndOfSpeech;
    if (!heardSpeech && elapsedMs >= idleMs)
        return Verdict::Idle;
    return Verdict::None;
}

namespace {
constexpr double CalibrationMs = 400, SustainedMs = 300, Majority = 0.8, MinTrigger = 0.075, FloorMultiplier = 3.5,
                 PlaybackMinTrigger = 0.14, Ceiling = 0.37, DefaultMultiplier = 3.0, GraceMs = 500, GapForGraceMs = 1000,
                 UtteranceMaxMs = 30000;
constexpr int FloorSamples = 200;
} // namespace

BargeMonitor::BargeMonitor(std::optional<double> multiplier, double silenceMs) : m_silenceMs(silenceMs) {
    const double scale = multiplier && std::isfinite(*multiplier) && *multiplier > 0 ? *multiplier / DefaultMultiplier : 1;
    m_floorScale = FloorMultiplier * scale;
    m_playbackMin = PlaybackMinTrigger * scale;
}

double BargeMonitor::trigger(bool playing) const {
    double t = std::max(MinTrigger, m_quietFloor * m_floorScale);
    if (playing)
        t = std::min(std::max(t, m_playbackMin), Ceiling);
    return t;
}

void BargeMonitor::pushFloor(double level) {
    m_floor.append(level);
    if (m_floor.size() > FloorSamples)
        m_floor.removeFirst();
    QList<double> sorted = m_floor;
    std::sort(sorted.begin(), sorted.end());
    m_quietFloor = sorted.at(sorted.size() >> 1);
}

BargeMonitor::Event BargeMonitor::feed(double level, double now, bool playing) {
    if (m_tripped) {
        if (level >= MinTrigger)
            m_quietSince.reset();
        else if (!m_quietSince)
            m_quietSince = now;
        if (m_quietSince && now - *m_quietSince >= m_silenceMs)
            return Event::UtteranceEnded;
        if (now - m_trippedAt >= UtteranceMaxMs)
            return Event::UtteranceEnded;
        return Event::None;
    }
    if (!m_floorLocked) {
        if (!playing) {
            if (!m_calibratedSince)
                m_calibratedSince = now;
            pushFloor(level);
        }
        if (playing || (m_calibratedSince && now - *m_calibratedSince >= CalibrationMs))
            m_floorLocked = true;
    }
    if (playing && !m_wasPlaying) {
        if (!m_playbackSeen || now - m_lastPlayingAt >= GapForGraceMs)
            m_graceUntil = now + GraceMs;
        m_playbackSeen = true;
    }
    m_wasPlaying = playing;
    if (playing)
        m_lastPlayingAt = now;
    const double t = trigger(playing);
    if (m_floorLocked && !playing && level < t)
        pushFloor(level);
    const bool above = m_floorLocked && level >= t && now >= m_graceUntil;
    m_recent.emplace_back(above, now);
    while (!m_recent.empty() && now - m_recent.front().second > SustainedMs)
        m_recent.pop_front();
    int count = 0;
    for (const auto &r : m_recent)
        count += r.first ? 1 : 0;
    const double span = m_recent.empty() ? 0 : now - m_recent.front().second;
    if (above && span >= SustainedMs * Majority && count >= double(m_recent.size()) * Majority) {
        m_tripped = true;
        m_trippedAt = now;
        m_quietSince.reset();
        return Event::Speech;
    }
    return Event::None;
}

// ---- What the bar says

DockView view(Status status, bool muted, bool reconnecting, bool lostSpeech, Silence silence, bool listened,
              const QString &name, bool bargeIn) {
    const auto v = [](const char *phase, const QString &title, const QString &hint, const char *visual, const char *center, bool enabled) {
        return DockView{QLatin1String(phase), title, hint, QLatin1String(visual), QLatin1String(center), enabled};
    };
    if (muted)
        return v("muted", QObject::tr("Muted"), QObject::tr("%1 can’t hear you. Click Mute to talk again.").arg(name), "muted", "sendNow", false);
    if (reconnecting)
        return v("reconnecting", QObject::tr("Reconnecting…"), QObject::tr("Waiting for your gateway."), "wait", "sendNow", false);
    switch (status) {
    case Status::Transcribing:
        return v("transcribing", QObject::tr("Transcribing…"), QObject::tr("Turning your words into text."), "think", "spinner", false);
    case Status::Thinking:
        return v("thinking", QObject::tr("Thinking…"),
                 bargeIn ? QObject::tr("%1 is working on it. Talking now interrupts.").arg(name) : QObject::tr("%1 is working on it.").arg(name),
                 "think", "stop", true);
    case Status::Speaking:
        return v("speaking", QObject::tr("%1 is speaking").arg(name),
                 bargeIn ? QObject::tr("Start talking or click Interrupt to cut in.") : QObject::tr("Click Interrupt to cut in."),
                 "speak", "interrupt", true);
    case Status::Listening:
        if (lostSpeech)
            return v("lostSpeech", QObject::tr("Listening"), QObject::tr("Didn’t send what you said while reconnecting. Say it again."),
                     "listen", "sendNow", true);
        if (silence != Silence::Ok)
            return v("stillListening", QObject::tr("Still Listening"), QObject::tr("Talk when you’re ready, or click End."), "listen", "sendNow", true);
        return v("listening", QObject::tr("Listening"), QObject::tr("Go ahead. It sends when you pause."), "listen", "sendNow", true);
    case Status::Idle:
        break;
    }
    return listened ? v("listening", QObject::tr("Listening"), QObject::tr("Go ahead. It sends when you pause."), "listen", "sendNow", false)
                    : v("starting", QObject::tr("Starting…"), QObject::tr("Getting the microphone ready."), "wait", "sendNow", false);
}

QString elapsed(double seconds) {
    const int whole = std::max(0, std::isfinite(seconds) ? int(seconds) : 0);
    const int hours = whole / 3600, minutes = (whole / 60) % 60, rest = whole % 60;
    return hours > 0 ? QStringLiteral("%1:%2:%3").arg(hours).arg(minutes, 2, 10, QLatin1Char('0')).arg(rest, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(whole / 60).arg(rest, 2, 10, QLatin1Char('0'));
}

QVariantMap pausedNotice(const QString &cause, const QString &name, const QString &detail) {
    QString why;
    if (cause == QLatin1String("silence"))
        why = QObject::tr("Paused after 2 minutes of silence.");
    else if (cause == QLatin1String("routeLost"))
        why = QObject::tr("The headset or microphone disconnected.");
    else
        why = QObject::tr("Another app took the microphone.");
    return {{"kind", "paused"}, {"title", QObject::tr("Voice Paused")},
            {"message", QObject::tr("%1 Your chat with %2 is saved.").arg(why, name)}, {"detail", detail}, {"action", "resume"}};
}

QVariantMap stoppedNotice(const QString &title, const QString &message, const QString &detail) {
    static const QRegularExpression mic(QStringLiteral("microphone"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression denied(QStringLiteral("denied|not allowed|allow|turn on|access is off"), QRegularExpression::CaseInsensitiveOption);
    const QString all = message + QLatin1Char(' ') + detail;
    QString body = message;
    if (!title.isEmpty() && message.startsWith(title)) {
        QString rest = message.mid(title.size());
        while (rest.startsWith(QLatin1Char('.')) || rest.startsWith(QLatin1Char(' ')))
            rest.remove(0, 1);
        if (!rest.isEmpty())
            body = rest;
    }
    const bool settings = all.contains(mic) && all.contains(denied);
    return {{"kind", "stopped"}, {"title", title.isEmpty() ? QObject::tr("Voice Stopped") : title}, {"message", body},
            {"detail", detail}, {"action", settings ? "settings" : "tryAgain"}};
}

QString shortReason(const QString &reason) {
    static const QRegularExpression raw(QStringLiteral("(?:https?|wss?)://|\\b(?:sk|key|token)[-_=:]|[{}<>]|\\n"),
                                        QRegularExpression::CaseInsensitiveOption);
    const QString r = reason.trimmed();
    if (r.isEmpty() || r.size() > 160 || r.contains(raw))
        return {};
    return r;
}

// ---- The loop

QList<Effect> reduce(State &s, const Input &in, double now) {
    using IK = Input::Kind;
    using EK = Effect::Kind;
    QList<Effect> fx;
    if (s.ended) {
        if (in.kind == IK::TakeEnded || (in.kind == IK::BargeUtterance && !in.file.isEmpty()))
            fx.append({EK::Discard, in.file});
        return fx;
    }
    const Status before = s.status;
    const auto setStatus = [&](Status st) {
        if (s.status != st)
            s.problem.clear();
        s.status = st;
    };
    const auto listen = [&] {
        setStatus(Status::Listening);
        s.awaitingBargeUtterance = false;
        s.transcribingBarge = false;
        if (s.bargeArmed) {
            s.bargeArmed = false;
            fx.append({EK::DisarmBarge});
        }
        if (s.muted || !s.micReady || s.takeOpen)
            return;
        s.takeOpen = true;
        s.takeTainted = !s.connectionOpen;
        s.forceSend = false;
        s.listened = true;
        fx.append({EK::BeginTake});
    };
    const auto arm = [&] {
        if (!s.bargeIn || s.muted || s.bargeArmed)
            return;
        s.bargeArmed = true;
        fx.append({EK::ArmBarge});
    };
    const auto end = [&](const End &e) {
        s.ended = true;
        if (s.speech == State::Speech::Open || s.speech == State::Speech::Speaking)
            fx.append({EK::StopSpeech});
        if (s.takeOpen || s.awaitingBargeUtterance)
            fx.append({EK::CancelTake});
        if (s.bargeArmed)
            fx.append({EK::DisarmBarge});
        s.takeOpen = false;
        s.bargeArmed = false;
        s.speech = State::Speech::None;
        Effect done{EK::Ended};
        done.end = e;
        fx.append(done);
    };
    const auto stopSpeaking = [&] {
        if (s.speech == State::Speech::Open || s.speech == State::Speech::Speaking)
            fx.append({EK::StopSpeech});
        s.speech = State::Speech::None;
        s.ignoredKey = s.lastReplyKey;
    };
    const auto submit = [&](const QString &text) {
        const bool interrupted = s.interruptedAt && now - *s.interruptedAt <= InterruptedLifetime;
        s.interruptedAt.reset();
        s.pendingSubmit.clear();
        s.ignoredKey = s.lastReplyKey;
        s.speech = State::Speech::None;
        s.spokenText.clear();
        s.turnRunning = true;
        s.transcribingBarge = false;
        setStatus(Status::Thinking);
        Effect e{EK::Submit};
        e.text = text;
        e.interrupted = interrupted;
        fx.append(e);
        arm();
    };
    const auto turnDoneIfQuiet = [&] {
        if ((s.status != Status::Thinking && s.status != Status::Speaking) || s.turnRunning)
            return;
        if (s.speech == State::Speech::None || s.speech == State::Speech::Done)
            listen();
    };
    const auto resetSilence = [&] {
        s.lastSpeechAt = now;
        s.silence = Silence::Ok;
    };
    const auto setMuted = [&](bool muted, bool automatic) {
        s.muted = muted;
        s.autoMuted = muted && automatic;
        resetSilence();
        if (muted) {
            if (s.takeOpen) {
                s.takeOpen = false;
                fx.append({EK::CancelTake});
            }
            if (s.awaitingBargeUtterance) {
                s.awaitingBargeUtterance = false;
                fx.append({EK::CancelTake});
            }
            if (s.bargeArmed) {
                s.bargeArmed = false;
                fx.append({EK::DisarmBarge});
            }
            if (s.status == Status::Listening)
                s.problem.clear();
        } else if (s.status == Status::Listening || s.status == Status::Idle) {
            if (s.micReady)
                listen();
        } else if (s.status == Status::Thinking || s.status == Status::Speaking) {
            arm();
        }
    };
    const auto observe = [&](double level) {
        if (s.muted || s.status == Status::Thinking || s.status == Status::Speaking || level >= SpeechLevel)
            s.lastSpeechAt = now;
    };

    switch (in.kind) {
    case IK::Start:
        s.started = true;
        resetSilence();
        break;
    case IK::MicReady:
        if (!s.started || s.micReady)
            break;
        s.micReady = true;
        resetSilence();
        listen();
        break;
    case IK::MicFailed: {
        End e{End::Kind::Stopped};
        e.title = in.title;
        e.message = in.text;
        e.detail = in.detail;
        end(e);
        break;
    }
    case IK::Level:
        observe(in.level);
        if (in.level >= SpeechLevel)
            s.silence = Silence::Ok;
        break;
    case IK::TakeEnded: {
        if (!s.takeOpen) {
            fx.append({EK::Discard, in.file});
            break;
        }
        s.takeOpen = false;
        const bool forced = std::exchange(s.forceSend, false);
        if (s.muted) {
            fx.append({EK::Discard, in.file});
            break;
        }
        if (s.takeTainted || !s.connectionOpen) {
            // Said while the gateway was away: never transcribed, never sent.
            if (in.flag || forced)
                s.lostSpeech = true;
            fx.append({EK::Discard, in.file});
            listen();
            break;
        }
        if (in.meterFailed && in.ms < MeterFailureMinMs) {
            ++s.meterFailures;
            fx.append({EK::Discard, in.file});
            if (s.meterFailures >= MeterFailureLimit) {
                End e{End::Kind::Stopped};
                e.message = QObject::tr("The microphone isn’t giving a level, so Lookout can’t tell when you stop talking.");
                end(e);
            } else {
                listen();
            }
            break;
        }
        s.meterFailures = 0;
        if (!in.flag && !forced) {
            fx.append({EK::Discard, in.file});
            listen();
            break;
        }
        s.lostSpeech = false;
        s.transcribingBarge = false;
        setStatus(Status::Transcribing);
        fx.append({EK::Transcribe, in.file});
        break;
    }
    case IK::Transcript: {
        if (s.status != Status::Transcribing || !s.pendingSubmit.isEmpty())
            break;
        s.transcribeFailures = 0;
        const QString text = in.text.trimmed();
        if (text.isEmpty()) {
            listen();
            break;
        }
        if (s.transcribingBarge && Echo::isEcho(text, s.spokenText)) {
            s.interruptedAt.reset(); // the microphone heard the bot's own voice
            listen();
            break;
        }
        if (StopWord::isStop(text, s.stopPhrases)) {
            end(End{End::Kind::Said});
            break;
        }
        if (!s.connectionOpen) {
            s.lostSpeech = true;
            listen();
            break;
        }
        if (s.turnRunning) {
            s.pendingSubmit = text; // the stopped turn is still unwinding
            s.pendingSince = now;
            break;
        }
        submit(text);
        break;
    }
    case IK::TranscribeFailed: {
        if (s.status != Status::Transcribing)
            break;
        if (++s.transcribeFailures >= TranscribeFailureLimit) {
            End e{End::Kind::Stopped};
            e.title = QObject::tr("Voice Transcription Failed");
            const QString reason = shortReason(in.text);
            e.message = reason.isEmpty() ? QObject::tr("The computer running Hermes couldn’t turn speech into text.") : reason;
            e.detail = reason.isEmpty() ? in.text : in.detail;
            end(e);
            break;
        }
        listen();
        const QString reason = shortReason(in.text);
        s.problem = reason.isEmpty() ? QObject::tr("Voice transcription failed.") : QObject::tr("Voice Transcription Failed. %1").arg(reason);
        s.problemDetail = (QObject::tr("Voice Transcription Failed") + QLatin1Char('\n') + in.text + QLatin1Char('\n') + in.detail).trimmed();
        break;
    }
    case IK::TurnRunning: {
        const bool was = s.turnRunning;
        s.turnRunning = in.flag;
        if (!was || in.flag)
            break;
        if (!s.pendingSubmit.isEmpty())
            submit(s.pendingSubmit);
        else
            turnDoneIfQuiet();
        break;
    }
    case IK::Reply: {
        s.lastReplyKey = in.key;
        if ((s.status != Status::Thinking && s.status != Status::Speaking) || !s.speaksReplies || in.key == 0 || in.key == s.ignoredKey)
            break;
        if (!in.text.trimmed().isEmpty())
            s.spokenText = in.text;
        // The whole reply is read once it's complete; the gateway's voice is asked for sentence by sentence.
        if (!in.flag && s.speech == State::Speech::None && !in.text.trimmed().isEmpty()) {
            s.speech = State::Speech::Open;
            s.speechKey = in.key;
            Effect e{EK::Speak};
            e.key = in.key;
            fx.append(e);
        }
        break;
    }
    case IK::SpeechStarted:
        if (s.speech != State::Speech::Open)
            break;
        s.speech = State::Speech::Speaking;
        if (s.status == Status::Thinking)
            setStatus(Status::Speaking);
        break;
    case IK::SpeechFinished:
        if (s.speech == State::Speech::None)
            break;
        s.speech = State::Speech::Done;
        turnDoneIfQuiet();
        if (s.turnRunning && s.status == Status::Speaking)
            setStatus(Status::Thinking);
        break;
    case IK::SpeechFailed: {
        if (s.speech == State::Speech::None)
            break;
        s.speech = State::Speech::Done;
        if (s.turnRunning) {
            if (s.status == Status::Speaking)
                setStatus(Status::Thinking);
        } else {
            listen();
        }
        const QString reason = shortReason(in.text);
        s.problem = reason.isEmpty() ? QObject::tr("Voice Playback Failed.") : QObject::tr("Voice Playback Failed. %1").arg(reason);
        s.problemDetail = (QObject::tr("Voice Playback Failed") + QLatin1Char('\n') + in.text).trimmed();
        break;
    }
    case IK::BargeSpeech:
        if (!s.bargeArmed || (s.status != Status::Thinking && s.status != Status::Speaking))
            break;
        s.bargeArmed = false; // the capture records the utterance now
        stopSpeaking();
        s.interruptedAt = now;
        if (s.turnRunning)
            fx.append({EK::StopTurn});
        s.awaitingBargeUtterance = true;
        setStatus(Status::Listening);
        resetSilence();
        break;
    case IK::BargeUtterance:
        if (!s.awaitingBargeUtterance) {
            if (!in.file.isEmpty())
                fx.append({EK::Discard, in.file});
            break;
        }
        s.awaitingBargeUtterance = false;
        if (in.file.isEmpty() || s.muted) {
            if (!in.file.isEmpty())
                fx.append({EK::Discard, in.file});
            listen();
            break;
        }
        if (!s.connectionOpen) {
            s.lostSpeech = true;
            fx.append({EK::Discard, in.file});
            listen();
            break;
        }
        s.transcribingBarge = true;
        setStatus(Status::Transcribing);
        fx.append({EK::Transcribe, in.file});
        break;
    case IK::MuteToggled:
        setMuted(!s.muted, false);
        break;
    case IK::SpeaksReplies:
        s.speaksReplies = in.flag;
        if (in.flag || (s.speech != State::Speech::Open && s.speech != State::Speech::Speaking))
            break;
        stopSpeaking();
        if (s.status == Status::Speaking)
            setStatus(Status::Thinking);
        turnDoneIfQuiet();
        break;
    case IK::SendNow:
        if (s.status != Status::Listening || !(s.takeOpen || s.awaitingBargeUtterance) || s.muted || !s.connectionOpen)
            break;
        if (s.takeOpen)
            s.forceSend = true;
        fx.append({EK::FinishTake});
        break;
    case IK::StopOrInterrupt:
        if (s.status == Status::Thinking || s.status == Status::Speaking) {
            const bool speaking = s.status == Status::Speaking;
            stopSpeaking();
            if (speaking)
                s.interruptedAt = now;
            if (s.turnRunning)
                fx.append({EK::StopTurn});
            listen();
        }
        break;
    case IK::EndIt:
        end(End{End::Kind::User});
        break;
    case IK::Connection:
        s.connectionOpen = in.flag;
        if (!in.flag && s.takeOpen)
            s.takeTainted = true;
        break;
    case IK::Tick: {
        if (!s.pendingSubmit.isEmpty() && now - s.pendingSince >= BargeSettle) {
            s.turnRunning = false; // the stopped turn didn't end in time: the words join the chat's queue
            submit(s.pendingSubmit);
            break;
        }
        observe(0);
        const bool listening = !s.muted && (s.status == Status::Listening || s.status == Status::Idle || s.status == Status::Transcribing);
        const double quiet = now - s.lastSpeechAt;
        Silence silence = Silence::Ok;
        if (listening && !s.awaitingBargeUtterance)
            silence = quiet >= s.clock.silencePause() ? Silence::Pause : quiet >= s.clock.stillListening() ? Silence::Still : Silence::Ok;
        s.silence = silence;
        if (silence == Silence::Pause) {
            End e{End::Kind::Paused};
            e.cause = QStringLiteral("silence");
            end(e);
        }
        break;
    }
    case IK::Interrupted: {
        End e{End::Kind::Paused};
        e.cause = in.text;
        e.detail = in.detail;
        end(e);
        break;
    }
    case IK::QuestionWaiting:
        if (in.flag) {
            if (!s.muted)
                setMuted(true, true);
        } else if (s.muted && s.autoMuted) {
            setMuted(false, false);
        }
        break;
    case IK::OtherAudio:
        if (in.flag) {
            if (s.muted)
                s.autoMuted = false;
            else
                setMuted(true, false);
        }
        break;
    case IK::ChatClosed: {
        End e{End::Kind::Stopped};
        e.title = QObject::tr("Voice Transcription Failed");
        e.message = QObject::tr("This chat can’t send right now.");
        e.detail = in.text;
        end(e);
        break;
    }
    }
    if (before != s.status && (s.status == Status::Thinking || s.status == Status::Speaking))
        s.silence = Silence::Ok;
    return fx;
}

// ---- The microphone

struct QtCapture::Parts {
    QString dir;
    QAudioSource *source = nullptr;
    QIODevice *io = nullptr;
    bool taking = false;
    QByteArray take;     // the take's PCM
    QByteArray preRoll;  // the newest second, always
    Endpoint endpoint;
    bool meterSeen = false;
    std::optional<BargeMonitor> barge;
    std::function<bool()> playing;
    QByteArray utterance;
    QElapsedTimer clock;
    double carryMs = 0;   // audio since the last level
    QByteArray block;     // samples for the next level
};

QtCapture::QtCapture(const QString &dir, QObject *parent) : Capture(parent), d(new Parts) {
    d->dir = dir;
    d->clock.start();
}

QtCapture::~QtCapture() {
    shutDown();
    delete d;
}

void QtCapture::prepare() {
    if (d->source) {
        emit ready();
        return;
    }
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        QTimer::singleShot(0, this, [this] { emit failed({}, tr("Microphone failed. No microphone was found."), {}); });
        return;
    }
    QAudioFormat format;
    format.setSampleRate(16000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) {
        QTimer::singleShot(0, this, [this] {
            emit failed({}, tr("Microphone failed. Could not start microphone recording."),
                        tr("The microphone doesn't record 16 kHz mono."));
        });
        return;
    }
    d->source = new QAudioSource(device, format, this);
    d->source->setBufferSize(16000 * 2 / 10);
    connect(d->source, &QAudioSource::stateChanged, this, [this](QAudio::State state) {
        if (state == QAudio::StoppedState && d->source && d->source->error() != QAudio::NoError) {
            const QAudio::Error error = d->source->error();
            shutDown();
            if (error == QAudio::OpenError)
                emit failed({}, tr("Microphone failed. Microphone is already in use by another app."), {});
            else
                emit interrupted(QStringLiteral("routeLost"), {});
        }
    });
    d->io = d->source->start();
    if (!d->io) {
        shutDown();
        QTimer::singleShot(0, this, [this] { emit failed({}, tr("Microphone failed. Could not start microphone recording."), {}); });
        return;
    }
    connect(d->io, &QIODevice::readyRead, this, &QtCapture::read);
    QTimer::singleShot(0, this, [this] { emit ready(); });
}

void QtCapture::read() {
    if (!d->io)
        return;
    const QByteArray bytes = d->io->readAll();
    feed(reinterpret_cast<const qint16 *>(bytes.constData()), bytes.size() / 2);
}

void QtCapture::feed(const qint16 *samples, qsizetype count) {
    const QByteArray bytes(reinterpret_cast<const char *>(samples), count * 2);
    d->preRoll.append(bytes);
    if (d->preRoll.size() > 32000)
        d->preRoll.remove(0, d->preRoll.size() - 32000);
    if (d->taking)
        d->take.append(bytes);
    if (d->barge && d->barge->tripped())
        d->utterance.append(bytes);
    // A level about 30 times a second: every 533 samples.
    d->block.append(bytes);
    while (d->block.size() >= 1066) {
        const double lvl = Talk::level(reinterpret_cast<const qint16 *>(d->block.constData()), 533);
        d->block.remove(0, 1066);
        const double ms = 533 * 1000.0 / 16000;
        if (lvl > 0)
            d->meterSeen = true;
        emit level(lvl);
        if (d->taking) {
            const Endpoint::Verdict v = d->endpoint.feed(lvl, ms);
            if (v != Endpoint::Verdict::None) {
                const bool heard = d->endpoint.heardSpeech && v != Endpoint::Verdict::Idle;
                const int took = int(d->endpoint.elapsedMs);
                const bool meterFailed = !d->meterSeen;
                d->taking = false;
                const QString path = writeTake(std::exchange(d->take, {}));
                emit takeEnded(path, heard, meterFailed, took);
            }
        }
        if (d->barge) {
            const bool playing = d->playing ? d->playing() : false;
            const bool was = d->barge->tripped();
            const BargeMonitor::Event e = d->barge->feed(lvl, d->clock.elapsed(), playing);
            if (e == BargeMonitor::Event::Speech && !was) {
                d->utterance = d->preRoll; // from its first syllable
                emit bargeSpeech();
            } else if (e == BargeMonitor::Event::UtteranceEnded) {
                const QByteArray pcm = std::exchange(d->utterance, {});
                d->barge.reset();
                emit bargeUtterance(writeTake(pcm));
            }
        }
    }
}

void QtCapture::beginTake(int silenceMs) {
    d->take.clear();
    d->endpoint = Endpoint{};
    d->endpoint.silenceMs = silenceMs;
    d->meterSeen = false;
    d->taking = true;
}

void QtCapture::finishTake() {
    if (d->barge && d->barge->tripped()) {
        const QByteArray pcm = std::exchange(d->utterance, {});
        d->barge.reset();
        const QString path = writeTake(pcm);
        QTimer::singleShot(0, this, [this, path] { emit bargeUtterance(path); });
        return;
    }
    if (!d->taking)
        return;
    d->taking = false;
    const bool heard = d->endpoint.heardSpeech;
    const int took = int(d->endpoint.elapsedMs);
    const QString path = writeTake(std::exchange(d->take, {}));
    QTimer::singleShot(0, this, [this, path, heard, took] { emit takeEnded(path, heard, false, took); });
}

void QtCapture::cancelTake() {
    d->taking = false;
    d->take.clear();
    d->utterance.clear();
    d->barge.reset();
}

void QtCapture::armBarge(std::function<bool()> playing, std::optional<double> multiplier, int silenceMs) {
    d->barge.emplace(multiplier, silenceMs);
    d->playing = std::move(playing);
    d->utterance.clear();
}

void QtCapture::disarmBarge() {
    d->barge.reset();
    d->utterance.clear();
}

void QtCapture::shutDown() {
    d->taking = false;
    d->barge.reset();
    if (d->source) {
        d->source->disconnect(this);
        d->source->stop();
        d->source->deleteLater();
        d->source = nullptr;
        d->io = nullptr;
    }
}

QByteArray QtCapture::wav(const QByteArray &pcm, int sampleRate) {
    QByteArray out;
    const auto u32 = [&](quint32 v) { char b[4]; qToLittleEndian(v, b); out.append(b, 4); };
    const auto u16 = [&](quint16 v) { char b[2]; qToLittleEndian(v, b); out.append(b, 2); };
    out.append("RIFF");
    u32(36 + quint32(pcm.size()));
    out.append("WAVEfmt ");
    u32(16);
    u16(1);
    u16(1);
    u32(quint32(sampleRate));
    u32(quint32(sampleRate * 2));
    u16(2);
    u16(16);
    out.append("data");
    u32(quint32(pcm.size()));
    out.append(pcm);
    return out;
}

QString QtCapture::writeTake(const QByteArray &pcm) {
    if (pcm.isEmpty())
        return {};
    QDir().mkpath(d->dir);
    const QString path = QDir(d->dir).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".wav"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(wav(pcm));
    return path;
}

// ---- A conversation

Session::Session(Capture *capture, Hooks hooks, const Config &config, bool speaksReplies, Clock clock, QObject *parent)
    : QObject(parent), m_capture(capture), m_hooks(std::move(hooks)), m_config(config) {
    m_clock.start();
    m_state.speaksReplies = speaksReplies;
    m_state.bargeIn = config.bargeIn;
    m_state.stopPhrases = config.stopPhrases;
    m_state.clock = clock;
    connect(capture, &Capture::ready, this, [this] { input({Input::Kind::MicReady}); });
    connect(capture, &Capture::failed, this, [this](const QString &title, const QString &message, const QString &detail) {
        Input in{Input::Kind::MicFailed};
        in.title = title;
        in.text = message;
        in.detail = detail;
        input(in);
    });
    connect(capture, &Capture::level, this, [this](double level) {
        Input in{Input::Kind::Level};
        in.level = level;
        input(in);
    });
    connect(capture, &Capture::takeEnded, this, [this](const QString &path, bool heard, bool meterFailed, int ms) {
        Input in{Input::Kind::TakeEnded};
        in.file = path;
        in.flag = heard;
        in.meterFailed = meterFailed;
        in.ms = ms;
        input(in);
    });
    connect(capture, &Capture::bargeSpeech, this, [this] { input({Input::Kind::BargeSpeech}); });
    connect(capture, &Capture::bargeUtterance, this, [this](const QString &path) {
        Input in{Input::Kind::BargeUtterance};
        in.file = path;
        input(in);
    });
    connect(capture, &Capture::interrupted, this, [this](const QString &cause, const QString &detail) {
        Input in{Input::Kind::Interrupted};
        in.text = cause;
        in.detail = detail;
        input(in);
    });
    m_ticker.setInterval(250);
    connect(&m_ticker, &QTimer::timeout, this, [this] {
        input({Input::Kind::Tick});
        emit tick();
    });
}

Session::~Session() {
    if (!m_state.ended && m_capture) {
        m_capture->cancelTake();
        m_capture->shutDown();
    }
}

double Session::now() const {
    return (m_now ? m_now() : double(m_clock.elapsed())) / 1000.0;
}

double Session::elapsedSeconds() const {
    return std::max(0.0, now() - m_startedAt);
}

void Session::start() {
    m_startedAt = now();
    input({Input::Kind::Start});
    m_ticker.start();
    if (m_capture)
        m_capture->prepare();
}

void Session::input(const Input &in) {
    const State before = m_state;
    const QList<Effect> effects = reduce(m_state, in, now());
    apply(effects);
    if (in.kind == Input::Kind::Level)
        emit tick(); // the bars move; nothing else needs redrawing
    if (m_state.status != before.status || m_state.muted != before.muted || m_state.problem != before.problem
        || m_state.silence != before.silence || m_state.lostSpeech != before.lostSpeech || m_state.connectionOpen != before.connectionOpen
        || m_state.listened != before.listened || m_state.ended != before.ended || m_state.speaksReplies != before.speaksReplies)
        emit changed();
}

void Session::apply(const QList<Effect> &effects) {
    for (const Effect &e : effects) {
        switch (e.kind) {
        case Effect::Kind::BeginTake:
            if (m_capture)
                m_capture->beginTake(m_config.silenceMs);
            break;
        case Effect::Kind::FinishTake:
            if (m_capture)
                m_capture->finishTake();
            break;
        case Effect::Kind::CancelTake:
            if (m_capture)
                m_capture->cancelTake();
            break;
        case Effect::Kind::Discard:
            if (!e.file.isEmpty())
                QFile::remove(e.file);
            break;
        case Effect::Kind::Transcribe: {
            const QString file = e.file;
            if (!m_hooks.transcribe) {
                QFile::remove(file);
                break;
            }
            QPointer<Session> self(this);
            m_hooks.transcribe(file, [self, file](const QString &words, const QString &failure, const QString &detail) {
                QFile::remove(file);
                if (!self)
                    return;
                Input in{failure.isEmpty() ? Input::Kind::Transcript : Input::Kind::TranscribeFailed};
                in.text = failure.isEmpty() ? words : failure;
                in.detail = detail;
                self->input(in);
            });
            break;
        }
        case Effect::Kind::Submit:
            if (!m_hooks.submit || !m_hooks.submit(e.text, e.interrupted)) {
                Input in{Input::Kind::ChatClosed};
                QTimer::singleShot(0, this, [this, in] { input(in); });
            }
            break;
        case Effect::Kind::StopTurn:
            if (m_hooks.stopTurn)
                m_hooks.stopTurn();
            break;
        case Effect::Kind::Speak:
            if (m_hooks.speak)
                m_hooks.speak(e.key);
            break;
        case Effect::Kind::StopSpeech:
            if (m_hooks.stopSpeech)
                m_hooks.stopSpeech();
            break;
        case Effect::Kind::ArmBarge:
            if (m_capture) {
                QPointer<Session> self(this);
                m_capture->armBarge([self] { return self && self->m_hooks.speechAudible && self->m_hooks.speechAudible(); },
                                    m_config.bargeMultiplier, m_config.silenceMs);
            }
            break;
        case Effect::Kind::DisarmBarge:
            if (m_capture)
                m_capture->disarmBarge();
            break;
        case Effect::Kind::Ended:
            m_ticker.stop();
            if (m_capture) {
                m_capture->cancelTake();
                m_capture->shutDown();
            }
            emit finished(e.end);
            break;
        }
    }
}

} // namespace Talk

// ---- The bar

TalkDock::TalkDock(QObject *parent) : QObject(parent) {
    m_view = Talk::view(Talk::Status::Idle, false, false, false, Talk::Silence::Ok, false, {});
    m_captionTimer.setSingleShot(true);
    m_captionTimer.setInterval(4000);
    connect(&m_captionTimer, &QTimer::timeout, this, [this] {
        m_caption.clear();
        emit changed();
    });
}

TalkDock::~TalkDock() {
    delete m_session;
    delete m_capture;
}

void TalkDock::setChat(const QString &chat, const QString &name) {
    if (chat == m_chat && name == m_name)
        return;
    const bool moved = chat != m_chat;
    m_chat = chat;
    m_name = name;
    // A conversation lives in the chat on screen: leaving it ends it.
    if (moved && active() && m_sessionChat != chat)
        end();
    if (moved) {
        m_caption.clear();
    }
    refresh();
}

void TalkDock::begin(const Talk::Config &config, bool speaksReplies) {
    if (active())
        end();
    delete m_session;
    delete m_capture;
    m_notices.remove(m_chat); // an explicit start clears a stale pause
    m_caption.clear();
    m_speaks = speaksReplies;
    m_capture = m_factory ? m_factory(this) : nullptr;
    if (!m_capture)
        return;
    m_session = new Talk::Session(m_capture, m_hooks, config, speaksReplies, m_clockScale, this);
    if (m_now)
        m_session->setClock(m_now);
    m_sessionChat = m_chat;
    m_sessionName = m_name;
    connect(m_session, &Talk::Session::changed, this, &TalkDock::refresh);
    connect(m_session, &Talk::Session::tick, this, &TalkDock::tick);
    connect(m_session, &Talk::Session::finished, this, &TalkDock::finished);
    connect(m_capture, &Talk::Capture::level, this, [this](double level) { m_level = level; });
    m_session->start();
    refresh();
}

void TalkDock::setLive(GrokTalk *live) {
    m_live = live;
    connect(live, &GrokTalk::changed, this, [this] {
        if (liveRunning())
            m_level = m_live->level();
        refresh();
    });
    connect(live, &GrokTalk::finished, this, &TalkDock::finished);
}

void TalkDock::beginLive() {
    if (m_session && !m_session->ended())
        m_session->input({Talk::Input::Kind::EndIt});
    delete m_session;
    delete m_capture;
    m_notices.remove(m_chat);
    m_caption.clear();
    m_sessionChat = m_chat;
    m_sessionName = m_name;
    refresh();
}

bool TalkDock::liveRunning() const {
    return m_live && m_live->running();
}

QString TalkDock::engine() const {
    return liveRunning() ? QStringLiteral("grok-live") : QStringLiteral("standard");
}

void TalkDock::showNote(const QString &note) {
    m_caption = note;
    m_captionTimer.start(8000);
    refresh();
}

bool TalkDock::muted() const {
    if (liveRunning())
        return m_live->muted();
    return m_session && m_session->state().muted;
}

QString TalkDock::elapsed() const {
    if (liveRunning())
        return Talk::elapsed(m_live->elapsedSeconds());
    return m_session ? Talk::elapsed(m_session->elapsedSeconds()) : QString();
}

void TalkDock::refuse(const QVariantMap &notice) {
    m_notices.insert(m_chat, notice);
    refresh();
}

void TalkDock::feed(const Talk::Input &in) {
    if (m_session && !m_session->ended())
        m_session->input(in);
}

void TalkDock::finished(const Talk::End &e) {
    using K = Talk::End::Kind;
    if (e.kind == K::Paused)
        m_notices.insert(m_sessionChat, Talk::pausedNotice(e.cause, m_sessionName, e.detail));
    else if (e.kind == K::Stopped)
        m_notices.insert(m_sessionChat, Talk::stoppedNotice(e.title, e.message, e.detail));
    else if (m_live && sender() == m_live) {
        m_caption = tr("Voice chat ended · %1").arg(Talk::elapsed(m_live->elapsedSeconds()));
        m_captionTimer.start(4000);
    } else if (m_session) {
        m_caption = tr("Voice chat ended · %1").arg(Talk::elapsed(m_session->elapsedSeconds()));
        m_captionTimer.start(4000);
    }
    refresh();
}

QString TalkDock::hint() const {
    return m_view.hint;
}

QString TalkDock::centerLabel() const {
    if (m_view.center == QLatin1String("stop"))
        return tr("Stop");
    if (m_view.center == QLatin1String("interrupt"))
        return tr("Interrupt");
    if (m_view.center == QLatin1String("spinner"))
        return tr("Transcribing");
    return tr("Send Now");
}

QVariantList TalkDock::bars() const {
    static const double weights[] = {0.55, 0.85, 1, 0.85, 0.55};
    QVariantList out;
    const bool listening = m_view.visual == QLatin1String("listen");
    const bool speaking = m_view.visual == QLatin1String("speak");
    const double lvl = listening ? m_level : speaking ? 0.6 : 0;
    for (double w : weights)
        out << (listening ? 0.25 + std::min(0.75, lvl * 1.4 * w) : speaking ? 0.35 + 0.65 * w * lvl : 0.2);
    return out;
}

void TalkDock::refresh() {
    if (liveRunning())
        m_view = m_live->view(m_sessionName);
    else if (m_session && !m_session->ended())
        m_view = m_session->state().dock(m_sessionName);
    else
        m_view = Talk::view(Talk::Status::Idle, false, false, false, Talk::Silence::Ok, false, m_name);
    emit changed();
    emit tick();
}

void TalkDock::mute() {
    if (liveRunning())
        m_live->mute();
    else if (active())
        m_session->input({Talk::Input::Kind::MuteToggled});
}

void TalkDock::pressCenter() {
    if (!active() || !m_view.centerEnabled)
        return;
    if (liveRunning()) {
        m_live->pressCenter();
        return;
    }
    m_session->input({m_view.center == QLatin1String("sendNow") ? Talk::Input::Kind::SendNow : Talk::Input::Kind::StopOrInterrupt});
}

void TalkDock::end() {
    if (liveRunning())
        m_live->end();
    else if (active())
        m_session->input({Talk::Input::Kind::EndIt});
}

void TalkDock::setSpeaksReplies(bool on) {
    m_speaks = on;
    if (m_session && !m_session->ended()) {
        Talk::Input in{Talk::Input::Kind::SpeaksReplies};
        in.flag = on;
        m_session->input(in);
    }
    emit changed();
}

void TalkDock::closeNotice() {
    m_notices.remove(m_chat);
    refresh();
}

void TalkDock::copyNotice() {
    const QVariantMap n = notice();
    QStringList lines;
    for (const char *key : {"title", "message", "detail"})
        if (!n.value(key).toString().isEmpty())
            lines << n.value(key).toString();
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(lines.join(QLatin1Char('\n')));
}

void TalkDock::copyProblem() {
    if (liveRunning())
        return;
    if (m_session && QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(m_session->state().problemDetail);
}
