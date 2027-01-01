// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "marketplace.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>

namespace {

// The catalogs moved with Hermes 1.1; the earlier address stays as a fallback, as HQ keeps it.
const QString Publisher = QStringLiteral("https://hermes-agent.nousresearch.com");
const QString Catalogs = QStringLiteral("https://nousresearch.github.io/hermes-agent/docs/api");
const QSet<QString> SkillSources{"built-in", "bundled", "optional", "official", "NVIDIA", "OpenAI", "HuggingFace", "Anthropic"};
const QHash<QString, QString> PluginCategories{{"memory", "Memory"}, {"tools", "Tools"}, {"models", "Models"}, {"web", "Web & Browser"},
                                               {"voice", "Voice"}, {"platform", "Messaging"}, {"automation", "Automation"},
                                               {"general", "General"}, {"desktop", "Hermes Desktop"}};
constexpr qint64 CatalogLimit = 96 * 1024 * 1024, ReadmeLimit = 2 * 1024 * 1024;

const QRegularExpression &controls() {
    static const QRegularExpression re(QStringLiteral("[\\x{0000}-\\x{001f}\\x{007f}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]"));
    return re;
}
QString words(const QJsonValue &v, int most = 180) { return v.toString().replace(controls(), QStringLiteral(" ")).trimmed().left(most); }
QString prose(const QJsonValue &v) {
    static const QRegularExpression re(QStringLiteral("[\\x{0000}-\\x{0009}\\x{000b}-\\x{001f}\\x{007f}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]"));
    return v.toString().replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n').replace(re, QStringLiteral(" ")).trimmed().left(40000);
}
QStringList labels(const QJsonValue &v) {
    QStringList out;
    const QJsonArray list = v.toArray();
    for (qsizetype i = 0; i < list.size() && i < 40; ++i)
        if (const QString w = words(list.at(i), 80); !w.isEmpty())
            out << w;
    return out;
}
qint64 date(const QJsonValue &v) { return QDateTime::fromString(v.toString(), Qt::ISODate).toMSecsSinceEpoch(); }
int count(const QJsonValue &v) { return v.isDouble() && v.toDouble() > 0 && v.toDouble() < 1e9 ? int(v.toDouble()) : 0; }
QUrl https(const QJsonValue &v) {
    const QUrl url(v.toString().trimmed());
    return url.isValid() && url.scheme() == u"https" && !url.host().isEmpty() && url.userInfo().isEmpty() && url.toString().size() <= 2048
               ? url
               : QUrl();
}

} // namespace

