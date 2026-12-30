// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "terminal.h"

#include <QAbstractSocket>
#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRandomGenerator>
#include <QWebSocketProtocol>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <utility>
#include <qqml.h>

namespace Terminal {

bool isSession(const QString &text) {
    if (text.size() != 32)
        return false;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f')))
            return false;
    }
    return true;
}

QString newSession() {
    QByteArray bytes(16, '\0');
    for (int i = 0; i < 16; ++i)
        bytes[i] = char(QRandomGenerator::global()->bounded(256));
    return QString::fromLatin1(bytes.toHex());
}

QString statusPath() {
    return QStringLiteral("/api/plugins/hermes-hq-push/status");
}

QString socketPath() {
    return QStringLiteral("/api/plugins/hermes-hq-push/terminal");
}

QUrl socketUrl(const QUrl &base, const QString &ticket, const QString &session, int cols, int rows, int since) {
    if (base.scheme() != QLatin1String("http") && base.scheme() != QLatin1String("https"))
        return {};
    QUrl url = base;
    url.setScheme(base.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
    QString prefix = base.path();
    while (prefix.endsWith(QLatin1Char('/')))
        prefix.chop(1);
    url.setPath(prefix + socketPath());
    url.setUserInfo(QString());
    url.setFragment(QString());
    const QString query = QStringLiteral("session=%1&cols=%2&rows=%3&since=%4&ticket=%5")
                              .arg(QString::fromLatin1(QUrl::toPercentEncoding(session)))
                              .arg(cols)
                              .arg(rows)
                              .arg(since)
                              .arg(QString::fromLatin1(QUrl::toPercentEncoding(ticket)));
    url.setQuery(query, QUrl::StrictMode);
    return url;
}

Message parse(const QString &text) {
    Message message;
    if (text.size() > MaxMessage)
        return message;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8());
    if (!document.isObject())
        return message;
    const QJsonObject object = document.object();
    const QString type = object.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("ready")) {
        message.kind = Message::Kind::Ready;
        const double offset = object.value(QStringLiteral("offset")).toDouble(0);
        message.offset = std::isfinite(offset) && offset >= 0 && offset < 2147483647.0 ? int(offset) : 0;
        message.shell = object.value(QStringLiteral("shell")).toString().left(80);
        message.resumed = object.value(QStringLiteral("resumed")).toBool();
    } else if (type == QLatin1String("exit")) {
        message.kind = Message::Kind::Exit;
        const QJsonValue code = object.value(QStringLiteral("code"));
        const double value = code.toDouble(-1);
        if (code.isDouble() && std::isfinite(value) && std::abs(value) < 2147483647.0) {
            message.hasCode = true;
            message.code = int(value);
        }
    } else if (type == QLatin1String("ping")) {
        message.kind = Message::Kind::Ping;
    } else if (type == QLatin1String("pong")) {
        message.kind = Message::Kind::Pong;
    }
    return message;
}

QString resizeMessage(int cols, int rows) {
    return QStringLiteral("{\"type\":\"resize\",\"cols\":%1,\"rows\":%2}").arg(cols).arg(rows);
}

QString endMessage() {
    return QStringLiteral("{\"type\":\"end\"}");
}

QString pingMessage() {
    return QStringLiteral("{\"type\":\"ping\"}");
}

EndingInfo ending(std::optional<int> code, const QString &reason, std::optional<int> refusedStatus) {
    EndingInfo info;
    if (!code && refusedStatus && *refusedStatus == 404) {
        info.kind = Ending::Blocked;
        return info;
    }
    if (!code) {
        info.kind = Ending::Retry;
        return info;
    }
    switch (*code) {
    case 1000: info.kind = Ending::Ended; break;
    case 4409: info.kind = Ending::Replaced; break;
    case 4403: info.kind = Ending::Off; break;
    case 4501: info.kind = Ending::Unsupported; break;
    case 4429: info.kind = Ending::Full; break;
    case 4400:
    case 4500:
        info.kind = Ending::Refused;
        info.reason = reason.trimmed().isEmpty() ? QStringLiteral("The computer refused the terminal.") : reason.trimmed().left(300);
        break;
    default: info.kind = Ending::Retry; break;
    }
    return info;
}

QString endingName(Ending ending) {
    switch (ending) {
    case Ending::Retry: return QStringLiteral("retry");
    case Ending::Ended: return QStringLiteral("ended");
    case Ending::Replaced: return QStringLiteral("replaced");
    case Ending::Off: return QStringLiteral("off");
    case Ending::Unsupported: return QStringLiteral("unsupported");
    case Ending::Full: return QStringLiteral("full");
    case Ending::Refused: return QStringLiteral("refused");
    case Ending::Blocked: return QStringLiteral("blocked");
    case Ending::Unreachable: return QStringLiteral("unreachable");
    }
    return QString();
}

QString describe(std::optional<int> code, std::optional<int> refused, const EndingInfo &ending) {
    const QString how = code ? QStringLiteral("close %1").arg(*code)
                       : refused ? QStringLiteral("HTTP %1").arg(*refused)
                                 : QStringLiteral("no close frame");
    const QString what = ending.kind == Ending::Refused ? QStringLiteral("refused") : endingName(ending.kind);
    return how + QStringLiteral(" → ") + what;
}

AddOn addOnFrom(int status, const QByteArray &body) {
    if (status == 404)
        return AddOn::NeedsUpdate;
    if (status != 200)
        return AddOn::Unknown;
    const QJsonDocument document = QJsonDocument::fromJson(body);
    if (!document.isObject())
        return AddOn::NeedsUpdate;
    const QJsonObject object = document.object();
    const QJsonValue terminal = object.value(QStringLiteral("terminal"));
    if (!terminal.isBool() && !terminal.isDouble())
        return AddOn::NeedsUpdate;
    const bool can = terminal.isBool() ? terminal.toBool() : terminal.toDouble() != 0;
    if (!can)
        return AddOn::Unsupported;
    const QJsonValue off = object.value(QStringLiteral("terminalOff"));
    if ((off.isBool() && off.toBool()) || (off.isDouble() && off.toDouble() != 0))
        return AddOn::Off;
    return AddOn::Ready;
}

int backoffMs(int failures) {
    return 500 * (1 << std::min(std::max(failures - 1, 0), 4));
}

int pasteLines(const QString &text) {
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    if (lines.isEmpty())
        return 0;
    return lines.last().isEmpty() ? int(lines.size()) - 1 : int(lines.size());
}

bool pasteAsks(const QString &text, bool bracketed) {
    if (bracketed)
        return false;
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return normalized.split(QLatin1Char('\n')).size() > 1;
}

QByteArray encode(Key key, bool shift, bool ctrl, bool alt, bool appCursor) {
    const int mod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    const QChar esc = QChar(0x1b);
    auto cursor = [&](QChar c) {
        return mod > 1 ? QString(esc) + QStringLiteral("[1;%1%2").arg(mod).arg(c)
                       : appCursor ? QString(esc) + QStringLiteral("O") + c
                                   : QString(esc) + QStringLiteral("[") + c;
    };
    auto tilde = [&](int n) {
        return mod > 1 ? QString(esc) + QStringLiteral("[%1;%2~").arg(n).arg(mod)
                       : QString(esc) + QStringLiteral("[%1~").arg(n);
    };
    auto ss3 = [&](QChar c) {
        return mod > 1 ? QString(esc) + QStringLiteral("[1;%1%2").arg(mod).arg(c)
                       : QString(esc) + QStringLiteral("O") + c;
    };
    QString text;
    switch (key) {
    case Key::Up: text = cursor(QLatin1Char('A')); break;
    case Key::Down: text = cursor(QLatin1Char('B')); break;
    case Key::Right: text = cursor(QLatin1Char('C')); break;
    case Key::Left: text = cursor(QLatin1Char('D')); break;
    case Key::Home: text = cursor(QLatin1Char('H')); break;
    case Key::End: text = cursor(QLatin1Char('F')); break;
    case Key::PageUp: text = tilde(5); break;
    case Key::PageDown: text = tilde(6); break;
    case Key::Insert: text = tilde(2); break;
    case Key::Delete: text = tilde(3); break;
    case Key::Backspace: text = ctrl ? QStringLiteral("\b") : alt ? QStringLiteral("\x1b\x7f") : QStringLiteral("\x7f"); break;
    case Key::Tab: text = shift ? QStringLiteral("\x1b[Z") : QStringLiteral("\t"); break;
    case Key::Enter: text = alt ? QStringLiteral("\x1b\r") : QStringLiteral("\r"); break;
    case Key::Escape: text = QStringLiteral("\x1b"); break;
    case Key::F1: text = ss3(QLatin1Char('P')); break;
    case Key::F2: text = ss3(QLatin1Char('Q')); break;
    case Key::F3: text = ss3(QLatin1Char('R')); break;
    case Key::F4: text = ss3(QLatin1Char('S')); break;
    case Key::F5: text = tilde(15); break;
    case Key::F6: text = tilde(17); break;
    case Key::F7: text = tilde(18); break;
    case Key::F8: text = tilde(19); break;
    case Key::F9: text = tilde(20); break;
    case Key::F10: text = tilde(21); break;
    case Key::F11: text = tilde(23); break;
    case Key::F12: text = tilde(24); break;
    }
    return text.toLatin1();
}

std::optional<unsigned char> control(QChar c) {
    if (c.unicode() > 0x7f)
        return std::nullopt;
    const ushort u = c.toUpper().unicode();
    if (u >= '@' && u <= '_')
        return static_cast<unsigned char>(u - '@');
    if (u == ' ' || u == '2')
        return static_cast<unsigned char>(0);
    if (u == '/' || u == '7')
        return static_cast<unsigned char>(0x1f);
    if (u == '?' || u == '8')
        return static_cast<unsigned char>(0x7f);
    if (u >= '3' && u <= '6')
        return static_cast<unsigned char>(0x1b + (u - '3'));
    return std::nullopt;
}

