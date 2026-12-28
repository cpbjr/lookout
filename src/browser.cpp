// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "browser.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QStandardPaths>
#include <QVariantMap>
#include <utility>

namespace Browser {

namespace {

bool localHost(const QString &host) {
    const QString lowered = host.toLower();
    return lowered == QLatin1String("localhost") || lowered == QLatin1String("127.0.0.1")
        || lowered == QLatin1String("::1") || lowered == QLatin1String("0.0.0.0");
}

QString cleaned(QString url) {
    // A sentence's punctuation, a Markdown wrapper and an unmatched closing bracket aren't part of the address.
    while (!url.isEmpty()) {
        const QChar last = url.back();
        if (last == QLatin1Char('.') || last == QLatin1Char(',') || last == QLatin1Char(';') || last == QLatin1Char(':')
            || last == QLatin1Char('!') || last == QLatin1Char('?') || last == QLatin1Char('*') || last == QLatin1Char('_')) {
            url.chop(1);
        } else if ((last == QLatin1Char(')') && url.count(QLatin1Char('(')) < url.count(QLatin1Char(')')))
                   || (last == QLatin1Char(']') && url.count(QLatin1Char('[')) < url.count(QLatin1Char(']')))
                   || (last == QLatin1Char('}') && url.count(QLatin1Char('{')) < url.count(QLatin1Char('}')))) {
            url.chop(1);
        } else {
            break;
        }
    }
    return url;
}

} // namespace

QStringList previewUrls(const QString &text) {
    static const QRegularExpression finder(QStringLiteral("https?://[^\\s<>\"'`]+"),
                                           QRegularExpression::CaseInsensitiveOption);
    QStringList out;
    QSet<QString> seen;
    auto it = finder.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString candidate = cleaned(match.captured(0));
        const QUrl url(candidate);
        if (!url.isValid() || !localHost(url.host()))
            continue;
        const QString scheme = url.scheme().toLower();
        if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
            continue;
        const QString normalized = url.toString();
        if (!seen.contains(normalized)) {
            seen.insert(normalized);
            out.append(normalized);
        }
    }
    return out;
}

bool isPreviewUrl(const QString &text) {
    const QUrl url(text);
    if (!url.isValid())
        return false;
    const QString scheme = url.scheme().toLower();
    return (scheme == QLatin1String("http") || scheme == QLatin1String("https")) && localHost(url.host());
}

QString labelFor(const QString &url) {
    QString shown = url;
    static const QRegularExpression scheme(QStringLiteral(R"(^https?://)"), QRegularExpression::CaseInsensitiveOption);
    shown.remove(scheme);
    if (shown.endsWith(QLatin1Char('/')) && shown.indexOf(QLatin1Char('/')) == shown.size() - 1 && shown.indexOf(QLatin1Char('?')) < 0
        && shown.indexOf(QLatin1Char('#')) < 0)
        shown.chop(1);
    return shown;
}

Placement beside(const Placement &window, const Placement &available, int preferredWidth) {
    constexpr int Gap = 12;
    Placement placed;
    placed.width = qMax(320, qMin(preferredWidth, available.width));
    placed.height = qMax(240, qMin(window.height, available.height));
    int x = window.x + window.width + Gap;
    if (x + placed.width > available.x + available.width)
        x = window.x - Gap - placed.width;
    if (x < available.x)
        x = available.x + available.width - placed.width;
    placed.x = x;
    const int maxY = available.y + available.height - placed.height;
    placed.y = qBound(available.y, window.y, qMax(available.y, maxY));
    return placed;
}

} // namespace Browser

BrowserPage::BrowserPage(QObject *parent) : QObject(parent) {
    m_launcher = [this](const QStringList &args) {
        const QString program = findBrowser();
        if (program.isEmpty())
            return false;
        if (!QDir().mkpath(dataDirectory()))
            return false;
        return QProcess::startDetached(program, args);
    };
}

void BrowserPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
    if (!m_key.isEmpty()) {
        loadCurrent();
        refreshView();
        emit previewsChanged();
    }
}

void BrowserPage::setChat(const QString &gateway, const QString &profile, const QString &chat) {
    const QString key = gateway.isEmpty() || chat.isEmpty()
        ? QString()
        : gateway + QLatin1Char('/') + (profile.isEmpty() ? QStringLiteral("default") : profile) + QLatin1Char('/') + chat;
    if (key == m_key)
        return;
    m_key = key;
    loadCurrent();
    refreshView();
    emit previewsChanged();
}

void BrowserPage::clearChat() {
    const bool had = !m_key.isEmpty() || !m_items.isEmpty();
    m_key.clear();
    m_items.clear();
    m_dismissed.clear();
    refreshView();
    if (had)
        emit previewsChanged();
}

void BrowserPage::loadCurrent() {
    m_items.clear();
    m_dismissed.clear();
    if (m_key.isEmpty())
        return;
    const QJsonObject entry = m_saved.value(m_key).toObject();
    for (const QJsonValue &value : entry.value("items").toArray())
        if (!value.toString().isEmpty() && !m_items.contains(value.toString()))
            m_items.append(value.toString());
    for (const QJsonValue &value : entry.value("dismissed").toArray())
        if (!value.toString().isEmpty() && !m_dismissed.contains(value.toString()))
            m_dismissed.append(value.toString());
}

