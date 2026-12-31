// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "speech.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>
#include <QtEndian>

#include <dlfcn.h>

#include <algorithm>
#include <cstring>

#include "c-api.h"

namespace Speech {

// tr() for the free functions here, in the catalogs like any other.
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Speech)
};

QList<Source> sources() {
    return {
        {QStringLiteral("runtime"),
         QUrl(QStringLiteral("https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.4/sherpa-onnx-v2.0.4-linux-x64-shared.tar.bz2")),
         QByteArrayLiteral("941e4d2617bd6cc7a57c0b5db13d1066cecaf1972c500e885bbfd754d441f4d0"), 45551496,
         QStringLiteral("sherpa-onnx-v2.0.4-linux-x64-shared"), {QStringLiteral("lib")}},
        {QStringLiteral("model"),
         QUrl(QStringLiteral("https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8.tar.bz2")),
         QByteArrayLiteral("32138e576b4f074155bb3c51f3a7c242c741948b5fce2c6e670cfbf43ccd4775"), 482423982,
         QStringLiteral("sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8"), {}},
    };
}

qint64 downloadSize(const QList<Source> &sources) {
    qint64 total = 0;
    for (const Source &s : sources)
        total += s.size;
    return total;
}

bool runsHere(QString *why) {
    const bool runs = QSysInfo::kernelType() == QLatin1String("linux") && QSysInfo::currentCpuArchitecture() == QLatin1String("x86_64");
    if (!runs && why)
        *why = Words::tr("The speech model is built for 64-bit Intel and AMD computers, so your gateway hears your words.");
    return runs;
}

QString defaultRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/speech");
}

QVector<float> floats(const QByteArray &s16le) {
    QVector<float> out(s16le.size() / 2);
    const auto *p = reinterpret_cast<const uchar *>(s16le.constData());
    for (qsizetype i = 0; i < out.size(); ++i)
        out[i] = qFromLittleEndian<qint16>(p + 2 * i) / 32768.0f;
    return out;
}

QVector<float> wavSamples(const QByteArray &wav) {
    if (wav.size() < 12 || !wav.startsWith("RIFF") || wav.mid(8, 4) != "WAVE")
        return {};
    const auto *p = reinterpret_cast<const uchar *>(wav.constData());
    qsizetype at = 12;
    bool pcm16Mono16k = false;
    while (at + 8 <= wav.size()) {
        const QByteArray id = wav.mid(at, 4);
        const qsizetype size = qFromLittleEndian<quint32>(p + at + 4);
        const qsizetype body = at + 8;
        if (id == "fmt " && body + 16 <= wav.size()) {
            pcm16Mono16k = qFromLittleEndian<quint16>(p + body) == 1 && qFromLittleEndian<quint16>(p + body + 2) == 1
                && qFromLittleEndian<quint32>(p + body + 4) == quint32(Rate) && qFromLittleEndian<quint16>(p + body + 14) == 16;
        } else if (id == "data") {
            if (!pcm16Mono16k)
                return {};
            return floats(wav.mid(body, std::min(size, wav.size() - body)));
        }
        at = body + size + (size & 1);
    }
    return {};
}

qsizetype cut(const QVector<float> &samples) {
    const qsizetype n = samples.size();
    const qsizetype lo = 6 * Rate, hi = n - 2 * Rate, width = Rate / 5, step = Rate / 100;
    if (hi - lo < width)
        return std::min<qsizetype>(n, WindowSamples);
    double best = -1;
    qsizetype bestAt = lo;
    for (qsizetype start = lo; start + width <= hi; start += step) {
        double energy = 0;
        for (qsizetype i = start; i < start + width; i += 4)
            energy += double(samples[i]) * samples[i];
        if (best < 0 || energy < best) {
            best = energy;
            bestAt = start;
        }
    }
    return bestAt + width / 2;
}