QByteArray encodeText(const QString &text, bool alt) {
    QByteArray bytes = text.toUtf8();
    if (alt)
        return QByteArray(1, '\x1b') + bytes;
    return bytes;
}

QByteArray encodePaste(const QString &text, bool bracketed) {
    QString body = text;
    body.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    body.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    if (bracketed) {
        body.remove(QStringLiteral("\x1b[201~"));
        body = QStringLiteral("\x1b[200~") + body + QStringLiteral("\x1b[201~");
    }
    return body.toUtf8();
}

namespace {
const int AnsiColors[16] = {
    0x000000, 0xCD3131, 0x0DBC79, 0xE5E510, 0x2472C8, 0xBC3FBC, 0x11A8CD, 0xE5E5E5,
    0x666666, 0xF14C4C, 0x23D18B, 0xF5F543, 0x3B8EEA, 0xD670D6, 0x29B8DB, 0xFFFFFF,
};
}

int rgb(int color, bool foreground) {
    if (color < 0)
        return foreground ? Foreground : Background;
    if (color >= 0x1000000)
        return color & 0xFFFFFF;
    if (color < 16)
        return AnsiColors[color];
    if (color < 232) {
        const int i = color - 16;
        auto level = [](int v) { return v == 0 ? 0 : 55 + v * 40; };
        return (level(i / 36) << 16) | (level(i / 6 % 6) << 8) | level(i % 6);
    }
    const int g = 8 + (color - 232) * 10;
    return (g << 16) | (g << 8) | g;
}

void resolve(const CellStyle &style, int *fg, int *bg) {
    const int fgIndex = style.has(CellStyle::Bold) && style.fg >= 0 && style.fg < 8 ? style.fg + 8 : style.fg;
    int foreground = rgb(fgIndex, true);
    int background = rgb(style.bg, false);
    if (style.has(CellStyle::Inverse))
        std::swap(foreground, background);
    if (style.has(CellStyle::Hidden))
        foreground = background;
    *fg = foreground;
    *bg = background;
}

