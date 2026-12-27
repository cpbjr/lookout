// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "jobspage.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrlQuery>
#include <algorithm>

namespace {
const Jobs::Blueprint *findBlueprint(const QList<Jobs::Blueprint> &list, const QString &key) {
    for (const Jobs::Blueprint &blueprint : list)
        if (blueprint.key == key)
            return &blueprint;
    return nullptr;
}
} // namespace

#include "gatewayclient.h"

// ---- JobListModel

QVariant JobListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case TitleRole: return row.title;
    case SubtitleRole: return row.subtitle;
    case SectionRole: return row.section;
    case SectionCountRole: return row.sectionCount;
    case FirstRole: return row.first;
    case PausedRole: return row.paused;
    case FailedRole: return row.failed;
    case BusyRole: return row.busy;
    case FoldedRole: return row.folded;
    case RunningRole: return row.running;
    }
    return {};
}

QHash<int, QByteArray> JobListModel::roleNames() const {
    return {{KeyRole, "jobKey"}, {TitleRole, "title"}, {SubtitleRole, "subtitle"}, {SectionRole, "section"},
            {SectionCountRole, "sectionCount"}, {FirstRole, "first"}, {PausedRole, "paused"}, {FailedRole, "failed"},
            {BusyRole, "busy"}, {FoldedRole, "folded"}, {RunningRole, "running"}};
}

void JobListModel::set(const QList<Row> &rows) {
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

// ---- RunModel

QVariant RunModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case IdRole: return row.id;
    case TitleRole: return row.title;
    case DetailRole: return row.detail;
    case OpensRole: return row.opens;
    }
    return {};
}

QHash<int, QByteArray> RunModel::roleNames() const {
    return {{IdRole, "runId"}, {TitleRole, "title"}, {DetailRole, "detail"}, {OpensRole, "opens"}};
}

void RunModel::set(const QList<Row> &rows) {
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit countChanged();
}

// ---- JobsPage

JobsPage::JobsPage(GatewayClient *client, QObject *parent)
    : QObject(parent), m_client(client), m_now([] { return QDateTime::currentDateTime(); }), m_zone(QTimeZone::systemTimeZone()) {
    m_soon.setSingleShot(true);
    m_soon.setInterval(2000);
    connect(&m_soon, &QTimer::timeout, this, &JobsPage::refresh);
    m_minute.setInterval(60000);
    connect(&m_minute, &QTimer::timeout, this, &JobsPage::redraw);
    m_backstop.setInterval(5 * 60000);
    connect(&m_backstop, &QTimer::timeout, this, &JobsPage::refresh);
}

void JobsPage::setClock(std::function<QDateTime()> now, const QTimeZone &zone) {
    m_now = std::move(now);
    m_zone = zone;
    redraw();
}

QString JobsPage::reason(int status, const QByteArray &body) {
    if (status == 0)
        return tr("Can’t reach your gateway.");
    const QJsonValue detail = QJsonDocument::fromJson(body).object().value("detail");
    if (detail.isString() && !detail.toString().isEmpty())
        return detail.toString();
    if (detail.isObject() && detail.toObject().value("message").isString())
        return detail.toObject().value("message").toString();
    return tr("The gateway couldn’t do that.");
}

QString JobsPage::path(const Jobs::Job &job, const QString &action) const {
    QString out = QStringLiteral("/api/cron/jobs/") + QString::fromLatin1(QUrl::toPercentEncoding(job.id));
    if (!action.isEmpty())
        out += QLatin1Char('/') + action;
    return out;
}

const Jobs::Job *JobsPage::find(const QString &key) const {
    for (const Jobs::Job &job : m_jobs)
        if (job.key() == key)
            return &job;
    return nullptr;
}

QString JobsPage::titleOf(const QString &key) const {
    const Jobs::Job *job = find(key);
    return job ? Jobs::humanTitle(Jobs::title(*job)) : QString();
}

bool JobsPage::isPaused(const QString &key) const {
    const Jobs::Job *job = find(key);
    return job && Jobs::paused(*job);
}

int JobsPage::completedCount() const {
    const QDateTime now = m_now();
    return int(std::count_if(m_jobs.begin(), m_jobs.end(),
                             [&](const Jobs::Job &job) { return Jobs::section(job, now) == Jobs::Section::Completed; }));
}

QVariantList JobsPage::blueprints() const {
    QVariantList out;
    for (const Jobs::Blueprint &blueprint : m_blueprints)
        if (Jobs::blueprintMatches(blueprint, m_search))
            out.append(QVariantMap{{"key", blueprint.key}, {"title", blueprint.title}, {"description", blueprint.description}});
    return out;
}

void JobsPage::setSearch(const QString &search) {
    if (search == m_search)
        return;
    m_search = search;
    redraw();
    emit stateChanged();
}

void JobsPage::setShowCompleted(bool show) {
    if (show == m_showCompleted)
        return;
    m_showCompleted = show;
    redraw();
    emit stateChanged();
}

void JobsPage::show() {
    if (!m_shown) {
        m_shown = true;
        m_minute.start();
        m_backstop.start();
        emit shownChanged();
    }
    refresh();
    refreshInbox();
}

void JobsPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_minute.stop();
    m_backstop.stop();
    m_soon.stop();
    if (m_inboxShown) {
        m_inboxShown = false;
        emit inboxChanged();
    }
    emit shownChanged();
}

