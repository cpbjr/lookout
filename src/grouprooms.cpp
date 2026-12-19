// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "grouprooms.h"

#include <QDateTime>
#include <QJsonArray>
#include <QLocale>
#include <QUuid>
#include <algorithm>

#include "gatewayclient.h"
#include "sessions.h"
#include "transcript.h"

// ---- RoomListModel

QVariant RoomListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case NameRole: return row.name;
    case LineRole: return row.line;
    case TimeRole: return row.time;
    case FacesRole: return row.faces;
    case UnreadRole: return row.unread;
    case WorkingRole: return row.working;
    case CurrentRole: return row.current;
    }
    return {};
}

QHash<int, QByteArray> RoomListModel::roleNames() const {
    return {{KeyRole, "roomKey"}, {NameRole, "name"}, {LineRole, "line"}, {TimeRole, "time"}, {FacesRole, "faces"},
            {UnreadRole, "unread"}, {WorkingRole, "working"}, {CurrentRole, "current"}};
}

void RoomListModel::set(const QList<Row> &rows) {
    bool sameKeys = rows.size() == m_rows.size();
    for (int i = 0; sameKeys && i < rows.size(); ++i)
        sameKeys = rows.at(i).key == m_rows.at(i).key;
    if (sameKeys) {
        // Rows that only changed are told so, so a row under the pointer isn't redrawn from nothing.
        for (int i = 0; i < rows.size(); ++i) {
            const Row &a = rows.at(i), &b = m_rows.at(i);
            const bool same = a.name == b.name && a.line == b.line && a.time == b.time && a.faces == b.faces
                && a.unread == b.unread && a.working == b.working && a.current == b.current;
            m_rows[i] = a;
            if (!same)
                emit dataChanged(index(i), index(i));
        }
        return;
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit countChanged();
}

// ---- RoomMessageModel

QVariant RoomMessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case IdRole: return row.id;
    case KindRole: return row.kind;
    case NameRole: return row.name;
    case HeadRole: return row.head;
    case TextRole: return row.text;
    case TimeRole: return row.time;
    case UndeliveredRole: return row.undelivered;
    case FirstRole: return row.first;
    }
    return {};
}

QHash<int, QByteArray> RoomMessageModel::roleNames() const {
    return {{IdRole, "entryId"}, {KindRole, "kind"}, {NameRole, "name"}, {HeadRole, "head"}, {TextRole, "text"},
            {TimeRole, "time"}, {UndeliveredRole, "undelivered"}, {FirstRole, "first"}};
}

void RoomMessageModel::set(const QList<Row> &rows) {
    int kept = 0;
    while (kept < m_rows.size() && kept < rows.size() && m_rows.at(kept).id == rows.at(kept).id && !rows.at(kept).id.isEmpty())
        ++kept;
    if (kept < m_rows.size()) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
        emit countChanged();
        return;
    }
    for (int i = 0; i < kept; ++i) {
        const Row &a = rows.at(i), &b = m_rows.at(i);
        if (a.text != b.text || a.undelivered != b.undelivered || a.name != b.name || a.head != b.head || a.first != b.first) {
            m_rows[i] = a;
            emit dataChanged(index(i), index(i));
        }
    }
    if (kept < rows.size()) {
        beginInsertRows({}, kept, int(rows.size()) - 1);
        for (int i = kept; i < rows.size(); ++i)
            m_rows.append(rows.at(i));
        endInsertRows();
        emit countChanged();
    }
}

// ---- GroupRooms

GroupRooms::GroupRooms(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots) {
    m_poll.setInterval(2000);
    connect(&m_poll, &QTimer::timeout, this, &GroupRooms::tick);
    // A bot's name or head changes on every row and bubble it speaks in.
    connect(bots, &QAbstractItemModel::modelReset, this, &GroupRooms::botsChanged);
}

QString GroupRooms::words(const QJsonObject &error) {
    const QString message = error.value("message").toString();
    if (message == QLatin1String("invalid_params"))
        return tr("Hermes didn’t accept that.");
    if (message.isEmpty())
        return tr("Couldn’t reach Hermes.");
    return message;
}

