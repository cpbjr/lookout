// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "browserwatch.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <QWebSocketProtocol>
#include <cmath>
#include <utility>

namespace BrowserWatch {

bool isBrowserId(const QString &id) {
    if (id.size() != 24)
        return false;
    for (const QChar c : id) {
        const ushort u = c.unicode();
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f')))
            return false;
    }
    return true;
}

QString watchPath(const QString &id, const QString &base) {
    if (!isBrowserId(id) || base.isEmpty())
        return {};
    return base + QStringLiteral("/sessions/") + id + QStringLiteral("/watch");
}

QString normalizeUrl(const QString &input) {
    const QString value = input.trimmed();
    if (value.isEmpty())
        return {};
    static const QRegularExpression scheme(QStringLiteral(R"(^https?://)"), QRegularExpression::CaseInsensitiveOption);
    if (scheme.match(value).hasMatch())
        return value.left(2048);
    static const QRegularExpression host(QStringLiteral(R"(^[a-z0-9-]+(\.[a-z0-9-]+)+(:\d+)?(/\S*)?$)"),
                                         QRegularExpression::CaseInsensitiveOption);
    if (host.match(value).hasMatch())
        return QStringLiteral("https://") + value.left(2048);
    return QStringLiteral("https://duckduckgo.com/?q=") + QString::fromLatin1(QUrl::toPercentEncoding(value));
}

QStringList pasteChunks(const QString &text, int size) {
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList chunks;
    QString current;
    int length = 0;
    for (const QChar c : normalized) {
        if (length + 1 > size && !current.isEmpty()) {
            chunks.append(current);
            if (chunks.size() == 50)
                return chunks;
            current.clear();
            length = 0;
        }
        current.append(c);
        ++length;
    }
    if (!current.isEmpty() && chunks.size() < 50)
        chunks.append(current);
    return chunks;
}

int retryDelayMs(int attempt) {
    return qMin(10000, 1000 << qMin(qMax(0, attempt - 1), 4));
}

std::optional<ViewState> parseState(const QJsonObject &object) {
    const QJsonValue tabsValue = object.value("tabs");
    const QJsonObject control = object.value("control").toObject();
    const QString controlState = control.value("state").toString();
    if (!tabsValue.isArray() || (controlState != QLatin1String("bot") && controlState != QLatin1String("waiting")
                                 && controlState != QLatin1String("person")))
        return std::nullopt;
    ViewState state;
    const QJsonArray tabs = tabsValue.toArray();
    for (const QJsonValue &value : tabs) {
        if (state.tabs.size() >= 64)
            break;
        const QJsonObject tab = value.toObject();
        const QString id = tab.value("id").toString();
        if (id.isEmpty() || id.size() > 256)
            continue;
        state.tabs.append({id, tab.value("title").toString().left(300), tab.value("url").toString().left(4096)});
    }
    state.tab = object.value("tab").toString();
    state.follow = object.value("follow").toBool(true);
    state.control = controlState;
    state.mine = control.value("mine").toBool();
    const double epochValue = control.value("epoch").toDouble(-1);
    state.epoch = std::isfinite(epochValue) && std::abs(epochValue) < 9e15 ? int(epochValue) : -1;
    const QString ask = object.value("ask").toString().trimmed();
    if (!ask.isEmpty())
        state.ask = ask.left(200);
    return state;
}

std::optional<FrameBytes> parseFrame(const QJsonObject &object) {
    const double seqValue = object.value("seq").toDouble(-1);
    const double width = object.value("width").toDouble(0);
    const double height = object.value("height").toDouble(0);
    if (!std::isfinite(seqValue) || seqValue < 1 || seqValue > 2147483647.0 || !std::isfinite(width)
        || !std::isfinite(height) || width <= 0 || height <= 0 || width > MaxDimension || height > MaxDimension)
        return std::nullopt;
    const QString image = object.value("image").toString();
    static const QString prefix = QStringLiteral("data:image/jpeg;base64,");
    if (image.size() > MaxFrameImage + prefix.size() || !image.startsWith(prefix))
        return std::nullopt;
    const QByteArray jpeg = QByteArray::fromBase64(image.mid(prefix.size()).toLatin1());
    if (jpeg.size() <= 4)
        return std::nullopt;
    FrameBytes frame;
    frame.seq = int(seqValue);
    frame.tab = object.value("tab").toString();
    const double epochValue = object.value("epoch").toDouble(-1);
    frame.epoch = std::isfinite(epochValue) && std::abs(epochValue) < 9e15 ? int(epochValue) : -1;
    frame.width = width;
    frame.height = height;
    frame.jpeg = jpeg;
    return frame;
}

} // namespace BrowserWatch

