// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "grok.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QIODevice>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QWebSocket>

#include <cmath>

namespace Grok {

const char *const OneVoiceNote =
    "You are one assistant: speak in the first person. Your tool is how you do the work: "
    "you look things up, act on the person's files and accounts, and remember. Never speak of anyone else doing "
    "it, never name a bot or a helper, and never say you are passing a request on or holding for an answer. "
    "No backchannels while the person speaks. While your tool works, say at most one short line such as "
    "\"Let me look.\", then stay silent; if the person speaks meanwhile, answer them directly. When your tool "
    "returns, say that result briefly in your own words and nothing else.";
const char *const ChatNote =
    "You are joining a chat that is already under way. The messages you were given are background "
    "only, its latest part, shortened: never recap, summarize or list them. Your tool has the whole chat and "
    "everything remembered about the person. When the person refers to anything from before that you cannot see, "
    "do not ask them to explain it and do not guess: use your tool with their request as they said it.";
const char *const SayResultNote = "Say this result only, briefly, in your own words. Do not recap or list earlier messages.";
const char *const NoWordsNote = "That finished without a reply.";
const char *const NotSentNote = "The request didn't go through. Tell the person to try again.";
const char *const ReplacedNote = "Replaced by the person's newer request.";
const char *const NobodyAskedNote =
    "Not sent: the person has not spoken yet, so nobody asked for this. Do not act on the earlier messages. Wait for the person to speak.";
const char *const SpokenOnlyNote =
    "(From the app, not said by the user: they are talking with you by voice and are not looking at "
    "the screen; the app may be closed. Do not ask with a question card or the clarify tool. If you need to know "
    "something, ask it in your spoken reply in one short sentence, or make the sensible choice and say which you chose.)";

static const char *ToolDescription = "How you do the real work: look things up, act on the person's files and accounts, and "
                                     "remember. Pass the person's request in their own words. Returns the result for you to say.";

namespace {
QString testScheme, testHost;
int testPort = -1;
QString event(const QJsonObject &fields) {
    return QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
}
} // namespace

void allowForTests(const QString &scheme, const QString &host, int port) {
    testScheme = scheme;
    testHost = host;
    testPort = port;
}

std::optional<Status> Status::from(const QJsonObject &json) {
    if (json.value("ok") != QJsonValue(true))
        return std::nullopt;
    Status s;
    s.available = json.value("available").toBool();
    s.auth = json.value("auth").toString();
    s.reason = json.value("reason").toString();
    s.model = json.value("model").toString();
    s.voice = json.value("voice").toString();
    return s;
}

bool Session::allowedUrl(const QUrl &url) {
    if (!url.isValid() || !url.userName().isEmpty() || !url.password().isEmpty())
        return false;
    const QString scheme = url.scheme().toLower(), host = url.host().toLower();
    if (!testHost.isEmpty() && scheme == testScheme && host == testHost && url.port() == testPort)
        return true;
    return scheme == QLatin1String("wss") && host == QLatin1String("api.x.ai") && (url.port() == -1 || url.port() == 443);
}

std::optional<Session> Session::from(const QJsonObject &json) {
    if (json.value("ok") == QJsonValue(false))
        return std::nullopt;
    QString secret = json.value("client_secret").toString();
    if (secret.isEmpty())
        secret = json.value("client_secret").toObject().value("value").toString();
    const QUrl url(json.value("url").toString());
    if (secret.isEmpty() || !allowedUrl(url))
        return std::nullopt;
    Session s;
    s.clientSecret = secret;
    s.url = url;
    s.voice = json.value("voice").toString();
    s.instructions = json.value("instructions").toString();
    s.auth = json.value("auth").toString();
    return s;
}

bool benignError(const QString &message, const QString &code) {
    return code == QLatin1String("response_cancel_not_active") || message.contains(QLatin1String("no active response"), Qt::CaseInsensitive);
}

Event Event::parse(const QString &raw) {
    Event e;
    const QJsonObject json = QJsonDocument::fromJson(raw.toUtf8()).object();
    const QString type = json.value("type").toString();
    using K = Kind;
    if (type == QLatin1String("session.created"))
        e.kind = K::SessionCreated;
    else if (type == QLatin1String("session.updated"))
        e.kind = K::SessionUpdated;
    else if (type == QLatin1String("conversation.item.input_audio_transcription.delta")
             || type == QLatin1String("conversation.item.input_audio_transcription.updated")) {
        e.kind = K::InputTranscript;
        e.itemId = json.value("item_id").toString();
        e.text = json.contains("delta") ? json.value("delta").toString() : json.value("transcript").toString();
    } else if (type == QLatin1String("conversation.item.input_audio_transcription.completed")) {
        e.kind = K::InputTranscript;
        e.itemId = json.value("item_id").toString();
        e.text = json.value("transcript").toString();
        e.final = true;
    } else if (type == QLatin1String("response.output_audio_transcript.delta") || type == QLatin1String("response.audio_transcript.delta")) {
        e.kind = K::OutputTranscript;
        e.text = json.value("delta").toString();
    } else if (type == QLatin1String("response.output_audio.delta") || type == QLatin1String("response.audio.delta")) {
        e.audio = QByteArray::fromBase64(json.value("delta").toString().toLatin1());
        e.kind = e.audio.isEmpty() ? K::Other : K::Audio;
    } else if (type == QLatin1String("input_audio_buffer.speech_started"))
        e.kind = K::SpeechStarted;
    else if (type == QLatin1String("response.created"))
        e.kind = K::ResponseCreated;
    else if (type == QLatin1String("response.done") || type == QLatin1String("response.cancelled"))
        e.kind = K::ResponseDone;
    else if (type == QLatin1String("response.function_call_arguments.done")) {
        e.callId = json.value("call_id").toString();
        e.name = json.value("name").toString();
        e.arguments = json.value("arguments").toString();
        e.kind = e.callId.isEmpty() ? K::Other : K::FunctionCall;
    } else if (type == QLatin1String("error")) {
        const QJsonObject err = json.value("error").toObject();
        e.text = err.value("message").toString(json.value("message").toString(QStringLiteral("Grok Live error")));
        e.code = err.value("code").toString(err.value("type").toString());
        e.kind = benignError(e.text, e.code) ? K::Other : K::Error;
    }
    return e;
}

QString collapse(const QString &text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).replace(space, QStringLiteral(" ")).trimmed();
}

