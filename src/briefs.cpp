// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "briefs.h"

#include "cron.h"
#include "gatewayclient.h"
#include "jobs.h"
#include "transcript.h"
#include "voicerecord.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace Briefs {

namespace {
QString normalise(const QString &text) {
    QString out;
    out.reserve(text.size());
    bool space = true;
    for (const QChar c : text) {
        if (c.isSpace()) {
            if (!space)
                out += QLatin1Char(' ');
            space = true;
        } else {
            out += c.toLower();
            space = false;
        }
    }
    if (out.endsWith(QLatin1Char(' ')))
        out.chop(1);
    return out;
}
} // namespace

bool quietPeers(const QString &a, const QString &b) {
    const QString na = normalise(a), nb = normalise(b);
    if (na.isEmpty() && nb.isEmpty())
        return true;
    if (na.isEmpty() || nb.isEmpty())
        return false;
    if (na == nb)
        return true;
    const qsizetype shortest = std::min(na.size(), nb.size()), longest = std::max(na.size(), nb.size());
    if (double(shortest) / double(longest) < 0.75 && longest - shortest > 24)
        return false;
    qsizetype shared = 0;
    while (shared < shortest && na.at(shared) == nb.at(shared))
        ++shared;
    const qsizetype needed = std::min<qsizetype>(24, qsizetype(std::ceil(double(shortest) * 0.6)));
    return shared >= std::max<qsizetype>(1, needed);
}

QList<Row> collapse(const QList<Entry> &entries) {
    QList<Row> rows;
    for (int i = 0; i < entries.size();) {
        Row row{{entries.at(i)}};
        int j = i + 1;
        while (j < entries.size() && quietPeers(entries.at(i).body, entries.at(j).body))
            row.entries << entries.at(j++);
        rows << row;
        i = j;
    }
    return rows;
}

QString reportFromRows(const QJsonArray &rows) {
    const QList<Transcript::Entry> entries = Transcript::fromRows(rows);
    for (auto it = entries.crbegin(); it != entries.crend(); ++it) {
        if (it->kind != QLatin1String("assistant") && it->kind != QLatin1String("cron"))
            continue;
        // A turn can run across rows: a silent one at the end says nothing.
        QStringList kept;
        for (const QString &part : it->text.split(QStringLiteral("\n\n")))
            if (!part.trimmed().isEmpty() && !VoiceRecord::isSilence(part.trimmed()))
                kept << part.trimmed();
        if (!kept.isEmpty())
            return kept.join(QStringLiteral("\n\n"));
    }
    return {};
}

} // namespace Briefs

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(BriefsPage)
};
} // namespace

BriefsPage::BriefsPage(GatewayClient *client, QObject *parent) : QObject(parent), m_client(client) {}

void BriefsPage::show() {
    if (!m_shown) {
        m_shown = true;
        emit shownChanged();
    }
    refresh();
}

void BriefsPage::hide() {
    if (!m_shown)
        return;
    m_shown = false;
    emit shownChanged();
}

void BriefsPage::reset() {
    ++m_generation;
    m_entries.clear();
    m_seen.clear();
    m_seenSet.clear();
    m_seenLoaded = false;
    m_loading = false;
    m_error.clear();
    m_waiting = 0;
    emit changed();
}

QString BriefsPage::seenKey() const {
    const QUrl base = m_client->base();
    return QStringLiteral("briefs/seen/") + QString::fromLatin1(QUrl::toPercentEncoding(base.host() + QLatin1Char(':')
                                                                                           + QString::number(base.port(0))));
}

void BriefsPage::loadSeen() {
    if (m_seenLoaded)
        return;
    m_seenLoaded = true;
    QSettings settings;
    m_firstSync = !settings.contains(seenKey());
    m_seen = settings.value(seenKey()).toStringList();
    m_seenSet = QSet<QString>(m_seen.cbegin(), m_seen.cend());
}

void BriefsPage::saveSeen() {
    QSettings settings;
    settings.setValue(seenKey(), m_seen);
}

void BriefsPage::addSeen(const QString &id) {
    if (m_seenSet.contains(id))
        return;
    m_seen << id;
    m_seenSet.insert(id);
    while (m_seen.size() > Briefs::MaxSeen)
        m_seenSet.remove(m_seen.takeFirst());
}

