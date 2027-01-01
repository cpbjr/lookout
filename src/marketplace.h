// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

// The Nous Marketplace (HQ 2's Marketplace, MarketCatalog and MarketDetail; electron/marketplace.ts): the skills and
// plugins Nous Research lists for Hermes, read from its public catalogs on this computer. Only public data goes out:
// no search, gateway or Bot. Browse by shelf, search, filter by kind, tier and category, sort, and open a listing
// for its README (read only from code hosts) and Install, which goes through Capabilities as any skill or plugin.
namespace Market {

struct Listing {
    QString kind; // "Skill" or "Plugin"
    QString name, identifier, source, category, tier, author, description, version, sha, docs, readme, image;
    QStringList tags, requirements;
    int featured = 0, stars = -1;
    qint64 added = 0, updated = 0;
};

// A catalog's rows, checked and cleaned as HQ does: a plugin needs an https repository, a skill a known publisher;
// no control characters; one row per identifier.
QList<Listing> listings(const QJsonValue &input, const QString &kind);
// SKILL.md's address on GitHub for a skill's identifier; "" when there's none.
QString skillFile(const QString &identifier);
// Whether Lookout may read a README or picture there: https on a code host or Nous's own sites, no port or user.
bool readable(const QUrl &url);
// "Built into Hermes", "Nous", "Hugging Face", or the publisher as it is.
QString sourceWord(const QString &source);

} // namespace Market

class MarketplacePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QStringList unavailable READ unavailable NOTIFY changed)
    // The page shown: [{key, kind, name, line, tier, category, stars}].
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    // Before any search or filter: Featured, then a shelf per category, each up to 8.
    Q_PROPERTY(QVariantList shelves READ shelves NOTIFY changed)
    Q_PROPERTY(bool browsing READ browsing NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(int pages READ pages NOTIFY changed)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY changed)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY changed)         // "", "Skill", "Plugin"
    Q_PROPERTY(QString tier READ tier WRITE setTier NOTIFY changed)         // "", "Official", "Certified", "Community"
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY changed)
    Q_PROPERTY(QString sort READ sort WRITE setSort NOTIFY changed)         // Featured, Stars, Newest, Updated, Name
    Q_PROPERTY(QStringList categories READ categories NOTIFY changed)
    // The listing open: {key, kind, name, identifier, author, tier, category, description, version, tags, requirements,
    // source, docs, readme (its text once read), readmeLoading, readmeError}; empty when none.
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY changed)

public:
    explicit MarketplacePage(QObject *parent = nullptr);
    // Tests: where the catalogs are, first address first; and which more hosts a README may come from.
    void setCatalogs(const QStringList &skills, const QStringList &plugins) { m_skillUrls = skills, m_pluginUrls = plugins; }
    void setReadHosts(const QStringList &hosts) { m_readHosts = hosts; }
    // How an Install is done: a skill by its identifier; a plugin by its repository and the commit Nous reviewed.
    void setInstallers(std::function<void(const QString &identifier, const QString &name)> skill,
                       std::function<void(const QString &repo, const QString &sha)> plugin) {
        m_installSkill = std::move(skill), m_installPlugin = std::move(plugin);
    }

    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QStringList unavailable() const { return m_unavailable; }
    QVariantList rows() const;
    QVariantList shelves() const;
    bool browsing() const;
    int total() const { return int(matches().size()); }
    int page() const { return m_page; }
    int pages() const { return qMax(1, int((matches().size() + PageSize - 1) / PageSize)); }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    QString tier() const { return m_tier; }
    void setTier(const QString &tier);
    QString category() const { return m_category; }
    void setCategory(const QString &category);
    QString sort() const { return m_sort; }
    void setSort(const QString &sort);
    QStringList categories() const;
    QVariantMap detail() const;

    // Reads the catalogs unless a copy younger than six hours is kept (refresh: read them anyway).
    Q_INVOKABLE void load(bool refresh = false);
    Q_INVOKABLE void setPage(int page);
    // A shelf's See All: its category, nothing else narrowed.
    Q_INVOKABLE void seeAll(const QString &category);
    Q_INVOKABLE void clearFilters();
    Q_INVOKABLE void open(const QString &key);
    Q_INVOKABLE void close();
    Q_INVOKABLE void install();

    QList<Market::Listing> all() const { return m_rows; }

signals:
    void changed();

private:
    static constexpr int PageSize = 20;
    QList<Market::Listing> matches() const;
    QVariantMap row(const Market::Listing &l) const;
    void read(const QString &kind, QStringList urls, std::function<void(QList<Market::Listing>)> done);
    void readme(const QString &key, const QUrl &url, int hops);
    bool readableHere(const QUrl &url) const;
    static QString keyOf(const Market::Listing &l) { return l.kind + u':' + l.identifier; }

    QNetworkAccessManager m_network;
    QStringList m_skillUrls, m_pluginUrls, m_readHosts;
    QList<Market::Listing> m_rows;
    QDateTime m_readAt;
    bool m_loading = false;
    int m_reading = 0;
    QString m_error;
    QStringList m_unavailable;
    QString m_query, m_kind, m_tier, m_category, m_sort = QStringLiteral("Featured");
    int m_page = 1;
    QString m_open, m_readme, m_readmeError;
    bool m_readmeLoading = false;
    std::function<void(const QString &, const QString &)> m_installSkill, m_installPlugin;
};