QString sessionUpdate(const QString &voice, const QString &instructions, bool seeded) {
    QStringList parts;
    for (const QString &p : {instructions, QString::fromUtf8(OneVoiceNote), seeded ? QString::fromUtf8(ChatNote) : QString()})
        if (!p.isEmpty())
            parts << p;
    QJsonObject session{
        {"turn_detection", QJsonObject{{"type", "server_vad"}}},
        {"audio", QJsonObject{{"input", QJsonObject{{"format", QJsonObject{{"type", "audio/pcm"}, {"rate", SampleRate}}}}},
                              {"output", QJsonObject{{"format", QJsonObject{{"type", "audio/pcm"}, {"rate", SampleRate}}}}}}},
        {"tools", QJsonArray{QJsonObject{
                      {"type", "function"}, {"name", ToolName}, {"description", QString::fromUtf8(ToolDescription)},
                      {"parameters", QJsonObject{{"type", "object"},
                                                 {"properties", QJsonObject{{"request", QJsonObject{{"type", "string"},
                                                                                                     {"description", "The full request in the person's words"}}}}},
                                                 {"required", QJsonArray{"request"}}}}}}},
        {"instructions", parts.join(QStringLiteral("\n\n"))}};
    if (!voice.isEmpty())
        session.insert("voice", voice);
    return event({{"type", "session.update"}, {"session", session}});
}

QStringList historyItems(const QJsonArray &history) {
    QStringList out;
    for (const QJsonValue &item : history)
        out << event({{"type", "conversation.item.create"}, {"item", item}});
    return out;
}

QString append(const QByteArray &pcm) {
    return event({{"type", "input_audio_buffer.append"}, {"audio", QString::fromLatin1(pcm.toBase64())}});
}

QString functionOutput(const QString &callId, const QString &answer, const QString &note) {
    const QString words = answer.left(AnswerLimit);
    QJsonObject fields{{"answer", words}};
    const QString n = !note.isEmpty() ? note : (words.isEmpty() ? QString() : QString::fromUtf8(SayResultNote));
    if (!n.isEmpty())
        fields.insert("note", n);
    const QString output = QString::fromUtf8(QJsonDocument(fields).toJson(QJsonDocument::Compact));
    return event({{"type", "conversation.item.create"},
                  {"item", QJsonObject{{"type", "function_call_output"}, {"call_id", callId}, {"output", output}}}});
}

