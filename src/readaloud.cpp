// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "readaloud.h"

#include <QRegularExpression>

ReadAloud::ReadAloud(QObject *parent)
    : QObject(parent), m_player({QStringLiteral("mpv"), QStringLiteral("--no-video"), QStringLiteral("--really-quiet"),
                                 QStringLiteral("--no-terminal"), QStringLiteral("-")}) {
    // A voice that sends nothing for 15 s ends the reading with a reason (spec 3x-talk, §7.6).
    m_wait.setSingleShot(true);
    m_wait.setInterval(15000);
    connect(&m_wait, &QTimer::timeout, this, [this] {
        if (m_key && m_playing < 0)
            fail(tr("The voice didn't answer in time. Try again."));
    });
}

ReadAloud::~ReadAloud() {
    stop();
}

QString ReadAloud::state() const {
    if (!m_key)
        return QStringLiteral("idle");
    return m_heard || m_playing >= 0 ? QStringLiteral("speaking") : QStringLiteral("preparing");
}

void ReadAloud::start(int key, const QStringList &chunks, Speak speak) {
    stop();
    if (chunks.isEmpty()) {
        emit failed(tr("There's nothing to read in this reply."));
        return;
    }
    m_key = key;
    m_chunks = chunks;
    m_speak = std::move(speak);
    emit changed();
    fetch(0);
}

void ReadAloud::stop() {
    ++m_serial;
    const bool was = m_key != 0;
    m_key = 0;
    m_chunks.clear();
    m_ready.clear();
    m_fetching = -1;
    m_playing = -1;
    m_next = 0;
    m_heard = false;
    m_wait.stop();
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
        m_process->deleteLater();
    }
    if (was)
        emit changed();
}

void ReadAloud::fetch(int index) {
    if (index >= m_chunks.size() || m_fetching >= 0 || m_ready.contains(index))
        return;
    m_fetching = index;
    if (m_playing < 0)
        m_wait.start();
    const int serial = m_serial;
    m_speak(m_chunks.at(index), [this, serial, index](const QByteArray &audio, const QString &failure) {
        if (serial != m_serial)
            return; // stopped, or another reply since
        m_fetching = -1;
        if (!failure.isEmpty() || audio.isEmpty()) {
            fail(failure.isEmpty() ? tr("Your gateway sent no audio.") : failure);
            return;
        }
        m_ready.insert(index, audio);
        if (m_playing < 0)
            playNext();
    });
}