QColor toColor(int value) {
    return QColor((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
}

int width(const QString &text) {
    if (text.isEmpty())
        return 0;
    uint cp = text.at(0).unicode();
    if (text.at(0).isHighSurrogate() && text.size() > 1 && text.at(1).isLowSurrogate())
        cp = QChar::surrogateToUcs4(text.at(0), text.at(1));
    if (cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F))
        return 0;
    if (cp <= 0xFFFF) {
        const QChar::Category category = QChar(ushort(cp)).category();
        if (category == QChar::Mark_NonSpacing || category == QChar::Mark_Enclosing || category == QChar::Other_Format)
            return 0;
    }
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) || (cp >= 0xAC00 && cp <= 0xD7A3)
        || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60)
        || (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) || (cp >= 0x1F900 && cp <= 0x1F9FF)
        || (cp >= 0x1F680 && cp <= 0x1F6FF) || (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

Screen::Screen(int cols, int rows) {
    m_cols = std::max(2, cols);
    m_rows = std::max(1, rows);
    m_lines = newLines(m_rows, m_cols);
    m_bottom = m_rows - 1;
    resetTabs();
}

QVector<Cell> Screen::newLine(int cols, const CellStyle &style) const {
    QVector<Cell> line(cols);
    const Cell blank = Cell::blank(style);
    for (int i = 0; i < cols; ++i)
        line[i] = blank;
    return line;
}

QVector<QVector<Cell>> Screen::newLines(int rows, int cols) const {
    QVector<QVector<Cell>> lines;
    lines.reserve(rows);
    for (int i = 0; i < rows; ++i)
        lines.append(newLine(cols));
    return lines;
}

void Screen::resetTabs() {
    m_tabs = QVector<bool>(m_cols, false);
    for (int i = 8; i < m_cols; i += 8)
        m_tabs[i] = true;
}

void Screen::feed(const QByteArray &data) {
    const QString chars = m_utf8.decode(data);
    feedText(chars);
}

void Screen::feedText(const QString &text) {
    for (const QChar c : text)
        step(c);
    ++m_version;
}

void Screen::step(QChar c) {
    switch (m_state) {
    case State::Ground:
        if (c == QChar(0x1b)) {
            m_state = State::Esc;
            return;
        }
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) {
            control(c);
            return;
        }
        if (c.isHighSurrogate()) {
            m_highSurrogate = c;
            return;
        }
        if (c.isLowSurrogate() && !m_highSurrogate.isNull()) {
            const QString pair = QString(m_highSurrogate) + c;
            m_highSurrogate = QChar();
            print(pair);
            return;
        }
        m_highSurrogate = QChar();
        print(QString(c));
        return;
    case State::Esc:
        escape(c);
        return;
    case State::EscInter:
    case State::Charset:
        m_state = State::Ground;
        return;
    case State::Csi:
        if (c == QChar(0x1b)) {
            m_state = State::Esc;
            return;
        }
        if ((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char(';') || c == QLatin1Char(':')) {
            m_params.append(c);
            return;
        }
        if (c == QLatin1Char('?') || c == QLatin1Char('>') || c == QLatin1Char('<') || c == QLatin1Char('=')) {
            m_private = c;
            return;
        }
        if (c >= QLatin1Char(' ') && c <= QLatin1Char('/')) {
            m_inter.append(c);
            return;
        }
        if (c.unicode() < 0x20) {
            control(c);
            return;
        }
        m_state = State::Ground;
        csi(c);
        return;
    case State::Osc:
        if (c == QLatin1Char('\a')) {
            m_state = State::Ground;
            osc();
            return;
        }
        if (c == QChar(0x1b)) {
            m_state = State::OscEsc;
            return;
        }
        if (m_osc.size() < (1 << 20))
            m_osc.append(c);
        return;
    case State::OscEsc:
        m_state = State::Ground;
        osc();
        if (c != QLatin1Char('\\'))
            step(c);
        return;
    case State::Str:
        if (c == QChar(0x1b))
            m_state = State::StrEsc;
        else if (c == QLatin1Char('\a'))
            m_state = State::Ground;
        return;
    case State::StrEsc:
        m_state = c == QLatin1Char('\\') ? State::Ground : State::Str;
        return;
    }
}

void Screen::control(QChar c) {
    switch (c.unicode()) {
    case '\a': if (bell) bell(); break;
    case '\b':
        m_wrapPending = false;
        if (m_cursorX > 0)
            --m_cursorX;
        break;
    case '\t':
        m_wrapPending = false;
        do {
            ++m_cursorX;
        } while (m_cursorX < m_cols - 1 && !m_tabs.at(m_cursorX));
        m_cursorX = std::min(m_cursorX, m_cols - 1);
        break;
    case '\n':
    case '\v':
    case '\f': lineFeed(); break;
    case '\r':
        m_cursorX = 0;
        m_wrapPending = false;
        break;
    default: break;
    }
}

void Screen::escape(QChar c) {
    m_state = State::Ground;
    switch (c.unicode()) {
    case '[':
        m_state = State::Csi;
        m_params.clear();
        m_inter.clear();
        m_private = QChar();
        break;
    case ']':
        m_state = State::Osc;
        m_osc.clear();
        break;
    case 'P':
    case '_':
    case '^':
    case 'X': m_state = State::Str; break;
    case '(':
    case ')':
    case '*':
    case '+':
    case '-':
    case '.':
    case '/': m_state = State::Charset; break;
    case '#':
    case '%':
    case ' ': m_state = State::EscInter; break;
    case '7': saveCursor(); break;
    case '8': restoreCursor(); break;
    case 'D': lineFeed(); break;
    case 'E':
        m_cursorX = 0;
        lineFeed();
        break;
    case 'M': reverseIndex(); break;
    case 'H':
        if (m_cursorX < m_cols)
            m_tabs[m_cursorX] = true;
        break;
    case 'c': fullReset(); break;
    case '=': break;
    case 0x1b: m_state = State::Esc; break;
    default: break;
    }
}

void Screen::print(const QString &ch) {
    const int w = width(ch);
    if (w == 0) {
        int x = m_wrapPending ? m_cursorX : m_cursorX - 1;
        if (x >= 0 && x < m_cols) {
            QVector<Cell> &line = m_lines[m_cursorY];
            if (line[x].text.isEmpty() && x > 0)
                --x;
            if (x >= 0 && x < m_cols)
                line[x].text += ch;
        }
        return;
    }
    if (m_wrapPending) {
        m_wrapPending = false;
        if (m_autoWrap) {
            m_cursorX = 0;
            lineFeed();
        }
    }
    if (w == 2 && m_cursorX == m_cols - 1) {
        if (m_autoWrap) {
            m_lines[m_cursorY][m_cursorX] = Cell::blank(m_style);
            m_cursorX = 0;
            lineFeed();
        } else {
            return;
        }
    }
    QVector<Cell> &row = m_lines[m_cursorY];
    if (m_insert && m_cols - m_cursorX - w > 0) {
        for (int i = m_cols - 1; i >= m_cursorX + w; --i)
            row[i] = row[i - w];
    }
    row[m_cursorX] = Cell{ch, m_style};
    if (w == 2 && m_cursorX + 1 < m_cols)
        row[m_cursorX + 1] = Cell{QString(), m_style};
    if (m_cursorX + w >= m_cols) {
        m_cursorX = m_cols - 1;
        m_wrapPending = true;
    } else {
        m_cursorX += w;
    }
}

void Screen::lineFeed() {
    m_wrapPending = false;
    if (m_cursorY == m_bottom)
        scrollUp(1);
    else if (m_cursorY < m_rows - 1)
        ++m_cursorY;
}

void Screen::reverseIndex() {
    m_wrapPending = false;
    if (m_cursorY == m_top)
        scrollDown(1);
    else if (m_cursorY > 0)
        --m_cursorY;
}

void Screen::scrollUp(int n) {
    n = std::min(n, m_bottom - m_top + 1);
    for (int i = 0; i < n; ++i) {
        const QVector<Cell> gone = m_lines.at(m_top);
        if (m_top == 0 && !m_altActive) {
            m_scrollback.append(gone);
            if (m_scrollback.size() > MaxScrollback)
                m_scrollback.removeFirst();
        }
        for (int y = m_top; y < m_bottom; ++y)
            m_lines[y] = m_lines.at(y + 1);
        m_lines[m_bottom] = newLine(m_cols, m_style);
    }
}

void Screen::scrollDown(int n) {
    n = std::min(n, m_bottom - m_top + 1);
    for (int i = 0; i < n; ++i) {
        for (int y = m_bottom; y > m_top; --y)
            m_lines[y] = m_lines.at(y - 1);
        m_lines[m_top] = newLine(m_cols, m_style);
    }
}

QVector<int> Screen::params(int defaultValue) const {
    QVector<int> values;
    if (m_params.isEmpty())
        return values;
    const QStringList parts = m_params.split(QLatin1Char(';'));
    for (const QString &part : parts) {
        const QString head = part.section(QLatin1Char(':'), 0, 0);
        bool ok = false;
        const int value = head.toInt(&ok);
        values.append(ok ? value : defaultValue);
    }
    return values;
}

int Screen::p(const QVector<int> &ps, int index, int fallback) {
    return index < ps.size() && ps[index] > 0 ? ps[index] : fallback;
}

void Screen::csi(QChar final) {
    const QVector<int> ps = params();
    if (!m_inter.isEmpty())
        return;
    if (m_private == QLatin1Char('?')) {
        if (final == QLatin1Char('h') || final == QLatin1Char('l'))
            for (int mode : ps)
                privateMode(mode, final == QLatin1Char('h'));
        return;
    }
    if (m_private == QLatin1Char('>') || m_private == QLatin1Char('=') || m_private == QLatin1Char('<')) {
        if (final == QLatin1Char('c') && m_private == QLatin1Char('>') && respond)
            respond(QByteArray("\x1b[>0;10;1c"));
        return;
    }
    switch (final.unicode()) {
    case 'A': moveTo(m_cursorX, std::max(m_cursorY - p(ps, 0, 1), m_cursorY >= m_top ? m_top : 0)); break;
    case 'B':
    case 'e': moveTo(m_cursorX, std::min(m_cursorY + p(ps, 0, 1), m_cursorY <= m_bottom ? m_bottom : m_rows - 1)); break;
    case 'C':
    case 'a': moveTo(m_cursorX + p(ps, 0, 1), m_cursorY); break;
    case 'D': moveTo(m_cursorX - p(ps, 0, 1), m_cursorY); break;
    case 'E': moveTo(0, std::min(m_cursorY + p(ps, 0, 1), m_bottom)); break;
    case 'F': moveTo(0, std::max(m_cursorY - p(ps, 0, 1), m_top)); break;
    case 'G':
    case '`': moveTo(p(ps, 0, 1) - 1, m_cursorY); break;
    case 'H':
    case 'f': {
        const int y = p(ps, 0, 1) - 1 + (m_origin ? m_top : 0);
        moveTo(p(ps, 1, 1) - 1, m_origin ? std::min(y, m_bottom) : y);
        break;
    }
    case 'd': moveTo(m_cursorX, p(ps, 0, 1) - 1 + (m_origin ? m_top : 0)); break;
    case 'J': eraseDisplay(ps.isEmpty() ? 0 : ps[0]); break;
    case 'K': eraseLine(ps.isEmpty() ? 0 : ps[0]); break;
    case 'X': {
        QVector<Cell> &row = m_lines[m_cursorY];
        for (int i = m_cursorX, end = std::min(m_cols, m_cursorX + p(ps, 0, 1)); i < end; ++i)
            row[i] = Cell::blank(m_style);
        m_wrapPending = false;
        break;
    }
    case '@': {
        const int n = std::min(p(ps, 0, 1), m_cols - m_cursorX);
        QVector<Cell> &row = m_lines[m_cursorY];
        for (int i = m_cols - 1; i >= m_cursorX + n; --i)
            row[i] = row.at(i - n);
        for (int i = 0; i < n; ++i)
            row[m_cursorX + i] = Cell::blank(m_style);
        break;
    }
    case 'P': {
        const int n = std::min(p(ps, 0, 1), m_cols - m_cursorX);
        QVector<Cell> &row = m_lines[m_cursorY];
        for (int i = m_cursorX; i < m_cols - n; ++i)
            row[i] = row.at(i + n);
        for (int i = m_cols - n; i < m_cols; ++i)
            row[i] = Cell::blank(m_style);
        m_wrapPending = false;
        break;
    }
    case 'L':
        if (m_cursorY >= m_top && m_cursorY <= m_bottom) {
            const int keep = m_top;
            m_top = m_cursorY;
            scrollDown(p(ps, 0, 1));
            m_top = keep;
            m_cursorX = 0;
        }
        break;
    case 'M':
        if (m_cursorY >= m_top && m_cursorY <= m_bottom) {
            const int keep = m_top;
            m_top = m_cursorY;
            const int n = std::min(p(ps, 0, 1), m_bottom - m_top + 1);
            for (int i = 0; i < n; ++i) {
                for (int y = m_top; y < m_bottom; ++y)
                    m_lines[y] = m_lines.at(y + 1);
                m_lines[m_bottom] = newLine(m_cols, m_style);
            }
            m_top = keep;
            m_cursorX = 0;
        }
        break;
    case 'S': scrollUp(p(ps, 0, 1)); break;
    case 'T': scrollDown(p(ps, 0, 1)); break;
    case 'm': sgr(ps); break;
    case 'r': {
        const int top = std::clamp(p(ps, 0, 1) - 1, 0, m_rows - 1);
        const int bottom = std::clamp(p(ps, 1, m_rows) - 1, 0, m_rows - 1);
        if (top < bottom) {
            m_top = top;
            m_bottom = bottom;
            moveTo(0, m_origin ? m_top : 0);
        }
        break;
    }
    case 's': saveCursor(); break;
    case 'u': restoreCursor(); break;
    case 'h':
    case 'l':
        for (int mode : ps)
            if (mode == 4)
                m_insert = final == QLatin1Char('h');
        break;
    case 'n':
        if (p(ps, 0, 0) == 6 && respond)
            respond(QByteArray("\x1b[") + QByteArray::number(m_cursorY + 1 - (m_origin ? m_top : 0)) + QByteArray(";")
                    + QByteArray::number(m_cursorX + 1) + QByteArray("R"));
        else if (p(ps, 0, 0) == 5 && respond)
            respond(QByteArray("\x1b[0n"));
        break;
    case 'c':
        if (respond)
            respond(QByteArray("\x1b[?62;22c"));
        break;
    case 'g':
        if (p(ps, 0, 0) == 3)
            m_tabs.fill(false);
        else if (m_cursorX < m_cols)
            m_tabs[m_cursorX] = false;
        break;
    case 'I':
        for (int i = 0; i < p(ps, 0, 1); ++i)
            control(QChar('\t'));
        break;
    case 'Z':
        for (int i = 0; i < p(ps, 0, 1); ++i) {
            do {
                --m_cursorX;
            } while (m_cursorX > 0 && !m_tabs.at(m_cursorX));
            m_cursorX = std::max(0, m_cursorX);
        }
        break;
    default: break;
    }
}

void Screen::moveTo(int x, int y) {
    m_cursorX = std::clamp(x, 0, m_cols - 1);
    m_cursorY = std::clamp(y, 0, m_rows - 1);
    m_wrapPending = false;
}

void Screen::saveCursor() {
    const Saved s{m_cursorX, m_cursorY, m_style, m_origin};
    if (m_altActive)
        m_savedAlt = s;
    else
        m_saved = s;
}

void Screen::restoreCursor() {
    const std::optional<Saved> s = m_altActive ? m_savedAlt : m_saved;
    if (s) {
        m_style = s->style;
        m_origin = s->origin;
        moveTo(s->x, s->y);
    } else {
        moveTo(0, 0);
    }
}

void Screen::eraseDisplay(int mode) {
    switch (mode) {
    case 0:
        eraseLine(0);
        for (int y = m_cursorY + 1; y < m_rows; ++y)
            m_lines[y] = newLine(m_cols, m_style);
        break;
    case 1:
        eraseLine(1);
        for (int y = 0; y < m_cursorY; ++y)
            m_lines[y] = newLine(m_cols, m_style);
        break;
    case 2:
        for (int y = 0; y < m_rows; ++y)
            m_lines[y] = newLine(m_cols, m_style);
        break;
    case 3: m_scrollback.clear(); break;
    default: break;
    }
    m_wrapPending = false;
}

void Screen::eraseLine(int mode) {
    QVector<Cell> &row = m_lines[m_cursorY];
    int from = 0;
    int to = m_cols;
    if (mode == 0) {
        from = m_cursorX;
    } else if (mode == 1) {
        from = 0;
        to = m_cursorX + 1;
    }
    for (int i = from; i < std::min(to, m_cols); ++i)
        row[i] = Cell::blank(m_style);
    m_wrapPending = false;
}

void Screen::privateMode(int mode, bool on) {
    switch (mode) {
    case 1: m_appCursorKeys = on; break;
    case 6:
        m_origin = on;
        moveTo(0, on ? m_top : 0);
        break;
    case 7: m_autoWrap = on; break;
    case 25: m_cursorVisible = on; break;
    case 2004: m_bracketedPaste = on; break;
    case 47:
    case 1047:
    case 1049:
        if (on && !m_altActive) {
            if (mode == 1049)
                saveCursor();
            m_alt = m_lines;
            m_altActive = true;
            m_lines = newLines(m_rows, m_cols);
            if (mode == 1049)
                m_savedAlt = m_saved;
        } else if (!on && m_altActive) {
            m_lines = m_alt;
            m_alt.clear();
            m_altActive = false;
            if (mode == 1049)
                restoreCursor();
        }
        break;
    default: break;
    }
}

void Screen::sgr(const QVector<int> &ps) {
    if (ps.isEmpty()) {
        m_style = CellStyle();
        return;
    }
    for (int i = 0; i < ps.size(); ++i) {
        const int p = ps[i];
        quint16 f = m_style.flags;
        switch (p) {
        case 0: m_style = CellStyle(); continue;
        case 1: f |= CellStyle::Bold; break;
        case 2: f |= CellStyle::Dim; break;
        case 3: f |= CellStyle::Italic; break;
        case 4: f |= CellStyle::Underline; break;
        case 7: f |= CellStyle::Inverse; break;
        case 8: f |= CellStyle::Hidden; break;
        case 9: f |= CellStyle::Strike; break;
        case 21:
        case 22: f &= ~(CellStyle::Bold | CellStyle::Dim); break;
        case 23: f &= ~CellStyle::Italic; break;
        case 24: f &= ~CellStyle::Underline; break;
        case 27: f &= ~CellStyle::Inverse; break;
        case 28: f &= ~CellStyle::Hidden; break;
        case 29: f &= ~CellStyle::Strike; break;
        default:
            if (p >= 30 && p <= 37) {
                m_style.fg = p - 30;
                continue;
            }
            if (p == 39) {
                m_style.fg = -1;
                continue;
            }
            if (p >= 40 && p <= 47) {
                m_style.bg = p - 40;
                continue;
            }
            if (p == 49) {
                m_style.bg = -1;
                continue;
            }
            if (p >= 90 && p <= 97) {
                m_style.fg = p - 90 + 8;
                continue;
            }
            if (p >= 100 && p <= 107) {
                m_style.bg = p - 100 + 8;
                continue;
            }
            if (p == 38 || p == 48) {
                int color = -1;
                if (i + 2 < ps.size() && ps[i + 1] == 5) {
                    color = std::clamp(ps[i + 2], 0, 255);
                    i += 2;
                } else if (i + 4 < ps.size() && ps[i + 1] == 2) {
                    color = CellStyle::rgb(std::clamp(ps[i + 2], 0, 255), std::clamp(ps[i + 3], 0, 255),
                                           std::clamp(ps[i + 4], 0, 255));
                    i += 4;
                }
                if (color >= 0) {
                    if (p == 38)
                        m_style.fg = color;
                    else
                        m_style.bg = color;
                }
                continue;
            }
            continue;
        }
        m_style.flags = f;
    }
}

void Screen::osc() {
    const QString text = m_osc;
    const int semi = text.indexOf(QLatin1Char(';'));
    if (semi < 0)
        return;
    const QString code = text.left(semi);
    const QString rest = text.mid(semi + 1);
    if (code == QLatin1String("0") || code == QLatin1String("2")) {
        if (rest != m_title) {
            m_title = rest.left(300);
            if (titleChanged)
                titleChanged(m_title);
        }
    } else if (code == QLatin1String("52")) {
        const int at = rest.indexOf(QLatin1Char(';'));
        const QString data = at >= 0 ? rest.mid(at + 1) : rest;
        if (data == QLatin1String("?") || data.isEmpty())
            return;
        const QByteArray bytes = QByteArray::fromBase64(data.toLatin1());
        if (copied)
            copied(QString::fromUtf8(bytes));
    }
}

void Screen::padTo(QVector<QVector<Cell>> &lines, int rows, int cols) {
    while (lines.size() > rows)
        lines.removeLast();
    while (lines.size() < rows)
        lines.append(newLine(cols));
}

void Screen::resize(int cols, int rows) {
    cols = std::max(2, cols);
    rows = std::max(1, rows);
    if (cols == m_cols && rows == m_rows)
        return;
    auto fit = [&](const QVector<Cell> &line) {
        if (line.size() == cols)
            return line;
        QVector<Cell> out = newLine(cols);
        for (int i = 0; i < std::min(cols, int(line.size())); ++i)
            out[i] = line.at(i);
        return out;
    };
    auto fitScreen = [&](const QVector<QVector<Cell>> &lines, bool main) {
        QVector<QVector<Cell>> list;
        for (const auto &line : lines)
            list.append(fit(line));
        int cursor = m_cursorY;
        while (list.size() > rows) {
            if (list.size() - 1 > cursor && textOf(list.last()).isEmpty()) {
                list.removeLast();
            } else {
                if (main) {
                    m_scrollback.append(list.first());
                    if (m_scrollback.size() > MaxScrollback)
                        m_scrollback.removeFirst();
                }
                list.removeFirst();
                --cursor;
            }
        }
        while (list.size() < rows) {
            if (main && !m_scrollback.isEmpty()) {
                list.prepend(fit(m_scrollback.last()));
                m_scrollback.removeLast();
                ++cursor;
            } else {
                list.append(newLine(cols));
            }
        }
        m_cursorY = std::clamp(cursor, 0, rows - 1);
        return list;
    };
    if (m_altActive) {
        QVector<QVector<Cell>> altFit;
        for (const auto &line : m_alt)
            altFit.append(fit(line));
        padTo(altFit, rows, cols);
        m_alt = altFit;
        QVector<QVector<Cell>> mainFit;
        for (const auto &line : m_lines)
            mainFit.append(fit(line));
        padTo(mainFit, rows, cols);
        m_lines = mainFit;
        m_cursorY = std::clamp(m_cursorY, 0, rows - 1);
    } else {
        m_lines = fitScreen(m_lines, true);
    }
    while (m_scrollback.size() > MaxScrollback)
        m_scrollback.removeFirst();
    m_cols = cols;
    m_rows = rows;
    m_cursorX = std::min(m_cursorX, cols - 1);
    m_top = 0;
    m_bottom = rows - 1;
    m_wrapPending = false;
    resetTabs();
    ++m_version;
}

void Screen::clear() {
    fullReset();
    ++m_version;
}

void Screen::fullReset() {
    if (m_altActive) {
        m_lines = m_alt;
        m_alt.clear();
        m_altActive = false;
    }
    m_lines = newLines(m_rows, m_cols);
    m_scrollback.clear();
    m_style = CellStyle();
    m_cursorX = 0;
    m_cursorY = 0;
    m_top = 0;
    m_bottom = m_rows - 1;
    m_wrapPending = false;
    m_autoWrap = true;
    m_origin = false;
    m_insert = false;
    m_cursorVisible = true;
    m_bracketedPaste = false;
    m_appCursorKeys = false;
    resetTabs();
}

QString Screen::textOf(const QVector<Cell> &line) {
    QString text;
    for (const Cell &cell : line)
        text += cell.text;
    while (text.endsWith(QLatin1Char(' ')))
        text.chop(1);
    return text;
}

QString Screen::join(const QVector<QVector<Cell>> &lines) const {
    QStringList texts;
    for (const auto &line : lines)
        texts.append(textOf(line));
    while (!texts.isEmpty() && texts.last().isEmpty())
        texts.removeLast();
    return texts.join(QLatin1Char('\n'));
}

QString Screen::screenText() const {
    return join(m_lines);
}

QString Screen::allText() const {
    if (m_altActive)
        return join(m_lines);
    QVector<QVector<Cell>> all = m_scrollback;
    all += m_lines;
    return join(all);
}

const QVector<Cell> &Screen::lineAt(int index) const {
    const int back = m_altActive ? 0 : int(m_scrollback.size());
    if (index < back)
        return m_scrollback.at(index);
    return m_lines.at(index - back);
}
} // namespace Terminal
TerminalSession::TerminalSession(GatewayClient *client, const QString &session, QObject *parent)
    : QObject(parent), m_client(client), m_session(session) {
    m_retryTimer.setSingleShot(true);
    m_quietTimer.setSingleShot(true);
    m_screen.respond = [this](const QByteArray &bytes) { sendData(bytes); };
    m_screen.titleChanged = [this](const QString &) { notifyChanged(); };
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        if (!m_closed && m_phase != QLatin1String("ended") && m_phase != QLatin1String("stopped"))
            dialNow();
    });
    connect(&m_quietTimer, &QTimer::timeout, this, [this] {
        if (m_closed || m_phase == QLatin1String("ended") || m_phase == QLatin1String("stopped"))
            return;
        m_socket.abort();
        handleEnd();
    });
    connect(&m_socket, &QWebSocket::connected, this, [this] {
        if (m_closed)
            return;
        m_dialing = false;
        m_connected = true;
        m_refused = 0;
        m_sentCols = m_dialedCols;
        m_sentRows = m_dialedRows;
        restartQuiet();
    });
    connect(&m_socket, &QWebSocket::disconnected, this, [this] { handleEnd(); });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
