// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "voicepage.h"

#include "gatewayclient.h"

#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrlQuery>

VoicePage::VoicePage(QObject *parent) : QObject(parent) {
    // A change is saved a moment after the last one, so a typed name isn't a save per letter.
    m_patchTimer.setSingleShot(true);
    m_patchTimer.setInterval(500);
    connect(&m_patchTimer, &QTimer::timeout, this, &VoicePage::flush);
}

QJsonValue VoicePage::valueAt(const QJsonObject &config, const QString &key) {
    const QStringList parts = key.split(QLatin1Char('.'));
    QJsonValue at = config;
    for (const QString &part : parts) {
        if (!at.isObject())
            return QJsonValue(QJsonValue::Undefined);
        at = at.toObject().value(part);
    }
    return at;
}

void VoicePage::insertAt(QJsonObject &config, const QString &key, const QJsonValue &value) {
    const qsizetype dot = key.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        config.insert(key, value);
        return;
    }
    const QString head = key.left(dot);
    QJsonObject inner = config.value(head).toObject();
    insertAt(inner, key.mid(dot + 1), value);
    config.insert(head, inner);
}

bool VoicePage::hidden(const QString &key) {
    static const QRegularExpression words(QStringLiteral("wake|stop_word"), QRegularExpression::CaseInsensitiveOption);
    return key.contains(words) || key == QLatin1String("voice.client_direct") || key == QLatin1String("voice.voice_chat_mode")
           || key.startsWith(QLatin1String("voice.gpt_live"));
}

void VoicePage::load(const QString &profile) {
    if (!m_client)
        return;
    const int generation = ++m_generation;
    m_profile = profile;
    m_loaded = false;
    m_error.clear();
    m_saveError.clear();
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->get(QStringLiteral("/api/config"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200) {
            const QString detail = answer.value("detail").toString();
            m_error = status == 0 ? tr("Your gateway didn't answer.") : detail.isEmpty() ? tr("HTTP %1").arg(status) : detail;
            emit changed();
            return;
        }
        m_config = QJsonObject{{"stt", answer.value("stt")}, {"tts", answer.value("tts")}, {"voice", answer.value("voice")}};
        m_loaded = true;
        emit changed();
    });
}

QVariantMap VoicePage::field(const QString &key, const QString &label, const QString &kind, const QString &description,
                             const QList<QPair<QString, QString>> &options) const {
    QJsonValue value = valueAt(m_config, key);
    if (m_patch.contains(key.section(QLatin1Char('.'), 0, 0)) && !valueAt(m_patch, key).isUndefined())
        value = valueAt(m_patch, key);
    QVariantList choices;
    bool known = false;
    for (const auto &[v, l] : options) {
        choices << QVariantMap{{"value", v}, {"label", l}};
        known = known || v == value.toString();
    }
    // A value the list doesn't know is shown and kept, never replaced.
    if (kind == QLatin1String("choice") && !known && value.isString() && !value.toString().isEmpty())
        choices.prepend(QVariantMap{{"value", value.toString()}, {"label", value.toString()}});
    QVariant shown = value.toVariant();
    if (kind == QLatin1String("switch")) {
        const bool on = value.isBool() ? value.toBool() : value.toString().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
        shown = key == QLatin1String("stt.enabled") && value.isUndefined() ? true : on;
    }
    return {{"key", key}, {"label", label}, {"kind", kind}, {"value", shown}, {"description", description}, {"options", choices}};
}

