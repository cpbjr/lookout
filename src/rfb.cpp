// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "rfb.h"

#include <QKeyEvent>
#include <cstring>
#include <zlib.h>

namespace Rfb {

namespace {
QByteArray bytes(std::initializer_list<int> list) {
    QByteArray out;
    out.reserve(qsizetype(list.size()));
    for (int b : list)
        out.append(char(b & 0xff));
    return out;
}
QByteArray be16(int value) {
    const int v = qBound(0, value, 65535);
    return bytes({(v >> 8) & 0xff, v & 0xff});
}
QByteArray be32(quint32 v) {
    return bytes({int(v >> 24), int((v >> 16) & 0xff), int((v >> 8) & 0xff), int(v & 0xff)});
}
} // namespace

QList<qint32> encodings() {
    return {7, 1, 0, -25, -254, -224, -223, -308};
}

QByteArray setPixelFormat() {
    // 32 bits per pixel, depth 24, little-endian, true colour, 255/255/255, shifts R 16 · G 8 · B 0 (BGRX in memory).
    static const char bytes[] = {0, 0, 0, 0, 32, 24, 0, 1, 0, char(255), 0, char(255), 0, char(255), 16, 8, 0, 0, 0, 0};
    return QByteArray(bytes, sizeof bytes);
}

QByteArray setEncodings(const QList<qint32> &list) {
    QByteArray out = bytes({2, 0});
    out += be16(int(list.size()));
    for (qint32 value : list)
        out += be32(quint32(value));
    return out;
}

QByteArray updateRequest(bool incremental, int width, int height) {
    QByteArray out = bytes({3, incremental ? 1 : 0, 0, 0, 0, 0});
    return out + be16(width) + be16(height);
}

QByteArray keyEvent(quint32 keysym, bool down) {
    return bytes({4, down ? 1 : 0, 0, 0}) + be32(keysym);
}

QByteArray pointerEvent(int mask, int x, int y) {
    return bytes({5, mask & 0xff}) + be16(x) + be16(y);
}

QByteArray cutText(const QByteArray &latin1) {
    return bytes({6, 0, 0, 0}) + be32(quint32(latin1.size())) + latin1;
}

// --------------------------------------------------------------------------------------------- the framebuffer

bool Framebuffer::allowed(int width, int height) {
    return width > 0 && height > 0 && width <= MaxSide && height <= MaxSide && qint64(width) * height * 4 <= MaxBytes;
}

Framebuffer::Framebuffer(int width, int height) : m_image(width, height, QImage::Format_RGB32) {
    m_image.fill(Qt::black);
}

bool Framebuffer::contains(int x, int y, int w, int h) const {
    return x >= 0 && y >= 0 && w >= 0 && h >= 0 && x + w <= width() && y + h <= height();
}

void Framebuffer::writeRaw(int x, int y, int w, int rows, const uchar *bgrx) {
    for (int row = 0; row < rows; ++row) {
        auto *line = reinterpret_cast<quint32 *>(m_image.scanLine(y + row)) + x;
        const auto *from = bgrx + qsizetype(row) * w * 4;
        for (int col = 0; col < w; ++col)
            line[col] = 0xff000000u | quint32(from[col * 4 + 2]) << 16 | quint32(from[col * 4 + 1]) << 8 | from[col * 4];
    }
}

void Framebuffer::copyRect(int x, int y, int w, int h, int fromX, int fromY) {
    if (w <= 0 || h <= 0)
        return;
    const bool up = y > fromY;
    for (int i = 0; i < h; ++i) {
        const int row = up ? h - 1 - i : i;
        std::memmove(m_image.scanLine(y + row) + x * 4, m_image.constScanLine(fromY + row) + fromX * 4, size_t(w) * 4);
    }
}

void Framebuffer::fill(int x, int y, int w, int h, uchar r, uchar g, uchar b) {
    const quint32 pixel = 0xff000000u | quint32(r) << 16 | quint32(g) << 8 | b;
    for (int row = 0; row < h; ++row) {
        auto *line = reinterpret_cast<quint32 *>(m_image.scanLine(y + row)) + x;
        for (int col = 0; col < w; ++col)
            line[col] = pixel;
    }
}

void Framebuffer::writeRgb(int x, int y, int w, int h, const uchar *rgb) {
    for (int row = 0; row < h; ++row) {
        auto *line = reinterpret_cast<quint32 *>(m_image.scanLine(y + row)) + x;
        const uchar *from = rgb + qsizetype(row) * w * 3;
        for (int col = 0; col < w; ++col)
            line[col] = 0xff000000u | quint32(from[col * 3]) << 16 | quint32(from[col * 3 + 1]) << 8 | from[col * 3 + 2];
    }
}

bool Framebuffer::drawJpeg(const QByteArray &data, int x, int y, int w, int h) {
    if (w <= 0 || h <= 0 || data.size() < 4 || uchar(data.at(0)) != 0xff || uchar(data.at(1)) != 0xd8)
        return false;
    QImage picture;
    if (!picture.loadFromData(data, "JPG") || picture.isNull() || !allowed(picture.width(), picture.height())
        || picture.width() > width() || picture.height() > height())
        return false;
    picture = picture.convertToFormat(QImage::Format_RGB32);
    if (picture.size() != QSize(w, h))
        picture = picture.scaled(w, h, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    for (int row = 0; row < h; ++row)
        std::memcpy(m_image.scanLine(y + row) + x * 4, picture.constScanLine(row), size_t(w) * 4);
    return true;
}

QString Framebuffer::hexAt(int x, int y) const {
    const QRgb pixel = m_image.pixel(qBound(0, x, width() - 1), qBound(0, y, height() - 1));
    return QStringLiteral("%1%2%3").arg(qRed(pixel), 2, 16, QLatin1Char('0')).arg(qGreen(pixel), 2, 16, QLatin1Char('0'))
        .arg(qBlue(pixel), 2, 16, QLatin1Char('0'));
}

// --------------------------------------------------------------------------------------------- Tight's filters

QByteArray paletteFilter(const QByteArray &data, const QByteArray &palette, int w, int h, bool *ok) {
    *ok = false;
    const int colours = int(palette.size() / 3);
    QByteArray out(qsizetype(w) * h * 3, 0);
    auto *to = reinterpret_cast<uchar *>(out.data());
    const auto *from = reinterpret_cast<const uchar *>(data.constData());
    const auto *table = reinterpret_cast<const uchar *>(palette.constData());
    if (colours == 2) {
        const int rowBytes = (w + 7) / 8;
        if (data.size() < qsizetype(rowBytes) * h)
            return {};
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col) {
                const int index = (from[row * rowBytes + col / 8] >> (7 - col % 8)) & 1;
                std::memcpy(to + (qsizetype(row) * w + col) * 3, table + index * 3, 3);
            }
    } else {
        if (data.size() < qsizetype(w) * h)
            return {};
        for (qsizetype i = 0; i < qsizetype(w) * h; ++i) {
            if (from[i] >= colours)
                return {};
            std::memcpy(to + i * 3, table + from[i] * 3, 3);
        }
    }
    *ok = true;
    return out;
}

QByteArray gradientFilter(const QByteArray &data, int w, int h) {
    QByteArray out(qsizetype(w) * h * 3, 0);
    auto *to = reinterpret_cast<uchar *>(out.data());
    const auto *from = reinterpret_cast<const uchar *>(data.constData());
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            const qsizetype at = (qsizetype(row) * w + col) * 3;
            for (int c = 0; c < 3; ++c) {
                const int left = col > 0 ? to[at - 3 + c] : 0;
                const int up = row > 0 ? to[at - qsizetype(w) * 3 + c] : 0;
                const int corner = row > 0 && col > 0 ? to[at - qsizetype(w) * 3 - 3 + c] : 0;
                const int predicted = qBound(0, left + up - corner, 255);
                to[at + c] = uchar((from[at + c] + predicted) & 0xff);
            }
        }
    return out;
}

