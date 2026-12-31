// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVector>

#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;
class QThread;

// A speech model on this computer (HQ's spec 3x-live-words §2.2, "More Accurate Words"): Parakeet TDT 0.6B v2, the
// English model HQ hears with, run by sherpa-onnx. Neither comes with Lookout: Settings › Voice downloads both once,
// when the person chooses to, from sherpa-onnx's releases, each checked against its SHA-256 here.
namespace Speech {
constexpr int Rate = 16000;
// The model hears 15 s at a time: past 14 s a take is cut at a pause.
constexpr int WindowSamples = 14 * Rate;

struct Source {
    QString name;    // a folder under the speech root: "runtime" or "model"
    QUrl url;
    QByteArray sha256; // hex
    qint64 size = 0;
    QString inside;  // the archive's top folder
    QStringList keep; // what's kept of it, relative to `inside`; empty: all of it
};
QList<Source> sources();
qint64 downloadSize(const QList<Source> &sources);
// Whether the model can run here: sherpa-onnx's library is built for 64-bit Intel and AMD Linux.
bool runsHere(QString *why = nullptr);
QString defaultRoot();

QVector<float> floats(const QByteArray &s16le);
// The 16 kHz samples of a WAVE file that Talk wrote (16-bit mono), or empty.
QVector<float> wavSamples(const QByteArray &wav);
// Where a long take is cut (HQ's ParakeetCut): at its quietest 0.2 s, between 6 s in and 2 s from its end.
qsizetype cut(const QVector<float> &samples);

class Recognizer {
public:
    virtual ~Recognizer() = default;
    // The words in 16 kHz samples (15 s at most), or nothing with `ok` false when the model failed.
    virtual QString hear(const QVector<float> &samples, bool *ok) = 0;
};
// Loads the recognizer from a root with runtime/ and model/; on failure, why.
using RecognizerFactory = std::function<std::unique_ptr<Recognizer>(const QString &root, QString *why)>;
std::unique_ptr<Recognizer> sherpa(const QString &root, QString *why);
} // namespace Speech

// The model's download, its state, and hearing with it on a thread of its own, one recording at a time.
class SpeechModel : public QObject {
    Q_OBJECT
    // absent, downloading, preparing, ready, failed, unavailable (it can't run here)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    Q_PROPERTY(qint64 downloadSize READ downloadSize CONSTANT)

public:
    explicit SpeechModel(QObject *parent = nullptr);
    ~SpeechModel() override;

    // Tests.
    void setRoot(const QString &root);
    void setSources(const QList<Speech::Source> &sources) { m_sources = sources; }
    void setRecognizerFactory(Speech::RecognizerFactory factory) { m_factory = std::move(factory); }
    void setRunsHere(bool runs) { m_runsHere = runs; }

    QString root() const { return m_root; }
    QString state() const { return m_state; }
    double progress() const { return m_progress; }
    QString reason() const { return m_reason; }
    qint64 downloadSize() const { return Speech::downloadSize(m_sources); }
    bool ready() const { return m_state == QLatin1String("ready"); }
    bool downloaded() const;

    // Loads a model already downloaded (at start), on its thread.
    void prepare();
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancelDownload();
    // Deletes the download.
    Q_INVOKABLE void remove();

    // Hears samples of any length, cut at pauses into windows; `then` runs on `context`'s thread with the words, or
    // with `ok` false when the model failed.
    void hear(const QVector<float> &samples, QObject *context, std::function<void(const QString &words, bool ok)> then);

signals:
    void changed();

private:
    void setState(const QString &state, const QString &reason = {});
    void nextSource();
    void unpack(const Speech::Source &source, const QString &archive);
    void fail(const QString &reason);
    void load();

    QString m_root;
    QList<Speech::Source> m_sources;
    Speech::RecognizerFactory m_factory;
    bool m_runsHere = true;
    QString m_state = QStringLiteral("absent");
    double m_progress = 0;
    QString m_reason;

    // The download, one source at a time.
    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_reply;
    int m_index = 0;
    qint64 m_doneBytes = 0;
    std::unique_ptr<QFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    int m_generation = 0;

    // The recognizer lives on its thread; `m_worker` runs there.
    QThread *m_thread = nullptr;
    QObject *m_worker = nullptr;
    std::shared_ptr<std::unique_ptr<Speech::Recognizer>> m_recognizer;
};