void JobsPage::changed() {
    if (m_shown) {
        if (!m_soon.isActive())
            m_soon.start();
    } else {
        m_dirty = true;
    }
}

void JobsPage::connectionReady() {
    if (m_shown) {
        refresh();
        refreshInbox();
    } else {
        m_dirty = true;
    }
}

void JobsPage::reset() {
    ++m_generation;
    ++m_inboxGeneration;
    m_jobs.clear();
    m_blueprints.clear();
    m_editorBlueprints.clear();
    m_busy.clear();
    m_open.clear();
    m_error.clear();
    m_loading = false;
    m_dirty = true;
    m_runs.set({});
    m_inbox.clear();
    m_inboxSupported = false;
    m_inboxShown = false;
    m_inboxLoading = false;
    m_inboxError.clear();
    m_inboxFilter = QStringLiteral("all");
    m_inboxUnread = 0;
    m_pendingReads.clear();
    redraw();
    emit stateChanged();
    emit detailChanged();
    emit inboxChanged();
}

void JobsPage::refresh() {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    m_dirty = false;
    m_loading = true;
    emit stateChanged();
    loadPageBlueprints();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), QStringLiteral("all"));
    const int generation = m_generation;
    m_client->get(QStringLiteral("/api/cron/jobs"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        m_loading = false;
        if (status != 200) {
            // With jobs on screen they stay; with none, the reason shows with Try Again.
            m_error = m_jobs.isEmpty() ? reason(status, body) : QString();
            if (!m_jobs.isEmpty())
                emit notice(Diagnostics::failed(tr("Couldn’t refresh. Showing what was saved.")));
            emit stateChanged();
            return;
        }
        m_error.clear();
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        m_jobs = Jobs::jobsFromJson(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()));
        // By title, as HQ sorts them.
        std::stable_sort(m_jobs.begin(), m_jobs.end(), [](const Jobs::Job &a, const Jobs::Job &b) {
            return Jobs::humanTitle(Jobs::title(a)).localeAwareCompare(Jobs::humanTitle(Jobs::title(b))) < 0;
        });
        if (!m_open.isEmpty() && !find(m_open)) {
            m_open.clear();
            emit notice(tr("Job Removed"));
        }
        redraw();
        emit stateChanged();
        emit detailChanged();
        if (!m_open.isEmpty())
            loadRuns();
    });
}

void JobsPage::redraw() {
    const QDateTime now = m_now();
    const QString words = m_search.trimmed();
    const bool searching = !words.isEmpty();
    QHash<int, QList<JobListModel::Row>> sections;
    for (const Jobs::Job &job : std::as_const(m_jobs)) {
        const QString shownTitle = Jobs::humanTitle(Jobs::title(job));
        if (searching) {
            const QString haystack = QStringList{Jobs::title(job), shownTitle, job.prompt, job.scheduleDisplay, job.schedule.expr,
                                                 job.deliver}.join(QLatin1Char('\n'));
            if (!haystack.contains(words, Qt::CaseInsensitive))
                continue;
        }
        const Jobs::Section section = Jobs::section(job, now);
        JobListModel::Row row;
        row.key = job.key();
        row.title = shownTitle;
        row.busy = m_busy.contains(row.key);
        row.running = section == Jobs::Section::Running || row.busy;
        row.failed = Jobs::lastRunFailed(job);
        row.paused = section == Jobs::Section::Paused;
        QString subtitle = Jobs::rowSubtitle(job, now, m_zone);
        if (row.busy)
            subtitle = tr("Running…") + QStringLiteral(" · ") + subtitle;
        else if (row.failed)
            subtitle = tr("Last run failed") + QStringLiteral(" · ") + subtitle;
        row.subtitle = subtitle;
        row.section = Jobs::sectionTitle(section);
        row.folded = section == Jobs::Section::Completed && !m_showCompleted && !searching;
        sections[int(section)].append(row);
    }
    QList<JobListModel::Row> rows;
    for (int s = int(Jobs::Section::NeedsAttention); s <= int(Jobs::Section::Completed); ++s) {
        QList<JobListModel::Row> part = sections.value(s);
        for (int i = 0; i < part.size(); ++i) {
            part[i].first = i == 0;
            part[i].sectionCount = int(part.size());
        }
        rows += part;
    }
    m_list.set(rows);
}

