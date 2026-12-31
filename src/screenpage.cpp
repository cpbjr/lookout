// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "screen.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QWebSocketProtocol>
#include <QWheelEvent>
#include <QInputMethodEvent>
#include <algorithm>
#include <cmath>
#include <memory>
#include <qqml.h>

namespace {
qint64 nowMs() {
    return QDateTime::currentMSecsSinceEpoch();
}
double nowSeconds() {
    return double(nowMs()) / 1000.0;
}
const QString HealthCurrent = QStringLiteral("/api/plugins/hermes-hq-screen/health");
const QString HealthLegacy = QStringLiteral("/api/plugins/dispatch-screen/health");
} // namespace

ScreenPage::ScreenPage(QObject *parent) : QObject(parent) {
    auto single = [](QTimer &timer) { timer.setSingleShot(true); };
    single(m_statusTimer);
    single(m_retryTimer);
    single(m_healthTimer);
    single(m_feedTimer);
    single(m_stuckTimer);
    single(m_firstPictureTimer);
    single(m_pongTimer);
    single(m_noticeTimer);
    m_ageTimer.setInterval(5000);
    m_pingTimer.setInterval(20000);
    m_fallbackRefreshTimer.setInterval(5000);

    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_left || m_status || m_unavailable || m_statusFailure)
            return;
        m_statusFailure = QString();
        emit changed();
    });
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_left || !m_autoRetry || m_connection != QLatin1String("attaching"))
            return;
        attach(true);
    });
    connect(&m_healthTimer, &QTimer::timeout, this, [this] { readHealth(); });
    connect(&m_feedTimer, &QTimer::timeout, this, [this] { tickFeed(); });
    connect(&m_ageTimer, &QTimer::timeout, this, [this] {
        if (m_open && !m_left && fallbackVisible())
            emit changed();
    });
    connect(&m_stuckTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_left || m_socketGeneration != m_attachGeneration)
            return;
        if (!m_decoderMidUpdate && m_firstPicture)
            return;
        detach();
        handleUnexpectedEnd();
        emit changed();
    });
    connect(&m_firstPictureTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_left || !m_socketConnected || !m_firstPicture)
            return;
        handleNoPicture();
    });
    connect(&m_pingTimer, &QTimer::timeout, this, [this] {
        if (!m_socketConnected || m_socket.state() != QAbstractSocket::ConnectedState)
            return;
        m_socket.ping();
        m_pongTimer.start(10000);
    });
    connect(&m_pongTimer, &QTimer::timeout, this, [this] {
        if (!m_socketConnected)
            return;
        m_socket.abort();
    });
    connect(&m_noticeTimer, &QTimer::timeout, this, [this] {
        if (m_notice.isEmpty())
            return;
        m_notice.clear();
        emit changed();
    });
    connect(&m_fallbackRefreshTimer, &QTimer::timeout, this, [this] {
        if (!m_open || m_left || phase() != QLatin1String("fallback"))
            return;
        openStatus(true);
    });

    connect(&m_socket, &QWebSocket::connected, this, [this] {
        if (!m_open || m_left || m_socketGeneration < 0 || m_socketGeneration != m_attachGeneration)
            return;
        m_socketConnected = true;
        m_dialing = false;
        m_firstPicture = true;
        m_streamEndedHandled = false;
        m_dialedAt = nowMs();
        m_pingTimer.start();
        emit changed();
    });
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        const int generation = m_socketGeneration;
        if (generation < 0 || generation != m_attachGeneration || !m_open || m_left)
            return;
        const int code = m_socketConnected ? int(m_socket.closeCode()) : 0;
        const QString reason = m_socket.closeReason();
        m_socketConnected = false;
        m_dialing = false;
        m_pingTimer.stop();
        m_pongTimer.stop();
        handleStreamEnd(generation, code, reason);
    });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
#else
    connect(&m_socket, qOverload<QAbstractSocket::SocketError>(&QWebSocket::error), this, [this](QAbstractSocket::SocketError) {
#endif
        if (!m_open || m_left || m_socketGeneration < 0 || m_socketGeneration != m_attachGeneration || m_socketConnected)
            return;
        const int generation = m_socketGeneration;
        const QString why = m_socket.errorString();
        m_socketGeneration = -1;
        handleAttachFailure(generation, why.isEmpty() ? tr("The display socket couldn’t open.") : Screen::plain(why),
                            m_autoRetry);
    });
    connect(&m_socket, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &data) {
        if (!m_open || m_left || m_socketGeneration < 0 || m_socketGeneration != m_attachGeneration || !m_socketConnected)
            return;
        if (data.size() > Screen::MaxMessage) {
            const int generation = m_socketGeneration;
            m_socketGeneration = -1;
            handleStreamEnd(generation, 1003, QStringLiteral("oversized"));
            return;
        }
        if (m_decoderMidUpdate)
            m_stuckTimer.start(8000);
        if (m_decoder)
            QMetaObject::invokeMethod(m_decoder, "feed", Qt::QueuedConnection, Q_ARG(QByteArray, data));
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &) {
        if (!m_open || m_left || m_socketGeneration < 0 || m_socketGeneration != m_attachGeneration)
            return;
        const int generation = m_socketGeneration;
        m_socketGeneration = -1;
        handleStreamEnd(generation, 1003, QStringLiteral("text-frame"));
    });
    connect(&m_socket, &QWebSocket::pong, this, [this](quint64, const QByteArray &) { m_pongTimer.stop(); });
    m_socket.setMaxAllowedIncomingMessageSize(Screen::MaxMessage);
}

ScreenPage::~ScreenPage() {
    m_left = true;
    ++m_statusGeneration;
    ++m_attachGeneration;
    m_socketGeneration = -1;
    m_statusTimer.stop();
    m_retryTimer.stop();
    m_healthTimer.stop();
    m_feedTimer.stop();
    m_ageTimer.stop();
    m_stuckTimer.stop();
    m_firstPictureTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    m_noticeTimer.stop();
    m_fallbackRefreshTimer.stop();
    stopDecoder();
    m_socket.abort();
}

void ScreenPage::setClient(GatewayClient *client) {
    m_client = client;
}

void ScreenPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
}

QJsonObject ScreenPage::saved() const {
    return m_saved;
}

QJsonObject ScreenPage::gatewayState() const {
    return m_gateway.isEmpty() ? QJsonObject() : m_saved.value(m_gateway).toObject();
}

void ScreenPage::storeGatewayState(const QJsonObject &state) {
    if (m_gateway.isEmpty())
        return;
    if (state.isEmpty())
        m_saved.remove(m_gateway);
    else
        m_saved.insert(m_gateway, state);
    if (m_savedCallback)
        m_savedCallback();
}

void ScreenPage::saveState() {
    if (m_savedCallback)
        m_savedCallback();
}

void ScreenPage::loadGateway() {
    m_own.clear();
    m_known.clear();
    m_profileForKey.clear();
    m_setupRequested.clear();
    m_setupMessage.clear();
    m_setupError.clear();
    m_healthRoute = 0;
}

void ScreenPage::setGateway(const QString &gateway) {
    if (m_gateway == gateway)
        return;
    if (m_open)
        close();
    m_gateway = gateway;
    loadGateway();
    emit changed();
}

void ScreenPage::reset() {
    const bool wasOpen = m_open;
    if (wasOpen)
        close();
    m_gateway.clear();
    loadGateway();
    ++m_statusGeneration;
    ++m_attachGeneration;
    m_statusTimer.stop();
    m_retryTimer.stop();
    m_healthTimer.stop();
    m_feedTimer.stop();
    m_ageTimer.stop();
    m_fallbackRefreshTimer.stop();
    m_noticeTimer.stop();
    m_image = QImage();
    ++m_frameCount;
    m_fallbackImage = QImage();
    ++m_fallbackRevision;
    emit frameChanged();
    emit changed();
}

void ScreenPage::connectionReady() {
    if (!m_open || m_left)
        return;
    m_unavailable = false;
    if (!m_status) {
        openStatus();
        return;
    }
    if (canAttach())
        attach(true, true);
    else {
        afterStatus();
    }
    if (isMac())
        syncHealth();
    if (fallbackVisible())
        scheduleFeed();
}

void ScreenPage::connectionClosed() {
    if (!m_open || m_left)
        return;
    ++m_statusGeneration;
    m_statusTimer.stop();
    m_retryTimer.stop();
    m_healthTimer.stop();
    m_feedTimer.stop();
    m_firstPictureTimer.stop();
    m_stuckTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    detach();
    m_connection = QStringLiteral("idle");
    m_autoRetry = false;
    m_busy = Busy::None;
    m_mask = 0;
    m_armed.clear();
    m_healthInFlight = false;
    m_feedBusy = false;
    emit changed();
}

bool ScreenPage::openFor(const QString &profile, const QString &botNameValue) {
    if (!m_client)
        return false;
    if (m_open)
        close();
    m_profile = profile;
    m_botName = botNameValue.isEmpty() ? profile : botNameValue;
    m_open = true;
    m_left = false;
    m_unavailable = false;
    m_status.reset();
    m_lease.reset();
    m_viewerId.clear();
    m_viewerHash.clear();
    m_priorStatus.reset();
    m_statusFailure.reset();
    m_connection = QStringLiteral("idle");
    m_connectionTitle.clear();
    m_connectionDetail.clear();
    m_errorLine.clear();
    m_notice.clear();
    m_busy = Busy::None;
    m_mask = 0;
    m_hasPointer = false;
    m_pointerX = -1;
    m_pointerY = -1;
    m_armed.clear();
    m_image = QImage();
    m_pageWidth = 0;
    m_pageHeight = 0;
    m_mac.reset();
    m_health = {};
    m_healthKnown = false;
    m_healthInFlight = false;
    m_healthGeneration++;
    m_healthTimer.stop();
    m_setupMessage.clear();
    m_setupError.clear();
    m_setupBusy = false;
    m_setupChecking = false;
    m_controlSetupOpen = false;
    m_feedState = QStringLiteral("searching");
    m_shot.reset();
    m_working.clear();
    m_recentSessions.clear();
    m_seen.clear();
    m_feedFound = false;
    m_feedFailures = 0;
    m_feedBusy = false;
    m_sessionHost = 0;
    m_setupHost = 0;
    m_loadFailures = 0;
    m_ticksSinceFailure = 0;
    m_loadAttempt = 0;
    m_loadedId.clear();
    m_loadedAttempt = -1;
    m_fallbackImage = QImage();
    ++m_fallbackRevision;
    m_feedVisible = false;
    m_rapidEvictions = 0;
    m_lastFailureAt = -1;
    m_ticketRetried = false;
    m_autoRetry = false;
    m_wasHolding = false;
    m_dialing = false;
    m_socketConnected = false;
    m_streamEndedHandled = false;
    m_firstPicture = true;
    m_decoderMidUpdate = false;
    m_lastResized = false;
    ++m_statusGeneration;
    ++m_attachGeneration;
    m_socketGeneration = -1;
    m_statusTimer.stop();
    m_retryTimer.stop();
    m_feedTimer.stop();
    m_ageTimer.stop();
    m_stuckTimer.stop();
    m_firstPictureTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    m_noticeTimer.stop();
    m_fallbackRefreshTimer.stop();
    stopDecoder();
    emit openChanged();
    emit frameChanged();
    emit changed();
    if (m_client->status() == GatewayClient::Status::Connected)
        openStatus();
    return true;
}

