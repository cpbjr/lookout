// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "kanbanpage.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>

#include "attachments.h"

#include "gatewayclient.h"
#include "sessions.h"

// ---- KanbanChipModel

QVariant KanbanChipModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case StatusRole: return row.status;
    case LabelRole: return row.label;
    case CountRole: return row.count;
    case SelectedRole: return row.selected;
    }
    return {};
}

QHash<int, QByteArray> KanbanChipModel::roleNames() const {
    return {{StatusRole, "status"}, {LabelRole, "label"}, {CountRole, "taskCount"}, {SelectedRole, "selected"}};
}

void KanbanChipModel::set(const QList<Row> &rows) {
    bool same = rows.size() == m_rows.size();
    for (int i = 0; same && i < rows.size(); ++i)
        same = rows.at(i).status == m_rows.at(i).status;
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

// ---- KanbanTaskModel

QVariant KanbanTaskModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case IdRole: return row.id;
    case TitleRole: return row.title;
    case HeadRole: return row.head;
    case BitsRole: return row.bits;
    case SpokenRole: return row.spoken;
    case HeadingRole: return row.heading;
    case FirstRole: return row.first;
    }
    return {};
}

QHash<int, QByteArray> KanbanTaskModel::roleNames() const {
    return {{IdRole, "taskId"}, {TitleRole, "title"}, {HeadRole, "head"}, {BitsRole, "bits"},
            {SpokenRole, "spoken"}, {HeadingRole, "heading"}, {FirstRole, "first"}};
}

void KanbanTaskModel::set(const QList<Row> &rows) {
    bool same = rows.size() == m_rows.size();
    for (int i = 0; same && i < rows.size(); ++i)
        same = rows.at(i).id == m_rows.at(i).id;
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

// ---- KanbanPage

KanbanPage::KanbanPage(GatewayClient *client, BotModel *bots, QObject *parent)
    : QObject(parent), m_client(client), m_bots(bots), m_now([] { return QDateTime::currentDateTime(); }),
      m_zone(QTimeZone::systemTimeZone()) {
    m_poll.setInterval(30000);
    connect(&m_poll, &QTimer::timeout, this, &KanbanPage::refresh);
    // A write wakes the dispatcher, once for a burst of them.
    m_nudge.setSingleShot(true);
    m_nudge.setInterval(400);
    connect(&m_nudge, &QTimer::timeout, this, [this] {
        m_client->post(path(QStringLiteral("dispatch")), boardQuery(m_board), {}, [](int, const QByteArray &) {});
    });
    m_detailPoll.setInterval(30000);
    connect(&m_detailPoll, &QTimer::timeout, this, &KanbanPage::loadDetail);
    // Only to know there is a log, with the task; often while its tab shows.
    connect(&m_detailPoll, &QTimer::timeout, this, &KanbanPage::loadLog);
    connect(&m_logPoll, &QTimer::timeout, this, &KanbanPage::loadLog);
    m_undoTimer.setSingleShot(true);
    m_undoTimer.setInterval(8000);
    connect(&m_undoTimer, &QTimer::timeout, this, [this] {
        m_undo.clear();
        emit undoChanged();
    });
}

void KanbanPage::setClock(std::function<QDateTime()> now, const QTimeZone &zone) {
    m_now = std::move(now);
    m_zone = zone;
    redraw();
}

QString KanbanPage::reason(int status, const QByteArray &body) {
    if (status == 0)
        return tr("Can’t reach your gateway.");
    const QJsonValue detail = QJsonDocument::fromJson(body).object().value("detail");
    if (detail.isString() && !detail.toString().isEmpty())
        return detail.toString();
    if (detail.isObject() && detail.toObject().value("message").isString())
        return detail.toObject().value("message").toString();
    return tr("The gateway couldn’t do that.");
}

QString KanbanPage::path(const QString &rest) const { return QStringLiteral("/api/plugins/kanban/") + rest; }

QUrlQuery KanbanPage::boardQuery(const QString &board) const {
    QUrlQuery query;
    if (!board.isEmpty())
        query.addQueryItem(QStringLiteral("board"), board);
    return query;
}

QString KanbanPage::botName(const QString &profile) const {
    if (profile.isEmpty())
        return tr("No One");
    if (const BotModel::Bot *bot = m_bots->find(profile))
        return bot->name;
    if (profile == u"default")
        return QStringLiteral("Hermes");
    return profile.at(0).toUpper() + profile.mid(1);
}

QString KanbanPage::headOf(const QString &profile) const {
    if (profile.isEmpty())
        return {};
    if (const BotModel::Bot *bot = m_bots->find(profile))
        return Heads::source(bot->head);
    return Heads::source(Heads::defaultHead(profile));
}

void KanbanPage::setSearch(const QString &search) {
    if (search == m_search)
        return;
    m_search = search;
    redraw();
    emit stateChanged();
}

void KanbanPage::show() {
    if (!m_shown) {
        m_shown = true;
        m_poll.start();
        emit shownChanged();
    }
    refresh();
}

void KanbanPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_poll.stop();
    closeTask();
    emit shownChanged();
}