void BriefsPage::refresh() {
    if (m_loading)
        return;
    loadSeen();
    m_loading = true;
    m_error.clear();
    emit changed();
    const int generation = ++m_generation;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), QStringLiteral("all"));
    m_client->get(QStringLiteral("/api/cron/jobs"), query, [this, generation](int status, const QByteArray &body) {
        if (generation != m_generation)
            return;
        if (status != 200) {
            m_loading = false;
            m_error = m_entries.isEmpty() ? Words::tr("The gateway’s scheduled jobs couldn’t be read.") : QString();
            emit changed();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        QList<Jobs::Job> jobs = Jobs::jobsFromJson(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()));
        // The jobs that ran last come first; those that never ran have nothing to show.
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const Jobs::Job &j) { return j.lastRunAt.isEmpty(); }), jobs.end());
        std::sort(jobs.begin(), jobs.end(), [](const Jobs::Job &a, const Jobs::Job &b) { return a.lastRunAt > b.lastRunAt; });
        QList<std::pair<QString, QString>> wanted;
        m_titles.clear();
        for (const Jobs::Job &job : std::as_const(jobs)) {
            if (wanted.size() >= Briefs::MaxJobs)
                break;
            const QString path = QStringLiteral("/api/cron/jobs/") + QString::fromLatin1(QUrl::toPercentEncoding(job.id)) + QStringLiteral("/runs");
            m_titles.insert(path + QLatin1Char('|') + job.owner(), Cron::jobName(Jobs::title(job), QString()));
            wanted.append({path, job.owner()});
        }
        readRuns(wanted, generation);
    });
}

void BriefsPage::readRuns(const QList<std::pair<QString, QString>> &jobs, int generation) {
    m_waiting = int(jobs.size());
    if (m_waiting == 0) {
        readFull(generation);
        return;
    }
    for (const auto &[path, owner] : jobs) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("limit"), QString::number(Briefs::MaxRunsPerJob));
        query.addQueryItem(QStringLiteral("profile"), owner);
        const QString title = m_titles.value(path + QLatin1Char('|') + owner);
        m_client->get(path, query, [this, generation, owner = owner, title](int status, const QByteArray &body) {
            if (generation != m_generation)
                return;
            if (status == 200)
                for (const Jobs::Run &run : Jobs::runsFromJson(QJsonDocument::fromJson(body).isArray()
                                                                   ? QJsonValue(QJsonDocument::fromJson(body).array())
                                                                   : QJsonValue(QJsonDocument::fromJson(body).object()))) {
                    if (run.id.isEmpty() || run.active)
                        continue;
                    const QString profile = run.profile.isEmpty() ? owner : run.profile;
                    const QString id = profile + QLatin1Char('|') + run.id;
                    Briefs::Entry entry = m_entries.value(id);
                    entry.id = id;
                    entry.job = title;
                    entry.at = run.startedAt > 0 ? run.startedAt : run.lastActive;
                    entry.profile = profile;
                    entry.session = run.id;
                    if (!entry.full) {
                        const auto wrapped = Cron::parse(run.preview);
                        entry.body = wrapped ? wrapped->body : run.preview.trimmed();
                    }
                    m_entries.insert(id, entry);
                    if (m_firstSync)
                        addSeen(id);
                }
            if (--m_waiting == 0)
                readFull(generation);
        });
    }
}

void BriefsPage::readFull(int generation) {
    // The newest runs' whole reports: each run is a chat of its own, and its last words are the report.
    QList<Briefs::Entry> newest = m_entries.values();
    std::sort(newest.begin(), newest.end(), [](const Briefs::Entry &a, const Briefs::Entry &b) { return a.at > b.at; });
    QList<Briefs::Entry> wanted;
    for (const Briefs::Entry &e : std::as_const(newest))
        if (!e.full && wanted.size() < Briefs::MaxFullBodies)
            wanted << e;
    if (m_firstSync) {
        m_firstSync = false;
        saveSeen();
    }
    m_waiting = int(wanted.size());
    if (m_waiting == 0) {
        m_loading = false;
        emit changed();
        return;
    }
    emit changed();
    for (const Briefs::Entry &e : std::as_const(wanted)) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("limit"), QStringLiteral("20"));
        query.addQueryItem(QStringLiteral("profile"), e.profile);
        const QString path = QStringLiteral("/api/sessions/%1/messages").arg(QString::fromLatin1(QUrl::toPercentEncoding(e.session)));
        m_client->get(path, query, [this, generation, id = e.id](int status, const QByteArray &body) {
            if (generation != m_generation)
                return;
            if (status == 200 && m_entries.contains(id)) {
                const QString report = Briefs::reportFromRows(QJsonDocument::fromJson(body).object().value("messages").toArray());
                Briefs::Entry &entry = m_entries[id];
                if (!report.isEmpty())
                    entry.body = report;
                entry.full = true;
            }
            if (--m_waiting == 0) {
                m_loading = false;
                emit changed();
            }
        });
    }
}

