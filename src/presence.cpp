// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "presence.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <utility>

namespace Presence {

bool isBrowserTool(const QString &name) {
    return name.startsWith(QLatin1String("browser_"));
}

bool isScreenTool(const QString &name) {
    return name.startsWith(QLatin1String("computer_use")) || isBrowserTool(name);
}

QString webHost(const QString &url) {
    if (url.isEmpty())
        return {};
    const QUrl parsed(url);
    if (!parsed.isValid())
        return {};
    const QString scheme = parsed.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return {};
    QString host = parsed.host();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    if (host.isEmpty())
        return {};
    if (parsed.port() > 0)
        host += QLatin1Char(':') + QString::number(parsed.port());
    return host;
}

std::optional<QList<BrowserRow>> parseList(const QJsonObject &frame, qint64 nowMs) {
    if (frame.value("schema").toString() != QLatin1String("dispatch-browser.list.v3"))
        return std::nullopt;
    const QJsonValue browsers = frame.value("browsers");
    if (!browsers.isArray())
        return std::nullopt;
    QList<BrowserRow> rows;
    const QJsonArray list = browsers.toArray();
    for (const QJsonValue &value : list) {
        if (rows.size() >= 64)
            break;
        const QJsonObject item = value.toObject();
        BrowserRow row;
        row.id = item.value("id").toString();
        row.profile = item.value("profile").toString().left(128);
        if (row.id.isEmpty() || row.id.size() > 128 || row.profile.isEmpty())
            continue;
        row.sessionId = item.value("session_id").toString().left(512);
        for (const QJsonValue &id : item.value("session_ids").toArray())
            if (id.isString() && !id.toString().isEmpty() && id.toString().size() <= 512)
                row.sessionIds.append(id.toString());
        while (row.sessionIds.size() > 16)
            row.sessionIds.removeFirst();
        row.url = item.value("url").isString() ? item.value("url").toString().left(4096) : QString();
        const double busyValue = item.value("busy").toDouble(0);
        row.busy = std::isfinite(busyValue) && busyValue > 0 ? int(std::floor(busyValue)) : 0;
        const QString control = item.value("control").toString();
        if (control == QLatin1String("bot") || control == QLatin1String("waiting") || control == QLatin1String("person"))
            row.control = control;
        const QString ask = item.value("ask").toString().trimmed();
        if (!ask.isEmpty())
            row.ask = ask.left(200);
        const double at = item.value("agent_at").toDouble(0);
        row.agentAt = std::isfinite(at) ? at : 0;
        const QJsonValue active = item.value("active");
        if (active.isBool())
            row.active = active.toBool();
        else
            row.active = row.busy > 0 || (row.agentAt > 0 && double(nowMs) / 1000.0 - row.agentAt < 90.0);
        rows.append(row);
    }
    return rows;
}

const BrowserRow *newestInUse(const QList<BrowserRow> &rows, const QString &profile) {
    const BrowserRow *best = nullptr;
    for (const BrowserRow &row : rows) {
        if (row.profile != profile || !row.inUse())
            continue;
        if (!best || row.agentAt > best->agentAt)
            best = &row;
    }
    return best;
}

BrowserStatus statusOf(const BrowserRow *row, QString *host) {
    if (host)
        host->clear();
    if (!row || !row->inUse())
        return BrowserStatus::None;
    if (!row->ask.isEmpty() && row->control == QLatin1String("bot"))
        return BrowserStatus::Asking;
    if (row->control == QLatin1String("person"))
        return BrowserStatus::Person;
    if (row->control == QLatin1String("waiting"))
        return BrowserStatus::Waiting;
    const QString found = webHost(row->url);
    if (found.isEmpty())
        return BrowserStatus::Using;
    if (host)
        *host = found;
    return BrowserStatus::Browsing;
}

void ComputerActivity::started(const QString &profile, qint64 nowMs) {
    if (profile.isEmpty())
        return;
    m_lastAt.insert(profile, nowMs);
}

bool ComputerActivity::replyFinished(const QString &profile) {
    return m_lastAt.remove(profile) > 0;
}

bool ComputerActivity::active(const QString &profile, qint64 nowMs, int quietMs) const {
    const auto it = m_lastAt.constFind(profile);
    if (it == m_lastAt.cend())
        return false;
    return nowMs - it.value() < quietMs;
}

bool ComputerActivity::prune(qint64 nowMs, int quietMs) {
    bool removed = false;
    for (auto it = m_lastAt.begin(); it != m_lastAt.end();) {
        if (nowMs - it.value() >= quietMs) {
            it = m_lastAt.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    return removed;
}

QSet<QString> ComputerActivity::activeProfiles(qint64 nowMs, int quietMs) const {
    QSet<QString> out;
    for (auto it = m_lastAt.cbegin(); it != m_lastAt.cend(); ++it)
        if (nowMs - it.value() < quietMs)
            out.insert(it.key());
    return out;
}

qint64 ComputerActivity::nextExpiry(int quietMs) const {
    if (m_lastAt.isEmpty())
        return -1;
    qint64 earliest = -1;
    for (auto it = m_lastAt.cbegin(); it != m_lastAt.cend(); ++it) {
        const qint64 at = it.value() + quietMs;
        if (earliest < 0 || at < earliest)
            earliest = at;
    }
    return earliest;
}

} // namespace Presence

PresencePage::PresencePage(QObject *parent) : QObject(parent) {
    m_retryTimer.setSingleShot(true);
    m_computerTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        if (!m_connected)
            return;
        if (m_pluginPath.isEmpty())
            checkHealth({QStringLiteral("/api/plugins/hermes-hq-browser"),
                         QStringLiteral("/api/plugins/dispatch-browser")}, 0, m_generation);
        else
            openBrowserSocket(m_generation);
    });
    connect(&m_computerTimer, &QTimer::timeout, this, &PresencePage::expireComputers);
    connect(&m_socket, &QWebSocket::connected, this, [this] {
        m_socketOpening = false;
        m_attempt = 0;
    });
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        m_socketOpening = false;
        if (m_connected && !m_pluginMissing)
            scheduleBrowserRetry(m_generation);
    });
    // QWebSocket's error signal is errorOccurred from Qt 6.5; older Qt calls it error.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(&m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