void KanbanPage::connectionReady() {
    // §4.2: the boards route answering says the plugin is there; 404 or 403 says it isn't.
    loadBoards();
    if (m_shown)
        refresh();
}

void KanbanPage::reset() {
    ++m_generation;
    ++m_reads;
    m_snapshot = {};
    m_boardList = {};
    m_profiles.clear();
    m_defaultAssignee.clear();
    m_resolvedDefault.clear();
    m_board.clear();
    m_picks.clear();
    m_status.clear();
    m_error.clear();
    m_loaded = false;
    m_loading = false;
    m_profilesAt = 0;
    m_undo.clear();
    m_nudge.stop();
    closeTask();
    if (m_available) {
        m_available = false;
        emit availableChanged();
    }
    redraw();
    emit stateChanged();
    emit undoChanged();
}

void KanbanPage::loadBoards() {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    const int generation = m_generation;
    const int read = ++m_boardsReads;
    m_client->get(path(QStringLiteral("boards")), {}, [this, generation, read](int status, const QByteArray &body) {
        // A slower read issued before this one (or before a rename or a delete) never repaints over it.
        if (generation != m_generation || read != m_boardsReads)
            return;
        if (status == 404 || status == 403) {
            if (m_available) {
                m_available = false;
                emit availableChanged();
            }
            return;
        }
        if (status < 200 || status >= 300)
            return; // a transport failure keeps the last decision
        m_boardList = Kanban::boardsFromJson(QJsonDocument::fromJson(body).object());
        if (!m_available) {
            m_available = true;
            emit availableChanged();
        }
        emit stateChanged();
    });
}

void KanbanPage::loadProfiles() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_profilesAt && now - m_profilesAt < 60000)
        return;
    m_profilesAt = now;
    const int generation = m_generation;
    m_client->get(path(QStringLiteral("profiles")), {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || status != 200)
            return;
        m_profiles.clear();
        for (const QJsonValue &p : QJsonDocument::fromJson(body).object().value("profiles").toArray()) {
            const QString name = p.toObject().value("name").toString();
            if (!name.isEmpty())
                m_profiles.append({name, p.toObject().value("is_default").toBool()});
        }
        emit stateChanged();
    });
    m_client->get(path(QStringLiteral("orchestration")), {}, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || status != 200)
            return;
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        m_defaultAssignee = o.value("default_assignee").toString().trimmed();
        m_resolvedDefault = o.value("resolved_default_assignee").toString().trimmed();
        redraw();
        emit stateChanged();
    });
}

void KanbanPage::refresh() {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    loadProfiles();
    loadBoards();
    m_loading = true;
    emit stateChanged();
    const int generation = m_generation;
    const int read = ++m_reads;
    const QString board = m_board;
    m_client->get(path(QStringLiteral("board")), boardQuery(board), [this, generation, read, board](int status, const QByteArray &body) {
        if (generation != m_generation || read != m_reads || board != m_board)
            return;
        m_loading = false;
        if (status != 200) {
            // With a board on screen it stays; with none, the reason shows with Try Again.
            m_error = m_loaded ? QString() : reason(status, body);
            if (m_loaded && m_shown)
                emit notice(Diagnostics::failed(tr("Couldn’t refresh. Showing what was saved.")));
            emit stateChanged();
            return;
        }
        m_error.clear();
        m_loaded = true;
        m_snapshot = Kanban::boardFromJson(QJsonDocument::fromJson(body).object());
        redraw();
        emit stateChanged();
    });
}

void KanbanPage::redraw() {
    const Kanban::Board shown = Kanban::filter(m_snapshot, m_search);
    QStringList names;
    for (const Kanban::Column &column : shown.columns)
        names << column.name;
    const QStringList order = Kanban::chipOrder(names);
    QString pick = m_picks.value(m_board);
    if (!pick.isEmpty() && (!order.contains(pick) || (!m_search.trimmed().isEmpty() && shown.count(pick) == 0))) {
        m_picks.remove(m_board);
        pick.clear();
    }
    m_status = pick.isEmpty() ? Kanban::defaultStatus(order, shown) : pick;
    QList<KanbanChipModel::Row> chips;
    for (const QString &status : order)
        chips.append({status, Kanban::label(status), shown.count(status), status == m_status});
    m_chips.set(chips);

    const QDateTime now = m_now();
    QList<KanbanTaskModel::Row> rows;
    for (const Kanban::Column &column : shown.columns) {
        if (column.name != m_status)
            continue;
        QString last;
        for (const Kanban::Task &task : column.tasks) {
            KanbanTaskModel::Row row;
            row.id = task.id;
            row.title = task.title;
            row.head = headOf(Kanban::runner(task, fallback()));
            QStringList spoken;
            for (const Kanban::Bit &bit : Kanban::bits(task, fallback(), [this](const QString &p) { return botName(p); }, now)) {
                row.bits.append(QVariantMap{{"text", bit.text}, {"alert", bit.alert}});
                spoken << bit.text;
            }
            row.spoken = task.title + QStringLiteral(". ") + spoken.join(QStringLiteral(", "));
            row.heading = m_status == u"done"
                              ? Kanban::doneGroup(task.completedAt > 0 ? task.completedAt : task.createdAt, now, m_zone)
                              : Kanban::groupHeading(int(column.tasks.size()), m_status);
            row.first = rows.isEmpty() || row.heading != last;
            last = row.heading;
            rows.append(row);
        }
    }
    m_tasks.set(rows);
}

