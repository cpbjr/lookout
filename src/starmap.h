// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QVariantList>
#include <functional>

class GatewayClient;

// Star Map (HQ's spec 3x-morepages §17): what a bot has learned, its skills and memories, as stars in clusters by
// category, or as a list. Pure parts first: the wire, the filters, the list, and a layout that is the same every time.
namespace StarMap {

struct Node {
    QString id;
    QString label;
    QString kind = QStringLiteral("skill"); // or "memory"
    QString category;
    int useCount = 0;
    QString state = QStringLiteral("active");
    QString createdBy;
    bool pinned = false;
    QString memorySource;
};
struct Edge {
    QString source;
    QString target;
};
struct Card {
    QString source;
    QString title;
    QString body;
};
struct Graph {
    QList<Node> nodes;
    QList<Edge> edges;
    QList<Card> memory;
    bool empty() const { return nodes.isEmpty() && memory.isEmpty(); }
};

// `GET /api/learning/graph`, read leniently: a node without an id or seen before, an edge whose ends aren't both
// nodes or that was seen before either way round, a card with neither title nor body, are skipped. `ok` is false when
// the answer isn't a graph at all.
Graph fromJson(const QJsonObject &json, bool *ok = nullptr);

// "all", "used" (it ran at least once) or "learned" (a skill Hermes wrote itself, or was taught with /learn).
bool matches(const Node &node, const QString &filter);
// "software-development" → "Software Development"; a name that already has capitals is kept.
QString categoryTitle(const QString &raw);
QString usedLine(int count);
QString kindWord(const Node &node);
QString createdByWord(const QString &createdBy);
// "12 skills across 3 categories".
QString subtitle(int skills, int categories);

struct Section {
    QString category;
    QString title;
    QList<Node> nodes;
};
// The skills a filter keeps, by category: larger categories first, the most used first within one.
QList<Section> sections(const QList<Node> &nodes, const QString &filter);

// FNV-1a, so a category keeps its colour from run to run.
quint64 stableHash(const QString &text);
// A palette slot per category; two share one only when there are more categories than slots.
QHash<QString, int> colors(const QStringList &categories, int count);

struct Star {
    QString id;
    QString label;
    int cluster = 0;
    QPointF point;
    qreal radius = 2; // half its width at 1×
    bool pinned = false;
    int useCount = 0;
};
struct Cluster {
    QString category;
    QString title;
    QPointF center;
    qreal radius = 12;
    int first = 0;
    int count = 0;
    int color = 0;
    bool memory = false;
    QPointF labelSide{0, 1}; // which way its name lies: away from the middle
    QPointF labelPoint() const;
};
struct Layout {
    QList<Star> stars;
    QList<Cluster> clusters;
    QList<QPair<int, int>> edges;
    QRectF bounds;
    // The star nearest `world` within `reach`, or -1.
    int hit(const QPointF &world, qreal reach) const;
    // The cluster whose edge is nearest `world` within `reach`, or -1.
    int cluster(const QPointF &world, qreal reach) const;
};
constexpr qreal Spacing = 11;
constexpr qreal Gap = 30;
constexpr qreal LabelDrop = 8;
constexpr int PaletteCount = 12;
constexpr qreal MinZoom = 0.5;
constexpr qreal MaxZoom = 4;
constexpr qreal LabelZoom = 1.6;
qreal diameter(int useCount);
// Categories on a ring, the largest at the top then clockwise; inside each, a golden-angle spiral, the most used in
// the middle. The same nodes give the same points in whatever order they come.
Layout layout(const QList<Node> &nodes, const QList<Edge> &edges, const QHash<QString, int> &colors);
QList<QPointF> ring(const QList<qreal> &radii);

} // namespace StarMap

class StarMapPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString profile READ profile NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool empty READ empty NOTIFY changed)
    Q_PROPERTY(QString filter READ filter NOTIFY changed)
    // "map" or "list".
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY contentChanged)
    // [{title, header, rows: [{id, label, used, pinned}]}]
    Q_PROPERTY(QVariantList sections READ sectionsList NOTIFY contentChanged)
    // The same as one flat list, for drawing: [{header: true, text} | {header: false, id, label, used, pinned}].
    Q_PROPERTY(QVariantList rows READ rowsList NOTIFY contentChanged)
    // [{title, body, folds}]
    Q_PROPERTY(QVariantList memory READ memoryList NOTIFY contentChanged)
    Q_PROPERTY(int starCount READ starCount NOTIFY contentChanged)
    // The star open: {id, label, kind, category, used, state, createdBy, text, status: "loading" | "ok" | "failed" | "missing"}.
    Q_PROPERTY(QVariantMap node READ node NOTIFY nodeChanged)