QVariantMap JobsPage::detail() const {
    const Jobs::Job *job = find(m_open);
    if (!job)
        return {};
    const QDateTime now = m_now();
    const QString raw = Jobs::title(*job);
    const QString shown = Jobs::humanTitle(raw);
    const QString st = Jobs::state(*job);
    QString nextLabel = tr("Next Run");
    QString next;
    if (st != "completed" && st != "disabled") {
        if (Jobs::paused(*job))
            next = tr("Paused");
        else {
            next = Jobs::relativeDateTime(Jobs::parseDate(job->nextRunAt, m_zone), now, m_zone);
            if (Jobs::overdue(*job, now))
                nextLabel = tr("Overdue Since");
        }
    }
    QString lastRun = Jobs::relativeDateTime(Jobs::parseDate(job->lastRunAt, m_zone), now, m_zone);
    if (!lastRun.isEmpty())
        lastRun += Jobs::lastRunFailed(*job) || !job->lastError.isEmpty() ? tr(" · Failed") : tr(" · OK");
    return {{"key", job->key()},
            {"title", shown},
            {"rawName", raw != shown ? raw : QString()},
            {"status", Jobs::statusWord(*job, now)},
            {"failed", Jobs::lastRunFailed(*job)},
            {"scriptOnly", Jobs::scriptOnly(*job)},
            {"paused", Jobs::paused(*job)},
            {"busy", m_busy.contains(job->key())},
            {"schedule", Jobs::scheduleWords(*job, now, m_zone)},
            {"nextLabel", nextLabel},
            {"next", next},
            {"lastRun", lastRun},
            {"model", job->model},
            {"delivers", Jobs::humanDeliver(*job)},
            {"promptLabel", job->prompt.isEmpty() && Jobs::scriptOnly(*job) ? tr("Script") : tr("Prompt")},
            {"prompt", job->prompt.isEmpty() ? job->script : job->prompt},
            {"lastError", job->lastError.isEmpty() ? QString() : Jobs::lastErrorSummary(job->lastError)},
            {"lastErrorFull", job->lastError},
            {"runNote", Jobs::lastRunNote(*job, now, m_zone)}};
}

void JobsPage::open(const QString &key) {
    if (!find(key))
        return;
    m_open = key;
    m_runs.set({});
    emit detailChanged();
    loadRuns();
}

void JobsPage::closeDetail() {
    if (m_open.isEmpty())
        return;
    m_open.clear();
    m_runs.set({});
    emit detailChanged();
}

void JobsPage::loadRuns() {
    const Jobs::Job *job = find(m_open);
    if (!job)
        return;
    m_runsLoading = true;
    emit detailChanged();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("20"));
    query.addQueryItem(QStringLiteral("profile"), job->owner());
    const QString key = m_open;
    const QString owner = job->owner();
    const int generation = m_generation;
    m_client->get(path(*job, QStringLiteral("runs")), query, [this, key, owner, generation](int status, const QByteArray &body) {
        if (generation != m_generation || key != m_open)
            return;
        m_runsLoading = false;
        QList<RunModel::Row> rows;
        if (status == 200) {
            for (const Jobs::Run &run : Jobs::runsFromJson(QJsonDocument::fromJson(body).object())) {
                const auto label = Jobs::runLabel(run, m_zone);
                rows.append({run.id, label.first, label.second, Jobs::runOpens(run), run.profile.isEmpty() ? owner : run.profile});
            }
        }
        m_runs.set(rows);
        emit detailChanged();
    });
}

void JobsPage::openRun(int row) {
    if (row < 0 || row >= m_runs.rows().size())
        return;
    const RunModel::Row &run = m_runs.rows().at(row);
    if (run.opens == QLatin1String("chat"))
        emit openChat(run.profile, run.id);
}

QVariantMap JobsPage::runQuestion(const QString &key) const {
    const Jobs::Job *job = find(key);
    if (!job)
        return {};
    const auto copy = Jobs::runNowCopy(*job);
    return {{"title", copy.first}, {"description", copy.second}};
}

void JobsPage::setBusy(const QString &key, bool busy) {
    if (busy)
        m_busy.insert(key);
    else
        m_busy.remove(key);
    redraw();
    if (key == m_open)
        emit detailChanged();
}

void JobsPage::replace(const Jobs::Job &job) {
    for (Jobs::Job &each : m_jobs)
        if (each.key() == job.key())
            each = job;
    redraw();
    if (job.key() == m_open)
        emit detailChanged();
}

void JobsPage::runNow(const QString &key) {
    const Jobs::Job *found = find(key);
    if (!found || m_busy.contains(key))
        return; // one run at a time per job
    const Jobs::Job job = *found;
    setBusy(key, true);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), job.owner());
    const int generation = m_generation;
    // A trigger resumes a paused job, so its pause is read first and put back after (HQ's cron-run-once).
    m_client->get(path(job), query, [this, job, query, key, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status != 200) {
            setBusy(key, false);
            emit failed(tr("Couldn’t Run Job"), reason(status, body));
            return;
        }
        const auto before = Jobs::jobFromJson(QJsonDocument::fromJson(body).object());
        const bool wasPaused = before && (before->enabled == false || before->state == QLatin1String("paused"));
        m_client->post(path(job, QStringLiteral("trigger")), query, {},
                       [this, job, query, key, wasPaused, generation](int status, const QByteArray &body) {
            if (generation != m_generation)
                return;
            auto finish = [this, key, status, body]() {
                setBusy(key, false);
                if (status >= 200 && status < 300) {
                    if (auto fresh = Jobs::jobFromJson(QJsonDocument::fromJson(body).object()))
                        replace(*fresh);
                    emit notice(tr("Run Started"));
                } else if (status == 0 || status == 502 || status == 504 || status == 524) {
                    emit notice(tr("Still Running on Your Gateway"));
                } else {
                    emit failed(tr("Couldn’t Run Job"), reason(status, body));
                }
                refresh();
                if (key == m_open)
                    loadRuns();
            };
            if (!wasPaused) {
                finish();
                return;
            }
            m_client->post(path(job, QStringLiteral("pause")), query, {},
                           [this, finish, generation](int pauseStatus, const QByteArray &) {
                if (generation != m_generation)
                    return;
                if (pauseStatus != 200 && pauseStatus != 404)
                    emit failed(tr("Couldn’t Restore Pause"),
                                tr("Could not restore the job’s paused state after running. Check its schedule."));
                finish();
            });
        });
    });
}