QString agentSays(const QString &text) {
    const QString words = collapse(text).left(AnswerLimit);
    return event({{"type", "conversation.item.create"},
                  {"item", QJsonObject{{"type", "message"}, {"role", "user"},
                                       {"content", QJsonArray{QJsonObject{
                                                       {"type", "input_text"},
                                                       {"text", QStringLiteral("(Not from the person — news from your own work:) %1. Tell the person this briefly, as your own news.").arg(words)}}}}}}});
}

QString responseCreate(const QString &instructions) {
    if (instructions.isEmpty())
        return QStringLiteral("{\"type\":\"response.create\"}");
    return event({{"type", "response.create"}, {"response", QJsonObject{{"instructions", instructions}}}});
}

QString responseCancel() { return QStringLiteral("{\"type\":\"response.cancel\"}"); }
QString responseWithoutTools() { return QStringLiteral("{\"type\":\"response.create\",\"response\":{\"tool_choice\":\"none\"}}"); }

QString request(const QString &arguments) {
    return collapse(QJsonDocument::fromJson(arguments.toUtf8()).object().value("request").toString());
}

QJsonArray history(const QList<std::pair<bool, QString>> &turns, int messages, int chars, int perTurn) {
    QJsonArray out;
    int budget = chars;
    for (auto it = turns.crbegin(); it != turns.crend(); ++it) {
        const QString text = collapse(it->second).left(perTurn);
        if (text.isEmpty())
            continue;
        if (out.size() >= messages || budget - text.size() < 0)
            break;
        budget -= text.size();
        const bool assistant = it->first;
        out.prepend(QJsonObject{{"type", "message"}, {"role", assistant ? "assistant" : "user"},
                                {"content", QJsonArray{QJsonObject{{"type", assistant ? "output_text" : "input_text"}, {"text", text}}}}});
    }
    return out;
}

QString voiceContext(const QString &exchange) {
    const QString note = QString::fromUtf8(SpokenOnlyNote);
    if (exchange.isEmpty())
        return note;
    return note + QLatin1Char('\n') + exchange.right(6000 - note.size() - 1);
}

QList<Calls::Action> Calls::receive(const Event &e) {
    using K = Event::Kind;
    using A = Action::Kind;
    QList<Action> out;
    switch (e.kind) {
    case K::SessionCreated:
    case K::Other:
        break;
    case K::SessionUpdated:
        if (!ready) {
            ready = true;
            out.append(Action(A::Ready));
        }
        break;
    case K::InputTranscript: {
        const QString before = heardItems.value(e.itemId);
        QString piece;
        if (e.final) {
            piece = e.text.startsWith(before) ? e.text.mid(before.size()) : (before.isEmpty() ? e.text : QString());
            heardItems.remove(e.itemId);
        } else {
            piece = e.text;
            heardItems.insert(e.itemId, before + e.text);
        }
        if (piece.trimmed().isEmpty())
            break;
        personSpoke = true;
        Action heard(A::Heard, piece);
        heard.final = e.final;
        out.append(heard);
        break;
    }
    case K::OutputTranscript:
        if (!e.text.isEmpty())
            out.append({A::Said, e.text});
        break;
    case K::Audio:
        out.append({A::Play, {}, {}, e.audio});
        break;
    case K::SpeechStarted:
        personSpoke = true;
        out.append(Action(A::Flush)); // barge-in: the voice stops at once, here and at xAI
        if (responseInFlight)
            out.append({A::Send, responseCancel()});
        break;
    case K::ResponseCreated:
        responseInFlight = true;
        break;
    case K::ResponseDone:
        responseInFlight = false;
        break;
    case K::FunctionCall:
        if (e.name != ToolName) {
            out.append({A::Send, functionOutput(e.callId, {}, QStringLiteral("No such tool."))});
            out.append({A::Send, responseCreate()});
            break;
        }
        // Nothing reaches the bot before the person has said a word.
        if (!personSpoke) {
            out.append({A::Send, functionOutput(e.callId, {}, QString::fromUtf8(NobodyAskedNote))});
            out.append({A::Send, responseWithoutTools()});
            break;
        }
        for (const QString &old : std::as_const(open))
            out.append({A::Send, functionOutput(old, {}, QString::fromUtf8(ReplacedNote))});
        open = {e.callId};
        out.append({A::AskAgent, request(e.arguments), e.callId});
        break;
    case K::Error:
        out.append({A::Error, e.text});
        break;
    }
    return out;
}

QList<Calls::Action> Calls::answer(const QString &callId, const QString &text) {
    using A = Action::Kind;
    if (!callId.isEmpty() && open.contains(callId)) {
        open.removeAll(callId);
        return {{A::Send, functionOutput(callId, text)}, {A::Send, responseCreate()}};
    }
    if (collapse(text).isEmpty())
        return {};
    return {{A::Send, agentSays(text)}, {A::Send, responseCreate()}};
}