void ScreenPage::close() {
    if (!m_open)
        return;
    const QString profile = m_profile;
    const bool wasHolding = holding();
    const bool streamOpen = m_socketConnected && m_socket.state() == QAbstractSocket::ConnectedState
                            && (m_connection == QLatin1String("live") || m_connection == QLatin1String("attaching"));
    const auto saved = savedHold(profile);
    bool closeHandsBack = false;
    QString releaseId;
    if (wasHolding && streamOpen)
        closeHandsBack = true;
    else if (wasHolding && !m_viewerId.isEmpty())
        releaseId = m_viewerId;
    else if (saved)
        releaseId = saved->id;

    m_left = true;
    ++m_statusGeneration;
    ++m_attachGeneration;
    m_socketGeneration = -1;
    m_statusTimer.stop();
    m_retryTimer.stop();
    m_healthTimer.stop();
    m_feedTimer.stop();
    m_ageTimer.stop();
    m_stuckTimer.stop();
    m_firstPictureTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    m_noticeTimer.stop();
    m_fallbackRefreshTimer.stop();
    stopDecoder();
    if (closeHandsBack) {
        if (m_mask != 0 && m_hasPointer)
            m_socket.sendBinaryMessage(Screen::pointerMessage(0, m_pointerX, m_pointerY));
        if (m_socket.state() == QAbstractSocket::ConnectedState)
            m_socket.close(QWebSocketProtocol::CloseCodeNormal);
    } else if (m_socket.state() != QAbstractSocket::UnconnectedState) {
        m_socket.abort();
    }
    m_socketConnected = false;
    m_mask = 0;
    m_own.remove(profile);
    if (!releaseId.isEmpty() && m_client && m_client->status() == GatewayClient::Status::Connected) {
        const QString id = releaseId;
        const QString hash = Screen::viewerHash(id);
        m_client->call(QStringLiteral("display.lease.release"), Screen::releaseParams(profile, id, true),
                       [this, profile, id, hash](const QJsonValue &result, const QJsonObject &error) {
                           if (!error.isEmpty())
                               return;
                           const auto lease = Screen::parseLease(result.toObject().value(QStringLiteral("lease")));
                           if (!lease || !(lease->holder == Screen::Holder::Human && lease->viewerHash == hash)) {
                               const auto still = savedHold(profile);
                               if (still && still->id == id)
                                   forgetHold(profile);
                               if (m_own.value(profile) == id)
                                   m_own.remove(profile);
                           }
                       }, Screen::LeaseTimeoutMs);
    }
    saveState();
    m_own.remove(profile);
    m_open = false;
    m_left = false;
    m_profile.clear();
    m_botName.clear();
    m_status.reset();
    m_lease.reset();
    m_viewerId.clear();
    m_viewerHash.clear();
    m_priorStatus.reset();
    m_unavailable = false;
    m_statusFailure.reset();
    m_connection = QStringLiteral("idle");
    m_connectionTitle.clear();
    m_connectionDetail.clear();
    m_errorLine.clear();
    m_notice.clear();
    m_busy = Busy::None;
    m_hasPointer = false;
    m_pointerX = -1;
    m_pointerY = -1;
    m_armed.clear();
    m_image = QImage();
    ++m_frameCount;
    m_pageWidth = 0;
    m_pageHeight = 0;
    m_mac.reset();
    m_health = {};
    m_healthKnown = false;
    m_healthInFlight = false;
    m_healthGeneration++;
    m_setupMessage.clear();
    m_setupError.clear();
    m_setupBusy = false;
    m_setupChecking = false;
    m_controlSetupOpen = false;
    m_feedState = QStringLiteral("searching");
    m_shot.reset();
    m_working.clear();
    m_recentSessions.clear();
    m_seen.clear();
    m_feedFound = false;
    m_feedFailures = 0;
    m_feedBusy = false;
    m_sessionHost = 0;
    m_setupHost = 0;
    m_loadFailures = 0;
    m_ticksSinceFailure = 0;
    m_loadAttempt = 0;
    m_loadedId.clear();
    m_loadedAttempt = -1;
    m_fallbackImage = QImage();
    ++m_fallbackRevision;
    m_feedVisible = false;
    emit openChanged();
    emit frameChanged();
    emit changed();
}

QString ScreenPage::phase() const {
    if (!m_open)
        return QString();
    if (m_unavailable)
        return QStringLiteral("fallback");
    if (!m_status)
        return m_statusFailure ? QStringLiteral("no-answer") : QStringLiteral("connecting");
    const Screen::Status &status = *m_status;
    if (!status.supported)
        return QStringLiteral("fallback");
    if (!status.installed)
        return QStringLiteral("missing");
    if (!status.running)
        return status.blocker.isEmpty() ? QStringLiteral("off") : QStringLiteral("fallback");
    if (m_connection == QLatin1String("live"))
        return QStringLiteral("live");
    if (m_connection == QLatin1String("error"))
        return QStringLiteral("ended");
    return QStringLiteral("attaching");
}

QString ScreenPage::fallbackReason() const {
    if (m_unavailable)
        return QStringLiteral("unavailable");
    if (m_status && !m_status->supported)
        return QStringLiteral("unsupported");
    if (m_status && !m_status->running && !m_status->blocker.isEmpty())
        return QStringLiteral("blocked");
    return QStringLiteral("unsupported");
}

QString ScreenPage::failureText() const {
    if (!m_statusFailure)
        return QString();
    const QString raw = *m_statusFailure;
    const QString lead = raw.isEmpty() ? tr("The screen’s status never arrived.") : Screen::sentence(raw);
    return lead + QLatin1Char(' ') + tr("Check that the computer that runs Hermes is on and reachable, then try again.");
}

QString ScreenPage::caption() const {
    if (holding())
        return tr("You are in control");
    if (heldBefore())
        return tr("You were in control");
    if (otherHolds())
        return tr("Another viewer is in control");
    return tr("%1 is in control").arg(m_botName.isEmpty() ? tr("The bot") : m_botName);
}

QVariantList ScreenPage::notes() const {
    QVariantList list;
    auto add = [&](const QString &text, bool warning = false, bool action = false) {
        list.append(QVariantMap{{QStringLiteral("text"), text}, {QStringLiteral("warning"), warning},
                                {QStringLiteral("action"), action}});
    };
    if (heldBefore())
        add(tr("You were in control of this screen. Resume Control, or give it back to the bot."));
    if (otherHolds())
        add(tr("Another viewer has control. End Their Control gives it back to the bot."));
    if (isMac())
        add(tr("This is the Mac’s own screen, shared by all bots on this Mac."));
    if (isMac() && m_healthKnown && (!m_mac || !m_mac->control))
        add(tr("Control needs setup on this Mac before taps and typing can work."), true);
    if (isMac() && m_mac && m_mac->locked)
        add(tr("The Mac is locked: taps and typing are ignored until it is unlocked at the Mac."), true);
    if (isMac() && m_mac && m_mac->secureInput)
        add(tr("A password field has focus on the Mac, so macOS blocks typed text."), true);
    return list;
}

bool ScreenPage::enableControlRow() const {
    return isMac() && phase() == QLatin1String("live") && !(m_mac && m_mac->inputReady);
}

bool ScreenPage::otherHolds() const {
    return m_lease && m_lease->holder == Screen::Holder::Human && !holding() && !heldBefore();
}

bool ScreenPage::canTake() const {
    if (!isMac())
        return true;
    return m_mac && m_mac->inputReady;
}

bool ScreenPage::fallbackVisible() const {
    return m_open && !m_left && phase() == QLatin1String("fallback");
}

QString ScreenPage::menuTitleFor(const QString &profile) {
    const QString kind = kindFor(profile);
    if (kind == QLatin1String("screenshots"))
        return tr("Latest Screenshots");
    if (kind == QLatin1String("live"))
        return tr("Watch Screen");
    return tr("View Screen");
}

QString ScreenPage::kindFor(const QString &profile) {
    auto it = m_known.find(profile);
    Screen::Tone t = Screen::Tone::Unknown;
    if (it != m_known.end()) {
        std::optional<Screen::Status> status = it->status;
        if (status && it->lease) {
            status = *status;
            status->lease = it->lease;
        }
        t = Screen::tone(it->unavailable, status, it->viewerId);
    }
    const auto [kind, remember] = Screen::kindFor(t, rememberedKind());
    if (remember && rememberedKind() != *remember)
        rememberKind(*remember);
    return Screen::kindRaw(kind);
}

void ScreenPage::updateKindFromTone(const QString &profile) {
    if (profile.isEmpty() || !m_known.contains(profile))
        return;
    const Known &entry = m_known[profile];
    std::optional<Screen::Status> status = entry.status;
    if (status && entry.lease) {
        status = *status;
        status->lease = entry.lease;
    }
    const Screen::Tone t = Screen::tone(entry.unavailable, status, entry.viewerId);
    const auto [kind, remember] = Screen::kindFor(t, rememberedKind());
    Q_UNUSED(kind);
    if (remember && rememberedKind() != *remember)
        rememberKind(*remember);
}

std::optional<Screen::Kind> ScreenPage::rememberedKind() const {
    const QJsonObject state = gatewayState();
    const QString raw = state.value(QStringLiteral("kind")).toString();
    const auto kind = Screen::kindFromRaw(raw);
    if (!kind || *kind == Screen::Kind::Unknown)
        return std::nullopt;
    return kind;
}