#else
    connect(&m_socket, qOverload<QAbstractSocket::SocketError>(&QWebSocket::error), this, [this](QAbstractSocket::SocketError) {
#endif
        if (m_closed)
            return;
        const QString error = m_socket.errorString();
        if (error.contains(QStringLiteral("404")) || error.contains(QStringLiteral("Not Found"), Qt::CaseInsensitive))
            m_refused = 404;
        m_socket.abort();
        handleEnd();
    });
    connect(&m_socket, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &data) {
        if (m_closed)
            return;
        restartQuiet();
        m_shown += data.size();
        m_screen.feed(data);
        notifyScreen();
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &text) {
        if (m_closed)
            return;
        if (text.size() > Terminal::MaxMessage) {
            m_socket.abort();
            handleEnd();
            return;
        }
        restartQuiet();
        const Terminal::Message message = Terminal::parse(text);
        if (message.kind == Terminal::Message::Kind::Ready) {
            if (message.offset != m_shown)
                m_screen.clear();
            m_shown = message.offset;
            m_shell = message.shell;
            m_resumed = message.resumed;
            m_failures = 0;
            m_phase = QStringLiteral("live");
            m_ending = Terminal::Ending::Retry;
            m_exitCode.reset();
            if (!m_waiting.isEmpty() && m_socket.state() == QAbstractSocket::ConnectedState) {
                m_socket.sendBinaryMessage(m_waiting);
                m_waiting.clear();
            }
            sendSize();
            notifyChanged();
            notifyScreen();
        } else if (message.kind == Terminal::Message::Kind::Exit) {
            m_phase = QStringLiteral("ended");
            m_ending = Terminal::Ending::Ended;
            if (message.hasCode)
                m_exitCode = message.code;
            else
                m_exitCode.reset();
            notifyChanged();
        }
    });
}

