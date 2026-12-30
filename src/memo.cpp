// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "memo.h"

#include <QAudioBuffer>
#include <QAudioDecoder>
#include <QAudioDevice>
#include <QAudioInput>
#include <QAudioOutput>
#include <QAudioSource>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QMediaPlayer>
#include <QMediaRecorder>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>
#include <cmath>

#include "gatewayclient.h"

namespace Memo {

// ------------------------------------------------------------------------- words

bool isMemoPath(const QString &path) {
    static const QRegularExpression audio(QStringLiteral("\\.(?:m4a|mp3|wav|aac|ogg|opus|flac|aiff|caf)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression drive(QStringLiteral("^[A-Za-z]:[\\\\/]"));
    if (path.isEmpty() || path.contains(QLatin1Char('"')) || path.contains(QLatin1Char('\r')) || path.contains(QLatin1Char('\n'))
        || !audio.match(path).hasMatch())
        return false;
    if (path.startsWith(QLatin1Char('/')))
        return !path.contains(QLatin1Char('\\'));
    return drive.match(path).hasMatch();
}

std::optional<Parsed> parse(const QString &text) {
    if (!text.contains(QLatin1String("MEDIA:\"")))
        return std::nullopt;
    static const QRegularExpression directive(QStringLiteral("^\\s*MEDIA:\"([^\"\\r\\n]+)\"[ \\t]*(?:\\r?\\n|$)"));
    const auto m = directive.match(text);
    if (!m.hasMatch() || !isMemoPath(m.captured(1)))
        return std::nullopt;
    Parsed p;
    p.path = m.captured(1);
    static const QRegularExpression recorded(QStringLiteral("^voice-memo(?:-\\d+)?\\.[a-z0-9]+$"), QRegularExpression::CaseInsensitiveOption);
    p.recorded = recorded.match(QFileInfo(p.path).fileName()).hasMatch();
    QString rest = text.mid(m.capturedEnd());
    // Blank lines after the directive.
    while (!rest.isEmpty()) {
        const qsizetype newline = rest.indexOf(QLatin1Char('\n'));
        if (newline < 0 || !rest.left(newline).trimmed().isEmpty())
            break;
        rest = rest.mid(newline + 1);
    }
    p.state = QStringLiteral("pending");
    static const QRegularExpression line(QStringLiteral("^Voice memo transcript: ([^\\r\\n]*)"));
    if (const auto t = line.match(rest); t.hasMatch()) {
        const QString said = t.captured(1).trimmed();
        if (said == QLatin1String(Off))
            p.state = QStringLiteral("off");
        else if (said == QLatin1String(Failed))
            p.state = QStringLiteral("failed");
        else if (!said.isEmpty()) {
            p.state = QStringLiteral("text");
            p.transcript = said;
        }
        rest = rest.mid(t.capturedEnd());
    }
    p.rest = rest.trimmed();
    return p;
}

QString reference(const QString &path, const QString &said, const QString &state) {
    QString words;
    if (state == QLatin1String("off"))
        words = QLatin1String(Off);
    else if (state == QLatin1String("failed"))
        words = QLatin1String(Failed);
    else
        words = said.trimmed().isEmpty() ? QLatin1String(NoSpeech) : said.trimmed();
    return QStringLiteral("MEDIA:\"%1\"\n\nVoice memo transcript: %2").arg(path, words);
}

QString prompt(const QString &ref, const QString &typed) {
    QStringList parts;
    for (const QString &p : {ref, typed.trimmed()})
        if (!p.isEmpty())
            parts << p;
    return parts.join(QStringLiteral("\n\n"));
}

QString optimistic(const QString &localPath, const QString &typed) {
    return prompt(QStringLiteral("MEDIA:\"%1\"").arg(localPath), typed);
}

bool transcriptMissing(const QString &ref) {
    return ref.endsWith(QStringLiteral("Voice memo transcript: ") + QLatin1String(Off))
        || ref.endsWith(QStringLiteral("Voice memo transcript: ") + QLatin1String(Failed));
}

QString sentence(const QString &text) {
    QString out = text.trimmed();
    while (out.endsWith(QLatin1Char('.')))
        out.chop(1);
    return out.isEmpty() ? out : out + QLatin1Char('.');
}

QString length(double seconds) {
    const int whole = std::isfinite(seconds) ? qMax(0, int(std::floor(seconds))) : 0;
    return QStringLiteral("%1:%2").arg(whole / 60).arg(whole % 60, 2, 10, QLatin1Char('0'));
}

QString total(double seconds) {
    return length(std::isfinite(seconds) ? std::round(seconds) : 0);
}

QList<double> peaks(const QList<double> &samples, int count) {
    QList<double> out;
    if (samples.isEmpty() || count <= 0) {
        for (int i = 0; i < qMax(0, count); ++i)
            out << 0;
        return out;
    }
    const qsizetype n = samples.size();
    for (int bar = 0; bar < count; ++bar) {
        const qsizetype start = qsizetype(bar) * n / count;
        const qsizetype end = qMax(start + 1, qsizetype(bar + 1) * n / count);
        double top = 0;
        for (qsizetype i = qMin(start, n - 1); i < qMin(end, n); ++i)
            top = qMax(top, samples.at(i));
        out << std::round(top * 1000) / 1000;
    }
    return out;
}

QList<double> bars(const QList<double> &source, int count) {
    QList<double> out;
    if (count <= 0)
        return out;
    if (source.isEmpty()) {
        for (int i = 0; i < count; ++i)
            out << 0.18;
        return out;
    }
    QList<double> raw;
    const qsizetype n = source.size();
    for (int bar = 0; bar < count; ++bar) {
        const qsizetype start = qsizetype(bar) * n / count;
        const qsizetype end = qMax(start + 1, qsizetype(bar + 1) * n / count);
        double top = 0;
        for (qsizetype i = qMin(start, n - 1); i < qMin(end, n); ++i)
            top = qMax(top, source.at(i));
        raw << top;
    }
    QList<double> sorted = raw;
    std::sort(sorted.begin(), sorted.end());
    const double loud = sorted.last();
    const double quiet = loud - sorted.first() < 1e-9 ? 0 : 0.8 * sorted.at(qsizetype(std::floor(0.1 * double(sorted.size() - 1))));
    for (double v : raw) {
        const double h = loud - quiet > 1e-9 ? std::pow(qBound(0.0, (v - quiet) / (loud - quiet), 1.0), 0.75) : (loud > 0 ? 1 : 0);
        out << qBound(0.12, h, 1.0);
    }
    return out;
}

double limitSeconds(qint64 limitBytes) {
    return qMin(600.0, std::floor(double(limitBytes) * 0.95 / 6000));
}

// ------------------------------------------------------------------------- the gesture

double cancelLine(double width) {
    return -qMin(120.0, qMax(1.0, width) * 0.35);
}

namespace {
bool moved(const Gesture &s) {
    return std::sqrt(s.dx * s.dx + s.dy * s.dy) >= TapSlop;
}
} // namespace

Step reduce(const Gesture &state, const Input &in, bool sendOnRelease) {
    const auto end = [&](const QString &action, Gesture s) {
        s.phase = QStringLiteral("ending");
        s.ending = action;
        s.cancelArmed = false;
        s.confirmingDelete = false;
        return Step{s, {QStringLiteral("end:") + action}};
    };
    const auto lock = [&](Gesture s) {
        s.phase = QStringLiteral("locked");
        s.cancelArmed = false;
        s.lockNear = false;
        return Step{s, {QStringLiteral("haptic:lock"), QStringLiteral("focus-status")}};
    };
    const Step unchanged{state, {}};
    const QString &k = in.kind;
    Gesture s = state;
    if (k == u"reset")
        return {Gesture{}, {}};
    if (k == u"down" || k == u"a11y-open") {
        if (state.phase != u"idle")
            return unchanged;
        Gesture g;
        g.phase = QStringLiteral("pressing");
        g.downAt = in.at;
        g.width = in.width;
        g.released = k == u"a11y-open";
        return {g, {QStringLiteral("begin")}};
    }
    if (k == u"move") {
        if (state.phase != u"pressing" && state.phase != u"holding")
            return unchanged;
        const bool armed = in.dx <= cancelLine(state.width);
        s.dx = in.dx, s.dy = in.dy, s.cancelArmed = armed, s.lockNear = in.dy <= LockNearDY;
        if (state.phase == u"holding" && in.dy <= LockDY && !armed)
            return lock(s);
        if (armed && !state.cancelArmed && state.phase == u"holding")
            return {s, {QStringLiteral("haptic:cancel-armed")}};
        return {s, {}};
    }
    if (k == u"up") {
        if (state.phase == u"pressing") {
            s.released = true;
            return {s, {}};
        }
        if (state.phase != u"holding")
            return unchanged;
        if (state.cancelArmed)
            return end(QStringLiteral("cancel"), s);
        // A short or unsure touch never sends and never loses audio: it records hands-free.
        if (in.at - (state.startedAt >= 0 ? state.startedAt : state.downAt) < HoldSendMs) {
            s.tapLocked = !moved(state);
            return lock(s);
        }
        return end(sendOnRelease ? QStringLiteral("send") : QStringLiteral("review"), s);
    }
    if (k == u"pointer-cancel") {
        if (state.phase == u"pressing") {
            s.canceled = true;
            return {s, {}};
        }
        if (state.phase == u"holding")
            return end(QStringLiteral("draft"), s);
        return unchanged;
    }
    if (k == u"started") {
        if (state.phase != u"pressing")
            return unchanged;
        s.startedAt = in.at;
        if (state.canceled || (state.released && state.cancelArmed))
            return end(QStringLiteral("cancel"), s);
        if (state.released) {
            s.tapLocked = !moved(state);
            return lock(s);
        }
        if (state.dy <= LockDY && !state.cancelArmed)
            return lock(s);
        s.phase = QStringLiteral("holding");
        return {s, {QStringLiteral("haptic:recording")}};
    }
    if (k == u"begin-failed") {
        if (state.phase != u"pressing")
            return unchanged;
        if (in.code == u"permission-pending")
            return {Gesture{}, {in.granted == 1 ? QStringLiteral("tip:now-hold") : QStringLiteral("failed:permission-denied")}};
        if (in.code == u"busy" || in.code == u"canceled")
            return {Gesture{}, {}};
        return {Gesture{}, {QStringLiteral("failed:") + in.code}};
    }
    if (k == u"tick") {
        if (!state.recording())
            return unchanged;
        s.seconds = in.seconds;
        return {s, {}};
    }
    if (k == u"stop")
        return state.phase == u"locked" ? end(QStringLiteral("review"), s) : unchanged;
    if (k == u"send") {
        if (state.phase == u"locked")
            return end(QStringLiteral("send"), s);
        if (state.phase == u"review")
            return {Gesture{}, {QStringLiteral("send-reviewed")}};
        return unchanged;
    }
    if (k == u"delete" || k == u"delete-confirmed") {
        if (state.phase != u"locked" && state.phase != u"review")
            return unchanged;
        if (k == u"delete-confirmed" && !state.confirmingDelete)
            return unchanged;
        if (k == u"delete" && state.seconds >= DeleteConfirmSeconds) {
            s.confirmingDelete = true;
            return {s, {QStringLiteral("confirm-delete")}};
        }
        return state.phase == u"locked" ? end(QStringLiteral("cancel"), s) : Step{Gesture{}, {QStringLiteral("discard-reviewed")}};
    }
    if (k == u"delete-kept") {
        s.confirmingDelete = false;
        return {s, {}};
    }
    if (k == u"limit") {
        if (in.seconds >= 0)
            s.seconds = in.seconds;
        // At the limit the recording has stopped: a held memo follows the release rule, a locked one goes to review.
        if (state.phase == u"holding")
            return end(state.cancelArmed ? QStringLiteral("cancel") : sendOnRelease ? QStringLiteral("send") : QStringLiteral("review"), s);
        if (state.phase == u"locked")
            return end(QStringLiteral("review"), s);
        return unchanged;
    }
    if (k == u"native-stopped")
        return state.recording() || state.phase == u"pressing" ? Step{Gesture{}, {}} : unchanged;
    if (k == u"leave") {
        if (state.phase == u"pressing") {
            s.canceled = true;
            return {s, {}};
        }
        if (state.recording())
            return end(QStringLiteral("draft"), s);
        if (state.phase == u"review")
            return {Gesture{}, {QStringLiteral("draft-reviewed")}};
        return unchanged;
    }
    if (k == u"ended") {
        if (state.phase != u"ending")
            return unchanged;
        if (in.action == u"review") {
            s.phase = QStringLiteral("review");
            s.ending.clear();
            if (in.seconds >= 0)
                s.seconds = in.seconds;
            return {s, {}};
        }
        return {Gesture{}, {}};
    }
    return unchanged;
}

// ------------------------------------------------------------------------- the microphone

struct QtEngine::Parts {
    QMediaCaptureSession session;
    QAudioInput input;
    QMediaRecorder recorder;
    std::unique_ptr<QAudioSource> meter;
    QIODevice *meterDevice = nullptr;
    QAudioFormat meterFormat;
    QString path;
    bool started = false;
    bool stopping = false;
};

QtEngine::QtEngine(QObject *parent) : Engine(parent) {}

QtEngine::~QtEngine() {
    if (!m_parts)
        return;
    if (m_parts->meter)
        m_parts->meter->stop();
    m_parts->recorder.stop();
}

void QtEngine::start(const QString &path, double limitSeconds) {
    Q_UNUSED(limitSeconds);
    if (!m_parts) {
        m_parts = std::make_unique<Parts>();
        Parts *p = m_parts.get();
        p->session.setAudioInput(&p->input);
        p->session.setRecorder(&p->recorder);
        connect(&p->recorder, &QMediaRecorder::recorderStateChanged, this, [this, p](QMediaRecorder::RecorderState state) {
            if (state == QMediaRecorder::RecordingState && !p->started) {
                p->started = true;
                emit started();
            } else if (state == QMediaRecorder::StoppedState && p->stopping) {
                p->stopping = false;
                p->started = false;
                const QFileInfo info(p->path);
                const bool ok = info.exists() && info.size() > 0;
                emit stopped(ok, ok ? QString() : tr("the recording is empty"));
            }
        });
        connect(&p->recorder, &QMediaRecorder::errorOccurred, this, [this, p](QMediaRecorder::Error, const QString &message) {
            if (!p->started) {
                emit failed(QStringLiteral("start-failed"), message);
            } else {
                p->started = false;
                p->stopping = false;
                emit stopped(false, message);
            }
        });
    }
    Parts *p = m_parts.get();
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        emit failed(QStringLiteral("no-microphone"), tr("No microphone is connected."));
        return;
    }
    p->path = path;
    p->started = false;
    p->stopping = false;
    p->input.setDevice(device);
    QMediaFormat format(QMediaFormat::Mpeg4Audio);
    format.setAudioCodec(QMediaFormat::AudioCodec::AAC);
    p->recorder.setMediaFormat(format);
    p->recorder.setAudioChannelCount(1);
    p->recorder.setAudioSampleRate(24000);
    p->recorder.setAudioBitRate(48000);
    p->recorder.setEncodingMode(QMediaRecorder::ConstantBitRateEncoding);
    p->recorder.setOutputLocation(QUrl::fromLocalFile(path));
    p->recorder.record();
    // The level, read beside the recording.
    QAudioFormat meter;
    meter.setSampleRate(16000);
    meter.setChannelCount(1);
    meter.setSampleFormat(QAudioFormat::Int16);
    p->meterFormat = meter;
    p->meter = std::make_unique<QAudioSource>(device, meter);
    p->meterDevice = p->meter->start();
    if (p->meterDevice)
        connect(p->meterDevice, &QIODevice::readyRead, this, [this, p] {
            const QByteArray data = p->meterDevice->readAll();
            const auto *samples = reinterpret_cast<const qint16 *>(data.constData());
            const qsizetype n = data.size() / 2;
            if (n == 0)
                return;
            double sum = 0;
            for (qsizetype i = 0; i < n; ++i)
                sum += double(samples[i]) * samples[i];
            const double rms = std::sqrt(sum / double(n)) / 32768.0;
            const double db = rms > 0 ? 20 * std::log10(rms) : -100;
            emit level(qBound(0.0, (db + 50) / 50, 1.0));
        });
}

void QtEngine::stop() {
    if (!m_parts) {
        emit stopped(false, tr("the microphone did not start recording"));
        return;
    }
    Parts *p = m_parts.get();
    if (p->meter) {
        p->meter->stop();
        p->meter.reset();
        p->meterDevice = nullptr;
    }
    if (!p->started) {
        p->recorder.stop();
        emit stopped(false, tr("the microphone did not start recording"));
        return;
    }
    p->stopping = true;
    p->recorder.stop();
}

} // namespace Memo

// ------------------------------------------------------------------------- the recorder

MemoRecorder::MemoRecorder(QObject *parent) : QObject(parent) {
    m_clock.start();
    m_ticker.setInterval(1000 / 15);
    connect(&m_ticker, &QTimer::timeout, this, [this] {
        if (!m_state.recording() && m_state.phase != u"pressing")
            return;
        if (m_state.startedAt < 0)
            return;
        const double elapsed = (nowMs() - m_state.startedAt) / 1000.0;
        // One sample per 100 ms of the take, the loudest moment in it.
        while (m_lastSample + 0.1 <= elapsed && m_samples.size() < 6000) {
            m_samples << m_windowMax;
            m_recent << m_windowMax;
            while (m_recent.size() > 80)
                m_recent.removeFirst();
            m_windowMax = 0;
            m_lastSample += 0.1;
        }
        if (elapsed >= m_limit) {
            if (m_engine)
                m_engine->stop();
            dispatch({QStringLiteral("limit"), 0, 0, 0, 0, m_limit});
            return;
        }
        dispatch({QStringLiteral("tick"), 0, 0, 0, 0, qMin(m_limit, elapsed)});
        emit tick();
    });
}

MemoRecorder::~MemoRecorder() = default;

void MemoRecorder::setEngine(Memo::Engine *engine) {
    if (m_engine)
        m_engine->disconnect(this);
    m_engine = engine;
    if (!engine)
        return;
    connect(engine, &Memo::Engine::started, this, [this] {
        m_samples.clear();
        m_recent.clear();
        m_lastSample = 0;
        m_windowMax = 0;
        dispatch({QStringLiteral("started"), nowMs()});
        m_ticker.start();
    });
    connect(engine, &Memo::Engine::failed, this, [this](const QString &code, const QString &message) {
        Memo::Input in{QStringLiteral("begin-failed")};
        in.code = code;
        in.message = message;
        dispatch(in);
        if (code != u"busy" && code != u"canceled" && code != u"permission-pending")
            showNotice(QStringLiteral("error"), tr("Couldn’t Record"),
                       message.isEmpty() ? tr("The microphone didn’t start. Try again.") : Memo::sentence(message));
    });
    connect(engine, &Memo::Engine::level, this, [this](double level) {
        m_level = level;
        m_windowMax = qMax(m_windowMax, level);
    });
}

void MemoRecorder::setDirectory(const QString &dir) {
    m_dir = dir;
    QDir().mkpath(dir);
    loadDrafts();
    emit changed();
}

void MemoRecorder::setChat(const QString &chat) {
    if (chat == m_chat)
        return;
    // A take left behind becomes a draft in its own chat.
    if (m_state.phase != u"idle")
        leave();
    m_chat = chat;
    m_notice.clear();
    emit changed();
}

void MemoRecorder::setSaved(const QJsonObject &saved) {
    m_saved = saved;
    emit changed();
}

void MemoRecorder::setSendOnRelease(bool on) {
    if (on == sendOnRelease())
        return;
    m_saved.insert("sendOnRelease", on);
    emit settingsChanged();
    emit changed();
}

QString MemoRecorder::newPath() const {
    const QString folder = m_dir + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QDir().mkpath(folder);
    return folder + QStringLiteral("/voice-memo.m4a");
}

void MemoRecorder::down(double width) {
    dispatch({QStringLiteral("down"), nowMs(), width});
}

void MemoRecorder::open() {
    dispatch({QStringLiteral("a11y-open"), nowMs()});
}

void MemoRecorder::move(double dx, double dy) {
    Memo::Input in{QStringLiteral("move")};
    in.dx = dx;
    in.dy = dy;
    dispatch(in);
}

void MemoRecorder::up() {
    dispatch({QStringLiteral("up"), nowMs()});
}

void MemoRecorder::pointerCancel() {
    dispatch({QStringLiteral("pointer-cancel"), nowMs()});
}

void MemoRecorder::stop() {
    dispatch({QStringLiteral("stop")});
}

void MemoRecorder::send() {
    dispatch({QStringLiteral("send")});
}

void MemoRecorder::remove() {
    dispatch({QStringLiteral("delete")});
}

void MemoRecorder::confirmDelete(bool yes) {
    dispatch({yes ? QStringLiteral("delete-confirmed") : QStringLiteral("delete-kept")});
}

void MemoRecorder::leave() {
    dispatch({QStringLiteral("leave")});
}

void MemoRecorder::dispatch(const Memo::Input &input) {
    const Memo::Step step = Memo::reduce(m_state, input, sendOnRelease());
    const bool phaseChanged = step.state.phase != m_state.phase;
    const bool armedChanged = step.state.cancelArmed != m_state.cancelArmed || step.state.lockNear != m_state.lockNear
                              || step.state.dx != m_state.dx || step.state.dy != m_state.dy
                              || step.state.confirmingDelete != m_state.confirmingDelete;
    m_state = step.state;
    for (const QString &effect : step.effects)
        run(effect);
    if (phaseChanged || armedChanged)
        emit changed();
}

void MemoRecorder::run(const QString &effect) {
    if (effect == u"begin") {
        ++m_generation;
        emit recordingStarts();
        m_take = m_chat;
        m_takePath = newPath();
        emit takeBegins(m_takePath);
        m_limit = Memo::limitSeconds();
        m_notice.clear();
        m_tip.clear();
        if (!m_engine) {
            dispatch({QStringLiteral("begin-failed"), 0, 0, 0, 0, -1, QStringLiteral("start-failed")});
            return;
        }
        m_engine->start(m_takePath, m_limit);
        return;
    }
    if (effect.startsWith(QLatin1String("end:"))) {
        finish(effect.mid(4));
        return;
    }
    if (effect == u"send-reviewed" && m_review) {
        const File file = *m_review;
        m_review.reset();
        deliver(file, m_take, true);
        emit changed();
        return;
    }
    if (effect == u"discard-reviewed" && m_review) {
        QDir(QFileInfo(m_review->path).absolutePath()).removeRecursively();
        m_review.reset();
        emit changed();
        return;
    }
    if (effect == u"draft-reviewed" && m_review) {
        const File file = *m_review;
        m_review.reset();
        addDraft(m_take, file);
        return;
    }
    if (effect == u"tip:now-hold") {
        m_tip = {{"title", tr("Now Hold to Record")}, {"message", tr("Hold the mic and talk, then let go to send.")}};
        emit changed();
        return;
    }
    if (effect.startsWith(QLatin1String("failed:"))) {
        const QString code = effect.mid(7);
        if (code == u"permission-denied")
            showNotice(QStringLiteral("warning"), tr("Microphone Access Is Off"),
                       tr("Let Lookout use the microphone in your system's sound settings to record voice memos."));
        return;
    }
}

void MemoRecorder::finish(const QString &action) {
    m_ticker.stop();
    const QString path = m_takePath;
    emit takeEnds(path, action == u"cancel");
    const QString chat = m_take;
    const double seconds = m_state.seconds;
    const QList<double> samples = m_samples;
    const int generation = m_generation;
    if (!m_engine) {
        dispatch({QStringLiteral("ended"), 0, 0, 0, 0, -1, {}, -1, {}, action});
        return;
    }
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_engine, &Memo::Engine::stopped, this, [this, conn, path, chat, seconds, samples, action, generation](bool ok, const QString &error) {
        disconnect(*conn);
        if (generation != m_generation)
            return;
        if (action == u"cancel") {
            QDir(QFileInfo(path).absolutePath()).removeRecursively();
            dispatch({QStringLiteral("ended"), 0, 0, 0, 0, -1, {}, -1, {}, action});
            return;
        }
        if (!ok) {
            QDir(QFileInfo(path).absolutePath()).removeRecursively();
            dispatch({QStringLiteral("ended"), 0, 0, 0, 0, -1, {}, -1, {}, QStringLiteral("cancel")});
            showNotice(QStringLiteral("error"), tr("Couldn’t Save the Memo"),
                       error.isEmpty() ? tr("The recording couldn’t be saved on this computer.") : Memo::sentence(error));
            return;
        }
        File file{path, std::round(seconds * 100) / 100, Memo::peaks(samples, 48)};
        if (action == u"review") {
            m_review = file;
            dispatch({QStringLiteral("ended"), 0, 0, 0, 0, file.seconds, {}, -1, {}, action});
            emit changed();
            return;
        }
        dispatch({QStringLiteral("ended"), 0, 0, 0, 0, -1, {}, -1, {}, action});
        if (action == u"send")
            deliver(file, chat, true);
        else
            addDraft(chat, file);
    });
    m_engine->stop();
}