BrowserWatchPage::BrowserWatchPage(QObject *parent) : QObject(parent) {
    m_retryTimer.setSingleShot(true);
    m_watchdog.setSingleShot(true);
    for (int i = 0; i < 16; ++i)
        m_viewer += QString::number(QRandomGenerator::global()->bounded(16), 16);
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_ended || m_pluginMissing)
            return;
        connectWatch(m_generation);
    });
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        if (!m_open || m_ended)
            return;
        m_socket.abort();
        if (!m_pluginMissing) {
            m_stalled = true;
            m_link = QStringLiteral("stalled");
            emit changed();
            scheduleRetry(m_generation);
        }
    });
    connect(&m_socket, &QWebSocket::connected, this, [this] {
        m_opening = false;
        m_stalled = false;
        m_link = QStringLiteral("connecting");
        restartWatchdog();
        sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("hello")}, {QStringLiteral("viewer"), m_viewer}});
        if (m_viewWidthValue > 0 && m_viewHeightValue > 0) {
            sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("view")},
                                 {QStringLiteral("width"), m_viewWidthValue},
                                 {QStringLiteral("height"), m_viewHeightValue},
                                 {QStringLiteral("scale"), m_viewScaleValue}});
        }
        emit changed();
    });
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        m_opening = false;
        if (!m_open || m_ended || m_pluginMissing)
            return;
        m_link = m_stalled ? QStringLiteral("stalled") : QStringLiteral("reconnecting");
        emit changed();
        scheduleRetry(m_generation);
    });
    // QWebSocket's error signal is errorOccurred from Qt 6.5; older Qt calls it error.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
#else
    connect(&m_socket, qOverload<QAbstractSocket::SocketError>(&QWebSocket::error), this, [this](QAbstractSocket::SocketError) {
#endif
        m_opening = false;
        if (!m_open || m_ended || m_pluginMissing)
            return;
        m_link = QStringLiteral("reconnecting");
        emit changed();
        scheduleRetry(m_generation);
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &BrowserWatchPage::handleText);
}

void BrowserWatchPage::setClient(GatewayClient *client) {
    m_client = client;
}

void BrowserWatchPage::connectionReady() {
    if (!m_open || m_ended || m_rowId.isEmpty() || m_socket.state() == QAbstractSocket::ConnectedState)
        return;
    m_attempt = 0;
    connectWatch(m_generation);
}

void BrowserWatchPage::connectionClosed() {
    closeSocket(false);
    if (m_open) {
        m_link = QStringLiteral("connecting");
        emit changed();
    }
}

void BrowserWatchPage::reset() {
    const bool wasOpen = m_open;
    closeSocket(false);
    ++m_generation;
    m_open = false;
    m_ended = false;
    m_pluginMissing = false;
    m_opening = false;
    m_stalled = false;
    m_retryTimer.stop();
    m_watchdog.stop();
    m_link = QStringLiteral("idle");
    m_profile.clear();
    m_botName.clear();
    m_rowId.clear();
    m_pluginBase.clear();
    m_state = {};
    m_pendingTyping.clear();
    m_notice.clear();
    const bool hadFrame = !m_image.isNull();
    m_image = QImage();
    m_lastSeq = 0;
    m_frameFailures = 0;
    m_pageWidth = 0;
    m_pageHeight = 0;
    if (wasOpen)
        emit openChanged();
    if (hadFrame)
        emit frameChanged();
    emit changed();
}