void ScreenPage::rememberKind(Screen::Kind kind) {
    if (kind == Screen::Kind::Unknown || m_gateway.isEmpty())
        return;
    if (rememberedKind() == kind)
        return;
    QJsonObject state = gatewayState();
    state.insert(QStringLiteral("kind"), Screen::kindRaw(kind));
    storeGatewayState(state);
}

std::optional<Screen::SavedHold> ScreenPage::savedHold(const QString &profile) {
    if (m_gateway.isEmpty() || profile.isEmpty())
        return std::nullopt;
    QJsonObject state = gatewayState();
    QJsonObject holds = state.value(QStringLiteral("holds")).toObject();
    if (!holds.contains(profile))
        return std::nullopt;
    const QJsonObject row = holds.value(profile).toObject();
    const QString id = row.value(QStringLiteral("id")).isString() ? row.value(QStringLiteral("id")).toString() : QString();
    const QString hash = row.value(QStringLiteral("hash")).isString() ? row.value(QStringLiteral("hash")).toString() : QString();
    const double at = row.value(QStringLiteral("at")).toDouble(-1);
    const double age = nowSeconds() - at;
    bool valid = !id.isEmpty() && hash == Screen::viewerHash(id) && age >= 0 && age < 86400.0;
    if (!valid) {
        holds.remove(profile);
        state.insert(QStringLiteral("holds"), holds);
        storeGatewayState(state);
        return std::nullopt;
    }
    return Screen::SavedHold{id, hash, at};
}

void ScreenPage::saveHold(const QString &profile, const QString &viewerId) {
    if (m_gateway.isEmpty() || profile.isEmpty() || viewerId.isEmpty())
        return;
    QJsonObject state = gatewayState();
    QJsonObject holds = state.value(QStringLiteral("holds")).toObject();
    holds.insert(profile, QJsonObject{{QStringLiteral("id"), viewerId},
                                      {QStringLiteral("hash"), Screen::viewerHash(viewerId)},
                                      {QStringLiteral("at"), nowSeconds()}});
    state.insert(QStringLiteral("holds"), holds);
    storeGatewayState(state);
}

void ScreenPage::forgetHold(const QString &profile) {
    if (m_gateway.isEmpty() || profile.isEmpty())
        return;
    QJsonObject state = gatewayState();
    QJsonObject holds = state.value(QStringLiteral("holds")).toObject();
    if (!holds.contains(profile))
        return;
    holds.remove(profile);
    state.insert(QStringLiteral("holds"), holds);
    storeGatewayState(state);
}

std::optional<Screen::SavedHold> ScreenPage::held() const {
    if (!m_open || m_profile.isEmpty())
        return std::nullopt;
    const auto saved = const_cast<ScreenPage *>(this)->savedHold(m_profile);
    return Screen::heldBefore(saved, m_lease, m_viewerHash);
}

QString ScreenPage::ownHash(const QString &profile) const {
    const QString viewerId = m_own.value(profile);
    return viewerId.isEmpty() ? QString() : Screen::viewerHash(viewerId);
}

void ScreenPage::noteHolds(const std::optional<Screen::Lease> &lease, const QString &viewerId) {
    if (!lease || m_profile.isEmpty())
        return;
    if (Screen::holds(lease, viewerId) && !viewerId.isEmpty()) {
        m_own.insert(m_profile, viewerId);
        const auto saved = savedHold(m_profile);
        if (!saved || saved->hash != Screen::viewerHash(viewerId))
            saveHold(m_profile, viewerId);
    } else if (lease->holder == Screen::Holder::Agent
               || (!lease->viewerHash.isEmpty()
                   && (!savedHold(m_profile) || savedHold(m_profile)->hash != lease->viewerHash))) {
        forgetHold(m_profile);
        if (lease->holder == Screen::Holder::Agent)
            m_own.remove(m_profile);
    }
}

void ScreenPage::openStatus(bool quiet) {
    if (!m_open || m_left)
        return;
    const int token = ++m_statusGeneration;
    m_statusTimer.stop();
    if (!quiet) {
        m_statusFailure.reset();
        m_statusTimer.start(Screen::StatusTimeoutMs);
    }
    emit changed();
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_client->call(QStringLiteral("display.status"), Screen::profileParams(m_profile),
                   [this, token, quiet](const QJsonValue &result, const QJsonObject &error) {
                       if (token != m_statusGeneration || !m_open || m_left)
                           return;
                       if (!error.isEmpty()) {
                           const int code = error.value(QStringLiteral("code")).toInt();
                           const QString message = error.value(QStringLiteral("message")).toString();
                           if (Screen::isUnavailable(code, message)) {
                               m_statusTimer.stop();
                               m_unavailable = true;
                               m_status.reset();
                               m_lease.reset();
                               m_viewerId.clear();
                               m_viewerHash.clear();
                               m_connection = QStringLiteral("idle");
                               detach();
                               m_statusFailure.reset();
                               afterStatus();
                               emit changed();
                               return;
                           }
                           if (!quiet && !m_status) {
                               m_statusTimer.stop();
                               m_statusFailure = code == -2 ? QString() : Screen::messageFor(code, message);
                               emit changed();
                           }
                           return;
                       }
                       const auto parsed = Screen::parseStatus(result);
                       if (!parsed) {
                           if (!quiet && !m_status) {
                               m_statusTimer.stop();
                               m_statusFailure = tr("The gateway’s answer couldn’t be read");
                               emit changed();
                           }
                           return;
                       }
                       m_statusTimer.stop();
                       m_unavailable = false;
                       m_statusFailure.reset();
                       applyStatus(*parsed, true);
                       afterStatus();
                   },
                   Screen::StatusTimeoutMs);
}

bool ScreenPage::canAttach() const {
    return m_status && !m_unavailable && m_status->supported && m_status->installed && m_status->running;
}

void ScreenPage::applyStatus(const Screen::Status &next, bool authoritative) {
    if (authoritative) {
        ++m_statusGeneration;
        m_unavailable = false;
        m_statusFailure.reset();
        m_statusTimer.stop();
    }
    m_status = next;
    if (next.lease && (!m_lease || !next.lease->isOlder(*m_lease)))
        m_lease = next.lease;
    if (!m_open)
        return;
    Known &known = m_known[m_profile];
    known.status = next;
    if (m_lease)
        known.lease = m_lease;
    known.viewerId = m_viewerId;
    known.unavailable = false;
    if (!next.profileKey.isEmpty())
        m_profileForKey.insert(next.profileKey, m_profile);
    if (next.lease && next.lease->holder == Screen::Holder::Agent)
        m_lease = next.lease;
    if (m_lease)
        noteHolds(m_lease, m_viewerId);
}

void ScreenPage::applyLease(const Screen::Lease &next) {
    if (m_lease && next.isOlder(*m_lease))
        return;
    m_lease = next;
    if (m_open) {
        Known &known = m_known[m_profile];
        known.lease = next;
        known.viewerId = m_viewerId;
    }
    noteHolds(m_lease, m_viewerId);
}

void ScreenPage::afterStatus() {
    if (!m_open || m_left)
        return;
    if (canAttach()) {
        if (m_connection == QLatin1String("idle") && !m_retryTimer.isActive())
            attach(true);
    } else {
        detach();
        if (m_connection != QLatin1String("error"))
            m_connection = QStringLiteral("idle");
    }
    syncHealth();
    setFallbackVisible(fallbackVisible());
    if (m_status && !m_status->profileKey.isEmpty())
        m_profileForKey.insert(m_status->profileKey, m_profile);
    if (m_status)
        updateKindFromTone(m_profile);
    emit changed();
}

void ScreenPage::attach(bool autoRetry, bool signal) {
    if (!m_open || m_left || !canAttach())
        return;
    if (!autoRetry || signal) {
        m_rapidEvictions = 0;
        if (!signal)
            m_lastFailureAt = -1;
        m_ticketRetried = false;
    }
    if (!autoRetry)
        m_autoRetry = false;
    m_retryTimer.stop();
    const QString prior = m_viewerId;
    detach();
    const int generation = m_attachGeneration;
    m_connection = QStringLiteral("attaching");
    m_firstPicture = true;
    emit changed();
    if (!m_client || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString profile = m_profile;
    m_client->call(QStringLiteral("display.observe"), Screen::observeParams(profile, prior),
                   [this, generation, prior, profile](const QJsonValue &result, const QJsonObject &error) {
                       if (generation != m_attachGeneration || !m_open || m_left)
                           return;
                       if (!error.isEmpty()) {
                           const int code = error.value(QStringLiteral("code")).toInt();
                           const QString message = error.value(QStringLiteral("message")).toString();
                           if (Screen::isUnavailable(code, message)) {
                               m_unavailable = true;
                               m_status.reset();
                               m_lease.reset();
                               m_viewerId.clear();
                               m_viewerHash.clear();
                               m_connection = QStringLiteral("idle");
                               afterStatus();
                               emit changed();
                               return;
                           }
                           handleAttachFailure(generation, Screen::messageFor(code, message), m_autoRetry);
                           return;
                       }
                       const auto observed = Screen::parseObserved(result);
                       if (!observed) {
                           handleAttachFailure(generation, tr("The gateway’s answer couldn’t be read."), m_autoRetry);
                           return;
                       }
                       applyStatus(observed->status, true);
                       if (!canAttach()) {
                           afterStatus();
                           return;
                       }
                       m_viewerId = observed->viewerId;
                       m_viewerHash = Screen::viewerHash(m_viewerId);
                       m_known[profile].viewerId = m_viewerId;
                       if (m_lease)
                           m_known[profile].lease = m_lease;
                       noteHolds(m_lease, m_viewerId);
                       emit changed();
                       const QString mintedId = m_viewerId;
                       const QString mintedHash = m_viewerHash;
                       const QString priorHash = prior.isEmpty() ? QString() : Screen::viewerHash(prior);
                       if (Screen::shouldReclaim(priorHash, mintedHash, m_lease, ownHash(profile))) {
                           m_client->call(QStringLiteral("display.status"), Screen::profileParams(profile),
                                          [this, generation, observed = *observed, profile, mintedId, mintedHash, priorHash]
                                          (const QJsonValue &recheckResult, const QJsonObject &recheckError) {
                                              if (generation != m_attachGeneration || !m_open || m_left)
                                                  return;
                                              bool stillReclaim = false;
                                              if (recheckError.isEmpty()) {
                                                  const auto recheck = Screen::parseStatus(recheckResult);
                                                  if (recheck) {
                                                      applyStatus(*recheck, true);
                                                      stillReclaim = Screen::shouldReclaim(priorHash, mintedHash, m_lease, ownHash(profile));
                                                  }
                                              }
                                              if (!stillReclaim) {
                                                  dialObserved(generation, observed);
                                                  return;
                                              }
                                              m_client->call(QStringLiteral("display.lease.acquire"), Screen::acquireParams(profile, mintedId),
                                                             [this, generation, observed, profile, mintedId, mintedHash](const QJsonValue &got, const QJsonObject &acquireError) {
                                                                 if (!m_open || m_left) {
                                                                     if (acquireError.isEmpty() && m_client && m_client->status() == GatewayClient::Status::Connected)
                                                                         m_client->call(QStringLiteral("display.lease.release"),
                                                                                        Screen::releaseParams(profile, mintedId, true), {});
                                                                     return;
                                                                 }
                                                                 if (generation != m_attachGeneration)
                                                                     return;
                                                                 if (acquireError.isEmpty()) {
                                                                     const auto next = Screen::parseLease(got.toObject().value(QStringLiteral("lease")));
                                                                     if (next) {
                                                                         applyLease(*next);
                                                                         m_known[profile].lease = *next;
                                                                         noteHolds(m_lease, m_viewerId);
                                                                     }
                                                                 }
                                                                 emit changed();
                                                                 if (generation != m_attachGeneration)
                                                                     return;
                                                                 dialObserved(generation, observed);
                                                             },
                                                             Screen::LeaseTimeoutMs);
                                          },
                                          Screen::StatusTimeoutMs);
                           return;
                       }
                       Q_UNUSED(mintedId);
                       Q_UNUSED(mintedHash);
                       dialObserved(generation, *observed);
                   },
                   Screen::ObserveTimeoutMs);
}

void ScreenPage::dialObserved(int generation, const Screen::Observed &observed) {
    if (generation != m_attachGeneration || !m_open || m_left)
        return;
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_connection = QStringLiteral("idle");
        emit changed();
        return;
    }
    const QUrl url = Screen::displaySocketUrl(m_client->base(), observed.path, observed.ticket);
    if (!url.isValid()) {
        handleAttachFailure(generation, tr("The gateway’s answer couldn’t be read."), false);
        return;
    }
    dial(observed.path, observed.ticket, generation);
}