public:
    explicit StarMapPage(QObject *parent = nullptr) : QObject(parent) {}
    void setClient(GatewayClient *client) { m_client = client; }
    // Called after the person picks Map or List, so the choice is kept.
    void setModeSaved(std::function<void()> saved) { m_modeSaved = std::move(saved); }

    QString profile() const { return m_profile; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    bool empty() const { return m_loaded && m_error.isEmpty() && m_graph.empty(); }
    QString filter() const { return m_filter; }
    QString mode() const { return m_mode; }
    QString subtitle() const;
    QVariantList sectionsList() const;
    QVariantList rowsList() const;
    QVariantList memoryList() const;
    int starCount() const { return int(m_layout.stars.size()); }
    QVariantMap node() const { return m_node; }
    const StarMap::Layout &layout() const { return m_layout; }

    Q_INVOKABLE void load(const QString &profile);
    Q_INVOKABLE void refresh() { load(m_profile); }
    Q_INVOKABLE void setFilter(const QString &filter);
    Q_INVOKABLE void setMode(const QString &mode);
    Q_INVOKABLE void openNode(const QString &id);
    Q_INVOKABLE void closeNode();
    Q_INVOKABLE void copyDetails() const;

signals:
    void changed();
    void nodeChanged();
    // What's shown changed: a new graph or filter. The list is drawn again only then.
    void contentChanged();
    // The stars moved: a new graph or filter.
    void layoutChanged();

private:
    void relayout();

    QPointer<GatewayClient> m_client;
    QString m_profile = QStringLiteral("default");
    int m_generation = 0;
    bool m_loading = false;
    bool m_loaded = false;
    QString m_error;
    QString m_filter = QStringLiteral("all");
    QString m_mode = QStringLiteral("map");
    StarMap::Graph m_graph;
    QHash<QString, int> m_colors;
    StarMap::Layout m_layout;
    QVariantMap m_node;
    int m_nodeGeneration = 0;
    std::function<void()> m_modeSaved;
};

// The map itself, drawn with QPainter: only what's in view, names of stars above 1.6×. Drag to pan, wheel or pinch
// to zoom, double-click a cluster to zoom to it, click a star to open it.
class StarMapCanvas : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(StarMapPage *page READ page WRITE setPage NOTIFY pageChanged)
    Q_PROPERTY(QVariantList palette READ palette WRITE setPalette NOTIFY paletteChanged)
    Q_PROPERTY(QColor lineColor MEMBER m_line NOTIFY paletteChanged)
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY paletteChanged)
    Q_PROPERTY(QColor ringColor MEMBER m_ring NOTIFY paletteChanged)
    Q_PROPERTY(qreal zoom READ zoom NOTIFY viewChanged)

public:
    explicit StarMapCanvas(QQuickItem *parent = nullptr);
    StarMapPage *page() const { return m_page; }
    void setPage(StarMapPage *page);
    QVariantList palette() const { return m_paletteList; }
    void setPalette(const QVariantList &colors);
    qreal zoom() const { return m_scale; }
    void paint(QPainter *painter) override;

    // The whole map in view.
    Q_INVOKABLE void fit();
    Q_INVOKABLE void zoomBy(qreal factor, qreal x, qreal y);
    Q_INVOKABLE void pan(qreal dx, qreal dy);
    // The star under a point of the item, "" for none (a 44 px target at any zoom).
    Q_INVOKABLE QString starAt(qreal x, qreal y) const;
    // Zooms to the cluster under a point; false when there is none.
    Q_INVOKABLE bool zoomToCluster(qreal x, qreal y);
    // Where a star is drawn, for tests: {x, y} in the item, or empty.
    Q_INVOKABLE QVariantMap starPoint(const QString &id) const;

signals:
    void pageChanged();
    void paletteChanged();
    void viewChanged();

protected:
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    QPointF screen(const QPointF &world) const;
    QPointF world(const QPointF &screen) const;
    qreal floorZoom() const;
    void clamp();

    QPointer<StarMapPage> m_page;
    QVariantList m_paletteList;
    QList<QColor> m_palette;
    QColor m_line{128, 128, 128};
    QColor m_text{200, 200, 200};
    QColor m_ring{255, 255, 255};
    qreal m_scale = 1;
    QPointF m_center;
    bool m_fitted = false;
};

namespace StarMap {
// Makes StarMapCanvas known to QML as Lookout.StarMapCanvas 1.0; once is enough.
void registerTypes();
} // namespace StarMap
