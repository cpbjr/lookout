// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "projects.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

#include "gatewayclient.h"

namespace Projects {

QString Project::key() const {
    QString r = root.trimmed();
    while (r.size() > 1 && r.endsWith(QLatin1Char('/')))
        r.chop(1);
    return r.isEmpty() || byId ? QStringLiteral("id:%1/%2").arg(profile, id) : r;
}

QList<Project> fromTree(const QJsonObject &answer, const QString &profile) {
    QList<Project> out;
    for (const QJsonValue &value : answer.value("projects").toArray()) {
        const QJsonObject node = value.toObject();
        if (node.value("isNoProject").toBool() || node.value("id").toString() == HomeKey)
            continue;
        Project p;
        p.id = node.value("id").toString();
        p.label = node.value("label").toString(node.value("name").toString(p.id));
        const QString own = node.value("path").toString(node.value("primary_path").toString()).trimmed();
        p.profile = profile;
        p.isAuto = node.value("isAuto").toBool() || node.value("is_auto").toBool();
        // A saved project without a folder of its own is known by its id; its folders (if any) and its members are
        // the gateway's. Older trees without them still go by the folder.
        QStringList folders;
        for (const QJsonValue &folder : node.value("folders").toArray()) {
            const QString path = (folder.isString() ? folder.toString() : folder.toObject().value("path").toString()).trimmed();
            if (!path.isEmpty())
                folders << path;
        }
        const QJsonValue members = node.contains("sessionIds") ? node.value("sessionIds") : node.value("session_ids");
        for (const QJsonValue &member : members.toArray())
            if (const QString id = member.toString().trimmed(); !id.isEmpty())
                p.members.insert(id);
        p.byId = own.isEmpty() && !p.isAuto;
        p.root = !own.isEmpty() ? own : p.byId && !folders.isEmpty() ? folders.first() : QString();
        if (p.isAuto && p.root.isEmpty())
            continue;
        if (!p.id.isEmpty())
            out << p;
    }
    return out;
}

QString ownerOf(const QString &cwd, const QList<Project> &projects) {
    const QString c = cwd.trimmed();
    if (c.isEmpty())
        return {};
    QString best;
    qsizetype length = -1;
    for (const Project &p : projects) {
        QString path = p.root;
        while (path.size() > 1 && path.endsWith(QLatin1Char('/')))
            path.chop(1);
        if (path.isEmpty())
            continue;
        if ((c == path || c.startsWith(path + QLatin1Char('/'))) && path.size() > length) {
            best = p.id;
            length = path.size();
        }
    }
    return best;
}

const Project *owner(const Sessions::Row &row, const QList<Project> &projects) {
    if (!row.projectId.isEmpty())
        for (const Project &p : projects)
            if (p.id == row.projectId)
                return &p;
    for (bool found : {false, true})
        for (const Project &p : projects)
            if (p.isAuto == found && p.members.contains(row.id))
                return &p;
    const QString id = ownerOf(row.cwd, projects);
    for (const Project &p : projects)
        if (!id.isEmpty() && p.id == id)
            return &p;
    return nullptr;
}

QString autoFolder(const QString &name, int attempt) {
    QString slug;
    for (const QChar ch : name.toLower()) {
        if ((ch >= u'a' && ch <= u'z') || (ch >= u'0' && ch <= u'9'))
            slug += ch;
        else if (!slug.isEmpty() && !slug.endsWith(QLatin1Char('-')))
            slug += QLatin1Char('-');
    }
    slug = slug.left(64);
    while (slug.endsWith(QLatin1Char('-')))
        slug.chop(1);
    if (slug.isEmpty())
        slug = QStringLiteral("project");
    return QStringLiteral("~/Projects/") + slug + (attempt > 1 ? QStringLiteral("-%1").arg(attempt) : QString());
}

bool lessByLabel(const QString &a, const QString &b) {
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a.at(i).isDigit() && b.at(j).isDigit()) {
            const qsizetype si = i, sj = j;
            while (i < a.size() && a.at(i).isDigit()) ++i;
            while (j < b.size() && b.at(j).isDigit()) ++j;
            QString x = a.mid(si, i - si), y = b.mid(sj, j - sj);
            while (x.size() > 1 && x.startsWith(QLatin1Char('0'))) x.remove(0, 1);
            while (y.size() > 1 && y.startsWith(QLatin1Char('0'))) y.remove(0, 1);
            if (x.size() != y.size())
                return x.size() < y.size();
            if (x != y)
                return x < y;
            continue;
        }
        const int c = QString::compare(a.mid(i, 1), b.mid(j, 1), Qt::CaseInsensitive);
        if (c != 0)
            return c < 0;
        ++i;
        ++j;
    }
    return (a.size() - i) < (b.size() - j);
}

} // namespace Projects