QString GroupRooms::headOf(const QString &profile) const {
    if (const BotModel::Bot *bot = m_bots->find(profile))
        return Heads::source(bot->head);
    return Heads::source(Heads::defaultHead(profile));
}

QString GroupRooms::speakerName(const QString &profile, const QList<Groups::Member> &members) const {
    if (const BotModel::Bot *bot = m_bots->find(profile))
        return bot->name;
    for (const Groups::Member &member : members)
        if (member.profile == profile && !member.title.isEmpty())
            return member.title;
    return profile.isEmpty() ? tr("Hermes") : profile;
}

QString GroupRooms::nameOf(const QString &key) const {
    return m_rooms.contains(key) ? m_rooms.value(key).name : QString();
}

QString GroupRooms::openName() const { return nameOf(m_open); }

QStringList GroupRooms::openFaces() const {
    QStringList faces;
    for (const Groups::Member &member : m_rooms.value(m_open).members) {
        faces.append(headOf(member.profile));
        if (faces.size() == 3)
            break;
    }
    return faces;
}

QStringList GroupRooms::openMembers() const {
    QStringList names;
    const Groups::Room room = m_rooms.value(m_open);
    for (const Groups::Member &member : room.members)
        names.append(speakerName(member.profile, room.members));
    return names;
}

QString GroupRooms::openLine() const {
    if (m_open.isEmpty())
        return {};
    const Runtime runtime = m_runtime.value(m_open);
    const Groups::Room room = m_rooms.value(m_open);
    if (!runtime.pending.isEmpty())
        return tr("Waiting for your answer");
    if (runtime.running)
        return Groups::replying(runtime.turn.isEmpty() ? QStringList() : QStringList{speakerName(runtime.turn, room.members)});
    const QString joined = openMembers().join(QStringLiteral(", "));
    if (joined.isEmpty())
        return tr("No bots yet");
    return joined.size() > 32 ? Groups::bots(int(room.members.size())) : joined;
}

bool GroupRooms::running() const { return m_runtime.value(m_open).running; }

QVariantList GroupRooms::openPending() const {
    QVariantList out;
    const Runtime runtime = m_runtime.value(m_open);
    const Groups::Room room = m_rooms.value(m_open);
    for (const Groups::PendingAction &action : runtime.pending) {
        QString profile = action.memberId;
        for (const Groups::Member &member : room.members)
            if (member.id == action.memberId)
                profile = member.profile;
        out.append(QVariantMap{{"id", action.id()}, {"name", speakerName(profile, room.members)}, {"head", headOf(profile)},
                               {"command", action.command}, {"description", action.description},
                               {"approval", action.isApproval()},
                               {"canAllow", action.reviewable() && action.offers(QStringLiteral("once"))},
                               {"canDeny", action.isApproval() && !action.requestId.isEmpty() && action.offers(QStringLiteral("deny"))}});
    }
    return out;
}

void GroupRooms::reset() {
    ++m_generation;
    m_rooms.clear();
    m_runtime.clear();
    m_unsupported.clear();
    m_pendingCreates.clear();
    m_listedAt = 0;
    m_listing = false;
    if (m_creating) {
        m_creating = false;
        emit creatingChanged();
    }
    const bool wasOpen = !m_open.isEmpty();
    m_open.clear();
    m_poll.stop();
    m_messages.set({});
    redrawList();
    if (wasOpen)
        emit openChanged();
    emit stateChanged();
}

void GroupRooms::connectionReady() {
    m_unsupported.clear();
    refresh(true);
    updatePolling();
}

void GroupRooms::botsChanged() {
    redrawList();
    redrawOpen();
    emit openChanged();
}

void GroupRooms::refresh(bool force) {
    if (m_listing || m_client->status() != GatewayClient::Status::Connected)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!force && m_listedAt > 0 && now - m_listedAt < 60000)
        return;
    QStringList owners;
    for (const BotModel::Bot &bot : m_bots->bots())
        if (!m_unsupported.contains(bot.profile))
            owners.append(bot.profile);
    if (owners.isEmpty())
        return;
    m_listedAt = now;
    m_listing = true;
    list(owners, m_generation);
}