bool BrowserWatchPage::watchFor(const QString &profile, const QString &botName, const QString &rowId) {
    if (m_open)
        close();
    m_profile = profile;
    m_botName = botName;
    m_rowId = rowId;
    m_pluginBase.clear();
    m_state = {};
    m_pendingTyping.clear();
    m_notice.clear();
    m_ended = false;
    m_pluginMissing = false;
    m_opening = false;
    m_stalled = false;
    m_lastSeq = 0;
    m_frameFailures = 0;
    m_attempt = 0;
    m_pageWidth = 0;
    m_pageHeight = 0;
    m_image = QImage();
    ++m_generation;
    m_open = true;
    emit openChanged();
    emit frameChanged();
    if (rowId.isEmpty() || !BrowserWatch::isBrowserId(rowId)) {
        m_link = QStringLiteral("empty");
        emit changed();
        return true;
    }
    m_link = QStringLiteral("connecting");
    emit changed();
    if (m_client && m_client->status() == GatewayClient::Status::Connected)
        connectWatch(m_generation);
    return true;
}

void BrowserWatchPage::close() {
    if (!m_open)
        return;
    if (mine() || waiting())
        sendControl(QStringLiteral("give"));
    closeSocket(true);
    ++m_generation;
    m_retryTimer.stop();
    m_watchdog.stop();
    m_open = false;
    m_ended = false;
    m_pluginMissing = false;
    m_opening = false;
    m_stalled = false;
    m_link = QStringLiteral("idle");
    m_state = {};
    m_pendingTyping.clear();
    m_notice.clear();
    m_profile.clear();
    m_botName.clear();
    m_rowId.clear();
    const bool hadFrame = !m_image.isNull();
    m_image = QImage();
    m_lastSeq = 0;
    m_frameFailures = 0;
    m_pageWidth = 0;
    m_pageHeight = 0;
    emit openChanged();
    if (hadFrame)
        emit frameChanged();
    emit changed();
}

void BrowserWatchPage::closeSocket(bool closeNormally) {
    m_watchdog.stop();
    if (m_socket.state() == QAbstractSocket::ConnectedState || m_socket.state() == QAbstractSocket::ConnectingState) {
        if (closeNormally)
            m_socket.close();
        else
            m_socket.abort();
    }
}

void BrowserWatchPage::retry() {
    if (!m_open || m_rowId.isEmpty())
        return;
    m_retryTimer.stop();
    m_ended = false;
    m_pluginMissing = false;
    m_attempt = 0;
    m_link = QStringLiteral("connecting");
    m_pluginBase.clear();
    ++m_generation;
    emit changed();
    connectWatch(m_generation);
}

void BrowserWatchPage::connectWatch(int generation) {
    if (generation != m_generation || !m_open || m_ended || m_pluginMissing || m_opening
        || m_socket.state() == QAbstractSocket::ConnectedState)
        return;
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_link = QStringLiteral("connecting");
        emit changed();
        return;
    }
    if (m_pluginBase.isEmpty()) {
        checkHealth({QStringLiteral("/api/plugins/hermes-hq-browser"),
                     QStringLiteral("/api/plugins/dispatch-browser")}, 0, generation);
        return;
    }
    openSocket(generation);
}

void BrowserWatchPage::checkHealth(const QStringList &candidates, int index, int generation) {
    if (generation != m_generation || !m_open || !m_client)
        return;
    if (index >= candidates.size()) {
        m_pluginMissing = true;
        m_link = QStringLiteral("missing");
        emit changed();
        return;
    }
    const QString candidate = candidates.at(index);
    m_client->get(candidate + QStringLiteral("/health"), {}, [this, candidates, index, generation, candidate](int status, const QByteArray &) {
        if (generation != m_generation || !m_open || !m_client)
            return;
        if (status == 200) {
            m_pluginBase = candidate;
            m_attempt = 0;
            openSocket(generation);
        } else if (status == 404) {
            checkHealth(candidates, index + 1, generation);
        } else {
            scheduleRetry(generation);
        }
    });
}

