// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "screen.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLocale>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSGImageNode>
#include <QUrlQuery>

namespace Screen {

std::optional<Lease> parseLease(const QJsonValue &value) {
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject o = value.toObject();
    const QString holder = o.value("holder").toString();
    if (holder != QLatin1String("agent") && holder != QLatin1String("human"))
        return std::nullopt;
    Lease lease;
    lease.holder = holder;
    lease.hash = o.value("viewer_hash").toString();
    lease.epoch = qMax(0, o.value("epoch").toInt());
    return lease;
}

std::optional<Status> parseStatus(const QJsonValue &value) {
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject o = value.toObject();
    Status s;
    s.profileKey = o.value("profile_key").toString();
    s.supported = o.value("supported").toBool();
    s.installed = o.value("installed").toBool();
    s.running = o.value("running").toBool();
    s.display = o.value("display").toString();
    s.geometry = o.value("geometry").toString();
    s.installCommand = o.value("install_command").toString();
    s.blocker = plain(o.value("blocker").toString());
    s.placement = o.value("placement").toString();
    s.lease = parseLease(o.value("lease"));
    return s;
}

QString viewerHash(const QString &id) {
    return QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
}

bool holds(const std::optional<Lease> &lease, const QString &hash) {
    return lease && !hash.isEmpty() && lease->holder == QLatin1String("human") && lease->hash == hash;
}

QString tone(bool isUnavailable, const std::optional<Status> &status, const QString &hash) {
    if (isUnavailable)
        return QStringLiteral("unavailable");
    if (!status)
        return QStringLiteral("unknown");
    if (!status->supported)
        return QStringLiteral("unsupported");
    if (!status->installed)
        return QStringLiteral("missing");
    if (!status->running)
        return QStringLiteral("off");
    if (status->lease && status->lease->holder == QLatin1String("human"))
        return holds(status->lease, hash) ? QStringLiteral("human") : QStringLiteral("other");
    return QStringLiteral("live");
}

QString kind(const QString &tone, const QString &remembered, QString *remember) {
    remember->clear();
    if (tone == QLatin1String("unsupported") || tone == QLatin1String("unavailable")) {
        *remember = QStringLiteral("screenshots");
        return *remember;
    }
    if (tone == QLatin1String("unknown"))
        return remembered;
    *remember = QStringLiteral("live");
    return *remember;
}

QString menuTitle(const QString &kind) {
    if (kind == QLatin1String("screenshots"))
        return QObject::tr("Latest Screenshots");
    if (kind == QLatin1String("live"))
        return QObject::tr("Watch Screen");
    return QObject::tr("View Screen");
}

QString screenLabel(const std::optional<Status> &status) {
    if (!status)
        return {};
    QString geometry = status->geometry;
    static const QRegularExpression size(QStringLiteral("^(\\d+)x(\\d+)$"));
    if (const auto m = size.match(geometry); m.hasMatch())
        geometry = m.captured(1) + QChar(0x00d7) + m.captured(2);
    QString display = status->display.trimmed();
    static const QRegularExpression xDisplay(QStringLiteral("^:[0-9.]+$"));
    if (xDisplay.match(display).hasMatch())
        display.clear();
    QStringList parts;
    for (const QString &p : {display, geometry})
        if (!p.isEmpty())
            parts << p;
    return parts.join(QStringLiteral(" · "));
}

QUrl socketUrl(const QUrl &base, const QString &path, const QString &ticket) {
    if (path != QLatin1String("/api/display/ws") || ticket.isEmpty())
        return {};
    QUrl url = base;
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("https"))
        url.setScheme(QStringLiteral("wss"));
    else if (scheme == QLatin1String("http"))
        url.setScheme(QStringLiteral("ws"));
    else
        return {};
    QString prefix = url.path();
    while (prefix.endsWith(QLatin1Char('/')))
        prefix.chop(1);
    url.setPath(prefix + path);
    url.setUserInfo(QString());
    url.setFragment(QString());
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("display_ticket"), QString::fromLatin1(QUrl::toPercentEncoding(ticket)));
    url.setQuery(query);
    return url;
}