void GroupRooms::list(const QStringList &owners, int generation) {
    // One profile at a time, as HQ asks: a room belongs to the profile that made it.
    struct Listing {
        QStringList owners;
        QHash<QString, QList<Groups::Room>> found;
        qint64 started = QDateTime::currentMSecsSinceEpoch();
    };
    auto state = std::make_shared<Listing>();
    state->owners = owners;
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [this, state, next, generation](int at) {
        if (generation != m_generation)
            return;
        if (at == state->owners.size()) {
            m_listing = false;
            for (auto it = state->found.cbegin(); it != state->found.cend(); ++it) {
                QSet<QString> keys;
                for (const Groups::Room &room : it.value())
                    keys.insert(room.key());
                // A room its owner no longer lists is gone.
                for (const QString &key : m_rooms.keys())
                    if (m_rooms.value(key).owner == it.key() && !keys.contains(key)) {
                        m_rooms.remove(key);
                        m_runtime.remove(key);
                        if (key == m_open)
                            close();
                    }
                for (const Groups::Room &room : it.value())
                    upsert(room);
            }
            redrawList();
            return;
        }
        const QString owner = state->owners.at(at);
        m_client->call(QStringLiteral("groups.list"), QJsonObject{{"profile", owner}, {"limit", 100}},
                       [this, state, next, at, owner, generation](const QJsonValue &result, const QJsonObject &error) {
                           if (generation != m_generation)
                               return;
                           const int code = error.value("code").toInt();
                           if (code == -32601 || code == -32602)
                               m_unsupported.insert(owner); // an older Hermes: no gateway rooms there
                           else if (error.isEmpty()) {
                               QList<Groups::Room> rooms;
                               for (const QJsonValue &value : result.toObject().value("rooms").toArray())
                                   if (auto room = Groups::roomFromJson(value, owner))
                                       rooms.append(*room);
                               state->found.insert(owner, rooms);
                           }
                           (*next)(at + 1);
                       });
    };
    (*next)(0);
}

void GroupRooms::upsert(const Groups::Room &fresh) {
    const QString key = fresh.key();
    if (!m_rooms.contains(key)) {
        m_rooms.insert(key, fresh);
        m_runtime.insert(key, {});
        if (fresh.latest > 0)
            pull(key);
        return;
    }
    Groups::Room &room = m_rooms[key];
    room.name = fresh.name;
    room.members = fresh.members;
    room.revision = fresh.revision;
    room.latest = std::max(room.latest, fresh.latest);
    if (room.latest > room.cursor)
        pull(key);
    if (key == m_open)
        emit openChanged();
}