// ---- ProjectModel

QVariant ProjectModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case LabelRole: return row.label;
    case RootRole: return row.root;
    case ChatsRole: return row.chats;
    case SelectedRole: return row.selected;
    }
    return {};
}

QHash<int, QByteArray> ProjectModel::roleNames() const {
    return {{KeyRole, "key"}, {LabelRole, "label"}, {RootRole, "root"}, {ChatsRole, "chats"}, {SelectedRole, "selected"}};
}

void ProjectModel::set(const QList<Row> &rows) {
    bool same = rows.size() == m_rows.size();
    for (int i = 0; same && i < rows.size(); ++i)
        same = rows.at(i).key == m_rows.at(i).key;
    if (same) {
        for (int i = 0; i < rows.size(); ++i) {
            m_rows[i] = rows.at(i);
            emit dataChanged(index(i), index(i));
        }
        return;
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit countChanged();
}

// ---- ProjectList

ProjectList::ProjectList(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots) {}

void ProjectList::reset() {
    ++m_generation;
    m_byProfile.clear();
    m_readAt.clear();
    m_unsupported.clear();
    m_rows.clear();
    m_creating = false;
    m_createError.clear();
    emit creatingChanged();
    if (!m_selected.isEmpty()) {
        m_selected.clear();
        emit selectedChanged();
    }
    rebuild();
}

// ---- A project's own choices (kept in settings.json per gateway name)

void ProjectList::setSaved(const QJsonObject &byGateway) {
    m_saved = byGateway;
    reloadScope();
}

void ProjectList::setScope(const QString &gateway) {
    if (gateway == m_scope)
        return;
    m_scope = gateway;
    reloadScope();
}

void ProjectList::reloadScope() {
    m_prefs.clear();
    const QJsonObject byProject = m_saved.value(m_scope).toObject();
    for (auto it = byProject.begin(); it != byProject.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Projects::Prefs p;
        p.pinsLocal = o.value("pinsLocal").toBool();
        p.keepChats = o.value("keepChats").toBool();
        const QString sort = o.value("sort").toString();
        p.sort = sort == QLatin1String("newest") || sort == QLatin1String("status") ? sort : QStringLiteral("date");
        p.defaultBot = o.value("defaultBot").toString();
        const QJsonObject pins = o.value("pins").toObject();
        for (auto pin = pins.begin(); pin != pins.end(); ++pin) {
            QSet<QString> ids;
            for (const QJsonValue &id : pin.value().toArray())
                if (!id.toString().isEmpty())
                    ids.insert(id.toString());
            if (!ids.isEmpty())
                p.pins.insert(pin.key(), ids);
        }
        m_prefs.insert(it.key(), p);
    }
    ++m_settingsRevision;
    emit settingsChanged();
    emit changed();
}

void ProjectList::syncSaved() {
    if (m_scope.isEmpty())
        return;
    QJsonObject byProject;
    for (auto it = m_prefs.cbegin(); it != m_prefs.cend(); ++it) {
        const Projects::Prefs &p = it.value();
        QJsonObject o;
        if (p.pinsLocal)
            o.insert("pinsLocal", true);
        if (p.keepChats)
            o.insert("keepChats", true);
        if (p.sort == QLatin1String("newest") || p.sort == QLatin1String("status"))
            o.insert("sort", p.sort);
        if (!p.defaultBot.isEmpty())
            o.insert("defaultBot", p.defaultBot);
        if (!p.pins.isEmpty()) {
            QJsonObject pins;
            for (auto pin = p.pins.cbegin(); pin != p.pins.cend(); ++pin) {
                if (pin.value().isEmpty())
                    continue;
                QStringList ids(pin.value().cbegin(), pin.value().cend());
                ids.sort();
                pins.insert(pin.key(), QJsonArray::fromStringList(ids));
            }
            if (!pins.isEmpty())
                o.insert("pins", pins);
        }
        if (!o.isEmpty())
            byProject.insert(it.key(), o);
    }
    if (byProject.isEmpty())
        m_saved.remove(m_scope);
    else
        m_saved.insert(m_scope, byProject);
}

// The project choices in HQ's "sessions" document (SessionStore+Sync.swift): Default Bot, Pins Stay in Project, the
// project's own pins, Sort and Keep Chats. Every other part of that document is HQ's and goes back as it came.
QJsonObject ProjectList::syncDocument(const QJsonObject &remote) const {
    QJsonObject doc = remote;
    QJsonObject bots, pinsLocal, pins, sorts, keep;
    const QJsonObject remoteSorts = remote.value("projectSorts").toObject();
    for (auto it = m_prefs.cbegin(); it != m_prefs.cend(); ++it) {
        const Projects::Prefs &p = it.value();
        if (!p.defaultBot.isEmpty())
            bots.insert(it.key(), p.defaultBot);
        if (p.pinsLocal)
            pinsLocal.insert(it.key(), true);
        if (p.keepChats)
            keep.insert(it.key(), true);
        if (p.sort == QLatin1String("newest"))
            sorts.insert(it.key(), QStringLiteral("newest"));
        else if (p.sort == QLatin1String("status"))
            sorts.insert(it.key(), QStringLiteral("by-status"));
        else if (remoteSorts.value(it.key()).toString() == QLatin1String("needs-me-first"))
            sorts.insert(it.key(), QStringLiteral("needs-me-first")); // By Date here is HQ's own first sort there
        QStringList rows;
        for (auto pin = p.pins.cbegin(); pin != p.pins.cend(); ++pin)
            for (const QString &id : pin.value())
                rows << pin.key() + QChar(0x1F) + id;
        rows.sort();
        if (!rows.isEmpty())
            pins.insert(it.key(), QJsonArray::fromStringList(rows));
    }
    doc.insert("projectBots", bots);
    doc.insert("projectPinsLocal", pinsLocal);
    doc.insert("projectPins", pins);
    doc.insert("projectSorts", sorts);
    doc.insert("projectKeep", keep);
    return doc;
}

bool ProjectList::hasSyncedChoices() const {
    for (const Projects::Prefs &p : m_prefs)
        if (!p.defaultBot.isEmpty() || p.pinsLocal || p.keepChats || p.sort != QLatin1String("date") || !p.pins.isEmpty())
            return true;
    return false;
}

void ProjectList::adoptSynced(const QJsonObject &doc, int merge) {
    // merge: 0 the gateway's copy replaces this one, 1 first contact (both kept, this one's choices win), 2 this
    // device's change is the newest (only what isn't chosen here comes in).
    QHash<QString, Projects::Prefs> next = merge == 0 ? QHash<QString, Projects::Prefs>() : m_prefs;
    const auto take = [&](const QString &part, const std::function<void(Projects::Prefs &, const QJsonValue &, bool mine)> &set) {
        if (!doc.contains(part))
            return;
        const QJsonObject o = doc.value(part).toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            const bool mine = merge != 0 && m_prefs.contains(it.key());
            set(next[it.key()], it.value(), mine);
        }
    };
    if (merge == 0)
        for (auto it = m_prefs.cbegin(); it != m_prefs.cend(); ++it) {
            // A part the gateway's copy doesn't carry yet stays as this device had it.
            Projects::Prefs &p = next[it.key()];
            if (!doc.contains("projectBots"))
                p.defaultBot = it->defaultBot;
            if (!doc.contains("projectPinsLocal"))
                p.pinsLocal = it->pinsLocal;
            if (!doc.contains("projectPins"))
                p.pins = it->pins;
            if (!doc.contains("projectSorts"))
                p.sort = it->sort;
            if (!doc.contains("projectKeep"))
                p.keepChats = it->keepChats;
        }
    for (Projects::Prefs &p : next)
        if (p.sort.isEmpty())
            p.sort = QStringLiteral("date");
    take("projectBots", [](Projects::Prefs &p, const QJsonValue &v, bool mine) {
        if (!mine || p.defaultBot.isEmpty())
            p.defaultBot = v.toString();
    });
    take("projectPinsLocal", [](Projects::Prefs &p, const QJsonValue &v, bool mine) {
        if (!mine || !p.pinsLocal)
            p.pinsLocal = v.toBool();
    });
    take("projectKeep", [](Projects::Prefs &p, const QJsonValue &v, bool mine) {
        if (!mine || !p.keepChats)
            p.keepChats = v.toBool();
    });
    take("projectSorts", [](Projects::Prefs &p, const QJsonValue &v, bool mine) {
        if (mine && p.sort != QLatin1String("date"))
            return;
        const QString s = v.toString();
        p.sort = s == QLatin1String("newest") ? QStringLiteral("newest") : s == QLatin1String("by-status") ? QStringLiteral("status") : QStringLiteral("date");
    });
    take("projectPins", [](Projects::Prefs &p, const QJsonValue &v, bool mine) {
        if (mine && !p.pins.isEmpty())
            return;
        p.pins.clear();
        for (const QJsonValue &row : v.toArray()) {
            const QString key = row.toString();
            const qsizetype cut = key.indexOf(QChar(0x1F));
            if (cut > 0 && cut + 1 < key.size())
                p.pins[key.left(cut)].insert(key.mid(cut + 1));
        }
    });
    if (merge == 2)
        for (auto it = next.begin(); it != next.end(); ++it)
            if (m_prefs.contains(it.key()))
                *it = m_prefs.value(it.key()); // this device's change is the newest word for what it chose
    m_prefs = next;
    syncSaved();
    ++m_settingsRevision;
    emit settingsChanged();
    emit changed();
}