void ReadAloud::playNext() {
    if (m_playing >= 0)
        return; // something plays already
    if (!m_ready.contains(m_next)) {
        if (m_fetching >= 0 && !m_wait.isActive())
            m_wait.start(); // the next clip is still on its way, and plays when it comes
        return;
    }
    m_wait.stop();
    const int index = m_next;
    const QByteArray audio = m_ready.take(index);
    m_playing = index;
    auto *process = new QProcess(this);
    m_process = process;
    const int serial = m_serial;
    connect(process, &QProcess::errorOccurred, this, [this, process, serial](QProcess::ProcessError error) {
        if (serial != m_serial || error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        fail(tr("Lookout plays your gateway's voice with %1, and it isn't installed.").arg(m_player.value(0)));
    });
    connect(process, &QProcess::finished, this, [this, process, serial](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (serial != m_serial)
            return;
        if (status != QProcess::NormalExit || code != 0) {
            fail(tr("Couldn't play your gateway's voice just now. Try again."));
            return;
        }
        m_playing = -1;
        if (++m_next >= m_chunks.size()) {
            stop(); // the last clip has played
            return;
        }
        playNext();
    });
    process->start(m_player.value(0), m_player.mid(1));
    process->write(audio);
    process->closeWriteChannel();
    m_heard = true;
    emit changed();
    fetch(index + 1); // the next one is asked for while this one plays
}

void ReadAloud::fail(const QString &reason) {
    stop();
    emit failed(reason);
}

QString ReadAloud::speechText(const QString &markdown) {
    static const QRegularExpression fence(QStringLiteral("^\\s*(```|~~~)"));
    static const QRegularExpression tableDelimiter(QStringLiteral("^\\s*\\|?\\s*:?-{2,}"));
    static const QRegularExpression image(QStringLiteral("!\\[([^\\]]*)\\]\\([^)]*\\)"));
    static const QRegularExpression link(QStringLiteral("\\[([^\\]]+)\\]\\([^)]*\\)"));
    static const QRegularExpression url(QStringLiteral("(?:https?|ftp)://\\S+|www\\.\\S+"));
    static const QRegularExpression marks(QStringLiteral("(\\*\\*|__|~~|`|^\\s*#{1,6}\\s+|^\\s*>\\s?|^\\s*[-*+]\\s+(\\[[ xX]\\]\\s+)?|^\\s*\\d+[.)]\\s+)"));
    static const QRegularExpression emphasis(QStringLiteral("(?<![\\w*])\\*(?=\\S)([^*\\n]+?)(?<=\\S)\\*(?![\\w*])|(?<!\\w)_(?=\\S)([^_\\n]+?)(?<=\\S)_(?!\\w)"));
    static const QRegularExpression think(QStringLiteral("<think>.*?</think>"), QRegularExpression::DotMatchesEverythingOption);
    const QStringList lines = QString(markdown).remove(think).split(QLatin1Char('\n'));
    QStringList spoken;
    bool fenced = false;
    bool inTable = false;
    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines.at(i);
        if (fence.match(line).hasMatch()) {
            fenced = !fenced;
            continue;
        }
        if (fenced)
            continue; // code isn't read
        const bool tableLine = line.trimmed().startsWith(QLatin1Char('|'));
        if (tableLine) {
            // A table is read as its headers: the line above its delimiter row.
            const bool header = !inTable && i + 1 < lines.size() && tableDelimiter.match(lines.at(i + 1)).hasMatch();
            inTable = true;
            if (!header)
                continue;
            QStringList cells = line.split(QLatin1Char('|'), Qt::SkipEmptyParts);
            for (QString &cell : cells)
                cell = cell.trimmed();
            cells.removeAll(QString());
            line = cells.join(QStringLiteral(", "));
        } else {
            inTable = false;
        }
        line.replace(image, QStringLiteral("\\1"));
        line.replace(link, QStringLiteral("\\1"));
        line.remove(url);
        line.replace(emphasis, QStringLiteral("\\1\\2"));
        line.remove(marks);
        // Emoji and other pictures aren't read either.
        QString kept;
        for (int c = 0; c < line.size(); ++c) {
            const char32_t code = line.at(c).isHighSurrogate() && c + 1 < line.size()
                                      ? QChar::surrogateToUcs4(line.at(c), line.at(c + 1)) : line.at(c).unicode();
            const bool pair = code > 0xffff;
            const bool picture = QChar::category(code) == QChar::Symbol_Other || code == 0xfe0f || code == 0x200d
                                 || (code >= 0x1f000 && code <= 0x1faff);
            if (!picture)
                kept += pair ? line.mid(c, 2) : line.mid(c, 1);
            if (pair)
                ++c;
        }
        kept = kept.simplified();
        if (!kept.isEmpty())
            spoken.append(kept);
    }
    return spoken.join(QLatin1Char('\n'));
}

QStringList ReadAloud::chunks(const QString &markdown, int size) {
    static const QRegularExpression sentenceEnd(QStringLiteral("(?<=[.!?…])\\s+|\\n+"));
    const QStringList sentences = speechText(markdown).split(sentenceEnd, Qt::SkipEmptyParts);
    QStringList out;
    QString current;
    for (const QString &sentence : sentences) {
        const QString words = sentence.trimmed();
        if (words.isEmpty())
            continue;
        if (!current.isEmpty() && current.size() + 1 + words.size() > size) {
            out.append(current);
            current.clear();
        }
        current += (current.isEmpty() ? QString() : QStringLiteral(" ")) + words;
    }
    if (!current.isEmpty())
        out.append(current);
    return out;
}