QString plain(const QString &text) {
    QString out = text;
    static const QRegularExpression helper(QStringLiteral("dispatch[ \\x{00a0}]screen"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression plugin(QStringLiteral("dispatch-screen"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression name(QStringLiteral("dispatch"), QRegularExpression::CaseInsensitiveOption);
    out.replace(helper, QStringLiteral("Hermes HQ Screen"));
    out.replace(plugin, QStringLiteral("hermes-hq-screen"));
    out.replace(name, QStringLiteral("HQ"));
    return out.trimmed();
}

QString sentence(const QString &text) {
    QString out = text.trimmed();
    while (out.endsWith(QLatin1Char('.')))
        out.chop(1);
    return out + QLatin1Char('.');
}

bool unavailable(const QJsonObject &error) {
    if (error.value("code").toInt() == -32601)
        return true;
    const QString text = error.value("message").toString().toLower();
    return text.contains(QLatin1String("method not found")) || text.contains(QLatin1String("unknown method"));
}

bool shouldReclaim(const QString &priorHash, const QString &mintedHash, const std::optional<Lease> &lease, const QString &ownHash) {
    if (!lease || lease->holder != QLatin1String("human") || lease->hash.isEmpty() || lease->hash == mintedHash)
        return false;
    return (!priorHash.isEmpty() && lease->hash == priorHash) || (!ownHash.isEmpty() && lease->hash == ownHash);
}

bool isScreenshotTool(const QString &name) {
    return name.startsWith(QLatin1String("computer_use")) || name.startsWith(QLatin1String("browser_"));
}

QString shotCaption(const QString &tool, const QJsonObject &args) {
    if (tool.startsWith(QLatin1String("computer_use"))) {
        const QString a = args.value("action").toString();
        QString out;
        if (a == u"capture" || a == u"screenshot")
            out = QObject::tr("Looked at the screen");
        else if (a == u"click" || a == u"left_click" || a == u"middle_click")
            out = QObject::tr("Clicked");
        else if (a == u"double_click")
            out = QObject::tr("Double-clicked");
        else if (a == u"right_click")
            out = QObject::tr("Right-clicked");
        else if (a == u"type")
            out = QObject::tr("Typed");
        else if (a == u"key" || a == u"hotkey" || a == u"press_key")
            out = QObject::tr("Pressed keys");
        else if (a == u"scroll")
            out = QObject::tr("Scrolled");
        else if (a == u"drag")
            out = QObject::tr("Dragged");
        else if (a == u"move" || a == u"mouse_move")
            out = QObject::tr("Moved the pointer");
        else if (a == u"zoom")
            out = QObject::tr("Zoomed in");
        else if (a == u"wait")
            out = QObject::tr("Waited");
        else
            out = QObject::tr("Used the computer");
        const QString app = args.value("app").toString().trimmed();
        if (!app.isEmpty())
            out = QObject::tr("%1 in %2").arg(out, app);
        return out;
    }
    if (tool == u"browser_navigate") {
        const QString host = QUrl(args.value("url").toString()).host().toLower();
        return host.isEmpty() ? QObject::tr("Opened a page") : QObject::tr("Opened %1").arg(host);
    }
    if (tool == u"browser_vision" || tool == u"browser_screenshot")
        return QObject::tr("Looked at the page");
    if (tool == u"browser_click")
        return QObject::tr("Clicked in the browser");
    if (tool == u"browser_type")
        return QObject::tr("Typed in the browser");
    if (tool == u"browser_scroll")
        return QObject::tr("Scrolled the page");
    if (tool == u"browser_snapshot")
        return QObject::tr("Read the page");
    if (tool == u"browser_back")
        return QObject::tr("Went back");
    return QObject::tr("Used the browser");
}

namespace {
const QRegularExpression &savedPattern() {
    static const QRegularExpression pattern(QStringLiteral("screenshot (?:saved to|path:)\\s*(\\S+\\.(?:png|jpe?g|webp))"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

QString pathIn(const QJsonObject &o) {
    if (const QString p = o.value("meta").toObject().value("screenshot_path").toString(); !p.isEmpty())
        return p;
    if (const QString p = o.value("screenshot_path").toString(); !p.isEmpty())
        return p;
    for (auto it = o.begin(); it != o.end(); ++it)
        if (it.value().isString())
            if (const auto m = savedPattern().match(it.value().toString()); m.hasMatch())
                return m.captured(1);
    return {};
}

double seconds(const QJsonValue &value) {
    if (value.isDouble())
        return value.toDouble() > 1e11 ? value.toDouble() / 1000 : value.toDouble();
    const QDateTime when = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    return when.isValid() ? when.toMSecsSinceEpoch() / 1000.0 : 0;
}
} // namespace

QString storedScreenshot(const QJsonValue &result) {
    if (result.isObject())
        return pathIn(result.toObject());
    const QString text = result.toString();
    if (text.trimmed().startsWith(QLatin1Char('{'))) {
        const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
        if (doc.isObject())
            return pathIn(doc.object());
    }
    const auto m = savedPattern().match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

std::optional<Shot> latestShot(const QJsonArray &rows) {
    // A page is oldest first, so the newest is last.
    for (qsizetype i = rows.size() - 1; i >= 0; --i) {
        const QJsonObject row = rows.at(i).toObject();
        if (row.value("role").toString() != QLatin1String("tool"))
            continue;
        const QString tool = row.value("tool_name").toString().isEmpty() ? row.value("name").toString() : row.value("tool_name").toString();
        if (!isScreenshotTool(tool))
            continue;
        const QString path = storedScreenshot(row.value("content"));
        if (path.isEmpty())
            continue;
        Shot shot;
        const QString call = row.value("tool_call_id").toString();
        shot.at = seconds(row.value("timestamp"));
        shot.id = call.isEmpty() ? tool + QLatin1Char('-') + QString::number(qint64(shot.at)) : call;
        shot.source = path;
        QJsonObject args = row.value("args").toObject();
        if (args.isEmpty() && !call.isEmpty())
            for (qsizetype j = i - 1; j >= 0 && args.isEmpty(); --j)
                for (const QJsonValue &c : rows.at(j).toObject().value("tool_calls").toArray())
                    if (c.toObject().value("id").toString() == call) {
                        const QJsonValue a = c.toObject().value("function").toObject().value("arguments");
                        args = a.isObject() ? a.toObject() : QJsonDocument::fromJson(a.toString().toUtf8()).object();
                    }
        shot.caption = shotCaption(tool, args);
        return shot;
    }
    return std::nullopt;
}

std::optional<Shot> liveShot(const QJsonObject &payload, double now) {
    const QString tool = payload.value("name").toString().isEmpty() ? payload.value("tool_name").toString() : payload.value("name").toString();
    if (!isScreenshotTool(tool))
        return std::nullopt;
    const QJsonObject result = payload.value("result").toObject();
    QString source;
    for (const QJsonValue &part : result.value("content").toArray()) {
        const QJsonValue url = part.toObject().value("image_url");
        const QString text = url.isObject() ? url.toObject().value("url").toString() : url.toString();
        if (text.startsWith(QLatin1String("data:image/"))) {
            source = text;
            break;
        }
    }
    if (source.isEmpty())
        source = pathIn(result);
    if (source.isEmpty())
        source = storedScreenshot(payload.value("result_text"));
    if (source.isEmpty())
        source = storedScreenshot(payload.value("summary"));
    if (source.isEmpty())
        return std::nullopt;
    Shot shot;
    shot.at = now;
    const QString id = payload.value("tool_id").toString();
    shot.id = id.isEmpty() ? tool + QLatin1Char('-') + QString::number(qint64(now)) : id;
    shot.source = source;
    shot.caption = shotCaption(tool, payload.value("args").toObject());
    return shot;
}

QString shotAge(double at, double now) {
    const double ago = qMax(0.0, now - at);
    if (ago < 10)
        return QObject::tr("just now");
    if (ago < 60)
        return QObject::tr("%1 s ago").arg(int(ago));
    if (ago < 3600)
        return QObject::tr("%1 min ago").arg(int(ago / 60));
    if (ago < 86400)
        return QObject::tr("%1 h ago").arg(int(ago / 3600));
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(at)).date(), QStringLiteral("MMM d"));
}

QString readinessMessage(const QJsonObject *health, const std::optional<Status> &status) {
    const QJsonObject empty;
    const QJsonObject &h = health ? *health : empty;
    auto hstr = [&](const QString &key) { return h.value(key).toString(); };
    auto hbool = [&](const QString &key, bool fallback = false) {
        const QJsonValue value = h.value(key);
        return value.isBool() ? value.toBool() : fallback;
    };
    if (!health || !h.value(QStringLiteral("installed")).toBool())
        return ScreenPage::tr("The Mac screen plugin is not loaded in this gateway yet.");
    if (hstr(QStringLiteral("platform")) != QLatin1String("darwin"))
        return ScreenPage::tr("Live Mac screen sharing needs a Mac gateway.");
    const QJsonValue drift = h.value(QStringLiteral("drift"));
    if (!hbool(QStringLiteral("ok"), true) || !drift.isArray() || !drift.toArray().isEmpty())
        return ScreenPage::tr("The screen plugin could not verify compatibility with this Hermes version.");
    if (!hbool(QStringLiteral("enabled"), true))
        return ScreenPage::tr("Screen sharing is not enabled on the Mac yet.");
    const QString hblocker = hstr(QStringLiteral("blocker")).isEmpty() ? QString() : plain(hstr(QStringLiteral("blocker")));
    if (!hblocker.isEmpty())
        return hblocker;
    if (status && !status->blocker.isEmpty())
        return status->blocker;
    if (!status || !status->supported)
        return ScreenPage::tr("This bot does not have access to the Mac’s screen.");
    if (!status->installed || !status->isMac())
        return ScreenPage::tr("This gateway has not finished loading the Mac screen setup.");
    const QJsonValue helperValue = h.value(QStringLiteral("helper"));
    if (!helperValue.isObject() || helperValue.toObject().isEmpty())
        return ScreenPage::tr("The Mac screen helper has not answered yet. Open Screen to start it.");
    const QJsonObject helper = helperValue.toObject();
    if (!helper.value(QStringLiteral("ok")).toBool(true))
        return ScreenPage::tr("The Mac screen helper has not reported a healthy status yet.");
    const QJsonObject tcc = helper.value(QStringLiteral("tcc")).toObject();
    if (!tcc.value(QStringLiteral("screen")).toBool(true))
        return ScreenPage::tr("Allow Screen Recording for Hermes HQ Screen on the Mac.");
    if (!hbool(QStringLiteral("control"), true))
        return ScreenPage::tr("Viewing is ready. Finish setup with Hermes to enable pointer, clicks, and typing.");
    if (!tcc.value(QStringLiteral("events")).toBool(true))
        return ScreenPage::tr("Allow Accessibility for Hermes HQ Screen on the Mac to use control.");
    if (helper.value(QStringLiteral("paused")).toBool())
        return ScreenPage::tr("Resume sharing from Hermes HQ Screen’s menu on the Mac.");
    const QString capture = helper.value(QStringLiteral("capture_error")).toString();
    if (!capture.isEmpty())
        return plain(capture);
    if (!status->running)
        return ScreenPage::tr("The Mac screen helper is ready. Open Screen to start sharing.");
    return ScreenPage::tr("Viewing and control are ready. Open Screen, then press Take Control to use the pointer and keyboard.");
}

int hostKind(const QStringList &paths) {
    static const QStringList macRoots{QStringLiteral("/Users/"), QStringLiteral("/Volumes/"), QStringLiteral("/private/"),
                                      QStringLiteral("/Applications/"), QStringLiteral("/opt/homebrew/")};
    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;
        if (path.startsWith(QLatin1String("data:"), Qt::CaseInsensitive) || path.startsWith(QLatin1String("blob:"), Qt::CaseInsensitive)
            || path.startsWith(QLatin1String("http:"), Qt::CaseInsensitive) || path.startsWith(QLatin1String("https:"), Qt::CaseInsensitive))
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

void registerTypes() {
    qmlRegisterType<ScreenStage>("Lookout", 1, 0, "ScreenStage");
    qmlRegisterUncreatableType<ScreenPage>("Lookout", 1, 0, "ScreenPage", QStringLiteral("backend.screen"));
}

} // namespace Screen

// ------------------------------------------------------------------------------------------------ the page

namespace {
constexpr int ObserveMs = 15000;
constexpr int LeaseMs = 10000;
constexpr int StartMs = 30000;
constexpr qint64 FailureWindowMs = 10000;
constexpr int MaxEvictions = 3;
constexpr qint64 HoldLife = 24 * 3600;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

double seconds(const QJsonValue &value) {
    if (value.isDouble())
        return value.toDouble() > 1e11 ? value.toDouble() / 1000 : value.toDouble();
    const QDateTime when = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    return when.isValid() ? when.toMSecsSinceEpoch() / 1000.0 : 0;
}

QString callMessage(const QJsonObject &error) {
    if (error.value("code").toInt() == -2)
        return QObject::tr("The gateway took too long to answer.");
    const QString text = Screen::plain(error.value("message").toString());
    return text.isEmpty() ? QObject::tr("The gateway refused the request.") : text;
}
} // namespace

ScreenPage::ScreenPage(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {
    m_statusTimer.setSingleShot(true);
    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        if (m_open && !m_status && !m_unavailable.contains(m_profile)) {
            m_noAnswer.clear();
            setState(QStringLiteral("noAnswer"));
        }
    });
    m_pillTimer.setSingleShot(true);
    connect(&m_pillTimer, &QTimer::timeout, this, [this] {
        m_pill.clear();
        emit changed();
    });
    m_firstPicture.setSingleShot(true);
    connect(&m_firstPicture, &QTimer::timeout, this, [this] {
        if (m_frameCount > 0 || m_state == QLatin1String("live"))
            return;
        detach();
        m_stoppedHeading = mac() ? tr("The Mac hasn’t sent a picture yet") : tr("The screen hasn’t sent a picture yet");
        m_stoppedDetail = mac() ? tr("Its display may be asleep. Wake the Mac, then click Reconnect.") : QString();
        setState(QStringLiteral("stopped"));
    });
    m_stuck.setSingleShot(true);
    connect(&m_stuck, &QTimer::timeout, this, [this] {
        if (!m_midUpdate || !m_onView || m_socket->state() != QAbstractSocket::ConnectedState)
            return;
        if (m_lastByte.isValid() && m_lastByte.elapsed() < m_stuckMs) {
            m_stuck.start(int(m_stuckMs - m_lastByte.elapsed()) + 1);
            return;
        }
        detach();
        unexpectedEnd();
    });
    m_ping.setInterval(20000);
    connect(&m_ping, &QTimer::timeout, this, [this] {
        if (m_socket->state() != QAbstractSocket::ConnectedState)
            return;
        m_socket->ping();
        if (!m_pongWait.isActive())
            m_pongWait.start();
    });
    m_pongWait.setSingleShot(true);
    m_pongWait.setInterval(10000);
    connect(&m_pongWait, &QTimer::timeout, this, [this] {
        detach();
        unexpectedEnd();
    });
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (!m_open)
            return;
        if (m_onView && m_client->status() == GatewayClient::Status::Connected)
            attach();
        else
            m_paused = true;
    });
    m_pause.setSingleShot(true);
    m_pause.setInterval(1000);
    connect(&m_pause, &QTimer::timeout, this, [this] {
        if (m_onView || !m_open)
            return;
        m_paused = true;
        m_retry.stop();
        detach();
        m_healthTimer.stop();
        m_shotTimer.stop();
        m_ageTimer.stop();
        if (m_state == QLatin1String("live"))
            setState(QStringLiteral("attaching"));
    });
    m_healthTimer.setInterval(15000);
    connect(&m_healthTimer, &QTimer::timeout, this, &ScreenPage::readHealth);
    m_shotTimer.setInterval(m_pollMs);
    connect(&m_shotTimer, &QTimer::timeout, this, &ScreenPage::pollShots);
    m_ageTimer.setInterval(5000);
    connect(&m_ageTimer, &QTimer::timeout, this, &ScreenPage::shotChanged);

    makeSocket();
    if (m_client)
        connect(m_client, &GatewayClient::event, this, &ScreenPage::onEvent);
    m_thread.setObjectName(QStringLiteral("screen-decoder"));
    m_thread.start();
}

void ScreenPage::makeSocket() {
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
    }
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::pong, this, [this] { m_pongWait.stop(); });
    connect(m_socket, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &bytes) {
        m_lastByte.restart();
        emit feed(bytes);
    });
    connect(m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &) {
        // The display socket carries only binary RFB: a text frame is the gateway's protocol error.
        detach();
        unexpectedEnd();
    });
    connect(m_socket, &QWebSocket::disconnected, this, [this] {
        if (m_closingOnPurpose) {
            m_closingOnPurpose = false;
            return;
        }
        streamEnded(int(m_socket->closeCode()), m_socket->closeReason());
    });
}

