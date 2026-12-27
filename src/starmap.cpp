// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "starmap.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSet>
#include <QUrlQuery>
#include <QtMath>
#include <QtQml>
#include <algorithm>
#include <numeric>
#include <QRegularExpression>

#include "diagnostics.h"
#include "gatewayclient.h"

namespace StarMap {

namespace {
QString text(const QJsonValue &value) {
    if (value.isDouble())
        return QString::number(qint64(value.toDouble()));
    return value.toString().trimmed();
}
int whole(const QJsonValue &value) {
    if (value.isDouble())
        return std::max(0, int(value.toDouble()));
    return std::max(0, value.toString().toInt());
}
bool truthy(const QJsonValue &value) {
    if (value.isBool())
        return value.toBool();
    if (value.isDouble())
        return value.toDouble() != 0;
    const QString s = value.toString().toLower();
    return s == QLatin1String("true") || s == QLatin1String("1") || s == QLatin1String("yes");
}
} // namespace

Graph fromJson(const QJsonObject &json, bool *ok) {
    Graph graph;
    if (ok)
        *ok = json.value("nodes").isArray();
    QSet<QString> seen;
    for (const QJsonValue &value : json.value("nodes").toArray()) {
        const QJsonObject row = value.toObject();
        Node node;
        node.id = text(row.value("id"));
        if (node.id.isEmpty() || seen.contains(node.id))
            continue;
        seen.insert(node.id);
        node.label = text(row.value("label"));
        if (node.label.isEmpty())
            node.label = node.id;
        node.kind = row.value("kind").toString() == QLatin1String("memory") ? QStringLiteral("memory") : QStringLiteral("skill");
        node.category = text(row.value("category"));
        if (node.category.isEmpty())
            node.category = node.kind == QLatin1String("memory") ? QStringLiteral("memory") : QStringLiteral("general");
        node.useCount = whole(row.value("useCount"));
        node.state = row.value("state").toString();
        if (node.state.isEmpty())
            node.state = QStringLiteral("active");
        node.createdBy = row.value("createdBy").toString();
        node.pinned = truthy(row.value("pinned"));
        node.memorySource = row.value("memorySource").toString();
        graph.nodes.append(node);
    }
    QSet<QPair<QString, QString>> pairs;
    for (const QJsonValue &value : json.value("edges").toArray()) {
        const QString a = text(value.toObject().value("source")), b = text(value.toObject().value("target"));
        if (a == b || !seen.contains(a) || !seen.contains(b))
            continue;
        const QPair<QString, QString> key = a < b ? qMakePair(a, b) : qMakePair(b, a);
        if (pairs.contains(key))
            continue;
        pairs.insert(key);
        graph.edges.append({a, b});
    }
    for (const QJsonValue &value : json.value("memory").toArray()) {
        const QJsonObject row = value.toObject();
        const QString title = text(row.value("title")), body = text(row.value("body"));
        if (title.isEmpty() && body.isEmpty())
            continue;
        graph.memory.append({row.value("source").toString(QStringLiteral("memory")), title, body});
    }
    return graph;
}

bool matches(const Node &node, const QString &filter) {
    if (filter == QLatin1String("used"))
        return node.useCount > 0;
    if (filter == QLatin1String("learned"))
        return node.kind == QLatin1String("skill") && (node.createdBy == QLatin1String("agent") || node.createdBy == QLatin1String("learn"));
    return true;
}

QString categoryTitle(const QString &raw) {
    static const QRegularExpression split(QStringLiteral("[-_ /]+"));
    const QStringList words = raw.split(split, Qt::SkipEmptyParts);
    if (words.isEmpty())
        return QObject::tr("General");
    QStringList out;
    for (const QString &word : words) {
        const bool capitals = std::any_of(word.cbegin(), word.cend(), [](QChar c) { return c.isUpper(); });
        out << (capitals ? word : word.left(1).toUpper() + word.mid(1));
    }
    return out.join(u' ');
}

QString usedLine(int count) {
    return count <= 0 ? QObject::tr("Not used yet") : QObject::tr("Used %n times", "", count);
}

QString kindWord(const Node &node) {
    if (node.kind == QLatin1String("memory"))
        return node.memorySource == QLatin1String("profile") ? QObject::tr("Profile Memory") : QObject::tr("Memory");
    return QObject::tr("Skill");
}

QString createdByWord(const QString &createdBy) {
    if (createdBy.isEmpty())
        return {};
    if (createdBy == QLatin1String("agent"))
        return QStringLiteral("Hermes");
    if (createdBy == QLatin1String("learn"))
        return QObject::tr("Taught by You");
    if (createdBy == QLatin1String("user"))
        return QObject::tr("You");
    if (createdBy == QLatin1String("memory"))
        return QObject::tr("Memory");
    return categoryTitle(createdBy);
}

QString subtitle(int skills, int categories) {
    return QObject::tr("%1 across %2").arg(QObject::tr("%n skills", "", skills), QObject::tr("%n categories", "", categories));
}

QList<Section> sections(const QList<Node> &nodes, const QString &filter) {
    QHash<QString, QList<Node>> groups;
    for (const Node &node : nodes)
        if (node.kind == QLatin1String("skill") && matches(node, filter))
            groups[node.category].append(node);
    QList<Section> out;
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        QList<Node> rows = it.value();
        std::sort(rows.begin(), rows.end(), [](const Node &a, const Node &b) {
            if (a.useCount != b.useCount)
                return a.useCount > b.useCount;
            const int order = QString::localeAwareCompare(a.label.toLower(), b.label.toLower());
            return order == 0 ? a.id < b.id : order < 0;
        });
        out.append({it.key(), categoryTitle(it.key()), rows});
    }
    std::sort(out.begin(), out.end(), [](const Section &a, const Section &b) {
        return a.nodes.size() != b.nodes.size() ? a.nodes.size() > b.nodes.size() : a.category < b.category;
    });
    return out;
}