void GroupRooms::pull(const QString &key) {
    if (!m_rooms.contains(key) || m_runtime.value(key).reading)
        return;
    m_runtime[key].reading = true;
    const Groups::Room room = m_rooms.value(key);
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.log"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId}, {"since_seq", room.cursor}, {"limit", 200}},
                   [this, key, generation](const QJsonValue &value, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       Runtime &runtime = m_runtime[key];
                       runtime.reading = false;
                       Groups::Room &room = m_rooms[key];
                       if (!error.isEmpty()) {
                           const QString message = error.value("message").toString();
                           if (message.contains(QLatin1String("ahead of the hosted room log"))) {
                               // The gateway's log restarted: read it again from the start.
                               room.cursor = 0;
                               room.log.clear();
                               pull(key);
                           } else if (message == QLatin1String("not_found") || message.contains(QLatin1String("not found"))) {
                               m_rooms.remove(key);
                               m_runtime.remove(key);
                               if (key == m_open)
                                   close();
                               redrawList();
                           }
                           return;
                       }
                       const QJsonObject result = value.toObject();
                       const int epoch = result.value("authority").toObject().value("epoch").toInt(-1);
                       if (room.epoch >= 0 && epoch >= 0 && epoch != room.epoch && room.cursor > 0) {
                           room.cursor = 0;
                           room.log.clear();
                           room.epoch = epoch;
                           pull(key);
                           return;
                       }
                       if (epoch >= 0)
                           room.epoch = epoch;
                       const Groups::Applied applied = Groups::read(result.value("events").toArray(), room.members);
                       if (applied.disbanded) {
                           m_rooms.remove(key);
                           m_runtime.remove(key);
                           if (key == m_open)
                               close();
                           redrawList();
                           return;
                       }
                       const bool first = !runtime.readOnce;
                       runtime.readOnce = true;
                       QSet<QString> before;
                       for (const Groups::Message &message : room.log)
                           before.insert(message.id);
                       room.log = Groups::merge(room.log, applied.entries);
                       if (!applied.renamed.isEmpty())
                           room.name = applied.renamed;
                       if (applied.settled || applied.stopped) {
                           runtime.running = false;
                           runtime.turn.clear();
                       }
                       if (!applied.pausedAt.isEmpty())
                           runtime.pausedAt = applied.pausedAt;
                       else if (applied.unpaused)
                           runtime.pausedAt.clear();
                       if (applied.context)
                           runtime.context = *applied.context;
                       const int cursor = result.value("cursor").toInt(room.cursor);
                       const bool more = result.value("has_more").toBool() && cursor > room.cursor;
                       room.cursor = std::max(cursor, room.cursor);
                       room.latest = std::max(result.value("latest_seq").toInt(cursor), room.latest);
                       QList<Groups::Message> arrived;
                       for (const Groups::Message &message : room.log)
                           if (message.kind == QLatin1String("member") && !before.contains(message.id))
                               arrived.append(message);
                       // News from a room that isn't on screen: its mark and alert (never for the first read).
                       if (!first && !arrived.isEmpty() && key != m_open) {
                           runtime.unread = true;
                           for (const Groups::Message &message : arrived)
                               emit replied(room.name, speakerName(message.name, room.members), message.text);
                       }
                       redrawList();
                       if (key == m_open) {
                           redrawOpen();
                           emit openChanged();
                           emit stateChanged();
                       }
                       if (more)
                           pull(key);
                   });
}

void GroupRooms::readState(const QString &key) {
    if (!m_rooms.contains(key))
        return;
    const Groups::Room room = m_rooms.value(key);
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.state"), QJsonObject{{"profile", room.owner}, {"room_id", room.roomId}},
                   [this, key, generation](const QJsonValue &value, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key) || !error.isEmpty())
                           return;
                       const QJsonObject result = value.toObject();
                       const QJsonObject driver = result.value("driver_status").toObject();
                       const QJsonArray activity = driver.value("member_activity").toArray();
                       const bool working = driver.value("working").toBool() || !activity.isEmpty();
                       QJsonObject busy;
                       for (const QJsonValue &item : activity) {
                           const QString status = item.toObject().value("status").toString(QStringLiteral("running"));
                           if (status == QLatin1String("running") || status == QLatin1String("queued") || status == QLatin1String("waiting")) {
                               busy = item.toObject();
                               break;
                           }
                       }
                       if (busy.isEmpty() && !activity.isEmpty())
                           busy = activity.first().toObject();
                       Runtime &runtime = m_runtime[key];
                       runtime.running = working;
                       runtime.turn.clear();
                       runtime.pending.clear();
                       for (const QJsonValue &item : driver.value("pending_actions").toArray())
                           if (auto action = Groups::pendingFromJson(item))
                               runtime.pending.append(*action);
                       if (working) {
                           runtime.pausedAt.clear();
                       } else {
                           QString paused = driver.value("paused_discussion").toObject().value("discussion_event_id").toString().trimmed();
                           if (paused.isEmpty())
                               paused = driver.value("bounded_discussion_event_id").toString().trimmed();
                           if (!paused.isEmpty())
                               runtime.pausedAt = paused;
                       }
                       if (auto context = Groups::contextFromJson(result.value("context")))
                           runtime.context = *context;
                       if (working) {
                           const QString id = busy.value("member_id").toString();
                           for (const Groups::Member &member : m_rooms.value(key).members)
                               if (member.id == id)
                                   runtime.turn = member.profile;
                       }
                       if (auto fresh = Groups::roomFromJson(result.value("room"), m_rooms.value(key).owner))
                           upsert(*fresh);
                       redrawList();
                       if (key == m_open) {
                           emit stateChanged();
                           emit openChanged();
                       }
                       updatePolling();
                   });
}