namespace Market {

bool readable(const QUrl &url) {
    if (!url.isValid() || url.scheme() != u"https" || url.port() != -1 || !url.userInfo().isEmpty())
        return false;
    const QString host = url.host();
    return host == u"github.com" || host == u"gitlab.com" || host.endsWith(QLatin1String(".githubusercontent.com"))
           || host == QUrl(Publisher).host() || host == QUrl(Catalogs).host();
}

QString skillFile(const QString &identifier) {
    QStringList parts = identifier.split(u'/', Qt::SkipEmptyParts);
    if (parts.size() < 3 || parts.contains(QStringLiteral(".")) || parts.contains(QStringLiteral("..")))
        return {};
    if (parts.first() == u"official")
        parts = QStringList{"NousResearch", "hermes-agent", "optional-skills"} + parts.mid(1);
    QStringList path{parts.at(0), parts.at(1), QStringLiteral("HEAD")};
    path += parts.mid(2);
    path << QStringLiteral("SKILL.md");
    for (QString &p : path)
        p = QString::fromUtf8(QUrl::toPercentEncoding(p));
    return QStringLiteral("https://raw.githubusercontent.com/") + path.join(u'/');
}

QString sourceWord(const QString &source) {
    if (source == u"built-in" || source == u"bundled")
        return QObject::tr("Built into Hermes");
    if (source == u"optional" || source == u"official")
        return QStringLiteral("Nous");
    if (source == u"HuggingFace")
        return QStringLiteral("Hugging Face");
    return source;
}

QList<Listing> listings(const QJsonValue &input, const QString &kind) {
    static const QRegularExpression pluginName(QStringLiteral("^[a-zA-Z0-9][\\w.-]{0,127}$")), sha(QStringLiteral("^[a-fA-F0-9]{7,64}$"));
    QList<Listing> rows;
    QSet<QString> seen;
    const bool plugin = kind == u"Plugin";
    for (const QJsonValue &value : input.toArray()) {
        const QJsonObject r = value.toObject();
        Listing l;
        l.kind = kind;
        l.name = words(r.value("name"));
        l.identifier = plugin ? r.value("name").toString().trimmed()
                              : (r.contains("installIdentifier") ? r.value("installIdentifier") : r.value("identifier")).toString().trimmed();
        if (plugin && !pluginName.match(l.identifier).hasMatch())
            continue;
        if (l.name.isEmpty() || l.identifier.isEmpty() || l.identifier.size() > 1024 || l.identifier.contains(controls()) || seen.contains(l.identifier))
            continue;
        if (plugin) {
            const QUrl repo(r.value("repo").toString());
            if (repo.scheme() != u"https" || !repo.userInfo().isEmpty() || repo.hasQuery() || repo.hasFragment() || repo.host().isEmpty())
                continue;
            l.source = repo.adjusted(QUrl::StripTrailingSlash).toString();
        } else {
            l.source = r.value("source").toString();
            if (!SkillSources.contains(l.source))
                continue;
        }
        const QJsonObject caps = r.value("capabilities").toObject();
        seen.insert(l.identifier);
        const QString category = plugin && PluginCategories.contains(r.value("category").toString())
                                     ? PluginCategories.value(r.value("category").toString())
                                     : words(r.contains("categoryLabel") ? r.value("categoryLabel") : r.value("category"));
        l.category = category.isEmpty() ? QStringLiteral("General") : category;
        l.description = prose(r.value("description"));
        l.author = words(plugin ? r.value("maintainer") : r.value("author"));
        const QString tier = r.value("tier").toString();
        l.tier = plugin ? (tier == u"official" ? QStringLiteral("Official")
                           : tier == u"verified" || tier == u"certified" ? QStringLiteral("Certified") : QStringLiteral("Community"))
                        : (QStringList{"built-in", "bundled", "optional", "official"}.contains(l.source) ? QStringLiteral("Official")
                                                                                                       : QStringLiteral("Community"));
        l.tags = labels(plugin ? caps.value("providesTools") : r.value("tags"));
        l.requirements = labels(caps.value("requiresEnv")) + labels(r.value("platforms"));
        if (!words(r.value("requiresHermes")).isEmpty())
            l.requirements << QStringLiteral("Hermes ") + words(r.value("requiresHermes"));
        l.featured = count(r.value("featured"));
        l.stars = r.value("stars").isDouble() ? count(r.value("stars")) : -1;
        l.added = date(r.value("addedAt"));
        l.updated = r.contains("updatedAt") ? date(r.value("updatedAt")) : l.added;
        l.version = words(r.value("version"), 80);
        l.sha = sha.match(r.value("sha").toString()).hasMatch() ? r.value("sha").toString() : QString();
        l.docs = https(r.value("docsUrl")).toString();
        // Where its README is; whether Lookout may read it there is checked when it's read.
        const QUrl readme = plugin ? QUrl(r.value("readmeUrl").toString().trimmed()) : QUrl(skillFile(l.identifier));
        l.readme = readme.isValid() && readme.toString().size() <= 2048 ? readme.toString() : QString();
        const QUrl image = https(r.value("image"));
        l.image = plugin && readable(image) ? image.toString() : QString();
        rows << l;
        if (rows.size() >= 20000)
            break;
    }
    return rows;
}

} // namespace Market