void ProjectList::storePrefs(const QString &key, const Projects::Prefs &prefs) {
    m_prefs.insert(key, prefs);
    syncSaved();
    ++m_settingsRevision;
    emit settingsChanged();
    emit changed();
}

bool ProjectList::pinsLocal(const QString &key) const {
    return m_prefs.value(key).pinsLocal;
}

bool ProjectList::keepChats(const QString &key) const {
    return m_prefs.value(key).keepChats;
}

QString ProjectList::sort(const QString &key) const {
    const QString sort = m_prefs.value(key).sort;
    return sort == QLatin1String("newest") || sort == QLatin1String("status") ? sort : QStringLiteral("date");
}

QString ProjectList::defaultBot(const QString &key) const {
    return m_prefs.value(key).defaultBot;
}

void ProjectList::setPinsLocal(const QString &key, bool on) {
    if (key.isEmpty())
        return;
    Projects::Prefs p = m_prefs.value(key);
    if (p.pinsLocal == on)
        return;
    p.pinsLocal = on;
    storePrefs(key, p);
}

void ProjectList::setKeepChats(const QString &key, bool on) {
    if (key.isEmpty() || key == Projects::HomeKey)
        return;
    Projects::Prefs p = m_prefs.value(key);
    if (p.keepChats == on)
        return;
    p.keepChats = on;
    storePrefs(key, p);
}