QVariantList VoicePage::transcription() const {
    if (!m_loaded)
        return {};
    QVariantList out;
    out << field("stt.enabled", tr("Speech to Text"), "switch", tr("Turns voice messages and dictation into text."));
    out << field("stt.provider", tr("Speech to Text Provider"), "choice", {},
                 {{"local", tr("Local (Your Computer)")}, {"groq", "Groq"}, {"openai", "OpenAI"}, {"mistral", "Mistral"},
                  {"xai", "xAI"}, {"elevenlabs", "ElevenLabs"}});
    const QString provider = field("stt.provider", {}, "text").value("value").toString();
    if (provider == QLatin1String("local") || provider.isEmpty()) {
        out << field("stt.local.model", tr("Local Transcription Model"), "choice", {},
                     {{"tiny", "tiny"}, {"base", "base"}, {"small", "small"}, {"medium", "medium"}, {"large-v3", "large-v3"}});
        out << field("stt.local.language", tr("Transcription Language"), "text");
    } else if (provider == QLatin1String("openai")) {
        out << field("stt.openai.model", tr("OpenAI STT Model"), "choice", {},
                     {{"whisper-1", "whisper-1"}, {"gpt-4o-mini-transcribe", "gpt-4o-mini-transcribe"},
                      {"gpt-4o-transcribe", "gpt-4o-transcribe"}, {"gpt-transcribe", "gpt-transcribe"}});
    } else if (provider == QLatin1String("groq")) {
        out << field("stt.groq.model", tr("Groq STT Model"), "text");
    } else if (provider == QLatin1String("mistral")) {
        out << field("stt.mistral.model", tr("Mistral STT Model"), "choice", {},
                     {{"voxtral-mini-latest", "voxtral-mini-latest"}, {"voxtral-mini-2602", "voxtral-mini-2602"}});
    } else if (provider == QLatin1String("elevenlabs")) {
        out << field("stt.elevenlabs.model_id", tr("ElevenLabs STT Model"), "choice", {}, {{"scribe_v2", "scribe_v2"}, {"scribe_v1", "scribe_v1"}});
        out << field("stt.elevenlabs.language_code", tr("ElevenLabs Language"), "text",
                     tr("Optional ISO-639-3 language code. Blank lets ElevenLabs auto-detect."));
        out << field("stt.elevenlabs.tag_audio_events", tr("Tag Audio Events"), "switch");
        out << field("stt.elevenlabs.diarize", tr("Speaker Diarization"), "switch");
    }
    out << field("stt.streaming", tr("Live Transcription"), "switch",
                 tr("Writes your words as you record a memo or dictate, when the provider can. A provider that runs on the gateway's own computer can't."));
    out << field("stt.echo_transcripts", tr("Echo Transcripts"), "switch", tr("Post the transcript of each voice message back to the chat."));
    QVariantMap max = field("voice.max_recording_seconds", tr("Max Dictation Length"), "number",
                            tr("Dictation stops and transcribes after this many seconds (up to 600)."));
    max.insert("min", 1);
    max.insert("max", 600);
    if (!max.value("value").isValid() || max.value("value").isNull())
        max.insert("value", 120);
    out << max;
    return out;
}

QVariantList VoicePage::speech() const {
    if (!m_loaded)
        return {};
    QVariantList out;
    QList<QPair<QString, QString>> providers{{"edge", tr("Microsoft Edge")}, {"elevenlabs", "ElevenLabs"}, {"openai", "OpenAI"},
                                             {"xai", "xAI"}, {"minimax", "MiniMax"}, {"mistral", "Mistral"}, {"gemini", tr("Google Gemini")},
                                             {"neutts", "NeuTTS"}, {"kittentts", "KittenTTS"}, {"piper", "Piper"}};
    if (valueAt(m_config, "tts.deepinfra").isObject() || valueAt(m_config, "tts.provider").toString() == QLatin1String("deepinfra"))
        providers << QPair<QString, QString>{"deepinfra", "DeepInfra"};
    out << field("tts.provider", tr("Text to Speech Provider"), "choice", {}, providers);
    const QString provider = field("tts.provider", {}, "text").value("value").toString();
    const auto add = [&](const char *forProvider, const char *key, const QString &label, const QString &description = {}) {
        if (provider == QLatin1String(forProvider))
            out << field(QLatin1String(key), label, QStringLiteral("text"), description);
    };
    add("edge", "tts.edge.voice", tr("Edge Voice"));
    add("openai", "tts.openai.model", tr("OpenAI TTS Model"));
    add("openai", "tts.openai.voice", tr("OpenAI Voice"));
    add("elevenlabs", "tts.elevenlabs.voice_id", tr("ElevenLabs Voice"));
    add("elevenlabs", "tts.elevenlabs.model_id", tr("ElevenLabs Model"));
    add("xai", "tts.xai.voice_id", tr("xAI (Grok) Voice"));
    add("xai", "tts.xai.language", tr("xAI Language"));
    add("minimax", "tts.minimax.model", tr("MiniMax TTS Model"));
    add("minimax", "tts.minimax.voice_id", tr("MiniMax Voice"));
    add("mistral", "tts.mistral.model", tr("Mistral TTS Model"));
    add("mistral", "tts.mistral.voice_id", tr("Mistral Voice"));
    add("gemini", "tts.gemini.model", tr("Gemini TTS Model"));
    add("gemini", "tts.gemini.voice", tr("Gemini Voice"));
    add("neutts", "tts.neutts.model", tr("NeuTTS Model"));
    add("neutts", "tts.neutts.device", tr("NeuTTS Device"), tr("Local inference device for NeuTTS."));
    add("kittentts", "tts.kittentts.model", tr("KittenTTS Model"));
    add("kittentts", "tts.kittentts.voice", tr("KittenTTS Voice"));
    add("piper", "tts.piper.voice", tr("Piper Voice"));
    add("deepinfra", "tts.deepinfra.model", tr("DeepInfra TTS Model"));
    add("deepinfra", "tts.deepinfra.voice", tr("DeepInfra Voice"));
    return out;
}

