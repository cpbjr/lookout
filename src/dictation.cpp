// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "dictation.h"

#include <QDir>
#include <QFile>
#include <QJsonValue>
#include <QUuid>

#include <cmath>

Dictation::Dictation(QObject *parent) : QObject(parent) {
    m_clock.start();
    // The clock moves four times a second (spec 3x-talk, §8).
    m_ticker.setInterval(250);
    connect(&m_ticker, &QTimer::timeout, this, [this] {
        if (m_phase != QLatin1String("recording"))
            return;
        const double s = seconds();
        if (!m_warned && s >= warnAt(m_limit))
            m_warned = true;
        emit tick();
        if (s >= m_limit)
            done(); // at the limit it stops and transcribes by itself
    });
}

Dictation::~Dictation() {
    if (!m_path.isEmpty())
        QFile::remove(m_path);
}

void Dictation::setEngine(Memo::Engine *engine) {
    if (m_engine)
        m_engine->disconnect(this);
    m_engine = engine;
    if (!engine)
        return;
    connect(engine, &Memo::Engine::started, this, [this] {
        if (m_phase != QLatin1String("starting"))
            return;
        m_startedAt = nowMs();
        m_warned = false;
        setPhase(QStringLiteral("recording"));
        m_ticker.start();
    });
    connect(engine, &Memo::Engine::failed, this, [this](const QString &code, const QString &message) {
        if (m_phase != QLatin1String("starting") && m_phase != QLatin1String("recording"))
            return;
        end();
        QString why = message;
        if (code == QLatin1String("permission"))
            why = tr("Let Lookout use the microphone in your system's sound settings to dictate.");
        else if (code == QLatin1String("no-microphone"))
            why = tr("No microphone is connected.");
        else if (why.isEmpty())
            why = tr("The microphone didn’t start. Try again.");
        emit problem(QStringLiteral("error"), tr("Voice Recording Failed"), why, code == QLatin1String("permission") ? QString() : code);
    });
    connect(engine, &Memo::Engine::level, this, [this](double level) {
        if (m_phase == QLatin1String("recording")) {
            m_level = level;
            emit tick();
        }
    });
    connect(engine, &Memo::Engine::stopped, this, [this](bool ok, const QString &error) {
        if (m_phase == QLatin1String("idle")) {
            if (!m_discard.isEmpty())
                QFile::remove(std::exchange(m_discard, QString())); // cancelled: nothing is kept
            return;
        }
        if (m_phase != QLatin1String("transcribing")) {
            // Stopped by the engine itself (the device went away): what was recorded is transcribed.
            m_stoppedAt = nowMs();
            m_ticker.stop();
            setPhase(QStringLiteral("transcribing"));
        }
        if (!ok || !QFile::exists(m_path)) {
            end();
            emit problem(QStringLiteral("error"), tr("Voice Recording Failed"),
                         error.isEmpty() ? tr("The recording couldn’t be saved on this computer.") : error, {});
            return;
        }
        if (!m_transcribe) {
            end();
            return;
        }
        const int serial = m_serial;
        const QString chat = m_chat;
        m_transcribe(m_path, [this, serial, chat](const QString &words, const QString &failure) {
            if (serial != m_serial)
                return;
            end();
            if (!failure.isEmpty()) {
                emit problem(QStringLiteral("error"), tr("Voice Transcription Failed"), failure, {});
                return;
            }
            const QString text = words.trimmed();
            if (text.isEmpty()) {
                emit problem(QStringLiteral("warning"), tr("No Speech Detected"), tr("Try recording again."), {});
                return;
            }
            emit heard(chat, text);
        });
    });
}

double Dictation::clampLimit(const QJsonValue &seconds) {
    double n = seconds.toDouble(-1);
    if (seconds.isString())
        n = seconds.toString().toDouble();
    if (!(n > 0) && !seconds.isDouble())
        return 120;
    if (std::isnan(n))
        return 120;
    return std::max(1.0, std::min(std::trunc(n), 600.0));
}

void Dictation::setLimit(const QJsonValue &seconds) {
    m_limit = clampLimit(seconds);
}

double Dictation::seconds() const {
    if (m_phase == QLatin1String("recording"))
        return std::max(0.0, nowMs() - m_startedAt) / 1000.0;
    if (m_phase == QLatin1String("transcribing") && m_stoppedAt >= 0)
        return std::max(0.0, m_stoppedAt - m_startedAt) / 1000.0;
    return 0;
}

bool Dictation::nearLimit() const {
    return m_phase == QLatin1String("recording") && seconds() >= warnAt(m_limit);
}

QVariantList Dictation::bars() const {
    static const double weights[] = {0.5, 0.78, 1, 0.78, 0.5};
    QVariantList out;
    const double level = m_phase == QLatin1String("recording") ? m_level : 0;
    for (double w : weights)
        out << std::max(0.12, std::min(1.0, level * w));
    return out;
}

void Dictation::start(const QString &chat) {
    if (active() || !m_engine)
        return;
    ++m_serial;
    m_chat = chat;
    QDir().mkpath(m_dir);
    m_path = QDir(m_dir).filePath(QStringLiteral("dictation-") + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".m4a"));
    m_stoppedAt = -1;
    m_level = 0;
    setPhase(QStringLiteral("starting"));
    emit lease(true);
    emit recordingStarts();
    m_engine->start(m_path, m_limit);
}

void Dictation::done() {
    if (m_phase == QLatin1String("starting")) {
        cancel(); // nothing was recorded yet
        return;
    }
    if (m_phase != QLatin1String("recording"))
        return;
    m_stoppedAt = nowMs();
    m_ticker.stop();
    setPhase(QStringLiteral("transcribing"));
    if (m_engine)
        m_engine->stop();
}

void Dictation::cancel() {
    if (m_phase != QLatin1String("starting") && m_phase != QLatin1String("recording"))
        return; // once the words are being fetched the microphone is done, and they still come
    const bool recording = m_engine && (m_phase == QLatin1String("recording") || m_phase == QLatin1String("starting"));
    m_discard = m_path;
    end();
    if (recording)
        m_engine->stop();
}

void Dictation::leave(const QString &chat) {
    if (chat != m_chat)
        cancel();
}

void Dictation::end() {
    ++m_serial;
    m_ticker.stop();
    if (!m_path.isEmpty()) {
        QFile::remove(m_path);
        m_path.clear();
    }
    const bool was = active();
    m_phase = QStringLiteral("idle");
    m_level = 0;
    if (was) {
        emit lease(false);
        emit changed();
        emit tick();
    }
}

void Dictation::setPhase(const QString &phase) {
    if (phase == m_phase)
        return;
    m_phase = phase;
    emit changed();
    emit tick();
}