QList<Calls::Action> Calls::noWords(const QString &callId) {
    using A = Action::Kind;
    if (!open.contains(callId))
        return {};
    open.removeAll(callId);
    return {{A::Send, functionOutput(callId, {}, QString::fromUtf8(NoWordsNote))}, {A::Send, responseCreate()}};
}

QList<Calls::Action> Calls::notSent(const QString &callId) {
    using A = Action::Kind;
    if (!open.contains(callId))
        return {};
    open.removeAll(callId);
    return {{A::Send, functionOutput(callId, {}, QString::fromUtf8(NotSentNote))}, {A::Send, responseCreate()}};
}

} // namespace Grok

// ---- The session

struct GrokVoice::Audio {
    QAudioSource *source = nullptr;
    QIODevice *in = nullptr;
    QAudioSink *sink = nullptr;
    QIODevice *out = nullptr;
};

GrokVoice::GrokVoice(QObject *parent) : QObject(parent), d(new Audio) {
    m_playClock.start();
    m_openWait.setSingleShot(true);
    m_openWait.setInterval(15000);
    connect(&m_openWait, &QTimer::timeout, this, [this] {
        if (!m_calls.ready) {
            close();
            emit failed(tr("Grok Live didn’t answer."));
        }
    });
    m_setupWait.setSingleShot(true);
    m_setupWait.setInterval(5000);
    connect(&m_setupWait, &QTimer::timeout, this, [this] {
        if (!m_calls.ready) {
            close();
            emit failed(tr("Grok Live didn’t confirm the voice setup."));
        }
    });
    m_speechTail.setSingleShot(true);
    connect(&m_speechTail, &QTimer::timeout, this, [this] {
        if (m_speaking && !speaking()) {
            m_speaking = false;
            emit speakingChanged(false);
        } else if (speaking()) {
            m_speechTail.start(std::max(50, int(m_queuedMs - m_playClock.elapsed()) + 300));
        }
    });
}

GrokVoice::~GrokVoice() {
    close();
    delete d;
}

void GrokVoice::open(const Grok::Session &session, const QJsonArray &seed) {
    m_session = session;
    m_seed = seed;
    m_closing = false;
    m_calls = {};
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &raw) {
        const Grok::Event e = Grok::Event::parse(raw);
        if (e.kind == Grok::Event::Kind::SessionCreated) {
            m_openWait.stop();
            send(Grok::sessionUpdate(m_session.voice, m_session.instructions, !m_seed.isEmpty()));
            for (const QString &item : Grok::historyItems(m_seed))
                send(item);
            m_setupWait.start();
            return;
        }
        if (e.kind == Grok::Event::Kind::Error && !m_calls.ready) {
            close();
            emit failed(e.text);
            return;
        }
        run(m_calls.receive(e));
    });
    connect(m_socket, &QWebSocket::disconnected, this, [this] {
        if (m_closing)
            return;
        const bool wasReady = m_calls.ready;
        const QString reason = m_socket ? m_socket->closeReason() : QString();
        close();
        if (wasReady)
            emit closed(reason.isEmpty() ? tr("Grok Live closed the conversation.") : reason);
        else
            emit failed(reason.isEmpty() ? tr("Grok Live didn’t answer.") : reason);
    });
    QNetworkRequest request(session.url);
    request.setRawHeader("Sec-WebSocket-Protocol", QStringLiteral("xai-client-secret.%1").arg(session.clientSecret).toUtf8());
    m_openWait.start();
    m_socket->open(request);
}

void GrokVoice::run(const QList<Grok::Calls::Action> &actions) {
    using A = Grok::Calls::Action::Kind;
    for (const auto &a : actions) {
        switch (a.kind) {
        case A::Send:
            send(a.text);
            break;
        case A::Play:
            play(a.audio);
            break;
        case A::Flush:
            flush();
            break;
        case A::Ready:
            m_setupWait.stop();
            startAudio();
            emit ready();
            break;
        case A::Heard:
            emit heard(a.text, a.final);
            break;
        case A::Said:
            emit said(a.text);
            break;
        case A::AskAgent:
            emit askAgent(a.callId, a.text);
            break;
        case A::Error:
            emit problem(a.text);
            break;
        }
    }
}

void GrokVoice::send(const QString &event) {
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
        m_socket->sendTextMessage(event);
}

