// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "screen.h"

#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QWheelEvent>
#include <QWebSocketProtocol>
#include <QInputMethodEvent>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <zlib.h>

namespace Screen {

namespace {
QString jsonStr(const QJsonObject &object, const QString &key) {
    const QJsonValue value = object.value(key);
    return value.isString() ? value.toString() : QString();
}
bool jsonBool(const QJsonObject &object, const QString &key) {
    const QJsonValue value = object.value(key);
    return value.isBool() && value.toBool();
}
std::optional<double> jsonNum(const QJsonObject &object, const QString &key) {
    const QJsonValue value = object.value(key);
    if (value.isDouble()) {
        const double d = value.toDouble();
        return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
    }
    if (value.isString()) {
        bool ok = false;
        const double d = value.toString().toDouble(&ok);
        if (ok && std::isfinite(d))
            return d;
    }
    return std::nullopt;
}
QString trimmedSpaces(const QString &text) {
    int start = 0, end = text.size();
    auto space = [](QChar c) { return c == QLatin1Char('\t') || c.category() == QChar::Separator_Space; };
    while (start < end && space(text.at(start)))
        ++start;
    while (end > start && space(text.at(end - 1)))
        --end;
    return text.mid(start, end - start);
}
QString encodeQuery(const QString &value) {
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}
QByteArray be16(int value) {
    const int clamped = std::clamp(value, 0, 65535);
    QByteArray out(2, '\0');
    out[0] = char((clamped >> 8) & 0xff);
    out[1] = char(clamped & 0xff);
    return out;
}
QByteArray be32(quint32 value) {
    QByteArray out(4, '\0');
    out[0] = char((value >> 24) & 0xff);
    out[1] = char((value >> 16) & 0xff);
    out[2] = char((value >> 8) & 0xff);
    out[3] = char(value & 0xff);
    return out;
}
QString stamp(double value) {
    if (std::abs(value) < 9e15 && std::round(value) == value)
        return QString::number(qint64(value));
    return QString::number(value, 'g', 15);
}
bool startsWithNoCase(const QString &text, const QString &prefix) {
    return text.startsWith(prefix, Qt::CaseInsensitive);
}
} // namespace

bool isUnavailable(int code, const QString &message) {
    if (code == -32601)
        return true;
    const QString lower = message.toLower();
    return lower.contains(QLatin1String("method not found")) || lower.contains(QLatin1String("unknown method"));
}

QString viewerHash(const QString &id) {
    return QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
}

bool holds(const std::optional<Lease> &lease, const QString &viewerId) {
    return lease && !viewerId.isEmpty() && lease->holder == Holder::Human && lease->viewerHash == viewerHash(viewerId);
}

bool holdsHash(const std::optional<Lease> &lease, const QString &hash) {
    return lease && !hash.isEmpty() && lease->holder == Holder::Human && lease->viewerHash == hash;
}

Tone tone(bool unavailable, const std::optional<Status> &status, const QString &viewerId) {
    if (unavailable)
        return Tone::Unavailable;
    if (!status)
        return Tone::Unknown;
    if (!status->supported)
        return Tone::Unsupported;
    if (!status->installed)
        return Tone::Missing;
    if (!status->running)
        return Tone::Off;
    if (status->lease && status->lease->holder == Holder::Human)
        return holds(status->lease, viewerId) ? Tone::Human : Tone::Other;
    return Tone::Live;
}

std::pair<Kind, std::optional<Kind>> kindFor(Tone tone, std::optional<Kind> remembered) {
    switch (tone) {
    case Tone::Unsupported:
    case Tone::Unavailable:
        return {Kind::Screenshots, Kind::Screenshots};
    case Tone::Unknown:
        return {remembered.value_or(Kind::Unknown), std::nullopt};
    default:
        return {Kind::Live, Kind::Live};
    }
}

QString kindRaw(Kind kind) {
    switch (kind) {
    case Kind::Live: return QStringLiteral("live");
    case Kind::Screenshots: return QStringLiteral("screenshots");
    default: return QStringLiteral("unknown");
    }
}

std::optional<Kind> kindFromRaw(const QString &raw) {
    if (raw == QLatin1String("live"))
        return Kind::Live;
    if (raw == QLatin1String("screenshots"))
        return Kind::Screenshots;
    if (raw == QLatin1String("unknown"))
        return Kind::Unknown;
    return std::nullopt;
}

QString screenLabel(const Status *status) {
    if (!status)
        return {};
    QString geometry = status->geometry;
    const QStringList sides = geometry.split(QLatin1Char('x'));
    if (sides.size() == 2) {
        bool ok1 = false, ok2 = false;
        const uint a = sides.at(0).toUInt(&ok1);
        const uint b = sides.at(1).toUInt(&ok2);
        if (ok1 && ok2 && !sides.at(0).isEmpty() && !sides.at(1).isEmpty())
            geometry = QStringLiteral("%1×%2").arg(a).arg(b);
    }
    QString display = trimmedSpaces(status->display);
    if (display.size() > 1 && display.at(0) == QLatin1Char(':')) {
        bool digits = true;
        for (int i = 1; i < display.size(); ++i)
            if (!display.at(i).isDigit() && display.at(i) != QLatin1Char('.')) {
                digits = false;
                break;
            }
        if (digits)
            display.clear();
    }
    QStringList parts;
    if (!display.isEmpty())
        parts << display;
    if (!geometry.isEmpty())
        parts << geometry;
    return parts.join(QStringLiteral(" · "));
}

std::optional<QSize> sizeFromGeometry(const QString &geometry) {
    const QStringList parts = geometry.split(QLatin1Char('x'), Qt::SkipEmptyParts);
    if (parts.size() != 2)
        return std::nullopt;
    bool ok1 = false, ok2 = false;
    const int w = parts.at(0).toInt(&ok1);
    const int h = parts.at(1).toInt(&ok2);
    if (!ok1 || !ok2 || w <= 0 || h <= 0)
        return std::nullopt;
    return QSize(w, h);
}

QUrl displaySocketUrl(const QUrl &base, const QString &path, const QString &ticket) {
    if (path != QLatin1String("/api/display/ws") || ticket.isEmpty() || !base.isValid() || base.scheme().isEmpty())
        return {};
    const QString scheme = base.scheme().toLower();
    QString wsScheme;
    if (scheme == QLatin1String("https"))
        wsScheme = QStringLiteral("wss");
    else if (scheme == QLatin1String("http"))
        wsScheme = QStringLiteral("ws");
    else
        return {};
    QUrl url = base;
    url.setScheme(wsScheme);
    QString prefix = base.path();
    while (prefix.endsWith(QLatin1Char('/')))
        prefix.chop(1);
    url.setPath(prefix + path);
    url.setUserInfo(QString());
    url.setFragment(QString());
    url.setQuery(QStringLiteral("display_ticket=") + encodeQuery(ticket), QUrl::StrictMode);
    return url;
}

QString plain(const QString &text) {
    static const QRegularExpression oldHelper(QStringLiteral("dispatch[ \\x{00A0}]screen"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression oldPlugin(QStringLiteral("dispatch-screen"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression oldName(QStringLiteral("dispatch"), QRegularExpression::CaseInsensitiveOption);
    QString out = text;
    out.replace(oldHelper, QStringLiteral("Hermes HQ Screen"));
    out.replace(oldPlugin, QStringLiteral("hermes-hq-screen"));
    out.replace(oldName, QStringLiteral("Hermes HQ"));
    return out.trimmed();
}

QString sentence(const QString &text) {
    QString value = text.trimmed();
    while (value.endsWith(QLatin1Char('.')))
        value.chop(1);
    return value + QLatin1Char('.');
}

QString messageFor(int code, const QString &message) {
    if (code == -2)
        return ScreenPage::tr("The gateway took too long to answer.");
    if (code == -1 && message.contains(QLatin1String("not connected"), Qt::CaseInsensitive))
        return ScreenPage::tr("The connection to the gateway was lost.");
    const QString text = plain(message);
    if (text.isEmpty())
        return ScreenPage::tr("The gateway refused the request.");
    return text;
}

std::optional<Lease> parseLease(const QJsonValue &value) {
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    const QString holderText = jsonStr(object, QStringLiteral("holder"));
    Holder holder;
    if (holderText == QLatin1String("agent"))
        holder = Holder::Agent;
    else if (holderText == QLatin1String("human"))
        holder = Holder::Human;
    else
        return std::nullopt;
    const QString hash = jsonStr(object, QStringLiteral("viewer_hash"));
    const int epoch = qMax(0, jsonNum(object, QStringLiteral("epoch")).value_or(0.0) > 9e9
                                  ? 0 : int(jsonNum(object, QStringLiteral("epoch")).value_or(0.0)));
    return Lease{holder, hash.isEmpty() ? QString() : hash, epoch};
}

std::optional<Status> parseStatus(const QJsonValue &value) {
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    Status status;
    status.profileKey = jsonStr(object, QStringLiteral("profile_key"));
    status.supported = jsonBool(object, QStringLiteral("supported"));
    status.installed = jsonBool(object, QStringLiteral("installed"));
    status.running = jsonBool(object, QStringLiteral("running"));
    if (object.value(QStringLiteral("missing")).isArray()) {
        for (const QJsonValue &item : object.value(QStringLiteral("missing")).toArray())
            if (item.isString())
                status.missing.append(item.toString());
    }
    status.display = jsonStr(object, QStringLiteral("display"));
    status.geometry = jsonStr(object, QStringLiteral("geometry"));
    status.installCommand = jsonStr(object, QStringLiteral("install_command"));
    const QString blocker = jsonStr(object, QStringLiteral("blocker"));
    status.blocker = blocker.isEmpty() ? QString() : plain(blocker);
    status.placement = jsonStr(object, QStringLiteral("placement"));
    if (object.contains(QStringLiteral("lease")))
        status.lease = parseLease(object.value(QStringLiteral("lease")));
    return status;
}

std::optional<Observed> parseObserved(const QJsonValue &value) {
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    const auto status = parseStatus(value);
    const QString ticket = jsonStr(object, QStringLiteral("ticket"));
    const QString path = jsonStr(object, QStringLiteral("path"));
    const QString viewerId = jsonStr(object, QStringLiteral("viewer_id"));
    if (!status || ticket.isEmpty() || path.isEmpty() || viewerId.isEmpty())
        return std::nullopt;
    return Observed{*status, ticket, path, viewerId};
}

std::optional<MacScreen> parseMacScreen(const QJsonValue &health) {
    if (!health.isObject())
        return std::nullopt;
    const QJsonObject object = health.toObject();
    if (!object.value(QStringLiteral("installed")).isBool() || !jsonBool(object, QStringLiteral("installed")))
        return std::nullopt;
    const QJsonObject helper = object.value(QStringLiteral("helper")).toObject();
    const QJsonObject tcc = helper.value(QStringLiteral("tcc")).toObject();
    MacScreen screen;
    screen.control = jsonBool(object, QStringLiteral("control"));
    screen.inputReady = screen.control && jsonBool(tcc, QStringLiteral("events"));
    screen.locked = jsonBool(helper, QStringLiteral("locked"));
    screen.secureInput = jsonBool(helper, QStringLiteral("secure_input"));
    return screen;
}

QString readinessMessage(const QJsonObject *health, const std::optional<Status> &status) {
    const QJsonObject empty;
    const QJsonObject &h = health ? *health : empty;
    auto hstr = [&](const QString &key) { return jsonStr(h, key); };
    auto at = [&](const QString &key) { return h.value(key); };
    if (!health || !h.value(QStringLiteral("installed")).isBool() || !jsonBool(h, QStringLiteral("installed")))
        return ScreenPage::tr("The Mac screen plugin is not loaded in this gateway yet.");
    if (hstr(QStringLiteral("platform")) != QLatin1String("darwin"))
        return ScreenPage::tr("Live Mac screen sharing needs a Mac gateway.");
    const QJsonValue drift = at(QStringLiteral("drift"));
    if (!jsonBool(h, QStringLiteral("ok")) || !drift.isArray() || !drift.toArray().isEmpty())
        return ScreenPage::tr("The screen plugin could not verify compatibility with this Hermes version.");
    if (!jsonBool(h, QStringLiteral("enabled")))
        return ScreenPage::tr("Screen sharing is not enabled on the Mac yet.");
    const QString hblocker = hstr(QStringLiteral("blocker")).isEmpty() ? QString() : plain(hstr(QStringLiteral("blocker")));
    if (!hblocker.isEmpty())
        return hblocker;
    if (status && !status->blocker.isEmpty())
        return status->blocker;
    if (!status || !status->supported)
        return ScreenPage::tr("This bot does not have access to the Mac’s screen.");
    if (!status->installed || !status->missing.isEmpty() || !status->isMac())
        return ScreenPage::tr("This gateway has not finished loading the Mac screen setup.");
    const QJsonValue helperValue = at(QStringLiteral("helper"));
    if (!helperValue.isObject() || helperValue.toObject().isEmpty())
        return ScreenPage::tr("The Mac screen helper has not answered yet. Open Screen to start it.");
    const QJsonObject helper = helperValue.toObject();
    if (!jsonBool(helper, QStringLiteral("ok")))
        return ScreenPage::tr("The Mac screen helper has not reported a healthy status yet.");
    const QJsonObject tcc = helper.value(QStringLiteral("tcc")).toObject();
    if (!jsonBool(tcc, QStringLiteral("screen")))
        return ScreenPage::tr("Allow Screen Recording for Hermes HQ Screen on the Mac.");
    if (!jsonBool(h, QStringLiteral("control")))
        return ScreenPage::tr("Viewing is ready. Finish setup with Hermes to enable pointer, clicks, and typing.");
    if (!jsonBool(tcc, QStringLiteral("events")))
        return ScreenPage::tr("Allow Accessibility for Hermes HQ Screen on the Mac to use control.");
    if (jsonBool(helper, QStringLiteral("paused")))
        return ScreenPage::tr("Resume sharing from Hermes HQ Screen’s menu on the Mac.");
    const QString capture = jsonStr(helper, QStringLiteral("capture_error"));
    if (!capture.isEmpty())
        return plain(capture);
    if (!status->running)
        return ScreenPage::tr("The Mac screen helper is ready. Open Screen to start sharing.");
    return ScreenPage::tr("Viewing and control are ready. Open Screen, then press Take Control to use the pointer and keyboard.");
}

QJsonObject profileParams(const QString &profile) {
    return QJsonObject{{QStringLiteral("profile"), profile}};
}

QJsonObject observeParams(const QString &profile, const QString &viewerId) {
    QJsonObject out{{QStringLiteral("profile"), profile}};
    if (!viewerId.isEmpty())
        out.insert(QStringLiteral("viewer_id"), viewerId);
    return out;
}

QJsonObject acquireParams(const QString &profile, const QString &viewerId) {
    return QJsonObject{{QStringLiteral("profile"), profile}, {QStringLiteral("viewer_id"), viewerId}};
}

QJsonObject releaseParams(const QString &profile, const QString &viewerId, bool force) {
    QJsonObject out{{QStringLiteral("profile"), profile}};
    if (!viewerId.isEmpty())
        out.insert(QStringLiteral("viewer_id"), viewerId);
    if (force)
        out.insert(QStringLiteral("force"), true);
    return out;
}

bool shouldReclaim(const QString &priorHash, const QString &mintedHash, const std::optional<Lease> &lease, const QString &ownHash) {
    if (!lease || lease->holder != Holder::Human || lease->viewerHash.isEmpty() || lease->viewerHash == mintedHash)
        return false;
    return lease->viewerHash == priorHash || (!ownHash.isEmpty() && lease->viewerHash == ownHash);
}

std::optional<SavedHold> heldBefore(const std::optional<SavedHold> &saved, const std::optional<Lease> &lease, const QString &hash) {
    if (!saved || !lease || lease->holder != Holder::Human || lease->viewerHash != saved->hash)
        return std::nullopt;
    if (hash == saved->hash)
        return std::nullopt;
    return saved;
}

// ---- Keys

uint keysymFor(uint codePoint) {
    if ((codePoint >= 0x20 && codePoint <= 0x7E) || (codePoint >= 0xA0 && codePoint <= 0xFF))
        return codePoint;
    return 0x01000000u + codePoint;
}

uint keysym(Modifier modifier) {
    switch (modifier) {
    case Modifier::Shift: return 0xFFE1u;
    case Modifier::Ctrl: return 0xFFE3u;
    case Modifier::Alt: return 0xFFE9u;
    case Modifier::Meta: return 0xFFEBu;
    }
    return 0;
}

uint keysym(NamedKey key) {
    switch (key) {
    case NamedKey::Backspace: return 0xFF08u;
    case NamedKey::Tab: return 0xFF09u;
    case NamedKey::Enter: return 0xFF0Du;
    case NamedKey::Escape: return 0xFF1Bu;
    case NamedKey::Delete: return 0xFFFFu;
    case NamedKey::Left: return 0xFF51u;
    case NamedKey::Up: return 0xFF52u;
    case NamedKey::Right: return 0xFF53u;
    case NamedKey::Down: return 0xFF54u;
    case NamedKey::Home: return 0xFF50u;
    case NamedKey::End: return 0xFF57u;
    case NamedKey::PageUp: return 0xFF55u;
    case NamedKey::PageDown: return 0xFF56u;
    case NamedKey::F1: return 0xFFBEu;
    case NamedKey::F2: return 0xFFBFu;
    case NamedKey::F3: return 0xFFC0u;
    case NamedKey::F4: return 0xFFC1u;
    case NamedKey::F5: return 0xFFC2u;
    case NamedKey::F6: return 0xFFC3u;
    case NamedKey::F7: return 0xFFC4u;
    case NamedKey::F8: return 0xFFC5u;
    case NamedKey::F9: return 0xFFC6u;
    case NamedKey::F10: return 0xFFC7u;
    case NamedKey::F11: return 0xFFC8u;
    case NamedKey::F12: return 0xFFC9u;
    }
    return 0xFFBEu;
}

std::optional<NamedKey> namedKeyFromName(const QString &name) {
    const QString key = name.toLower();
    if (key == QLatin1String("backspace")) return NamedKey::Backspace;
    if (key == QLatin1String("tab")) return NamedKey::Tab;
    if (key == QLatin1String("enter") || key == QLatin1String("return")) return NamedKey::Enter;
    if (key == QLatin1String("escape") || key == QLatin1String("esc")) return NamedKey::Escape;
    if (key == QLatin1String("delete")) return NamedKey::Delete;
    if (key == QLatin1String("left")) return NamedKey::Left;
    if (key == QLatin1String("up")) return NamedKey::Up;
    if (key == QLatin1String("right")) return NamedKey::Right;
    if (key == QLatin1String("down")) return NamedKey::Down;
    if (key == QLatin1String("home")) return NamedKey::Home;
    if (key == QLatin1String("end")) return NamedKey::End;
    if (key == QLatin1String("pageup")) return NamedKey::PageUp;
    if (key == QLatin1String("pagedown")) return NamedKey::PageDown;
    if (key.size() >= 2 && key.startsWith(QLatin1Char('f'))) {
        bool ok = false;
        const int n = key.mid(1).toInt(&ok);
        if (ok && n >= 1 && n <= 12)
            return NamedKey(int(NamedKey::F1) + n - 1);
    }
    return std::nullopt;
}

QList<QByteArray> chord(uint key, const QSet<Modifier> &mods) {
    static const Modifier order[] = {Modifier::Shift, Modifier::Ctrl, Modifier::Alt, Modifier::Meta};
    QList<QByteArray> out;
    for (Modifier m : order)
        if (mods.contains(m))
            out.append(keyMessage(keysym(m), true));
    out.append(keyMessage(key, true));
    out.append(keyMessage(key, false));
    for (int i = 3; i >= 0; --i)
        if (mods.contains(order[i]))
            out.append(keyMessage(keysym(order[i]), false));
    return out;
}

QList<QByteArray> textEvents(const QString &text, const QSet<Modifier> &mods) {
    QList<QByteArray> out;
    for (int i = 0; i < text.size(); ++i) {
        uint cp = text.at(i).unicode();
        if (text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            ++i;
        }
        if (cp == 0x0D)
            continue;
        if (cp == 0x0A)
            out.append(chord(keysym(NamedKey::Enter), mods));
        else if (cp == 0x09)
            out.append(chord(keysym(NamedKey::Tab), mods));
        else
            out.append(chord(keysymFor(cp), mods));
    }
    return out;
}

std::optional<QByteArray> latin1(const QString &text) {
    QByteArray out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        uint cp = text.at(i).unicode();
        if (text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            cp = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            ++i;
        }
        if (cp > 0xFF)
            return std::nullopt;
        out.append(char(cp));
        if (out.size() > MaxCutText)
            return std::nullopt;
    }
    return out;
}

// ---- RFB client messages

QByteArray keyMessage(uint key, bool down) {
    QByteArray out;
    out.reserve(8);
    out.append(char(4));
    out.append(char(down ? 1 : 0));
    out.append(char(0));
    out.append(char(0));
    out.append(be32(key));
    return out;
}

QByteArray pointerMessage(int mask, int x, int y) {
    QByteArray out;
    out.reserve(6);
    out.append(char(5));
    out.append(char(mask & 0xff));
    out.append(be16(x));
    out.append(be16(y));
    return out;
}

QByteArray cutTextMessage(const QByteArray &bytes) {
    QByteArray out;
    out.reserve(8 + bytes.size());
    out.append(char(6));
    out.append(char(0));
    out.append(char(0));
    out.append(char(0));
    out.append(be32(quint32(bytes.size())));
    out.append(bytes);
    return out;
}

QByteArray setPixelFormatMessage() {
    static const unsigned char bytes[] = {0, 0, 0, 0, 32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0};
    return QByteArray(reinterpret_cast<const char *>(bytes), 20);
}

QByteArray setEncodingsMessage() {
    static const int encodings[] = {7, 1, 0, -25, -254, -224, -223, -308};
    QByteArray out;
    out.append(char(2));
    out.append(char(0));
    out.append(be16(8));
    for (int encoding : encodings)
        out.append(be32(quint32(encoding)));
    return out;
}

QByteArray updateRequestMessage(bool incremental, int width, int height) {
    QByteArray out;
    out.reserve(10);
    out.append(char(3));
    out.append(char(incremental ? 1 : 0));
    out.append(be16(0));
    out.append(be16(0));
    out.append(be16(width));
    out.append(be16(height));
    return out;
}

QString RfbError::logName() const {
    switch (kind) {
    case Kind::BadVersion: return QStringLiteral("bad-version");
    case Kind::NoSecurity: return QStringLiteral("no-security");
    case Kind::SecurityFailed: return QStringLiteral("security-failed");
    case Kind::BadSize: return QStringLiteral("bad-size");
    case Kind::UnknownMessage: return QStringLiteral("unknown-message");
    case Kind::UnknownEncoding: return QStringLiteral("unknown-encoding");
    case Kind::RectOutside: return QStringLiteral("rect-outside");
    case Kind::TooLong: return QStringLiteral("too-long");
    case Kind::Zlib: return QStringLiteral("zlib");
    case Kind::BadFilter: return QStringLiteral("bad-filter");
    case Kind::BadJpegs: return QStringLiteral("bad-jpegs");
    case Kind::Overflow: return QStringLiteral("overflow");
    }
    return QStringLiteral("rfb");
}

// ---- Framebuffer

std::optional<Framebuffer> Framebuffer::create(int width, int height) {
    if (width <= 0 || height <= 0 || width > MaxSide || height > MaxSide || qint64(width) * height * 4 > MaxBytes)
        return std::nullopt;
    QImage image(width, height, QImage::Format_RGB32);
    if (image.isNull())
        return std::nullopt;
    image.fill(Qt::black);
    return Framebuffer(std::move(image));
}

bool Framebuffer::contains(int x, int y, int w, int h) const {
    return x >= 0 && y >= 0 && w >= 0 && h >= 0 && x + w <= width() && y + h <= height();
}

void Framebuffer::writeRaw(int x, int y, int w, int rows, const uchar *source) {
    if (w <= 0 || rows <= 0)
        return;
    for (int row = 0; row < rows; ++row) {
        uchar *dst = m_image.scanLine(y + row) + x * 4;
        const uchar *src = source + qsizetype(row) * w * 4;
        std::memcpy(dst, src, size_t(w) * 4);
        for (int col = 0; col < w; ++col)
            dst[col * 4 + 3] = 0xff;
    }
}

void Framebuffer::copyRect(int x, int y, int w, int h, int fromX, int fromY) {
    if (w <= 0 || h <= 0)
        return;
    for (int i = 0; i < h; ++i) {
        const int row = y > fromY ? h - 1 - i : i;
        uchar *dst = m_image.scanLine(y + row) + x * 4;
        const uchar *src = m_image.constScanLine(fromY + row) + fromX * 4;
        std::memmove(dst, src, size_t(w) * 4);
    }
}

void Framebuffer::fill(int x, int y, int w, int h, uchar r, uchar g, uchar b) {
    if (w <= 0 || h <= 0)
        return;
    uchar *first = m_image.scanLine(y) + x * 4;
    for (int col = 0; col < w; ++col) {
        first[col * 4] = b;
        first[col * 4 + 1] = g;
        first[col * 4 + 2] = r;
        first[col * 4 + 3] = 0xff;
    }
    for (int row = 1; row < h; ++row)
        std::memcpy(m_image.scanLine(y + row) + x * 4, first, size_t(w) * 4);
}

void Framebuffer::writeRgb(int x, int y, int w, int h, const uchar *rgb) {
    if (w <= 0 || h <= 0)
        return;
    for (int row = 0; row < h; ++row) {
        uchar *dst = m_image.scanLine(y + row) + x * 4;
        const uchar *src = rgb + qsizetype(row) * w * 3;
        for (int col = 0; col < w; ++col) {
            dst[col * 4] = src[col * 3 + 2];
            dst[col * 4 + 1] = src[col * 3 + 1];
            dst[col * 4 + 2] = src[col * 3];
            dst[col * 4 + 3] = 0xff;
        }
    }
}

bool Framebuffer::drawJpeg(const QByteArray &data, int x, int y, int w, int h) {
    if (w <= 0 || h <= 0 || data.size() <= 3 || uchar(data.at(0)) != 0xFF || uchar(data.at(1)) != 0xD8)
        return false;
    QImage picture = QImage::fromData(data, "JPEG");
    if (picture.isNull() || picture.width() <= 0 || picture.height() <= 0)
        return false;
    if (picture.format() != QImage::Format_RGB32)
        picture = picture.convertToFormat(QImage::Format_RGB32);
    for (int row = 0; row < h; ++row) {
        const int sy = int(qint64(row) * picture.height() / h);
        const uchar *src = picture.constScanLine(sy);
        uchar *dst = m_image.scanLine(y + row) + x * 4;
        for (int col = 0; col < w; ++col) {
            const int sx = int(qint64(col) * picture.width() / w);
            const uchar *p = src + sx * 4;
            dst[col * 4] = p[0];
            dst[col * 4 + 1] = p[1];
            dst[col * 4 + 2] = p[2];
            dst[col * 4 + 3] = 0xff;
        }
    }
    return true;
}

QString Framebuffer::probe() const {
    static const double points[5][2] = {{0.25, 0.25}, {0.75, 0.25}, {0.5, 0.5}, {0.25, 0.75}, {0.75, 0.75}};
    QString out;
    for (const auto &point : points) {
        const int x = int(width() * point[0]);
        const int y = int(height() * point[1]);
        const uchar *p = m_image.constScanLine(y) + x * 4;
        out += QStringLiteral("%1%2%3")
                   .arg(p[0], 2, 16, QLatin1Char('0'))
                   .arg(p[1], 2, 16, QLatin1Char('0'))
                   .arg(p[2], 2, 16, QLatin1Char('0'));
    }
    return out;
}

// ---- RFB parser

RfbParser::RfbParser() {
    m_zlib = new z_stream[4]();
}

RfbParser::~RfbParser() {
    auto *streams = static_cast<z_stream *>(m_zlib);
    if (streams) {
        for (int i = 0; i < 4; ++i)
            if (streams[i].state)
                inflateEnd(&streams[i]);
        delete[] streams;
    }
}

RfbParser::Output RfbParser::feed(const QByteArray &data) {
    if (m_hadFailure)
        throw RfbError{RfbError::Kind::Overflow, QString(), 0};
    if (m_bytes.size() + data.size() > MaxBuffered)
        throw RfbError{RfbError::Kind::Overflow, QString(), 0};
    m_bytes.append(data);
    m_count = int(m_bytes.size());
    Output out;
    try {
        while (step(out)) {
        }
    } catch (const RfbError &) {
        m_hadFailure = true;
        throw;
    }
    if (m_head > 0) {
        m_bytes.remove(0, m_head);
        m_head = 0;
        m_count = int(m_bytes.size());
    }
    if (m_bytes.size() > MaxBuffered)
        throw RfbError{RfbError::Kind::Overflow, QString(), 0};
    return out;
}

bool RfbParser::step(Output &out) {
    switch (m_phase) {
    case Phase::Version: {
        if (available() < 12)
            return false;
        const QString line = QString::fromLatin1(m_bytes.constData() + m_head, 12);
        bool okMajor = false, okMinor = false;
        if (!line.startsWith(QLatin1String("RFB ")) || !line.endsWith(QLatin1Char('\n')) || line.size() != 12)
            throw RfbError{RfbError::Kind::BadVersion, QString(), 0};
        const int major = line.mid(4, 3).toInt(&okMajor);
        const int minorValue = line.mid(8, 3).toInt(&okMinor);
        if (!okMajor || !okMinor || !((major == 3 && minorValue >= 3) || major > 3))
            throw RfbError{RfbError::Kind::BadVersion, QString(), 0};
        m_head += 12;
        m_minor = (major > 3 || minorValue >= 8) ? 8 : (minorValue == 7 ? 7 : 3);
        out.send.append(QStringLiteral("RFB 003.00%1\n").arg(m_minor).toLatin1());
        m_phase = m_minor == 3 ? Phase::LegacySecurity : Phase::SecurityTypes;
        return true;
    }
    case Phase::SecurityTypes: {
        if (available() < 1)
            return false;
        const int n = u8(0);
        if (n == 0) {
            m_head += 1;
            m_phase = Phase::FailReason;
            return true;
        }
        if (available() < 1 + n)
            return false;
        bool offered = false;
        for (int i = 0; i < n; ++i)
            if (u8(1 + i) == 1)
                offered = true;
        m_head += 1 + n;
        if (!offered)
            throw RfbError{RfbError::Kind::NoSecurity, QString(), 0};
        out.send.append(QByteArray(1, char(1)));
        if (m_minor == 8)
            m_phase = Phase::SecurityResult;
        else {
            out.send.append(QByteArray(1, char(1)));
            m_phase = Phase::ServerInit;
        }
        return true;
    }
    case Phase::LegacySecurity: {
        if (available() < 4)
            return false;
        const quint32 kind = u32(0);
        m_head += 4;
        if (kind == 0) {
            m_phase = Phase::FailReason;
            return true;
        }
        if (kind != 1)
            throw RfbError{RfbError::Kind::NoSecurity, QString(), 0};
        out.send.append(QByteArray(1, char(1)));
        m_phase = Phase::ServerInit;
        return true;
    }
    case Phase::SecurityResult: {
        if (available() < 4)
            return false;
        const quint32 result = u32(0);
        m_head += 4;
        if (result != 0) {
            m_phase = Phase::FailReason;
            return true;
        }
        out.send.append(QByteArray(1, char(1)));
        m_phase = Phase::ServerInit;
        return true;
    }
    case Phase::FailReason: {
        if (available() < 4)
            return false;
        const quint32 length = u32(0);
        if (length > 4096)
            throw RfbError{RfbError::Kind::SecurityFailed, QString(), 0};
        if (quint32(available()) < 4 + length)
            return false;
        const QString reason = QString::fromUtf8(m_bytes.constData() + m_head + 4, int(length));
        m_head += 4 + int(length);
        throw RfbError{RfbError::Kind::SecurityFailed, reason, 0};
    }
    case Phase::ServerInit: {
        if (available() < 24)
            return false;
        const int width = u16(0);
        const int height = u16(2);
        const quint32 length = u32(20);
        if (length > 4096)
            throw RfbError{RfbError::Kind::TooLong, QString(), 0};
        if (quint32(available()) < 24 + length)
            return false;
        m_name = QString::fromUtf8(m_bytes.constData() + m_head + 24, int(length));
        m_head += 24 + int(length);
        auto fb = Framebuffer::create(width, height);
        if (!fb)
            throw RfbError{RfbError::Kind::BadSize, QString(), 0};
        m_fb = std::move(*fb);
        out.ready = true;
        out.width = width;
        out.height = height;
        out.name = m_name;
        out.send.append(setPixelFormatMessage());
        out.send.append(setEncodingsMessage());
        out.send.append(updateRequestMessage(false, width, height));
        m_phase = Phase::Message;
        return true;
    }
    case Phase::Message: {
        if (available() < 1)
            return false;
        const int type = u8(0);
        switch (type) {
        case 0: {
            if (available() < 4)
                return false;
            m_rectsLeft = u16(2);
            m_head += 4;
            if (m_rectsLeft == 0) {
                out.updates += 1;
            } else {
                m_midUpdate = true;
                m_phase = Phase::Rect;
            }
            return true;
        }
        case 1: {
            if (available() < 6)
                return false;
            const int n = u16(4);
            m_head += 6;
            m_skipLeft = qint64(n) * 6;
            m_phase = Phase::Skip;
            return true;
        }
        case 2:
            m_head += 1;
            return true;
        case 3: {
            if (available() < 8)
                return false;
            const quint32 length = u32(4);
            if (length > MaxBuffered)
                throw RfbError{RfbError::Kind::TooLong, QString(), 0};
            m_head += 8;
            m_skipLeft = length;
            m_phase = Phase::Skip;
            return true;
        }
        default:
            throw RfbError{RfbError::Kind::UnknownMessage, QString(), type};
        }
    }
    case Phase::Skip: {
        if (m_skipLeft == 0) {
            m_phase = Phase::Message;
            return true;
        }
        if (available() <= 0)
            return false;
        const qint64 taken = qMin<qint64>(m_skipLeft, available());
        m_head += int(taken);
        m_skipLeft -= taken;
        if (m_skipLeft == 0)
            m_phase = Phase::Message;
        return true;
    }
    case Phase::Rect:
        return rect(out);
    case Phase::RawRows: {
        const int rowBytes = m_rawW * 4;
        if (rowBytes == 0 || m_rawRow >= m_rawH) {
            endRect(out);
            return true;
        }
        const int rows = qMin(m_rawH - m_rawRow, available() / rowBytes);
        if (rows <= 0 || !m_fb)
            return false;
        m_fb->writeRaw(m_rawX, m_rawY + m_rawRow, m_rawW, rows,
                       reinterpret_cast<const uchar *>(m_bytes.constData() + m_head));
        m_head += rows * rowBytes;
        if (m_rawRow + rows >= m_rawH)
            endRect(out);
        else
            m_rawRow += rows;
        return true;
    }
    }
    return true;
}

void RfbParser::endRect(Output &out) {
    out.rects += 1;
    m_rectsLeft -= 1;
    if (m_rectsLeft <= 0)
        endUpdate(out);
    else
        m_phase = Phase::Rect;
}

void RfbParser::endUpdate(Output &out) {
    m_rectsLeft = 0;
    m_midUpdate = false;
    out.updates += 1;
    m_phase = Phase::Message;
}

bool RfbParser::rect(Output &out) {
    if (available() < 12 || !m_fb)
        return false;
    const int x = u16(0);
    const int y = u16(2);
    const int w = u16(4);
    const int h = u16(6);
    const qint32 encoding = qint32(u32(8));
    if (encoding == -224) {
        m_head += 12;
        out.rects += 1;
        endUpdate(out);
        return true;
    }
    if (encoding == -223 || encoding == -308) {
        int extra = 0;
        if (encoding == -308) {
            if (available() < 16)
                return false;
            extra = 4 + 16 * u8(12);
            if (available() < 12 + extra)
                return false;
        }
        m_head += 12 + extra;
        if (!(encoding == -308 && y != 0) && (w != m_fb->width() || h != m_fb->height())) {
            auto next = Framebuffer::create(w, h);
            if (!next)
                throw RfbError{RfbError::Kind::BadSize, QString(), 0};
            m_fb = std::move(*next);
            out.resized = true;
        }
        endRect(out);
        return true;
    }
    Framebuffer &fb = *m_fb;
    if (!fb.contains(x, y, w, h))
        throw RfbError{RfbError::Kind::RectOutside, QString(), 0};
    switch (encoding) {
    case 0:
        m_head += 12;
        m_rawX = x;
        m_rawY = y;
        m_rawW = w;
        m_rawH = h;
        m_rawRow = 0;
        m_phase = Phase::RawRows;
        return true;
    case 1: {
        if (available() < 16)
            return false;
        const int fromX = u16(12);
        const int fromY = u16(14);
        if (!fb.contains(fromX, fromY, w, h))
            throw RfbError{RfbError::Kind::RectOutside, QString(), 0};
        m_head += 16;
        fb.copyRect(x, y, w, h, fromX, fromY);
        endRect(out);
        return true;
    }
    case 7:
        return tight(out, fb, x, y, w, h);
    default:
        throw RfbError{RfbError::Kind::UnknownEncoding, QString(), encoding};
    }
}

std::optional<std::pair<int, int>> RfbParser::compact(int offset) const {
    if (available() <= offset)
        return std::nullopt;
    int value = u8(offset) & 0x7F;
    if ((u8(offset) & 0x80) == 0)
        return std::pair<int, int>{value, 1};
    if (available() <= offset + 1)
        return std::nullopt;
    value |= (u8(offset + 1) & 0x7F) << 7;
    if ((u8(offset + 1) & 0x80) == 0)
        return std::pair<int, int>{value, 2};
    if (available() <= offset + 2)
        return std::nullopt;
    return std::pair<int, int>{value | (u8(offset + 2) << 14), 3};
}

void RfbParser::resetStreams(int control) {
    auto *streams = static_cast<z_stream *>(m_zlib);
    for (int i = 0; i < 4; ++i) {
        if ((control & (1 << i)) && streams[i].state) {
            inflateEnd(&streams[i]);
            std::memset(&streams[i], 0, sizeof(z_stream));
        }
    }
}

QByteArray RfbParser::inflateStream(int index, const QByteArray &input, int count) {
    auto *streams = static_cast<z_stream *>(m_zlib);
    z_stream &z = streams[index];
    if (!z.state) {
        std::memset(&z, 0, sizeof(z_stream));
        if (inflateInit(&z) != Z_OK)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
    }
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    z.avail_in = uInt(input.size());
    QByteArray out(count, '\0');
    int filled = 0;
    while (filled < count) {
        z.next_out = reinterpret_cast<Bytef *>(out.data() + filled);
        z.avail_out = uInt(count - filled);
        const int before = int(z.avail_out);
        const int rc = inflate(&z, Z_NO_FLUSH);
        const int made = before - int(z.avail_out);
        filled += made;
        if (rc == Z_STREAM_END)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
        if (rc != Z_OK && rc != Z_BUF_ERROR)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
        if (made == 0 && z.avail_in == 0)
            break;
    }
    if (filled != count)
        throw RfbError{RfbError::Kind::Zlib, QString(), 0};
    // Consume any sync-flush marker still waiting; any output here is more pixels than the rect holds.
    uchar scratch[16];
    for (;;) {
        z.next_out = scratch;
        z.avail_out = 16;
        const int rc = inflate(&z, Z_NO_FLUSH);
        if (rc == Z_STREAM_END)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
        if (rc != Z_OK && rc != Z_BUF_ERROR)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
        if (z.avail_out < 16)
            throw RfbError{RfbError::Kind::Zlib, QString(), 0};
        if (z.avail_in == 0)
            break;
    }
    return out;
}

bool RfbParser::tight(Output &out, Framebuffer &fb, int x, int y, int w, int h) {
    if (available() < 13)
        return false;
    const int control = u8(12);
    const int kind = control >> 4;
    int at = 13;
    if (kind == 8) {
        if (available() < at + 3)
            return false;
        resetStreams(control);
        fb.fill(x, y, w, h, uchar(u8(at)), uchar(u8(at + 1)), uchar(u8(at + 2)));
        m_head += at + 3;
        endRect(out);
        return true;
    }
    if (kind == 9) {
        auto length = compact(at);
        if (!length)
            return false;
        if (length->first > MaxTight)
            throw RfbError{RfbError::Kind::TooLong, QString(), 0};
        at += length->second;
        if (available() < at + length->first)
            return false;
        resetStreams(control);
        const QByteArray jpeg = m_bytes.mid(m_head + at, length->first);
        const bool ok = fb.drawJpeg(jpeg, x, y, w, h);
        m_head += at + length->first;
        if (ok) {
            m_jpegRun = 0;
        } else {
            m_jpegRun += 1;
            m_failedJpegs += 1;
            if (m_jpegRun >= 3)
                throw RfbError{RfbError::Kind::BadJpegs, QString(), 0};
        }
        endRect(out);
        return true;
    }
    if (kind >= 8)
        throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
    const int stream = kind & 3;
    int filter = 0;
    QByteArray palette;
    if (kind & 4) {
        if (available() < at + 1)
            return false;
        filter = u8(at);
        at += 1;
    }
    int size = w * h * 3;
    switch (filter) {
    case 0:
    case 2:
        break;
    case 1: {
        if (available() < at + 1)
            return false;
        const int colours = u8(at) + 1;
        if (colours < 2)
            throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
        if (available() < at + 1 + colours * 3)
            return false;
        palette = m_bytes.mid(m_head + at + 1, colours * 3);
        at += 1 + colours * 3;
        size = colours == 2 ? (w + 7) / 8 * h : w * h;
        break;
    }
    default:
        throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
    }
    QByteArray data;
    if (size < 12) {
        if (available() < at + size)
            return false;
        resetStreams(control);
        data = m_bytes.mid(m_head + at, size);
        at += size;
    } else {
        auto length = compact(at);
        if (!length)
            return false;
        if (length->first > MaxTight)
            throw RfbError{RfbError::Kind::TooLong, QString(), 0};
        at += length->second;
        if (available() < at + length->first)
            return false;
        resetStreams(control);
        data = inflateStream(stream, m_bytes.mid(m_head + at, length->first), size);
        at += length->first;
    }
    m_head += at;
    QByteArray rgb;
    if (filter == 1) {
        const int colours = palette.size() / 3;
        rgb.resize(w * h * 3);
        if (colours == 2) {
            const int rowBytes = (w + 7) / 8;
            if (data.size() < rowBytes * h)
                throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
            for (int row = 0; row < h; ++row)
                for (int col = 0; col < w; ++col) {
                    const int index = (uchar(data.at(row * rowBytes + col / 8)) >> (7 - col % 8)) & 1;
                    const int dstAt = (row * w + col) * 3;
                    rgb[dstAt] = palette.at(index * 3);
                    rgb[dstAt + 1] = palette.at(index * 3 + 1);
                    rgb[dstAt + 2] = palette.at(index * 3 + 2);
                }
        } else {
            if (data.size() < w * h)
                throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
            for (int i = 0; i < w * h; ++i) {
                const int index = uchar(data.at(i));
                if (index >= colours)
                    throw RfbError{RfbError::Kind::BadFilter, QString(), 0};
                rgb[i * 3] = palette.at(index * 3);
                rgb[i * 3 + 1] = palette.at(index * 3 + 1);
                rgb[i * 3 + 2] = palette.at(index * 3 + 2);
            }
        }
    } else if (filter == 2) {
        rgb.resize(w * h * 3);
        for (int row = 0; row < h; ++row)
            for (int col = 0; col < w; ++col) {
                const int at3 = (row * w + col) * 3;
                for (int c = 0; c < 3; ++c) {
                    const int left = col > 0 ? uchar(rgb.at(at3 - 3 + c)) : 0;
                    const int up = row > 0 ? uchar(rgb.at(at3 - w * 3 + c)) : 0;
                    const int corner = row > 0 && col > 0 ? uchar(rgb.at(at3 - w * 3 - 3 + c)) : 0;
                    const int predicted = std::clamp(left + up - corner, 0, 255);
                    rgb[at3 + c] = char((uchar(data.at(at3 + c)) + predicted) & 0xff);
                }
            }
    } else {
        rgb = data;
    }
    if (w > 0 && h > 0)
        fb.writeRgb(x, y, w, h, reinterpret_cast<const uchar *>(rgb.constData()));
    endRect(out);
    return true;
}

// ---- Screenshot rules

bool isScreenshotTool(const QString &name) {
    return name.startsWith(QLatin1String("computer_use")) || name.startsWith(QLatin1String("browser_"));
}

QString savedScreenshot(const QString &text) {
    static const QRegularExpression re(QStringLiteral("screenshot (?:saved to|path:)\\s*(\\S+\\.(?:png|jpe?g|webp))"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(text);
    return match.hasMatch() ? match.captured(1) : QString();
}

QString multimodalToolImage(const QJsonValue &result) {
    if (result.isString())
        return savedScreenshot(result.toString());
    if (result.isArray()) {
        for (const QJsonValue &item : result.toArray()) {
            if (item.isString()) {
                const QString path = savedScreenshot(item.toString());
                if (!path.isEmpty())
                    return path;
            }
        }
        return {};
    }
    if (result.isObject()) {
        const QJsonObject record = result.toObject();
        for (const QJsonValue &partValue : record.value(QStringLiteral("content")).toArray()) {
            const QJsonObject part = partValue.toObject();
            const QJsonValue image = part.value(QStringLiteral("image_url"));
            QString value;
            if (image.isString())
                value = image.toString();
            else if (image.isObject() && image.toObject().value(QStringLiteral("url")).isString())
                value = image.toObject().value(QStringLiteral("url")).toString();
            if (startsWithNoCase(value, QStringLiteral("data:image/")))
                return value;
        }
        const QJsonValue meta = record.value(QStringLiteral("meta"));
        if (meta.isObject() && meta.toObject().value(QStringLiteral("screenshot_path")).isString())
            return meta.toObject().value(QStringLiteral("screenshot_path")).toString();
        if (record.value(QStringLiteral("screenshot_path")).isString())
            return record.value(QStringLiteral("screenshot_path")).toString();
        QStringList keys = record.keys();
        std::sort(keys.begin(), keys.end());
        for (const QString &key : keys) {
            if (record.value(key).isString()) {
                const QString path = savedScreenshot(record.value(key).toString());
                if (!path.isEmpty())
                    return path;
            }
        }
    }
    return {};
}

QString storedScreenshot(const QString &text) {
    const QString trimmed = text.trimmed();
    if (!trimmed.isEmpty() && (trimmed.startsWith(QLatin1Char('{')) || trimmed.startsWith(QLatin1Char('[')))) {
        const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
        if (doc.isObject())
            return multimodalToolImage(doc.object());
        if (doc.isArray())
            return multimodalToolImage(doc.array());
    }
    return savedScreenshot(text);
}

QString storedScreenshot(const QJsonValue &value) {
    if (value.isString())
        return storedScreenshot(value.toString());
    return multimodalToolImage(value);
}

QString liveSource(const QJsonValue &result, const QString &resultText, const QString &summary) {
    const QString direct = multimodalToolImage(result);
    if (!direct.isEmpty())
        return direct;
    if (!resultText.isEmpty()) {
        const QString found = storedScreenshot(resultText);
        if (!found.isEmpty())
            return found;
    }
    if (!summary.isEmpty())
        return storedScreenshot(summary);
    return {};
}

QString shotCaption(const QString &tool, const QJsonValue &args) {
    QJsonObject record;
    if (args.isObject())
        record = args.toObject();
    else if (args.isString())
        record = QJsonDocument::fromJson(args.toString().toUtf8()).object();
    const auto argStr = [&](const QString &key) { return record.value(key).isString() ? record.value(key).toString() : QString(); };
    if (tool.startsWith(QLatin1String("computer_use"))) {
        static const QHash<QString, QString> actions{
            {QStringLiteral("capture"), QStringLiteral("Looked at the screen")},
            {QStringLiteral("screenshot"), QStringLiteral("Looked at the screen")},
            {QStringLiteral("click"), QStringLiteral("Clicked")},
            {QStringLiteral("left_click"), QStringLiteral("Clicked")},
            {QStringLiteral("double_click"), QStringLiteral("Double-clicked")},
            {QStringLiteral("right_click"), QStringLiteral("Right-clicked")},
            {QStringLiteral("middle_click"), QStringLiteral("Clicked")},
            {QStringLiteral("type"), QStringLiteral("Typed")},
            {QStringLiteral("key"), QStringLiteral("Pressed keys")},
            {QStringLiteral("hotkey"), QStringLiteral("Pressed keys")},
            {QStringLiteral("press_key"), QStringLiteral("Pressed keys")},
            {QStringLiteral("scroll"), QStringLiteral("Scrolled")},
            {QStringLiteral("drag"), QStringLiteral("Dragged")},
            {QStringLiteral("move"), QStringLiteral("Moved the pointer")},
            {QStringLiteral("mouse_move"), QStringLiteral("Moved the pointer")},
            {QStringLiteral("zoom"), QStringLiteral("Zoomed in")},
            {QStringLiteral("wait"), QStringLiteral("Waited")},
        };
        const QString action = argStr(QStringLiteral("action")).toLower();
        const QString did = actions.value(action, QStringLiteral("Used the computer"));
        const QString app = argStr(QStringLiteral("app"));
        return app.isEmpty() ? did : QStringLiteral("%1 in %2").arg(did, app);
    }
    if (tool == QLatin1String("browser_navigate")) {
        const QString url = argStr(QStringLiteral("url"));
        static const QRegularExpression re(QStringLiteral("^[a-zA-Z][a-zA-Z0-9+.-]*://([^/?#]+)"));
        const auto match = re.match(url);
        if (match.hasMatch()) {
            QString authority = match.captured(1);
            const int at = authority.lastIndexOf(QLatin1Char('@'));
            if (at >= 0)
                authority = authority.mid(at + 1);
            QString host = authority;
            const int colon = authority.lastIndexOf(QLatin1Char(':'));
            if (colon >= 0 && !authority.startsWith(QLatin1Char('[')) || (colon >= 0 && authority.contains(QLatin1Char(']')) && colon > authority.lastIndexOf(QLatin1Char(']'))))
                host = authority.left(colon);
            host = host.toLower();
            if (!host.isEmpty()) {
                QString port;
                if (colon >= 0 && colon > authority.lastIndexOf(QLatin1Char(']'))) {
                    const QString digits = authority.mid(colon + 1);
                    bool ok = false;
                    const int p = digits.toInt(&ok);
                    if (ok && p > 0)
                        port = QStringLiteral(":%1").arg(p);
                }
                return QStringLiteral("Opened %1%2").arg(host, port);
            }
        }
        return QStringLiteral("Opened a page");
    }
    static const QHash<QString, QString> browser{
        {QStringLiteral("browser_vision"), QStringLiteral("Looked at the page")},
        {QStringLiteral("browser_screenshot"), QStringLiteral("Looked at the page")},
        {QStringLiteral("browser_click"), QStringLiteral("Clicked in the browser")},
        {QStringLiteral("browser_type"), QStringLiteral("Typed in the browser")},
        {QStringLiteral("browser_scroll"), QStringLiteral("Scrolled the page")},
        {QStringLiteral("browser_snapshot"), QStringLiteral("Read the page")},
        {QStringLiteral("browser_back"), QStringLiteral("Went back")},
    };
    return browser.value(tool, QStringLiteral("Used the browser"));
}

std::optional<QJsonObject> latestShot(const QJsonArray &rows) {
    QHash<QString, QJsonValue> callArgs;
    for (const QJsonValue &rowValue : rows) {
        const QJsonObject row = rowValue.toObject();
        for (const QJsonValue &callValue : row.value(QStringLiteral("tool_calls")).toArray()) {
            const QJsonObject call = callValue.toObject();
            const QJsonValue idValue = call.value(QStringLiteral("id"));
            const QString id = idValue.isString() ? idValue.toString() : QString();
            if (id.isEmpty())
                continue;
            const QJsonValue fn = call.value(QStringLiteral("function"));
            if (!fn.isObject())
                continue;
            const QJsonObject function = fn.toObject();
            if (!function.contains(QStringLiteral("arguments")))
                continue;
            callArgs.insert(id, function.value(QStringLiteral("arguments")));
        }
    }
    for (int index = int(rows.size()) - 1; index >= 0; --index) {
        const QJsonObject row = rows.at(index).toObject();
        if (row.value(QStringLiteral("role")).toString() != QLatin1String("tool"))
            continue;
        const QString tool = row.value(QStringLiteral("tool_name")).isString()
                                 ? row.value(QStringLiteral("tool_name")).toString()
                                 : (row.value(QStringLiteral("name")).isString() ? row.value(QStringLiteral("name")).toString() : QString());
        if (!isScreenshotTool(tool))
            continue;
        const QString src = storedScreenshot(row.value(QStringLiteral("content")));
        if (src.isEmpty())
            continue;
        const auto atValue = jsonNum(row, QStringLiteral("timestamp"));
        const QString callId = row.value(QStringLiteral("tool_call_id")).isString()
                                   ? row.value(QStringLiteral("tool_call_id")).toString() : QString();
        const QString id = callId.isEmpty() ? QStringLiteral("%1-%2").arg(tool, atValue ? stamp(*atValue) : QString::number(index)) : callId;
        QJsonValue args = row.value(QStringLiteral("args"));
        if (args.isUndefined() || args.isNull()) {
            if (!callId.isEmpty() && callArgs.contains(callId))
                args = callArgs.value(callId);
        }
        QJsonObject shot{{QStringLiteral("id"), id}, {QStringLiteral("src"), src},
                         {QStringLiteral("caption"), shotCaption(tool, args)}};
        if (atValue)
            shot.insert(QStringLiteral("at"), *atValue);
        return shot;
    }
    return std::nullopt;
}

QString shotAge(double at, double now) {
    const int seconds = int(std::round(std::clamp(now - at, 0.0, 4e9)));
    if (seconds < 10)
        return ScreenPage::tr("just now");
    if (seconds < 60)
        return ScreenPage::tr("%1 s ago").arg(seconds);
    if (seconds < 3600)
        return ScreenPage::tr("%1 min ago").arg(seconds / 60);
    if (seconds < 86400)
        return ScreenPage::tr("%1 h ago").arg(seconds / 3600);
    const QDateTime date = QDateTime::fromSecsSinceEpoch(qint64(at));
    return QLocale().toString(date, QStringLiteral("MMM d"));
}

int hostKind(const QStringList &paths) {
    static const QStringList macRoots{QStringLiteral("/Users/"), QStringLiteral("/Volumes/"), QStringLiteral("/private/"),
                                      QStringLiteral("/Applications/"), QStringLiteral("/opt/homebrew/")};
    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;
        if (startsWithNoCase(path, QStringLiteral("data:")) || startsWithNoCase(path, QStringLiteral("blob:"))
            || startsWithNoCase(path, QStringLiteral("http:")) || startsWithNoCase(path, QStringLiteral("https:")))
            continue;
        if (path.size() >= 3 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':')
            && (path.at(2) == QLatin1Char('\\') || path.at(2) == QLatin1Char('/')))
            return 2;
        if (path.contains(QLatin1Char('\\')))
            return 2;
        for (const QString &root : macRoots)
            if (path.startsWith(root))
                return 1;
    }
    return 0;
}

QString fallbackHeading(int, const QString &reasonName, const QString &, int host, const QString &) {
    if (reasonName == QLatin1String("unsupported")) {
        if (host == 2)
            return ScreenPage::tr("Live screen sharing isn’t available on the computer running Hermes");
        return ScreenPage::tr("Screen sharing isn’t set up on the computer running Hermes");
    }
    if (reasonName == QLatin1String("blocked"))
        return ScreenPage::tr("Screen sharing needs attention");
    return ScreenPage::tr("Screen needs a newer Hermes");
}

QString fallbackDetail(int, const QString &reasonName, const QString &name, int host, const QString &blocker) {
    if (reasonName == QLatin1String("unsupported"))
        return ScreenPage::tr("Instead, %1’s latest screenshot shows here and updates while the bot works.").arg(name);
    if (reasonName == QLatin1String("blocked")) {
        QString lead;
        const QString cleaned = plain(blocker);
        if (!cleaned.isEmpty())
            lead = sentence(cleaned) + QStringLiteral(" ");
        return ScreenPage::tr("%1Meanwhile, %2’s latest screenshot shows here.").arg(lead, name);
    }
    return ScreenPage::tr("Update Hermes on the computer running Hermes to watch live. Meanwhile, %1’s latest screenshot shows here.").arg(name);
}

QString encodedPathSegment(const QString &text) {
    // HistoryRequest.encodePathSegment: the URL path characters except "/?#", the rest as UTF-8 %XX.
    static const QString allowed = QStringLiteral("!$&'()*+,-.:;=@_~");
    const QByteArray utf8 = text.toUtf8();
    QString out;
    for (unsigned char byte : utf8) {
        const char c = char(byte);
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')
            || (byte < 0x80 && allowed.contains(QLatin1Char(c)))) {
            out += QLatin1Char(c);
        } else {
            out += QStringLiteral("%%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper();
        }
    }
    return out;
}

} // namespace Screen

ScreenDecoder::~ScreenDecoder() {
    delete m_parser;
}

void ScreenDecoder::start() {
    delete m_parser;
    m_parser = new Screen::RfbParser;
    m_mid = false;
}

void ScreenDecoder::feed(const QByteArray &data) {
    if (!m_parser)
        m_parser = new Screen::RfbParser;
    try {
        const Screen::RfbParser::Output out = m_parser->feed(data);
        for (const QByteArray &bytes : out.send)
            emit sendBytes(bytes);
        if (out.ready)
            emit ready(out.width, out.height, out.name);
        if (m_mid != m_parser->midUpdate()) {
            m_mid = m_parser->midUpdate();
            emit midUpdate(m_mid);
        }
        if (out.updates > 0 && m_parser->framebuffer()) {
            const QImage image = m_parser->framebuffer()->image();
            emit frame(image, image.width(), image.height(), out.resized);
        }
    } catch (const Screen::RfbError &error) {
        emit failed(error.logName());
    }
}