void JobsPage::setPaused(const QString &key, bool pause) {
    const Jobs::Job *found = find(key);
    if (!found || m_busy.contains(key))
        return;
    const Jobs::Job job = *found;
    setBusy(key, true);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), job.owner());
    const int generation = m_generation;
    m_client->post(path(job, pause ? QStringLiteral("pause") : QStringLiteral("resume")), query, {},
                   [this, key, pause, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        setBusy(key, false);
        if (status == 200) {
            if (auto fresh = Jobs::jobFromJson(QJsonDocument::fromJson(body).object()))
                replace(*fresh);
        } else {
            emit failed(pause ? tr("Couldn’t Pause Job") : tr("Couldn’t Resume Job"), reason(status, body));
        }
        refresh();
    });
}

void JobsPage::remove(const QString &key) {
    const Jobs::Job *found = find(key);
    if (!found)
        return;
    const Jobs::Job job = *found;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), job.owner());
    const int generation = m_generation;
    m_client->send("DELETE", path(job), query, {}, [this, key, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status != 200 && status != 404) {
            emit failed(tr("Couldn’t Delete Job"), reason(status, body));
            return;
        }
        m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(), [&](const Jobs::Job &j) { return j.key() == key; }), m_jobs.end());
        if (key == m_open) {
            m_open.clear();
            m_runs.set({});
        }
        redraw();
        emit stateChanged();
        emit detailChanged();
    });
}

// ---- New Job and Edit Job

static Jobs::Frequency frequencyFrom(const QVariantMap &form) {
    Jobs::Frequency f;
    f.kind = form.value("kind", QStringLiteral("daily")).toString();
    f.hour = form.value("hour", 9).toInt();
    f.minute = form.value("minute", 0).toInt();
    f.days.clear();
    for (const QVariant &d : form.value("days").toList())
        f.days.append(d.toInt());
    f.dayOfMonth = form.value("dayOfMonth", 1).toInt();
    f.custom = form.value("custom").toString();
    return f;
}

QString JobsPage::scheduleSummary(const QVariantMap &form) const {
    return Jobs::frequencyWords(frequencyFrom(form));
}

void JobsPage::setEditor(const QString &key, const QVariant &value) {
    m_editor.insert(key, value);
    emit editorChanged();
}

void JobsPage::beginNew(const QString &profile, const QString &blueprintKey) {
    const QString bot = profile.isEmpty() ? QStringLiteral("default") : profile;
    // Another bot picked while making one: what was typed stays, and that bot's places, models and blueprints
    // are read; a blueprint from the last bot goes back to Custom.
    if (m_editor.value("open").toBool() && m_editor.value("mode") == QLatin1String("new") && blueprintKey.isEmpty()) {
        m_editor.insert(QStringLiteral("profile"), bot);
        QVariantMap form = m_editor.value("form").toMap();
        form.insert(QStringLiteral("deliver"), QVariantList{QStringLiteral("local")});
        form.insert(QStringLiteral("model"), QString());
        form.insert(QStringLiteral("provider"), QString());
        form.insert(QStringLiteral("blueprintKey"), QString());
        form.insert(QStringLiteral("slots"), QVariantMap());
        m_editor.insert(QStringLiteral("form"), form);
        m_editor.insert(QStringLiteral("failedField"), QString());
        m_editor.insert(QStringLiteral("pendingBlueprint"), QString());
        m_editor.insert(QStringLiteral("blueprintEpoch"), m_editor.value(QStringLiteral("blueprintEpoch")).toInt() + 1);
        emit editorChanged();
        loadEditorChoices(bot);
        return;
    }
    QVariantMap form{{"name", QString()}, {"prompt", QString()}, {"kind", "daily"}, {"hour", 9}, {"minute", 0},
                     {"days", QVariantList{1}}, {"dayOfMonth", 1}, {"custom", QString()},
                     {"deliver", QVariantList{"local"}}, {"model", QString()}, {"provider", QString()},
                     {"blueprintKey", QString()}, {"slots", QVariantMap()}};
    QString pending;
    if (!blueprintKey.isEmpty()) {
        const Jobs::Blueprint *blueprint = findBlueprint(m_blueprints, blueprintKey);
        if (!blueprint)
            blueprint = findBlueprint(m_editorBlueprints, blueprintKey);
        form.insert(QStringLiteral("blueprintKey"), blueprintKey);
        if (blueprint) {
            QVariantMap slotValues;
            const QMap<QString, QString> seeded = Jobs::seededBlueprintValues(*blueprint);
            for (auto it = seeded.cbegin(); it != seeded.cend(); ++it)
                slotValues.insert(it.key(), it.value());
            form.insert(QStringLiteral("slots"), slotValues);
        } else {
            pending = blueprintKey;
        }
    }
    m_editor = {{"open", true}, {"mode", "new"}, {"key", QString()}, {"profile", bot}, {"saving", false}, {"error", QString()},
                {"failedField", QString()}, {"pendingBlueprint", pending}, {"blueprintEpoch", 0},
                {"targets", QVariantList()}, {"models", QVariantList()}, {"blueprints", QVariantList()},
                {"form", form}};
    emit editorChanged();
    loadEditorChoices(bot);
}