quint64 stableHash(const QString &text) {
    quint64 hash = 0xcbf29ce484222325ULL;
    for (const char byte : text.toUtf8())
        hash = (hash ^ quint64(quint8(byte))) * 0x00000100000001b3ULL;
    return hash;
}

QHash<QString, int> colors(const QStringList &categories, int count) {
    QHash<QString, int> out;
    if (count <= 0)
        return out;
    QStringList sorted = QStringList(QSet<QString>(categories.cbegin(), categories.cend()).values());
    std::sort(sorted.begin(), sorted.end());
    QSet<int> taken;
    for (const QString &category : sorted) {
        int slot = int(stableHash(category) % quint64(count));
        if (taken.size() < count)
            while (taken.contains(slot))
                slot = (slot + 1) % count;
        taken.insert(slot);
        out.insert(category, slot);
    }
    return out;
}

qreal diameter(int useCount) {
    return std::min<qreal>(14, 4 + qSqrt(qreal(std::max(0, useCount))) * 1.25);
}

QPointF Cluster::labelPoint() const {
    return center + labelSide * (radius + LabelDrop);
}

QList<QPointF> ring(const QList<qreal> &radii) {
    QList<QPointF> out;
    if (radii.size() <= 1) {
        for (int i = 0; i < radii.size(); ++i)
            out.append(QPointF());
        return out;
    }
    QList<qreal> reach;
    for (const qreal r : radii)
        reach << r + Gap / 2;
    const auto spread = [&](qreal ringRadius) {
        qreal sum = 0;
        for (const qreal r : reach)
            sum += 2 * qAsin(std::min<qreal>(1, r / ringRadius));
        return sum;
    };
    qreal low = *std::max_element(reach.cbegin(), reach.cend());
    qreal high = std::max(low, std::accumulate(reach.cbegin(), reach.cend(), qreal(0)));
    if (spread(low) > 2 * M_PI) {
        for (int i = 0; i < 48; ++i) {
            const qreal middle = (low + high) / 2;
            if (spread(middle) > 2 * M_PI)
                low = middle;
            else
                high = middle;
        }
    } else {
        high = low;
    }
    const qreal ringRadius = high;
    QList<qreal> widths;
    qreal used = 0;
    for (const qreal r : reach) {
        widths << 2 * qAsin(std::min<qreal>(1, r / ringRadius));
        used += widths.last();
    }
    const qreal spare = std::max<qreal>(0, 2 * M_PI - used) / radii.size();
    qreal angle = -M_PI / 2;
    for (int i = 0; i < widths.size(); ++i) {
        if (i > 0)
            angle += (widths.at(i - 1) + widths.at(i)) / 2 + spare;
        out.append(QPointF(ringRadius * qCos(angle), ringRadius * qSin(angle)));
    }
    return out;
}