ScreenPage::~ScreenPage() {
    // Quitting is a dropped link, not a hand-back: no close frame, so control is still yours next time.
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
    stopWorker();
    m_thread.quit();
    m_thread.wait();
}

void ScreenPage::setTiming(int statusMs, int pictureMs, int stuckMs, int retryMs, int pollMs) {
    m_statusWaitMs = statusMs;
    m_pictureWaitMs = pictureMs;
    m_stuckMs = stuckMs;
    m_retryMs = retryMs;
    m_pollMs = pollMs;
    m_shotTimer.setInterval(pollMs);
}

void ScreenPage::setScope(const QString &gateway) {
    if (gateway == m_scope)
        return;
    close();
    m_scope = gateway;
    m_known.clear();
    m_unavailable.clear();
    m_ownHolds.clear();
}

void ScreenPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
}

QString ScreenPage::rememberedKind() const {
    return m_saved.value("kind").toObject().value(m_scope).toString();
}

void ScreenPage::rememberKind(const QString &kind) {
    if (kind.isEmpty() || m_scope.isEmpty() || rememberedKind() == kind)
        return;
    QJsonObject kinds = m_saved.value("kind").toObject();
    kinds.insert(m_scope, kind);
    m_saved.insert("kind", kinds);
    emit settingsChanged();
}

QJsonObject ScreenPage::savedHold() const {
    const QJsonObject hold = m_saved.value("held").toObject().value(key()).toObject();
    const double at = hold.value("at").toDouble();
    if (hold.value("id").toString().isEmpty() || hold.value("hash").toString().isEmpty() || nowMs() / 1000.0 - at > HoldLife)
        return {};
    return hold;
}

void ScreenPage::saveHold() {
    if (m_viewerId.isEmpty() || savedHold().value("hash").toString() == m_viewerHash)
        return;
    QJsonObject held = m_saved.value("held").toObject();
    held.insert(key(), QJsonObject{{"id", m_viewerId}, {"hash", m_viewerHash}, {"at", double(nowMs() / 1000)}});
    m_saved.insert("held", held);
    emit settingsChanged();
}

void ScreenPage::forgetHold() {
    QJsonObject held = m_saved.value("held").toObject();
    if (!held.contains(key()))
        return;
    held.remove(key());
    if (held.isEmpty())
        m_saved.remove("held");
    else
        m_saved.insert("held", held);
    emit settingsChanged();
}

bool ScreenPage::heldBefore() const {
    const QJsonObject saved = savedHold();
    const auto l = lease();
    if (saved.isEmpty() || !l || l->holder != QLatin1String("human") || l->hash != saved.value("hash").toString())
        return false;
    return m_viewerHash != saved.value("hash").toString();
}

bool ScreenPage::someoneElse() const {
    const auto l = lease();
    return l && l->holder == QLatin1String("human") && !mine() && !heldBefore();
}

bool ScreenPage::canTakeControl() const {
    if (m_state != QLatin1String("live") || mine())
        return false;
    // A Mac's input needs its helper's permission first; unknown counts as not yet.
    if (mac()) {
        if (!m_health)
            return false;
        const QJsonObject helper = m_health->value("helper").toObject();
        return m_health->value("control").toBool() && helper.value("tcc").toObject().value("events").toBool();
    }
    return true;
}

QString ScreenPage::kindFor(const QString &profile) {
    std::optional<Screen::Status> status;
    if (const auto it = m_known.constFind(profile); it != m_known.constEnd())
        status = it.value();
    const QString t = Screen::tone(m_unavailable.contains(profile), status, profile == m_profile ? m_viewerHash : QString());
    QString remember;
    const QString out = Screen::kind(t, rememberedKind(), &remember);
    rememberKind(remember);
    return out;
}

void ScreenPage::connectionReady() {
    if (!m_open)
        return;
    // The viewer id belonged to the old connection: read the status again and attach anew.
    detach();
    readStatus();
}

void ScreenPage::connectionClosed() {
    if (!m_open)
        return;
    m_retry.stop();
    detach();
    if (m_state == QLatin1String("live"))
        setState(QStringLiteral("attaching"));
}

void ScreenPage::reset() {
    close();
    m_known.clear();
    m_unavailable.clear();
    m_ownHolds.clear();
    m_setupRequested.clear();
}

bool ScreenPage::openFor(const QString &profile, const QString &botName) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return false;
    if (m_open && profile == m_profile)
        return true;
    if (m_open)
        close();
    m_open = true;
    m_profile = profile;
    m_botName = botName.isEmpty() ? profile : botName;
    m_status.reset();
    m_error.clear();
    m_pill.clear();
    m_frame = QImage();
    m_frameCount = 0;
    m_viewerId.clear();
    m_viewerHash.clear();
    m_lastFailureAt = 0;
    m_rapidEvictions = 0;
    m_ticketRetried = false;
    m_paused = false;
    m_health.reset();
    m_healthRoute.clear();
    m_setupMessage.clear();
    m_setupError.clear();
    m_setupBusy = false;
    m_setupChecking = false;
    m_controlSetupOpen = false;
    m_setupHost = 0;
    m_shot.reset();
    m_shotImage = QImage();
    m_shotState = QStringLiteral("searching");
    m_seenKey.clear();
    m_working.clear();
    m_shotFailures = 0;
    m_shotFound = false;
    m_state = QStringLiteral("connecting");
    emit openChanged();
    emit changed();
    emit frameChanged();
    emit shotChanged();
    readStatus();
    return true;
}

void ScreenPage::close() {
    if (!m_open)
        return;
    leave();
    m_open = false;
    m_statusTimer.stop();
    m_retry.stop();
    m_pause.stop();
    m_healthTimer.stop();
    m_shotTimer.stop();
    m_ageTimer.stop();
    ++m_statusGeneration;
    ++m_attachGeneration;
    emit openChanged();
    emit changed();
}