void GroupRooms::changed(const QJsonObject &payload) {
    const QJsonArray ids = payload.value("room_ids").toArray();
    if (!ids.isEmpty()) {
        QSet<QString> wanted;
        for (const QJsonValue &id : ids)
            wanted.insert(id.toString());
        // Rooms this computer doesn't hold are left alone (that would mean asking every bot for its list).
        for (auto it = m_rooms.cbegin(); it != m_rooms.cend(); ++it)
            if (wanted.contains(it.value().roomId)) {
                pull(it.key());
                if (it.key() == m_open || m_runtime.value(it.key()).running)
                    readState(it.key());
            }
        return;
    }
    if (!m_open.isEmpty()) {
        pull(m_open);
        readState(m_open);
    }
    refresh(false);
}

void GroupRooms::tick() {
    QSet<QString> watched;
    if (!m_open.isEmpty())
        watched.insert(m_open);
    for (auto it = m_runtime.cbegin(); it != m_runtime.cend(); ++it)
        if (it.value().running)
            watched.insert(it.key());
    for (const QString &key : std::as_const(watched)) {
        readState(key);
        pull(key);
    }
    updatePolling();
}

void GroupRooms::updatePolling() {
    bool busy = !m_open.isEmpty();
    for (auto it = m_runtime.cbegin(); !busy && it != m_runtime.cend(); ++it)
        busy = it.value().running;
    if (busy && !m_poll.isActive())
        m_poll.start();
    else if (!busy)
        m_poll.stop();
}

void GroupRooms::redrawList() {
    QList<RoomListModel::Row> rows;
    const QDateTime now = QDateTime::currentDateTime();
    for (auto it = m_rooms.cbegin(); it != m_rooms.cend(); ++it) {
        const Groups::Room &room = it.value();
        const Runtime runtime = m_runtime.value(it.key());
        RoomListModel::Row row;
        row.key = it.key();
        row.name = room.name;
        row.unread = runtime.unread;
        row.working = runtime.running;
        row.current = it.key() == m_open;
        for (const Groups::Member &member : room.members) {
            row.faces.append(headOf(member.profile));
            if (row.faces.size() == 3)
                break;
        }
        if (!runtime.pending.isEmpty())
            row.line = tr("Waiting for your answer");
        else if (runtime.running)
            row.line = Groups::replying(runtime.turn.isEmpty() ? QStringList() : QStringList{speakerName(runtime.turn, room.members)});
        else if (!room.log.isEmpty())
            row.line = Groups::preview(room.log.last(), speakerName(room.log.last().name, room.members));
        else
            row.line = Groups::bots(int(room.members.size()));
        row.lastAt = room.log.isEmpty() ? 0 : room.log.last().at;
        row.time = row.lastAt > 0 ? Sessions::timeLabel(row.lastAt / 1000, now) : QString();
        rows.append(row);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const RoomListModel::Row &a, const RoomListModel::Row &b) {
        if (a.lastAt != b.lastAt)
            return a.lastAt > b.lastAt;
        return a.name.localeAwareCompare(b.name) < 0;
    });
    m_list.set(rows);
}

void GroupRooms::redrawOpen() {
    QList<RoomMessageModel::Row> rows;
    if (m_rooms.contains(m_open)) {
        const Groups::Room &room = m_rooms[m_open];
        const Runtime runtime = m_runtime.value(m_open);
        QString last;
        for (const Groups::Message &message : room.log) {
            RoomMessageModel::Row row;
            row.id = message.id;
            row.kind = message.kind;
            if (message.kind == QLatin1String("member")) {
                row.name = speakerName(message.name, room.members);
                row.head = headOf(message.name);
                row.text = Transcript::prepareMarkdown(message.text);
            } else {
                row.name = message.kind == QLatin1String("scheduled") ? tr("Scheduled") : tr("You");
                row.text = message.text;
            }
            row.time = QLocale().toString(QDateTime::fromMSecsSinceEpoch(qint64(message.at)).time(), QLocale::ShortFormat);
            row.undelivered = runtime.undelivered.value(message.id);
            const QString who = message.kind + QLatin1Char(':') + message.name;
            row.first = who != last;
            last = who;
            rows.append(row);
        }
    }
    m_messages.set(rows);
}