void ScreenPage::dial(const QString &path, const QString &ticket, int generation) {
    Q_UNUSED(path);
    const QUrl url = Screen::displaySocketUrl(m_client ? m_client->base() : QUrl(), QStringLiteral("/api/display/ws"), ticket);
    if (!url.isValid()) {
        handleAttachFailure(generation, tr("The gateway’s answer couldn’t be read."), false);
        return;
    }
    if (m_socket.state() != QAbstractSocket::UnconnectedState) {
        m_socketGeneration = -1;
        m_socket.abort();
    }
    stopDecoder();
    m_socketGeneration = generation;
    m_socketConnected = false;
    m_dialing = true;
    m_streamEndedHandled = false;
    m_firstPicture = true;
    m_lastResized = false;
    m_decoderMidUpdate = false;
    m_dialedAt = nowMs();
    startDecoder(generation);
    m_socket.open(QNetworkRequest(url));
}

void ScreenPage::startDecoder(int generation) {
    stopDecoder();
    m_decoder = new ScreenDecoder;
    m_decoderThread = new QThread;
    m_decoder->moveToThread(m_decoderThread);
    ScreenDecoder *decoder = m_decoder;
    connect(decoder, &ScreenDecoder::sendBytes, this, [this, generation, decoder](const QByteArray &bytes) {
        if (decoder != m_decoder || generation != m_attachGeneration || !m_open || m_left || !m_socketConnected)
            return;
        if (m_socket.state() == QAbstractSocket::ConnectedState)
            m_socket.sendBinaryMessage(bytes);
    });
    connect(decoder, &ScreenDecoder::ready, this, [this, generation, decoder](int width, int height, const QString &) {
        if (decoder != m_decoder || generation != m_attachGeneration || !m_open || m_left)
            return;
        m_pageWidth = width;
        m_pageHeight = height;
        m_ticketRetried = false;
        m_firstPicture = true;
        m_firstPictureTimer.start(20000);
        emit changed();
    });
    connect(decoder, &ScreenDecoder::frame, this, [this, generation, decoder](const QImage &image, int width, int height, bool resized) {
        if (decoder != m_decoder || generation != m_attachGeneration || !m_open || m_left)
            return;
        m_image = image;
        m_pageWidth = width;
        m_pageHeight = height;
        ++m_frameCount;
        m_firstPicture = false;
        m_firstPictureTimer.stop();
        m_stuckTimer.stop();
        m_lastResized = resized;
        if (m_connection != QLatin1String("live")) {
            m_connection = QStringLiteral("live");
            m_autoRetry = false;
            if (holding())
                clearButtons();
        }
        emit frameChanged();
        emit changed();
        requestNextFrame();
    });
    connect(decoder, &ScreenDecoder::midUpdate, this, [this, generation, decoder](bool mid) {
        if (decoder != m_decoder || generation != m_attachGeneration || !m_open || m_left)
            return;
        m_decoderMidUpdate = mid;
        if (mid)
            m_stuckTimer.start(8000);
        else
            m_stuckTimer.stop();
    });
    connect(decoder, &ScreenDecoder::failed, this, [this, generation, decoder](const QString &kind) {
        if (decoder != m_decoder || generation != m_attachGeneration || !m_open || m_left)
            return;
        Q_UNUSED(kind);
        m_socketGeneration = -1;
        handleStreamEnd(generation, 1003, QStringLiteral("protocol"));
    });
    m_decoderThread->start();
    QMetaObject::invokeMethod(decoder, "start", Qt::QueuedConnection);
}

void ScreenPage::stopDecoder() {
    if (m_decoderThread) {
        if (m_decoder)
            disconnect(m_decoder, nullptr, this, nullptr);
        m_decoderThread->quit();
        m_decoderThread->wait(3000);
        delete m_decoder;
        m_decoder = nullptr;
        delete m_decoderThread;
        m_decoderThread = nullptr;
    }
}

void ScreenPage::requestNextFrame() {
    if (!m_open || m_left || m_socketGeneration != m_attachGeneration || !m_socketConnected || m_pageWidth <= 0 || m_pageHeight <= 0)
        return;
    sendRaw(Screen::updateRequestMessage(!m_lastResized, m_pageWidth, m_pageHeight));
    m_lastResized = false;
}

void ScreenPage::sendRaw(const QByteArray &bytes) {
    if (!m_socketConnected || m_socket.state() != QAbstractSocket::ConnectedState
        || m_socketGeneration != m_attachGeneration)
        return;
    if (bytes.isEmpty())
        return;
    m_socket.sendBinaryMessage(bytes);
}

void ScreenPage::detach() {
    ++m_attachGeneration;
    m_socketGeneration = -1;
    m_socketConnected = false;
    m_dialing = false;
    m_stuckTimer.stop();
    m_firstPictureTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    stopDecoder();
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    m_decoderMidUpdate = false;
    m_mask = 0;
}

void ScreenPage::handleAttachFailure(int generation, const QString &message, bool automatic) {
    if (generation != m_attachGeneration || !m_open || m_left)
        return;
    detach();
    m_connection = QStringLiteral("error");
    m_connectionTitle = tr("Screen Stopped");
    m_connectionDetail = automatic ? QString() : Screen::sentence(message);
    m_autoRetry = false;
    emit changed();
    openStatus(true);
}

void ScreenPage::handleNoPicture() {
    if (!m_open || m_left)
        return;
    detach();
    m_connection = QStringLiteral("error");
    m_connectionTitle = isMac() ? tr("The Mac hasn’t sent a picture yet") : tr("The screen hasn’t sent a picture yet");
    if (isMac()) {
        const QJsonObject helper = m_health.value(QStringLiteral("helper")).toObject();
        const QJsonObject tcc = helper.value(QStringLiteral("tcc")).toObject();
        const QString capture = helper.value(QStringLiteral("capture_error")).isString()
                                    ? helper.value(QStringLiteral("capture_error")).toString() : QString();
        if (helper.value(QStringLiteral("paused")).toBool())
            m_connectionDetail = tr("Resume sharing from Hermes HQ Screen’s menu on the Mac.");
        else if (!capture.isEmpty())
            m_connectionDetail = Screen::sentence(Screen::plain(capture));
        else if (tcc.contains(QStringLiteral("screen")) && !tcc.value(QStringLiteral("screen")).toBool(true))
            m_connectionDetail = tr("Allow Screen Recording for Hermes HQ Screen on the Mac.");
        else if (helper.value(QStringLiteral("locked")).toBool())
            m_connectionDetail = tr("The Mac is locked, and its display may be asleep. Wake it, then press Reconnect.");
        else
            m_connectionDetail = tr("Its display may be asleep. Wake the Mac, then press Reconnect.");
    }
    m_autoRetry = false;
    emit changed();
    openStatus(true);
    if (isMac())
        readHealth();
}