void BrowserWatchPage::openSocket(int generation) {
    if (generation != m_generation || !m_open || !m_client || m_pluginBase.isEmpty() || m_opening
        || m_socket.state() == QAbstractSocket::ConnectedState)
        return;
    const QString path = BrowserWatch::watchPath(m_rowId, m_pluginBase);
    if (path.isEmpty()) {
        m_link = QStringLiteral("empty");
        emit changed();
        return;
    }
    m_opening = true;
    m_client->post(QStringLiteral("/api/auth/ws-ticket"), {}, {}, [this, generation, path](int status, const QByteArray &body) {
        if (generation != m_generation || !m_open || !m_client) {
            m_opening = false;
            return;
        }
        const QString ticket = QJsonDocument::fromJson(body).object().value("ticket").toString();
        if (status != 200 || ticket.isEmpty()) {
            m_opening = false;
            if (status == 404) {
                m_pluginMissing = true;
                m_link = QStringLiteral("missing");
            }
            scheduleRetry(generation);
            emit changed();
            return;
        }
        QUrl url = m_client->base();
        url.setScheme(url.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
        QString prefix = url.path();
        while (prefix.endsWith(QLatin1Char('/')))
            prefix.chop(1);
        url.setPath(prefix + path);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("ticket"), QString::fromLatin1(QUrl::toPercentEncoding(ticket)));
        url.setQuery(query);
        url.setFragment(QString());
        if (m_socket.state() != QAbstractSocket::UnconnectedState)
            m_socket.abort();
        m_socket.open(QNetworkRequest(url));
    });
}

void BrowserWatchPage::scheduleRetry(int generation) {
    if (generation != m_generation || !m_open || m_ended || m_pluginMissing || m_retryTimer.isActive())
        return;
    ++m_attempt;
    m_retryTimer.start(BrowserWatch::retryDelayMs(m_attempt));
}

void BrowserWatchPage::restartWatchdog() {
    m_watchdog.start(25000);
}

void BrowserWatchPage::handleText(const QString &text) {
    if (text.size() > BrowserWatch::MaxMessage)
        return;
    restartWatchdog();
    const QJsonObject object = QJsonDocument::fromJson(text.toUtf8()).object();
    if (object.isEmpty())
        return;
    const QString type = object.value("type").toString();
    if (type == QLatin1String("ping")) {
        sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("pong")}});
    } else if (type == QLatin1String("state")) {
        const auto state = BrowserWatch::parseState(object);
        if (!state)
            return;
        m_state = *state;
        m_link = QStringLiteral("live");
        m_attempt = 0;
        m_stalled = false;
        m_ended = false;
        flushTyping();
        emit changed();
    } else if (type == QLatin1String("frame")) {
        const auto frame = BrowserWatch::parseFrame(object);
        if (!frame || frame->seq <= m_lastSeq)
            return;
        QBuffer buffer;
        buffer.setData(frame->jpeg);
        QImageReader reader(&buffer, "jpeg");
        const QSize declared = reader.size();
        const bool tooBig = !declared.isValid() || declared.width() > BrowserWatch::MaxDimension
                            || declared.height() > BrowserWatch::MaxDimension
                            || double(declared.width()) * double(declared.height()) > 33554432.0;
        const QImage image = tooBig ? QImage() : reader.read();
        if (image.isNull() || image.width() > BrowserWatch::MaxDimension || image.height() > BrowserWatch::MaxDimension
            || double(image.width()) * double(image.height()) > 33554432.0) {
            if (++m_frameFailures >= 3) {
                m_socket.close(QWebSocketProtocol::CloseCodeProtocolError, QStringLiteral("bad frames"));
                scheduleRetry(m_generation);
            }
            return;
        }
        m_frameFailures = 0;
        m_lastSeq = frame->seq;
        m_image = image;
        m_pageWidth = int(std::round(frame->width));
        m_pageHeight = int(std::round(frame->height));
        ++m_frameCount;
        sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("ack")}, {QStringLiteral("seq"), frame->seq}});
        emit frameChanged();
    } else if (type == QLatin1String("ended")) {
        const QString reason = object.value("reason").toString();
        if (reason == QLatin1String("unresponsive")) {
            m_stalled = true;
            m_link = QStringLiteral("stalled");
            m_socket.close();
            scheduleRetry(m_generation);
        } else if (reason == QLatin1String("error")) {
            m_link = QStringLiteral("reconnecting");
            m_socket.close();
            scheduleRetry(m_generation);
        } else {
            m_ended = true;
            m_link = QStringLiteral("ended");
        }
        emit changed();
    } else if (type == QLatin1String("error")) {
        m_notice = object.value("message").toString().left(300);
        if (m_notice.isEmpty())
            m_notice = tr("The browser didn’t take that.");
        emit changed();
    } else if (type == QLatin1String("copied")) {
        if (QGuiApplication::clipboard())
            QGuiApplication::clipboard()->setText(object.value("text").toString().left(65536));
    }
}