void MemoRecorder::deliver(const File &file, const QString &chat, bool) {
    // Sent only into the chat it was recorded in, while that chat is the one in the window.
    if (chat == m_chat && m_sender && m_sender(file, chat, QString()))
        return;
    addDraft(chat, file);
    showNotice(QStringLiteral("warning"), tr("Memo Saved as a Draft"),
               tr("It didn’t send. It’s waiting in the message field of your chat with %1.").arg(m_botName));
}

void MemoRecorder::addDraft(const QString &chat, const File &file, const QString &text) {
    m_drafts[chat].prepend({file, text});
    saveDrafts();
    emit changed();
}

bool MemoRecorder::sendDraft(const QString &typed) {
    if (!hasDraft() || !m_sender)
        return false;
    const auto draft = m_drafts[m_chat].takeFirst();
    if (m_drafts[m_chat].isEmpty())
        m_drafts.remove(m_chat);
    saveDrafts();
    emit changed();
    if (!m_sender(draft.first, m_chat, typed)) {
        addDraft(m_chat, draft.first, typed);
        return false;
    }
    return true;
}

void MemoRecorder::removeDraft() {
    if (!hasDraft())
        return;
    const auto draft = m_drafts[m_chat].takeFirst();
    if (m_drafts[m_chat].isEmpty())
        m_drafts.remove(m_chat);
    QDir(QFileInfo(draft.first.path).absolutePath()).removeRecursively();
    saveDrafts();
    emit changed();
}