namespace {
#define LOOKOUT_SHERPA(fn) decltype(&::fn) fn = nullptr;
struct Api {
    LOOKOUT_SHERPA(SherpaOnnxCreateOfflineRecognizer)
    LOOKOUT_SHERPA(SherpaOnnxDestroyOfflineRecognizer)
    LOOKOUT_SHERPA(SherpaOnnxCreateOfflineStream)
    LOOKOUT_SHERPA(SherpaOnnxDestroyOfflineStream)
    LOOKOUT_SHERPA(SherpaOnnxAcceptWaveformOffline)
    LOOKOUT_SHERPA(SherpaOnnxDecodeOfflineStream)
    LOOKOUT_SHERPA(SherpaOnnxGetOfflineStreamResult)
    LOOKOUT_SHERPA(SherpaOnnxDestroyOfflineRecognizerResult)
};
#undef LOOKOUT_SHERPA

class SherpaRecognizer : public Recognizer {
public:
    Api api;
    const SherpaOnnxOfflineRecognizer *recognizer = nullptr;
    ~SherpaRecognizer() override {
        if (recognizer)
            api.SherpaOnnxDestroyOfflineRecognizer(recognizer);
        // The library stays loaded: onnxruntime's threads don't all end with the recognizer.
    }
    QString hear(const QVector<float> &samples, bool *ok) override {
        *ok = false;
        if (!recognizer)
            return {};
        if (samples.isEmpty()) {
            *ok = true;
            return {};
        }
        const SherpaOnnxOfflineStream *stream = api.SherpaOnnxCreateOfflineStream(recognizer);
        if (!stream)
            return {};
        api.SherpaOnnxAcceptWaveformOffline(stream, Rate, samples.constData(), int32_t(samples.size()));
        api.SherpaOnnxDecodeOfflineStream(recognizer, stream);
        const SherpaOnnxOfflineRecognizerResult *result = api.SherpaOnnxGetOfflineStreamResult(stream);
        QString words;
        if (result) {
            words = QString::fromUtf8(result->text ? result->text : "").simplified();
            api.SherpaOnnxDestroyOfflineRecognizerResult(result);
            *ok = true;
        }
        api.SherpaOnnxDestroyOfflineStream(stream);
        return words;
    }
};
} // namespace

std::unique_ptr<Recognizer> sherpa(const QString &root, QString *why) {
    const auto fail = [why](const QString &reason) -> std::unique_ptr<Recognizer> {
        if (why)
            *why = reason;
        return nullptr;
    };
    const QString lib = root + QStringLiteral("/runtime/lib/libsherpa-onnx-c-api.so");
    void *handle = dlopen(QFile::encodeName(lib).constData(), RTLD_NOW | RTLD_LOCAL);
    if (!handle)
        return fail(Words::tr("The speech model's library didn't load: %1").arg(QString::fromLocal8Bit(dlerror())));
    auto r = std::make_unique<SherpaRecognizer>();
    bool all = true;
#define LOOKOUT_RESOLVE(fn) all = (r->api.fn = reinterpret_cast<decltype(&::fn)>(dlsym(handle, #fn))) && all;
    LOOKOUT_RESOLVE(SherpaOnnxCreateOfflineRecognizer)
    LOOKOUT_RESOLVE(SherpaOnnxDestroyOfflineRecognizer)
    LOOKOUT_RESOLVE(SherpaOnnxCreateOfflineStream)
    LOOKOUT_RESOLVE(SherpaOnnxDestroyOfflineStream)
    LOOKOUT_RESOLVE(SherpaOnnxAcceptWaveformOffline)
    LOOKOUT_RESOLVE(SherpaOnnxDecodeOfflineStream)
    LOOKOUT_RESOLVE(SherpaOnnxGetOfflineStreamResult)
    LOOKOUT_RESOLVE(SherpaOnnxDestroyOfflineRecognizerResult)
#undef LOOKOUT_RESOLVE
    if (!all)
        return fail(Words::tr("The speech model's library is missing parts. Remove the model and download it again."));

    const QString model = root + QStringLiteral("/model/");
    const QByteArray encoder = QFile::encodeName(model + QStringLiteral("encoder.int8.onnx"));
    const QByteArray decoder = QFile::encodeName(model + QStringLiteral("decoder.int8.onnx"));
    const QByteArray joiner = QFile::encodeName(model + QStringLiteral("joiner.int8.onnx"));
    const QByteArray tokens = QFile::encodeName(model + QStringLiteral("tokens.txt"));
    for (const QByteArray &file : {encoder, decoder, joiner, tokens})
        if (!QFile::exists(QFile::decodeName(file)))
            return fail(Words::tr("The speech model's files are missing. Remove the model and download it again."));
    SherpaOnnxOfflineRecognizerConfig config;
    std::memset(&config, 0, sizeof config);
    config.feat_config.sample_rate = Rate;
    config.feat_config.feature_dim = 80;
    config.model_config.transducer.encoder = encoder.constData();
    config.model_config.transducer.decoder = decoder.constData();
    config.model_config.transducer.joiner = joiner.constData();
    config.model_config.tokens = tokens.constData();
    config.model_config.num_threads = std::clamp(QThread::idealThreadCount() / 2, 1, 4);
    config.model_config.provider = "cpu";
    config.model_config.model_type = "nemo_transducer";
    config.decoding_method = "greedy_search";
    r->recognizer = r->api.SherpaOnnxCreateOfflineRecognizer(&config);
    if (!r->recognizer)
        return fail(Words::tr("The speech model didn't load. Remove it and download it again."));
    return r;
}

} // namespace Speech