// Tight's four zlib streams. They live as long as the connection: a rect goes on from where an earlier one left.
class TightStreams {
public:
    TightStreams() { std::memset(m_streams, 0, sizeof m_streams); }
    ~TightStreams() {
        for (int i = 0; i < 4; ++i)
            reset(i);
    }
    void reset(int index) {
        if (m_ready[index])
            inflateEnd(&m_streams[index]);
        std::memset(&m_streams[index], 0, sizeof m_streams[index]);
        m_ready[index] = false;
    }
    // Inflates input on stream index into exactly count bytes; false on bad data.
    bool inflateInto(int index, const uchar *input, int length, int count, QByteArray *out) {
        z_stream *s = &m_streams[index];
        if (!m_ready[index]) {
            if (inflateInit(s) != Z_OK)
                return false;
            m_ready[index] = true;
        }
        out->resize(count);
        s->next_in = const_cast<uchar *>(input);
        s->avail_in = uInt(length);
        s->next_out = reinterpret_cast<uchar *>(out->data());
        s->avail_out = uInt(count);
        const int code = inflate(s, Z_SYNC_FLUSH);
        if ((code != Z_OK && code != Z_STREAM_END && code != Z_BUF_ERROR) || s->avail_out != 0)
            return false;
        // The sync marker after the last byte may still be unread: take it in, so the next rect starts clean.
        uchar scratch[16];
        for (int rounds = 0; s->avail_in > 0 && rounds < 4; ++rounds) {
            s->next_out = scratch;
            s->avail_out = sizeof scratch;
            inflate(s, Z_SYNC_FLUSH);
            if (s->avail_out != sizeof scratch)
                return false; // more pixels than the rect holds
        }
        if (s->avail_in > 0)
            return false;
        s->next_in = nullptr;
        s->next_out = nullptr;
        return true;
    }

private:
    z_stream m_streams[4];
    bool m_ready[4] = {false, false, false, false};
};

