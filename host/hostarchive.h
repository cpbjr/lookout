// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>

// An encrypted backup of Bots on this computer (docs/own-bots.md, step 4d), as HQ 2's backupArchive keeps one.
// The file is a header (magic, a 16-byte salt, an 8-byte nonce prefix) and then frames: a 32-bit big-endian length,
// AES-256-GCM ciphertext, a 16-byte tag. A frame's nonce is the prefix and its number; the header and the length are
// authenticated with it. An empty frame ends it, and nothing may follow. The key comes from your backup password by
// scrypt (N 2^17, r 8, p 1), fixed by the format so a file can't ask for more work. Nothing shows in clear: no names,
// counts or dates.
namespace HostArchive {

// 12 to 4,096 characters; spaces count, at either end too.
bool passwordOk(const QString &password);

class Writer {
public:
    // Creates `file` anew: an existing file is never replaced.
    bool open(const QString &file, const QString &password, QString *error);
    bool write(const QByteArray &data);
    // The closing frame, then the file flushed and closed. Until then the file is removed if anything fails.
    bool finish(QString *error);
    ~Writer();

private:
    bool frame(const QByteArray &plain);
    QFile m_file;
    QByteArray m_key, m_header, m_prefix, m_pending;
    quint32 m_frames = 0;
    bool m_done = false, m_failed = false;
};

class Reader {
public:
    bool open(const QString &file, const QString &password, QString *error);
    // Exactly `n` bytes, or false: a wrong password, a file cut short or changed.
    bool read(qint64 n, QByteArray *out);
    // True once every frame was read and checked, the closing one included, and nothing follows it.
    bool atEnd();
    QString error() const { return m_error; }

private:
    bool frame();
    QFile m_file;
    QByteArray m_key, m_header, m_prefix, m_plain;
    qsizetype m_at = 0;
    quint32 m_frames = 0;
    bool m_ended = false;
    QString m_error;
};

} // namespace HostArchive