void ScreenPage::leave() {
    // Holding with the stream open: a close with 1000 gives it back. With the stream down, a release by id. An
    // earlier hold of this computer's that the lease still names: released too. Then the saved hold is forgotten.
    const QJsonObject saved = savedHold();
    const bool holding = mine();
    clearButtons();
    if (holding && m_socket->state() == QAbstractSocket::ConnectedState) {
        stopWorker();
        m_closingOnPurpose = true;
        m_socket->close(QWebSocketProtocol::CloseCodeNormal);
    } else {
        if (holding)
            release(m_viewerId, true, false);
        else if (!saved.isEmpty() && heldBefore())
            release(saved.value("id").toString(), true, false);
        detach();
    }
    m_ownHolds.remove(key());
    forgetHold();
}

QString ScreenPage::title() const {
    return tr("%1’s Screen").arg(m_botName);
}

QString ScreenPage::subtitle() const {
    return m_state == QLatin1String("screenshots") ? QString() : Screen::screenLabel(m_status);
}

QString ScreenPage::heading() const {
    if (m_state == QLatin1String("noAnswer"))
        return tr("Couldn’t Reach %1’s Screen").arg(m_botName);
    if (m_state == QLatin1String("screenshots")) {
        if (m_unavailable.contains(m_profile))
            return tr("Screen needs a newer Hermes");
        if (m_status && m_status->isBlocked())
            return tr("Screen sharing needs attention");
        return tr("Screen sharing isn’t set up on the computer running Hermes");
    }
    if (m_state == QLatin1String("missing"))
        return tr("Screen Add-on Missing");
    if (m_state == QLatin1String("off"))
        return tr("Screen Is Off");
    if (m_state == QLatin1String("stopped"))
        return m_stoppedHeading.isEmpty() ? tr("Screen Stopped") : m_stoppedHeading;
    return {};
}

QString ScreenPage::body() const {
    if (m_state == QLatin1String("connecting") || m_state == QLatin1String("attaching"))
        return tr("Connecting to the screen…");
    if (m_state == QLatin1String("noAnswer"))
        return (m_noAnswer.isEmpty() ? tr("The screen’s status never arrived.") : Screen::sentence(m_noAnswer))
            + tr(" Check that the computer that runs Hermes is on and reachable, then try again.");
    if (m_state == QLatin1String("screenshots")) {
        if (m_unavailable.contains(m_profile))
            return tr("Update Hermes on the computer running Hermes to watch live. Meanwhile, %1’s latest screenshot shows here.").arg(m_botName);
        if (m_status && m_status->isBlocked())
            return Screen::sentence(m_status->blocker) + tr(" Meanwhile, %1’s latest screenshot shows here.").arg(m_botName);
        return tr("Instead, %1’s latest screenshot shows here and updates while the bot works.").arg(m_botName);
    }
    if (m_state == QLatin1String("missing"))
        return tr("The computer that runs Hermes needs a desktop add-on before %1 can have a screen. Whoever looks after it can run this there:").arg(m_botName);
    if (m_state == QLatin1String("off"))
        return tr("Start this bot’s desktop to watch what it does and take over when it needs you.");
    if (m_state == QLatin1String("stopped"))
        return m_stoppedDetail;
    return {};
}

QString ScreenPage::footnote() const {
    if (m_state == QLatin1String("off") && m_status && m_status->placement.startsWith(QLatin1String("terminal:")))
        return tr("Screen runs inside the %1 sandbox, with the terminal.").arg(m_status->placement.mid(9));
    return {};
}

QStringList ScreenPage::notes() const {
    QStringList out;
    if (m_state != QLatin1String("live") && m_state != QLatin1String("attaching"))
        return out;
    if (heldBefore())
        out << tr("You were in control of this screen. Resume Control, or give it back to the bot.");
    if (someoneElse())
        out << tr("Another viewer has control. End Their Control gives it back to the bot.");
    if (mac()) {
        out << tr("This is the Mac’s own screen, shared by all bots on this Mac.");
        if (m_health) {
            const QJsonObject helper = m_health->value("helper").toObject();
            if (!m_health->value("control").toBool())
                out << tr("Control needs setup on this Mac before clicks and typing can work.");
            if (helper.value("locked").toBool())
                out << tr("The Mac is locked: clicks and typing are ignored until it is unlocked at the Mac.");
            if (helper.value("secure_input").toBool())
                out << tr("A password field has focus on the Mac, so macOS blocks typed text.");
        }
    }
    return out;
}

QString ScreenPage::controlLine() const {
    if (mine())
        return tr("You are in control");
    if (heldBefore())
        return tr("You were in control");
    const auto l = lease();
    if (l && l->holder == QLatin1String("human"))
        return tr("Another viewer is in control");
    return tr("%1 is in control").arg(m_botName.isEmpty() ? tr("The bot") : m_botName);
}

void ScreenPage::setState(const QString &state) {
    const bool shots = state == QLatin1String("screenshots");
    if (m_state != state) {
        m_state = state;
        emit changed();
    }
    if (shots && m_open && m_onView) {
        if (!m_shotTimer.isActive()) {
            m_shotTimer.start();
            m_ageTimer.start();
            pollShots();
        }
    } else if (!shots) {
        m_shotTimer.stop();
        m_ageTimer.stop();
    }
}

void ScreenPage::setError(const QString &text) {
    if (m_error == text)
        return;
    m_error = text;
    emit changed();
}

void ScreenPage::dismissError() {
    setError({});
}

void ScreenPage::showPill(const QString &text) {
    m_pill = text;
    m_pillTimer.start(3000);
    emit changed();
}

// ------------------------------------------------------------------------------------------------ status

void ScreenPage::readStatus() {
    if (!m_open || !m_client)
        return;
    const int generation = ++m_statusGeneration;
    const QString profile = m_profile;
    if (!m_status)
        m_statusTimer.start(m_statusWaitMs);
    m_client->call(QStringLiteral("display.status"), QJsonObject{{"profile", profile}},
                   [this, generation, profile](const QJsonValue &result, const QJsonObject &error) {
        if (!m_open || profile != m_profile || generation != m_statusGeneration)
            return;
        m_statusTimer.stop();
        if (!error.isEmpty()) {
            if (Screen::unavailable(error)) {
                m_unavailable.insert(profile);
                rememberKind(QStringLiteral("screenshots"));
                setState(QStringLiteral("screenshots"));
                return;
            }
            if (!m_status) {
                // A call that simply timed out is a status that never arrived.
                m_noAnswer = error.value("code").toInt() == -2 ? QString() : callMessage(error);
                setState(QStringLiteral("noAnswer"));
            }
            return;
        }
        const auto status = Screen::parseStatus(result);
        if (!status) {
            if (!m_status) {
                m_noAnswer = tr("The gateway’s answer could not be read");
                setState(QStringLiteral("noAnswer"));
            }
            return;
        }
        m_unavailable.remove(profile);
        applyStatus(*status);
        afterStatus();
    }, m_statusWaitMs);
}

void ScreenPage::applyStatus(const Screen::Status &status, bool) {
    Screen::Status next = status;
    // A lease older than the one held is ignored.
    if (m_status && m_status->lease && next.lease && next.lease->epoch < m_status->lease->epoch)
        next.lease = m_status->lease;
    const bool wasMine = mine();
    m_status = next;
    m_known.insert(m_profile, next);
    QString remember;
    Screen::kind(Screen::tone(false, m_status, m_viewerHash), QString(), &remember);
    rememberKind(remember);
    if (wasMine && !mine())
        clearButtons();
    if (mine()) {
        m_ownHolds.insert(key(), m_viewerId);
        saveHold();
    } else {
        const QJsonObject saved = savedHold();
        if (!saved.isEmpty() && (!m_status->lease || m_status->lease->hash != saved.value("hash").toString()))
            forgetHold();
    }
    emit changed();
}

void ScreenPage::applyLease(const Screen::Lease &next) {
    if (!m_status)
        return;
    if (m_status->lease && next.epoch < m_status->lease->epoch)
        return;
    Screen::Status status = *m_status;
    status.lease = next;
    applyStatus(status);
}

void ScreenPage::afterStatus() {
    if (!m_open || !m_status)
        return;
    const QString t = Screen::tone(m_unavailable.contains(m_profile), m_status, m_viewerHash);
    if (t == QLatin1String("unsupported") || m_status->isBlocked()) {
        detach();
        setState(QStringLiteral("screenshots"));
        return;
    }
    if (t == QLatin1String("missing")) {
        detach();
        setState(QStringLiteral("missing"));
        return;
    }
    if (t == QLatin1String("off")) {
        detach();
        setState(QStringLiteral("off"));
        return;
    }
    if (m_state == QLatin1String("live") || m_state == QLatin1String("stopped"))
        return;
    if (m_state == QLatin1String("attaching") && (m_socket->state() != QAbstractSocket::UnconnectedState || m_attaching))
        return;
    attach();
}

