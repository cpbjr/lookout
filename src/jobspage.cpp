// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "jobspage.h"

#include <QJsonDocument>
#include <QUrlQuery>
#include <algorithm>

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
}

void JobsPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    m_minute.stop();
    m_backstop.stop();
    m_soon.stop();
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
    if (m_shown)
        refresh();
    else
        m_dirty = true;
}

void JobsPage::reset() {
    ++m_generation;
    m_jobs.clear();
    m_busy.clear();
    m_open.clear();
    m_error.clear();
    m_loading = false;
    m_dirty = true;
    m_runs.set({});
    redraw();
    emit stateChanged();
    emit detailChanged();
}

void JobsPage::refresh() {
    if (m_client->status() != GatewayClient::Status::Connected)
        return;
    m_dirty = false;
    m_loading = true;
    emit stateChanged();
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
                emit notice(tr("Couldn’t refresh. Showing what was saved."));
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