QString TerminalSession::displayTitle(int number) const {
    QString name = m_screen.title().trimmed();
    if (name.isEmpty())
        name = m_shell.trimmed();
    if (!name.isEmpty())
        return QStringLiteral("%1 %2").arg(number).arg(name);
    return tr("Shell %1").arg(number);
}

void TerminalSession::start() {
    m_retryTimer.stop();
    ++m_generation;
    m_closed = false;
    m_endHandled = false;
    m_connected = false;
    m_failures = 0;
    m_dialing = false;
    m_ending = Terminal::Ending::Retry;
    m_endingReason.clear();
    m_endedHere = false;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    if (m_phase == QLatin1String("ended") || m_phase == QLatin1String("stopped"))
        m_exitCode.reset();
    m_phase = QStringLiteral("connecting");
    notifyChanged();
    if (m_client && m_client->status() == GatewayClient::Status::Connected)
        dialNow();
}

void TerminalSession::pause() {
    m_closed = true;
    ++m_generation;
    m_retryTimer.stop();
    m_quietTimer.stop();
    m_dialing = false;
    m_endHandled = true;
    m_connected = false;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    if (m_phase == QLatin1String("live") || m_phase == QLatin1String("reconnecting")
        || m_phase == QLatin1String("connecting"))
        m_phase = QStringLiteral("connecting");
    notifyChanged();
}

void TerminalSession::stopWithEnding(Terminal::Ending ending, const QString &reason) {
    m_closed = true;
    ++m_generation;
    m_retryTimer.stop();
    m_quietTimer.stop();
    m_dialing = false;
    m_endHandled = true;
    m_connected = false;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    m_phase = QStringLiteral("stopped");
    m_ending = ending;
    m_endingReason = reason.left(300);
    m_exitCode.reset();
    notifyChanged();
}

void TerminalSession::retryStopped() {
    if (m_phase != QLatin1String("stopped"))
        return;
    m_exitCode.reset();
    start();
}

void TerminalSession::reclaim() {
    start();
}

void TerminalSession::newShell() {
    m_closed = true;
    ++m_generation;
    m_retryTimer.stop();
    m_quietTimer.stop();
    m_dialing = false;
    m_endHandled = true;
    m_connected = false;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    m_session = Terminal::newSession();
    m_screen.clear();
    m_shown = 0;
    m_waiting.clear();
    m_shell.clear();
    m_resumed = false;
    m_exitCode.reset();
    m_ending = Terminal::Ending::Retry;
    m_endingReason.clear();
    m_failures = 0;
    m_endedHere = false;
    m_phase = QStringLiteral("connecting");
    notifyScreen();
    start();
}

void TerminalSession::endShell() {
    if (m_phase == QLatin1String("live") && m_socket.state() == QAbstractSocket::ConnectedState) {
        m_endedHere = true;
        m_socket.sendTextMessage(Terminal::endMessage());
        notifyChanged();
    }
}

void TerminalSession::endForClose() {
    m_closed = true;
    ++m_generation;
    m_retryTimer.stop();
    m_quietTimer.stop();
    m_dialing = false;
    m_endHandled = true;
    m_connected = false;
    if (m_socket.state() == QAbstractSocket::ConnectedState) {
        m_socket.sendTextMessage(Terminal::endMessage());
        m_socket.close(QWebSocketProtocol::CloseCodeNormal);
    } else if (m_socket.state() != QAbstractSocket::UnconnectedState) {
        m_socket.abort();
    }
    notifyChanged();
}

void TerminalSession::sendData(const QByteArray &data) {
    if (data.isEmpty())
        return;
    if (m_phase == QLatin1String("live") && m_socket.state() == QAbstractSocket::ConnectedState) {
        m_socket.sendBinaryMessage(data);
    } else if (m_phase == QLatin1String("connecting") || m_phase == QLatin1String("reconnecting")
               || m_phase == QLatin1String("live")) {
        if (m_waiting.size() + data.size() <= Terminal::MaxWaiting)
            m_waiting.append(data);
    }
}

void TerminalSession::resize(int cols, int rows) {
    cols = std::clamp(cols, 2, 400);
    rows = std::clamp(rows, 1, 200);
    if (cols == m_cols && rows == m_rows)
        return;
    m_cols = cols;
    m_rows = rows;
    m_screen.resize(cols, rows);
    sendSize();
    notifyScreen();
}

void TerminalSession::sendSize() {
    if (m_phase != QLatin1String("live") || m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (m_cols == m_sentCols && m_rows == m_sentRows)
        return;
    m_sentCols = m_cols;
    m_sentRows = m_rows;
    m_socket.sendTextMessage(Terminal::resizeMessage(m_cols, m_rows));
}

void TerminalSession::restartQuiet() {
    m_quietTimer.start(Terminal::QuietLimitMs);
}

void TerminalSession::dialNow() {
    if (m_closed || !m_client || m_client->status() != GatewayClient::Status::Connected || m_dialing)
        return;
    if (m_phase == QLatin1String("ended") || m_phase == QLatin1String("stopped"))
        return;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        return;
    const int generation = ++m_generation;
    m_dialing = true;
    m_client->post(QStringLiteral("/api/auth/ws-ticket"), {}, {},
                   [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || m_closed)
            return;
        m_dialing = false;
        if (status != 200) {
            handleDialFailure(status);
            return;
        }
        const QString ticket = QJsonDocument::fromJson(body).object().value(QStringLiteral("ticket")).toString();
        if (ticket.isEmpty()) {
            handleDialFailure(status);
            return;
        }
        openSocket(ticket, generation, m_cols, m_rows);
    });
}

void TerminalSession::openSocket(const QString &ticket, int generation, int dialedCols, int dialedRows) {
    if (generation != m_generation || m_closed || !m_client)
        return;
    const QUrl url = Terminal::socketUrl(m_client->base(), ticket, m_session, dialedCols, dialedRows, m_shown);
    if (!url.isValid()) {
        handleDialFailure(0);
        return;
    }
    m_dialedCols = dialedCols;
    m_dialedRows = dialedRows;
    m_refused = 0;
    m_endHandled = false;
    m_connected = false;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    m_socket.open(QNetworkRequest(url));
}

void TerminalSession::handleDialFailure(int status) {
    m_dialing = false;
    if (m_closed)
        return;
    if (status == 404) {
        m_phase = QStringLiteral("stopped");
        m_ending = Terminal::Ending::Blocked;
        m_endingReason.clear();
        notifyChanged();
        return;
    }
    ++m_failures;
    if (m_phase == QLatin1String("live"))
        m_phase = QStringLiteral("reconnecting");
    if (m_phase == QLatin1String("connecting") && m_failures >= Terminal::GiveUpAfter) {
        m_phase = QStringLiteral("stopped");
        m_ending = Terminal::Ending::Unreachable;
        m_endingReason.clear();
        notifyChanged();
        return;
    }
    scheduleRetry();
    notifyChanged();
}

void TerminalSession::handleEnd() {
    m_dialing = false;
    m_quietTimer.stop();
    if (m_closed || m_endHandled)
        return;
    m_endHandled = true;
    int close = m_connected ? int(m_socket.closeCode()) : 0;
    if (close == 1005 || close == 0 || close < 0)
        close = 0;
    const std::optional<int> code = close ? std::optional<int>(close) : std::nullopt;
    const std::optional<int> refused = m_refused ? std::optional<int>(m_refused) : std::nullopt;
    const Terminal::EndingInfo info = Terminal::ending(code, m_socket.closeReason(), refused);
    if (info.kind == Terminal::Ending::Ended) {
        if (m_phase != QLatin1String("ended")) {
            m_phase = QStringLiteral("ended");
            m_ending = Terminal::Ending::Ended;
            m_exitCode.reset();
        }
        notifyChanged();
        return;
    }
    if (info.kind == Terminal::Ending::Retry) {
        if (m_phase == QLatin1String("ended"))
            return;
        ++m_failures;
        if (m_phase == QLatin1String("live"))
            m_phase = QStringLiteral("reconnecting");
        if (m_phase == QLatin1String("connecting") && m_failures >= Terminal::GiveUpAfter) {
            m_phase = QStringLiteral("stopped");
            m_ending = Terminal::Ending::Unreachable;
            m_endingReason.clear();
            notifyChanged();
            return;
        }
        if (m_socket.state() != QAbstractSocket::UnconnectedState)
            m_socket.abort();
        scheduleRetry();
        notifyChanged();
        return;
    }
    m_phase = QStringLiteral("stopped");
    m_ending = info.kind;
    m_endingReason = info.reason;
    notifyChanged();
}