void ScreenPage::start() {
    if (!m_open || m_starting)
        return;
    m_starting = true;
    emit changed();
    const QString profile = m_profile;
    m_client->call(QStringLiteral("display.start"), QJsonObject{{"profile", profile}},
                   [this, profile](const QJsonValue &result, const QJsonObject &error) {
        if (profile != m_profile)
            return;
        m_starting = false;
        if (!error.isEmpty()) {
            setError(Screen::sentence(callMessage(error)));
            emit changed();
            return;
        }
        if (const auto status = Screen::parseStatus(result)) {
            applyStatus(*status);
            afterStatus();
        }
        emit changed();
    }, StartMs);
}

void ScreenPage::retry() {
    if (!m_open)
        return;
    m_status.reset();
    setState(QStringLiteral("connecting"));
    readStatus();
}

void ScreenPage::reconnect() {
    if (!m_open)
        return;
    m_lastFailureAt = 0;
    m_rapidEvictions = 0;
    m_ticketRetried = false;
    m_stoppedHeading.clear();
    m_stoppedDetail.clear();
    detach();
    setState(QStringLiteral("attaching"));
    readStatus();
}

void ScreenPage::copyInstall() {
    if (QClipboard *clip = QGuiApplication::clipboard(); clip && !installCommand().isEmpty())
        clip->setText(installCommand());
}

// ------------------------------------------------------------------------------------------------ setup card

QString ScreenPage::setupHeading() const {
    return controlOnlySetup() ? tr("Enable Screen Control") : tr("Set Up Viewing and Control");
}

QString ScreenPage::setupPrimary() const {
    if (m_setupBusy)
        return tr("Opening setup…");
    if (setupRequested())
        return tr("Continue with Hermes");
    if (controlOnlySetup())
        return tr("Enable control with Hermes");
    return tr("Set up with Hermes");
}

bool ScreenPage::enableControlRow() const {
    if (!mac() || m_state != QLatin1String("live"))
        return false;
    if (!m_health)
        return true;
    const QJsonObject helper = m_health->value(QStringLiteral("helper")).toObject();
    return !(m_health->value(QStringLiteral("control")).toBool()
             && helper.value(QStringLiteral("tcc")).toObject().value(QStringLiteral("events")).toBool());
}

void ScreenPage::checkSetup() {
    if (m_setupChecking || m_setupBusy || !m_open || !m_client)
        return;
    m_setupChecking = true;
    m_setupError.clear();
    emit changed();
    const QString profile = m_profile;
    struct Wait {
        int remaining = 2;
        std::optional<QJsonObject> health;
        QString healthError;
        std::optional<Screen::Status> status;
        QString statusError;
    };
    auto wait = std::make_shared<Wait>();
    auto finish = [this, wait, profile] {
        if (--wait->remaining > 0)
            return;
        if (!m_open || m_profile != profile)
            return;
        m_setupChecking = false;
        const QJsonObject *health = wait->health ? &*wait->health : nullptr;
        if (!wait->healthError.isEmpty())
            m_setupError = wait->healthError;
        else if (!wait->statusError.isEmpty())
            m_setupError = wait->statusError;
        else {
            m_setupError.clear();
            m_setupMessage = Screen::readinessMessage(health, wait->status);
        }
        emit changed();
    };
    auto fetchCheckHealth = std::make_shared<std::function<void(const QStringList &, int)>>();
    *fetchCheckHealth = [this, wait, finish, fetchCheckHealth](const QStringList &routes, int index) {
        if (!m_client || index >= routes.size()) {
            finish();
            return;
        }
        const QString route = routes.at(index);
        m_client->get(QStringLiteral("/api/plugins/%1/health").arg(route), {}, [this, wait, finish, fetchCheckHealth, routes, index, route](int status, const QByteArray &body) {
            if (status == 200) {
                m_healthRoute = route;
                QJsonObject object;
                const QJsonDocument doc = QJsonDocument::fromJson(body);
                if (doc.isObject())
                    object = doc.object();
                wait->health = object;
                finish();
            } else if (status == 404) {
                (*fetchCheckHealth)(routes, index + 1);
            } else {
                wait->healthError = tr("The gateway didn’t answer.");
                finish();
            }
        });
    };
    QStringList routes;
    if (m_healthRoute == QLatin1String("dispatch-screen"))
        routes << QStringLiteral("dispatch-screen") << QStringLiteral("hermes-hq-screen");
    else
        routes << QStringLiteral("hermes-hq-screen") << QStringLiteral("dispatch-screen");
    (*fetchCheckHealth)(routes, 0);
    m_client->call(QStringLiteral("display.status"), QJsonObject{{"profile", profile}},
                   [this, wait, finish](const QJsonValue &result, const QJsonObject &error) {
                       if (error.isEmpty()) {
                           if (const auto parsed = Screen::parseStatus(result))
                               wait->status = *parsed;
                           else
                               wait->statusError = tr("The gateway’s answer couldn’t be read");
                       } else {
                           const int code = error.value(QStringLiteral("code")).toInt();
                           if (code != -32601)
                               wait->statusError = callMessage(error);
                       }
                       finish();
                   }, m_statusWaitMs);
}

void ScreenPage::requestSetup() {
    if (m_setupBusy || !m_open)
        return;
    m_setupError.clear();
    if (!m_setupRequester) {
        m_setupError = tr("Hermes could not queue the setup request in this chat. Try again.");
        emit changed();
        return;
    }
    m_setupBusy = true;
    emit changed();
    const QString profile = m_profile;
    const QString setupKey = key();
    const bool resume = m_setupRequested.contains(setupKey);
    m_setupRequester(profile, resume, [this, profile, setupKey](const QString &error) {
        if (!error.isEmpty()) {
            if (m_open && m_profile == profile) {
                m_setupBusy = false;
                m_setupError = error;
                emit changed();
            }
            return;
        }
        m_setupRequested.insert(setupKey);
        if (m_open && m_profile == profile) {
            m_setupBusy = false;
            m_setupMessage = tr("Setup was requested in your bot’s chat. Hermes will report any permissions or requirements that still need attention.");
            emit changed();
        }
    });
}

void ScreenPage::openControlSetup() {
    if (m_controlSetupOpen)
        return;
    m_controlSetupOpen = true;
    emit changed();
}

void ScreenPage::closeControlSetup() {
    if (!m_controlSetupOpen)
        return;
    m_controlSetupOpen = false;
    emit changed();
}

// ------------------------------------------------------------------------------------------------ the stream

void ScreenPage::attach() {
    if (!m_open || !m_onView || !m_client || m_client->status() != GatewayClient::Status::Connected || !m_status || !m_status->running)
        return;
    m_retry.stop();
    if (m_state != QLatin1String("live"))
        setState(QStringLiteral("attaching"));
    const int generation = ++m_attachGeneration;
    const QString profile = m_profile;
    const QString prior = m_viewerId;
    QJsonObject params{{"profile", profile}};
    if (!prior.isEmpty())
        params.insert("viewer_id", prior);
    m_attaching = true;
    m_client->call(QStringLiteral("display.observe"), params, [this, generation, profile, prior](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_attachGeneration || !m_open || profile != m_profile)
            return;
        m_attaching = false;
        const QJsonObject o = result.toObject();
        const auto status = Screen::parseStatus(result);
        const QString ticket = o.value("ticket").toString(), path = o.value("path").toString(), id = o.value("viewer_id").toString();
        if (!error.isEmpty() || !status || ticket.isEmpty() || id.isEmpty()) {
            const bool automatic = m_autoRetry;
            m_autoRetry = false;
            m_stoppedHeading.clear();
            m_stoppedDetail = automatic ? QString() : Screen::sentence(error.isEmpty() ? tr("The gateway’s answer could not be read") : callMessage(error));
            setState(QStringLiteral("stopped"));
            readStatus();
            return;
        }
        m_viewerId = id;
        m_viewerHash = Screen::viewerHash(id);
        applyStatus(*status);
        const QString own = m_ownHolds.value(key());
        if (Screen::shouldReclaim(prior.isEmpty() ? QString() : Screen::viewerHash(prior), m_viewerHash, lease(),
                                  own.isEmpty() ? QString() : Screen::viewerHash(own))) {
            // The lease still names an id this app held on the old connection: look again, then take it with the new id.
            m_client->call(QStringLiteral("display.status"), QJsonObject{{"profile", profile}},
                           [this, generation, profile, prior, path, ticket, id, own](const QJsonValue &fresh, const QJsonObject &freshError) {
                if (generation != m_attachGeneration || !m_open || profile != m_profile)
                    return;
                if (freshError.isEmpty())
                    if (const auto recheck = Screen::parseStatus(fresh))
                        applyStatus(*recheck);
                if (freshError.isEmpty()
                    && Screen::shouldReclaim(prior.isEmpty() ? QString() : Screen::viewerHash(prior), m_viewerHash, lease(),
                                             own.isEmpty() ? QString() : Screen::viewerHash(own))) {
                    m_client->call(QStringLiteral("display.lease.acquire"), QJsonObject{{"profile", profile}, {"viewer_id", id}},
                                   [this, generation, profile, path, ticket, id](const QJsonValue &got, const QJsonObject &acquireError) {
                        if (!m_open || profile != m_profile) {
                            // Closed while the acquire ran: the new id doesn't stay holding.
                            if (acquireError.isEmpty())
                                release(id, true, false);
                            return;
                        }
                        if (generation != m_attachGeneration)
                            return;
                        if (acquireError.isEmpty())
                            if (const auto next = Screen::parseLease(got.toObject().value("lease")))
                                applyLease(*next);
                        dial(path, ticket, generation);
                    }, LeaseMs);
                    return;
                }
                dial(path, ticket, generation);
            }, m_statusWaitMs);
            return;
        }
        dial(path, ticket, generation);
    }, ObserveMs);
}