// --------------------------------------------------------------------------------------------- the parser

Parser::Parser() : m_streams(std::make_unique<TightStreams>()) {}
Parser::~Parser() = default;

int Parser::fail(const QString &why) {
    m_error = why;
    return -1;
}

bool Parser::feed(const QByteArray &data, Output *out) {
    if (!m_error.isEmpty())
        return false;
    m_bytes.append(data);
    int result;
    while ((result = step(out)) > 0) {
    }
    if (m_head > 0) {
        m_bytes.remove(0, m_head);
        m_head = 0;
    }
    if (result < 0)
        return false;
    if (m_bytes.size() > MaxBuffer) {
        fail(QStringLiteral("overflow"));
        return false;
    }
    return true;
}

void Parser::endRect(Output *out) {
    out->rects += 1;
    if (--m_rectsLeft <= 0)
        endUpdate(out);
    else
        m_phase = Phase::Rect;
}

void Parser::endUpdate(Output *out) {
    m_rectsLeft = 0;
    m_midUpdate = false;
    out->updates += 1;
    m_phase = Phase::Message;
}

int Parser::step(Output *out) {
    switch (m_phase) {
    case Phase::Version: {
        if (available() < 12)
            return 0;
        const QByteArray line = m_bytes.mid(m_head, 12);
        bool okMajor = false, okMinor = false;
        const int major = line.mid(4, 3).toInt(&okMajor), minor = line.mid(8, 3).toInt(&okMinor);
        if (!line.startsWith("RFB ") || !line.endsWith('\n') || !okMajor || !okMinor || !(major > 3 || (major == 3 && minor >= 3)))
            return fail(QStringLiteral("bad-version"));
        m_head += 12;
        m_minor = major > 3 || minor >= 8 ? 8 : (minor == 7 ? 7 : 3);
        out->send << QByteArray("RFB 003.00") + QByteArray::number(m_minor) + '\n';
        m_phase = m_minor == 3 ? Phase::LegacySecurity : Phase::SecurityTypes;
        return 1;
    }
    case Phase::SecurityTypes: {
        if (available() < 1)
            return 0;
        const int count = u8(0);
        if (count == 0) {
            m_head += 1;
            m_phase = Phase::FailReason;
            return 1;
        }
        if (available() < 1 + count)
            return 0;
        const QByteArray offered = m_bytes.mid(m_head + 1, count);
        m_head += 1 + count;
        if (!offered.contains(char(1)))
            return fail(QStringLiteral("no-security"));
        out->send << QByteArray(1, char(1));
        if (m_minor == 8) {
            m_phase = Phase::SecurityResult;
        } else {
            out->send << QByteArray(1, char(1)); // shared, as noVNC asks
            m_phase = Phase::ServerInit;
        }
        return 1;
    }
    case Phase::LegacySecurity: {
        if (available() < 4)
            return 0;
        const quint32 kind = u32(0);
        m_head += 4;
        if (kind == 0) {
            m_phase = Phase::FailReason;
            return 1;
        }
        if (kind != 1)
            return fail(QStringLiteral("no-security"));
        out->send << QByteArray(1, char(1));
        m_phase = Phase::ServerInit;
        return 1;
    }
    case Phase::SecurityResult: {
        if (available() < 4)
            return 0;
        const quint32 result = u32(0);
        m_head += 4;
        if (result != 0) {
            m_phase = Phase::FailReason;
            return 1;
        }
        out->send << QByteArray(1, char(1));
        m_phase = Phase::ServerInit;
        return 1;
    }
    case Phase::FailReason: {
        if (available() < 4)
            return 0;
        const quint32 length = u32(0);
        if (length > 4096)
            return fail(QStringLiteral("security-failed"));
        if (available() < 4 + int(length))
            return 0;
        const QString reason = QString::fromUtf8(m_bytes.mid(m_head + 4, int(length)));
        m_head += 4 + int(length);
        return fail(QStringLiteral("security-failed: ") + reason);
    }
    case Phase::ServerInit: {
        if (available() < 24)
            return 0;
        const int width = u16(0), height = u16(2);
        const quint32 length = u32(20);
        if (length > 4096)
            return fail(QStringLiteral("too-long"));
        if (available() < 24 + int(length))
            return 0;
        m_name = QString::fromUtf8(m_bytes.mid(m_head + 24, int(length)));
        m_head += 24 + int(length);
        if (!Framebuffer::allowed(width, height))
            return fail(QStringLiteral("bad-size"));
        m_fb = std::make_unique<Framebuffer>(width, height);
        out->ready = true;
        out->send << setPixelFormat() << setEncodings() << updateRequest(false, width, height);
        m_phase = Phase::Message;
        return 1;
    }
    case Phase::Message: {
        if (available() < 1)
            return 0;
        switch (u8(0)) {
        case 0:
            if (available() < 4)
                return 0;
            m_rectsLeft = u16(2);
            m_head += 4;
            if (m_rectsLeft == 0) {
                out->updates += 1;
            } else {
                m_midUpdate = true;
                m_phase = Phase::Rect;
            }
            return 1;
        case 1: // SetColourMapEntries: skipped
            if (available() < 6)
                return 0;
            m_skip = qint64(u16(4)) * 6;
            m_head += 6;
            m_phase = Phase::Skip;
            return 1;
        case 2: // Bell
            m_head += 1;
            return 1;
        case 3: { // ServerCutText: skipped (the screen's clipboard isn't copied here)
            if (available() < 8)
                return 0;
            const quint32 length = u32(4);
            if (length > quint32(MaxBuffer))
                return fail(QStringLiteral("too-long"));
            m_head += 8;
            m_skip = length;
            m_phase = Phase::Skip;
            return 1;
        }
        default:
            return fail(QStringLiteral("unknown-message"));
        }
    }
    case Phase::Skip: {
        if (m_skip == 0) {
            m_phase = Phase::Message;
            return 1;
        }
        if (available() <= 0)
            return 0;
        const qint64 taken = qMin<qint64>(m_skip, available());
        m_head += int(taken);
        m_skip -= taken;
        if (m_skip == 0)
            m_phase = Phase::Message;
        return 1;
    }
    case Phase::Rect:
        return rect(out);
    case Phase::RawRows: {
        const int rowBytes = m_rawW * 4;
        if (rowBytes == 0 || m_rawRow >= m_rawH) {
            endRect(out);
            return 1;
        }
        const int rows = qMin(m_rawH - m_rawRow, available() / rowBytes);
        if (rows <= 0)
            return 0;
        m_fb->writeRaw(m_rawX, m_rawY + m_rawRow, m_rawW, rows, reinterpret_cast<const uchar *>(m_bytes.constData()) + m_head);
        m_head += rows * rowBytes;
        m_rawRow += rows;
        if (m_rawRow >= m_rawH)
            endRect(out);
        return 1;
    }
    }
    return 0;
}