MarketplacePage::MarketplacePage(QObject *parent) : QObject(parent) {
    m_skillUrls = {Catalogs + QStringLiteral("/skills.json"), Publisher + QStringLiteral("/docs/api/skills.json")};
    m_pluginUrls = {Catalogs + QStringLiteral("/plugins.json"), Publisher + QStringLiteral("/docs/api/plugins.json")};
}

void MarketplacePage::load(bool refresh) {
    if (m_loading || (!refresh && !m_rows.isEmpty() && m_readAt.secsTo(QDateTime::currentDateTime()) < 6 * 3600))
        return;
    m_loading = true;
    m_error.clear();
    m_unavailable.clear();
    emit changed();
    auto fresh = std::make_shared<QList<Market::Listing>>();
    auto left = std::make_shared<int>(2);
    const QList<Market::Listing> before = m_rows;
    const auto done = [this, fresh, left, before](const QString &kind, QList<Market::Listing> rows) {
        if (rows.isEmpty()) {
            // A catalog that can't be read now keeps the copy read before.
            bool kept = false;
            for (const Market::Listing &l : before)
                if (l.kind == kind) {
                    rows << l;
                    kept = true;
                }
            m_unavailable << (kind == u"Skill" ? (kept ? tr("The skills catalog is using a copy read earlier.") : tr("The skills catalog is unavailable."))
                                               : (kept ? tr("The plugins catalog is using a copy read earlier.") : tr("The plugins catalog is unavailable.")));
        }
        *fresh += rows;
        if (--*left > 0)
            return;
        m_rows = *fresh;
        m_readAt = QDateTime::currentDateTime();
        m_loading = false;
        if (m_rows.isEmpty())
            m_error = tr("Couldn't read the Marketplace. Check your internet connection and try again.");
        emit changed();
    };
    read(QStringLiteral("Plugin"), m_pluginUrls, [done](QList<Market::Listing> rows) { done(QStringLiteral("Plugin"), rows); });
    read(QStringLiteral("Skill"), m_skillUrls, [done](QList<Market::Listing> rows) { done(QStringLiteral("Skill"), rows); });
}

// The first address that answers with rows; a redirect only to the catalog's own sites. No cookies, no referrer.
void MarketplacePage::read(const QString &kind, QStringList urls, std::function<void(QList<Market::Listing>)> done) {
    if (urls.isEmpty())
        return done({});
    QNetworkRequest request{QUrl(urls.takeFirst())};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(3);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::redirected, reply, [this, reply](const QUrl &to) {
        const QString there = to.scheme() + QStringLiteral("://") + to.authority();
        QStringList known;
        for (const QString &u : m_skillUrls + m_pluginUrls)
            known << QUrl(u).scheme() + QStringLiteral("://") + QUrl(u).authority();
        if (known.contains(there) && to.userInfo().isEmpty())
            emit reply->redirectAllowed();
        else
            reply->abort();
    });
    auto body = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, reply, [reply, body] {
        *body += reply->readAll();
        if (body->size() > CatalogLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, kind, urls, done] {
        reply->deleteLater();
        *body += reply->readAll();
        const QList<Market::Listing> rows = reply->error() == QNetworkReply::NoError ? Market::listings(QJsonDocument::fromJson(*body).array(), kind)
                                                                                     : QList<Market::Listing>();
        if (!rows.isEmpty())
            return done(rows);
        read(kind, urls, done);
    });
}