void ScreenPage::dial(const QString &path, const QString &ticket, int generation) {
    if (generation != m_attachGeneration || !m_open)
        return;
    const QUrl url = Screen::socketUrl(m_client->base(), path, ticket);
    if (!url.isValid() || url.isEmpty()) {
        m_stoppedHeading.clear();
        m_stoppedDetail.clear();
        setState(QStringLiteral("stopped"));
        return;
    }
    stopWorker();
    m_worker = new Rfb::Worker;
    m_worker->moveToThread(&m_thread);
    connect(this, &ScreenPage::feed, m_worker, &Rfb::Worker::feed, Qt::QueuedConnection);
    connect(m_worker, &Rfb::Worker::output, this,
            [this, generation](const QList<QByteArray> &send, const QImage &frame, bool ready, bool resized, const QString &) {
        if (generation != m_attachGeneration || !m_open)
            return;
        for (const QByteArray &bytes : send)
            sendBytes(bytes);
        if (ready) {
            m_handshaken = true;
            m_requestOut = true;
            m_firstPicture.start(m_pictureWaitMs);
        }
        if (resized)
            m_resizePending = true;
        if (frame.isNull())
            return;
        m_frame = frame;
        ++m_frameCount;
        emit frameChanged();
        if (m_state != QLatin1String("live")) {
            m_firstPicture.stop();
            m_autoRetry = false;
            m_ticketRetried = false;
            setState(QStringLiteral("live"));
            m_ping.start();
            if (mac())
                startHealth();
            // A button a dropped link left down is let go before anything else is sent.
            if (mine())
                clearButtons();
        }
        // The pull model: the next picture is asked for only once this one is shown.
        sendBytes(Rfb::updateRequest(!m_resizePending, m_frame.width(), m_frame.height()));
        m_resizePending = false;
    }, Qt::QueuedConnection);
    connect(m_worker, &Rfb::Worker::failed, this, [this, generation](const QString &) {
        if (generation != m_attachGeneration)
            return;
        detach();
        unexpectedEnd();
    }, Qt::QueuedConnection);
    connect(m_worker, &Rfb::Worker::midUpdate, this, [this, generation](bool on) {
        if (generation != m_attachGeneration)
            return;
        m_midUpdate = on;
        if (on)
            m_stuck.start(m_stuckMs);
        else
            m_stuck.stop();
    }, Qt::QueuedConnection);
    m_handshaken = false;
    m_resizePending = false;
    m_midUpdate = false;
    m_dialedAt = nowMs();
    m_lastByte.restart();
    makeSocket();
    m_closingOnPurpose = false;
    m_socket->setMaxAllowedIncomingMessageSize(4 * 1024 * 1024);
    m_socket->open(QNetworkRequest(url));
}

void ScreenPage::stopWorker() {
    if (!m_worker)
        return;
    disconnect(this, &ScreenPage::feed, m_worker, nullptr);
    m_worker->disconnect(this);
    m_worker->deleteLater();
    m_worker = nullptr;
}

void ScreenPage::detach() {
    ++m_attachGeneration;
    m_attaching = false;
    stopWorker();
    m_stuck.stop();
    m_firstPicture.stop();
    m_ping.stop();
    m_pongWait.stop();
    m_mask = 0;
    m_down.clear();
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        // No close frame: the gateway takes it as a dropped link, so a person's control survives it.
        m_closingOnPurpose = true;
        m_socket->abort();
        if (m_socket->state() == QAbstractSocket::UnconnectedState)
            m_closingOnPurpose = false;
    }
}

void ScreenPage::streamEnded(int code, const QString &reason) {
    stopWorker();
    m_stuck.stop();
    m_firstPicture.stop();
    m_ping.stop();
    m_pongWait.stop();
    m_mask = 0;
    m_down.clear();
    if (!m_open)
        return;
    ++m_attachGeneration;
    if (code == 4000 || reason.contains(QLatin1String("control-taken"))) {
        const qint64 now = nowMs();
        m_rapidEvictions = now - m_dialedAt < FailureWindowMs ? m_rapidEvictions + 1 : 1;
        showPill(tr("Another viewer took control. Watching only."));
        // Watching again: the new id doesn't take back what the other person took.
        m_viewerId.clear();
        m_viewerHash.clear();
        m_ownHolds.remove(key());
        if (m_rapidEvictions > MaxEvictions) {
            m_stoppedHeading = tr("Another viewer took control. Watching only.");
            m_stoppedDetail.clear();
            setState(QStringLiteral("stopped"));
        } else {
            setState(QStringLiteral("attaching"));
            attach();
        }
    } else if (code == 4401) {
        if (m_ticketRetried) {
            m_stoppedHeading.clear();
            m_stoppedDetail.clear();
            setState(QStringLiteral("stopped"));
        } else {
            m_ticketRetried = true;
            setState(QStringLiteral("attaching"));
            attach();
        }
    } else if (code == 4001) {
        const qint64 now = nowMs();
        if (m_lastFailureAt && now - m_lastFailureAt < FailureWindowMs) {
            m_lastFailureAt = 0;
            m_stoppedHeading.clear();
            m_stoppedDetail.clear();
            setState(QStringLiteral("stopped"));
        } else {
            m_lastFailureAt = now;
            setState(QStringLiteral("attaching"));
        }
    } else if (code == 4403 || code == 1003) {
        m_stoppedHeading.clear();
        m_stoppedDetail.clear();
        setState(QStringLiteral("stopped"));
    } else {
        unexpectedEnd();
    }
    readStatus();
}

void ScreenPage::unexpectedEnd() {
    if (!m_open)
        return;
    const qint64 now = nowMs();
    if (m_lastFailureAt && now - m_lastFailureAt < FailureWindowMs) {
        m_lastFailureAt = 0;
        m_autoRetry = false;
        m_stoppedHeading.clear();
        m_stoppedDetail.clear();
        setState(QStringLiteral("stopped"));
        return;
    }
    m_lastFailureAt = now;
    m_autoRetry = true;
    setState(QStringLiteral("attaching"));
    m_retry.start(m_retryMs);
}

void ScreenPage::setOnView(bool on) {
    if (on == m_onView)
        return;
    m_onView = on;
    if (!on) {
        m_pause.start();
        return;
    }
    m_pause.stop();
    if (!m_open)
        return;
    if (m_state == QLatin1String("screenshots")) {
        setState(m_state);
        m_shotTimer.start();
        m_ageTimer.start();
        pollShots();
    }
    if (m_paused) {
        m_paused = false;
        attach();
    } else if (m_state == QLatin1String("live") && mac()) {
        startHealth();
    }
}

void ScreenPage::sendBytes(const QByteArray &bytes) {
    if (m_socket->state() == QAbstractSocket::ConnectedState)
        m_socket->sendBinaryMessage(bytes);
}

void ScreenPage::sendInput(const QByteArray &bytes) {
    // Input goes out only while this viewer holds control (the gateway would drop it anyway).
    if (!mine() || m_state != QLatin1String("live"))
        return;
    sendBytes(bytes);
}

void ScreenPage::pointer(int x, int y, int buttons) {
    if (!mine() || m_frame.isNull())
        return;
    m_pointerX = qBound(0, x, m_frame.width() - 1);
    m_pointerY = qBound(0, y, m_frame.height() - 1);
    m_mask = buttons & 7;
    sendInput(Rfb::pointerEvent(m_mask, m_pointerX, m_pointerY));
}

void ScreenPage::wheel(int x, int y, int steps) {
    if (!mine() || m_frame.isNull() || steps == 0)
        return;
    m_pointerX = qBound(0, x, m_frame.width() - 1);
    m_pointerY = qBound(0, y, m_frame.height() - 1);
    const int bit = steps > 0 ? 8 : 16;
    for (int i = 0; i < qMin(qAbs(steps), 20); ++i) {
        sendInput(Rfb::pointerEvent(m_mask | bit, m_pointerX, m_pointerY));
        sendInput(Rfb::pointerEvent(m_mask, m_pointerX, m_pointerY));
    }
}

void ScreenPage::key(quint32 keysym, bool down) {
    if (!mine() || keysym == 0)
        return;
    if (down)
        m_down.insert(keysym);
    else if (!m_down.remove(keysym))
        return;
    ++m_sentKeys;
    sendInput(Rfb::keyEvent(keysym, down));
}