int Parser::rect(Output *out) {
    if (available() < 12 || !m_fb)
        return 0;
    const int x = u16(0), y = u16(2), w = u16(4), h = u16(6);
    const qint32 encoding = qint32(u32(8));
    if (encoding == -224) { // LastRect
        m_head += 12;
        out->rects += 1;
        endUpdate(out);
        return 1;
    }
    if (encoding == -223 || encoding == -308) { // DesktopSize, ExtendedDesktopSize
        int extra = 0;
        if (encoding == -308) {
            if (available() < 16)
                return 0;
            extra = 4 + 16 * u8(12);
            if (available() < 12 + extra)
                return 0;
        }
        m_head += 12 + extra;
        // An ExtendedDesktopSize that answers a request of ours with an error (y != 0) changes nothing.
        if (!(encoding == -308 && y != 0) && (w != m_fb->width() || h != m_fb->height())) {
            if (!Framebuffer::allowed(w, h))
                return fail(QStringLiteral("bad-size"));
            m_fb = std::make_unique<Framebuffer>(w, h);
            out->resized = true;
        }
        endRect(out);
        return 1;
    }
    if (!m_fb->contains(x, y, w, h))
        return fail(QStringLiteral("rect-outside"));
    switch (encoding) {
    case 0:
        m_head += 12;
        m_rawX = x, m_rawY = y, m_rawW = w, m_rawH = h, m_rawRow = 0;
        m_phase = Phase::RawRows;
        return 1;
    case 1: {
        if (available() < 16)
            return 0;
        const int fromX = u16(12), fromY = u16(14);
        if (!m_fb->contains(fromX, fromY, w, h))
            return fail(QStringLiteral("rect-outside"));
        m_head += 16;
        m_fb->copyRect(x, y, w, h, fromX, fromY);
        endRect(out);
        return 1;
    }
    case 7:
        return tight(out, x, y, w, h);
    default:
        return fail(QStringLiteral("unknown-encoding"));
    }
}