QList<Market::Listing> MarketplacePage::matches() const {
    const QStringList terms = m_query.trimmed().toLower().split(u' ', Qt::SkipEmptyParts);
    QList<Market::Listing> out;
    for (const Market::Listing &r : m_rows) {
        if ((!m_kind.isEmpty() && r.kind != m_kind) || (!m_tier.isEmpty() && r.tier != m_tier) || (!m_category.isEmpty() && r.category != m_category))
            continue;
        const QString label = (QStringList{r.name, r.author, r.category, r.source, r.kind == u"Skill" ? Market::sourceWord(r.source) : QString(),
                                           r.identifier, r.description}
                               + r.tags)
                                  .join(u' ')
                                  .toLower();
        if (std::all_of(terms.cbegin(), terms.cend(), [&](const QString &t) { return label.contains(t); }))
            out << r;
    }
    const QString first = terms.value(0);
    std::stable_sort(out.begin(), out.end(), [&](const Market::Listing &a, const Market::Listing &b) {
        const int pa = !first.isEmpty() && a.name.toLower().startsWith(first), pb = !first.isEmpty() && b.name.toLower().startsWith(first);
        if (pa != pb)
            return pa > pb;
        if (m_sort == u"Featured") {
            const qint64 fa = a.featured ? a.featured : INT_MAX, fb = b.featured ? b.featured : INT_MAX;
            if (fa != fb)
                return fa < fb;
        } else if (m_sort == u"Stars" && a.stars != b.stars)
            return a.stars > b.stars;
        else if (m_sort == u"Newest" && a.added != b.added)
            return a.added > b.added;
        else if (m_sort == u"Updated" && a.updated != b.updated)
            return a.updated > b.updated;
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return out;
}

QVariantMap MarketplacePage::row(const Market::Listing &l) const {
    const QString line = l.description.section(u'\n', 0, 0).left(200);
    return {{"key", keyOf(l)}, {"kind", l.kind}, {"name", l.name}, {"line", line}, {"tier", l.tier}, {"category", l.category},
            {"stars", l.stars}, {"author", l.kind == u"Skill" ? Market::sourceWord(l.source) : l.author}};
}

QVariantList MarketplacePage::rows() const {
    QVariantList out;
    const QList<Market::Listing> all = matches();
    const int from = (qBound(1, m_page, pages()) - 1) * PageSize;
    for (const Market::Listing &l : all.mid(from, PageSize))
        out << row(l);
    return out;
}

bool MarketplacePage::browsing() const {
    return m_query.trimmed().isEmpty() && m_kind.isEmpty() && m_tier.isEmpty() && m_category.isEmpty() && m_sort == u"Featured";
}

QVariantList MarketplacePage::shelves() const {
    if (!browsing())
        return {};
    QVariantList out;
    QVariantList featured;
    QList<Market::Listing> all = matches();
    for (const Market::Listing &l : std::as_const(all))
        if (l.featured && featured.size() < 8)
            featured << row(l);
    if (!featured.isEmpty())
        out << QVariantMap{{"title", tr("Featured")}, {"category", QString()}, {"rows", featured}};
    for (const QString &c : categories()) {
        QVariantList rows;
        int n = 0;
        for (const Market::Listing &l : std::as_const(all))
            if (l.category == c && ++n <= 8)
                rows << row(l);
        out << QVariantMap{{"title", c}, {"category", c}, {"rows", rows}, {"count", n}};
    }
    return out;
}

QStringList MarketplacePage::categories() const {
    QSet<QString> seen;
    for (const Market::Listing &l : m_rows)
        if (m_kind.isEmpty() || l.kind == m_kind)
            seen.insert(l.category);
    QStringList out(seen.cbegin(), seen.cend());
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) { return a.localeAwareCompare(b) < 0; });
    return out;
}

void MarketplacePage::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query.left(200);
    m_page = 1;
    emit changed();
}
void MarketplacePage::setKind(const QString &kind) {
    if (kind == m_kind || (!kind.isEmpty() && kind != u"Skill" && kind != u"Plugin"))
        return;
    m_kind = kind;
    m_page = 1;
    emit changed();
}
void MarketplacePage::setTier(const QString &tier) {
    if (tier == m_tier)
        return;
    m_tier = tier;
    m_page = 1;
    emit changed();
}
void MarketplacePage::setCategory(const QString &category) {
    if (category == m_category)
        return;
    m_category = category;
    m_page = 1;
    emit changed();
}
void MarketplacePage::setSort(const QString &sort) {
    if (sort == m_sort || !QStringList{"Featured", "Stars", "Newest", "Updated", "Name"}.contains(sort))
        return;
    m_sort = sort;
    m_page = 1;
    emit changed();
}
void MarketplacePage::setPage(int page) {
    page = qBound(1, page, pages());
    if (page == m_page)
        return;
    m_page = page;
    emit changed();
}
void MarketplacePage::seeAll(const QString &category) {
    m_query.clear();
    m_kind.clear();
    m_tier.clear();
    m_sort = QStringLiteral("Featured");
    m_category = category;
    m_page = 1;
    if (category.isEmpty()) // Featured's See All
        m_sort = QStringLiteral("Featured");
    emit changed();
}
void MarketplacePage::clearFilters() { seeAll(QString()); }