void TerminalSession::scheduleRetry() {
    if (m_closed || m_retryTimer.isActive())
        return;
    m_retryTimer.start(Terminal::backoffMs(std::max(1, m_failures)));
}

TerminalPage::TerminalPage(QObject *parent) : QObject(parent) {
    m_noticeTimer.setSingleShot(true);
    m_noticeTimer.setInterval(3000);
    connect(&m_noticeTimer, &QTimer::timeout, this, [this] {
        if (m_notice.isEmpty())
            return;
        m_notice.clear();
        emit changed();
    });
}

TerminalPage::~TerminalPage() {
    m_loading = true;
    for (TerminalSession *session : std::as_const(m_tabs)) {
        session->pause();
        delete session;
    }
    m_tabs.clear();
}

void TerminalPage::setComputerName(const QString &name) {
    if (m_computerName == name)
        return;
    m_computerName = name;
    emit changed();
}

void TerminalPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
    if (!m_gateway.isEmpty() && m_tabs.isEmpty())
        loadGateway();
}

QJsonObject TerminalPage::saved() const {
    QJsonObject copy = m_saved;
    if (!m_gateway.isEmpty()) {
        QJsonObject state;
        state.insert(QStringLiteral("allowed"), m_allowed);
        QJsonArray sessions;
        QJsonArray names;
        for (TerminalSession *session : m_tabs) {
            sessions.append(session->sessionId());
            names.append(session->customName());
        }
        state.insert(QStringLiteral("sessions"), sessions);
        state.insert(QStringLiteral("names"), names);
        state.insert(QStringLiteral("tab"), m_current);
        copy.insert(m_gateway, state);
    }
    return copy;
}

void TerminalPage::saveCurrent() {
    if (m_loading)
        return;
    if (!m_gateway.isEmpty()) {
        QJsonObject state;
        state.insert(QStringLiteral("allowed"), m_allowed);
        QJsonArray sessions;
        QJsonArray names;
        for (TerminalSession *session : m_tabs) {
            sessions.append(session->sessionId());
            names.append(session->customName());
        }
        state.insert(QStringLiteral("sessions"), sessions);
        state.insert(QStringLiteral("names"), names);
        state.insert(QStringLiteral("tab"), m_current);
        m_saved.insert(m_gateway, state);
    }
    if (m_savedCallback)
        m_savedCallback();
}

void TerminalPage::setGateway(const QString &gateway) {
    if (m_gateway == gateway)
        return;
    const bool loading = m_loading;
    m_loading = true;
    if (!m_gateway.isEmpty())
        m_saved.insert(m_gateway, saved().value(m_gateway).toObject());
    for (TerminalSession *session : std::as_const(m_tabs)) {
        session->pause();
        delete session;
    }
    m_tabs.clear();
    m_gateway = gateway;
    m_current = 0;
    m_allowed = false;
    m_stage = QStringLiteral("consent");
    m_pasteAskLines = 0;
    m_pasteText.clear();
    m_notice.clear();
    if (!m_gateway.isEmpty())
        loadGateway();
    m_loading = loading;
    emit changed();
    emit screenChanged();
}

void TerminalPage::loadGateway() {
    if (m_gateway.isEmpty())
        return;
    const QJsonObject state = m_saved.value(m_gateway).toObject();
    m_allowed = state.value(QStringLiteral("allowed")).toBool(false);
    QStringList sessions;
    for (const QJsonValue &value : state.value(QStringLiteral("sessions")).toArray()) {
        const QString id = value.toString();
        if (Terminal::isSession(id) && !sessions.contains(id) && sessions.size() < Terminal::MaxTabs)
            sessions.append(id);
    }
    if (sessions.isEmpty())
        sessions.append(Terminal::newSession());
    const QJsonArray names = state.value(QStringLiteral("names")).toArray();
    const int selected = state.value(QStringLiteral("tab")).toInt(0);
    m_current = std::clamp(selected, 0, int(sessions.size()) - 1);
    const bool loading = m_loading;
    m_loading = true;
    for (int i = 0; i < sessions.size(); ++i) {
        TerminalSession *session = new TerminalSession(m_client, sessions.at(i));
        if (i < names.size())
            session->setCustomName(names.at(i).toString().trimmed().left(64));
        else
            session->setCustomName(QString());
        connectSession(session);
        m_tabs.append(session);
    }
    m_loading = loading;
    m_stage = m_allowed ? QStringLiteral("checking") : QStringLiteral("consent");
    m_saved.insert(m_gateway, saved().value(m_gateway).toObject());
}

void TerminalPage::connectSession(TerminalSession *session) {
    session->onChanged = [this] {
        if (!m_loading)
            emit changed();
    };
    session->onScreen = [this, session] {
        if (!m_loading && session == currentSession()) {
            emit screenChanged();
            emit changed();
        }
    };
    session->screen().copied = [this](const QString &text) {
        if (QGuiApplication::clipboard())
            QGuiApplication::clipboard()->setText(text);
        showNotice(tr("Copied by the Shell"));
    };
}

void TerminalPage::reset() {
    closePage();
    m_loading = true;
    if (!m_gateway.isEmpty())
        m_saved.insert(m_gateway, saved().value(m_gateway).toObject());
    for (TerminalSession *session : std::as_const(m_tabs)) {
        session->pause();
        delete session;
    }
    m_tabs.clear();
    m_gateway.clear();
    m_current = 0;
    m_allowed = false;
    m_stage = QStringLiteral("consent");
    m_pasteAskLines = 0;
    m_pasteText.clear();
    m_notice.clear();
    m_loading = false;
    emit changed();
    emit screenChanged();
}

void TerminalPage::connectionClosed() {
    ++m_checkGeneration;
    for (TerminalSession *session : std::as_const(m_tabs))
        session->pause();
    emit changed();
}

void TerminalPage::connectionReady() {
    if (!m_pageOpen || !m_allowed)
        return;
    if (m_stage == QLatin1String("terminal")) {
        startSessions(false);
    } else if (m_stage == QLatin1String("checking")) {
        checkAddOn();
    }
}

void TerminalPage::openPage() {
    m_pageOpen = true;
    ++m_checkGeneration;
    if (m_gateway.isEmpty()) {
        emit changed();
        return;
    }
    if (!m_allowed) {
        m_stage = QStringLiteral("consent");
        emit changed();
        return;
    }
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_stage = QStringLiteral("checking");
        emit changed();
        return;
    }
    checkAddOn();
}

void TerminalPage::closePage() {
    if (!m_pageOpen)
        return;
    m_pageOpen = false;
    ++m_checkGeneration;
    for (TerminalSession *session : std::as_const(m_tabs))
        session->pause();
    saveCurrent();
    emit changed();
}

void TerminalPage::checkAddOn() {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_stage = QStringLiteral("checking");
        emit changed();
        return;
    }
    m_stage = QStringLiteral("checking");
    emit changed();
    const int generation = ++m_checkGeneration;
    m_client->get(Terminal::statusPath(), {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_checkGeneration || !m_pageOpen || !m_allowed)
            return;
        const Terminal::AddOn addOn = Terminal::addOnFrom(status, body);
        if (addOn == Terminal::AddOn::NeedsUpdate) {
            m_stage = QStringLiteral("needs-add-on");
            emit changed();
            return;
        }
        m_stage = QStringLiteral("terminal");
        if (addOn == Terminal::AddOn::Unsupported) {
            for (TerminalSession *session : std::as_const(m_tabs))
                session->stopWithEnding(Terminal::Ending::Unsupported);
        } else if (addOn == Terminal::AddOn::Off) {
            for (TerminalSession *session : std::as_const(m_tabs))
                session->stopWithEnding(Terminal::Ending::Off);
        } else {
            startSessions(true);
        }
        emit changed();
    });
}

void TerminalPage::startSessions(bool all) {
    for (TerminalSession *session : std::as_const(m_tabs)) {
        if (session->phase() == QLatin1String("ended"))
            continue;
        if (!all && session->phase() == QLatin1String("stopped"))
            continue;
        if (session->phase() == QLatin1String("live"))
            continue;
        session->start();
    }
    emit changed();
}

void TerminalPage::turnOn() {
    if (m_allowed && m_stage != QLatin1String("off") && m_stage != QLatin1String("consent"))
        return;
    m_allowed = true;
    saveCurrent();
    if (m_client && m_client->status() == GatewayClient::Status::Connected)
        checkAddOn();
    else {
        m_stage = QStringLiteral("checking");
        emit changed();
    }
}

void TerminalPage::notNow() {
    if (m_stage != QLatin1String("consent"))
        return;
    m_stage = QStringLiteral("off");
    emit changed();
}

void TerminalPage::retryAddOn() {
    if (!m_allowed) {
        turnOn();
        return;
    }
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_stage = QStringLiteral("checking");
        emit changed();
        return;
    }
    checkAddOn();
}

QString TerminalPage::state() const {
    if (m_stage != QLatin1String("terminal"))
        return m_stage;
    TerminalSession *session = currentSession();
    return session ? session->phase() : QStringLiteral("connecting");
}