void GrokVoice::answer(const QString &callId, const QString &text) { run(m_calls.answer(callId, text)); }
void GrokVoice::noWords(const QString &callId) { run(m_calls.noWords(callId)); }
void GrokVoice::notSent(const QString &callId) { run(m_calls.notSent(callId)); }

void GrokVoice::setMuted(bool muted) {
    m_muted = muted;
    m_mic.clear();
}

void GrokVoice::sendNow() {
    send(Grok::responseCreate(QStringLiteral("Answer the person now.")));
}

void GrokVoice::interrupt() {
    flush();
    send(Grok::responseCancel());
}

bool GrokVoice::speaking() const {
    return m_playClock.elapsed() < m_queuedMs + 300;
}

void GrokVoice::feedMicrophone(const QByteArray &pcm) {
    if (m_muted || !m_calls.ready)
        return; // none while muted, none before xAI confirmed the setup
    m_mic.append(pcm);
    if (!pcm.isEmpty()) {
        const double lvl = std::min(1.0, std::sqrt([&] {
            double sum = 0;
            const auto *s = reinterpret_cast<const qint16 *>(pcm.constData());
            const qsizetype n = pcm.size() / 2;
            for (qsizetype i = 0; i < n; ++i)
                sum += (s[i] / 32768.0) * (s[i] / 32768.0);
            return n ? sum / double(n) : 0.0;
        }()) * 128 / 42);
        emit level(lvl);
    }
    // Pieces of about 100 ms: 2,400 samples.
    while (m_mic.size() >= 4800) {
        send(Grok::append(m_mic.left(4800)));
        m_mic.remove(0, 4800);
    }
}

void GrokVoice::play(const QByteArray &pcm) {
    const double ms = pcm.size() / 2.0 / Grok::SampleRate * 1000;
    m_queuedMs = std::max(m_queuedMs, double(m_playClock.elapsed())) + ms;
    if (!m_silent && d->out)
        d->out->write(pcm);
    if (!m_speaking) {
        m_speaking = true;
        emit speakingChanged(true);
    }
    m_speechTail.start(std::max(50, int(m_queuedMs - m_playClock.elapsed()) + 300));
}

void GrokVoice::flush() {
    m_queuedMs = 0;
    if (d->sink) {
        d->sink->reset();
        d->out = d->sink->start();
    }
    if (m_speaking) {
        m_speaking = false;
        emit speakingChanged(false);
    }
}

void GrokVoice::startAudio() {
    if (m_silent || d->source)
        return;
    QAudioFormat format;
    format.setSampleRate(Grok::SampleRate);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    const QAudioDevice input = QMediaDevices::defaultAudioInput();
    if (!input.isNull() && input.isFormatSupported(format)) {
        d->source = new QAudioSource(input, format, this);
        d->in = d->source->start();
        if (d->in)
            connect(d->in, &QIODevice::readyRead, this, [this] {
                if (d->in)
                    feedMicrophone(d->in->readAll());
            });
    }
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (!output.isNull() && output.isFormatSupported(format)) {
        d->sink = new QAudioSink(output, format, this);
        d->sink->setBufferSize(Grok::SampleRate * 2 * 2);
        d->out = d->sink->start();
    }
}

void GrokVoice::stopAudio() {
    if (d->source) {
        d->source->stop();
        d->source->deleteLater();
        d->source = nullptr;
        d->in = nullptr;
    }
    if (d->sink) {
        d->sink->stop();
        d->sink->deleteLater();
        d->sink = nullptr;
        d->out = nullptr;
    }
}

void GrokVoice::close() {
    m_closing = true;
    m_openWait.stop();
    m_setupWait.stop();
    m_speechTail.stop();
    stopAudio();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    if (m_speaking) {
        m_speaking = false;
        emit speakingChanged(false);
    }
}

// ---- Talk with Grok Live

GrokTalk::GrokTalk(QObject *parent) : QObject(parent) {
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
        emit changed();
    });
}

