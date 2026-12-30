// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "tiles.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "attachments.h"
#include "diagnostics.h"
#include "gatewayclient.h"
#include "gatewaysync.h"
#include "sessions.h"

namespace Tiles {

namespace {
QString text(const QJsonValue &v) { return v.isString() ? v.toString() : QString(); }
} // namespace

QString key(const QString &profile, const QString &value) {
    const QString p = profile.trimmed();
    return (p.isEmpty() ? QStringLiteral("default") : p) + QChar(0x1F) + value;
}

Pin pin(const QJsonObject &o) {
    Pin p;
    p.raw = o;
    p.kind = text(o.value("kind"));
    if (p.kind != u"image" && p.kind != u"link")
        p.kind = QStringLiteral("file");
    p.value = text(o.value("value"));
    p.profile = text(o.value("profile")).trimmed();
    if (p.profile.isEmpty())
        p.profile = QStringLiteral("default");
    p.id = text(o.value("id"));
    if (p.id.isEmpty())
        p.id = key(p.profile, p.value);
    p.label = text(o.value("label"));
    p.sessionId = text(o.value("sessionId"));
    p.sessionTitle = text(o.value("sessionTitle"));
    p.pinnedAt = o.value("pinnedAt").toDouble();
    p.size = text(o.value("size"));
    if (!sizes().contains(p.size))
        p.size.clear();
    p.page = text(o.value("page"));
    p.title = text(o.value("title"));
    p.pageTitle = text(o.value("pageTitle"));
    p.jobId = text(o.value("jobId"));
    return p;
}

QJsonObject json(const Pin &p) {
    QJsonObject o = p.raw;
    o.insert("id", p.id);
    o.insert("kind", p.kind);
    o.insert("value", p.value);
    o.insert("label", p.label);
    o.insert("profile", p.profile);
    o.insert("sessionId", p.sessionId);
    o.insert("sessionTitle", p.sessionTitle);
    o.insert("pinnedAt", p.pinnedAt);
    const auto optional = [&o](const char *k, const QString &v) {
        if (v.isEmpty())
            o.remove(QLatin1String(k));
        else
            o.insert(QLatin1String(k), v);
    };
    optional("size", p.size);
    optional("page", p.page == u"main" ? QString() : p.page);
    optional("title", p.title);
    optional("pageTitle", p.pageTitle);
    optional("jobId", p.jobId);
    return o;
}

Page page(const QJsonObject &o) { return {text(o.value("id")), text(o.value("name")), text(o.value("symbol"))}; }

QJsonObject json(const Page &p) {
    QJsonObject o{{"id", p.id}, {"name", p.name}};
    if (!p.symbol.isEmpty())
        o.insert("symbol", p.symbol);
    return o;
}

QString pretty(const QString &fileName) {
    QString base = fileName;
    const int slash = qMax(base.lastIndexOf(QLatin1Char('/')), base.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0)
        base = base.mid(slash + 1);
    const int dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot > 0 && base.size() - dot - 1 <= 5 && base.size() - dot - 1 > 0)
        base = base.left(dot);
    QString spaced;
    QChar previous;
    for (const QChar ch : base) {
        if (ch == u'-' || ch == u'_' || ch == u'.' || ch == u'+') {
            spaced += QLatin1Char(' ');
        } else {
            if (!previous.isNull() && previous.isLower() && ch.isUpper())
                spaced += QLatin1Char(' ');
            spaced += ch;
        }
        previous = ch;
    }
    const QStringList words = spaced.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty())
        return fileName;
    static const QSet<QString> small{"a", "an", "and", "as", "at", "by", "for", "in", "of", "on", "or", "the", "to", "vs", "with"};
    QStringList out;
    for (int i = 0; i < words.size(); ++i) {
        const QString &w = words.at(i);
        const bool kept = std::any_of(w.cbegin(), w.cend(), [](QChar c) { return c.isUpper() || c.isDigit(); });
        if (kept || (i > 0 && small.contains(w)))
            out << w;
        else
            out << w.left(1).toUpper() + w.mid(1);
    }
    return out.join(QLatin1Char(' '));
}

QString cleanTitle(const QString &title) {
    QString t = title.simplified();
    for (const QString ext : {QStringLiteral(".html"), QStringLiteral(".htm")}) {
        if (t.toLower().endsWith(ext)) {
            t = t.left(t.size() - ext.size()).trimmed();
            if (!t.contains(QLatin1Char(' ')))
                t = pretty(t);
        }
    }
    if (!std::any_of(t.cbegin(), t.cend(), [](QChar c) { return c.isLetterOrNumber(); }))
        return {};
    return t.left(40).trimmed();
}