QString TerminalPage::ending() const {
    TerminalSession *session = currentSession();
    if (!session)
        return QString();
    if (session->phase() != QLatin1String("ended") && session->phase() != QLatin1String("stopped"))
        return QString();
    return Terminal::endingName(session->ending());
}

QString TerminalPage::endingReason() const {
    TerminalSession *session = currentSession();
    return session ? session->endingReason() : QString();
}

bool TerminalPage::hasExitCode() const {
    TerminalSession *session = currentSession();
    return session && session->hasExitCode();
}

int TerminalPage::exitCode() const {
    TerminalSession *session = currentSession();
    return session ? session->exitCode() : 0;
}

bool TerminalPage::endedHere() const {
    TerminalSession *session = currentSession();
    return session && session->endedHere();
}

QString TerminalPage::shell() const {
    TerminalSession *session = currentSession();
    return session ? session->shell() : QString();
}

QString TerminalPage::terminalTitle() const {
    TerminalSession *session = currentSession();
    if (!session)
        return QString();
    const QString name = session->screen().title().trimmed();
    return name.isEmpty() ? session->shell() : name;
}

QVariantList TerminalPage::tabs() const {
    QVariantList list;
    for (int i = 0; i < m_tabs.size(); ++i) {
        TerminalSession *session = m_tabs.at(i);
        QVariantMap tab;
        tab.insert(QStringLiteral("id"), session->sessionId());
        tab.insert(QStringLiteral("title"), session->customName().isEmpty() ? session->displayTitle(i + 1)
                                                                             : session->customName());
        tab.insert(QStringLiteral("current"), i == m_current);
        tab.insert(QStringLiteral("phase"), session->phase());
        tab.insert(QStringLiteral("running"), session->phase() == QLatin1String("live")
                                             || session->phase() == QLatin1String("connecting")
                                             || session->phase() == QLatin1String("reconnecting"));
        list.append(tab);
    }
    return list;
}

bool TerminalPage::live() const {
    return m_stage == QLatin1String("terminal") && currentSession() && currentSession()->live();
}

TerminalSession *TerminalPage::currentSession() const {
    return m_current >= 0 && m_current < m_tabs.size() ? m_tabs.at(m_current) : nullptr;
}

Terminal::Screen *TerminalPage::currentScreen() const {
    TerminalSession *session = currentSession();
    return session ? &session->screen() : nullptr;
}

bool TerminalPage::currentTabRunning() const {
    TerminalSession *session = currentSession();
    return session && (session->phase() == QLatin1String("live") || session->phase() == QLatin1String("connecting")
                       || session->phase() == QLatin1String("reconnecting"));
}

QString TerminalPage::allText() const {
    Terminal::Screen *screen = currentScreen();
    return screen ? screen->allText() : QString();
}

void TerminalPage::newTab() {
    if (!canAddTab())
        return;
    TerminalSession *session = new TerminalSession(m_client, Terminal::newSession());
    connectSession(session);
    m_tabs.append(session);
    m_current = int(m_tabs.size()) - 1;
    saveCurrent();
    emit changed();
    emit screenChanged();
    if (m_pageOpen && m_allowed && m_stage == QLatin1String("terminal") && m_client
        && m_client->status() == GatewayClient::Status::Connected)
        session->start();
}

void TerminalPage::closeTab(int index) {
    if (index < 0 || index >= m_tabs.size() || m_tabs.size() <= 1)
        return;
    TerminalSession *session = m_tabs.takeAt(index);
    session->endForClose();
    session->deleteLater();
    if (m_current > index)
        --m_current;
    if (m_current >= m_tabs.size())
        m_current = int(m_tabs.size()) - 1;
    saveCurrent();
    emit changed();
    emit screenChanged();
}

void TerminalPage::selectTab(int index) {
    if (index < 0 || index >= m_tabs.size() || index == m_current)
        return;
    m_current = index;
    saveCurrent();
    emit changed();
    emit screenChanged();
}

void TerminalPage::renameTab(int index, const QString &name) {
    if (index < 0 || index >= m_tabs.size())
        return;
    const QString trimmed = name.trimmed().left(64);
    TerminalSession *session = m_tabs.at(index);
    if (session->customName() == trimmed)
        return;
    session->setCustomName(trimmed);
    saveCurrent();
    emit changed();
}

void TerminalPage::moveTab(int from, int to) {
    if (from < 0 || from >= m_tabs.size() || to < 0 || to >= m_tabs.size() || from == to)
        return;
    TerminalSession *front = currentSession();
    m_tabs.move(from, to);
    for (int i = 0; i < m_tabs.size(); ++i)
        if (m_tabs.at(i) == front) {
            m_current = i;
            break;
        }
    saveCurrent();
    emit changed();
    emit screenChanged();
}

void TerminalPage::endShell() {
    if (TerminalSession *session = currentSession())
        session->endShell();
}

void TerminalPage::newShell() {
    if (TerminalSession *session = currentSession()) {
        session->newShell();
        saveCurrent();
        emit changed();
        emit screenChanged();
    }
}

void TerminalPage::openHere() {
    if (TerminalSession *session = currentSession())
        session->reclaim();
}

void TerminalPage::tryAgain() {
    if (TerminalSession *session = currentSession())
        session->retryStopped();
}

void TerminalPage::copyAll() {
    Terminal::Screen *screen = currentScreen();
    if (!screen)
        return;
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(screen->allText());
    showNotice(tr("Copied"));
}

void TerminalPage::requestPaste() {
    Terminal::Screen *screen = currentScreen();
    if (!screen || !live() || !QGuiApplication::clipboard())
        return;
    const QString text = QGuiApplication::clipboard()->text();
    if (text.isEmpty())
        return;
    if (Terminal::pasteAsks(text, screen->bracketedPaste())) {
        m_pasteText = text;
        m_pasteAskLines = Terminal::pasteLines(text);
        emit changed();
        return;
    }
    sendPaste(text);
}

void TerminalPage::confirmPaste() {
    if (m_pasteAskLines <= 0)
        return;
    const QString text = m_pasteText;
    m_pasteText.clear();
    m_pasteAskLines = 0;
    sendPaste(text);
    emit changed();
}

void TerminalPage::cancelPaste() {
    if (m_pasteAskLines <= 0)
        return;
    m_pasteText.clear();
    m_pasteAskLines = 0;
    emit changed();
}

void TerminalPage::sendPaste(const QString &text) {
    Terminal::Screen *screen = currentScreen();
    TerminalSession *session = currentSession();
    if (!screen || !session)
        return;
    session->sendData(Terminal::encodePaste(text, screen->bracketedPaste()));
}

void TerminalPage::sendKey(Terminal::Key key, bool shift, bool ctrl, bool alt) {
    TerminalSession *session = currentSession();
    Terminal::Screen *screen = currentScreen();
    if (!session || !screen)
        return;
    session->sendData(Terminal::encode(key, shift, ctrl, alt, screen->appCursorKeys()));
}

void TerminalPage::sendText(const QString &text, bool ctrl, bool alt) {
    TerminalSession *session = currentSession();
    if (!session || text.isEmpty())
        return;
    if (ctrl) {
        for (const QChar c : text) {
            const auto code = Terminal::control(c);
            if (code)
                session->sendData(QByteArray(1, char(*code)));
        }
        return;
    }
    session->sendData(Terminal::encodeText(text, alt));
}

void TerminalPage::setViewSize(int cols, int rows) {
    cols = std::clamp(cols, 2, 400);
    rows = std::clamp(rows, 1, 200);
    bool changed = false;
    for (TerminalSession *session : std::as_const(m_tabs)) {
        if (session->screen().cols() != cols || session->screen().rows() != rows) {
            session->resize(cols, rows);
            changed = true;
        }
    }
    if (changed)
        emit screenChanged();
}

void TerminalPage::showNotice(const QString &notice) {
    m_notice = notice;
    m_noticeTimer.start();
    emit changed();
}

void TerminalPage::clearNotice() {
    if (m_notice.isEmpty())
        return;
    m_notice.clear();
    m_noticeTimer.stop();
    emit changed();
}

TerminalCanvas::TerminalCanvas(QQuickItem *parent) : QQuickPaintedItem(parent), m_font(QStringLiteral("monospace"), 12) {
    setAntialiasing(true);
    setAcceptedMouseButtons(Qt::AllButtons);
    setFlag(QQuickItem::ItemAcceptsInputMethod, true);
}

void TerminalCanvas::setPage(TerminalPage *page) {
    if (m_page == page)
        return;
    if (m_page) {
        disconnect(m_page, nullptr, this, nullptr);
    }
    m_page = page;
    if (m_page) {
        connect(m_page, &TerminalPage::changed, this, [this] {
            updateSize();
            if (m_page)
                m_page->setViewSize(m_cols, m_rows);
            clampScroll();
            update();
        });
        connect(m_page, &TerminalPage::screenChanged, this, [this] {
            clampScroll();
            update();
        });
    }
    updateSize();
    if (m_page)
        m_page->setViewSize(m_cols, m_rows);
    emit pageChanged();
    emit viewChanged();
    update();
}

void TerminalCanvas::setFont(const QFont &font) {
    if (m_font == font)
        return;
    m_font = font;
    emit fontChanged();
    updateSize();
    if (m_page)
        m_page->setViewSize(m_cols, m_rows);
    update();
}

