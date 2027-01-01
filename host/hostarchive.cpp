// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostarchive.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QtEndian>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace {

struct Words {
    Q_DECLARE_TR_FUNCTIONS(HostArchive)
};

const QByteArray Magic("LKBOTS\0\x01", 8);
constexpr int SaltBytes = 16, PrefixBytes = 8, TagBytes = 16, KeyBytes = 32;
constexpr qint64 FrameBytes = 1024 * 1024;
constexpr qint64 MostFrame = 16 * FrameBytes;
constexpr quint32 MostFrames = 2000000;

QString wrong() { return Words::tr("Check the password and make sure the backup is complete."); }

QByteArray keyFor(const QString &password, const QByteArray &salt) {
    const QByteArray secret = password.toUtf8();
    QByteArray key(KeyBytes, '\0');
    if (EVP_PBE_scrypt(secret.constData(), size_t(secret.size()), reinterpret_cast<const unsigned char *>(salt.constData()), size_t(salt.size()),
                       1 << 17, 8, 1, 192ull * 1024 * 1024, reinterpret_cast<unsigned char *>(key.data()), KeyBytes)
        != 1)
        return {};
    return key;
}

QByteArray nonce(const QByteArray &prefix, quint32 frame) {
    QByteArray n = prefix;
    n.resize(PrefixBytes + 4);
    qToBigEndian(frame, n.data() + PrefixBytes);
    return n;
}

// AES-256-GCM, with the header and the frame's length as additional data.
bool seal(bool encrypt, const QByteArray &key, const QByteArray &iv, const QByteArray &aad, const QByteArray &in, QByteArray *out, QByteArray *tag) {
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return false;
    bool ok = (encrypt ? EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)
                       : EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)) == 1
              && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, iv.size(), nullptr) == 1;
    const auto *k = reinterpret_cast<const unsigned char *>(key.constData());
    const auto *v = reinterpret_cast<const unsigned char *>(iv.constData());
    ok = ok && (encrypt ? EVP_EncryptInit_ex(ctx, nullptr, nullptr, k, v) : EVP_DecryptInit_ex(ctx, nullptr, nullptr, k, v)) == 1;
    int len = 0;
    ok = ok && (encrypt ? EVP_EncryptUpdate(ctx, nullptr, &len, reinterpret_cast<const unsigned char *>(aad.constData()), aad.size())
                        : EVP_DecryptUpdate(ctx, nullptr, &len, reinterpret_cast<const unsigned char *>(aad.constData()), aad.size()))
                   == 1;
    out->resize(in.size());
    auto *o = reinterpret_cast<unsigned char *>(out->data());
    const auto *i = reinterpret_cast<const unsigned char *>(in.constData());
    if (ok && !in.isEmpty())
        ok = (encrypt ? EVP_EncryptUpdate(ctx, o, &len, i, in.size()) : EVP_DecryptUpdate(ctx, o, &len, i, in.size())) == 1;
    if (encrypt) {
        int last = 0;
        ok = ok && EVP_EncryptFinal_ex(ctx, o + in.size(), &last) == 1;
        tag->resize(TagBytes);
        ok = ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, TagBytes, tag->data()) == 1;
    } else {
        int last = 0;
        ok = ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, TagBytes, tag->data()) == 1 && EVP_DecryptFinal_ex(ctx, o + in.size(), &last) == 1;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

QByteArray lengthBytes(quint32 n) {
    QByteArray b(4, '\0');
    qToBigEndian(n, b.data());
    return b;
}

} // namespace

namespace HostArchive {

bool passwordOk(const QString &password) {
    return password.size() <= 4096 && password.trimmed().size() >= 12 && password.isValidUtf16();
}

bool Writer::open(const QString &file, const QString &password, QString *error) {
    if (!passwordOk(password)) {
        *error = Words::tr("Use a backup password between 12 and 4,096 characters long.");
        return false;
    }
    m_file.setFileName(file);
    if (QFileInfo::exists(file) || !m_file.open(QIODevice::NewOnly | QIODevice::WriteOnly)) {
        *error = QFileInfo::exists(file) ? Words::tr("Choose a new file for the backup. Lookout won't replace one.")
                                         : Words::tr("Couldn't save the backup there. Check the folder and free space.");
        return false;
    }
    m_file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QByteArray salt(SaltBytes, '\0');
    m_prefix = QByteArray(PrefixBytes, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char *>(salt.data()), SaltBytes) != 1
        || RAND_bytes(reinterpret_cast<unsigned char *>(m_prefix.data()), PrefixBytes) != 1) {
        *error = Words::tr("Couldn't make the backup's key.");
        m_failed = true;
        return false;
    }
    m_key = keyFor(password, salt);
    m_header = Magic + salt + m_prefix;
    if (m_key.isEmpty() || m_file.write(m_header) != m_header.size()) {
        *error = Words::tr("Couldn't make the backup's key.");
        m_failed = true;
        return false;
    }
    return true;
}