QString name(const Pin &p) {
    if (!p.title.trimmed().isEmpty())
        return p.title.trimmed();
    if (!p.pageTitle.trimmed().isEmpty())
        return p.pageTitle.trimmed();
    return p.kind == u"link" ? p.label : pretty(p.label.isEmpty() ? p.value : p.label);
}

Head head(const QString &html) {
    const QString t = html.left(64000);
    Head h;
    static const QRegularExpression title(QStringLiteral("<title[^>]*>([\\s\\S]*?)</title>"), QRegularExpression::CaseInsensitiveOption);
    const auto tm = title.match(t);
    if (tm.hasMatch()) {
        QString raw = tm.captured(1);
        raw.replace(QLatin1String("&amp;"), QLatin1String("&")).replace(QLatin1String("&lt;"), QLatin1String("<"))
            .replace(QLatin1String("&gt;"), QLatin1String(">")).replace(QLatin1String("&quot;"), QLatin1String("\""))
            .replace(QLatin1String("&#39;"), QLatin1String("'"));
        h.title = cleanTitle(raw);
    }
    static const QRegularExpression content(QStringLiteral("content\\s*=\\s*[\"']\\s*([^\"']*)[\"']"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression job(QStringLiteral("<meta[^>]*hq-tile-job[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    const auto jm = job.match(t);
    if (jm.hasMatch())
        h.jobId = content.match(jm.captured(0)).captured(1).trimmed();
    static const QRegularExpression refresh(QStringLiteral("<meta[^>]*hq-tile-refresh[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    const auto rm = refresh.match(t);
    if (rm.hasMatch()) {
        const int seconds = content.match(rm.captured(0)).captured(1).trimmed().toInt();
        if (seconds > 0)
            h.refreshSeconds = qMax(30, seconds);
    }
    static const QRegularExpression liveMeta(QStringLiteral("<meta[^>]*name\\s*=\\s*[\"']hq-tile[\"'][^>]*content\\s*=\\s*[\"']live[\"']"),
                                             QRegularExpression::CaseInsensitiveOption);
    h.live = liveMeta.match(t).hasMatch() || h.refreshSeconds > 0 || t.contains(QLatin1String("data-hermes-send"))
             || t.contains(QLatin1String("hermes.send("));
    return h;
}

bool isPage(const Pin &p) {
    if (p.kind != u"file")
        return false;
    const QString lower = p.value.toLower();
    return lower.endsWith(QLatin1String(".html")) || lower.endsWith(QLatin1String(".htm"));
}

QPair<int, int> span(const QString &size, int columns) {
    if (size == u"medium")
        return {qMin(2, columns), 1};
    if (size == u"tall")
        return {1, 2};
    if (size == u"banner")
        return {columns, 1};
    if (size == u"large")
        return {qMin(2, columns), 2};
    if (size == u"extraLarge")
        return {columns, 3};
    return {1, 1};
}

QStringList sizes() { return {"small", "medium", "tall", "banner", "large", "extraLarge"}; }

QString sizeTitle(const QString &size) {
    if (size == u"medium")
        return QObject::tr("Medium");
    if (size == u"tall")
        return QObject::tr("Tall");
    if (size == u"banner")
        return QObject::tr("Banner");
    if (size == u"large")
        return QObject::tr("Large");
    if (size == u"extraLarge")
        return QObject::tr("Extra Large");
    return QObject::tr("Small");
}

} // namespace Tiles

// ---- TilesPage

namespace {
constexpr int Cell = 180;          // a cell's picture, in pixels
constexpr qint64 PageLimit = 2 * 1024 * 1024;
constexpr int PinLimit = 120;
} // namespace

TilesPage::TilesPage(GatewayClient *client, BotModel *bots, QObject *parent) : QObject(parent), m_client(client), m_bots(bots) {
    m_pages = {{QStringLiteral("main"), tr("Main"), {}}};
    m_tick.setInterval(5000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto it = m_refresh.cbegin(); it != m_refresh.cend(); ++it)
            if (now - m_readAt.value(it.key()) >= qint64(it.value()) * 1000)
                read(it.key());
    });
}

QString TilesPage::cacheDir() const {
    const QString base = m_cache.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lookout/tiles")
                                           : m_cache;
    QDir().mkpath(base);
    return base;
}

QString TilesPage::botName(const QString &profile) const {
    if (m_bots)
        if (const BotModel::Bot *bot = m_bots->find(profile))
            if (!bot->name.isEmpty())
                return bot->name;
    return profile == u"default" ? QStringLiteral("Hermes") : profile;
}

Tiles::Pin *TilesPage::find(const QString &id) {
    for (Tiles::Pin &p : m_pins)
        if (p.id == id)
            return &p;
    return nullptr;
}

QVariantList TilesPage::pages() const {
    QVariantList out;
    for (const Tiles::Page &p : m_pages) {
        int n = 0;
        for (const Tiles::Pin &pin : m_pins)
            n += (pin.page.isEmpty() ? QStringLiteral("main") : pin.page) == p.id ? 1 : 0;
        out << QVariantMap{{"id", p.id}, {"name", p.id == u"main" && p.name.isEmpty() ? tr("Main") : p.name}, {"count", n},
                           {"main", p.id == u"main"}};
    }
    return out;
}

void TilesPage::setPage(const QString &id) {
    if (id == m_page || !std::any_of(m_pages.cbegin(), m_pages.cend(), [&](const Tiles::Page &p) { return p.id == id; }))
        return;
    m_page = id;
    emit changed();
    drawAll();
}

QVariantList TilesPage::tiles() const {
    QVariantList out;
    for (const Tiles::Pin &p : m_pins) {
        if ((p.page.isEmpty() ? QStringLiteral("main") : p.page) != m_page)
            continue;
        const auto cells = Tiles::span(p.size);
        out << QVariantMap{{"id", p.id}, {"name", Tiles::name(p)}, {"bot", botName(p.profile)}, {"kind", p.kind},
                           {"page", Tiles::isPage(p)}, {"size", p.size.isEmpty() ? QStringLiteral("small") : p.size},
                           {"columns", cells.first}, {"rows", cells.second}, {"picture", m_pictures.value(p.id)},
                           {"live", m_refresh.contains(p.id)}, {"value", p.value}};
    }
    return out;
}

QVariantList TilesPage::sizeChoices() const {
    QVariantList out;
    for (const QString &s : Tiles::sizes())
        out << QVariantMap{{"value", s}, {"label", Tiles::sizeTitle(s)}};
    return out;
}

void TilesPage::show() {
    if (!m_shown) {
        m_shown = true;
        m_tick.start();
        emit shownChanged();
    }
    drawAll();
}

void TilesPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_tick.stop();
    emit shownChanged();
}

bool TilesPage::pin(const QVariantMap &record) {
    const QString value = record.value("value").toString().trimmed();
    if (value.isEmpty() || value.startsWith(QLatin1String("data:")))
        return false;
    QString profile = record.value("profile").toString().trimmed();
    if (profile.isEmpty())
        profile = QStringLiteral("default");
    const QString id = Tiles::key(profile, value);
    if (Tiles::Pin *had = find(id)) {
        had->sessionId = record.value("sessionId").toString();
        had->sessionTitle = record.value("sessionTitle").toString();
        store();
        return true;
    }
    if (m_pins.size() >= PinLimit) {
        emit notice(Diagnostics::failed(tr("Couldn’t pin it: Tiles holds %1 at most.").arg(PinLimit)));
        return false;
    }
    Tiles::Pin p;
    p.id = id;
    p.kind = record.value("kind").toString();
    if (p.kind != u"image" && p.kind != u"link")
        p.kind = QStringLiteral("file");
    p.value = value;
    p.label = record.value("label").toString();
    if (p.label.isEmpty())
        p.label = QFileInfo(value).fileName().isEmpty() ? value : QFileInfo(value).fileName();
    p.profile = profile;
    p.sessionId = record.value("sessionId").toString();
    p.sessionTitle = record.value("sessionTitle").toString();
    p.pinnedAt = double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
    p.page = m_page == u"main" ? QString() : m_page;
    m_pins.prepend(p);
    store();
    emit notice(tr("Pinned %1 to Tiles").arg(Tiles::name(p)));
    if (m_shown)
        read(id);
    return true;
}

bool TilesPage::isPinned(const QString &profile, const QString &value) const {
    const QString id = Tiles::key(profile, value);
    return std::any_of(m_pins.cbegin(), m_pins.cend(), [&](const Tiles::Pin &p) { return p.id == id; });
}

void TilesPage::unpin(const QString &id) {
    const auto before = m_pins.size();
    m_pins.erase(std::remove_if(m_pins.begin(), m_pins.end(), [&](const Tiles::Pin &p) { return p.id == id; }), m_pins.end());
    if (m_pins.size() == before)
        return;
    m_pictures.remove(id);
    m_refresh.remove(id);
    store();
}

void TilesPage::rename(const QString &id, const QString &name) {
    Tiles::Pin *p = find(id);
    if (!p)
        return;
    const QString n = name.simplified().left(60);
    // A name that is the automatic one again clears yours.
    Tiles::Pin automatic = *p;
    automatic.title.clear();
    p->title = n == Tiles::name(automatic) ? QString() : n;
    store();
}

void TilesPage::setSize(const QString &id, const QString &size) {
    Tiles::Pin *p = find(id);
    if (!p || !Tiles::sizes().contains(size))
        return;
    p->size = size == u"small" ? QString() : size;
    store();
    redraw(id);
}

void TilesPage::moveToPage(const QString &id, const QString &page) {
    Tiles::Pin *p = find(id);
    if (!p || !std::any_of(m_pages.cbegin(), m_pages.cend(), [&](const Tiles::Page &x) { return x.id == page; }))
        return;
    p->page = page == u"main" ? QString() : page;
    store();
}

void TilesPage::move(const QString &id, int step) {
    QList<int> shown;
    for (int i = 0; i < m_pins.size(); ++i)
        if ((m_pins.at(i).page.isEmpty() ? QStringLiteral("main") : m_pins.at(i).page) == m_page)
            shown << i;
    for (int k = 0; k < shown.size(); ++k) {
        if (m_pins.at(shown.at(k)).id != id)
            continue;
        const int other = k + (step < 0 ? -1 : 1);
        if (other < 0 || other >= shown.size())
            return;
        m_pins.swapItemsAt(shown.at(k), shown.at(other));
        store();
        return;
    }
}

QString TilesPage::addPage(const QString &name) {
    const QString n = name.simplified().left(40);
    if (n.isEmpty())
        return {};
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_pages << Tiles::Page{id, n, {}};
    m_page = id;
    store();
    return id;
}

void TilesPage::renamePage(const QString &id, const QString &name) {
    const QString n = name.simplified().left(40);
    for (Tiles::Page &p : m_pages)
        if (p.id == id && !n.isEmpty()) {
            p.name = n;
            store();
            return;
        }
}

void TilesPage::deletePage(const QString &id) {
    if (id == u"main")
        return;
    const auto before = m_pages.size();
    m_pages.erase(std::remove_if(m_pages.begin(), m_pages.end(), [&](const Tiles::Page &p) { return p.id == id; }), m_pages.end());
    if (m_pages.size() == before)
        return;
    for (Tiles::Pin &p : m_pins)
        if (p.page == id)
            p.page.clear();
    if (m_page == id)
        m_page = QStringLiteral("main");
    store();
}

QUrlQuery TilesPage::fileQuery(const Tiles::Pin &p) const {
    QUrlQuery query;
    QString path = p.value;
    if (path.startsWith(QLatin1String("file://")))
        path = QUrl(path).toLocalFile();
    query.addQueryItem(QStringLiteral("path"), path);
    if (!p.sessionId.isEmpty())
        query.addQueryItem(QStringLiteral("session_id"), p.sessionId);
    query.addQueryItem(QStringLiteral("profile"), p.profile);
    return query;
}

void TilesPage::open(const QString &id) {
    const Tiles::Pin *p = find(id);
    if (!p)
        return;
    const auto hand = [this](const QUrl &url) {
        if (m_opener)
            m_opener(url);
        else
            QDesktopServices::openUrl(url);
    };
    if (p->kind == u"link" || p->value.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || p->value.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        const QUrl url(p->value);
        if (url.scheme() == u"http" || url.scheme() == u"https")
            hand(url);
        return;
    }
    if (!m_client || m_client->status() != GatewayClient::Status::Connected) {
        emit notice(Diagnostics::failed(tr("Couldn’t open %1. You're offline.").arg(Tiles::name(*p))));
        return;
    }
    const QString label = Tiles::name(*p);
    const QString file = p->label.isEmpty() ? QFileInfo(p->value).fileName() : p->label;
    const QString folder = cacheDir() + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha1).toHex());
    m_client->download(QStringLiteral("/api/fs/download"), fileQuery(*p), 32 * 1024 * 1024,
                       [this, folder, file, label, hand](int status, const QByteArray &body) {
        if (status != 200) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. The gateway answered %2.").arg(label).arg(status)));
            return;
        }
        QDir().mkpath(folder);
        const QString path = folder + QLatin1Char('/') + Attachments::safeName(file);
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
            emit notice(Diagnostics::failed(tr("Couldn’t open %1. %2").arg(label, out.errorString())));
            return;
        }
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
        hand(QUrl::fromLocalFile(path));
    });
}