void GroupRooms::open(const QString &key) {
    if (!m_rooms.contains(key))
        return;
    m_open = key;
    m_runtime[key].unread = false;
    m_messages.set({});
    redrawOpen();
    redrawList();
    emit openChanged();
    emit stateChanged();
    pull(key);
    readState(key);
    updatePolling();
}

void GroupRooms::close() {
    if (m_open.isEmpty())
        return;
    m_open.clear();
    m_messages.set({});
    redrawList();
    updatePolling();
    emit openChanged();
    emit stateChanged();
}

void GroupRooms::setUnread(const QString &key, bool unread) {
    if (!m_runtime.contains(key) || key == m_open)
        return;
    m_runtime[key].unread = unread;
    redrawList();
}

bool GroupRooms::send(const QString &raw) {
    const QString text = raw.trimmed();
    if (m_open.isEmpty() || text.isEmpty())
        return false;
    if (text.startsWith(QLatin1Char('/'))) {
        emit failed(tr("Slash commands don’t work in a group chat."));
        return false;
    }
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    Groups::Message message;
    message.id = id;
    message.at = double(QDateTime::currentMSecsSinceEpoch());
    message.kind = QStringLiteral("user");
    message.text = text;
    message.thread = id;
    m_rooms[m_open].log.append(message);
    redrawOpen();
    redrawList();
    deliver(m_open, id, text, id);
    return true;
}

void GroupRooms::deliver(const QString &key, const QString &id, const QString &text, const QString &thread) {
    const Groups::Room room = m_rooms.value(key);
    m_runtime[key].running = true;
    m_runtime[key].undelivered.remove(id);
    emit stateChanged();
    updatePolling();
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.send"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId}, {"event_id", id},
                               {"payload", QJsonObject{{"text", text}, {"thread_id", thread}}}},
                   [this, key, id, generation](const QJsonValue &result, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       QString reason;
                       if (!error.isEmpty())
                           reason = words(error);
                       else if (result.toObject().value("accepted").toBool(true) == false)
                           reason = tr("Hermes didn’t take the message.");
                       if (!reason.isEmpty()) {
                           m_runtime[key].undelivered.insert(id, reason);
                           m_runtime[key].running = false;
                       }
                       redrawList();
                       if (key == m_open) {
                           redrawOpen();
                           emit stateChanged();
                       }
                       readState(key);
                       pull(key);
                   });
}

void GroupRooms::retry(const QString &id) {
    if (!m_rooms.contains(m_open) || !m_runtime.value(m_open).undelivered.contains(id))
        return;
    for (const Groups::Message &message : m_rooms.value(m_open).log)
        if (message.id == id) {
            deliver(m_open, id, message.text, message.thread.isEmpty() ? id : message.thread);
            redrawOpen();
            return;
        }
}

void GroupRooms::discard(const QString &id) {
    if (!m_rooms.contains(m_open) || !m_runtime.value(m_open).undelivered.contains(id))
        return;
    QList<Groups::Message> &log = m_rooms[m_open].log;
    log.erase(std::remove_if(log.begin(), log.end(), [&](const Groups::Message &m) { return m.id == id; }), log.end());
    m_runtime[m_open].undelivered.remove(id);
    redrawOpen();
    redrawList();
}