QString KanbanPage::heading() const {
    const Kanban::Board shown = Kanban::filter(m_snapshot, m_search);
    return Kanban::groupHeading(shown.count(m_status), m_status);
}

QString KanbanPage::boardTitle() const {
    const QString slug = m_board.isEmpty() ? m_boardList.current : m_board;
    for (const Kanban::BoardMeta &meta : m_boardList.boards)
        if (meta.slug == slug)
            return Kanban::boardTitle(meta.slug, meta.name);
    return Kanban::boardTitle(slug, {});
}

QVariantList KanbanPage::boards() const {
    QVariantList out;
    const QString shown = m_board.isEmpty() ? m_boardList.current : m_board;
    for (const Kanban::BoardMeta &meta : m_boardList.boards)
        out.append(QVariantMap{{"slug", meta.slug},
                               {"title", Kanban::boardTitle(meta.slug, meta.name)},
                               {"subtitle", tr("%n tasks", nullptr, meta.total)},
                               {"selected", meta.slug == shown}});
    return out;
}

QVariantList KanbanPage::profiles() const {
    QVariantList out;
    QStringList names;
    for (const Profile &p : m_profiles)
        names << p.name;
    if (names.isEmpty())
        for (const BotModel::Bot &bot : m_bots->bots())
            names << bot.profile;
    for (const QString &name : std::as_const(names))
        out.append(QVariantMap{{"profile", name}, {"name", botName(name)}, {"head", headOf(name)}});
    return out;
}

void KanbanPage::pickBoard(const QString &slug) {
    // Picking the server's current board stores "".
    const QString board = slug == m_boardList.current ? QString() : slug;
    m_search.clear();
    if (board == m_board) {
        emit stateChanged();
        return;
    }
    m_board = board;
    m_snapshot = {};
    m_loaded = false;
    redraw();
    emit stateChanged();
    refresh();
}

void KanbanPage::pickStatus(const QString &status) {
    m_picks[m_board] = status;
    redraw();
    emit stateChanged();
}

QString KanbanPage::titleOf(const QString &id) const {
    const Kanban::Task *task = m_snapshot.task(id);
    return task ? task->title : QString();
}

QVariantMap KanbanPage::menuFor(const QString &id) const {
    const Kanban::Task *task = m_snapshot.task(id);
    if (!task)
        return {};
    QStringList names;
    for (const Kanban::Column &column : m_snapshot.columns)
        names << column.name;
    QVariantList targets;
    for (const QString &status : Kanban::moveTargets(Kanban::chipOrder(names), task->status))
        targets.append(QVariantMap{{"status", status}, {"label", Kanban::label(status)}});
    QVariant quick;
    if (const auto q = Kanban::quickMove(task->status); q && !Kanban::locked(q->to))
        quick = QVariantMap{{"to", q->to}, {"label", q->label}};
    return {{"id", task->id},         {"title", task->title}, {"status", task->status}, {"assignee", task->assignee},
            {"quick", quick},         {"targets", targets},   {"done", task->status == u"done"}};
}

QString KanbanPage::newTaskStart() const {
    return m_status == u"ready" ? QStringLiteral("ready") : QStringLiteral("triage");
}

void KanbanPage::nudge() { m_nudge.start(); }

void KanbanPage::write(const QString &id, const Kanban::Board &after, const QByteArray &verb, const QString &rest,
                       const QJsonObject &body, const QString &failTitle, std::function<void()> done) {
    const Kanban::Board before = m_snapshot;
    ++m_reads; // a read already in flight would show the board from before this write
    m_snapshot = after;
    redraw();
    emit stateChanged();
    const int generation = m_generation;
    const QString board = m_board; // the board this write started on, even if another shows when it lands
    auto landed = [this, generation, board, id, before, after, failTitle, done](int status, const QByteArray &reply) {
        if (generation != m_generation)
            return;
        if (status < 200 || status >= 300) {
            if (board == m_board) {
                m_snapshot = Kanban::restoreTask(m_snapshot, before, after, id);
                redraw();
                emit stateChanged();
            }
            emit failed(failTitle, reason(status, reply));
        } else {
            nudge();
            if (done)
                done();
        }
        refresh();
        if (id == m_openTask)
            loadDetail();
    };
    if (verb == "POST")
        m_client->post(path(rest), boardQuery(board), body, landed);
    else
        m_client->send(verb, path(rest), boardQuery(board), body, landed);
}

void KanbanPage::move(const QString &id, const QString &to) {
    const Kanban::Task *task = m_snapshot.task(id);
    if (!task || task->status == to)
        return;
    if (Kanban::locked(to)) {
        emit notice(Kanban::lockedReason(to));
        return;
    }
    write(id, Kanban::moveCard(m_snapshot, id, to, ++m_tokens), "PATCH", QStringLiteral("tasks/") + id,
          {{"status", to}}, tr("Couldn’t Move the Task"));
}