void ProjectList::setSort(const QString &key, const QString &sort) {
    if (key.isEmpty() || key == Projects::HomeKey)
        return;
    const QString chosen = sort == QLatin1String("newest") || sort == QLatin1String("status") ? sort : QStringLiteral("date");
    Projects::Prefs p = m_prefs.value(key);
    if (p.sort == chosen)
        return;
    p.sort = chosen;
    storePrefs(key, p);
}

void ProjectList::setDefaultBot(const QString &key, const QString &profile) {
    if (key.isEmpty() || key == Projects::HomeKey)
        return;
    if (profile != QLatin1String("ask") && !m_bots->find(profile))
        return;
    Projects::Prefs p = m_prefs.value(key);
    if (p.defaultBot == profile)
        return;
    p.defaultBot = profile;
    storePrefs(key, p);
}

QString ProjectList::resolvedDefaultBot(const QString &key) const {
    if (key.isEmpty() || key == Projects::HomeKey)
        return {};
    const QString stored = m_prefs.value(key).defaultBot;
    if (stored == QLatin1String("ask"))
        return {};
    QStringList visible;
    for (const BotModel::Bot &bot : m_bots->bots())
        if (!bot.hidden())
            visible << bot.profile;
    if (!stored.isEmpty() && visible.contains(stored))
        return stored;
    // A project with one bot has nothing to ask; several bots keep the chooser.
    return visible.size() == 1 ? visible.first() : QString();
}