QVariantList BriefsPage::groups() const {
    QHash<QString, QList<Briefs::Entry>> byJob;
    for (const Briefs::Entry &e : m_entries)
        byJob[e.job].append(e);
    QList<std::pair<double, QString>> order;
    for (auto it = byJob.begin(); it != byJob.end(); ++it) {
        std::sort(it->begin(), it->end(), [](const Briefs::Entry &a, const Briefs::Entry &b) { return a.at > b.at; });
        order.append({it->first().at, it.key()});
    }
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first || (a.first == b.first && a.second < b.second); });
    const QDateTime now = m_now();
    const auto when = [&](double at) {
        return at > 0 ? Jobs::relativeDateTime(QDateTime::fromMSecsSinceEpoch(qint64(at * 1000), m_zone), now, m_zone) : QString();
    };
    const auto entryMap = [&](const Briefs::Entry &e) {
        return QVariantMap{{"id", e.id}, {"when", when(e.at)}, {"body", Transcript::prepareMarkdown(e.body)},
                           {"full", e.full}, {"unread", !m_seenSet.contains(e.id)}};
    };
    QVariantList out;
    for (const auto &[latest, job] : std::as_const(order)) {
        const QList<Briefs::Entry> &entries = byJob.value(job);
        int unread = 0;
        for (const Briefs::Entry &e : entries)
            unread += m_seenSet.contains(e.id) ? 0 : 1;
        QVariantList rows;
        for (const Briefs::Row &row : Briefs::collapse(entries)) {
            if (row.entries.size() == 1) {
                rows << QVariantMap{{"digest", false}, {"entry", entryMap(row.entries.first())}};
                continue;
            }
            const QString key = job + QLatin1Char('|') + row.entries.first().id + QLatin1Char('|') + row.entries.last().id;
            QVariantList list;
            for (const Briefs::Entry &e : row.entries)
                list << entryMap(e);
            rows << QVariantMap{{"digest", true}, {"key", key}, {"open", m_openDigests.contains(key)},
                                {"summary", Words::tr("%1 · %n runs · quiet", nullptr, int(row.entries.size())).arg(job)},
                                {"when", when(row.entries.first().at)}, {"entries", list}};
        }
        out << QVariantMap{{"job", job}, {"unread", unread}, {"when", when(latest)}, {"collapsed", m_collapsed.contains(job)},
                           {"rows", rows}};
    }
    return out;
}

int BriefsPage::unread() const {
    int count = 0;
    for (const Briefs::Entry &e : m_entries)
        count += m_seenSet.contains(e.id) ? 0 : 1;
    return count;
}

void BriefsPage::toggleJob(const QString &job) {
    if (!m_collapsed.remove(job))
        m_collapsed.insert(job);
    emit changed();
}

void BriefsPage::toggleDigest(const QString &key) {
    if (!m_openDigests.remove(key))
        m_openDigests.insert(key);
    emit changed();
}

void BriefsPage::markRead(const QString &id) {
    if (!m_entries.contains(id) || m_seenSet.contains(id))
        return;
    addSeen(id);
    saveSeen();
    emit changed();
}

void BriefsPage::markJobRead(const QString &job) {
    bool any = false;
    for (const Briefs::Entry &e : std::as_const(m_entries))
        if (e.job == job && !m_seenSet.contains(e.id)) {
            addSeen(e.id);
            any = true;
        }
    if (any) {
        saveSeen();
        emit changed();
    }
}

void BriefsPage::markAllRead() {
    bool any = false;
    for (const Briefs::Entry &e : std::as_const(m_entries))
        if (!m_seenSet.contains(e.id)) {
            addSeen(e.id);
            any = true;
        }
    if (any) {
        saveSeen();
        emit changed();
    }
}

void BriefsPage::openRun(const QString &id) {
    const auto found = m_entries.constFind(id);
    if (found == m_entries.cend())
        return;
    markRead(id);
    emit openChat(found->profile, found->session);
}