bool Writer::frame(const QByteArray &plain) {
    if (m_failed || m_frames >= MostFrames)
        return !(m_failed = true);
    QByteArray cipher, tag;
    const QByteArray length = lengthBytes(quint32(plain.size()));
    if (!seal(true, m_key, nonce(m_prefix, m_frames), m_header + length, plain, &cipher, &tag)
        || m_file.write(length + cipher + tag) != length.size() + cipher.size() + tag.size())
        return !(m_failed = true);
    ++m_frames;
    return true;
}

bool Writer::write(const QByteArray &data) {
    m_pending += data;
    while (m_pending.size() >= FrameBytes) {
        if (!frame(m_pending.left(FrameBytes)))
            return false;
        m_pending.remove(0, FrameBytes);
    }
    return !m_failed;
}

bool Writer::finish(QString *error) {
    if ((!m_pending.isEmpty() && !frame(m_pending)) || !frame({}) || !m_file.flush()) {
        *error = Words::tr("Couldn't save the backup there. Check the folder and free space.");
        return false;
    }
    m_pending.clear();
    m_file.close();
    m_done = true;
    return true;
}

Writer::~Writer() {
    if (!m_done && m_file.isOpen()) {
        m_file.close();
        m_file.remove(); // half a backup is no backup
    }
}

bool Reader::open(const QString &file, const QString &password, QString *error) {
    m_file.setFileName(file);
    if (!m_file.open(QIODevice::ReadOnly)) {
        *error = Words::tr("Couldn't open the backup.");
        return false;
    }
    m_header = m_file.read(Magic.size() + SaltBytes + PrefixBytes);
    if (m_header.size() != Magic.size() + SaltBytes + PrefixBytes || !m_header.startsWith(Magic)) {
        *error = m_header.startsWith(QByteArray("LKBOTS\0", 7)) ? Words::tr("Update Lookout before opening this backup.")
                                                                 : Words::tr("This isn't a backup of Bots on this computer.");
        return false;
    }
    if (!passwordOk(password)) {
        *error = Words::tr("Use a backup password between 12 and 4,096 characters long.");
        return false;
    }
    m_prefix = m_header.mid(Magic.size() + SaltBytes, PrefixBytes);
    m_key = keyFor(password, m_header.mid(Magic.size(), SaltBytes));
    // The first frame says whether the password is right.
    if (m_key.isEmpty() || !frame()) {
        *error = wrong();
        return false;
    }
    return true;
}

bool Reader::frame() {
    if (m_ended || m_frames >= MostFrames)
        return false;
    const QByteArray length = m_file.read(4);
    if (length.size() != 4)
        return false;
    const quint32 n = qFromBigEndian<quint32>(length.constData());
    if (n > MostFrame)
        return false;
    const QByteArray cipher = m_file.read(n);
    QByteArray tag = m_file.read(TagBytes), plain;
    if (cipher.size() != qsizetype(n) || tag.size() != TagBytes
        || !seal(false, m_key, nonce(m_prefix, m_frames), m_header + length, cipher, &plain, &tag))
        return false;
    ++m_frames;
    if (n == 0) {
        m_ended = true;
        return true;
    }
    m_plain = m_plain.mid(m_at) + plain;
    m_at = 0;
    return true;
}

bool Reader::read(qint64 n, QByteArray *out) {
    while (m_plain.size() - m_at < n) {
        if (m_ended || !frame()) {
            m_error = wrong();
            return false;
        }
    }
    *out = m_plain.mid(m_at, n);
    m_at += n;
    return true;
}

bool Reader::atEnd() {
    while (!m_ended)
        if (!frame())
            return false;
    return m_at == m_plain.size() && m_file.atEnd();
}

} // namespace HostArchive