void KanbanPage::assign(const QString &id, const QString &profile) {
    const Kanban::Task *task = m_snapshot.task(id);
    if (!task || task->assignee == profile)
        return;
    write(id, Kanban::assignCard(m_snapshot, id, profile, ++m_tokens), "POST", QStringLiteral("tasks/") + id + QStringLiteral("/reassign"),
          {{"profile", profile}, {"reclaim_first", true}}, tr("Couldn’t Assign the Task"));
}

void KanbanPage::archive(const QString &id) {
    const Kanban::Task *task = m_snapshot.task(id);
    if (!task)
        return;
    const QString previous = task->status;
    const QString title = task->title;
    const QString board = m_board;
    write(id, Kanban::removeCard(m_snapshot, id), "PATCH", QStringLiteral("tasks/") + id, {{"status", "archived"}},
          tr("Couldn’t Archive the Task"), [this, id, title, previous, board] {
              m_undo = {{"id", id}, {"title", title}};
              m_undoStatus = previous;
              m_undoBoard = board;
              m_undoTimer.start();
              emit undoChanged();
          });
}

void KanbanPage::undoArchive() {
    if (m_undo.isEmpty())
        return;
    const QString id = m_undo.value("id").toString();
    const QString board = m_undoBoard;
    const QString status = m_undoStatus;
    m_undo.clear();
    m_undoTimer.stop();
    emit undoChanged();
    const int generation = m_generation;
    // On the board it left, whichever shows now.
    m_client->send("PATCH", path(QStringLiteral("tasks/") + id), boardQuery(board), {{"status", status}},
                   [this, generation](int code, const QByteArray &body) {
                       if (generation != m_generation)
                           return;
                       if (code < 200 || code >= 300)
                           emit failed(tr("Couldn’t Undo the Archive"), reason(code, body));
                       else
                           nudge();
                       refresh();
                   });
}

void KanbanPage::remove(const QString &id) {
    if (!m_snapshot.task(id))
        return;
    write(id, Kanban::removeCard(m_snapshot, id), "DELETE", QStringLiteral("tasks/") + id, {}, tr("Couldn’t Delete the Task"));
}

void KanbanPage::clearCreateError() {
    if (m_createError.isEmpty())
        return;
    m_createError.clear();
    emit creatingChanged();
}

void KanbanPage::create(const QVariantMap &form) {
    const QString title = form.value("title").toString().trimmed();
    if (title.isEmpty() || m_creating)
        return;
    const QString start = form.value("start").toString() == u"ready" ? QStringLiteral("ready") : QStringLiteral("triage");
    QJsonObject body{{"title", title},
                     {"priority", form.value("priority").toInt()},
                     {"triage", start == u"triage"},
                     {"goal_mode", form.value("goalMode").toBool()}};
    const QString details = form.value("body").toString().trimmed();
    if (!details.isEmpty())
        body.insert("body", details);
    const QString assignee = form.value("assignee").toString().trimmed();
    if (!assignee.isEmpty())
        body.insert("assignee", assignee);
    QJsonArray skills;
    for (const QString &skill : form.value("skills").toString().split(QLatin1Char(','), Qt::SkipEmptyParts))
        if (!skill.trimmed().isEmpty())
            skills.append(skill.trimmed());
    if (!skills.isEmpty())
        body.insert("skills", skills);
    m_creating = true;
    m_createError.clear();
    emit creatingChanged();
    const int generation = m_generation;
    const QString board = m_board; // the board Add was pressed on
    m_client->post(path(QStringLiteral("tasks")), boardQuery(board), body, [this, generation, board, start](int status, const QByteArray &reply) {
        if (generation != m_generation)
            return;
        m_creating = false;
        if (status < 200 || status >= 300) {
            m_createError = tr("Couldn’t Add the Task. %1").arg(reason(status, reply));
            emit creatingChanged();
            return;
        }
        emit creatingChanged();
        const QJsonObject answer = QJsonDocument::fromJson(reply).object();
        const QJsonObject task = answer.value("task").toObject();
        const QString id = task.value("id").toString();
        if (answer.value("warning").isString() && !answer.value("warning").toString().isEmpty())
            emit notice(answer.value("warning").toString());
        emit created();
        if (board == m_board)
            pickStatus(start);
        nudge();
        // The gateway put it somewhere else: move it to where it was asked to start (a refusal is ignored), then read.
        if (!id.isEmpty() && task.value("status").toString() != start)
            m_client->send("PATCH", path(QStringLiteral("tasks/") + id), boardQuery(board), {{"status", start}},
                           [this, generation](int, const QByteArray &) {
                               if (generation == m_generation)
                                   refresh();
                           });
        else
            refresh();
    });
}

// ---- The task sheet

void KanbanPage::openTaskSheet(const QString &id) {
    ++m_opened;
    m_openTask = id;
    m_openBoard = m_board;
    m_detail.reset();
    m_detailError.clear();
    m_estimate.clear();
    m_busy.clear();
    m_detailPoll.start();
    m_log.clear();
    m_logExists = false;
    m_logTruncated = false;
    emit detailChanged();
    emit logChanged();
    loadDetail();
    loadLog();
}