void ScreenPage::handleStreamEnd(int generation, int code, const QString &reason) {
    if (generation != m_attachGeneration || !m_open || m_left)
        return;
    if (m_streamEndedHandled)
        return;
    m_streamEndedHandled = true;
    m_socketConnected = false;
    m_firstPictureTimer.stop();
    m_stuckTimer.stop();
    m_pingTimer.stop();
    m_pongTimer.stop();
    detach();
    m_mask = 0;
    m_armed.clear();
    m_autoRetry = false;
    const qint64 now = nowMs();
    if (code == 4000 || reason.contains(QLatin1String("control-taken"))) {
        m_rapidEvictions = (now - m_dialedAt < 10000) ? m_rapidEvictions + 1 : 1;
        showNotice(tr("Another viewer took control. Watching only."));
        if (m_rapidEvictions > 3) {
            m_connection = QStringLiteral("error");
            m_connectionTitle = tr("Screen Stopped");
            m_connectionDetail = tr("Another viewer took control. Watching only.");
        } else {
            m_connection = QStringLiteral("idle");
            attach(true);
        }
    } else if (code == 4401) {
        if (m_ticketRetried) {
            m_connection = QStringLiteral("error");
            m_connectionTitle = tr("Screen Stopped");
            m_connectionDetail.clear();
        } else {
            m_ticketRetried = true;
            m_connection = QStringLiteral("idle");
            attach(true);
        }
    } else if (code == 4001) {
        if (m_lastFailureAt >= 0 && now - m_lastFailureAt < 10000) {
            m_lastFailureAt = -1;
            m_connection = QStringLiteral("error");
            m_connectionTitle = tr("Screen Stopped");
            m_connectionDetail.clear();
        } else {
            m_lastFailureAt = now;
            m_connection = QStringLiteral("idle");
        }
    } else if (code == 4403 || code == 1003) {
        m_connection = QStringLiteral("error");
        m_connectionTitle = tr("Screen Stopped");
        m_connectionDetail.clear();
    } else {
        handleUnexpectedEnd();
    }
    emit changed();
    openStatus(true);
}

void ScreenPage::handleUnexpectedEnd() {
    const qint64 now = nowMs();
    if (m_lastFailureAt >= 0 && now - m_lastFailureAt < 10000) {
        m_lastFailureAt = -1;
        m_autoRetry = false;
        m_connection = QStringLiteral("error");
        m_connectionTitle = tr("Screen Stopped");
        m_connectionDetail.clear();
        return;
    }
    m_lastFailureAt = now;
    m_connection = QStringLiteral("attaching");
    m_autoRetry = true;
    m_retryTimer.start(1000);
}

void ScreenPage::retry() {
    if (!m_open || m_left)
        return;
    const QString p = phase();
    if (p == QLatin1String("no-answer")) {
        openStatus();
    } else if (p == QLatin1String("ended")) {
        attach(false);
    } else if (p == QLatin1String("fallback") || p == QLatin1String("missing") || p == QLatin1String("off")) {
        openStatus(true);
    }
}

void ScreenPage::reconnect() {
    if (!m_open || m_left)
        return;
    attach(false);
}

void ScreenPage::startScreen() {
    if (!m_open || m_left || m_busy != Busy::None)
        return;
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        setErrorLine(tr("The connection to the gateway was lost."));
        return;
    }
    m_busy = Busy::Start;
    emit changed();
    const QString profile = m_profile;
    m_client->call(QStringLiteral("display.start"), Screen::profileParams(profile),
                   [this, profile](const QJsonValue &result, const QJsonObject &error) {
                       if (!m_open || m_left || m_profile != profile)
                           return;
                       m_busy = Busy::None;
                       if (!error.isEmpty()) {
                           failBusy(error);
                           return;
                       }
                       m_errorLine.clear();
                       const auto parsed = Screen::parseStatus(result);
                       if (parsed) {
                           applyStatus(*parsed, true);
                           m_connection = QStringLiteral("idle");
                           afterStatus();
                       } else {
                           emit changed();
                           openStatus(true);
                       }
                   },
                   Screen::StartTimeoutMs);
}

void ScreenPage::checkAgain() {
    openStatus(true);
}

void ScreenPage::takeControl() {
    if (!m_open || m_left || m_busy != Busy::None || m_viewerId.isEmpty() || !canTake())
        return;
    leaseCall(Busy::Take, Screen::acquireParams(m_profile, m_viewerId), QStringLiteral("display.lease.acquire"), [this] {
        if (m_connection != QLatin1String("live") && m_connection != QLatin1String("attaching"))
            attach(false);
    });
}

void ScreenPage::giveBack() {
    if (!m_open || m_left || m_busy != Busy::None)
        return;
    if (holding() && !m_viewerId.isEmpty()) {
        leaseCall(Busy::Give, Screen::releaseParams(m_profile, m_viewerId, false), QStringLiteral("display.lease.release"),
                  [this] { noteHolds(m_lease, m_viewerId); }, true);
        return;
    }
    const auto saved = held();
    if (saved) {
        const QString profile = m_profile;
        const QString id = saved->id;
        const QString hash = saved->hash;
        leaseCall(Busy::Give, Screen::releaseParams(profile, id, true), QStringLiteral("display.lease.release"),
                  [this, profile, id, hash] {
                      if (!(m_lease && m_lease->holder == Screen::Holder::Human && m_lease->viewerHash == hash)) {
                          const auto still = savedHold(profile);
                          if (still && still->id == id)
                              forgetHold(profile);
                      }
                  });
    }
}

void ScreenPage::forceHandBack() {
    if (!m_open || m_left || m_busy != Busy::None)
        return;
    leaseCall(Busy::Force, Screen::releaseParams(m_profile, QString(), true), QStringLiteral("display.lease.release"));
}

void ScreenPage::leaseCall(Busy kind, const QJsonObject &params, const QString &method, std::function<void()> then, bool releaseFirst) {
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        setErrorLine(tr("The connection to the gateway was lost."));
        return;
    }
    if (releaseFirst)
        clearButtons();
    m_busy = kind;
    emit changed();
    const QString profile = m_profile;
    m_client->call(method, params, [this, kind, then, profile](const QJsonValue &result, const QJsonObject &error) {
        if (!m_open || m_left || m_profile != profile)
            return;
        if (m_busy == kind)
            m_busy = Busy::None;
        if (!error.isEmpty()) {
            failBusy(error);
            return;
        }
        m_errorLine.clear();
        const auto lease = Screen::parseLease(result.toObject().value(QStringLiteral("lease")));
        if (lease)
            applyLease(*lease);
        noteHolds(m_lease, m_viewerId);
        if (then)
            then();
        emit changed();
    }, Screen::LeaseTimeoutMs);
}

void ScreenPage::failBusy(const QJsonObject &error) {
    m_busy = Busy::None;
    m_errorLine = Screen::messageFor(error.value(QStringLiteral("code")).toInt(),
                                     error.value(QStringLiteral("message")).toString());
    emit changed();
}

void ScreenPage::setErrorLine(const QString &line) {
    m_errorLine = line;
    emit changed();
}

void ScreenPage::showNotice(const QString &notice, int ms) {
    m_notice = notice;
    if (ms > 0)
        m_noticeTimer.start(ms);
    emit changed();
}

void ScreenPage::dismissError() {
    if (m_errorLine.isEmpty())
        return;
    m_errorLine.clear();
    emit changed();
}

void ScreenPage::copyInstallCommand() {
    if (installCommand().isEmpty())
        return;
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(installCommand());
    showNotice(tr("Copied"), 3000);
}

// ---- Mac health and setup

void ScreenPage::syncHealth() {
    if (!m_open || m_left || !isMac()) {
        m_healthTimer.stop();
        m_healthGeneration++;
        m_healthInFlight = false;
        return;
    }
    if (!m_healthTimer.isActive()) {
        readHealth();
        m_healthTimer.start(15000);
    }
}

void ScreenPage::readHealth() {
    if (!m_open || m_left || !m_client || m_client->status() != GatewayClient::Status::Connected || m_healthInFlight)
        return;
    m_healthInFlight = true;
    const int generation = m_healthGeneration;
    QStringList routes;
    if (m_healthRoute == 2)
        routes << HealthLegacy << HealthCurrent;
    else
        routes << HealthCurrent << HealthLegacy;
    fetchHealth(routes, 0, generation);
}

void ScreenPage::fetchHealth(const QStringList &routes, int index, int generation) {
    if (generation != m_healthGeneration || !m_open || m_left || !m_client || index >= routes.size()) {
        m_healthInFlight = false;
        if (index >= routes.size() && generation == m_healthGeneration) {
            m_healthRoute = 0;
            m_health = {};
            m_mac.reset();
            m_healthKnown = true;
            emit changed();
        }
        return;
    }
    const QString route = routes.at(index);
    m_client->get(route, {}, [this, routes, index, generation, route](int status, const QByteArray &body) {
        if (generation != m_healthGeneration || !m_open || m_left) {
            m_healthInFlight = false;
            return;
        }
        if (status == 200) {
            m_healthRoute = route == HealthCurrent ? 1 : 2;
            QJsonObject object;
            const QJsonDocument doc = QJsonDocument::fromJson(body);
            if (doc.isObject())
                object = doc.object();
            m_health = object;
            m_healthKnown = true;
            m_mac = Screen::parseMacScreen(object);
            m_healthInFlight = false;
            emit changed();
        } else if (status == 404) {
            fetchHealth(routes, index + 1, generation);
        } else {
            m_healthInFlight = false;
        }
    });
}

