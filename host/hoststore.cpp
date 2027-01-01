// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hoststore.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace {
double now() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }
} // namespace

HostStore::~HostStore() {
    if (!m_name.isEmpty()) {
        QSqlDatabase::database(m_name, false).close();
        QSqlDatabase::removeDatabase(m_name);
    }
}

QSqlDatabase HostStore::db() const { return QSqlDatabase::database(m_name, false); }

bool HostStore::open(const QString &file, QString *error) {
    m_name = QStringLiteral("lookout-host-") + QUuid::createUuid().toString(QUuid::Id128);
    const bool fresh = !QFile::exists(file);
    if (fresh) {
        // Made 0600 before SQLite writes to it; its journal files take the same.
        QFile made(file);
        if (!made.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner)) {
            *error = made.errorString();
            return false;
        }
    }
    QSqlDatabase d = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
    d.setDatabaseName(file);
    if (!d.open()) {
        *error = d.lastError().text();
        return false;
    }
    QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
    QSqlQuery q(d);
    q.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    q.exec(QStringLiteral("PRAGMA user_version"));
    const int version = q.next() ? q.value(0).toInt() : 0;
    if (version > Version) {
        *error = QStringLiteral("This file was made by a newer Lookout.");
        d.close();
        return false;
    }
    if (version < 1) {
        if (!fresh && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v") + QString::number(version));
        d.transaction();
        const QStringList steps{
            QStringLiteral("CREATE TABLE IF NOT EXISTS bots (name TEXT PRIMARY KEY, display_name TEXT, provider TEXT, base_url TEXT, "
                           "model TEXT, created REAL)"),
            QStringLiteral("CREATE TABLE IF NOT EXISTS chats (id TEXT PRIMARY KEY, profile TEXT NOT NULL, title TEXT, hidden INTEGER DEFAULT 0, "
                           "archived INTEGER DEFAULT 0, pinned INTEGER DEFAULT 0, started REAL, last_active REAL)"),
            QStringLiteral("CREATE TABLE IF NOT EXISTS rows (id INTEGER PRIMARY KEY AUTOINCREMENT, chat_id TEXT NOT NULL, role TEXT, "
                           "content TEXT, timestamp REAL)"),
            QStringLiteral("CREATE INDEX IF NOT EXISTS rows_by_chat ON rows (chat_id, id)"),
            QStringLiteral("PRAGMA user_version = 1")};
        for (const QString &s : steps)
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 2) {
        // Tool steps: an assistant row's calls, and a tool row's call and tool.
        if (version == 1 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v1"));
        d.transaction();
        for (const QString &s : {QStringLiteral("ALTER TABLE rows ADD COLUMN tool_calls TEXT"), QStringLiteral("ALTER TABLE rows ADD COLUMN tool_call_id TEXT"),
                                 QStringLiteral("ALTER TABLE rows ADD COLUMN tool_name TEXT"), QStringLiteral("PRAGMA user_version = 2")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 3) {
        if (version >= 1 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v") + QString::number(std::max(version, 2)));
        d.transaction();
        for (const QString &s : {QStringLiteral("ALTER TABLE chats ADD COLUMN app_token TEXT"), QStringLiteral("PRAGMA user_version = 3")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 4) {
        if (version == 3 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v3"));
        d.transaction();
        for (const QString &s : {QStringLiteral("CREATE TABLE IF NOT EXISTS always_allowed (bot TEXT NOT NULL, tool TEXT NOT NULL, what TEXT NOT NULL, "
                                                "created REAL, PRIMARY KEY (bot, tool, what))"),
                                 QStringLiteral("PRAGMA user_version = 4")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 5) {
        if (version == 4 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v4"));
        d.transaction();
        for (const QString &s : {QStringLiteral("CREATE TABLE IF NOT EXISTS jobs (id TEXT PRIMARY KEY, bot TEXT NOT NULL, name TEXT, prompt TEXT, "
                                                "schedule TEXT, model TEXT, provider TEXT, enabled INTEGER DEFAULT 1, created REAL, next_run REAL, "
                                                "last_run REAL, last_status TEXT, last_error TEXT)"),
                                 QStringLiteral("ALTER TABLE chats ADD COLUMN job_id TEXT"), QStringLiteral("PRAGMA user_version = 5")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 6) {
        if (version == 5 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v5"));
        d.transaction();
        for (const QString &s : {QStringLiteral("ALTER TABLE bots ADD COLUMN meta TEXT"), QStringLiteral("ALTER TABLE bots ADD COLUMN soul TEXT"),
                                 QStringLiteral("ALTER TABLE bots ADD COLUMN description TEXT"), QStringLiteral("PRAGMA user_version = 6")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 7) {
        if (version == 6 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v6"));
        d.transaction();
        for (const QString &s : {QStringLiteral("ALTER TABLE bots ADD COLUMN notes TEXT"), QStringLiteral("PRAGMA user_version = 7")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 8) {
        if (version == 7 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v7"));
        d.transaction();
        for (const QString &s : {QStringLiteral("CREATE TABLE IF NOT EXISTS spend (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, "
                                                "bot TEXT NOT NULL, chat TEXT, model TEXT NOT NULL, input INTEGER NOT NULL DEFAULT 0, "
                                                "output INTEGER NOT NULL DEFAULT 0, cached INTEGER NOT NULL DEFAULT 0, cost REAL, "
                                                "source TEXT NOT NULL, guarded INTEGER NOT NULL DEFAULT 0)"),
                                 QStringLiteral("CREATE INDEX IF NOT EXISTS spend_at ON spend (at)"),
                                 QStringLiteral("CREATE TABLE IF NOT EXISTS prices (model TEXT PRIMARY KEY, input REAL NOT NULL, "
                                                "output REAL NOT NULL, cached REAL)"),
                                 QStringLiteral("CREATE TABLE IF NOT EXISTS limits (bot TEXT PRIMARY KEY, daily REAL, monthly REAL)"),
                                 QStringLiteral("CREATE TABLE IF NOT EXISTS spend_meta (revision INTEGER NOT NULL)"),
                                 QStringLiteral("INSERT INTO spend_meta VALUES (1)"), QStringLiteral("PRAGMA user_version = 8")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 9) {
        if (version == 8 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v8"));
        d.transaction();
        for (const QString &s : {QStringLiteral("CREATE TABLE IF NOT EXISTS taskdocs (id TEXT PRIMARY KEY, kind TEXT NOT NULL, data TEXT NOT NULL, "
                                                "created INTEGER NOT NULL)"),
                                 QStringLiteral("CREATE TABLE IF NOT EXISTS documents (name TEXT PRIMARY KEY, value TEXT NOT NULL)"),
                                 QStringLiteral("PRAGMA user_version = 9")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    if (version < 10) {
        if (version == 9 && QFileInfo(file).size() > 0)
            QFile::copy(file, file + QStringLiteral(".v9"));
        d.transaction();
        for (const QString &s : {QStringLiteral("ALTER TABLE bots ADD COLUMN access TEXT NOT NULL DEFAULT 'ask'"),
                                 QStringLiteral("ALTER TABLE bots ADD COLUMN auto_approve INTEGER NOT NULL DEFAULT 0"),
                                 QStringLiteral("PRAGMA user_version = 10")})
            if (!q.exec(s)) {
                *error = q.lastError().text();
                d.rollback();
                return false;
            }
        d.commit();
    }
    // A request cut off when the host stopped may have been charged: it counts as unknown, never as free.
    q.exec(QStringLiteral("UPDATE spend SET source = 'unknown' WHERE source = 'pending'"));
    return true;
}

bool HostStore::isAllowed(const QString &bot, const QString &tool, const QString &what) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM always_allowed WHERE bot = ? AND tool = ? AND what = ?"));
    q.addBindValue(bot);
    q.addBindValue(tool);
    q.addBindValue(what);
    return q.exec() && q.next();
}

bool HostStore::allow(const QString &bot, const QString &tool, const QString &what) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO always_allowed (bot, tool, what, created) VALUES (?, ?, ?, ?)"));
    q.addBindValue(bot);
    q.addBindValue(tool);
    q.addBindValue(what);
    q.addBindValue(double(QDateTime::currentSecsSinceEpoch()));
    return q.exec();
}

bool HostStore::disallow(const QString &bot, const QString &tool, const QString &what) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM always_allowed WHERE bot = ? AND tool = ? AND what = ?"));
    q.addBindValue(bot);
    q.addBindValue(tool);
    q.addBindValue(what);
    return q.exec() && q.numRowsAffected() > 0;
}

QList<HostStore::Allowed> HostStore::allowed() const {
    QSqlQuery q(db());
    QList<Allowed> out;
    if (q.exec(QStringLiteral("SELECT bot, tool, what, created FROM always_allowed ORDER BY created DESC")))
        while (q.next())
            out << Allowed{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toDouble()};
    return out;
}

namespace {
HostStore::Job jobOf(const QSqlQuery &q) {
    HostStore::Job j;
    j.id = q.value(0).toString();
    j.bot = q.value(1).toString();
    j.name = q.value(2).toString();
    j.prompt = q.value(3).toString();
    j.schedule = q.value(4).toString();
    j.model = q.value(5).toString();
    j.provider = q.value(6).toString();
    j.enabled = q.value(7).toBool();
    j.created = q.value(8).toDouble();
    j.next = q.value(9).toDouble();
    j.last = q.value(10).toDouble();
    j.lastStatus = q.value(11).toString();
    j.lastError = q.value(12).toString();
    return j;
}
const char *JobColumns = "id, bot, name, prompt, schedule, model, provider, enabled, created, next_run, last_run, last_status, last_error";
} // namespace

QList<HostStore::Job> HostStore::jobs(const QString &bot) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM jobs %2 ORDER BY created").arg(QLatin1String(JobColumns), bot.isEmpty() ? QString() : QStringLiteral("WHERE bot = ?")));
    if (!bot.isEmpty())
        q.addBindValue(bot);
    QList<Job> out;
    if (q.exec())
        while (q.next())
            out << jobOf(q);
    return out;
}

std::optional<HostStore::Job> HostStore::job(const QString &id) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM jobs WHERE id = ?").arg(QLatin1String(JobColumns)));
    q.addBindValue(id);
    if (q.exec() && q.next())
        return jobOf(q);
    return std::nullopt;
}

bool HostStore::saveJob(const Job &j) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO jobs (%1) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)").arg(QLatin1String(JobColumns)));
    for (const QVariant &v : {QVariant(j.id), QVariant(j.bot), QVariant(j.name), QVariant(j.prompt), QVariant(j.schedule), QVariant(j.model),
                              QVariant(j.provider), QVariant(j.enabled ? 1 : 0), QVariant(j.created), QVariant(j.next), QVariant(j.last),
                              QVariant(j.lastStatus), QVariant(j.lastError)})
        q.addBindValue(v);
    return q.exec();
}

bool HostStore::removeJob(const QString &id) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM jobs WHERE id = ?"));
    q.addBindValue(id);
    return q.exec();
}

void HostStore::setChatJob(const QString &chat, const QString &job) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE chats SET job_id = ? WHERE id = ?"));
    q.addBindValue(job);
    q.addBindValue(chat);
    q.exec();
}

QJsonArray HostStore::jobRuns(const QString &job, int limit) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT id FROM chats WHERE job_id = ? ORDER BY started DESC LIMIT ?"));
    q.addBindValue(job);
    q.addBindValue(limit);
    QJsonArray out;
    if (q.exec())
        while (q.next())
            out << chat(q.value(0).toString());
    return out;
}

QString HostStore::appToken(const QString &chat) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT app_token FROM chats WHERE id = ?"));
    q.addBindValue(chat);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

void HostStore::setAppToken(const QString &chat, const QString &token) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE chats SET app_token = ? WHERE id = ?"));
    q.addBindValue(token);
    q.addBindValue(chat);
    q.exec();
}

QList<HostStore::Bot> HostStore::bots() const {
    QList<Bot> out;
    QSqlQuery q(db());
    q.exec(QStringLiteral("SELECT name, display_name, provider, base_url, model, meta, soul, description, notes, access, auto_approve "
                          "FROM bots ORDER BY created, name"));
    while (q.next()) {
        Bot b{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(), q.value(4).toString(),
              QJsonDocument::fromJson(q.value(5).toString().toUtf8()).object(), q.value(6).toString(), q.value(7).toString(),
              q.value(8).toString()};
        const QString access = q.value(9).toString();
        b.access = access == u"folder" || access == u"full" ? access : QStringLiteral("ask");
        // A grant stands only beside Full access.
        b.autoApprove = b.access == u"full" && q.value(10).toInt() == 1;
        out << b;
    }
    return out;
}

std::optional<HostStore::Bot> HostStore::bot(const QString &name) const {
    for (const Bot &b : bots())
        if (b.name == name)
            return b;
    return std::nullopt;
}

bool HostStore::saveBot(const Bot &b) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT INTO bots (name, display_name, provider, base_url, model, created) VALUES (?, ?, ?, ?, ?, ?) "
                             "ON CONFLICT(name) DO UPDATE SET display_name = excluded.display_name, provider = excluded.provider, "
                             "base_url = excluded.base_url, model = excluded.model"));
    q.addBindValue(b.name);
    q.addBindValue(b.displayName);
    q.addBindValue(b.provider);
    q.addBindValue(b.baseUrl);
    q.addBindValue(b.model);
    q.addBindValue(now());
    return q.exec();
}

bool HostStore::removeBot(const QString &name) {
    if (bots().size() <= 1)
        return false; // there is always one Bot
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM bots WHERE name = ?"));
    q.addBindValue(name);
    if (!q.exec() || q.numRowsAffected() == 0)
        return false;
    // Its chats, jobs and Always Allow rules go with it; its folder stays, with your files.
    QStringList gone;
    q.prepare(QStringLiteral("SELECT id FROM chats WHERE profile = ?"));
    q.addBindValue(name);
    if (q.exec())
        while (q.next())
            gone << q.value(0).toString();
    for (const QString &chat : std::as_const(gone))
        removeChat(chat);
    // Its spending still counts toward the shared limits, never toward a new Bot that takes its name.
    for (const char *sql : {"DELETE FROM jobs WHERE bot = ?", "DELETE FROM always_allowed WHERE bot = ?", "DELETE FROM limits WHERE bot = ?",
                            "UPDATE spend SET bot = '#gone' WHERE bot = ?"}) {
        q.prepare(QLatin1String(sql));
        q.addBindValue(name);
        q.exec();
    }
    return true;
}

bool HostStore::setBotDetails(const QString &name, const QJsonObject &meta, const QString &soul, const QString &description) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE bots SET meta = ?, soul = ?, description = ? WHERE name = ?"));
    q.addBindValue(QString::fromUtf8(QJsonDocument(meta).toJson(QJsonDocument::Compact)));
    q.addBindValue(soul);
    q.addBindValue(description);
    q.addBindValue(name);
    return q.exec() && q.numRowsAffected() > 0;
}

bool HostStore::setBotAccess(const QString &name, const QString &access, bool autoApprove) {
    if (access != u"ask" && access != u"folder" && access != u"full")
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE bots SET access = ?, auto_approve = ? WHERE name = ?"));
    q.addBindValue(access);
    q.addBindValue(autoApprove && access == u"full" ? 1 : 0);
    q.addBindValue(name);
    return q.exec() && q.numRowsAffected() > 0;
}

void HostStore::clearAutoApprovals() {
    QSqlQuery q(db());
    q.exec(QStringLiteral("UPDATE bots SET auto_approve = 0"));
}

bool HostStore::setBotNotes(const QString &name, const QString &notes) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE bots SET notes = ? WHERE name = ?"));
    q.addBindValue(notes);
    q.addBindValue(name);
    return q.exec() && q.numRowsAffected() > 0;
}

bool HostStore::renameBot(const QString &from, const QString &to) {
    if (!bot(from) || bot(to))
        return false;
    QSqlDatabase d = db();
    d.transaction();
    QSqlQuery q(d);
    for (const char *sql : {"UPDATE bots SET name = ? WHERE name = ?", "UPDATE chats SET profile = ? WHERE profile = ?",
                            "UPDATE jobs SET bot = ? WHERE bot = ?", "UPDATE always_allowed SET bot = ? WHERE bot = ?",
                            "UPDATE spend SET bot = ? WHERE bot = ?", "UPDATE limits SET bot = ? WHERE bot = ?"}) {
        q.prepare(QLatin1String(sql));
        q.addBindValue(to);
        q.addBindValue(from);
        if (!q.exec()) {
            d.rollback();
            return false;
        }
    }
    return d.commit();
}

QJsonObject HostStore::chat(const QString &id) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT c.id, c.profile, c.title, c.hidden, c.archived, c.pinned, c.started, c.last_active, "
                             "(SELECT COUNT(*) FROM rows r WHERE r.chat_id = c.id), "
                             "(SELECT content FROM rows r WHERE r.chat_id = c.id AND r.role = 'user' ORDER BY r.id LIMIT 1), b.model, c.job_id "
                             "FROM chats c LEFT JOIN bots b ON b.name = c.profile WHERE c.id = ?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return {};
    const QString preview = q.value(9).toString().left(60);
    return {{"id", q.value(0).toString()}, {"profile", q.value(1).toString()}, {"title", q.value(2).isNull() ? QJsonValue() : q.value(2).toString()},
            {"hidden", q.value(3).toBool()}, {"archived", q.value(4).toBool()}, {"pinned", q.value(5).toBool()},
            {"started_at", q.value(6).toDouble()}, {"last_active", q.value(7).toDouble()}, {"ended_at", QJsonValue()},
            {"message_count", q.value(8).toInt()}, {"tool_call_count", 0}, {"preview", preview.isEmpty() ? QJsonValue() : preview},
            {"source", q.value(11).isNull() ? "desktop" : "cron"}, {"model", q.value(10).toString()}, {"is_default_profile", q.value(1).toString() == u"default"},
            {"unread", false}, {"cwd", QJsonValue()}, {"project_id", QJsonValue()}};
}

QJsonArray HostStore::chats(const QString &profile, bool hidden) const {
    QSqlQuery q(db());
    q.prepare(profile.isEmpty() ? QStringLiteral("SELECT id FROM chats WHERE hidden = ? ORDER BY last_active DESC")
                                : QStringLiteral("SELECT id FROM chats WHERE hidden = ? AND profile = ? ORDER BY last_active DESC"));
    q.addBindValue(hidden ? 1 : 0);
    if (!profile.isEmpty())
        q.addBindValue(profile);
    QJsonArray out;
    if (q.exec())
        while (q.next())
            out << chat(q.value(0).toString());
    return out;
}

QString HostStore::createChat(const QString &profile, const QString &title, bool hidden) {
    const QString id = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_")) + QUuid::createUuid().toString(QUuid::Id128).left(8);
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT INTO chats (id, profile, title, hidden, started, last_active) VALUES (?, ?, ?, ?, ?, ?)"));
    q.addBindValue(id);
    q.addBindValue(profile);
    q.addBindValue(title.isEmpty() ? QVariant() : QVariant(title));
    q.addBindValue(hidden ? 1 : 0);
    q.addBindValue(now());
    q.addBindValue(now());
    return q.exec() ? id : QString();
}

bool HostStore::renameChat(const QString &id, const QString &title) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE chats SET title = ? WHERE id = ?"));
    q.addBindValue(title.trimmed().isEmpty() ? QVariant() : QVariant(title.trimmed().left(200)));
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

bool HostStore::archiveChat(const QString &id, bool archived) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE chats SET archived = ? WHERE id = ?"));
    q.addBindValue(archived ? 1 : 0);
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

bool HostStore::removeChat(const QString &id) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM rows WHERE chat_id = ?"));
    q.addBindValue(id);
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM chats WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

QJsonArray HostStore::rows(const QString &chat, int limit, int offset, bool latest) const {
    QSqlQuery q(db());
    q.prepare(latest ? QStringLiteral("SELECT id, role, content, timestamp, tool_calls, tool_call_id, tool_name FROM (SELECT * FROM rows "
                                      "WHERE chat_id = ? ORDER BY id DESC LIMIT ? OFFSET ?) ORDER BY id")
                     : QStringLiteral("SELECT id, role, content, timestamp, tool_calls, tool_call_id, tool_name FROM rows WHERE chat_id = ? "
                                      "ORDER BY id LIMIT ? OFFSET ?"));
    q.addBindValue(chat);
    q.addBindValue(limit);
    q.addBindValue(offset);
    QJsonArray out;
    if (q.exec())
        while (q.next()) {
            QJsonObject row{{"id", q.value(0).toLongLong()}, {"session_id", chat}, {"role", q.value(1).toString()},
                            {"content", q.value(2).toString()}, {"timestamp", q.value(3).toDouble()}};
            if (!q.value(4).isNull())
                row.insert("tool_calls", QJsonDocument::fromJson(q.value(4).toString().toUtf8()).array());
            if (!q.value(5).isNull())
                row.insert("tool_call_id", q.value(5).toString());
            if (!q.value(6).isNull())
                row.insert("tool_name", q.value(6).toString());
            out << row;
        }
    return out;
}

qint64 HostStore::addRow(const QString &chat, const QString &role, const QString &content, const QJsonObject &extra) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT INTO rows (chat_id, role, content, timestamp, tool_calls, tool_call_id, tool_name) VALUES (?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(chat);
    q.addBindValue(role);
    q.addBindValue(content);
    q.addBindValue(now());
    q.addBindValue(extra.contains("tool_calls") ? QVariant(QString::fromUtf8(QJsonDocument(extra.value("tool_calls").toArray()).toJson(QJsonDocument::Compact)))
                                                : QVariant());
    q.addBindValue(extra.contains("tool_call_id") ? QVariant(extra.value("tool_call_id").toString()) : QVariant());
    q.addBindValue(extra.contains("tool_name") ? QVariant(extra.value("tool_name").toString()) : QVariant());
    if (!q.exec())
        return -1;
    const qint64 id = q.lastInsertId().toLongLong();
    q.prepare(QStringLiteral("UPDATE chats SET last_active = ? WHERE id = ?"));
    q.addBindValue(now());
    q.addBindValue(chat);
    q.exec();
    return id;
}

int HostStore::rowCount(const QString &chat) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM rows WHERE chat_id = ?"));
    q.addBindValue(chat);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

QList<QJsonObject> HostStore::taskDocs(const QString &kind) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT data FROM taskdocs WHERE kind = ? ORDER BY created, rowid"));
    q.addBindValue(kind);
    QList<QJsonObject> out;
    if (q.exec())
        while (q.next())
            out << QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
    return out;
}

bool HostStore::putTaskDoc(const QString &kind, const QJsonObject &doc) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT INTO taskdocs (id, kind, data, created) VALUES (?, ?, ?, ?) "
                             "ON CONFLICT(id) DO UPDATE SET data = excluded.data"));
    q.addBindValue(doc.value("id").toString());
    q.addBindValue(kind);
    q.addBindValue(QString::fromUtf8(QJsonDocument(doc).toJson(QJsonDocument::Compact)));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    return q.exec();
}

bool HostStore::removeTaskDoc(const QString &id) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM taskdocs WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

QJsonObject HostStore::document(const QString &name) const {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT value FROM documents WHERE name = ?"));
    q.addBindValue(name);
    return q.exec() && q.next() ? QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object() : QJsonObject();
}

bool HostStore::setDocument(const QString &name, const QJsonObject &value) {
    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO documents (name, value) VALUES (?, ?)"));
    q.addBindValue(name);
    q.addBindValue(QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact)));
    return q.exec();
}

bool HostStore::snapshot(const QString &file, QString *error) const {
    QSqlQuery q(db());
    QString quoted = file;
    quoted.replace(u'\'', QStringLiteral("''"));
    if (!q.exec(QStringLiteral("VACUUM INTO '%1'").arg(quoted))) {
        *error = q.lastError().text();
        return false;
    }
    return true;
}

bool HostStore::fresh() const {
    QSqlQuery q(db());
    for (const char *sql : {"SELECT COUNT(*) FROM chats", "SELECT COUNT(*) FROM jobs", "SELECT COUNT(*) FROM taskdocs",
                            "SELECT COUNT(*) FROM spend", "SELECT COUNT(*) FROM bots WHERE notes IS NOT NULL AND notes <> ''"})
        if (!q.exec(QLatin1String(sql)) || !q.next() || q.value(0).toInt() > 0)
            return false;
    return bots().size() <= 1;
}

int HostStore::storedVersion() const {
    QSqlQuery q(db());
    return q.exec(QStringLiteral("PRAGMA user_version")) && q.next() ? q.value(0).toInt() : 0;
}

bool HostStore::replaceWith(const QString &file, QString *error) {
    {
        // Brought up to this version first: an older backup comes in too, a newer one doesn't.
        HostStore copy;
        if (!copy.open(file, error))
            return false;
        if (copy.storedVersion() > Version) {
            *error = QStringLiteral("newer");
            return false;
        }
    }
    QSqlDatabase d = db();
    QSqlQuery q(d);
    q.prepare(QStringLiteral("ATTACH DATABASE ? AS restored"));
    q.addBindValue(file);
    if (!q.exec()) {
        *error = q.lastError().text();
        return false;
    }
    QStringList tables;
    q.exec(QStringLiteral("SELECT name FROM main.sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"));
    while (q.next())
        tables << q.value(0).toString();
    QStringList theirs;
    q.exec(QStringLiteral("SELECT name FROM restored.sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"));
    while (q.next())
        theirs << q.value(0).toString();
    d.transaction();
    bool ok = true;
    for (const QString &t : std::as_const(tables)) {
        ok = q.exec(QStringLiteral("DELETE FROM main.\"%1\"").arg(t))
             && (!theirs.contains(t) || q.exec(QStringLiteral("INSERT INTO main.\"%1\" SELECT * FROM restored.\"%1\"").arg(t)));
        if (!ok) {
            *error = q.lastError().text();
            break;
        }
    }
    ok = ok ? d.commit() : (d.rollback(), false);
    q.exec(QStringLiteral("DETACH DATABASE restored"));
    return ok;
}

bool HostStore::eraseAll() {
    QSqlDatabase d = db();
    QSqlQuery q(d);
    QStringList tables;
    q.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' AND name <> 'spend_meta'"));
    while (q.next())
        tables << q.value(0).toString();
    d.transaction();
    for (const QString &t : std::as_const(tables))
        if (!q.exec(QStringLiteral("DELETE FROM \"%1\"").arg(t))) {
            d.rollback();
            return false;
        }
    q.exec(QStringLiteral("UPDATE spend_meta SET revision = revision + 1"));
    if (!d.commit())
        return false;
    q.exec(QStringLiteral("VACUUM")); // nothing of it left in the file's free pages
    return true;
}