void BrowserWatchPage::flushTyping() {
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (!mine() && !waiting()) {
        m_pendingTyping.clear();
        return;
    }
    const QList<QJsonObject> pending = std::exchange(m_pendingTyping, {});
    for (const QJsonObject &input : pending)
        sendInput(input);
}

void BrowserWatchPage::sendJson(const QJsonObject &object) {
    if (m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
}

void BrowserWatchPage::sendControl(const QString &type) {
    sendJson(QJsonObject{{QStringLiteral("type"), type}});
}

void BrowserWatchPage::sendInput(const QJsonObject &input, bool typing) {
    if (!m_open)
        return;
    QJsonObject object = input;
    if (m_socket.state() != QAbstractSocket::ConnectedState) {
        if (typing && m_pendingTyping.size() < 400)
            m_pendingTyping.append(object);
        return;
    }
    if (!mine() && !waiting()) {
        if (typing && m_pendingTyping.size() < 400)
            m_pendingTyping.append(object);
        return;
    }
    if (m_state.epoch >= 0)
        object.insert(QStringLiteral("epoch"), m_state.epoch);
    sendJson(object);
}

QString BrowserWatchPage::statusText() const {
    if (m_link == QLatin1String("empty"))
        return tr("No Browser Open");
    if (m_link == QLatin1String("missing") || m_pluginMissing)
        return tr("Needs the Browser Add-on");
    if (m_link == QLatin1String("ended") || m_ended)
        return tr("The browser closed");
    if (m_link == QLatin1String("connecting"))
        return tr("Connecting…");
    if (m_link == QLatin1String("reconnecting"))
        return tr("Reconnecting…");
    if (m_link == QLatin1String("stalled"))
        return tr("Stalled — reconnecting…");
    if (m_link == QLatin1String("live")) {
        if (!m_state.ask.isEmpty())
            return m_state.ask;
        if (mine())
            return tr("You’re using its browser");
        if (waiting())
            return tr("Handing you its browser…");
        if (someoneElse())
            return tr("Someone else is using its browser");
        return tr("Watching");
    }
    return tr("Not watching");
}

QString BrowserWatchPage::currentTitle() const {
    for (const auto &tab : m_state.tabs)
        if (tab.id == m_state.tab)
            return tab.title;
    return m_state.tabs.isEmpty() ? QString() : m_state.tabs.first().title;
}

QString BrowserWatchPage::currentUrl() const {
    for (const auto &tab : m_state.tabs)
        if (tab.id == m_state.tab)
            return tab.url;
    return m_state.tabs.isEmpty() ? QString() : m_state.tabs.first().url;
}

QVariantList BrowserWatchPage::tabs() const {
    QVariantList out;
    for (const auto &tab : m_state.tabs)
        out.append(QVariantMap{{QStringLiteral("id"), tab.id}, {QStringLiteral("title"), tab.title},
                               {QStringLiteral("url"), tab.url}, {QStringLiteral("current"), tab.id == m_state.tab}});
    return out;
}

QString BrowserWatchPage::frameSource() const {
    return m_image.isNull() ? QString() : QStringLiteral("image://browserwatch/%1").arg(m_frameCount);
}

void BrowserWatchPage::takeControl() {
    sendControl(QStringLiteral("take"));
}

void BrowserWatchPage::giveBack() {
    sendControl(QStringLiteral("give"));
}

void BrowserWatchPage::followBot() {
    sendControl(QStringLiteral("follow"));
}

void BrowserWatchPage::selectTab(const QString &id) {
    if (!id.isEmpty() && id.size() <= 256)
        sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("tab")}, {QStringLiteral("id"), id}});
}