SpeechModel::SpeechModel(QObject *parent)
    : QObject(parent), m_root(Speech::defaultRoot()), m_sources(Speech::sources()), m_factory(&Speech::sherpa),
      m_runsHere(Speech::runsHere()), m_recognizer(std::make_shared<std::unique_ptr<Speech::Recognizer>>()) {
    m_thread = new QThread(this);
    m_thread->setObjectName(QStringLiteral("lookout-speech"));
    m_worker = new QObject;
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread->start();
}

SpeechModel::~SpeechModel() {
    ++m_generation;
    if (m_reply)
        m_reply->abort();
    auto recognizer = m_recognizer;
    QMetaObject::invokeMethod(m_worker, [recognizer] { recognizer->reset(); }, Qt::QueuedConnection);
    m_thread->quit();
    m_thread->wait();
}

void SpeechModel::setRoot(const QString &root) {
    m_root = root;
}

bool SpeechModel::downloaded() const {
    return QFile::exists(m_root + QStringLiteral("/complete"));
}

void SpeechModel::setState(const QString &state, const QString &reason) {
    m_state = state;
    m_reason = reason;
    if (state != QLatin1String("downloading"))
        m_progress = state == QLatin1String("ready") ? 1 : 0;
    emit changed();
}

void SpeechModel::prepare() {
    if (!m_runsHere) {
        QString why;
        Speech::runsHere(&why);
        setState(QStringLiteral("unavailable"), why.isEmpty() ? tr("The speech model can't run on this computer.") : why);
        return;
    }
    if (m_state == QLatin1String("downloading") || m_state == QLatin1String("preparing") || m_state == QLatin1String("ready"))
        return;
    if (downloaded())
        load();
    else
        setState(QStringLiteral("absent"));
}

void SpeechModel::download() {
    if (!m_runsHere || m_state == QLatin1String("downloading") || m_state == QLatin1String("preparing") || m_state == QLatin1String("ready"))
        return;
    ++m_generation;
    QDir(m_root).removeRecursively();
    if (!QDir().mkpath(m_root)) {
        setState(QStringLiteral("failed"), tr("Lookout can't make a folder for the speech model."));
        return;
    }
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    m_index = 0;
    m_doneBytes = 0;
    m_progress = 0;
    setState(QStringLiteral("downloading"));
    nextSource();
}

void SpeechModel::nextSource() {
    if (m_index >= m_sources.size()) {
        QFile marker(m_root + QStringLiteral("/complete"));
        if (!marker.open(QIODevice::WriteOnly)) {
            fail(tr("Lookout can't write the speech model's folder."));
            return;
        }
        marker.close();
        load();
        return;
    }
    const Speech::Source source = m_sources.at(m_index);
    const QString archive = m_root + QLatin1Char('/') + source.name + QStringLiteral(".download");
    m_file = std::make_unique<QFile>(archive);
    if (!m_file->open(QIODevice::WriteOnly)) {
        fail(tr("Lookout can't write the speech model's folder."));
        return;
    }
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    QNetworkRequest request(source.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    m_reply = m_net->get(request);
    const int generation = m_generation;
    const qint64 total = std::max<qint64>(1, downloadSize());
    connect(m_reply, &QNetworkReply::readyRead, this, [this, generation] {
        if (generation != m_generation || !m_reply)
            return;
        const QByteArray bytes = m_reply->readAll();
        m_hash->addData(bytes);
        if (m_file->write(bytes) != bytes.size()) {
            fail(tr("The speech model didn't fit on this computer's disk."));
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this, generation, total](qint64 received, qint64) {
        if (generation != m_generation)
            return;
        const double now = std::min(1.0, double(m_doneBytes + received) / double(total));
        if (now - m_progress >= 0.005 || now >= 1.0) {
            m_progress = now;
            emit changed();
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, generation, source, archive] {
        QNetworkReply *reply = m_reply;
        if (reply)
            reply->deleteLater();
        if (generation != m_generation || !reply)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("The speech model's download stopped: %1").arg(reply->errorString()));
            return;
        }
        const QByteArray rest = reply->readAll();
        m_hash->addData(rest);
        m_file->write(rest);
        m_file->close();
        if (m_hash->result().toHex() != source.sha256) {
            fail(tr("The speech model's download didn't match the one Lookout expects, so it wasn't kept."));
            return;
        }
        unpack(source, archive);
    });
}

void SpeechModel::unpack(const Speech::Source &source, const QString &archive) {
    const QString into = m_root + QStringLiteral("/unpack-") + source.name;
    QDir(into).removeRecursively();
    QDir().mkpath(into);
    QStringList args{QStringLiteral("-xjf"), archive, QStringLiteral("-C"), into, QStringLiteral("--no-same-owner")};
    for (const QString &keep : source.keep)
        args << source.inside + QLatin1Char('/') + keep;
    auto *tar = new QProcess(this);
    const int generation = m_generation;
    connect(tar, &QProcess::finished, this, [this, tar, generation, source, archive, into](int code, QProcess::ExitStatus status) {
        tar->deleteLater();
        if (generation != m_generation)
            return;
        QFile::remove(archive);
        const QString unpacked = into + QLatin1Char('/') + source.inside;
        const QString target = m_root + QLatin1Char('/') + source.name;
        QDir(target).removeRecursively();
        if (status != QProcess::NormalExit || code != 0 || !QFileInfo(unpacked).isDir() || !QDir().rename(unpacked, target)) {
            QDir(into).removeRecursively();
            fail(tr("The speech model's download couldn't be unpacked."));
            return;
        }
        QDir(into).removeRecursively();
        m_doneBytes += source.size;
        ++m_index;
        nextSource();
    });
    connect(tar, &QProcess::errorOccurred, this, [this, tar, generation](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || generation != m_generation)
            return;
        tar->deleteLater();
        fail(tr("Lookout needs tar to unpack the speech model."));
    });
    tar->start(QStringLiteral("tar"), args);
}