Layout layout(const QList<Node> &nodes, const QList<Edge> &edges, const QHash<QString, int> &colors) {
    Layout out;
    QHash<QString, QList<Node>> groups;
    QSet<QString> seen;
    for (const Node &node : nodes)
        if (!seen.contains(node.id)) {
            seen.insert(node.id);
            groups[node.category].append(node);
        }
    QStringList order = groups.keys();
    std::sort(order.begin(), order.end(), [&](const QString &a, const QString &b) {
        return groups.value(a).size() != groups.value(b).size() ? groups.value(a).size() > groups.value(b).size() : a < b;
    });

    struct Built {
        QString category;
        QList<Star> stars;
        qreal radius;
        bool memory;
    };
    QList<Built> built;
    const qreal golden = M_PI * (3 - qSqrt(5.0));
    for (const QString &category : order) {
        QList<Node> ranked = groups.value(category);
        std::sort(ranked.begin(), ranked.end(), [](const Node &a, const Node &b) {
            return a.useCount != b.useCount ? a.useCount > b.useCount : a.id < b.id;
        });
        const qreal phase = qreal(stableHash(category) % 3600) / 3600 * 2 * M_PI;
        Built cluster{category, {}, 0, true};
        qreal reachOut = 0;
        for (int i = 0; i < ranked.size(); ++i) {
            const Node &node = ranked.at(i);
            const qreal distance = ranked.size() == 1 ? 0 : Spacing * qSqrt(i + 0.5);
            const qreal angle = phase + i * golden;
            Star star;
            star.id = node.id;
            star.label = node.label;
            star.cluster = int(built.size());
            star.point = QPointF(distance * qCos(angle), distance * qSin(angle));
            star.radius = diameter(node.useCount) / 2;
            star.pinned = node.pinned;
            star.useCount = node.useCount;
            cluster.stars.append(star);
            reachOut = std::max(reachOut, distance + star.radius);
            cluster.memory = cluster.memory && node.kind == QLatin1String("memory");
        }
        cluster.radius = std::max<qreal>(reachOut, 12);
        built.append(cluster);
    }

    QList<qreal> radii;
    for (const Built &b : built)
        radii << b.radius;
    const QList<QPointF> centers = ring(radii);
    QHash<QString, int> index;
    QRectF box;
    for (int n = 0; n < built.size(); ++n) {
        const Built &b = built.at(n);
        const QPointF center = centers.at(n);
        const qreal far = qSqrt(center.x() * center.x() + center.y() * center.y());
        Cluster cluster;
        cluster.category = b.category;
        cluster.title = categoryTitle(b.category);
        cluster.center = center;
        cluster.radius = b.radius;
        cluster.first = int(out.stars.size());
        cluster.count = int(b.stars.size());
        cluster.color = colors.contains(b.category) ? colors.value(b.category) : int(stableHash(b.category) % PaletteCount);
        cluster.memory = b.memory;
        cluster.labelSide = far > 0.5 ? center / far : QPointF(0, 1);
        out.clusters.append(cluster);
        for (Star star : b.stars) {
            star.point += center;
            index.insert(star.id, int(out.stars.size()));
            out.stars.append(star);
        }
        const QRectF disc(center.x() - b.radius, center.y() - b.radius, b.radius * 2, b.radius * 2);
        const qreal width = cluster.title.size() * 7.5 + 10;
        const QPointF lp = cluster.labelPoint();
        const QRectF label(lp.x() - width * (0.5 - cluster.labelSide.x() * 0.5), lp.y() - 20 * (0.5 - cluster.labelSide.y() * 0.5), width, 20);
        box = box.isNull() ? disc.united(label) : box.united(disc).united(label);
    }
    out.bounds = box;

    QSet<QPair<int, int>> pairs;
    for (const Edge &edge : edges) {
        if (!index.contains(edge.source) || !index.contains(edge.target))
            continue;
        const int a = index.value(edge.source), b = index.value(edge.target);
        if (a == b)
            continue;
        const QPair<int, int> key(std::min(a, b), std::max(a, b));
        if (pairs.contains(key))
            continue;
        pairs.insert(key);
        out.edges.append({a, b});
    }
    return out;
}