bool Parser::compact(int offset, int *value, int *used) const {
    if (available() <= offset)
        return false;
    int v = u8(offset) & 0x7f;
    if (!(u8(offset) & 0x80)) {
        *value = v, *used = 1;
        return true;
    }
    if (available() <= offset + 1)
        return false;
    v |= (u8(offset + 1) & 0x7f) << 7;
    if (!(u8(offset + 1) & 0x80)) {
        *value = v, *used = 2;
        return true;
    }
    if (available() <= offset + 2)
        return false;
    *value = v | u8(offset + 2) << 14, *used = 3;
    return true;
}

void Parser::resetStreams(int control) {
    for (int i = 0; i < 4; ++i)
        if (control & (1 << i))
            m_streams->reset(i);
}

int Parser::tight(Output *out, int x, int y, int w, int h) {
    if (available() < 13)
        return 0;
    const int control = u8(12);
    const int kind = control >> 4;
    int at = 13;
    if (kind == 8) { // Fill
        if (available() < at + 3)
            return 0;
        resetStreams(control);
        m_fb->fill(x, y, w, h, uchar(u8(at)), uchar(u8(at + 1)), uchar(u8(at + 2)));
        m_head += at + 3;
        endRect(out);
        return 1;
    }
    if (kind == 9) { // JPEG
        int length = 0, used = 0;
        if (!compact(at, &length, &used))
            return 0;
        if (length > MaxTight)
            return fail(QStringLiteral("too-long"));
        at += used;
        if (available() < at + length)
            return 0;
        resetStreams(control);
        const bool ok = m_fb->drawJpeg(m_bytes.mid(m_head + at, length), x, y, w, h);
        m_head += at + length;
        if (ok) {
            m_jpegRun = 0;
        } else {
            ++m_failedJpegs;
            if (++m_jpegRun >= 3)
                return fail(QStringLiteral("bad-jpegs"));
        }
        endRect(out);
        return 1;
    }
    if (kind >= 8)
        return fail(QStringLiteral("bad-filter"));
    // Basic: the stream in bits 4–5, bit 6 an explicit filter byte.
    const int stream = kind & 3;
    int filter = 0;
    QByteArray palette;
    if (kind & 4) {
        if (available() < at + 1)
            return 0;
        filter = u8(at);
        at += 1;
    }
    qsizetype size = qsizetype(w) * h * 3;
    if (filter == 1) {
        if (available() < at + 1)
            return 0;
        const int colours = u8(at) + 1;
        if (colours < 2)
            return fail(QStringLiteral("bad-filter"));
        if (available() < at + 1 + colours * 3)
            return 0;
        palette = m_bytes.mid(m_head + at + 1, colours * 3);
        at += 1 + colours * 3;
        size = colours == 2 ? qsizetype((w + 7) / 8) * h : qsizetype(w) * h;
    } else if (filter != 0 && filter != 2) {
        return fail(QStringLiteral("bad-filter"));
    }
    QByteArray data;
    if (size < 12) {
        if (available() < at + size)
            return 0;
        resetStreams(control);
        data = m_bytes.mid(m_head + at, size);
        at += int(size);
    } else {
        int length = 0, used = 0;
        if (!compact(at, &length, &used))
            return 0;
        if (length > MaxTight || size > MaxBytes)
            return fail(QStringLiteral("too-long"));
        at += used;
        if (available() < at + length)
            return 0;
        resetStreams(control);
        if (!m_streams->inflateInto(stream, reinterpret_cast<const uchar *>(m_bytes.constData()) + m_head + at, length, int(size), &data))
            return fail(QStringLiteral("zlib"));
        at += length;
    }
    m_head += at;
    QByteArray rgb;
    if (filter == 1) {
        bool ok = false;
        rgb = paletteFilter(data, palette, w, h, &ok);
        if (!ok)
            return fail(QStringLiteral("bad-filter"));
    } else if (filter == 2) {
        rgb = gradientFilter(data, w, h);
    } else {
        rgb = data;
    }
    if (w > 0 && h > 0)
        m_fb->writeRgb(x, y, w, h, reinterpret_cast<const uchar *>(rgb.constData()));
    endRect(out);
    return 1;
}