void ScreenPage::checkSetup() {
    if (m_setupChecking || m_setupBusy || !m_open || m_left)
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
        if (!m_open || m_left || m_profile != profile)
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
        m_client->get(route, {}, [this, wait, finish, fetchCheckHealth, routes, index, route](int status, const QByteArray &body) {
            if (status == 200) {
                m_healthRoute = route == HealthCurrent ? 1 : 2;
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
    if (m_healthRoute == 2)
        routes << HealthLegacy << HealthCurrent;
    else
        routes << HealthCurrent << HealthLegacy;
    (*fetchCheckHealth)(routes, 0);
    m_client->call(QStringLiteral("display.status"), Screen::profileParams(profile),
                   [this, wait, finish](const QJsonValue &result, const QJsonObject &error) {
                       if (error.isEmpty()) {
                           const auto parsed = Screen::parseStatus(result);
                           if (parsed)
                               wait->status = *parsed;
                           else
                               wait->statusError = tr("The gateway’s answer couldn’t be read");
                       } else {
                           const int code = error.value(QStringLiteral("code")).toInt();
                           const QString message = error.value(QStringLiteral("message")).toString();
                           if (!Screen::isUnavailable(code, message))
                               wait->statusError = Screen::messageFor(code, message);
                       }
                       finish();
                   },
                   Screen::StatusTimeoutMs);
}

void ScreenPage::requestSetup() {
    if (m_setupBusy || m_left || !m_open)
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
    const bool resume = m_setupRequested.contains(profile);
    m_setupRequester(profile, resume, [this, profile](const QString &error) {
        if (!error.isEmpty()) {
            if (m_open && m_profile == profile) {
                m_setupBusy = false;
                m_setupError = error;
                emit changed();
            }
            return;
        }
        m_setupRequested.insert(profile);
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

// ---- Fallback screenshots

int ScreenPage::fallbackReasonCode() const {
    const QString r = fallbackReason();
    if (r == QLatin1String("unavailable"))
        return 2;
    if (r == QLatin1String("blocked"))
        return 1;
    return 0;
}

int ScreenPage::fallbackHost() const {
    if (m_shot && !m_shot->src.isEmpty()) {
        const int h = Screen::hostKind({m_shot->src});
        if (h != 0)
            return h;
    }
    return m_sessionHost;
}

QString ScreenPage::fallbackBlocker() const {
    return m_status ? m_status->blocker : QString();
}

QString ScreenPage::fallbackHeadingText() const {
    return Screen::fallbackHeading(fallbackReasonCode(), fallbackReason(), m_botName, fallbackHost(), fallbackBlocker());
}

QString ScreenPage::fallbackDetailText() const {
    return Screen::fallbackDetail(fallbackReasonCode(), fallbackReason(), m_botName, fallbackHost(), fallbackBlocker());
}

QString ScreenPage::fallbackCaption() const {
    if (!m_working.isEmpty())
        return m_working + QStringLiteral("…");
    const double now = double(nowMs()) / 1000.0;
    const QString lead = m_shot ? m_shot->caption : QString();
    if (!m_shot || !m_shot->at)
        return lead;
    const QString age = Screen::shotAge(*m_shot->at, now);
    if (lead.isEmpty())
        return age;
    return lead + QStringLiteral(" · ") + age;
}

QString ScreenPage::fallbackEmpty() const {
    if (m_feedState == QLatin1String("searching"))
        return tr("Looking for screenshots…");
    if (m_feedState == QLatin1String("none"))
        return tr("No screenshots yet. When %1 uses its computer or browser, the newest one appears here.").arg(m_botName);
    if (m_feedState == QLatin1String("unreachable"))
        return tr("Can’t reach the gateway to look for screenshots. Trying again…");
    if (m_feedState == QLatin1String("loading"))
        return tr("Loading the screenshot…");
    if (m_feedState == QLatin1String("unloadable"))
        return tr("Can’t load the screenshot. Trying again…");
    if (m_feedState == QLatin1String("expired"))
        return tr("This screenshot has expired: the gateway keeps only its 20 most recent screenshots.");
    return {};
}

bool ScreenPage::fallbackShowsPicture() const {
    return !m_fallbackImage.isNull() && m_feedState == QLatin1String("shown");
}

bool ScreenPage::fallbackWaiting() const {
    return !fallbackShowsPicture() && (m_feedState == QLatin1String("searching") || m_feedState == QLatin1String("loading"));
}

void ScreenPage::setFallbackVisible(bool visible) {
    if (m_feedVisible == visible)
        return;
    m_feedVisible = visible;
    if (visible) {
        m_ageTimer.start();
        m_fallbackRefreshTimer.start();
        m_feedTimer.start(0);
    } else {
        m_ageTimer.stop();
        m_fallbackRefreshTimer.stop();
        m_feedTimer.stop();
    }
}

void ScreenPage::setFeedState(const QString &state) {
    if (m_feedState == state)
        return;
    m_feedState = state;
    emit changed();
}

void ScreenPage::feedFailed() {
    m_feedFailures += 1;
    if (m_feedFailures >= 2)
        setFeedState(QStringLiteral("unreachable"));
    m_feedTimer.start(3000);
}

void ScreenPage::scheduleFeed() {
    if (!m_open || m_left || !fallbackVisible())
        return;
    if (!m_feedTimer.isActive())
        m_feedTimer.start(3000);
}

void ScreenPage::tickFeed() {
    if (!m_open || m_left || !fallbackVisible() || m_feedBusy)
        return;
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        feedFailed();
        return;
    }
    m_feedBusy = true;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("3"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("min_messages"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("archived"), QStringLiteral("exclude"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("recent"));
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString profile = m_profile;
    m_client->get(QStringLiteral("/api/profiles/sessions"), query,
                  [this, profile](int status, const QByteArray &body) {
                      m_feedBusy = false;
                      if (!m_open || m_left || !fallbackVisible() || m_profile != profile)
                          return;
                      if (status != 200) {
                          feedFailed();
                          return;
                      }
                      const QJsonDocument doc = QJsonDocument::fromJson(body);
                      if (!doc.isObject()) {
                          feedFailed();
                          return;
                      }
                      QJsonObject answer = doc.object();
                      struct Recent {
                          QString id;
                          double active = 0;
                          QString cwd;
                      };
                      QList<Recent> sessions;
                      for (const QJsonValue &value : answer.value(QStringLiteral("sessions")).toArray()) {
                          const QJsonObject row = value.toObject();
                          const QString id = row.value(QStringLiteral("id")).isString() ? row.value(QStringLiteral("id")).toString() : QString();
                          if (id.isEmpty())
                              continue;
                          double active = 0;
                          if (row.value(QStringLiteral("last_active")).isDouble())
                              active = row.value(QStringLiteral("last_active")).toDouble();
                          const QString cwd = row.value(QStringLiteral("cwd")).isString() ? row.value(QStringLiteral("cwd")).toString() : QString();
                          sessions.append({id, active, cwd});
                      }
                      std::sort(sessions.begin(), sessions.end(), [](const Recent &a, const Recent &b) { return a.active > b.active; });
                      m_recentSessions.clear();
                      QStringList cwds;
                      for (const Recent &row : sessions) {
                          m_recentSessions.insert(row.id);
                          if (!row.cwd.isEmpty())
                              cwds << row.cwd;
                      }
                      const int host = Screen::hostKind(cwds);
                      if (host != 0) {
                          m_sessionHost = host;
                          m_setupHost = host;
                      }
                      if (sessions.isEmpty()) {
                          m_seen.clear();
                          m_feedFailures = 0;
                          setFeedState(QStringLiteral("none"));
                          m_feedTimer.start(3000);
                          return;
                      }
                      const Recent latest = sessions.first();
                      const QString mark = latest.id + QLatin1Char(':') + QString::number(latest.active, 'g', 17);
                      if (mark == m_seen) {
                          m_feedFailures = 0;
                          retryUnloadableIfDue();
                          m_feedTimer.start(3000);
                          return;
                      }
                      m_feedBusy = true;
                      const int limit = m_feedFound ? 8 : 40;
                      QUrlQuery messagesQuery;
                      messagesQuery.addQueryItem(QStringLiteral("limit"), QString::number(limit));
                      messagesQuery.addQueryItem(QStringLiteral("order"), QStringLiteral("latest"));
                      messagesQuery.addQueryItem(QStringLiteral("profile"), profile);
                      m_client->get(QStringLiteral("/api/sessions/") + Screen::encodedPathSegment(latest.id) + QStringLiteral("/messages"),
                                    messagesQuery,
                                    [this, profile, mark, limit](int msgStatus, const QByteArray &msgBody) {
                                        m_feedBusy = false;
                                        if (!m_open || m_left || !fallbackVisible() || m_profile != profile)
                                            return;
                                        if (msgStatus != 200) {
                                            feedFailed();
                                            return;
                                        }
                                        const QJsonDocument doc = QJsonDocument::fromJson(msgBody);
                                        if (!doc.isObject()) {
                                            feedFailed();
                                            return;
                                        }
                                        const QJsonArray rows = doc.object().value(QStringLiteral("messages")).toArray();
                                        m_seen = mark;
                                        m_feedFailures = 0;
                                        const auto shot = Screen::latestShot(rows);
                                        if (shot) {
                                            m_feedFound = true;
                                            FeedShot next;
                                            next.id = shot->value(QStringLiteral("id")).toString();
                                            next.src = shot->value(QStringLiteral("src")).toString();
                                            next.caption = shot->value(QStringLiteral("caption")).toString();
                                            if (shot->contains(QStringLiteral("at")) && shot->value(QStringLiteral("at")).isDouble())
                                                next.at = shot->value(QStringLiteral("at")).toDouble();
                                            offerShot(next);
                                        } else {
                                            setFeedState(QStringLiteral("none"));
                                        }
                                        Q_UNUSED(limit);
                                        retryUnloadableIfDue();
                                        m_feedTimer.start(3000);
                                    });
                  });
}

void ScreenPage::offerShot(const FeedShot &shot) {
    if (m_shot) {
        if (m_shot->id == shot.id)
            return;
        if (shot.at && m_shot->at && *shot.at < *m_shot->at)
            return;
    }
    m_shot = shot;
    m_loadFailures = 0;
    m_ticksSinceFailure = 0;
    m_loadAttempt = 0;
    m_loadedId.clear();
    m_loadedAttempt = -1;
    if (m_feedState != QLatin1String("shown"))
        setFeedState(QStringLiteral("loading"));
    emit changed();
    loadShotImage();
}

void ScreenPage::loadShotImage() {
    if (!m_shot || !m_open || m_left)
        return;
    const FeedShot shot = *m_shot;
    if (m_loadedId == shot.id && m_loadedAttempt == m_loadAttempt && m_feedState == QLatin1String("shown"))
        return;
    m_loadedId = shot.id;
    m_loadedAttempt = m_loadAttempt;
    if (shot.src.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive)) {
        const int comma = shot.src.indexOf(QLatin1Char(','));
        const QByteArray bytes = comma < 0 ? QByteArray() : QByteArray::fromBase64(shot.src.mid(comma + 1).toLatin1());
        QImage image;
        if (!bytes.isEmpty() && image.loadFromData(bytes) && !image.isNull()) {
            m_fallbackImage = image;
            ++m_fallbackRevision;
            m_loadFailures = 0;
            setFeedState(QStringLiteral("shown"));
            emit frameChanged();
        } else {
            setFeedState(QStringLiteral("expired"));
        }
        return;
    }
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        m_loadFailures += 1;
        m_ticksSinceFailure = 0;
        setFeedState(QStringLiteral("unloadable"));
        return;
    }
    const QString id = shot.id;
    const QString profile = m_profile;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("path"), shot.src);
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_client->download(QStringLiteral("/api/fs/download"), query, 32LL * 1024 * 1024,
                       [this, id, profile](int status, const QByteArray &body) {
                           if (!m_open || m_left || m_profile != profile || !m_shot || m_shot->id != id)
                               return;
                           if (status == 200) {
                               QImage image;
                               if (image.loadFromData(body) && !image.isNull()) {
                                   m_fallbackImage = image;
                                   ++m_fallbackRevision;
                                   m_loadFailures = 0;
                                   setFeedState(QStringLiteral("shown"));
                                   emit frameChanged();
                               } else {
                                   m_loadFailures += 1;
                                   m_ticksSinceFailure = 0;
                                   setFeedState(QStringLiteral("unloadable"));
                               }
                           } else if (status == 404 || status == 410) {
                               setFeedState(QStringLiteral("expired"));
                           } else {
                               m_loadFailures += 1;
                               m_ticksSinceFailure = 0;
                               setFeedState(QStringLiteral("unloadable"));
                           }
                       });
}

void ScreenPage::retryUnloadableIfDue() {
    if (m_feedState != QLatin1String("unloadable") || !m_shot)
        return;
    m_ticksSinceFailure += 1;
    if (m_loadFailures <= 5 || m_ticksSinceFailure % 10 == 0) {
        ++m_loadAttempt;
        m_loadedAttempt = -1;
        m_feedState = QStringLiteral("loading");
        emit changed();
        loadShotImage();
    }
}

void ScreenPage::handleToolEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    if (!m_open || m_left || !fallbackVisible())
        return;
    bool belongs = false;
    const QString stored = payload.value(QStringLiteral("stored_session_id")).isString()
                               ? payload.value(QStringLiteral("stored_session_id")).toString() : QString();
    if (!stored.isEmpty() && m_recentSessions.contains(stored))
        belongs = true;
    if (!belongs && payload.value(QStringLiteral("profile")).isString()
        && payload.value(QStringLiteral("profile")).toString() == m_profile)
        belongs = true;
    if (!belongs && m_ownerLookup && !sessionId.isEmpty() && m_ownerLookup(sessionId) == m_profile)
        belongs = true;
    if (!belongs)
        return;
    if (type == QLatin1String("tool.start")) {
        const QString name = payload.value(QStringLiteral("name")).isString() ? payload.value(QStringLiteral("name")).toString() : QString();
        if (Screen::isScreenshotTool(name)) {
            m_working = Screen::shotCaption(name, payload.value(QStringLiteral("args")));
            emit changed();
        }
    } else if (type == QLatin1String("tool.complete")) {
        const QString name = payload.value(QStringLiteral("name")).isString() ? payload.value(QStringLiteral("name")).toString() : QString();
        if (!Screen::isScreenshotTool(name))
            return;
        const QString resultText = payload.value(QStringLiteral("result_text")).isString() ? payload.value(QStringLiteral("result_text")).toString() : QString();
        const QString summary = payload.value(QStringLiteral("summary")).isString() ? payload.value(QStringLiteral("summary")).toString() : QString();
        const QString source = Screen::liveSource(payload.value(QStringLiteral("result")), resultText, summary);
        if (!source.isEmpty()) {
            FeedShot shot;
            const QString toolId = payload.value(QStringLiteral("tool_id")).isString() ? payload.value(QStringLiteral("tool_id")).toString() : QString();
            const double now = nowSeconds();
            shot.id = toolId.isEmpty() ? QStringLiteral("%1-%2").arg(name, QString::number(qRound64(now * 1000))) : toolId;
            shot.src = source;
            shot.caption = Screen::shotCaption(name, payload.value(QStringLiteral("args")));
            shot.at = now;
            offerShot(shot);
        }
        if (!m_working.isEmpty()) {
            m_working.clear();
            emit changed();
        }
    }
}

void ScreenPage::handleEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    if (type == QLatin1String("tool.start") || type == QLatin1String("tool.complete")) {
        handleToolEvent(type, sessionId, payload);
        return;
    }
    if (type != QLatin1String("display.status") && type != QLatin1String("display.lease"))
        return;
    const QString key = payload.value(QStringLiteral("profile_key")).isString() ? payload.value(QStringLiteral("profile_key")).toString() : QString();
    QString name;
    if (!key.isEmpty() && m_profileForKey.contains(key))
        name = m_profileForKey.value(key);
    if (name.isEmpty()) {
        const QString p = payload.value(QStringLiteral("profile")).isString() ? payload.value(QStringLiteral("profile")).toString() : QString();
        if (!p.isEmpty() && p != QLatin1String("custom")) {
            name = p;
            if (!key.isEmpty())
                m_profileForKey.insert(key, name);
        }
    }
    if (name.isEmpty() && !key.isEmpty()) {
        if (!key.contains(QLatin1Char('/')) && !key.contains(QLatin1Char('\\'))) {
            name = key;
        } else {
            const QStringList parts = key.split(QRegularExpression(QStringLiteral("[/\\\\]")), Qt::SkipEmptyParts);
            if (parts.size() >= 2 && parts.at(parts.size() - 2) == QLatin1String("profiles")) {
                name = parts.last();
                m_profileForKey.insert(key, name);
            }
        }
    }
    if (name.isEmpty() && m_status && key == m_status->profileKey)
        name = m_profile;
    if (name.isEmpty())
        return;
    const bool mine = m_open && !m_left && name == m_profile;
    if (type == QLatin1String("display.status")) {
        const auto parsed = Screen::parseStatus(payload);
        if (!parsed)
            return;
        Known &known = m_known[name];
        known.status = *parsed;
        if (parsed->lease && (!known.lease || !parsed->lease->isOlder(*known.lease)))
            known.lease = parsed->lease;
        known.unavailable = false;
        if (!parsed->profileKey.isEmpty())
            m_profileForKey.insert(parsed->profileKey, name);
        if (mine) {
            applyStatus(*parsed, true);
            afterStatus();
            if (isMac())
                readHealth();
        } else if (known.lease) {
            if (known.lease->holder == Screen::Holder::Agent) {
                forgetHold(name);
                m_own.remove(name);
            } else {
                const auto saved = savedHold(name);
                if (!saved || saved->hash != known.lease->viewerHash)
                    forgetHold(name);
            }
        }
        updateKindFromTone(name);
        emit changed();
    } else {
        const auto lease = Screen::parseLease(payload.value(QStringLiteral("lease")));
        if (!lease)
            return;
        Known &known = m_known[name];
        if (known.lease && lease->isOlder(*known.lease))
            return;
        known.lease = *lease;
        if (mine) {
            applyLease(*lease);
            m_known[name].lease = *lease;
            emit changed();
        } else {
            if (lease->holder == Screen::Holder::Agent) {
                forgetHold(name);
                m_own.remove(name);
            } else {
                const auto saved = savedHold(name);
                if (!saved || saved->hash != lease->viewerHash)
                    forgetHold(name);
            }
        }
        updateKindFromTone(name);
        emit changed();
    }
}

// ---- Input

bool ScreenPage::canSendInput() const {
    return m_open && !m_left && m_connection == QLatin1String("live") && holding() && m_busy != Busy::Give
           && m_socketConnected && m_socket.state() == QAbstractSocket::ConnectedState && m_decoder;
}

void ScreenPage::pointer(int mask, int x, int y) {
    if (!m_open || m_pageWidth <= 0 || m_pageHeight <= 0)
        return;
    x = std::clamp(x, 0, m_pageWidth - 1);
    y = std::clamp(y, 0, m_pageHeight - 1);
    m_pointerX = x;
    m_pointerY = y;
    m_hasPointer = true;
    if (!((mask & 8) || (mask & 16)))
        m_mask = mask & 7;
    if (!canSendInput())
        return;
    sendRaw(Screen::pointerMessage(mask, x, y));
}

void ScreenPage::clearButtons() {
    if (!m_open || m_socket.state() != QAbstractSocket::ConnectedState || !m_socketConnected)
        return;
    int x = m_pointerX, y = m_pointerY;
    if (!m_hasPointer || x < 0 || y < 0) {
        x = m_pageWidth / 2;
        y = m_pageHeight / 2;
    }
    m_mask = 0;
    sendRaw(Screen::pointerMessage(0, x, y));
}

void ScreenPage::sendKeys(const QList<QByteArray> &messages) {
    if (!canSendInput())
        return;
    for (const QByteArray &message : messages)
        sendRaw(message);
}

void ScreenPage::sendChord(uint key, const QSet<Screen::Modifier> &mods) {
    QSet<Screen::Modifier> all = m_armed;
    all.unite(mods);
    const bool hadArmed = !m_armed.isEmpty();
    m_armed.clear();
    sendKeys(Screen::chord(key, all));
    if (hadArmed)
        emit changed();
}

void ScreenPage::typeText(const QString &text, const QSet<Screen::Modifier> &mods) {
    QSet<Screen::Modifier> all = m_armed;
    all.unite(mods);
    const bool hadArmed = !m_armed.isEmpty();
    m_armed.clear();
    sendKeys(Screen::textEvents(text, all));
    if (hadArmed)
        emit changed();
}

void ScreenPage::toggleModifier(const QString &name) {
    std::optional<Screen::Modifier> modifier;
    if (name == QLatin1String("ctrl"))
        modifier = Screen::Modifier::Ctrl;
    else if (name == QLatin1String("alt"))
        modifier = Screen::Modifier::Alt;
    else if (name == QLatin1String("meta"))
        modifier = Screen::Modifier::Meta;
    else if (name == QLatin1String("shift"))
        modifier = Screen::Modifier::Shift;
    if (!modifier)
        return;
    if (m_armed.contains(*modifier))
        m_armed.remove(*modifier);
    else
        m_armed.insert(*modifier);
    emit changed();
}

void ScreenPage::sendNamed(const QString &name) {
    const auto key = Screen::namedKeyFromName(name);
    if (!key)
        return;
    const QSet<Screen::Modifier> mods = m_armed;
    const bool hadArmed = !m_armed.isEmpty();
    m_armed.clear();
    sendKeys(Screen::chord(Screen::keysym(*key), mods));
    if (hadArmed)
        emit changed();
}

void ScreenPage::clearArmed() {
    if (m_armed.isEmpty())
        return;
    m_armed.clear();
    emit changed();
}

bool ScreenPage::paste() {
    const QString text = QGuiApplication::clipboard() ? QGuiApplication::clipboard()->text() : QString();
    if (text.isEmpty()) {
        showNotice(tr("There’s no text to paste."), 3000);
        return false;
    }
    if (!canSendInput())
        return false;
    if (isMac()) {
        const auto bytes = Screen::latin1(text);
        if (bytes) {
            QList<QByteArray> messages;
            messages.append(Screen::cutTextMessage(*bytes));
            messages.append(Screen::chord(0x76, {Screen::Modifier::Meta}));
            m_armed.clear();
            sendKeys(messages);
            emit changed();
            return true;
        }
    }
    typeText(text);
    return true;
}

QString ScreenPage::clipboardText() const {
    return QGuiApplication::clipboard() ? QGuiApplication::clipboard()->text() : QString();
}

// ---- Canvas

ScreenCanvas::ScreenCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::AllButtons);
    setFlag(QQuickItem::ItemAcceptsInputMethod, true);
}