int Layout::hit(const QPointF &world, qreal reach) const {
    int best = -1;
    qreal bestDistance = reach;
    for (int i = 0; i < stars.size(); ++i) {
        const QPointF d = stars.at(i).point - world;
        const qreal distance = qSqrt(d.x() * d.x() + d.y() * d.y());
        if (distance <= bestDistance && (best < 0 || distance < bestDistance)) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

int Layout::cluster(const QPointF &world, qreal reach) const {
    int best = -1;
    qreal bestDistance = 0;
    for (int i = 0; i < clusters.size(); ++i) {
        const QPointF d = clusters.at(i).center - world;
        const qreal distance = qSqrt(d.x() * d.x() + d.y() * d.y()) - clusters.at(i).radius;
        if (distance <= reach && (best < 0 || distance < bestDistance)) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

void registerTypes() {
    static bool done = false;
    if (done)
        return;
    done = true;
    qmlRegisterType<StarMapCanvas>("Lookout", 1, 0, "StarMapCanvas");
    qmlRegisterUncreatableType<StarMapPage>("Lookout", 1, 0, "StarMapPage", QStringLiteral("The backend's"));
}

} // namespace StarMap

namespace {
QString failure(int status, const QByteArray &body) {
    if (status == 0)
        return QObject::tr("Your gateway didn’t answer.");
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    const QString detail = json.value("detail").isString() ? json.value("detail").toString() : json.value("message").toString();
    return detail.isEmpty() ? QObject::tr("Your gateway answered %1.").arg(status) : detail;
}
QUrlQuery scoped(const QString &profile) {
    QUrlQuery query;
    if (!profile.isEmpty() && profile != QLatin1String("default"))
        query.addQueryItem(QStringLiteral("profile"), profile);
    return query;
}
} // namespace

void StarMapPage::load(const QString &profile) {
    if (!m_client)
        return;
    const QString chosen = profile.isEmpty() ? QStringLiteral("default") : profile;
    if (chosen != m_profile) {
        m_profile = chosen;
        m_graph = {};
        m_loaded = false;
        relayout();
    }
    m_loading = true;
    emit changed();
    const int generation = ++m_generation;
    m_client->get(QStringLiteral("/api/learning/graph"), scoped(m_profile), [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        m_loaded = true;
        bool ok = false;
        const StarMap::Graph graph = status == 200 ? StarMap::fromJson(QJsonDocument::fromJson(body).object(), &ok) : StarMap::Graph{};
        if (status != 200 || !ok) {
            m_error = status == 200 ? tr("The gateway's answer wasn't a map.") : Diagnostics::redact(failure(status, body));
            emit changed();
            return;
        }
        m_error.clear();
        m_graph = graph;
        QStringList categories;
        for (const StarMap::Node &node : m_graph.nodes)
            categories << node.category;
        m_colors = StarMap::colors(categories, StarMap::PaletteCount); // from the whole graph: a filter never recolours
        relayout();
        emit changed();
    });
}

void StarMapPage::relayout() {
    QList<StarMap::Node> shown;
    for (const StarMap::Node &node : m_graph.nodes)
        if (StarMap::matches(node, m_filter))
            shown.append(node);
    m_layout = StarMap::layout(shown, m_graph.edges, m_colors);
    emit layoutChanged();
    emit contentChanged();
}

void StarMapPage::setFilter(const QString &filter) {
    if (filter == m_filter || (filter != QLatin1String("all") && filter != QLatin1String("used") && filter != QLatin1String("learned")))
        return;
    m_filter = filter;
    relayout();
    emit changed();
}

void StarMapPage::setMode(const QString &mode) {
    if (mode == m_mode || (mode != QLatin1String("map") && mode != QLatin1String("list")))
        return;
    m_mode = mode;
    if (m_modeSaved)
        m_modeSaved();
    emit changed();
}

QString StarMapPage::subtitle() const {
    const QList<StarMap::Section> all = StarMap::sections(m_graph.nodes, m_filter);
    int skills = 0;
    for (const StarMap::Section &s : all)
        skills += int(s.nodes.size());
    return StarMap::subtitle(skills, int(all.size()));
}

QVariantList StarMapPage::sectionsList() const {
    QVariantList out;
    for (const StarMap::Section &section : StarMap::sections(m_graph.nodes, m_filter)) {
        QVariantList rows;
        for (const StarMap::Node &node : section.nodes)
            rows.append(QVariantMap{{"id", node.id}, {"label", node.label}, {"used", StarMap::usedLine(node.useCount)}, {"pinned", node.pinned}});
        out.append(QVariantMap{{"title", section.title}, {"header", QStringLiteral("%1 · %2").arg(section.title).arg(section.nodes.size())},
                               {"rows", rows}});
    }
    return out;
}

QVariantList StarMapPage::rowsList() const {
    QVariantList out;
    for (const QVariant &value : sectionsList()) {
        const QVariantMap section = value.toMap();
        out.append(QVariantMap{{"header", true}, {"text", section.value("header")}});
        for (const QVariant &row : section.value("rows").toList()) {
            QVariantMap map = row.toMap();
            map.insert("header", false);
            out.append(map);
        }
    }
    return out;
}

QVariantList StarMapPage::memoryList() const {
    QVariantList out;
    for (const StarMap::Card &card : m_graph.memory)
        out.append(QVariantMap{{"title", card.title}, {"body", card.body},
                               {"folds", card.body.size() > 140 || card.body.count(u'\n') >= 4}});
    return out;
}

void StarMapPage::openNode(const QString &id) {
    const StarMap::Node *found = nullptr;
    for (const StarMap::Node &node : m_graph.nodes)
        if (node.id == id)
            found = &node;
    if (!found || !m_client)
        return;
    m_node = QVariantMap{{"id", found->id}, {"label", found->label}, {"kind", StarMap::kindWord(*found)},
                         {"category", StarMap::categoryTitle(found->category)}, {"used", StarMap::usedLine(found->useCount)},
                         {"state", StarMap::categoryTitle(found->state)}, {"createdBy", StarMap::createdByWord(found->createdBy)},
                         {"text", QString()}, {"status", QStringLiteral("loading")}};
    emit nodeChanged();
    QUrlQuery query = scoped(m_profile);
    query.addQueryItem(QStringLiteral("id"), id);
    const int generation = ++m_nodeGeneration;
    m_client->get(QStringLiteral("/api/learning/node"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_nodeGeneration || m_node.isEmpty())
            return;
        if (status == 404) {
            m_node.insert("status", QStringLiteral("missing"));
        } else if (status != 200) {
            m_node.insert("status", QStringLiteral("failed"));
        } else {
            m_node.insert("status", QStringLiteral("ok"));
            m_node.insert("text", QJsonDocument::fromJson(body).object().value("content").toString().trimmed());
        }
        emit nodeChanged();
    });
}

void StarMapPage::closeNode() {
    ++m_nodeGeneration;
    m_node.clear();
    emit nodeChanged();
}

void StarMapPage::copyDetails() const {
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(tr("Star Map: %1").arg(m_error));
}

// The canvas.

StarMapCanvas::StarMapCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void StarMapCanvas::setPage(StarMapPage *page) {
    if (page == m_page)
        return;
    if (m_page)
        disconnect(m_page, nullptr, this, nullptr);
    m_page = page;
    if (m_page)
        connect(m_page, &StarMapPage::layoutChanged, this, [this] {
            m_fitted = false;
            fit();
        });
    fit();
    emit pageChanged();
}

void StarMapCanvas::setPalette(const QVariantList &colors) {
    m_paletteList = colors;
    m_palette.clear();
    for (const QVariant &c : colors)
        m_palette.append(c.value<QColor>());
    emit paletteChanged();
    update();
}

QPointF StarMapCanvas::screen(const QPointF &w) const {
    return (w - m_center) * m_scale + QPointF(width() / 2, height() / 2);
}

QPointF StarMapCanvas::world(const QPointF &s) const {
    return (s - QPointF(width() / 2, height() / 2)) / m_scale + m_center;
}

qreal StarMapCanvas::floorZoom() const {
    if (!m_page || m_page->layout().bounds.isEmpty() || width() < 48 || height() < 48)
        return StarMap::MinZoom;
    const QRectF b = m_page->layout().bounds;
    const qreal fitScale = std::min((width() - 32) / b.width(), (height() - 32) / b.height());
    return std::max<qreal>(0.05, std::min(StarMap::MinZoom, fitScale));
}

void StarMapCanvas::clamp() {
    if (!m_page || m_page->layout().bounds.isEmpty()) {
        m_center = {};
        return;
    }
    const QRectF b = m_page->layout().bounds;
    m_center.setX(std::clamp(m_center.x(), b.left(), b.right()));
    m_center.setY(std::clamp(m_center.y(), b.top(), b.bottom()));
}

void StarMapCanvas::fit() {
    if (!m_page || width() < 48 || height() < 48) {
        update();
        return;
    }
    const QRectF b = m_page->layout().bounds;
    if (b.isEmpty()) {
        m_scale = 1;
        m_center = {};
    } else {
        m_scale = std::min<qreal>(1, std::min((width() - 32) / b.width(), (height() - 32) / b.height()));
        m_scale = std::max<qreal>(0.05, m_scale);
        m_center = b.center();
    }
    m_fitted = true;
    emit viewChanged();
    update();
}

void StarMapCanvas::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickPaintedItem::geometryChange(now, before);
    if (!m_fitted)
        fit();
    else
        update();
}

void StarMapCanvas::zoomBy(qreal factor, qreal x, qreal y) {
    const QPointF anchor(x, y);
    const QPointF before = world(anchor);
    m_scale = std::clamp(m_scale * factor, floorZoom(), StarMap::MaxZoom);
    const QPointF after = world(anchor);
    m_center += before - after;
    clamp();
    emit viewChanged();
    update();
}

void StarMapCanvas::pan(qreal dx, qreal dy) {
    m_center -= QPointF(dx, dy) / m_scale;
    clamp();
    update();
}

QString StarMapCanvas::starAt(qreal x, qreal y) const {
    if (!m_page)
        return {};
    const int i = m_page->layout().hit(world(QPointF(x, y)), 22 / m_scale);
    return i < 0 ? QString() : m_page->layout().stars.at(i).id;
}

bool StarMapCanvas::zoomToCluster(qreal x, qreal y) {
    if (!m_page)
        return false;
    const int i = m_page->layout().cluster(world(QPointF(x, y)), 22 / m_scale);
    if (i < 0)
        return false;
    const StarMap::Cluster &c = m_page->layout().clusters.at(i);
    m_scale = std::clamp(std::min(width(), height()) / (c.radius * 2 + 64), floorZoom(), StarMap::MaxZoom);
    m_center = c.center;
    emit viewChanged();
    update();
    return true;
}

QVariantMap StarMapCanvas::starPoint(const QString &id) const {
    if (!m_page)
        return {};
    for (const StarMap::Star &star : m_page->layout().stars)
        if (star.id == id) {
            const QPointF p = screen(star.point);
            return {{"x", p.x()}, {"y", p.y()}};
        }
    return {};
}

void StarMapCanvas::paint(QPainter *painter) {
    if (!m_page)
        return;
    const StarMap::Layout &map = m_page->layout();
    if (map.stars.isEmpty())
        return;
    const auto colour = [&](int slot) {
        if (m_palette.isEmpty())
            return QColor(Qt::white);
        const QColor base = m_palette.at(slot % m_palette.size());
        return slot / m_palette.size() % 2 ? base.lighter(135) : base; // more categories than colours: a lighter turn
    };
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRectF view = QRectF(world(QPointF(-30, -30)), world(QPointF(width() + 30, height() + 30))).normalized();

    // Edges, faint.
    QColor line = m_line;
    line.setAlphaF(0.25);
    painter->setPen(QPen(line, 1));
    for (const auto &[a, b] : map.edges) {
        const QPointF pa = map.stars.at(a).point, pb = map.stars.at(b).point;
        if (!view.contains(pa) && !view.contains(pb))
            continue;
        painter->drawLine(screen(pa), screen(pb));
    }

    // Stars.
    const bool names = m_scale > StarMap::LabelZoom;
    QFont small = painter->font();
    small.setPixelSize(11);
    for (const StarMap::Star &star : map.stars) {
        if (!view.contains(star.point))
            continue;
        const qreal r = m_scale <= 1 ? std::max<qreal>(0.75, star.radius * m_scale) : star.radius * qSqrt(m_scale);
        const QPointF p = screen(star.point);
        painter->setPen(Qt::NoPen);
        painter->setBrush(colour(map.clusters.at(star.cluster).color));
        painter->drawEllipse(p, r, r);
        if (star.pinned) {
            painter->setBrush(Qt::NoBrush);
            painter->setPen(QPen(m_ring, 1.2));
            painter->drawEllipse(p, r + 2.5, r + 2.5);
        }
        if (names) {
            painter->setFont(small);
            painter->setPen(m_text);
            painter->drawText(QPointF(p.x() + r + 3, p.y() + 4), star.label);
        }
    }

    // Cluster names, at a fixed size on screen, away from the middle.
    QFont bold = painter->font();
    bold.setPixelSize(13);
    bold.setBold(true);
    painter->setFont(bold);
    painter->setPen(m_text);
    const QFontMetricsF metrics(bold);
    for (const StarMap::Cluster &c : map.clusters) {
        const QPointF anchor = screen(c.center) + c.labelSide * (c.radius * m_scale + StarMap::LabelDrop);
        const qreal w = metrics.horizontalAdvance(c.title), h = metrics.height();
        const QPointF topLeft(anchor.x() - w * (0.5 - c.labelSide.x() * 0.5), anchor.y() - h * (0.5 - c.labelSide.y() * 0.5));
        painter->drawText(QRectF(topLeft, QSizeF(w + 1, h)), Qt::AlignLeft | Qt::AlignVCenter, c.title);
    }
}