void TerminalCanvas::updateSize() {
    const QFontMetricsF fm(m_font);
    m_cellWidth = std::max<qreal>(1.0, fm.horizontalAdvance(QLatin1Char('M')));
    m_cellHeight = std::max<qreal>(1.0, fm.lineSpacing());
    const int cols = std::max(2, int(width() / m_cellWidth));
    const int rows = std::max(1, int(height() / m_cellHeight));
    if (cols == m_cols && rows == m_rows)
        return;
    m_cols = cols;
    m_rows = rows;
    if (m_page)
        m_page->setViewSize(cols, rows);
}

void TerminalCanvas::clampScroll() {
    Terminal::Screen *screen = m_page ? m_page->currentScreen() : nullptr;
    const int maxScroll = screen ? std::max(0, screen->totalLines() - std::max(1, m_rows)) : 0;
    const int clamped = std::clamp(m_scroll, 0, maxScroll);
    if (clamped != m_scroll) {
        m_scroll = clamped;
        emit viewChanged();
    }
}

void TerminalCanvas::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickPaintedItem::geometryChange(now, before);
    updateSize();
    clampScroll();
    update();
}

void TerminalCanvas::paint(QPainter *painter) {
    painter->setClipRect(boundingRect());
    painter->fillRect(boundingRect(), Terminal::toColor(Terminal::Background));
    if (!m_page)
        return;
    updateSize();
    Terminal::Screen *screen = m_page->currentScreen();
    if (!screen || m_cols < 1 || m_rows < 1)
        return;
    const QFontMetricsF fm(m_font);
    const qreal baselineOffset = (m_cellHeight - fm.height()) / 2 + fm.ascent();
    const int total = screen->totalLines();
    const int maxScroll = std::max(0, total - m_rows);
    if (m_scroll > maxScroll)
        m_scroll = maxScroll;
    const int viewBottom = total - m_scroll;
    const int viewTop = viewBottom - m_rows;
    const bool showCursor = screen->cursorVisible() && m_scroll == 0 && m_page->live();
    const int cursorX = screen->cursorX();
    const int cursorY = screen->cursorY();

    painter->setRenderHint(QPainter::TextAntialiasing, true);
    for (int row = 0; row < m_rows; ++row) {
        const int lineIndex = viewTop + row;
        const qreal y = row * m_cellHeight;
        if (lineIndex < 0 || lineIndex >= total)
            continue;
        const QVector<Terminal::Cell> &line = screen->lineAt(lineIndex);
        const int cursorRow = showCursor && lineIndex == viewTop + cursorY ? row : -1;
        for (int col = 0; col < m_cols; ++col) {
            const Terminal::Cell cell = col < line.size() ? line.at(col) : Terminal::Cell();
            int fg = 0;
            int bg = 0;
            Terminal::resolve(cell.style, &fg, &bg);
            if (bg != Terminal::Background)
                painter->fillRect(QRectF(col * m_cellWidth, y, m_cellWidth, m_cellHeight), Terminal::toColor(bg));
        }
        if (cursorRow >= 0 && cursorX >= 0 && cursorX < m_cols) {
            painter->fillRect(QRectF(cursorX * m_cellWidth, y, m_cellWidth, m_cellHeight),
                              Terminal::toColor(Terminal::Foreground));
        }
        int lastFlags = -1;
        for (int col = 0; col < m_cols; ++col) {
            const Terminal::Cell cell = col < line.size() ? line.at(col) : Terminal::Cell();
            if (cell.text.isEmpty() || cell.style.has(Terminal::CellStyle::Hidden))
                continue;
            int fg = 0;
            int bg = 0;
            Terminal::resolve(cell.style, &fg, &bg);
            const bool onCursor = cursorRow >= 0 && col == cursorX;
            const int flags = cell.style.flags;
            if (flags != lastFlags) {
                QFont font = m_font;
                font.setBold(cell.style.has(Terminal::CellStyle::Bold));
                font.setItalic(cell.style.has(Terminal::CellStyle::Italic));
                font.setUnderline(cell.style.has(Terminal::CellStyle::Underline));
                font.setStrikeOut(cell.style.has(Terminal::CellStyle::Strike));
                painter->setFont(font);
                lastFlags = flags;
            }
            painter->setPen(Terminal::toColor(onCursor ? bg : fg));
            painter->drawText(QPointF(col * m_cellWidth, y + baselineOffset), cell.text);
        }
    }
}

void TerminalCanvas::keyPressEvent(QKeyEvent *event) {
    if (!m_page) {
        QQuickPaintedItem::keyPressEvent(event);
        return;
    }
    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool shift = mods.testFlag(Qt::ShiftModifier);
    const bool ctrl = mods.testFlag(Qt::ControlModifier);
    const bool alt = mods.testFlag(Qt::AltModifier);
    const int key = event->key();
    if (ctrl && shift && key == Qt::Key_C) {
        m_page->copyAll();
        event->accept();
        return;
    }
    if (ctrl && shift && key == Qt::Key_V) {
        m_page->requestPaste();
        event->accept();
        return;
    }
    if (shift && !ctrl && !alt && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        m_scroll += key == Qt::Key_PageUp ? std::max(1, m_rows / 2) : -std::max(1, m_rows / 2);
        clampScroll();
        emit viewChanged();
        update();
        event->accept();
        return;
    }
    if (!m_page->live()) {
        event->ignore();
        return;
    }
    auto mapped = [](int k) -> std::optional<Terminal::Key> {
        switch (k) {
        case Qt::Key_Up: return Terminal::Key::Up;
        case Qt::Key_Down: return Terminal::Key::Down;
        case Qt::Key_Right: return Terminal::Key::Right;
        case Qt::Key_Left: return Terminal::Key::Left;
        case Qt::Key_Home: return Terminal::Key::Home;
        case Qt::Key_End: return Terminal::Key::End;
        case Qt::Key_PageUp: return Terminal::Key::PageUp;
        case Qt::Key_PageDown: return Terminal::Key::PageDown;
        case Qt::Key_Insert: return Terminal::Key::Insert;
        case Qt::Key_Delete: return Terminal::Key::Delete;
        case Qt::Key_Backspace: return Terminal::Key::Backspace;
        case Qt::Key_Tab: return Terminal::Key::Tab;
        case Qt::Key_Backtab: return Terminal::Key::Tab;
        case Qt::Key_Return:
        case Qt::Key_Enter: return Terminal::Key::Enter;
        case Qt::Key_Escape: return Terminal::Key::Escape;
        case Qt::Key_F1: return Terminal::Key::F1;
        case Qt::Key_F2: return Terminal::Key::F2;
        case Qt::Key_F3: return Terminal::Key::F3;
        case Qt::Key_F4: return Terminal::Key::F4;
        case Qt::Key_F5: return Terminal::Key::F5;
        case Qt::Key_F6: return Terminal::Key::F6;
        case Qt::Key_F7: return Terminal::Key::F7;
        case Qt::Key_F8: return Terminal::Key::F8;
        case Qt::Key_F9: return Terminal::Key::F9;
        case Qt::Key_F10: return Terminal::Key::F10;
        case Qt::Key_F11: return Terminal::Key::F11;
        case Qt::Key_F12: return Terminal::Key::F12;
        default: return std::nullopt;
        }
    };
    if (const auto special = mapped(key)) {
        const bool shiftTab = key == Qt::Key_Backtab || (key == Qt::Key_Tab && shift);
        m_page->sendKey(*special, shiftTab || (shift && key != Qt::Key_Backtab), ctrl, alt);
        event->accept();
        return;
    }
    if (ctrl) {
        QChar c;
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
            c = QChar('a' + (key - Qt::Key_A));
        else if (!event->text().isEmpty())
            c = event->text().at(0);
        else {
            switch (key) {
            case Qt::Key_BracketLeft: c = QLatin1Char('['); break;
            case Qt::Key_Backslash: c = QLatin1Char('\\'); break;
            case Qt::Key_BracketRight: c = QLatin1Char(']'); break;
            case Qt::Key_AsciiCircum: c = QLatin1Char('^'); break;
            case Qt::Key_Underscore: c = QLatin1Char('_'); break;
            case Qt::Key_Slash: c = QLatin1Char('/'); break;
            case Qt::Key_Question: c = QLatin1Char('?'); break;
            case Qt::Key_Space: c = QLatin1Char(' '); break;
            default:
                if (key >= Qt::Key_0 && key <= Qt::Key_9)
                    c = QChar('0' + (key - Qt::Key_0));
                break;
            }
        }
        if (!c.isNull())
            m_page->sendText(QString(c), true, false);
        event->accept();
        return;
    }
    if (!event->text().isEmpty()) {
        m_page->sendText(event->text(), false, alt);
        event->accept();
        return;
    }
    if (key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde) {
        m_page->sendText(QString(QChar(key)), false, alt);
        event->accept();
    }
}

void TerminalCanvas::inputMethodEvent(QInputMethodEvent *event) {
    if (m_page && !event->commitString().isEmpty())
        m_page->sendText(event->commitString());
    event->accept();
}

void TerminalCanvas::mousePressEvent(QMouseEvent *event) {
    forceActiveFocus();
    event->accept();
}

void TerminalCanvas::wheelEvent(QWheelEvent *event) {
    if (!m_page) {
        QQuickPaintedItem::wheelEvent(event);
        return;
    }
    const QPoint delta = event->angleDelta();
    const int amount = delta.y() != 0 ? delta.y() : delta.x();
    if (amount != 0) {
        m_scroll += amount > 0 ? 3 : -3;
        clampScroll();
        emit viewChanged();
        update();
        event->accept();
    } else {
        QQuickPaintedItem::wheelEvent(event);
    }
}

namespace Terminal {
void registerTypes() {
    qmlRegisterType<TerminalCanvas>("Lookout", 1, 0, "TerminalCanvas");
}
} // namespace Terminal