void JobsPage::beginEdit(const QString &key) {
    const Jobs::Job *job = find(key);
    if (!job)
        return;
    const Jobs::Frequency f = Jobs::frequencyOf(!job->schedule.expr.isEmpty() ? job->schedule.expr : job->scheduleDisplay);
    QVariantList days;
    for (int d : f.days)
        days.append(d);
    QVariantList deliver;
    for (const QString &t : job->deliver.split(QLatin1Char(','), Qt::SkipEmptyParts))
        deliver.append(t.trimmed());
    if (deliver.isEmpty())
        deliver.append(QStringLiteral("local"));
    m_editor = {{"open", true}, {"mode", "edit"}, {"key", key}, {"profile", job->owner()}, {"saving", false}, {"error", QString()},
                {"failedField", QString()}, {"pendingBlueprint", QString()}, {"blueprintEpoch", 0},
                {"targets", QVariantList()}, {"models", QVariantList()}, {"blueprints", QVariantList()},
                {"form", QVariantMap{{"name", job->name}, {"prompt", job->prompt}, {"kind", f.kind}, {"hour", f.hour},
                                     {"minute", f.minute}, {"days", days}, {"dayOfMonth", f.dayOfMonth}, {"custom", f.custom},
                                     {"deliver", deliver}, {"model", job->model}, {"provider", job->provider},
                                     {"blueprintKey", QString()}, {"slots", QVariantMap()}}}};
    emit editorChanged();
    loadEditorChoices(job->owner());
}

void JobsPage::endEdit() {
    m_editor.clear();
    emit editorChanged();
}

void JobsPage::loadEditorChoices(const QString &profile) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    const int generation = m_generation;
    // Where results can go; a failed read leaves Run History Only, which always works.
    m_client->get(QStringLiteral("/api/cron/delivery-targets"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || !m_editor.value("open").toBool())
            return;
        QVariantList targets;
        if (status == 200)
            for (const QJsonValue &t : QJsonDocument::fromJson(body).object().value("targets").toArray()) {
                const QJsonObject o = t.toObject();
                const QString id = o.value("id").toString();
                if (id.isEmpty())
                    continue;
                const bool inbox = id == QLatin1String("inbox");
                targets.append(QVariantMap{{"id", id},
                                           {"name", id == "local" ? tr("Run History Only")
                                                    : inbox ? tr("Inbox") : o.value("name").toString(id)},
                                           // Inbox needs no home channel (Hermes v0.23.6).
                                           {"homeSet", inbox || o.value("home_target_set").toBool(true)},
                                           {"homeVar", o.value("home_env_var").toString()}});
            }
        if (targets.isEmpty())
            targets.append(QVariantMap{{"id", "local"}, {"name", tr("Run History Only")}, {"homeSet", true}, {"homeVar", QString()}});
        setEditor(QStringLiteral("targets"), targets);
    });
    QUrlQuery models = query;
    models.addQueryItem(QStringLiteral("explicit_only"), QStringLiteral("1"));
    m_client->get(QStringLiteral("/api/model/options"), models, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation || !m_editor.value("open").toBool())
            return;
        QVariantList choices{QVariantMap{{"label", tr("Default (global model)")}, {"model", QString()}, {"provider", QString()}}};
        if (status == 200)
            for (const QJsonValue &p : QJsonDocument::fromJson(body).object().value("providers").toArray()) {
                const QJsonObject o = p.toObject();
                if (o.contains("authenticated") && !o.value("authenticated").toBool())
                    continue;
                for (const QJsonValue &m : o.value("models").toArray()) {
                    const QString model = m.isString() ? m.toString() : m.toObject().value("id").toString();
                    if (!model.isEmpty())
                        choices.append(QVariantMap{{"label", model + QStringLiteral(" · ") + o.value("name").toString(o.value("slug").toString())},
                                                   {"model", model}, {"provider", o.value("slug").toString()}});
                }
            }
        setEditor(QStringLiteral("models"), choices);
    });
    loadEditorBlueprints(profile);
}

void JobsPage::loadPageBlueprints() {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), QStringLiteral("default"));
    const int generation = m_generation;
    m_client->get(QStringLiteral("/api/cron/blueprints"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        // A failed read keeps what was known (nothing, the first time).
        if (status == 200)
            m_blueprints = Jobs::blueprintsFromJson(QJsonDocument::fromJson(body).object());
        emit stateChanged();
    });
}