void SpeechModel::fail(const QString &reason) {
    ++m_generation;
    if (m_reply)
        m_reply->abort();
    m_file.reset();
    m_hash.reset();
    QDir(m_root).removeRecursively();
    setState(QStringLiteral("failed"), reason);
}

void SpeechModel::cancelDownload() {
    if (m_state != QLatin1String("downloading"))
        return;
    ++m_generation;
    if (m_reply)
        m_reply->abort();
    m_file.reset();
    m_hash.reset();
    QDir(m_root).removeRecursively();
    setState(QStringLiteral("absent"));
}

void SpeechModel::load() {
    setState(QStringLiteral("preparing"));
    const int generation = m_generation;
    const QString root = m_root;
    auto factory = m_factory;
    auto recognizer = m_recognizer;
    QPointer<SpeechModel> self(this);
    QMetaObject::invokeMethod(m_worker, [self, generation, root, factory, recognizer, this] { // `this` outlives the thread
        QString why;
        *recognizer = factory ? factory(root, &why) : nullptr;
        const bool ok = bool(*recognizer);
        QMetaObject::invokeMethod(this, [self, generation, ok, why] {
            if (!self || generation != self->m_generation)
                return;
            if (ok)
                self->setState(QStringLiteral("ready"));
            else
                self->setState(QStringLiteral("failed"), why.isEmpty() ? tr("The speech model didn't load.") : why);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void SpeechModel::remove() {
    cancelDownload();
    ++m_generation;
    auto recognizer = m_recognizer;
    const QString root = m_root;
    // The recognizer is let go on its thread, after any hearing in progress; then its files go.
    QMetaObject::invokeMethod(m_worker, [recognizer, root] {
        recognizer->reset();
        QDir(root).removeRecursively();
    }, Qt::QueuedConnection);
    if (m_runsHere)
        setState(QStringLiteral("absent"));
}

void SpeechModel::hear(const QVector<float> &samples, QObject *context, std::function<void(const QString &, bool)> then) {
    QPointer<QObject> ctx(context);
    if (!ready()) {
        QMetaObject::invokeMethod(this, [ctx, then] {
            if (ctx)
                then({}, false);
        }, Qt::QueuedConnection);
        return;
    }
    auto recognizer = m_recognizer;
    QMetaObject::invokeMethod(m_worker, [this, recognizer, samples, ctx, then] {
        QStringList parts;
        bool ok = bool(*recognizer);
        qsizetype from = 0;
        while (ok && from < samples.size()) {
            QVector<float> window = samples.mid(from, Speech::WindowSamples + Speech::Rate);
            qsizetype take = window.size();
            if (samples.size() - from > Speech::WindowSamples) {
                window = samples.mid(from, Speech::WindowSamples);
                take = Speech::cut(window);
                window.resize(take);
            }
            const QString words = (*recognizer)->hear(window, &ok);
            if (!words.isEmpty())
                parts << words;
            from += std::max<qsizetype>(1, take);
        }
        const QString words = ok ? parts.join(QLatin1Char(' ')) : QString();
        QMetaObject::invokeMethod(this, [ctx, then, words, ok] {
            if (ctx)
                then(words, ok);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}
