// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QString>
#include <memory>

class QKeyEvent;

// Bot Screen's VNC client, as HQ's spec 3x-screen §2.3 has it: RFB 3.8 with security None, Tight (Fill, JPEG and
// Basic with its three filters), CopyRect, Raw and the size pseudo-rects. An incremental parser over a byte stream
// (RFB messages don't line up with WebSocket frames), so it gives the same result fed one byte at a time. Bad data
// ends in an error, never a crash, and never grows memory without bound.
namespace Rfb {

// The client sends only message types 0, 2, 3, 4, 5 and 6: the gateway closes the stream on any other.
// Tight, CopyRect, Raw, quality 7, compression 2, LastRect, DesktopSize, ExtendedDesktopSize: in this order.
// Never Cursor, ExtendedMouseButtons, ContinuousUpdates, Fence, XVP or H.264 (they break the gateway's framing).
QList<qint32> encodings();
constexpr int MaxCutText = 262144;
constexpr int MaxSide = 8192;
constexpr qint64 MaxBytes = 64ll * 1024 * 1024;
constexpr int MaxBuffer = 16 * 1024 * 1024;
constexpr int MaxTight = 4 * 1024 * 1024;

QByteArray setPixelFormat();
QByteArray setEncodings(const QList<qint32> &list = encodings());
QByteArray updateRequest(bool incremental, int width, int height);
QByteArray keyEvent(quint32 keysym, bool down);
// Bit 0 left, 1 middle, 2 right, 3 wheel up, 4 wheel down.
QByteArray pointerEvent(int mask, int x, int y);
QByteArray cutText(const QByteArray &latin1);

// The framebuffer: BGRX in memory, Qt's RGB32, so Raw rows are copied as they are.
class Framebuffer {
public:
    static bool allowed(int width, int height);
    Framebuffer(int width, int height);
    int width() const { return m_image.width(); }
    int height() const { return m_image.height(); }
    bool contains(int x, int y, int w, int h) const;
    void writeRaw(int x, int y, int w, int rows, const uchar *bgrx);
    void copyRect(int x, int y, int w, int h, int fromX, int fromY);
    void fill(int x, int y, int w, int h, uchar r, uchar g, uchar b);
    void writeRgb(int x, int y, int w, int h, const uchar *rgb);
    // False when the bytes are no JPEG that decodes, or one larger than the screen: the rect stays as it was.
    bool drawJpeg(const QByteArray &data, int x, int y, int w, int h);
    QImage image() const { return m_image; }
    // The colour at a point, as "rrggbb" (tests).
    QString hexAt(int x, int y) const;

private:
    QImage m_image;
};

// Tight's palette and gradient filters, on 3-byte RGB pixels.
QByteArray paletteFilter(const QByteArray &data, const QByteArray &palette, int w, int h, bool *ok);
QByteArray gradientFilter(const QByteArray &data, int w, int h);

class TightStreams;

class Parser {
public:
    struct Output {
        QList<QByteArray> send;     // handshake replies, then SetPixelFormat, SetEncodings and the first request
        bool ready = false;         // ServerInit came: the desktop's size and name
        int updates = 0;            // FramebufferUpdates finished in this feed
        int rects = 0;
        bool resized = false;       // the next request asks for the whole picture
    };

    Parser();
    ~Parser();
    // More server bytes. False on bad data, with error() saying which; after that it is fed no more.
    bool feed(const QByteArray &data, Output *out);
    QString error() const { return m_error; }
    QString name() const { return m_name; }
    Framebuffer *framebuffer() const { return m_fb.get(); }
    bool midUpdate() const { return m_midUpdate; }
    int failedJpegs() const { return m_failedJpegs; }

private:
    enum class Phase { Version, SecurityTypes, SecurityResult, LegacySecurity, FailReason, ServerInit, Message, Rect, RawRows, Skip };
    // 1: progress, 0: needs more bytes, -1: bad data.
    int step(Output *out);
    int rect(Output *out);
    int tight(Output *out, int x, int y, int w, int h);
    bool compact(int offset, int *value, int *used) const;
    void resetStreams(int control);
    void endRect(Output *out);
    void endUpdate(Output *out);
    int fail(const QString &why);
    int available() const { return int(m_bytes.size()) - m_head; }
    int u8(int at) const { return uchar(m_bytes.at(m_head + at)); }
    int u16(int at) const { return u8(at) << 8 | u8(at + 1); }
    quint32 u32(int at) const { return quint32(u8(at)) << 24 | quint32(u8(at + 1)) << 16 | quint32(u8(at + 2)) << 8 | quint32(u8(at + 3)); }

    Phase m_phase = Phase::Version;
    QByteArray m_bytes;
    int m_head = 0;
    int m_minor = 8;
    int m_rectsLeft = 0;
    int m_jpegRun = 0;
    int m_failedJpegs = 0;
    qint64 m_skip = 0;
    int m_rawX = 0, m_rawY = 0, m_rawW = 0, m_rawH = 0, m_rawRow = 0;
    bool m_midUpdate = false;
    QString m_name;
    QString m_error;
    std::unique_ptr<Framebuffer> m_fb;
    std::unique_ptr<TightStreams> m_streams;
};

// Keysyms (HQ's ScreenKeys): Latin-1 is itself, any other character 0x01000000 + its code point.
quint32 keysymForChar(uint codePoint);
// A key typed in Lookout's window, as the screen's keysym: the platform's own keysym when it gives one (X11 and
// Wayland do), else the key's name, else its character. 0 for a key that has none.
quint32 keysymFor(const QKeyEvent *event);
// Text typed key by key, each a press and a release.
QList<QByteArray> typed(const QString &text);
// The text as Latin-1 when every character is at most U+00FF and it fits a ClientCutText; empty otherwise.
QByteArray latin1(const QString &text, bool *ok);
// Modifiers down in the order Shift, Control, Alt, Super, the key, then the modifiers up in reverse.
QList<QByteArray> chord(quint32 keysym, const QList<quint32> &modifiers);

namespace Key {
constexpr quint32 BackSpace = 0xff08, Tab = 0xff09, Return = 0xff0d, Escape = 0xff1b, Delete = 0xffff;
constexpr quint32 Left = 0xff51, Up = 0xff52, Right = 0xff53, Down = 0xff54;
constexpr quint32 Shift = 0xffe1, Control = 0xffe3, Alt = 0xffe9, Super = 0xffeb;
} // namespace Key

// The decoding side of one stream, run off the window's thread: bytes in, pictures and replies out.
class Worker : public QObject {
    Q_OBJECT
public:
    Worker();
    ~Worker() override;

public slots:
    void feed(const QByteArray &bytes);

signals:
    // Replies to send, in order; frame is set when an update finished (a copy, safe to keep).
    void output(const QList<QByteArray> &send, const QImage &frame, bool ready, bool resized, const QString &name);
    void failed(const QString &why);
    // An update has begun and not finished: the stuck rule watches this.
    void midUpdate(bool on);

private:
    Parser m_parser;
    bool m_dead = false;
    bool m_mid = false;
};

} // namespace Rfb