void TilesPage::showInChat(const QString &id) {
    const Tiles::Pin *p = find(id);
    if (p && !p->sessionId.isEmpty())
        emit openChat(p->profile, p->sessionId);
}

void TilesPage::redraw(const QString &id) {
    m_readAt.remove(id);
    read(id);
}

void TilesPage::drawAll() {
    if (!m_shown)
        return;
    for (const Tiles::Pin &p : m_pins)
        if ((p.page.isEmpty() ? QStringLiteral("main") : p.page) == m_page && !m_pictures.contains(p.id))
            read(p.id);
}

void TilesPage::drawPage(const QString &html, const QString &png, int width, int height, std::function<void(bool)> done) {
    if (m_drawer) {
        done(m_drawer(html, png, width, height));
        return;
    }
    QString chrome;
    for (const QString name : {QStringLiteral("chromium"), QStringLiteral("google-chrome-stable"), QStringLiteral("google-chrome"),
                               QStringLiteral("chromium-browser")}) {
        chrome = QStandardPaths::findExecutable(name);
        if (!chrome.isEmpty())
            break;
    }
    if (chrome.isEmpty()) {
        done(false);
        return;
    }
    // Drawn off screen in a profile of its own, kept only for drawing tiles.
    auto *process = new QProcess(this);
    const QString profile = cacheDir() + QStringLiteral("/chrome-profile");
    auto *timeout = new QTimer(process);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, process, [process] { process->kill(); });
    connect(process, &QProcess::finished, this, [process, png, done] {
        done(QFileInfo::exists(png));
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
            process->deleteLater();
        }
    });
    process->start(chrome, {QStringLiteral("--headless=new"), QStringLiteral("--disable-gpu"), QStringLiteral("--hide-scrollbars"),
                            QStringLiteral("--user-data-dir=") + profile, QStringLiteral("--window-size=%1,%2").arg(width).arg(height),
                            QStringLiteral("--virtual-time-budget=3000"), QStringLiteral("--screenshot=") + png,
                            QUrl::fromLocalFile(html).toString()});
    timeout->start(20000);
}