// --------------------------------------------------------------------------------------------- keys

quint32 keysymForChar(uint cp) {
    if ((cp >= 0x20 && cp <= 0x7e) || (cp >= 0xa0 && cp <= 0xff))
        return cp;
    if (cp == '\n' || cp == '\r')
        return Key::Return;
    if (cp == '\t')
        return Key::Tab;
    if (cp == 0x08)
        return Key::BackSpace;
    return 0x01000000u + cp;
}

quint32 keysymFor(const QKeyEvent *event) {
    // X11 and Wayland hand Qt the keysym itself.
    if (const quint32 native = event->nativeVirtualKey(); native != 0)
        return native;
    static const QHash<int, quint32> named{
        {Qt::Key_Backspace, Key::BackSpace}, {Qt::Key_Tab, Key::Tab}, {Qt::Key_Backtab, Key::Tab},
        {Qt::Key_Return, Key::Return}, {Qt::Key_Enter, 0xff8d}, {Qt::Key_Escape, Key::Escape},
        {Qt::Key_Delete, Key::Delete}, {Qt::Key_Insert, 0xff63}, {Qt::Key_Home, 0xff50}, {Qt::Key_End, 0xff57},
        {Qt::Key_PageUp, 0xff55}, {Qt::Key_PageDown, 0xff56}, {Qt::Key_Left, Key::Left}, {Qt::Key_Up, Key::Up},
        {Qt::Key_Right, Key::Right}, {Qt::Key_Down, Key::Down}, {Qt::Key_Shift, Key::Shift},
        {Qt::Key_Control, Key::Control}, {Qt::Key_Alt, Key::Alt}, {Qt::Key_AltGr, 0xfe03}, {Qt::Key_Meta, Key::Super},
        {Qt::Key_Super_L, Key::Super}, {Qt::Key_Super_R, 0xffec}, {Qt::Key_CapsLock, 0xffe5},
        {Qt::Key_Menu, 0xff67}, {Qt::Key_Print, 0xff61}, {Qt::Key_Pause, 0xff13}, {Qt::Key_ScrollLock, 0xff14},
        {Qt::Key_NumLock, 0xff7f}};
    if (const auto it = named.constFind(event->key()); it != named.constEnd())
        return it.value();
    if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F35)
        return 0xffbe + quint32(event->key() - Qt::Key_F1);
    const QString text = event->text();
    if (!text.isEmpty() && text.at(0).unicode() >= 0x20) {
        const uint cp = text.at(0).isHighSurrogate() && text.size() > 1 ? QChar::surrogateToUcs4(text.at(0), text.at(1)) : text.at(0).unicode();
        return keysymForChar(cp);
    }
    // Control+letter carries no printable text: the key itself, in lower case.
    if (event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z)
        return quint32('a' + (event->key() - Qt::Key_A));
    if (event->key() >= 0x20 && event->key() <= 0xff)
        return quint32(event->key());
    return 0;
}