void ScreenPage::clearButtons() {
    if (m_socket->state() == QAbstractSocket::ConnectedState && m_state == QLatin1String("live")) {
        if (m_mask)
            sendBytes(Rfb::pointerEvent(0, m_pointerX, m_pointerY));
        for (quint32 sym : std::as_const(m_down))
            sendBytes(Rfb::keyEvent(sym, false));
    }
    m_mask = 0;
    m_down.clear();
}

bool ScreenPage::paste() {
    const QClipboard *clip = QGuiApplication::clipboard();
    return pasteText(clip ? clip->text() : QString());
}

bool ScreenPage::pasteText(const QString &text) {
    if (!mine())
        return false;
    if (text.isEmpty()) {
        showPill(tr("There’s no text to paste."));
        return false;
    }
    bool ok = false;
    const QByteArray bytes = Rfb::latin1(text, &ok);
    if (mac() && ok) {
        sendInput(Rfb::cutText(bytes));
        for (const QByteArray &b : Rfb::chord('v', {Rfb::Key::Super}))
            sendInput(b);
        return true;
    }
    for (const QByteArray &b : Rfb::typed(text))
        sendInput(b);
    return true;
}

// ------------------------------------------------------------------------------------------------ control

void ScreenPage::takeControl() {
    if (!m_open || m_viewerId.isEmpty())
        return;
    const QString profile = m_profile;
    m_client->call(QStringLiteral("display.lease.acquire"), QJsonObject{{"profile", profile}, {"viewer_id", m_viewerId}},
                   [this, profile](const QJsonValue &result, const QJsonObject &error) {
        if (profile != m_profile || !m_open)
            return;
        if (!error.isEmpty()) {
            setError(Screen::sentence(callMessage(error)));
            return;
        }
        setError({});
        if (const auto next = Screen::parseLease(result.toObject().value("lease")))
            applyLease(*next);
    }, LeaseMs);
}

void ScreenPage::giveBack() {
    if (!m_open)
        return;
    if (mine()) {
        clearButtons();
        release(m_viewerId, false, false);
    } else if (heldBefore()) {
        release(savedHold().value("id").toString(), true, true);
    }
}

void ScreenPage::endTheirControl() {
    if (!m_open)
        return;
    release(QString(), true, false);
}

void ScreenPage::release(const QString &id, bool force, bool forget) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    QJsonObject params{{"profile", m_profile}};
    if (!id.isEmpty())
        params.insert("viewer_id", id);
    if (force)
        params.insert("force", true);
    const QString profile = m_profile;
    m_client->call(QStringLiteral("display.lease.release"), params, [this, profile, forget](const QJsonValue &result, const QJsonObject &error) {
        if (profile != m_profile || !m_open)
            return;
        if (!error.isEmpty()) {
            setError(Screen::sentence(callMessage(error)));
            return;
        }
        setError({});
        if (forget)
            forgetHold();
        if (const auto next = Screen::parseLease(result.toObject().value("lease")))
            applyLease(*next);
    }, LeaseMs);
}

// ------------------------------------------------------------------------------------------------ the Mac's helper

void ScreenPage::startHealth() {
    if (!mac() || !m_onView)
        return;
    if (!m_healthTimer.isActive())
        m_healthTimer.start();
    readHealth();
}

void ScreenPage::readHealth() {
    if (!m_open || !mac() || !m_onView || m_state != QLatin1String("live")) {
        m_healthTimer.stop();
        return;
    }
    const QString first = m_healthRoute.isEmpty() ? QStringLiteral("hermes-hq-screen") : m_healthRoute;
    const QString second = first == QLatin1String("hermes-hq-screen") ? QStringLiteral("dispatch-screen") : QStringLiteral("hermes-hq-screen");
    const QString profile = m_profile;
    auto handle = [this, profile](const QString &route, int status, const QByteArray &body) -> bool {
        if (profile != m_profile || !m_open)
            return true;
        if (status == 404)
            return false;
        if (status == 200) {
            m_healthRoute = route;
            const QJsonObject health = QJsonDocument::fromJson(body).object();
            std::optional<QJsonObject> next;
            if (health.value("installed").toBool())
                next = health;
            if (next != m_health) {
                m_health = next;
                emit changed();
            }
        }
        return true;
    };
    m_client->get(QStringLiteral("/api/plugins/%1/health").arg(first), {}, [this, first, second, handle](int status, const QByteArray &body) {
        if (handle(first, status, body))
            return;
        m_client->get(QStringLiteral("/api/plugins/%1/health").arg(second), {}, [this, second, handle](int status2, const QByteArray &body2) {
            if (!handle(second, status2, body2)) {
                m_healthRoute.clear();
                if (m_health) {
                    m_health.reset();
                    emit changed();
                }
            }
        });
    });
}

// ------------------------------------------------------------------------------------------------ the latest screenshots

QString ScreenPage::shotLine() const {
    if (m_shotState == QLatin1String("searching"))
        return tr("Looking for screenshots…");
    if (m_shotState == QLatin1String("none"))
        return tr("No screenshots yet. When %1 uses its computer or browser, the newest one appears here.").arg(m_botName);
    if (m_shotState == QLatin1String("unreachable"))
        return tr("Can’t reach the gateway to look for screenshots. Trying again…");
    if (m_shotState == QLatin1String("loading"))
        return tr("Loading the screenshot…");
    if (m_shotState == QLatin1String("expired"))
        return tr("This screenshot has expired: the gateway keeps only its 20 most recent screenshots.");
    return {};
}

QString ScreenPage::shotCaptionText() const {
    if (!m_working.isEmpty())
        return m_working + QStringLiteral("…");
    if (!m_shot || m_shotImage.isNull())
        return {};
    return m_shot->caption + QStringLiteral(" · ") + Screen::shotAge(m_shot->at, nowMs() / 1000.0);
}

void ScreenPage::pollShots() {
    if (!m_open || m_state != QLatin1String("screenshots") || !m_onView || m_polling || !m_client)
        return;
    m_polling = true;
    const QString profile = m_profile;
    QUrlQuery query;
    for (const auto &[k, v] : {std::pair{"limit", "3"}, {"offset", "0"}, {"min_messages", "1"}, {"archived", "exclude"}, {"order", "recent"}})
        query.addQueryItem(QString::fromLatin1(k), QString::fromLatin1(v));
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->get(QStringLiteral("/api/profiles/sessions"), query, [this, profile](int status, const QByteArray &body) {
        if (profile != m_profile || !m_open) {
            m_polling = false;
            return;
        }
        auto failed = [this] {
            m_polling = false;
            if (++m_shotFailures >= 2 && m_shotState != QLatin1String("unreachable")) {
                m_shotState = QStringLiteral("unreachable");
                emit shotChanged();
            }
        };
        if (status != 200) {
            failed();
            return;
        }
        const QJsonArray sessions = QJsonDocument::fromJson(body).object().value("sessions").toArray();
        QJsonObject newest;
        QStringList paths;
        m_listed.clear();
        for (const QJsonValue &s : sessions) {
            const QJsonObject o = s.toObject();
            m_listed << o.value("id").toString();
            if (o.value("cwd").isString())
                paths << o.value("cwd").toString();
            if (newest.isEmpty() || seconds(o.value("last_active")) > seconds(newest.value("last_active")))
                newest = o;
        }
        const int host = Screen::hostKind(paths);
        if (host != 0 && host != m_setupHost) {
            m_setupHost = host;
            emit changed();
        }
        if (newest.isEmpty()) {
            m_polling = false;
            m_shotFailures = 0;
            if (!m_shot && m_shotState != QLatin1String("none")) {
                m_shotState = QStringLiteral("none");
                emit shotChanged();
            }
            return;
        }
        const QString id = newest.value("id").toString();
        const QString seen = id + QLatin1Char(':') + QString::number(seconds(newest.value("last_active")), 'f', 3);
        if (seen == m_seenKey) {
            m_polling = false;
            m_shotFailures = 0;
            return;
        }
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("limit"), m_shotFound ? QStringLiteral("8") : QStringLiteral("40"));
        q.addQueryItem(QStringLiteral("order"), QStringLiteral("latest"));
        q.addQueryItem(QStringLiteral("profile"), profile);
        m_client->get(QStringLiteral("/api/sessions/%1/messages").arg(QString::fromLatin1(QUrl::toPercentEncoding(id))), q,
                      [this, profile, seen, failed](int status2, const QByteArray &body2) {
            if (profile != m_profile || !m_open) {
                m_polling = false;
                return;
            }
            if (status2 != 200) {
                failed();
                return;
            }
            m_polling = false;
            m_shotFailures = 0;
            m_seenKey = seen;
            const auto shot = Screen::latestShot(QJsonDocument::fromJson(body2).object().value("messages").toArray());
            if (shot) {
                m_shotFound = true;
                if (!m_shot || m_shot->id != shot->id)
                    loadShot(*shot);
            } else if (!m_shot && m_shotState != QLatin1String("none")) {
                m_shotState = QStringLiteral("none");
                emit shotChanged();
            } else if (m_shotState == QLatin1String("unreachable")) {
                m_shotState = m_shot ? QStringLiteral("shown") : QStringLiteral("none");
                emit shotChanged();
            }
        });
    });
}