void KanbanPage::closeTask() {
    if (m_openTask.isEmpty())
        return;
    ++m_opened;
    m_openTask.clear();
    m_detail.reset();
    m_detailError.clear();
    m_estimate.clear();
    m_detailLoading = false;
    m_busy.clear();
    m_detailPoll.stop();
    m_logPoll.stop();
    m_watchingLog = false;
    m_log.clear();
    m_logExists = false;
    emit detailChanged();
    emit logChanged();
}

void KanbanPage::loadDetail() {
    if (m_openTask.isEmpty() || m_client->status() != GatewayClient::Status::Connected)
        return;
    m_detailLoading = true;
    emit detailChanged();
    const int opened = m_opened;
    const int generation = m_generation;
    m_client->get(path(QStringLiteral("tasks/") + m_openTask), boardQuery(m_openBoard),
                  [this, opened, generation](int status, const QByteArray &body) {
                      if (opened != m_opened || generation != m_generation)
                          return;
                      m_detailLoading = false;
                      if (status != 200) {
                          // With the task on screen it stays; with none, the reason shows.
                          if (!m_detail)
                              m_detailError = reason(status, body);
                          if (status == 404 && m_detail) {
                              closeTask();
                              emit notice(tr("This task was deleted."));
                              return;
                          }
                          emit detailChanged();
                          return;
                      }
                      const auto detail = Kanban::detailFromJson(QJsonDocument::fromJson(body).object());
                      if (detail) {
                          m_detail = detail;
                          m_detailError.clear();
                      } else if (!m_detail) {
                          m_detailError = tr("The gateway couldn’t do that.");
                      }
                      emit detailChanged();
                  });
}

void KanbanPage::sheetWrite(const QString &key, const QByteArray &verb, const QString &rest, const QJsonObject &body,
                            const QString &failTitle, std::function<void()> then) {
    if (m_openTask.isEmpty() || m_busy.contains(key))
        return;
    m_busy.insert(key);
    emit detailChanged();
    const int opened = m_opened;
    const int generation = m_generation;
    const QString board = m_openBoard;
    auto landed = [this, key, opened, generation, failTitle, then](int status, const QByteArray &reply) {
        if (generation != m_generation)
            return;
        const bool ok = status >= 200 && status < 300;
        if (ok)
            nudge();
        refresh();
        // Whatever the sheet shows now, only the opening that made the write hears back.
        if (opened != m_opened)
            return;
        m_busy.remove(key);
        if (!ok) {
            emit detailChanged();
            emit failed(failTitle, reason(status, reply));
            return;
        }
        emit sheetSaved(key);
        if (then)
            then();
        loadDetail();
    };
    if (verb == "POST")
        m_client->post(path(rest), boardQuery(board), body, landed);
    else
        m_client->send(verb, path(rest), boardQuery(board), body, landed);
}

void KanbanPage::setBody(const QString &body) {
    sheetWrite(QStringLiteral("body"), "PATCH", QStringLiteral("tasks/") + m_openTask, {{"body", body}},
               tr("Couldn’t Save the Description"));
}

void KanbanPage::setPriority(int priority) {
    if (priority < 0)
        return;
    sheetWrite(QStringLiteral("priority"), "PATCH", QStringLiteral("tasks/") + m_openTask, {{"priority", priority}},
               tr("Couldn’t Set the Priority"));
}

void KanbanPage::comment(const QString &text, bool restart) {
    const QString words = text.trimmed();
    if (words.isEmpty())
        return;
    const QString id = m_openTask;
    const QString board = m_openBoard;
    sheetWrite(QStringLiteral("comment"), "POST", QStringLiteral("tasks/") + id + QStringLiteral("/comments"),
               {{"author", "desktop"}, {"body", words}}, tr("Couldn’t Post the Comment"), [this, id, board, restart] {
                   if (!restart)
                       return;
                   const int generation = m_generation;
                   m_client->post(path(QStringLiteral("tasks/") + id + QStringLiteral("/reclaim")), boardQuery(board), {},
                                  [this, generation, id](int status, const QByteArray &reply) {
                                      if (generation != m_generation)
                                          return;
                                      if (status >= 200 && status < 300) {
                                          emit notice(tr("Note posted. The task starts again with it."));
                                          nudge();
                                      } else {
                                          emit failed(tr("Couldn’t Start the Task Again"), reason(status, reply));
                                      }
                                      refresh();
                                      if (id == m_openTask)
                                          loadDetail();
                                  });
               });
}