QVariantList ProjectList::botChoices() const {
    QVariantList out;
    for (const BotModel::Bot &bot : m_bots->bots()) {
        if (bot.hidden())
            continue;
        out << QVariantMap{{"profile", bot.profile}, {"name", bot.name.isEmpty() ? bot.profile : bot.name}};
    }
    out << QVariantMap{{"profile", QStringLiteral("ask")}, {"name", tr("Ask Every Time")}};
    return out;
}

bool ProjectList::isProjectPinned(const QString &key, const QString &profile, const QString &id) const {
    return m_prefs.value(key).pins.value(profile).contains(id);
}

void ProjectList::setProjectPinned(const QString &key, const QString &profile, const QString &id, bool pinned) {
    if (key.isEmpty() || id.isEmpty())
        return;
    Projects::Prefs p = m_prefs.value(key);
    QSet<QString> ids = p.pins.value(profile);
    if (ids.contains(id) == pinned)
        return;
    if (pinned)
        ids.insert(id);
    else
        ids.remove(id);
    if (ids.isEmpty())
        p.pins.remove(profile);
    else
        p.pins.insert(profile, ids);
    storePrefs(key, p);
}

bool ProjectList::keepChatOf(const QString &profile, const QString &id) const {
    const Sessions::Row *r = row(profile, id);
    if (!r)
        return false;
    const QString key = keyOf(*r);
    return key != Projects::HomeKey && keepChats(key);
}

bool ProjectList::anyKeepChats() const {
    for (const Projects::Prefs &p : m_prefs)
        if (p.keepChats)
            return true;
    return false;
}

QString ProjectList::labelOf(const QString &key) const {
    if (key == Projects::HomeKey)
        return tr("Home");
    for (const ProjectModel::Row &r : m_model.rows())
        if (r.key == key)
            return r.label;
    if (const Projects::Project *p = find(key))
        return p->label;
    return key;
}

void ProjectList::load(const QStringList &profiles, bool force) {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int generation = m_generation;
    for (const QString &profile : profiles) {
        if (profile.isEmpty() || (!force && m_unsupported.contains(profile)))
            continue;
        const auto at = m_readAt.constFind(profile);
        if (!force && at != m_readAt.constEnd() && at->secsTo(now) < 60)
            continue;
        m_readAt.insert(profile, now);
        // Only the keys Hermes allows (3x-sessions §4.4): any other answers 4000.
        m_client->call(QStringLiteral("projects.tree"), QJsonObject{{"preview_limit", 3}, {"profile", profile}},
                       [this, generation, profile](const QJsonValue &result, const QJsonObject &error) {
            if (generation != m_generation)
                return;
            if (!error.isEmpty()) {
                // A gateway without projects says so; any other failure is tried again on the next read.
                if (error.value("code").toInt() == -32601)
                    m_unsupported.insert(profile);
                else
                    m_readAt.remove(profile);
                return;
            }
            m_unsupported.remove(profile);
            m_byProfile.insert(profile, Projects::fromTree(result.toObject(), profile));
            rebuild();
        });
    }
}