void ScreenPage::loadShot(const Screen::Shot &shot) {
    if (m_shotImage.isNull()) {
        m_shotState = QStringLiteral("loading");
        emit shotChanged();
    }
    const QString profile = m_profile;
    auto take = [this, shot, profile](const QImage &image, bool gone) {
        if (profile != m_profile || !m_open)
            return;
        if (image.isNull()) {
            if (gone) {
                m_shot = shot;
                m_shotImage = QImage();
                m_shotState = QStringLiteral("expired");
                emit shotChanged();
            }
            return;
        }
        m_shot = shot;
        m_shotImage = image;
        m_shotState = QStringLiteral("shown");
        emit shotChanged();
    };
    if (shot.source.startsWith(QLatin1String("data:image/"))) {
        const qsizetype comma = shot.source.indexOf(QLatin1Char(','));
        QImage image;
        image.loadFromData(QByteArray::fromBase64(shot.source.mid(comma + 1).toLatin1()));
        take(image, image.isNull());
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("path"), shot.source);
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->download(QStringLiteral("/api/fs/download"), query, 32ll * 1024 * 1024, [take](int status, const QByteArray &body) {
        QImage image;
        if (status == 200)
            image.loadFromData(body);
        take(image, status == 404 || status == 410 || (status == 200 && image.isNull()));
    });
}

void ScreenPage::onEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    if (type == QLatin1String("display.status")) {
        const auto status = Screen::parseStatus(payload);
        if (!status)
            return;
        QString profile = payload.value("profile").toString();
        if (profile.isEmpty())
            for (auto it = m_known.cbegin(); it != m_known.cend(); ++it)
                if (!status->profileKey.isEmpty() && it.value().profileKey == status->profileKey)
                    profile = it.key();
        if (profile.isEmpty())
            return;
        if (m_open && profile == m_profile) {
            m_unavailable.remove(profile);
            applyStatus(*status);
            afterStatus();
        } else {
            m_known.insert(profile, *status);
        }
        return;
    }
    if (type == QLatin1String("display.lease")) {
        const auto next = Screen::parseLease(payload.value("lease"));
        const QString profileKey = payload.value("profile_key").toString();
        if (!next || !m_open || !m_status || (!profileKey.isEmpty() && !m_status->profileKey.isEmpty() && profileKey != m_status->profileKey))
            return;
        applyLease(*next);
        return;
    }
    if (!m_open || m_state != QLatin1String("screenshots"))
        return;
    if (type != QLatin1String("tool.start") && type != QLatin1String("tool.complete"))
        return;
    const bool owned = m_listed.contains(sessionId) || (m_owner && m_owner(sessionId, m_profile));
    if (!owned)
        return;
    const QString tool = payload.value("name").toString().isEmpty() ? payload.value("tool_name").toString() : payload.value("name").toString();
    if (!Screen::isScreenshotTool(tool))
        return;
    if (type == QLatin1String("tool.start")) {
        m_working = Screen::shotCaption(tool, payload.value("args").toObject());
        emit shotChanged();
        return;
    }
    m_working.clear();
    emit shotChanged();
    if (const auto shot = Screen::liveShot(payload, nowMs() / 1000.0); shot && (!m_shot || m_shot->id != shot->id))
        loadShot(*shot);
}

// ------------------------------------------------------------------------------------------------ the stage

ScreenStage::ScreenStage(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setFlag(ItemIsFocusScope, false);
    setActiveFocusOnTab(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
}

void ScreenStage::setPage(ScreenPage *page) {
    if (page == m_page)
        return;
    if (m_page)
        m_page->disconnect(this);
    m_page = page;
    if (m_page) {
        for (auto signal : {&ScreenPage::frameChanged, &ScreenPage::shotChanged})
            connect(m_page, signal, this, [this, signal] {
                if ((signal == &ScreenPage::shotChanged) != m_shot)
                    return;
                m_dirty = true;
                update();
                emit pictureChanged();
            });
        connect(m_page, &ScreenPage::changed, this, [this] {
            if (m_page && !m_page->mine() && !m_pressed.isEmpty())
                m_pressed.clear();
        });
    }
    m_dirty = true;
    update();
    emit pageChanged();
    emit pictureChanged();
}

void ScreenStage::setShot(bool shot) {
    if (shot == m_shot)
        return;
    m_shot = shot;
    m_dirty = true;
    update();
    emit pageChanged();
    emit pictureChanged();
}

QImage ScreenStage::image() const {
    return !m_page ? QImage() : m_shot ? m_page->shotImage() : m_page->frame();
}

QRectF ScreenStage::picture() const {
    const QImage shown = image();
    if (shown.isNull() || width() <= 0 || height() <= 0)
        return {};
    const double fw = shown.width(), fh = shown.height();
    const double scale = qMin(width() / fw, height() / fh);
    const double w = fw * scale, h = fh * scale;
    return QRectF((width() - w) / 2, (height() - h) / 2, w, h);
}

QPoint ScreenStage::toScreen(const QPointF &point) const {
    const QRectF r = picture();
    const QImage shown = image();
    if (r.isEmpty() || shown.isNull())
        return {};
    const double x = (point.x() - r.x()) / r.width() * shown.width();
    const double y = (point.y() - r.y()) / r.height() * shown.height();
    return QPoint(qBound(0, int(x), shown.width() - 1), qBound(0, int(y), shown.height() - 1));
}

void ScreenStage::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickItem::geometryChange(now, before);
    update();
    emit pictureChanged();
}

QSGNode *ScreenStage::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    const QRectF r = picture();
    if (r.isEmpty() || !window()) {
        delete old;
        return nullptr;
    }
    auto *node = static_cast<QSGImageNode *>(old);
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_dirty = true;
    }
    const QImage shown = image();
    if (m_dirty) {
        node->setTexture(window()->createTextureFromImage(shown));
        m_dirty = false;
    }
    node->setRect(r);
    node->setSourceRect(QRectF(0, 0, shown.width(), shown.height()));
    return node;
}

void ScreenStage::send(const QPointF &at, Qt::MouseButtons buttons) {
    if (!live())
        return;
    int mask = 0;
    if (buttons & Qt::LeftButton)
        mask |= 1;
    if (buttons & Qt::MiddleButton)
        mask |= 2;
    if (buttons & Qt::RightButton)
        mask |= 4;
    const QPoint p = toScreen(at);
    m_page->pointer(p.x(), p.y(), mask);
}

void ScreenStage::mousePressEvent(QMouseEvent *event) {
    if (!live()) {
        event->ignore();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    send(event->position(), event->buttons());
    event->accept();
}

void ScreenStage::mouseReleaseEvent(QMouseEvent *event) {
    send(event->position(), event->buttons());
    event->accept();
}

void ScreenStage::mouseMoveEvent(QMouseEvent *event) {
    send(event->position(), event->buttons());
    event->accept();
}

void ScreenStage::hoverMoveEvent(QHoverEvent *event) {
    if (live())
        send(event->position(), Qt::NoButton);
    QQuickItem::hoverMoveEvent(event);
}

void ScreenStage::wheelEvent(QWheelEvent *event) {
    if (!live()) {
        event->ignore();
        return;
    }
    m_wheel += event->angleDelta().y();
    const int steps = m_wheel / 120;
    if (steps != 0) {
        m_wheel -= steps * 120;
        const QPoint p = toScreen(event->position());
        m_page->wheel(p.x(), p.y(), steps);
    }
    event->accept();
}

bool ScreenStage::event(QEvent *event) {
    // While in control, the keys go to the screen, Lookout's own shortcuts included.
    if (event->type() == QEvent::ShortcutOverride && live()) {
        event->accept();
        return true;
    }
    return QQuickItem::event(event);
}

void ScreenStage::keyPressEvent(QKeyEvent *event) {
    if (!live()) {
        QQuickItem::keyPressEvent(event);
        return;
    }
    const quint32 sym = Rfb::keysymFor(event);
    const quint32 code = event->nativeScanCode() ? event->nativeScanCode() : quint32(event->key());
    if (sym) {
        m_pressed.insert(code, sym);
        m_page->key(sym, true);
    }
    event->accept();
}

void ScreenStage::keyReleaseEvent(QKeyEvent *event) {
    if (!live()) {
        QQuickItem::keyReleaseEvent(event);
        return;
    }
    if (event->isAutoRepeat()) {
        event->accept();
        return;
    }
    const quint32 code = event->nativeScanCode() ? event->nativeScanCode() : quint32(event->key());
    const quint32 sym = m_pressed.contains(code) ? m_pressed.take(code) : Rfb::keysymFor(event);
    m_page->key(sym, false);
    event->accept();
}

void ScreenStage::focusOutEvent(QFocusEvent *event) {
    if (m_page)
        for (quint32 sym : std::as_const(m_pressed))
            m_page->key(sym, false);
    m_pressed.clear();
    QQuickItem::focusOutEvent(event);
}