void ScreenCanvas::setPage(ScreenPage *page) {
    if (m_page == page)
        return;
    if (m_page)
        disconnect(m_page, nullptr, this, nullptr);
    m_page = page;
    if (m_page) {
        connect(m_page, &ScreenPage::frameChanged, this, [this] {
            updateImageRect();
            update();
        });
        connect(m_page, &ScreenPage::changed, this, [this] {
            updateImageRect();
            update();
        });
    }
    updateImageRect();
    update();
    emit pageChanged();
}

void ScreenCanvas::setInteractive(bool interactive) {
    if (m_interactive == interactive)
        return;
    m_interactive = interactive;
    emit interactiveChanged();
}

void ScreenCanvas::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickPaintedItem::geometryChange(now, before);
    updateImageRect();
}

void ScreenCanvas::updateImageRect() {
    const QImage image = m_page ? m_page->frameImage() : QImage();
    if (image.isNull() || width() <= 0 || height() <= 0) {
        m_imageRect = QRectF();
        return;
    }
    const QSizeF source(image.width(), image.height());
    const QSizeF target(width(), height());
    const QSizeF scaled = source.scaled(target, Qt::KeepAspectRatio);
    m_imageRect = QRectF((width() - scaled.width()) / 2.0, (height() - scaled.height()) / 2.0, scaled.width(), scaled.height());
}