void TilesPage::read(const QString &id) {
    Tiles::Pin *p = find(id);
    if (!p || !m_client || m_reading.contains(id) || m_client->status() != GatewayClient::Status::Connected)
        return;
    if (p->kind == u"link")
        return;
    m_readAt.insert(id, QDateTime::currentMSecsSinceEpoch());
    const int generation = m_generation;
    if (p->kind == u"image") {
        m_reading.insert(id);
        m_client->get(QStringLiteral("/api/fs/read-data-url"), fileQuery(*p), [this, id, generation](int status, const QByteArray &body) {
            m_reading.remove(id);
            if (generation != m_generation)
                return;
            const QString data = QJsonDocument::fromJson(body).object().value("dataUrl").toString();
            if (status == 200 && data.startsWith(QLatin1String("data:image/"))) {
                m_pictures.insert(id, data);
                emit changed();
            }
        });
        return;
    }
    if (!Tiles::isPage(*p))
        return;
    m_reading.insert(id);
    const auto cells = Tiles::span(p->size);
    const int width = cells.first * Cell * 2, height = cells.second * Cell * 2;
    m_client->download(QStringLiteral("/api/fs/download"), fileQuery(*p), PageLimit,
                       [this, id, generation, width, height](int status, const QByteArray &body) {
        m_reading.remove(id);
        if (generation != m_generation)
            return;
        Tiles::Pin *pin = find(id);
        if (!pin || status != 200)
            return;
        const QString html = QString::fromUtf8(body);
        const Tiles::Head h = Tiles::head(html);
        bool touched = false;
        if (h.title != pin->pageTitle) {
            pin->pageTitle = h.title;
            touched = true;
        }
        if (h.jobId != pin->jobId) {
            pin->jobId = h.jobId;
            touched = true;
        }
        if (h.refreshSeconds > 0)
            m_refresh.insert(id, h.refreshSeconds);
        else
            m_refresh.remove(id);
        const QString folder = cacheDir() + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha1).toHex());
        QDir().mkpath(folder);
        const QString page = folder + QStringLiteral("/page.html");
        QSaveFile out(page);
        if (out.open(QIODevice::WriteOnly) && out.write(body) == body.size() && out.commit()) {
            QFile::setPermissions(page, QFile::ReadOwner | QFile::WriteOwner);
            const QString png = folder + QStringLiteral("/picture-%1.png").arg(QDateTime::currentMSecsSinceEpoch());
            drawPage(page, png, width, height, [this, id, png, generation](bool drawn) {
                if (!drawn || generation != m_generation || !find(id))
                    return;
                const QString old = m_pictures.value(id);
                m_pictures.insert(id, QUrl::fromLocalFile(png).toString());
                if (old.startsWith(QLatin1String("file:")) && old != m_pictures.value(id))
                    QFile::remove(QUrl(old).toLocalFile());
                emit changed();
            });
        }
        if (touched)
            store();
        else
            emit changed();
    });
}