void JobsPage::loadEditorBlueprints(const QString &profile) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    const int generation = m_generation;
    m_client->get(QStringLiteral("/api/cron/blueprints"), query, [this, generation, profile](int status, const QByteArray &body) {
        if (generation != m_generation || !m_editor.value("open").toBool() || m_editor.value("mode") != QLatin1String("new")
            || m_editor.value("profile").toString() != profile)
            return;
        if (status == 200)
            m_editorBlueprints = Jobs::blueprintsFromJson(QJsonDocument::fromJson(body).object());
        else if (m_editorBlueprints.isEmpty())
            m_editorBlueprints.clear();
        QVariantMap form = m_editor.value("form").toMap();
        const QString pending = m_editor.value("pendingBlueprint").toString();
        const QString key = form.value("blueprintKey").toString();
        if (!key.isEmpty()) {
            const Jobs::Blueprint *blueprint = findBlueprint(m_editorBlueprints, key);
            if (!blueprint) {
                // A blueprint this bot does not have goes back to Custom.
                form.insert(QStringLiteral("blueprintKey"), QString());
                form.insert(QStringLiteral("slots"), QVariantMap());
                m_editor.insert(QStringLiteral("form"), form);
                m_editor.insert(QStringLiteral("pendingBlueprint"), QString());
                m_editor.insert(QStringLiteral("blueprintEpoch"), m_editor.value(QStringLiteral("blueprintEpoch")).toInt() + 1);
            } else if (!pending.isEmpty() && pending == key) {
                QVariantMap slotValues;
                const QMap<QString, QString> seeded = Jobs::seededBlueprintValues(*blueprint);
                for (auto it = seeded.cbegin(); it != seeded.cend(); ++it)
                    slotValues.insert(it.key(), it.value());
                form.insert(QStringLiteral("slots"), slotValues);
                m_editor.insert(QStringLiteral("form"), form);
                m_editor.insert(QStringLiteral("pendingBlueprint"), QString());
            }
        } else {
            m_editor.insert(QStringLiteral("pendingBlueprint"), QString());
        }
        m_editor.insert(QStringLiteral("blueprints"), serializedBlueprints(m_editorBlueprints));
        emit editorChanged();
    });
}

QVariantMap JobsPage::serializedBlueprint(const Jobs::Blueprint &blueprint) const {
    QVariantMap out{{"key", blueprint.key}, {"title", blueprint.title}, {"description", blueprint.description}};
    const QMap<QString, QString> seeded = Jobs::seededBlueprintValues(blueprint);
    QVariantList fields;
    for (const Jobs::BlueprintField &field : blueprint.fields) {
        const Jobs::BlueprintControl kind = Jobs::blueprintControl(field);
        const QString control = kind == Jobs::BlueprintControl::Time ? QStringLiteral("time")
                                : kind == Jobs::BlueprintControl::Choice ? QStringLiteral("choice")
                                : kind == Jobs::BlueprintControl::Deliver ? QStringLiteral("deliver") : QStringLiteral("text");
        QVariantList choices;
        if (kind == Jobs::BlueprintControl::Choice) {
            const QString current = seeded.value(field.name);
            if (field.optional)
                choices.append(QVariantMap{{"value", QString()}, {"label", tr("None")}});
            if (!current.isEmpty() && !field.options.contains(current))
                choices.append(QVariantMap{{"value", current}, {"label", Jobs::blueprintOptionLabel(field, current)}});
            for (const QString &option : field.options)
                choices.append(QVariantMap{{"value", option}, {"label", Jobs::blueprintOptionLabel(field, option)}});
        }
        fields.append(QVariantMap{{"name", field.name},
                                  {"type", field.type},
                                  {"label", Jobs::blueprintFieldTitle(field)},
                                  {"control", control},
                                  {"optional", field.optional},
                                  {"help", Jobs::blueprintFieldHelp(field)},
                                  {"placeholder", Jobs::blueprintPlaceholder(field)},
                                  {"choices", choices}});
    }
    out.insert("fields", fields);
    QVariantMap initial;
    for (auto it = seeded.cbegin(); it != seeded.cend(); ++it)
        initial.insert(it.key(), it.value());
    out.insert("initial", initial);
    return out;
}

QVariantList JobsPage::serializedBlueprints(const QList<Jobs::Blueprint> &list) const {
    QVariantList out;
    for (const Jobs::Blueprint &blueprint : list)
        out.append(serializedBlueprint(blueprint));
    return out;
}

void JobsPage::saveBlueprint(const QString &key, const QVariantMap &slotValues) {
    const Jobs::Blueprint *found = findBlueprint(m_editorBlueprints, key);
    if (!found) {
        m_editor.insert(QStringLiteral("error"), tr("This blueprint is no longer available."));
        m_editor.insert(QStringLiteral("failedField"), QString());
        emit editorChanged();
        loadEditorBlueprints(m_editor.value("profile").toString());
        return;
    }
    const Jobs::Blueprint blueprint = *found;
    QMap<QString, QString> values;
    for (const Jobs::BlueprintField &field : blueprint.fields)
        values.insert(field.name, slotValues.value(field.name).toString().trimmed());
    if (Jobs::blueprintIncomplete(blueprint, values)) {
        m_editor.insert(QStringLiteral("error"), tr("Fill in every field."));
        m_editor.insert(QStringLiteral("failedField"), QString());
        emit editorChanged();
        return;
    }
    QJsonObject payloadValues;
    for (const Jobs::BlueprintField &field : blueprint.fields) {
        QString value = values.value(field.name);
        if (field.optional && value.isEmpty())
            continue;
        if (Jobs::blueprintControl(field) == Jobs::BlueprintControl::Time) {
            if (const auto parsed = Jobs::blueprintTime(value))
                value = Jobs::blueprintTimeValue(parsed->first, parsed->second);
        }
        payloadValues.insert(field.name, value);
    }
    const QString profile = m_editor.value("profile").toString();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    m_editor.insert(QStringLiteral("saving"), true);
    m_editor.insert(QStringLiteral("error"), QString());
    m_editor.insert(QStringLiteral("failedField"), QString());
    emit editorChanged();
    const int generation = m_generation;
    const QJsonObject body{{"blueprint", blueprint.key}, {"values", payloadValues}};
    m_client->post(QStringLiteral("/api/cron/blueprints/instantiate"), query, body,
                   [this, generation, profile, blueprint](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        if (status >= 200 && status < 300) {
            if (auto saved = Jobs::jobFromJson(QJsonDocument::fromJson(answer).object()))
                replace(*saved);
            endEdit();
            emit notice(tr("Job Created"));
            refresh();
            return;
        }
        m_editor.insert(QStringLiteral("saving"), false);
        if (status == 404) {
            m_editor.insert(QStringLiteral("error"), tr("This blueprint is no longer available."));
            m_editor.insert(QStringLiteral("failedField"), QString());
            emit editorChanged();
            loadEditorBlueprints(profile);
            return;
        }
        const QString why = Jobs::cleanFieldError(reason(status, answer).section(QLatin1Char('\n'), 0, 0).left(200));
        m_editor.insert(QStringLiteral("error"), tr("Could not save the job: %1").arg(why));
        m_editor.insert(QStringLiteral("failedField"), Jobs::blueprintFieldNamed(why, blueprint));
        emit editorChanged();
    });
}