void GroupRooms::stop() {
    if (!m_rooms.contains(m_open))
        return;
    const QString key = m_open;
    const Groups::Room room = m_rooms.value(key);
    m_runtime[key].running = false;
    m_runtime[key].turn.clear();
    emit stateChanged();
    redrawList();
    m_client->call(QStringLiteral("groups.stop"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId},
                               {"cancel_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}},
                   [this, key](const QJsonValue &, const QJsonObject &error) {
                       if (!error.isEmpty())
                           emit failed(tr("Couldn’t stop %1: %2").arg(nameOf(key), words(error)));
                       pull(key);
                   });
}

void GroupRooms::rename(const QString &key, const QString &raw) {
    const QString name = raw.trimmed().left(64);
    if (!m_rooms.contains(key) || name.isEmpty() || name == m_rooms.value(key).name)
        return;
    const Groups::Room room = m_rooms.value(key);
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.rename"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId},
                               {"event_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"name", name}},
                   [this, key, name, generation](const QJsonValue &result, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       if (!error.isEmpty()) {
                           emit failed(tr("Couldn’t rename %1: %2").arg(nameOf(key), words(error)));
                           return;
                       }
                       m_rooms[key].name = result.toObject().value("room").toObject().value("name").toString(name);
                       redrawList();
                       if (key == m_open)
                           emit openChanged();
                   });
}

void GroupRooms::remove(const QString &key) {
    if (!m_rooms.contains(key))
        return;
    const Groups::Room room = m_rooms.value(key);
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.disband"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId},
                               {"cancel_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}},
                   [this, key, generation](const QJsonValue &, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       if (!error.isEmpty() && error.value("message").toString() != QLatin1String("not_found")) {
                           emit failed(tr("Couldn’t delete %1: %2").arg(nameOf(key), words(error)));
                           return;
                       }
                       m_rooms.remove(key);
                       m_runtime.remove(key);
                       if (key == m_open)
                           close();
                       redrawList();
                   });
}

void GroupRooms::create(const QString &rawName, const QStringList &profiles) {
    if (m_creating)
        return;
    QString owner;
    for (const BotModel::Bot &bot : m_bots->bots())
        if (bot.profile == QLatin1String("default"))
            owner = bot.profile;
    if (owner.isEmpty() && !m_bots->bots().isEmpty())
        owner = m_bots->bots().first().profile;
    const QString name = rawName.trimmed().left(64);
    const auto roster = Groups::roster(profiles);
    if (owner.isEmpty() || name.isEmpty() || !roster) {
        emit failed(tr("A group chat needs a name and 2 to 6 bots."));
        return;
    }
    m_creating = true;
    emit creatingChanged();
    const int generation = m_generation;
    auto finish = [this](const QString &words) {
        m_creating = false;
        emit creatingChanged();
        if (!words.isEmpty())
            emit failed(words);
    };
    m_client->call(QStringLiteral("groups.capabilities"), QJsonObject{{"profile", owner}},
                   [this, owner, name, profiles, roster, generation, finish](const QJsonValue &caps, const QJsonObject &error) {
                       if (generation != m_generation)
                           return;
                       if (!error.isEmpty()) {
                           const int code = error.value("code").toInt();
                           finish(code == -32601 || code == -32602
                                      ? tr("This gateway’s Hermes can’t run group chats. Update Hermes to make one.")
                                      : words(error));
                           return;
                       }
                       if (!Groups::canHost(caps.toObject(), profiles)) {
                           finish(tr("Hermes can’t run this group chat on this gateway right now."));
                           return;
                       }
                       // A create whose answer was lost asks for the same room id again, so it isn't made twice.
                       const QString intent = name + QLatin1Char('\n') + profiles.join(QLatin1Char(','));
                       const QString roomId = m_pendingCreates.value(intent, Groups::newRoomId());
                       m_pendingCreates.insert(intent, roomId);
                       m_client->call(QStringLiteral("groups.create"),
                                      QJsonObject{{"profile", owner}, {"room_id", roomId}, {"name", name}, {"members", *roster}},
                                      [this, owner, intent, generation, finish](const QJsonValue &value, const QJsonObject &error) {
                                          if (generation != m_generation)
                                              return;
                                          const int code = error.value("code").toInt();
                                          const bool unanswered = code == -1; // the socket closed first: the room may exist
                                          if (!unanswered)
                                              m_pendingCreates.remove(intent);
                                          if (!error.isEmpty()) {
                                              finish(tr("Couldn’t make the group chat: %1").arg(words(error)));
                                              return;
                                          }
                                          const auto room = Groups::roomFromJson(value.toObject().value("room"), owner);
                                          if (!room) {
                                              finish(tr("Hermes made the group chat, but its answer couldn’t be read. It will show in your list shortly."));
                                              refresh(true);
                                              return;
                                          }
                                          upsert(*room);
                                          finish({});
                                          redrawList();
                                          emit created(room->key());
                                          open(room->key());
                                      });
                   });
}

void GroupRooms::approve(const QString &id, bool allow) {
    if (!m_rooms.contains(m_open))
        return;
    const QString key = m_open;
    const Groups::Room room = m_rooms.value(key);
    const QList<Groups::PendingAction> pending = m_runtime.value(key).pending;
    const auto found = std::find_if(pending.begin(), pending.end(), [&](const Groups::PendingAction &a) { return a.id() == id; });
    if (found == pending.end())
        return;
    const Groups::PendingAction action = *found;
    // Allow Once only for what you could read; a room never takes "for this session" or "always".
    if (allow ? !(action.reviewable() && action.offers(QStringLiteral("once")))
              : !(action.isApproval() && !action.requestId.isEmpty() && action.offers(QStringLiteral("deny")))) {
        emit failed(tr("This group chat approval is no longer available."));
        return;
    }
    m_runtime[key].pending.removeIf([&](const Groups::PendingAction &a) { return a.id() == id; });
    emit stateChanged();
    redrawList();
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.approve"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId}, {"member_id", action.memberId},
                               {"task_id", action.taskId}, {"execution_generation", action.generation},
                               {"choice", allow ? "once" : "deny"}, {"request_id", action.requestId}},
                   [this, key, generation](const QJsonValue &, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       if (!error.isEmpty())
                           emit failed(tr("Couldn’t answer the approval: %1").arg(words(error)));
                       readState(key);
                       pull(key);
                   });
}

