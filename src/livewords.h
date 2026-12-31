// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QWebSocket>

#include <functional>

class GatewayClient;

// Live Words, from Hermes (HQ's spec 3x-live-words, §2.3): while a voice memo records or a dictation runs, the
// gateway's own live speech to text writes the words as they are said, and its final text is the take's words, so the
// recording isn't transcribed a second time. Lookout has no speech engine of its own, so this is the one source: when
// the gateway can't, the take is transcribed after Stop, as before.
namespace LiveWords {
// Whether the gateway offers it: stt.streaming on, and a provider that doesn't run on the gateway's own computer.
bool offered(const QJsonObject &config);
// Each partial is the whole text so far. The words that stood still since the last are settled; the newest word never is.
struct Split {
    QString settled;
    QString pending;
};
Split split(const QString &before, const QString &now);
QUrl socketUrl(const QUrl &base, const QString &profile, const QString &ticket);
} // namespace LiveWords

// What the words are heard from: 16 kHz mono 16-bit samples, in pieces as they come.
class LiveWordsMic : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void start() = 0;
    virtual void stop() = 0;
signals:
    void pcm(const QByteArray &samples);
    void failed();
};

class QtLiveWordsMic : public LiveWordsMic {
    Q_OBJECT
public:
    explicit QtLiveWordsMic(QObject *parent = nullptr) : LiveWordsMic(parent) {}
    ~QtLiveWordsMic() override;
    void start() override;
    void stop() override;

private:
    struct Parts;
    Parts *d = nullptr;
};

class GatewayWords : public QObject {
    Q_OBJECT
    // The words so far, settled then pending, for the row above the recorder.
    Q_PROPERTY(QString settled READ settled NOTIFY changed)
    Q_PROPERTY(QString pending READ pending NOTIFY changed)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)

public:
    using MicFactory = std::function<LiveWordsMic *(QObject *parent)>;
    explicit GatewayWords(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    void setMicFactory(MicFactory factory) { m_factory = std::move(factory); }
    // The tidy pass the shown words go through (fillers out, names written).
    void setTidy(std::function<QString(const QString &)> tidy) { m_tidy = std::move(tidy); }
    // Tests: the waits, in milliseconds.
    void setWaits(int openMs, int finalMs) { m_openWait.setInterval(openMs); m_finalWait.setInterval(finalMs); }

    // Starts hearing a take, named by `key` (a memo's file, or a dictation's).
    void start(const QString &profile, const QString &key);
    // The take ended: the final words come with done().
    void stop();
    // Thrown away: nothing comes.
    void cancel();
    // "No live speech to text" from the gateway: not dialled again for ten minutes, or until its settings are saved.
    bool refusedRecently() const { return m_refusedAt.isValid() && m_refusedAt.secsTo(QDateTime::currentDateTimeUtc()) < 600; }
    void forgetRefusal() { m_refusedAt = {}; }

    QString settled() const { return m_split.settled; }
    QString pending() const { return m_split.pending; }
    bool listening() const { return !m_key.isEmpty(); }
    QString key() const { return m_key; }

signals:
    void changed();
    // The take's words, or empty: transcribe the recording after Stop.
    void done(const QString &key, const QString &words);

private:
    std::function<QString(const QString &)> m_tidy;
    void dial();
    void sendQueued();
    void finish(const QString &words);
    void give_up(); // the stream failed: the row clears, and the take goes to be transcribed

    QPointer<GatewayClient> m_client;
    MicFactory m_factory;
    QPointer<LiveWordsMic> m_mic;
    QWebSocket *m_socket = nullptr;
    QString m_profile;
    QString m_key;
    QString m_text;      // the whole text so far
    LiveWords::Split m_split;
    QByteArray m_queue;  // sound said before the socket opened
    bool m_open = false;
    bool m_failed = false;
    bool m_stopping = false;
    int m_generation = 0;
    QTimer m_openWait;
    QTimer m_finalWait;
    QDateTime m_refusedAt;
};