QRectF ScreenCanvas::imageRect() const {
    return m_imageRect;
}

bool ScreenCanvas::mapPoint(const QPointF &at, int *x, int *y) const {
    if (!m_page || m_imageRect.isEmpty())
        return false;
    const QImage image = m_page->frameImage();
    if (image.isNull())
        return false;
    const double fx = (at.x() - m_imageRect.left()) / qMax(1.0, m_imageRect.width());
    const double fy = (at.y() - m_imageRect.top()) / qMax(1.0, m_imageRect.height());
    *x = std::clamp(int(std::floor(fx * image.width())), 0, image.width() - 1);
    *y = std::clamp(int(std::floor(fy * image.height())), 0, image.height() - 1);
    return fx >= 0.0 && fx <= 1.0 && fy >= 0.0 && fy <= 1.0;
}

void ScreenCanvas::paint(QPainter *painter) {
    painter->fillRect(boundingRect(), Qt::black);
    if (!m_page)
        return;
    const QImage image = m_page->frameImage();
    if (image.isNull())
        return;
    updateImageRect();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->drawImage(m_imageRect, image);
}

int ScreenCanvas::qtModifiers(Qt::KeyboardModifiers modifiers) const {
    int mask = 0;
    if (modifiers & Qt::ShiftModifier) mask |= int(Screen::Modifier::Shift);
    if (modifiers & Qt::ControlModifier) mask |= int(Screen::Modifier::Ctrl);
    if (modifiers & Qt::AltModifier) mask |= int(Screen::Modifier::Alt);
    if (modifiers & Qt::MetaModifier) mask |= int(Screen::Modifier::Meta);
    return mask;
}

void ScreenCanvas::mousePressEvent(QMouseEvent *event) {
    if (!m_page || !m_interactive || !m_page->holding()) {
        event->ignore();
        return;
    }
    setFocus(Qt::MouseFocusReason);
    int x = 0, y = 0;
    if (!mapPoint(event->position(), &x, &y)) {
        event->ignore();
        return;
    }
    if (event->button() == Qt::LeftButton)
        m_mask = 1;
    else if (event->button() == Qt::MiddleButton)
        m_mask = 2;
    else if (event->button() == Qt::RightButton)
        m_mask = 4;
    else {
        event->ignore();
        return;
    }
    m_page->pointer(m_mask, x, y);
    event->accept();
}

void ScreenCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (!m_page || !m_interactive || !m_page->holding()) {
        event->ignore();
        return;
    }
    int x = 0, y = 0;
    if (!mapPoint(event->position(), &x, &y))
        return;
    m_page->pointer(m_mask, x, y);
    event->accept();
}

void ScreenCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_page || !m_interactive) {
        event->ignore();
        return;
    }
    int x = 0, y = 0;
    if (!mapPoint(event->position(), &x, &y)) {
        m_mask = 0;
        return;
    }
    m_mask = 0;
    if (m_page->holding())
        m_page->pointer(0, x, y);
    event->accept();
}

void ScreenCanvas::wheelEvent(QWheelEvent *event) {
    if (!m_page || !m_interactive || !m_page->holding()) {
        event->ignore();
        return;
    }
    int x = 0, y = 0;
    if (!mapPoint(event->position(), &x, &y)) {
        event->ignore();
        return;
    }
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        event->ignore();
        return;
    }
    const int wheelBit = delta > 0 ? 8 : 16;
    m_page->pointer(m_mask | wheelBit, x, y);
    m_page->pointer(m_mask, x, y);
    event->accept();
}

void ScreenCanvas::keyPressEvent(QKeyEvent *event) {
    if (!m_page || !m_interactive || !m_page->holding()) {
        event->ignore();
        return;
    }
    QSet<Screen::Modifier> mods;
    if (event->modifiers() & Qt::ShiftModifier) mods.insert(Screen::Modifier::Shift);
    if (event->modifiers() & Qt::ControlModifier) mods.insert(Screen::Modifier::Ctrl);
    if (event->modifiers() & Qt::AltModifier) mods.insert(Screen::Modifier::Alt);
    if (event->modifiers() & Qt::MetaModifier) mods.insert(Screen::Modifier::Meta);
    const int key = event->key();
    auto named = [&](Screen::NamedKey k) {
        m_page->sendChord(Screen::keysym(k), mods);
        event->accept();
    };
    if ((event->modifiers() & Qt::ControlModifier) && !(event->modifiers() & Qt::AltModifier)
        && (key == Qt::Key_V || key == Qt::Key_Insert)) {
        m_page->paste();
        event->accept();
        return;
    }
    switch (key) {
    case Qt::Key_Backspace: named(Screen::NamedKey::Backspace); return;
    case Qt::Key_Tab: case Qt::Key_Backtab: named(Screen::NamedKey::Tab); return;
    case Qt::Key_Return: case Qt::Key_Enter: named(Screen::NamedKey::Enter); return;
    case Qt::Key_Escape: named(Screen::NamedKey::Escape); return;
    case Qt::Key_Delete: named(Screen::NamedKey::Delete); return;
    case Qt::Key_Left: named(Screen::NamedKey::Left); return;
    case Qt::Key_Up: named(Screen::NamedKey::Up); return;
    case Qt::Key_Right: named(Screen::NamedKey::Right); return;
    case Qt::Key_Down: named(Screen::NamedKey::Down); return;
    case Qt::Key_Home: named(Screen::NamedKey::Home); return;
    case Qt::Key_End: named(Screen::NamedKey::End); return;
    case Qt::Key_PageUp: named(Screen::NamedKey::PageUp); return;
    case Qt::Key_PageDown: named(Screen::NamedKey::PageDown); return;
    case Qt::Key_F1: named(Screen::NamedKey::F1); return;
    case Qt::Key_F2: named(Screen::NamedKey::F2); return;
    case Qt::Key_F3: named(Screen::NamedKey::F3); return;
    case Qt::Key_F4: named(Screen::NamedKey::F4); return;
    case Qt::Key_F5: named(Screen::NamedKey::F5); return;
    case Qt::Key_F6: named(Screen::NamedKey::F6); return;
    case Qt::Key_F7: named(Screen::NamedKey::F7); return;
    case Qt::Key_F8: named(Screen::NamedKey::F8); return;
    case Qt::Key_F9: named(Screen::NamedKey::F9); return;
    case Qt::Key_F10: named(Screen::NamedKey::F10); return;
    case Qt::Key_F11: named(Screen::NamedKey::F11); return;
    case Qt::Key_F12: named(Screen::NamedKey::F12); return;
    default: break;
    }
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta) {
        event->accept();
        return;
    }
    const bool command = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    QString text = event->text();
    if (command) {
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
            text = QString(QChar('a' + (key - Qt::Key_A)));
        else if (key >= Qt::Key_0 && key <= Qt::Key_9)
            text = QString(QChar('0' + (key - Qt::Key_0)));
        else if (key == Qt::Key_Space)
            text = QStringLiteral(" ");
        else
            text.clear();
    }
    if (!text.isEmpty() && text.at(0).unicode() >= 0x20)
        m_page->typeText(text, mods);
    else if (key >= 0x20 && key <= 0x7e)
        m_page->sendChord(Screen::keysymFor(uint(key)), mods);
    event->accept();
}

void ScreenCanvas::keyReleaseEvent(QKeyEvent *event) {
    event->accept();
}

void ScreenCanvas::inputMethodEvent(QInputMethodEvent *event) {
    if (!m_page || !m_interactive || !m_page->holding()) {
        event->ignore();
        return;
    }
    const QString commit = event->commitString();
    if (!commit.isEmpty())
        m_page->typeText(commit);
    event->accept();
}

QVariant ScreenCanvas::inputMethodQuery(Qt::InputMethodQuery query) const {
    if (query == Qt::ImEnabled)
        return true;
    if (query == Qt::ImCursorRectangle)
        return QRectF(0, 0, 1, 1);
    return QQuickPaintedItem::inputMethodQuery(query);
}

namespace Screen {
void registerTypes() {
    qmlRegisterType<ScreenCanvas>("Lookout", 1, 0, "ScreenCanvas");
}
} // namespace Screen

QImage ScreenPageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QImage image = m_page ? (id.startsWith(QLatin1String("fallback/")) ? m_page->fallbackImage() : m_page->frameImage()) : QImage();
    if (size)
        *size = image.size();
    if (!image.isNull() && requestedSize.isValid() && requestedSize != image.size())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}