QVariantMap KanbanPage::detail() const {
    if (!m_detail)
        return {};
    // The board's copy is newer while a move or an assign is on its way.
    Kanban::Task task = m_detail->task;
    if (const Kanban::Task *card = m_snapshot.task(task.id); card && m_openBoard == m_board) {
        task.status = card->status;
        task.assignee = card->assignee;
    }
    const QDateTime now = m_now();
    const auto name = [this](const QString &p) { return botName(p); };
    const QString worker = task.assignee.isEmpty() ? QString() : botName(task.assignee);
    QVariantMap out{{"id", task.id}, {"title", task.title}, {"status", task.status}, {"statusLabel", Kanban::label(task.status)},
                    {"line", Kanban::statusLine(task, worker)}, {"running", task.status == u"running"},
                    {"assignee", task.assignee}, {"priority", task.priority}, {"body", task.body}, {"result", task.result},
                    {"latestUpdate", Kanban::latestUpdate(task)}, {"lastError", task.lastFailureError},
                    {"failures", task.consecutiveFailures}, {"model", Kanban::modelWords(task)}};
    if (!task.workspacePath.trimmed().isEmpty())
        out.insert("workspace", task.workspacePath);
    if (const auto q = Kanban::quickMove(task.status); q && !Kanban::locked(q->to))
        out.insert("quick", QVariantMap{{"to", q->to}, {"label", q->label}});
    out.insert("wontRun", task.status == u"ready" && task.assignee.isEmpty() && fallback().isEmpty());
    if (!task.assignee.isEmpty())
        out.insert("assigneeName", botName(task.assignee));
    else
        out.insert("assigneeName", fallback().isEmpty() ? tr("No One") : tr("%1 (default)").arg(botName(fallback())));
    out.insert("assigneeHead", headOf(Kanban::runner(task, fallback())));
    out.insert("priorityWords", task.priority == 0 ? tr("None") : tr("%1 (higher goes first)").arg(task.priority));
    if (task.createdAt > 0)
        out.insert("created", Kanban::when(task.createdAt, m_zone));
    if (!task.createdBy.isEmpty())
        out.insert("createdBy", task.createdBy == u"desktop" ? tr("You") : botName(task.createdBy));
    if (task.status == u"done" && task.completedAt > 0)
        out.insert("finished", Kanban::when(task.completedAt, m_zone));
    if (task.status == u"running")
        out.insert("runningFor", Kanban::runningFor(task.currentRunStartedAt > 0 ? task.currentRunStartedAt : task.startedAt, now));
    // The status button: every column but archived; the locked ones only as the current one.
    QVariantList targets;
    QStringList names;
    for (const Kanban::Column &column : m_snapshot.columns)
        names << column.name;
    if (names.isEmpty())
        names = Kanban::statusOrder();
    for (const QString &status : Kanban::chipOrder(names))
        targets.append(QVariantMap{{"status", status}, {"label", Kanban::label(status)},
                                   {"enabled", status == task.status || !Kanban::locked(status)}, {"current", status == task.status}});
    out.insert("targets", targets);
    const auto links = [](const QList<Kanban::Link> &list) {
        QVariantList l;
        for (const Kanban::Link &link : list)
            l.append(QVariantMap{{"id", link.id}, {"title", link.title}, {"status", Kanban::label(link.status)}});
        return l;
    };
    out.insert("waitingOn", links(m_detail->parents));
    out.insert("holdingUp", links(m_detail->children));
    QVariantList comments;
    for (const Kanban::Comment &c : m_detail->comments)
        comments.append(QVariantMap{{"author", c.author == u"desktop" ? tr("You") : botName(c.author)}, {"body", c.body},
                                    {"ago", Kanban::ago(c.createdAt, now)}});
    out.insert("comments", comments);
    QVariantList activity;
    for (auto it = m_detail->events.crbegin(); it != m_detail->events.crend(); ++it) {
        const Kanban::Line line = Kanban::activityLine(it->kind, it->payload, name);
        activity.append(QVariantMap{{"label", line.label}, {"detail", line.detail}, {"ago", Kanban::ago(it->createdAt, now)}});
    }
    out.insert("activity", activity);
    QVariantList runs;
    for (auto it = m_detail->runs.crbegin(); it != m_detail->runs.crend(); ++it)
        runs.append(QVariantMap{{"words", Kanban::runWords(*it, name)}, {"failed", Kanban::runFailed(*it)},
                                {"detail", Kanban::runFailed(*it) && !it->error.isEmpty() ? it->error : it->summary},
                                {"ago", Kanban::ago(it->endedAt > 0 ? it->endedAt : it->startedAt, now)}});
    out.insert("runs", runs);
    QVariantList diagnostics;
    for (const Kanban::Diagnostic &diag : m_detail->diagnostics) {
        QVariantList actions;
        for (const Kanban::Diagnostic::Action &action : diag.actions)
            actions.append(QVariantMap{{"kind", action.kind},
                                       {"label", action.kind == u"cli_hint" && !action.command.isEmpty()
                                                     ? tr("Copies %1").arg(action.command) : action.label},
                                       {"command", action.command}});
        diagnostics.append(QVariantMap{{"title", diag.count > 1 ? QStringLiteral("%1 ×%2").arg(diag.title).arg(diag.count) : diag.title},
                                       {"detail", diag.detail},
                                       {"error", diag.severity == u"error" || diag.severity == u"critical"},
                                       {"actions", actions}});
    }
    out.insert("diagnostics", diagnostics);
    out.insert("estimate", m_estimate);
    if (m_detail->hasAttachments) {
        QVariantList attachments;
        for (const Kanban::Attachment &a : m_detail->attachments)
            attachments.append(QVariantMap{{"id", a.id}, {"filename", a.filename},
                                           {"size", Kanban::attachmentSize(a.size)},
                                           {"glyph", Kanban::attachmentGlyph(a.filename)}});
        out.insert("attachments", attachments);
    }
    return out;
}