void JobsPage::save(const QVariantMap &form) {
    if (!m_editor.value("open").toBool() || m_editor.value("saving").toBool())
        return;
    const bool editMode = m_editor.value("mode").toString() == QLatin1String("edit");
    const QString blueprintKey = form.value("blueprintKey").toString();
    if (!editMode && !blueprintKey.isEmpty()) {
        saveBlueprint(blueprintKey, form.value("slots").toMap());
        return;
    }
    const QString prompt = form.value("prompt").toString().trimmed();
    const QString schedule = Jobs::scheduleFor(frequencyFrom(form));
    const bool edit = m_editor.value("mode").toString() == QLatin1String("edit");
    const Jobs::Job *job = edit ? find(m_editor.value("key").toString()) : nullptr;
    const bool needsPrompt = !(job && Jobs::scriptOnly(*job));
    if ((needsPrompt && prompt.isEmpty()) || schedule.isEmpty()) {
        setEditor(QStringLiteral("error"), needsPrompt && prompt.isEmpty() && schedule.isEmpty() ? tr("Prompt and schedule are required.")
                                           : needsPrompt && prompt.isEmpty() ? tr("Prompt is required.") : tr("Schedule is required."));
        return;
    }
    if (edit && !job) {
        setEditor(QStringLiteral("error"), tr("This job is gone. Close and look again."));
        return;
    }
    QStringList targets;
    for (const QVariant &t : form.value("deliver").toList())
        if (!t.toString().isEmpty() && !targets.contains(t.toString()))
            targets << t.toString();
    // Run History Only is its own choice: any other place clears it.
    if (targets.size() > 1)
        targets.removeAll(QStringLiteral("local"));
    const QString deliver = targets.isEmpty() ? QStringLiteral("local") : targets.join(QLatin1Char(','));
    const QString name = form.value("name").toString().trimmed();
    const QString model = form.value("model").toString(), provider = form.value("provider").toString();

    QJsonObject body;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_editor.value("profile").toString());
    if (!edit) {
        body = {{"prompt", prompt}, {"schedule", schedule}, {"deliver", deliver}};
        if (!name.isEmpty())
            body.insert("name", name);
        if (!model.isEmpty()) {
            body.insert("model", model);
            body.insert("provider", provider);
        }
    } else {
        // Only what changed: a schedule sent again moves the next run (3x-jobs D-J1).
        QJsonObject updates;
        if (name != job->name.trimmed())
            updates.insert("name", name);
        if (needsPrompt && prompt != job->prompt.trimmed())
            updates.insert("prompt", prompt);
        const QString before = !job->schedule.expr.isEmpty() ? job->schedule.expr : job->scheduleDisplay;
        if (schedule != before.trimmed())
            updates.insert("schedule", schedule);
        if (deliver != (job->deliver.isEmpty() ? QStringLiteral("local") : job->deliver))
            updates.insert("deliver", deliver);
        if (model != job->model || provider != job->provider) {
            updates.insert("model", model.isEmpty() ? QJsonValue() : QJsonValue(model));
            updates.insert("provider", model.isEmpty() ? QJsonValue() : QJsonValue(provider));
        }
        if (updates.isEmpty()) {
            endEdit();
            return;
        }
        body = {{"updates", updates}};
    }
    m_editor.insert(QStringLiteral("saving"), true);
    m_editor.insert(QStringLiteral("error"), QString());
    emit editorChanged();
    const int generation = m_generation;
    auto done = [this, edit, generation](int status, const QByteArray &answer) {
        if (generation != m_generation)
            return;
        if (status < 200 || status >= 300) {
            // The sheet stays, with everything typed; the gateway's reason, its first line.
            const QString why = reason(status, answer).section(QLatin1Char('\n'), 0, 0).left(200);
            m_editor.insert(QStringLiteral("saving"), false);
            m_editor.insert(QStringLiteral("error"), tr("Could not save the job: %1").arg(why));
            emit editorChanged();
            return;
        }
        if (auto saved = Jobs::jobFromJson(QJsonDocument::fromJson(answer).object()); saved && edit)
            replace(*saved);
        endEdit();
        emit notice(edit ? tr("Job Saved") : tr("Job Created"));
        refresh();
    };
    if (edit)
        m_client->send("PUT", path(*job), query, body, done);
    else
        m_client->post(QStringLiteral("/api/cron/jobs"), query, body, done);
}

// ---- Cron Inbox (Hermes v0.23.6): scheduled job runs filed by deliver=inbox.