#else
    connect(&m_socket, qOverload<QAbstractSocket::SocketError>(&QWebSocket::error), this, [this](QAbstractSocket::SocketError) {
#endif
        m_socketOpening = false;
        if (m_connected && !m_pluginMissing)
            scheduleBrowserRetry(m_generation);
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &text) {
        const QJsonObject frame = QJsonDocument::fromJson(text.toUtf8()).object();
        if (frame.isEmpty())
            return;
        const auto rows = Presence::parseList(frame, QDateTime::currentMSecsSinceEpoch());
        if (!rows)
            return;
        if (m_browserRows == *rows)
            return;
        m_browserRows = *rows;
        emit changed();
    });
}

void PresencePage::setClient(GatewayClient *client) {
    m_client = client;
}

void PresencePage::connectionReady() {
    if (!m_client)
        return;
    m_connected = true;
    startBrowser();
}

void PresencePage::connectionClosed() {
    m_connected = false;
    ++m_generation;
    m_retryTimer.stop();
    m_socket.abort();
    m_socketOpening = false;
    m_pluginPath.clear();
    m_pluginMissing = false;
    m_attempt = 0;
}

void PresencePage::reset() {
    m_connected = false;
    ++m_generation;
    m_retryTimer.stop();
    m_computerTimer.stop();
    m_socket.abort();
    m_socketOpening = false;
    m_pluginPath.clear();
    m_pluginMissing = false;
    m_attempt = 0;
    const bool had = !m_browserRows.isEmpty() || !m_computer.isEmpty();
    m_browserRows.clear();
    m_computer.clear();
    if (had)
        emit changed();
}

void PresencePage::startBrowser() {
    if (!m_connected || !m_client || m_socketOpening || m_socket.state() == QAbstractSocket::ConnectedState
        || m_socket.state() == QAbstractSocket::ConnectingState || m_retryTimer.isActive())
        return;
    const int generation = m_generation;
    if (!m_pluginPath.isEmpty()) {
        openBrowserSocket(generation);
        return;
    }
    checkHealth({QStringLiteral("/api/plugins/hermes-hq-browser"),
                 QStringLiteral("/api/plugins/dispatch-browser")}, 0, generation);
}

void PresencePage::checkHealth(const QStringList &candidates, int index, int generation) {
    if (generation != m_generation || !m_connected || !m_client || index >= candidates.size())
        return;
    const QString candidate = candidates.at(index);
    m_client->get(candidate + QStringLiteral("/health"), {}, [this, candidates, index, generation, candidate](int status, const QByteArray &) {
        if (generation != m_generation || !m_connected || !m_client)
            return;
        if (status == 200) {
            m_pluginPath = candidate + QStringLiteral("/activity");
            m_attempt = 0;
            openBrowserSocket(generation);
        } else if (status == 404) {
            checkHealth(candidates, index + 1, generation);
        } else {
            scheduleBrowserRetry(generation);
        }
    });
}