QVariantMap VoicePage::messagingReplies() const {
    if (!m_loaded)
        return {};
    return field("voice.auto_tts", tr("Voice Replies on Messaging Apps"), "switch",
                 tr("Messaging apps (Telegram, Discord…) answer voice messages with a spoken reply. To hear replies in Lookout, turn on Read Replies Aloud above."));
}

void VoicePage::set(const QString &key, const QVariant &value) {
    if (hidden(key) || !m_loaded)
        return;
    QJsonValue v = QJsonValue::fromVariant(value);
    if (key == QLatin1String("voice.max_recording_seconds")) {
        const int n = std::clamp(int(value.toDouble()), 1, 600);
        v = n;
    }
    if (valueAt(m_config, key) == v && valueAt(m_patch, key).isUndefined())
        return;
    insertAt(m_patch, key, v);
    m_saveError.clear();
    m_patchTimer.start();
    emit changed();
}

void VoicePage::retry() {
    if (m_failed.isEmpty())
        return;
    for (auto it = m_failed.begin(); it != m_failed.end(); ++it) {
        QJsonObject merged = m_patch.value(it.key()).toObject();
        const QJsonObject failed = it.value().toObject();
        for (auto f = failed.begin(); f != failed.end(); ++f)
            if (!merged.contains(f.key()))
                merged.insert(f.key(), f.value());
        m_patch.insert(it.key(), it->isObject() ? QJsonValue(merged) : it.value());
    }
    m_failed = {};
    m_saveError.clear();
    flush();
}

void VoicePage::flush() {
    if (m_patch.isEmpty() || !m_client || m_saving)
        return;
    const QJsonObject patch = std::exchange(m_patch, {});
    const int generation = m_generation;
    m_saving = true;
    emit changed();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client->send("PUT", QStringLiteral("/api/config"), query, QJsonObject{{"config", patch}},
                   [this, patch, generation](int status, const QByteArray &body) {
        m_saving = false;
        if (generation != m_generation) {
            emit changed();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            m_failed = patch;
            const QString detail = answer.value("detail").toString();
            m_saveError = status == 0 ? tr("Your gateway didn't answer, so the change wasn't saved.")
                                      : detail.isEmpty() ? tr("Your gateway didn't save the change (HTTP %1).").arg(status) : detail;
            emit changed();
            return;
        }
        // What was saved is what the page now shows.
        const std::function<void(QJsonObject &, const QJsonObject &)> merge = [&](QJsonObject &into, const QJsonObject &from) {
            for (auto it = from.begin(); it != from.end(); ++it) {
                if (it->isObject() && into.value(it.key()).isObject()) {
                    QJsonObject inner = into.value(it.key()).toObject();
                    merge(inner, it->toObject());
                    into.insert(it.key(), inner);
                } else {
                    into.insert(it.key(), it.value());
                }
            }
        };
        merge(m_config, patch);
        emit changed();
        emit saved();
        if (!m_patch.isEmpty())
            flush();
    });
}
