// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QTimer>

#include <functional>

// Read Aloud (HQ's spec 3x-talk, §7): one reply at a time, a few sentences to a clip. Each clip is asked for
// while the one before it plays, and played with a player on this computer (mpv, which Omarchy has).
class ReadAloud : public QObject {
    Q_OBJECT
    // The message being read, by its key, or 0.
    Q_PROPERTY(int readingKey READ readingKey NOTIFY changed)
    // "idle", "preparing" (asked for, nothing heard yet) or "speaking".
    Q_PROPERTY(QString state READ state NOTIFY changed)

public:
    // How a clip is had: `done` gets its audio, or why there's none.
    using Clip = std::function<void(const QByteArray &audio, const QString &failure)>;
    using Speak = std::function<void(const QString &text, Clip done)>;

    explicit ReadAloud(QObject *parent = nullptr);
    ~ReadAloud() override;

    int readingKey() const { return m_key; }
    QString state() const;
    // The command that plays a clip given on its standard input. For tests.
    void setPlayer(const QStringList &command) { m_player = command; }
    // How long a clip may take to come before the reading gives up. For tests.
    void setAnswerWait(int ms) { m_wait.setInterval(ms); }

    // Reads `chunks` in order, as `speak` makes them into sound. Another reading stops first.
    void start(int key, const QStringList &chunks, Speak speak);
    void stop();

    // What a reply says out loud, a few sentences at a time: its words without the Markdown, the code, the
    // web addresses or the emoji, a table read as its headers.
    static QStringList chunks(const QString &markdown, int size = 320);
    static QString speechText(const QString &markdown);

signals:
    void changed();
    // A reading that couldn't go on, and why, in words for the chat.
    void failed(const QString &reason);

private:
    void fetch(int index);
    void playNext();
    void fail(const QString &reason);

    QStringList m_player;
    QStringList m_chunks;
    Speak m_speak;
    int m_key = 0;
    int m_serial = 0;
    int m_playing = -1; // the clip on the speaker, or -1
    int m_next = 0;     // the clip that plays next
    bool m_heard = false; // something has played
    QHash<int, QByteArray> m_ready; // clips fetched and not played yet
    int m_fetching = -1;
    QPointer<QProcess> m_process;
    QTimer m_wait; // no speech yet for the clip that plays next
};