QList<QByteArray> typed(const QString &text) {
    QList<QByteArray> out;
    const QList<uint> points = text.toUcs4();
    for (uint cp : points) {
        if (cp == '\r')
            continue;
        const quint32 sym = keysymForChar(cp);
        out << keyEvent(sym, true) << keyEvent(sym, false);
    }
    return out;
}

QByteArray latin1(const QString &text, bool *ok) {
    *ok = false;
    QByteArray out;
    for (QChar c : text) {
        if (c.unicode() > 0xff)
            return {};
        out.append(char(c.unicode()));
    }
    if (out.size() > MaxCutText)
        return {};
    *ok = true;
    return out;
}

QList<QByteArray> chord(quint32 keysym, const QList<quint32> &modifiers) {
    QList<quint32> order;
    for (quint32 m : {Key::Shift, Key::Control, Key::Alt, Key::Super})
        if (modifiers.contains(m))
            order << m;
    QList<QByteArray> out;
    for (quint32 m : order)
        out << keyEvent(m, true);
    out << keyEvent(keysym, true) << keyEvent(keysym, false);
    for (auto it = order.crbegin(); it != order.crend(); ++it)
        out << keyEvent(*it, false);
    return out;
}

// --------------------------------------------------------------------------------------------- the worker

Worker::Worker() = default;
Worker::~Worker() = default;

void Worker::feed(const QByteArray &bytes) {
    if (m_dead)
        return;
    Parser::Output out;
    if (!m_parser.feed(bytes, &out)) {
        m_dead = true;
        emit failed(m_parser.error());
        return;
    }
    if (m_parser.midUpdate() != m_mid) {
        m_mid = m_parser.midUpdate();
        emit midUpdate(m_mid);
    }
    if (!out.send.isEmpty() || out.updates > 0 || out.ready || out.resized)
        emit output(out.send, out.updates > 0 && m_parser.framebuffer() ? m_parser.framebuffer()->image().copy() : QImage(),
                    out.ready, out.resized, m_parser.name());
}

} // namespace Rfb