void ProjectList::setRows(const QList<Sessions::Row> &rows) {
    m_rows = rows;
    rebuild();
}

QString ProjectList::keyOf(const QString &profile, const QString &cwd) const {
    Q_UNUSED(profile);
    QList<Projects::Project> all;
    for (const QList<Projects::Project> &list : m_byProfile)
        all += list;
    const QString c = cwd.trimmed();
    QString best;
    qsizetype length = -1;
    for (const Projects::Project &p : std::as_const(all)) {
        const QString key = p.key();
        if (p.root.trimmed().isEmpty() || c.isEmpty())
            continue;
        if ((c == key || c.startsWith(key + QLatin1Char('/'))) && key.size() > length) {
            best = key;
            length = key.size();
        }
    }
    return best.isEmpty() ? Projects::HomeKey : best;
}

QString ProjectList::keyOf(const Sessions::Row &row) const {
    // Its own bot's projects first, by the gateway's word, then any bot's folder.
    if (const Projects::Project *p = Projects::owner(row, m_byProfile.value(row.profile)))
        return p->key();
    return keyOf(row.profile, row.cwd);
}

const Projects::Project *ProjectList::find(const QString &key) const {
    for (const QList<Projects::Project> &list : m_byProfile)
        for (const Projects::Project &p : list)
            if (p.key() == key)
                return &p;
    return nullptr;
}

const Sessions::Row *ProjectList::row(const QString &profile, const QString &chatId) const {
    for (const Sessions::Row &r : m_rows)
        if (r.profile == profile && r.id == chatId)
            return &r;
    return nullptr;
}

void ProjectList::rebuild() {
    // One row per folder, named by the first bot (in the list's order) that has it.
    QHash<QString, int> counts;
    for (const Sessions::Row &r : std::as_const(m_rows))
        ++counts[keyOf(r)];
    m_homeCount = counts.value(Projects::HomeKey);
    QStringList order;
    for (const BotModel::Bot &bot : m_bots->bots())
        order << bot.profile;
    QStringList profiles = m_byProfile.keys();
    std::sort(profiles.begin(), profiles.end(), [&](const QString &a, const QString &b) {
        const qsizetype x = order.indexOf(a), y = order.indexOf(b);
        if ((x < 0) != (y < 0))
            return x >= 0;
        return x != y ? x < y : a < b;
    });
    QList<ProjectModel::Row> rows;
    QSet<QString> seen;
    for (const QString &profile : std::as_const(profiles))
        for (const Projects::Project &p : m_byProfile.value(profile)) {
            const QString key = p.key();
            if (seen.contains(key))
                continue;
            seen.insert(key);
            rows << ProjectModel::Row{key, p.label, p.root, counts.value(key), key == m_selected};
        }
    std::sort(rows.begin(), rows.end(), [](const ProjectModel::Row &a, const ProjectModel::Row &b) {
        if (a.label.compare(b.label, Qt::CaseInsensitive) != 0)
            return Projects::lessByLabel(a.label, b.label);
        return a.key < b.key;
    });
    m_model.set(rows);
    // A project that's gone takes the list back to every chat.
    if (!m_selected.isEmpty() && m_selected != Projects::HomeKey && !seen.contains(m_selected) && !m_byProfile.isEmpty()) {
        m_selected.clear();
        emit selectedChanged();
    }
    emit changed();
}

QString ProjectList::selectedLabel() const {
    if (m_selected == Projects::HomeKey)
        return tr("Home");
    for (const ProjectModel::Row &r : m_model.rows())
        if (r.key == m_selected)
            return r.label;
    return {};
}

QString ProjectList::selectedRoot() const {
    for (const ProjectModel::Row &r : m_model.rows())
        if (r.key == m_selected)
            return r.root;
    return {};
}