// ---- Kept per gateway

void TilesPage::setSaved(const QJsonObject &saved) {
    m_saved = saved;
    const QString scope = m_scope;
    m_scope.clear();
    setScope(scope);
}

void TilesPage::setScope(const QString &gateway) {
    if (gateway == m_scope && !m_scope.isEmpty())
        return;
    ++m_generation;
    m_scope = gateway;
    m_pictures.clear();
    m_refresh.clear();
    m_readAt.clear();
    m_reading.clear();
    adopt(m_saved.value(gateway).toObject(), true);
}

QJsonObject TilesPage::document() const {
    QJsonArray pins, pages;
    for (const Tiles::Pin &p : m_pins)
        pins << Tiles::json(p);
    for (const Tiles::Page &p : m_pages)
        pages << Tiles::json(p);
    return {{"pins", pins}, {"pages", pages}};
}

void TilesPage::adopt(const QJsonObject &document, bool replace) {
    QList<Tiles::Pin> pins;
    QSet<QString> seen;
    for (const QJsonValue &v : document.value("pins").toArray()) {
        const Tiles::Pin p = Tiles::pin(v.toObject());
        if (!p.value.isEmpty() && !seen.contains(p.id)) {
            seen << p.id;
            pins << p;
        }
    }
    QList<Tiles::Page> pages;
    for (const QJsonValue &v : document.value("pages").toArray()) {
        const Tiles::Page p = Tiles::page(v.toObject());
        if (!p.id.isEmpty() && p.id != u"main")
            pages << p;
    }
    if (!replace) {
        for (const Tiles::Pin &p : m_pins)
            if (!seen.contains(p.id))
                pins << p;
        QSet<QString> pageIds;
        for (const Tiles::Page &p : pages)
            pageIds << p.id;
        for (const Tiles::Page &p : m_pages)
            if (p.id != u"main" && !pageIds.contains(p.id))
                pages << p;
    }
    QString mainName = tr("Main");
    for (const QJsonValue &v : document.value("pages").toArray())
        if (v.toObject().value("id").toString() == u"main" && !v.toObject().value("name").toString().isEmpty())
            mainName = v.toObject().value("name").toString();
    pages.prepend(Tiles::Page{QStringLiteral("main"), mainName, {}});
    m_pins = pins.mid(0, PinLimit);
    m_pages = pages;
    if (!std::any_of(m_pages.cbegin(), m_pages.cend(), [&](const Tiles::Page &p) { return p.id == m_page; }))
        m_page = QStringLiteral("main");
    if (!replace)
        store();
    else
        emit changed();
    drawAll();
}

void TilesPage::store() {
    if (!m_scope.isEmpty()) {
        const QJsonObject doc = document();
        if (doc.value("pins").toArray().isEmpty() && doc.value("pages").toArray().size() <= 1)
            m_saved.remove(m_scope);
        else
            m_saved.insert(m_scope, doc);
    }
    emit changed();
    emit settingsChanged();
}

void TilesPage::connectionReady() {
    ++m_generation;
    m_reading.clear();
    drawAll();
}

void TilesPage::adoptSynced(const QJsonObject &document, int merge, const QJsonObject &base) {
    if (merge == 0) {
        adopt(document, true);
        store();
        return;
    }
    if (merge == 1) {
        adopt(document, false);
        return;
    }
    const QJsonObject mine = this->document();
    QJsonObject next{{"pins", GatewaySync::merged(document.value("pins").toArray(), mine.value("pins").toArray(), base.value("pins").toArray())},
                     {"pages", GatewaySync::merged(document.value("pages").toArray(), mine.value("pages").toArray(), base.value("pages").toArray())}};
    adopt(next, true);
    store();
}