// ---- Boards

bool KanbanPage::canDeleteBoard() const { return Kanban::canDeleteBoard(shownBoard()); }

QString KanbanPage::deleteBoardMessage() const {
    int total = 0;
    for (const Kanban::BoardMeta &meta : m_boardList.boards)
        if (meta.slug == shownBoard())
            total = meta.total;
    return Kanban::deleteBoardMessage(boardTitle(), total);
}

void KanbanPage::renameBoard(const QString &name) {
    const QString slug = shownBoard();
    const QString title = name.trimmed();
    if (slug.isEmpty() || title.isEmpty())
        return;
    ++m_boardsReads; // a boards read already in the air is older than this name
    const Kanban::Boards before = m_boardList;
    for (Kanban::BoardMeta &meta : m_boardList.boards)
        if (meta.slug == slug)
            meta.name = title;
    emit stateChanged();
    const int generation = m_generation;
    m_client->send("PATCH", path(QStringLiteral("boards/") + slug), {}, {{"name", title}},
                   [this, generation, before](int status, const QByteArray &body) {
                       if (generation != m_generation)
                           return;
                       if (status < 200 || status >= 300) {
                           m_boardList = before;
                           emit stateChanged();
                           emit failed(tr("Couldn’t Rename the Board"), reason(status, body));
                       }
                       loadBoards();
                   });
}

void KanbanPage::deleteBoard() {
    const QString slug = shownBoard();
    if (!Kanban::canDeleteBoard(slug)) {
        emit notice(tr("The default board can’t be deleted. You can rename it."));
        return;
    }
    ++m_boardsReads; // a boards read already in the air still names this one
    const Kanban::Boards before = m_boardList;
    m_boardList.boards.removeIf([&](const Kanban::BoardMeta &meta) { return meta.slug == slug; });
    if (m_boardList.current == slug)
        m_boardList.current = QStringLiteral("default");
    // The page moves to the server's current board.
    m_board.clear();
    m_snapshot = {};
    m_loaded = false;
    redraw();
    emit stateChanged();
    const int generation = m_generation;
    m_client->send("DELETE", path(QStringLiteral("boards/") + slug), {}, {},
                   [this, generation, before, slug](int status, const QByteArray &body) {
                       if (generation != m_generation)
                           return;
                       if (status < 200 || status >= 300) {
                           m_boardList = before;
                           if (m_board.isEmpty() && before.current != slug)
                               m_board = slug;
                           emit failed(tr("Couldn’t Delete the Board"), reason(status, body));
                       }
                       refresh();
                   });
}

void KanbanPage::loadLog() {
    if (m_openTask.isEmpty() || m_client->status() != GatewayClient::Status::Connected)
        return;
    QUrlQuery query = boardQuery(m_openBoard);
    query.addQueryItem(QStringLiteral("tail"), QStringLiteral("16384"));
    const int opened = m_opened;
    const int generation = m_generation;
    m_client->get(path(QStringLiteral("tasks/") + m_openTask + QStringLiteral("/log")), query,
                  [this, opened, generation](int status, const QByteArray &body) {
                      if (opened != m_opened || generation != m_generation || status != 200)
                          return;
                      const QJsonObject o = QJsonDocument::fromJson(body).object();
                      const bool exists = o.value("exists").toBool() && !o.value("content").toString().isEmpty();
                      const QString content = o.value("content").toString();
                      const bool truncated = o.value("truncated").toBool();
                      if (exists == m_logExists && content == m_log && truncated == m_logTruncated)
                          return;
                      m_logExists = exists;
                      m_log = content;
                      m_logTruncated = truncated;
                      emit logChanged();
                  });
}

void KanbanPage::watchLog(bool on) {
    m_watchingLog = on;
    if (!on || m_openTask.isEmpty()) {
        m_logPoll.stop();
        return;
    }
    const bool running = m_detail && m_detail->task.status == u"running";
    m_logPoll.start(running ? 3000 : 15000);
    loadLog();
}

void KanbanPage::runAction(const QString &kind) {
    if (m_openTask.isEmpty())
        return;
    if (kind == u"unblock") {
        move(m_openTask, QStringLiteral("ready"));
    } else if (kind == u"reclaim") {
        sheetWrite(QStringLiteral("reclaim"), "POST", QStringLiteral("tasks/") + m_openTask + QStringLiteral("/reclaim"), {},
                   tr("Couldn’t Start the Task Again"));
    }
}