void ProjectList::select(const QString &key) {
    if (key == m_selected)
        return;
    m_selected = key;
    rebuild();
    emit selectedChanged();
}

QVariantList ProjectList::targets(const QString &profile, const QString &chatId) const {
    const Sessions::Row *r = row(profile, chatId);
    const QString current = r ? keyOf(*r) : QString();
    QList<Projects::Project> saved;
    QSet<QString> seen;
    for (const QList<Projects::Project> &list : m_byProfile)
        for (const Projects::Project &p : list)
            if (!p.isAuto && (!p.root.isEmpty() || p.byId) && !seen.contains(p.key()) && (!p.byId || p.profile == profile)) {
                seen.insert(p.key());
                saved << p;
            }
    std::sort(saved.begin(), saved.end(), [](const Projects::Project &a, const Projects::Project &b) {
        return Projects::lessByLabel(a.label, b.label);
    });
    QVariantList out;
    for (const Projects::Project &p : std::as_const(saved))
        out << QVariantMap{{"key", p.key()}, {"label", p.label}, {"current", p.key() == current}};
    return out;
}

QVariantMap ProjectList::moveQuestion(const QString &profile, const QString &chatId, const QString &key) const {
    const Projects::Project *p = find(key);
    if (!p)
        return {};
    const Sessions::Row *r = row(profile, chatId);
    const QString from = r && !r->cwd.isEmpty() ? r->cwd : tr("Home");
    const BotModel::Bot *bot = m_bots->find(profile);
    const QString name = bot && !bot->name.isEmpty() ? bot->name : profile;
    if (p->byId)
        return {{"title", tr("Move to %1?").arg(p->label)},
                {"message", tr("The chat joins %1. Its folder, history and files stay as they are.").arg(p->label)}};
    return {{"title", tr("Move to %1?").arg(p->label)},
            {"message", tr("From %1\nTo %2\n\n%3 will use the new folder for future work. The chat keeps its history and "
                           "existing files stay where they are.").arg(from, p->root, name)}};
}

void ProjectList::move(const QString &profile, const QString &chatId, const QString &key) {
    const Projects::Project *p = find(key);
    if (!p || m_client->status() != GatewayClient::Status::Connected)
        return;
    const QString root = p->root;
    const QString label = p->label;
    const int generation = m_generation;
    if (p->byId) {
        // A project known by its id takes the chat as a member; the chat's folder stays.
        const QString projectId = p->id;
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), profile);
        m_client->send("PATCH", QStringLiteral("/api/sessions/") + QString::fromLatin1(QUrl::toPercentEncoding(chatId)), query,
                       QJsonObject{{"project_membership", projectId}, {"profile", profile}},
                       [this, generation, profile, chatId, projectId, label](int status, const QByteArray &body) {
            if (generation != m_generation)
                return;
            if (status != 200) {
                const QString why = QJsonDocument::fromJson(body).object().value("detail").toString();
                emit notice(Diagnostics::failed(tr("Couldn’t Move Chat: %1").arg(why.isEmpty() ? tr("HTTP %1").arg(status) : why)));
                return;
            }
            QString cwd;
            for (Sessions::Row &r : m_rows)
                if (r.profile == profile && r.id == chatId) {
                    r.projectId = projectId;
                    cwd = r.cwd;
                }
            rebuild();
            emit moved(profile, chatId, cwd);
            emit notice(tr("Moved to %1").arg(label));
        });
        return;
    }
    m_client->call(QStringLiteral("session.workspace.move"), QJsonObject{{"cwd", root}, {"session_key", chatId}, {"profile", profile}},
                   [this, generation, profile, chatId, root, label](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_generation)
            return;
        if (!error.isEmpty()) {
            emit notice(Diagnostics::failed(tr("Couldn’t Move Chat: %1").arg(error.value("message").toString())));
            return;
        }
        const QString cwd = result.toObject().value("cwd").toString(root);
        for (Sessions::Row &r : m_rows)
            if (r.profile == profile && r.id == chatId)
                r.cwd = cwd;
        rebuild();
        emit moved(profile, chatId, cwd);
        emit notice(tr("Moved to %1").arg(label));
    });
}