void PresencePage::openBrowserSocket(int generation) {
    if (generation != m_generation || !m_connected || !m_client || m_pluginPath.isEmpty() || m_socketOpening
        || m_socket.state() == QAbstractSocket::ConnectedState)
        return;
    m_socketOpening = true;
    m_client->post(QStringLiteral("/api/auth/ws-ticket"), {}, {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || !m_connected || !m_client) {
            m_socketOpening = false;
            return;
        }
        if (status != 200) {
            m_socketOpening = false;
            scheduleBrowserRetry(generation);
            return;
        }
        const QString ticket = QJsonDocument::fromJson(body).object().value("ticket").toString();
        if (ticket.isEmpty()) {
            m_socketOpening = false;
            scheduleBrowserRetry(generation);
            return;
        }
        QUrl url = m_client->base();
        url.setScheme(url.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
        QString prefix = url.path();
        while (prefix.endsWith(QLatin1Char('/')))
            prefix.chop(1);
        url.setPath(prefix + m_pluginPath);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("ticket"), QString::fromLatin1(QUrl::toPercentEncoding(ticket)));
        url.setQuery(query);
        url.setFragment(QString());
        if (m_socket.state() != QAbstractSocket::UnconnectedState)
            m_socket.abort();
        m_socket.open(QNetworkRequest(url));
    });
}

void PresencePage::scheduleBrowserRetry(int generation) {
    if (generation != m_generation || !m_connected || m_pluginMissing || m_retryTimer.isActive())
        return;
    const int wait = qMin(10000, 1000 << qMin(m_attempt, 3));
    ++m_attempt;
    m_retryTimer.start(wait);
}

void PresencePage::setBrowserRows(const QList<Presence::BrowserRow> &rows) {
    if (m_browserRows == rows)
        return;
    m_browserRows = rows;
    emit changed();
}

void PresencePage::toolStarted(const QString &profile, const QString &toolName) {
    if (profile.isEmpty() || !Presence::isScreenTool(toolName))
        return;
    m_computer.started(profile, QDateTime::currentMSecsSinceEpoch());
    armComputerTimer();
    emit changed();
}

void PresencePage::replyFinished(const QString &profile) {
    if (!m_computer.replyFinished(profile))
        return;
    armComputerTimer();
    emit changed();
}

bool PresencePage::usingComputer(const QString &profile) const {
    return m_computer.active(profile, QDateTime::currentMSecsSinceEpoch(), m_quietMs);
}

bool PresencePage::browserInUse(const QString &profile) const {
    return Presence::statusOf(Presence::newestInUse(m_browserRows, profile)) != Presence::BrowserStatus::None;
}

QString PresencePage::browserLine(const QString &profile) const {
    QString host;
    switch (Presence::statusOf(Presence::newestInUse(m_browserRows, profile), &host)) {
    case Presence::BrowserStatus::Asking: return tr("Needs you in its browser");
    case Presence::BrowserStatus::Person: return tr("You’re using its browser");
    case Presence::BrowserStatus::Waiting: return tr("Handing you its browser…");
    case Presence::BrowserStatus::Browsing: return tr("Browsing %1").arg(host);
    case Presence::BrowserStatus::Using: return tr("Using its browser");
    case Presence::BrowserStatus::None: break;
    }
    return {};
}

QSet<QString> PresencePage::activeComputers() const {
    return m_computer.activeProfiles(QDateTime::currentMSecsSinceEpoch(), m_quietMs);
}

void PresencePage::armComputerTimer() {
    m_computerTimer.stop();
    const qint64 expiry = m_computer.nextExpiry(m_quietMs);
    if (expiry < 0)
        return;
    const qint64 wait = qMax<qint64>(1, expiry - QDateTime::currentMSecsSinceEpoch());
    m_computerTimer.start(int(qMin<qint64>(wait, 2147483647)));
}

void PresencePage::expireComputers() {
    const bool removed = m_computer.prune(QDateTime::currentMSecsSinceEpoch(), m_quietMs);
    armComputerTimer();
    if (removed)
        emit changed();
}