void KanbanPage::runEstimate() {
    if (m_openTask.isEmpty() || m_busy.contains(QStringLiteral("estimate")))
        return;
    const int opened = m_opened;
    const int generation = m_generation;
    const QString id = m_openTask;
    const QString board = m_openBoard;
    m_busy.insert(QStringLiteral("estimate"));
    emit detailChanged();
    m_client->post(path(QStringLiteral("tasks/") + id + QStringLiteral("/estimate")), boardQuery(board), {},
                   [this, opened, generation](int status, const QByteArray &reply) {
                       if (generation != m_generation || opened != m_opened)
                           return;
                       m_busy.remove(QStringLiteral("estimate"));
                       QString why;
                       if (status >= 200 && status < 300) {
                           if (const auto words = Kanban::estimateWords(QJsonDocument::fromJson(reply).object(), &why)) {
                               m_estimate = *words;
                               emit detailChanged();
                               return;
                           }
                       } else {
                           why = reason(status, reply);
                       }
                       emit detailChanged();
                       emit failed(tr("Couldn’t Estimate the Task"),
                                   why.isEmpty() ? tr("Couldn’t estimate this task.") : why);
                   });
}

void KanbanPage::addAttachment(const QUrl &file) {
    if (m_openTask.isEmpty() || m_busy.contains(QStringLiteral("upload")))
        return;
    const QString source = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const QFileInfo info(source);
    const QString filename = Kanban::attachmentSendName(info.fileName().isEmpty() ? file.fileName() : info.fileName());
    const auto refuse = [this](const QString &why) {
        emit failed(tr("Couldn’t Add Attachment"), why);
    };
    if (filename.isEmpty()) {
        refuse(tr("The gateway couldn’t use this file’s name."));
        return;
    }
    if (!info.isFile() || !info.isReadable()) {
        refuse(tr("This file could not be read."));
        return;
    }
    if (info.size() > Kanban::MaxAttachmentBytes) {
        refuse(Kanban::tooLargeAttachment(int(Kanban::MaxAttachmentBytes / (1024 * 1024))));
        return;
    }
    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto *part = new QFile(source, multi);
    if (!part->open(QIODevice::ReadOnly)) {
        delete multi;
        refuse(tr("This file could not be read."));
        return;
    }
    QHttpPart content;
    content.setHeader(QNetworkRequest::ContentDispositionHeader,
                      QByteArray("form-data; name=\"file\"; filename=\"") + filename.toUtf8() + "\"");
    content.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/octet-stream"));
    content.setBodyDevice(part);
    multi->append(content);

    const int opened = m_opened;
    const int generation = m_generation;
    const QString board = m_openBoard;
    const QString id = m_openTask;
    m_busy.insert(QStringLiteral("upload"));
    emit detailChanged();
    m_client->upload(path(QStringLiteral("tasks/") + id + QStringLiteral("/attachments")), boardQuery(board), multi,
                     [this, opened, generation, filename](int status, const QByteArray &reply) {
                         if (generation != m_generation)
                             return;
                         refresh();
                         if (opened != m_opened)
                             return;
                         m_busy.remove(QStringLiteral("upload"));
                         if (status >= 200 && status < 300) {
                             emit detailChanged();
                             emit notice(tr("Attachment Added"));
                             loadDetail();
                             return;
                         }
                         const Kanban::AttachmentFailure failure = Kanban::attachmentFailure(status, reply);
                         emit detailChanged();
                         emit failed(tr("Couldn’t Add Attachment"), failure.reason);
                         if (failure.gone)
                             loadDetail();
                     });
}

void KanbanPage::openAttachment(const QString &id) {
    if (m_openTask.isEmpty() || id.isEmpty() || !m_detail)
        return;
    const QString key = QStringLiteral("attachment-") + id;
    if (m_busy.contains(key))
        return;
    QString filename;
    for (const Kanban::Attachment &a : std::as_const(m_detail->attachments))
        if (a.id == id) {
            filename = a.filename;
            break;
        }
    if (filename.isEmpty())
        filename = id;
    const int opened = m_opened;
    const int generation = m_generation;
    const QString board = m_openBoard;
    m_busy.insert(key);
    emit detailChanged();
    m_client->download(path(QStringLiteral("attachments/") + id), boardQuery(board), 512LL * 1024 * 1024,
                       [this, opened, generation, key, filename](int status, const QByteArray &body) {
                           if (generation != m_generation || opened != m_opened)
                               return;
                           m_busy.remove(key);
                           emit detailChanged();
                           if (status != 200) {
                               emit failed(tr("Couldn’t Open the Attachment"), reason(status, body));
                               return;
                           }
                           const QString base = m_downloads.isEmpty()
                                                    ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                                                          + QStringLiteral("/lookout/kanban")
                                                    : m_downloads;
                           const QString folder = base + QLatin1Char('/')
                                                  + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex());
                           QDir().mkpath(folder);
                           const QString file = folder + QLatin1Char('/') + Attachments::safeName(filename);
                           QSaveFile out(file);
                           if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
                               emit failed(tr("Couldn’t Open the Attachment"), out.errorString());
                               return;
                           }
                           QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
                           const QUrl url = QUrl::fromLocalFile(file);
                           if (m_opener)
                               m_opener(url);
                           else
                               QDesktopServices::openUrl(url);
                       });
}