void BrowserPage::persistCurrent() {
    if (m_key.isEmpty())
        return;
    if (m_items.isEmpty() && m_dismissed.isEmpty()) {
        if (m_saved.contains(m_key)) {
            m_saved.remove(m_key);
            emit settingsChanged();
        }
        return;
    }
    QJsonObject entry;
    if (!m_items.isEmpty())
        entry.insert("items", QJsonArray::fromStringList(m_items));
    if (!m_dismissed.isEmpty())
        entry.insert("dismissed", QJsonArray::fromStringList(m_dismissed));
    if (m_saved.value(m_key).toObject() != entry) {
        m_saved.insert(m_key, entry);
        emit settingsChanged();
    }
}

void BrowserPage::refreshView() {
    QVariantList out;
    for (const QString &url : std::as_const(m_items))
        out.append(QVariantMap{{"url", url}, {"label", Browser::labelFor(url)}});
    m_view = out;
}

void BrowserPage::seedFromHistory(const QStringList &assistantTexts) {
    if (m_key.isEmpty())
        return;
    QStringList merged = m_items;
    for (int i = assistantTexts.size() - 1; i >= 0 && merged.size() < 4; --i) {
        const QStringList found = Browser::previewUrls(assistantTexts.at(i));
        for (const QString &url : found) {
            if (merged.size() >= 4)
                break;
            if (!merged.contains(url) && !m_dismissed.contains(url))
                merged.append(url);
        }
    }
    if (merged == m_items)
        return;
    m_items = merged;
    persistCurrent();
    refreshView();
    emit previewsChanged();
}

void BrowserPage::addFromReply(const QString &text) {
    if (m_key.isEmpty())
        return;
    const QStringList found = Browser::previewUrls(text);
    if (found.isEmpty())
        return;
    for (const QString &url : found)
        m_dismissed.removeAll(url);
    QStringList merged = found;
    for (const QString &url : std::as_const(m_items))
        if (!merged.contains(url))
            merged.append(url);
    while (merged.size() > 4)
        merged.removeLast();
    if (merged == m_items && m_saved.value(m_key).toObject().value("dismissed").toArray().size() == m_dismissed.size())
        return;
    m_items = merged;
    persistCurrent();
    refreshView();
    emit previewsChanged();
}

void BrowserPage::dismissPreview(const QString &url) {
    if (!m_items.contains(url))
        return;
    m_items.removeAll(url);
    if (!m_dismissed.contains(url))
        m_dismissed.append(url);
    while (m_dismissed.size() > 32)
        m_dismissed.removeFirst();
    persistCurrent();
    refreshView();
    emit previewsChanged();
}

QString BrowserPage::dataDirectory() const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lookout/browser");
}

QString BrowserPage::findBrowser() const {
    const QString configured = qEnvironmentVariable("LOOKOUT_BROWSER");
    if (!configured.isEmpty()) {
        if (configured.contains(QLatin1Char('/')))
            return QFileInfo(configured).isExecutable() ? configured : QString();
        return QStandardPaths::findExecutable(configured);
    }
    for (const QString &name : {QStringLiteral("google-chrome"), QStringLiteral("google-chrome-stable"),
                                QStringLiteral("chromium"), QStringLiteral("chromium-browser")}) {
        const QString path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty())
            return path;
    }
    return {};
}

void BrowserPage::setWindowGeometry(int x, int y, int width, int height) {
    if (width <= 0 || height <= 0)
        return;
    m_windowX = x;
    m_windowY = y;
    m_windowWidth = width;
    m_windowHeight = height;
}

QStringList BrowserPage::argumentsFor(const QString &url) const {
    Browser::Placement available{0, 0, 1920, 1080};
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect geometry = screen->availableGeometry();
        if (geometry.width() > 0 && geometry.height() > 0)
            available = {geometry.x(), geometry.y(), geometry.width(), geometry.height()};
    }
    const Browser::Placement placed = Browser::beside({m_windowX, m_windowY, m_windowWidth, m_windowHeight}, available);
    return {QStringLiteral("--app=") + url, QStringLiteral("--user-data-dir=") + dataDirectory(),
            QStringLiteral("--no-first-run"), QStringLiteral("--no-default-browser-check"),
            QStringLiteral("--class=LookoutBrowser"),
            QStringLiteral("--window-size=%1x%2").arg(placed.width).arg(placed.height),
            QStringLiteral("--window-position=%1,%2").arg(placed.x).arg(placed.y)};
}

bool BrowserPage::openPreview(const QString &url) {
    const QUrl parsed(url);
    if (!parsed.isValid() || (parsed.scheme().toLower() != QLatin1String("http")
                              && parsed.scheme().toLower() != QLatin1String("https")))
        return false;
    if (!m_launcher || !m_launcher(argumentsFor(url))) {
        emit notice(tr("Couldn’t open a browser window."));
        return false;
    }
    return true;
}

bool BrowserPage::openLink(const QString &url) {
    const QUrl parsed(url);
    if (!parsed.isValid() || (parsed.scheme().toLower() != QLatin1String("http")
                              && parsed.scheme().toLower() != QLatin1String("https")))
        return false;
    if (Browser::isPreviewUrl(url))
        return openPreview(url);
    return m_linkOpener ? m_linkOpener(parsed) : QDesktopServices::openUrl(parsed);
}