QString MemoRecorder::draftLabel() const {
    return hasDraft() ? tr("Voice Memo %1").arg(Memo::total(m_drafts.value(m_chat).first().first.seconds)) : QString();
}

QVariantList MemoRecorder::levels() const {
    QVariantList out;
    for (double v : m_recent)
        out << v;
    return out;
}

QVariantList MemoRecorder::reviewPeaks() const {
    QVariantList out;
    if (m_review)
        for (double v : m_review->peaks)
            out << v;
    return out;
}

void MemoRecorder::showNotice(const QString &tone, const QString &title, const QString &message, const QString &detail,
                              const QString &action) {
    m_notice = {{"tone", tone}, {"title", title}, {"message", message}, {"detail", detail}, {"action", action}};
    emit changed();
}

void MemoRecorder::closeNotice() {
    m_notice.clear();
    emit changed();
}

void MemoRecorder::closeTip() {
    m_tip.clear();
    emit changed();
}

void MemoRecorder::copyNotice() {
    if (QClipboard *clip = QGuiApplication::clipboard())
        clip->setText(QStringList{m_notice.value("title").toString(), m_notice.value("message").toString(),
                                  m_notice.value("detail").toString()}.join(QLatin1Char('\n')).trimmed());
}

void MemoRecorder::loadDrafts() {
    m_drafts.clear();
    QFile f(m_dir + QStringLiteral("/drafts.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = all.begin(); it != all.end(); ++it)
        for (const QJsonValue &v : it.value().toArray()) {
            const QJsonObject o = v.toObject();
            File file{o.value("path").toString(), o.value("seconds").toDouble(), {}};
            for (const QJsonValue &p : o.value("peaks").toArray())
                file.peaks << p.toDouble();
            if (QFileInfo::exists(file.path))
                m_drafts[it.key()].append({file, o.value("text").toString()});
        }
}

void MemoRecorder::saveDrafts() {
    if (m_dir.isEmpty())
        return;
    QJsonObject all;
    for (auto it = m_drafts.cbegin(); it != m_drafts.cend(); ++it) {
        QJsonArray list;
        for (const auto &d : it.value()) {
            QJsonArray peaks;
            for (double p : d.first.peaks)
                peaks << p;
            list << QJsonObject{{"path", d.first.path}, {"seconds", d.first.seconds}, {"peaks", peaks}, {"text", d.second}};
        }
        if (!list.isEmpty())
            all.insert(it.key(), list);
    }
    QSaveFile f(m_dir + QStringLiteral("/drafts.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
        QFile::setPermissions(f.fileName(), QFile::ReadOwner | QFile::WriteOwner);
    }
}

// ------------------------------------------------------------------------- the player

MemoPlayer::MemoPlayer(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {
    m_progress.setInterval(50);
    connect(&m_progress, &QTimer::timeout, this, [this] {
        if (m_silent && m_playing && duration() > 0 && position() >= duration()) {
            m_playing = false;
            m_fakePosition = 0;
            m_progress.stop();
            emit changed();
        }
        emit progress();
    });
}

MemoPlayer::~MemoPlayer() = default;

void MemoPlayer::setDirectory(const QString &dir) {
    m_dir = dir;
    QDir().mkpath(dir + QStringLiteral("/cache"));
    m_shapes.clear();
    QFile f(dir + QStringLiteral("/shapes.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
        for (auto it = all.begin(); it != all.end(); ++it)
            m_shapes.insert(it.key(), it.value().toObject());
    }
    ++m_shapesVersion;
    emit shapesChanged();
}

void MemoPlayer::setSpeed(double speed) {
    if (speed != 1 && speed != 1.5 && speed != 2)
        speed = 1;
    m_speed = speed;
    if (m_player)
        m_player->setPlaybackRate(speed);
    emit changed();
}

QString MemoPlayer::speedLabel() const {
    return m_speed == 1.5 ? QStringLiteral("1.5×") : m_speed == 2 ? QStringLiteral("2×") : QStringLiteral("1×");
}

void MemoPlayer::cycleSpeed() {
    const double next = m_speed == 1 ? 1.5 : m_speed == 1.5 ? 2 : 1;
    if (m_silent && m_playing) {
        m_fakePosition = position();
        m_fakeClock.restart();
    }
    setSpeed(next);
    emit speedChanged(next);
}

QString MemoPlayer::localFor(const QString &path) const {
    if (QFileInfo::exists(path) && (m_dir.isEmpty() || path.startsWith(QFileInfo(m_dir).absolutePath())))
        return path;
    if (const QString aliased = m_local.value(path); !aliased.isEmpty() && QFileInfo::exists(aliased))
        return aliased;
    const QString cached = cachePath(path);
    return QFileInfo::exists(cached) ? cached : QString();
}

QString MemoPlayer::cachePath(const QString &path) const {
    const QString ext = QFileInfo(path).suffix().isEmpty() ? QStringLiteral("m4a") : QFileInfo(path).suffix();
    return m_dir + QStringLiteral("/cache/") + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex())
        + QLatin1Char('.') + ext;
}

void MemoPlayer::alias(const QString &gatewayPath, const QString &localPath) {
    m_local.insert(gatewayPath, localPath);
    if (m_shapes.contains(localPath) && !m_shapes.contains(gatewayPath)) {
        m_shapes.insert(gatewayPath, m_shapes.value(localPath));
        saveShapes();
    }
    ++m_shapesVersion;
    emit shapesChanged();
}

void MemoPlayer::rememberShape(const QString &path, const QList<double> &peaks, double seconds) {
    QJsonArray list;
    for (double p : peaks)
        list << p;
    m_shapes.insert(path, QJsonObject{{"peaks", list}, {"seconds", seconds}, {"at", double(QDateTime::currentSecsSinceEpoch())}});
    // The newest 64.
    while (m_shapes.size() > 64) {
        auto oldest = m_shapes.begin();
        for (auto it = m_shapes.begin(); it != m_shapes.end(); ++it)
            if (it.value().value("at").toDouble() < oldest.value().value("at").toDouble())
                oldest = it;
        m_shapes.erase(oldest);
    }
    saveShapes();
    ++m_shapesVersion;
    emit shapesChanged();
}

void MemoPlayer::saveShapes() {
    if (m_dir.isEmpty())
        return;
    QJsonObject all;
    for (auto it = m_shapes.cbegin(); it != m_shapes.cend(); ++it)
        all.insert(it.key(), it.value());
    QSaveFile f(m_dir + QStringLiteral("/shapes.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QVariantList MemoPlayer::peaksFor(const QString &path) {
    QVariantList out;
    for (const QJsonValue &v : m_shapes.value(path).value("peaks").toArray())
        out << v.toDouble();
    if (out.isEmpty() && !m_measuring.contains(path) && !m_failed.contains(path)) {
        // Not known yet: the file is fetched and its shape read, once.
        if (const QString file = localFor(path); !file.isEmpty())
            measure(path, file);
        else if (m_client)
            fetch(path, [this, path](const QString &file) {
                if (!file.isEmpty())
                    measure(path, file);
            });
    }
    return out;
}

double MemoPlayer::secondsFor(const QString &path) const {
    return m_shapes.value(path).value("seconds").toDouble();
}

QVariantList MemoPlayer::barsFor(const QString &path, int count) {
    QList<double> source;
    for (const QVariant &v : peaksFor(path))
        source << v.toDouble();
    QVariantList out;
    for (double b : Memo::bars(source, count))
        out << b;
    return out;
}

QString MemoPlayer::timeFor(const QString &path) const {
    const double total = path == m_current && duration() > 0 ? duration() : secondsFor(path);
    if (total <= 0)
        return QStringLiteral("–:––");
    if (path == m_current && (m_playing || position() > 0))
        return Memo::length(qMax(0.0, total - position()));
    return Memo::total(total);
}

double MemoPlayer::position() const {
    if (m_silent)
        return m_fakePosition + (m_playing ? m_fakeClock.elapsed() / 1000.0 * m_speed : 0);
    return m_player ? m_player->position() / 1000.0 : 0;
}

double MemoPlayer::duration() const {
    if (m_silent || !m_player || m_player->duration() <= 0)
        return secondsFor(m_current);
    return m_player->duration() / 1000.0;
}

void MemoPlayer::toggle(const QString &path) {
    if (path == m_current && m_playing)
        pause();
    else
        play(path);
}

void MemoPlayer::play(const QString &path, double fraction) {
    if (path.isEmpty())
        return;
    const int generation = ++m_generation;
    if (path != m_current) {
        stop();
        m_current = path;
    }
    m_failed.remove(path);
    const QString file = localFor(path);
    if (!file.isEmpty()) {
        start(file, fraction);
        return;
    }
    m_loading = true;
    emit changed();
    fetch(path, [this, generation, fraction, path](const QString &got) {
        if (generation != m_generation)
            return;
        m_loading = false;
        if (got.isEmpty()) {
            m_failed.insert(path);
            emit changed();
            return;
        }
        start(got, fraction);
    });
}

void MemoPlayer::start(const QString &file, double fraction) {
    if (m_silent) {
        if (fraction >= 0)
            m_fakePosition = fraction * secondsFor(m_current);
        m_fakeClock.restart();
        m_playing = true;
        m_progress.start();
        emit changed();
        return;
    }
    if (!m_player) {
        m_player = new QMediaPlayer(this);
        m_output = new QAudioOutput(this);
        m_player->setAudioOutput(m_output);
        connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia) {
                // Ended: back to the start, not playing.
                m_playing = false;
                m_progress.stop();
                m_player->stop();
                emit changed();
                emit progress();
            } else if (status == QMediaPlayer::InvalidMedia) {
                m_failed.insert(m_current);
                m_playing = false;
                emit changed();
            }
        });
        connect(m_player, &QMediaPlayer::durationChanged, this, &MemoPlayer::progress);
    }
    const QUrl url = QUrl::fromLocalFile(file);
    if (m_player->source() != url)
        m_player->setSource(url);
    m_player->setPlaybackRate(m_speed);
    if (fraction >= 0 && m_player->duration() > 0)
        m_player->setPosition(qint64(fraction * m_player->duration()));
    m_player->play();
    m_playing = true;
    m_progress.start();
    emit changed();
}

void MemoPlayer::pause() {
    if (!m_playing)
        return;
    if (m_silent) {
        m_fakePosition = position();
    } else if (m_player) {
        m_player->pause();
    }
    m_playing = false;
    m_progress.stop();
    emit changed();
}

void MemoPlayer::stop() {
    ++m_generation;
    if (m_player)
        m_player->stop();
    m_fakePosition = 0;
    m_playing = false;
    m_loading = false;
    m_progress.stop();
    emit changed();
    emit progress();
}

void MemoPlayer::seek(const QString &path, double fraction) {
    fraction = qBound(0.0, fraction, 1.0);
    if (path != m_current || (!m_playing && position() <= 0)) {
        play(path, fraction);
        return;
    }
    if (m_silent) {
        m_fakePosition = fraction * duration();
        m_fakeClock.restart();
    } else if (m_player && m_player->duration() > 0) {
        m_player->setPosition(qint64(fraction * m_player->duration()));
    }
    emit progress();
}

void MemoPlayer::retry(const QString &path) {
    m_failed.remove(path);
    play(path);
}

void MemoPlayer::fetch(const QString &path, std::function<void(const QString &file)> then) {
    if (!m_client || m_dir.isEmpty()) {
        then({});
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("path"), path);
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString target = cachePath(path);
    m_client->download(QStringLiteral("/api/fs/download"), query, 32ll * 1024 * 1024, [target, then](int status, const QByteArray &body) {
        if (status != 200 || body.isEmpty()) {
            then({});
            return;
        }
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
            then({});
            return;
        }
        then(target);
    });
}

void MemoPlayer::measure(const QString &path, const QString &file) {
    if (m_measuring.contains(path))
        return;
    m_measuring.insert(path);
    auto *decoder = new QAudioDecoder(this);
    auto peaks = std::make_shared<QList<double>>();
    auto frames = std::make_shared<qint64>(0);
    auto rate = std::make_shared<int>(0);
    decoder->setSource(QUrl::fromLocalFile(file));
    connect(decoder, &QAudioDecoder::bufferReady, this, [decoder, peaks, frames, rate] {
        const QAudioBuffer buffer = decoder->read();
        if (!buffer.isValid())
            return;
        *rate = buffer.format().sampleRate();
        *frames += buffer.frameCount();
        // The loudest sample of each buffer, normalised later.
        double top = 0;
        const QAudioFormat format = buffer.format();
        const int channels = qMax(1, format.channelCount());
        const qsizetype samples = qsizetype(buffer.frameCount()) * channels;
        if (format.sampleFormat() == QAudioFormat::Float) {
            const float *d = buffer.constData<float>();
            for (qsizetype i = 0; i < samples; ++i)
                top = qMax(top, double(std::fabs(d[i])));
        } else if (format.sampleFormat() == QAudioFormat::Int16) {
            const qint16 *d = buffer.constData<qint16>();
            for (qsizetype i = 0; i < samples; ++i)
                top = qMax(top, std::fabs(double(d[i])) / 32768.0);
        } else if (format.sampleFormat() == QAudioFormat::Int32) {
            const qint32 *d = buffer.constData<qint32>();
            for (qsizetype i = 0; i < samples; ++i)
                top = qMax(top, std::fabs(double(d[i])) / 2147483648.0);
        }
        *peaks << top;
    });
    const auto done = [this, decoder, peaks, frames, rate, path](bool ok) {
        m_measuring.remove(path);
        decoder->deleteLater();
        const double seconds = *rate > 0 ? double(*frames) / *rate : 0;
        if (!ok || peaks->isEmpty() || seconds <= 0 || seconds > 660) {
            m_failed.insert(path);
            return;
        }
        QList<double> shape = Memo::peaks(*peaks, 48);
        const double top = *std::max_element(shape.begin(), shape.end());
        if (top > 0)
            for (double &v : shape)
                v = std::round(v / top * 1000) / 1000;
        rememberShape(path, shape, std::round(seconds * 100) / 100);
    };
    connect(decoder, &QAudioDecoder::finished, this, [done] { done(true); });
    connect(decoder, qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), this, [done](QAudioDecoder::Error) { done(false); });
    decoder->start();
}