void GroupRooms::continueRound() {
    if (!m_rooms.contains(m_open) || m_runtime.value(m_open).pausedAt.isEmpty())
        return;
    const QString key = m_open;
    const Groups::Room room = m_rooms.value(key);
    const QString discussion = m_runtime.value(key).pausedAt;
    m_runtime[key].pausedAt.clear();
    m_runtime[key].running = true;
    emit stateChanged();
    redrawList();
    updatePolling();
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.continue"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId}, {"discussion_event_id", discussion}},
                   [this, key, discussion, generation](const QJsonValue &, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       if (!error.isEmpty()) {
                           m_runtime[key].pausedAt = discussion;
                           m_runtime[key].running = false;
                           emit failed(tr("Couldn’t continue %1: %2").arg(nameOf(key), words(error)));
                           if (key == m_open)
                               emit stateChanged();
                           redrawList();
                       }
                       readState(key);
                       pull(key);
                   });
}

bool GroupRooms::setContext(const QString &rawPurpose, const QString &rawNotes) {
    if (!m_rooms.contains(m_open))
        return false;
    const QString notes = rawNotes.trimmed();
    if (notes.toUtf8().size() > Groups::Context::MaxNotesBytes) {
        emit failed(tr("Shared notes can be at most %1 bytes.").arg(Groups::Context::MaxNotesBytes));
        return false;
    }
    const QString purpose = Groups::normalizePurpose(rawPurpose);
    const QString key = m_open;
    const Groups::Room room = m_rooms.value(key);
    Groups::Context before = m_runtime.value(key).context;
    m_runtime[key].context.purpose = purpose;
    m_runtime[key].context.notes = notes;
    emit openChanged();
    const int generation = m_generation;
    m_client->call(QStringLiteral("groups.context"),
                   QJsonObject{{"profile", room.owner}, {"room_id", room.roomId},
                               {"event_id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                               {"purpose", purpose}, {"notes", notes}},
                   [this, key, before, generation](const QJsonValue &value, const QJsonObject &error) {
                       if (generation != m_generation || !m_rooms.contains(key))
                           return;
                       if (!error.isEmpty()) {
                           m_runtime[key].context = before;
                           emit failed(tr("Couldn’t save the group chat’s notes: %1").arg(words(error)));
                       } else if (auto saved = Groups::contextFromJson(value.toObject().value("context"))) {
                           m_runtime[key].context = *saved;
                       }
                       if (key == m_open)
                           emit openChanged();
                   });
    return true;
}