void BrowserWatchPage::setViewSize(int width, int height, double scale) {
    if (width <= 0 || height <= 0)
        return;
    m_viewWidthValue = qBound(64, width, 2048);
    m_viewHeightValue = qBound(64, height, 2048);
    m_viewScaleValue = qBound(1.0, std::isfinite(scale) ? scale : 1.0, 3.0);
    sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("view")}, {QStringLiteral("width"), m_viewWidthValue},
                         {QStringLiteral("height"), m_viewHeightValue}, {QStringLiteral("scale"), m_viewScaleValue}});
}

void BrowserWatchPage::pointer(const QString &type, double x, double y) {
    if (type != QLatin1String("move") && type != QLatin1String("tap") && type != QLatin1String("down")
        && type != QLatin1String("up"))
        return;
    const auto unit = [](double v) { return std::round(qBound(0.0, v, 1.0) * 10000.0) / 10000.0; };
    sendInput(QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("x"), unit(x)}, {QStringLiteral("y"), unit(y)}});
}

void BrowserWatchPage::scroll(double x, double y, int dx, int dy) {
    const auto unit = [](double v) { return std::round(qBound(0.0, v, 1.0) * 10000.0) / 10000.0; };
    sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("scroll")}, {QStringLiteral("x"), unit(x)},
                          {QStringLiteral("y"), unit(y)}, {QStringLiteral("dx"), dx}, {QStringLiteral("dy"), dy}});
}

void BrowserWatchPage::text(const QString &value) {
    for (const QString &chunk : BrowserWatch::pasteChunks(value))
        sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), chunk}}, true);
}

void BrowserWatchPage::key(const QString &value) {
    if (!value.isEmpty())
        sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("key")}, {QStringLiteral("key"), value.left(64)}}, true);
}

void BrowserWatchPage::go(const QString &address) {
    const QString url = BrowserWatch::normalizeUrl(address);
    if (!url.isEmpty())
        sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("go")}, {QStringLiteral("url"), url}});
}

void BrowserWatchPage::nav(const QString &action) {
    if (action == QLatin1String("back") || action == QLatin1String("forward") || action == QLatin1String("reload"))
        sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("nav")}, {QStringLiteral("action"), action}});
}

void BrowserWatchPage::copy() {
    sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("copy")}});
}

void BrowserWatchPage::selectAll() {
    sendInput(QJsonObject{{QStringLiteral("type"), QStringLiteral("select_all")}});
}

QImage BrowserWatchProvider::requestImage(const QString &, QSize *size, const QSize &requestedSize) {
    QImage image = m_page ? m_page->frameImage() : QImage();
    if (size)
        *size = image.size();
    if (!image.isNull() && requestedSize.isValid() && requestedSize != image.size())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}