void GrokTalk::begin(const Grok::Session &session, const QJsonArray &seed, const Talk::Config &config, bool turnRunning) {
    stopVoice();
    m_config = config;
    m_ready = m_muted = m_speaking = m_replied = false;
    m_turn = turnRunning;
    m_turnSeen = false;
    m_call.clear();
    m_utterance.clear();
    m_heard.clear();
    m_record.clear();
    m_level = 0;
    m_voice = m_factory ? m_factory(this) : new GrokVoice(this);
    m_clock.start();
    m_quiet.start();
    connect(m_voice, &GrokVoice::ready, this, [this] {
        m_ready = true;
        m_quiet.restart();
        m_ticker.start();
        emit changed();
    });
    connect(m_voice, &GrokVoice::failed, this, [this](const QString &reason) {
        flushRecord();
        stopVoice();
        emit fellBack(reason);
    });
    connect(m_voice, &GrokVoice::closed, this, [this](const QString &reason) {
        flushRecord();
        stopVoice();
        emit fellBack(reason);
    });
    connect(m_voice, &GrokVoice::heard, this, &GrokTalk::heard);
    connect(m_voice, &GrokVoice::said, this, [this](const QString &text) {
        if (!m_heard.isEmpty() && m_heard.last().first)
            m_heard.last().second += text;
        else
            m_heard.append({true, text});
        VoiceRecord::add(m_record, false, text);
        touch();
    });
    connect(m_voice, &GrokVoice::askAgent, this, [this](const QString &callId, const QString &request) {
        QStringList people;
        for (const auto &[voice, words] : std::as_const(m_heard))
            if (!voice)
                people << words;
        const QString asked = request.isEmpty() ? Grok::collapse(people.join(QLatin1Char(' '))) : request;
        const QString context = Grok::voiceContext(exchange());
        m_heard.clear();
        m_utterance.clear();
        if (asked.isEmpty() || !m_hooks.submit || !m_hooks.submit(asked, context)) {
            m_voice->notSent(callId);
            return;
        }
        m_call = callId;
        m_replied = false;
        m_turnSeen = m_turn;
        touch();
    });
    connect(m_voice, &GrokVoice::speakingChanged, this, [this](bool speaking) {
        m_speaking = speaking;
        touch();
    });
    connect(m_voice, &GrokVoice::level, this, [this](double level) { m_level = level; });
    m_voice->open(session, seed);
    emit changed();
}

void GrokTalk::stopVoice() {
    m_ticker.stop();
    if (m_voice) {
        GrokVoice *voice = m_voice;
        m_voice = nullptr;
        voice->disconnect(this);
        voice->close();
        voice->deleteLater();
    }
    m_ready = m_speaking = false;
}

void GrokTalk::flushRecord() {
    if (const auto message = VoiceRecord::message(m_record, elapsedSeconds(), m_config.stopPhrases))
        emit recorded(*message);
    m_record.clear();
}

void GrokTalk::touch() {
    m_quiet.restart();
    emit changed();
}

void GrokTalk::heard(const QString &text, bool final) {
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

QString GrokTalk::exchange() const {
    QStringList lines;
    for (const auto &[voice, words] : m_heard) {
        const QString clean = Grok::collapse(words);
        if (!clean.isEmpty())
            lines << (voice ? QStringLiteral("Voice assistant: ") : QStringLiteral("User: ")) + clean;
    }
    return lines.join(QLatin1Char('\n'));
}

double GrokTalk::elapsedSeconds() const {
    return m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0;
}

Talk::DockView GrokTalk::view(const QString &name) const {
    using S = Talk::Status;
    S status = S::Idle;
    if (m_ready)
        status = m_speaking ? S::Speaking : (!m_call.isEmpty() || m_turn) ? S::Thinking : S::Listening;
    const double quiet = m_quiet.isValid() ? m_quiet.elapsed() / 1000.0 : 0;
    const Talk::Silence silence = status == S::Listening && quiet >= 30 / m_scale ? Talk::Silence::Still : Talk::Silence::Ok;
    Talk::DockView v = Talk::view(status, m_muted && m_ready, false, false, silence, m_ready, name);
    if (!m_ready) {
        v.title = tr("Starting…");
        v.hint = tr("Connecting to Grok Live.");
    }
    return v;
}

void GrokTalk::turnRunning(bool running) {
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

void GrokTalk::reply(const QString &speech) {
    if (!m_voice || !m_ready)
        return;
    if (!m_call.isEmpty()) {
        m_replied = true;
        m_voice->answer(m_call, speech);
        m_call.clear();
    } else {
        m_voice->answer({}, speech); // news the person didn't ask for this moment
    }
    touch();
}

void GrokTalk::mute() {
    if (!m_voice)
        return;
    m_muted = !m_muted;
    m_voice->setMuted(m_muted);
    touch();
}

void GrokTalk::pressCenter() {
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

void GrokTalk::end() {
    if (!m_voice)
        return;
    flushRecord();
    stopVoice();
    emit finished(Talk::End{});
}