void ProjectList::clearCreateError() {
    if (m_createError.isEmpty())
        return;
    m_createError.clear();
    emit creatingChanged();
}

void ProjectList::createFailed(const QString &reason) {
    m_creating = false;
    m_createError = reason;
    emit creatingChanged();
}

void ProjectList::create(const QString &profile, const QString &name, const QString &folder, const QString &chatId) {
    const QString clean = name.trimmed();
    if (clean.isEmpty() || m_creating || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_creating = true;
    m_createError.clear();
    emit creatingChanged();
    const QString path = folder.trimmed();
    if (!path.isEmpty()) {
        // A project is a folder every bot shares in the list, so a folder another bot already uses is taken too,
        // even though the gateway only refuses one in the same bot's projects.
        const auto tidy = [](QString value) {
            while (value.size() > 1 && value.endsWith(QLatin1Char('/')))
                value.chop(1);
            return value;
        };
        const QString wanted = tidy(path);
        for (const QList<Projects::Project> &projects : std::as_const(m_byProfile))
            for (const Projects::Project &project : projects)
                if (!project.root.isEmpty() && tidy(project.root) == wanted) {
                    createFailed(tr("%1 already belongs to project").arg(wanted));
                    return;
                }
        createAt(profile, clean, path, chatId, 0);
        return;
    }
    createAt(profile, clean, {}, chatId, 1);
}

// With no folder typed, ~/Projects/<slug> is made first, the next free one when it already belongs to a project.
void ProjectList::createAt(const QString &profile, const QString &name, const QString &folder, const QString &chatId, int attempt) {
    const int generation = m_generation;
    const auto make = [this, generation, profile, name, chatId, attempt](const QString &path) {
        m_client->call(QStringLiteral("projects.create"),
                       QJsonObject{{"name", name}, {"folders", QJsonArray{path}}, {"use", false}, {"profile", profile}},
                       [this, generation, profile, name, chatId, attempt, path](const QJsonValue &result, const QJsonObject &error) {
            if (generation != m_generation)
                return;
            if (!error.isEmpty()) {
                const QString message = error.value("message").toString();
                if (attempt > 0 && attempt < 5 && message.contains(QLatin1String("already belongs to project"))) {
                    createAt(profile, name, {}, chatId, attempt + 1);
                    return;
                }
                createFailed(error.value("code").toInt() == -32601
                                 ? tr("This gateway doesn’t have projects yet. Update Hermes on the computer running Hermes, then try again.")
                                 : message);
                return;
            }
            const QJsonObject made = result.toObject().value("project").toObject();
            Projects::Project p;
            p.id = made.value("id").toString(name);
            p.label = made.value("name").toString(name);
            p.root = made.value("primary_path").toString();
            if (p.root.isEmpty())
                p.root = made.value("folders").toArray().first().toObject().value("path").toString(path);
            p.profile = profile;
            m_byProfile[profile].append(p);
            m_readAt.remove(profile);
            m_creating = false;
            emit creatingChanged();
            rebuild();
            emit notice(tr("Created %1").arg(p.label));
            emit created(profile, p.key(), chatId);
        });
    };
    if (attempt == 0) {
        make(folder);
        return;
    }
    const QString wanted = Projects::autoFolder(name, attempt);
    m_client->post(QStringLiteral("/api/files/mkdir"), {}, QJsonObject{{"path", wanted}},
                   [this, generation, wanted, make](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status != 200) {
            const QString why = status == 404 ? QString() : answer.value("detail").toString().trimmed();
            createFailed(tr("Couldn’t make the folder %1. %2Type a folder to use instead.")
                             .arg(wanted, why.isEmpty() ? QString() : why + (why.endsWith(QLatin1Char('.')) ? QStringLiteral(" ") : QStringLiteral(". "))));
            return;
        }
        make(answer.value("path").toString(wanted));
    });
}