QVariantMap MarketplacePage::detail() const {
    for (const Market::Listing &l : m_rows)
        if (keyOf(l) == m_open)
            return {{"key", m_open}, {"kind", l.kind}, {"name", l.name}, {"identifier", l.identifier},
                    {"author", l.kind == u"Skill" ? Market::sourceWord(l.source) : l.author}, {"tier", l.tier}, {"category", l.category},
                    {"description", l.description}, {"version", l.version}, {"tags", l.tags}, {"requirements", l.requirements},
                    {"source", l.source}, {"docs", l.docs}, {"readme", m_readme}, {"readmeLoading", m_readmeLoading}, {"readmeError", m_readmeError},
                    {"reviewed", !l.sha.isEmpty()}};
    return {};
}

void MarketplacePage::open(const QString &key) {
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(), [&](const Market::Listing &l) { return keyOf(l) == key; });
    if (it == m_rows.cend())
        return;
    m_open = key;
    m_readme.clear();
    m_readmeError.clear();
    m_readmeLoading = !it->readme.isEmpty();
    emit changed();
    if (!it->readme.isEmpty())
        readme(key, QUrl(it->readme), 0);
}

bool MarketplacePage::readableHere(const QUrl &url) const {
    return Market::readable(url) || (url.scheme() == u"http" && m_readHosts.contains(url.authority()));
}

// A README: every hop stays on a host the catalog may use.
void MarketplacePage::readme(const QString &key, const QUrl &url, int hops) {
    if (!readableHere(url) || hops > 3) {
        m_readmeLoading = false;
        m_readmeError = tr("Couldn't load this page.");
        return emit changed();
    }
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network.get(request);
    auto body = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, reply, [reply, body] {
        *body += reply->readAll();
        if (body->size() > ReadmeLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, key, hops] {
        reply->deleteLater();
        if (key != m_open)
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QUrl to = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (status >= 300 && status < 400 && to.isValid())
            return readme(key, reply->url().resolved(to), hops + 1);
        *body += reply->readAll();
        m_readmeLoading = false;
        if (reply->error() != QNetworkReply::NoError || status != 200)
            m_readmeError = tr("Couldn't load this page. Check your internet connection and try again.");
        else {
            QString text = QString::fromUtf8(*body);
            // SKILL.md without its front matter: the page already shows its name.
            if (text.startsWith(QLatin1String("---"))) {
                const qsizetype end = text.indexOf(QLatin1String("\n---"), 3);
                if (end > 0)
                    text = text.mid(text.indexOf(u'\n', end + 1) + 1);
            }
            m_readme = text.trimmed();
        }
        emit changed();
    });
}

void MarketplacePage::close() {
    if (m_open.isEmpty())
        return;
    m_open.clear();
    m_readme.clear();
    m_readmeError.clear();
    m_readmeLoading = false;
    emit changed();
}

void MarketplacePage::install() {
    for (const Market::Listing &l : m_rows)
        if (keyOf(l) == m_open) {
            if (l.kind == u"Skill" && m_installSkill)
                m_installSkill(l.identifier, l.name);
            else if (l.kind == u"Plugin" && m_installPlugin)
                m_installPlugin(l.source, l.sha);
            return;
        }
}