QVariantList JobsPage::inboxItems() const {
    const qint64 nowMs = m_now().toMSecsSinceEpoch();
    QVariantList out;
    for (const CronInbox::Item &item : m_inbox) {
        out.append(QVariantMap{{"sessionId", item.sessionId},
                               {"jobId", item.jobId},
                               {"jobName", item.jobName},
                               {"deliveredAt", item.deliveredAt},
                               {"preview", item.preview},
                               {"unread", item.unread},
                               {"running", item.running},
                               {"profile", item.profile},
                               {"time", CronInbox::relativeTime(item.deliveredAt, nowMs)}});
    }
    return out;
}

void JobsPage::setInboxFilter(const QString &filter) {
    const QString chosen = filter == QLatin1String("unread") ? QStringLiteral("unread") : QStringLiteral("all");
    if (chosen == m_inboxFilter)
        return;
    m_inboxFilter = chosen;
    emit inboxChanged();
}

void JobsPage::openInbox() {
    if (!m_inboxShown) {
        m_inboxShown = true;
        emit inboxChanged();
    }
    refreshInbox();
}

void JobsPage::closeInbox() {
    if (!m_inboxShown)
        return;
    m_inboxShown = false;
    emit inboxChanged();
}

void JobsPage::refreshInbox() {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    m_inboxLoading = true;
    const int generation = ++m_inboxGeneration;
    emit inboxChanged();
    QJsonObject params{{"limit", 200}};
    m_client->call(QStringLiteral("inbox.list"), params, [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_inboxGeneration)
            return;
        m_inboxLoading = false;
        if (!error.isEmpty()) {
            if (error.value("code").toInt() == -32601) {
                // An older gateway has no inbox: hide it with no error.
                m_inboxSupported = false;
                m_inbox.clear();
                m_inboxUnread = 0;
                m_inboxError.clear();
            } else {
                const QString why = error.value("message").toString();
                m_inboxError = why.isEmpty() ? tr("The gateway couldn’t load the inbox.") : why;
            }
            emit inboxChanged();
            return;
        }
        m_inboxSupported = true;
        m_inboxError.clear();
        applyInboxPage(CronInbox::pageFromJson(result.toObject()));
        emit inboxChanged();
    }, 10000);
}

void JobsPage::applyInboxPage(const CronInbox::Page &page) {
    QList<CronInbox::Item> merged = page.items;
    int delta = 0;
    for (CronInbox::Item &item : merged) {
        const auto pending = m_pendingReads.constFind(item.sessionId);
        if (pending != m_pendingReads.cend() && item.unread != pending->unread) {
            delta += pending->unread ? 1 : -1;
            item.unread = pending->unread;
        }
    }
    m_inbox = merged;
    m_inboxUnread = qMax(0, page.unreadCount + delta);
}

void JobsPage::applyInboxUnread(const QString &sessionId, bool unread) {
    for (CronInbox::Item &item : m_inbox) {
        if (item.sessionId != sessionId)
            continue;
        if (item.unread == unread)
            return;
        const bool was = item.unread;
        item.unread = unread;
        m_inboxUnread = qMax(0, m_inboxUnread + (unread ? 1 : -1));
        Q_UNUSED(was);
        return;
    }
}

void JobsPage::setInboxItemRead(const QString &sessionId, bool read) {
    if (sessionId.isEmpty())
        return;
    const bool targetUnread = !read;
    CronInbox::Item *found = nullptr;
    for (CronInbox::Item &item : m_inbox)
        if (item.sessionId == sessionId) {
            found = &item;
            break;
        }
    const bool hadPrior = found != nullptr;
    const bool priorUnread = hadPrior ? found->unread : false;
    const QString profile = hadPrior ? found->profile : QStringLiteral("default");
    const int token = ++m_nextReadToken;
    m_pendingReads.insert(sessionId, {targetUnread, token});
    applyInboxUnread(sessionId, targetUnread);
    emit inboxChanged();

    QJsonObject params{{"session_id", sessionId}, {"read", read}};
    if (!profile.isEmpty() && profile != QLatin1String("all"))
        params.insert("profile", profile);
    m_client->call(QStringLiteral("inbox.read"), params, [this, sessionId, read, targetUnread, token, hadPrior, priorUnread](const QJsonValue &result, const QJsonObject &error) {
        const auto pending = m_pendingReads.constFind(sessionId);
        if (pending == m_pendingReads.cend() || pending->token != token)
            return;
        m_pendingReads.remove(sessionId);
        if (!error.isEmpty()) {
            if (hadPrior)
                applyInboxUnread(sessionId, priorUnread);
            emit inboxChanged();
            return;
        }
        const QJsonObject answer = result.toObject();
        applyInboxUnread(answer.value("session_id").toString(sessionId),
                         answer.contains("unread") ? answer.value("unread").toBool(!read) : targetUnread);
        emit inboxChanged();
    }, 10000);
}

void JobsPage::openInboxItem(const QString &sessionId) {
    const CronInbox::Item *found = nullptr;
    for (const CronInbox::Item &item : m_inbox)
        if (item.sessionId == sessionId) {
            found = &item;
            break;
        }
    if (!found)
        return;
    const CronInbox::Item item = *found;
    if (item.unread)
        setInboxItemRead(sessionId, true);
    emit openInboxChat(item.profile, item.sessionId, item.jobName, item.running);
}
