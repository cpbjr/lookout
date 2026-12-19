// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <optional>

// The Jobs page's model and words (HQ's spec 1x-pages §3, ported from HQ's JobWords and JobWire). Schedules, next
// runs and run labels read in English with a 12-hour clock, as HQ's do; every function takes `now` and a zone so the
// tests can pin both.
namespace Jobs {

struct Schedule {
    QString kind; // "cron", "interval" or "once"
    QString expr;
    QString display;
    QString runAt;
};

struct Origin {
    QString platform;
    QString chatId;
    QString chatName;
};

struct Job {
    QString id;
    QString name;
    QString prompt;
    QString script;
    bool noAgent = false;
    Schedule schedule;
    bool hasSchedule = false;
    QString scheduleDisplay;
    std::optional<bool> enabled;
    QString state;
    QString nextRunAt;
    QString lastRunAt;
    QString lastStatus;
    QString lastError;
    QString deliver;
    Origin origin;
    QString model;
    QString provider;
    QString profile;
    QString profileName;
    QString latestRunStatus;
    QString latestRunClaimedAt;
    // The profile that owns it, which every call about it names.
    QString owner() const;
    // "<profile>|<id>": ids repeat across profiles.
    QString key() const { return owner() + QLatin1Char('|') + id; }
};

struct Run {
    QString id;
    QString source;
    QString title;
    QString preview;
    int messageCount = 0;
    double startedAt = 0;  // seconds since 1970, 0 when unknown
    double lastActive = 0;
    bool active = false;
    QString profile;
};

std::optional<Job> jobFromJson(const QJsonValue &json);
// GET /api/cron/jobs answers an array (or an object with "jobs").
QList<Job> jobsFromJson(const QJsonValue &json);
std::optional<Run> runFromJson(const QJsonValue &json);
QList<Run> runsFromJson(const QJsonValue &json);

// JS's new Date(iso) for the gateway's times: with an offset that instant, without one the wall clock in `zone`,
// a date alone UTC midnight. Invalid when unreadable.
QDateTime parseDate(const QString &iso, const QTimeZone &zone);

// "8:15 AM".
QString clock(int hour, int minute);
QString clock(const QDateTime &at, const QTimeZone &zone);
// "Wed, Sep 30" (+ ", 2025").
QString dayDate(const QDateTime &at, const QTimeZone &zone, bool year = false);

// "15 8 * * 1-5" → "Weekdays at 8:15 AM"; empty for a line it can't say plainly.
QString describeCron(const QString &expr);
// Any stored schedule ("every 30m", a cron line, a one-off time) in words; empty when it can't.
QString describeSchedule(const QString &schedule, const QDateTime &now, const QTimeZone &zone);
// A cron line the scheduler runs in another zone than this computer's, said in this computer's time.
QString localCronSchedule(const QString &expr, const QString &nextRunAt, const QTimeZone &zone);
QString scheduleWords(const Job &job, const QDateTime &now, const QTimeZone &zone);
// The first time after `after` a five-field cron line fires on the clock `offsetMinutes` east of UTC (or `zone`).
QDateTime nextCronFire(const QString &expr, const QDateTime &after, std::optional<int> offsetMinutes, const QTimeZone &zone);
// "", "Due now", "Overdue", "Next in 12 min", "Next tomorrow", "Next Sun 6:00 PM", "Skipped until Mon, Oct 5".
QString nextWords(const Job &job, const QString &scheduleWords, const QDateTime &now, const QTimeZone &zone);
// "Today at 9:05 AM", "Yesterday at …", "Wed at 6:01 AM", else "Sep 12 at 4:07 PM".
QString relativeDateTime(const QDateTime &at, const QDateTime &now, const QTimeZone &zone);

// Effective state: the stored one, else from enabled; a scheduled job with a run out is "running".
QString state(const Job &job);
// name → first 60 of the prompt → first 60 of the script → id.
QString title(const Job &job);
// "alex-midday-filtered-alert" → "Alex midday filtered alert"; anything that isn't a slug stays as it is.
QString humanTitle(const QString &name);
bool lastRunFailed(const Job &job);
bool overdue(const Job &job, const QDateTime &now);
bool scriptOnly(const Job &job);
bool paused(const Job &job);
// The first plain sentence of a scheduler error.
QString lastErrorSummary(const QString &lastError);
// "Last ran today at 9:05 AM · OK".
QString lastRunNote(const Job &job, const QDateTime &now, const QTimeZone &zone);

enum class Section { NeedsAttention, Running, Scheduled, Paused, Completed };
Section section(const Job &job, const QDateTime &now);
QString sectionTitle(Section section);
// The row's second line: its schedule and when it runs next.
QString rowSubtitle(const Job &job, const QDateTime &now, const QTimeZone &zone);
// "Scheduled", "Running", "Paused", "Completed", "Off" or "Last run failed".
QString statusWord(const Job &job, const QDateTime &now);

// Where its result goes: "Keep in Hermes (no message)", "Where it was created · Telegram · Alex Rivera", "Slack · ops".
QString humanDeliver(const Job &job);
// Run Now's question: {title "Run “x” Now?", description}.
QPair<QString, QString> runNowCopy(const Job &job);

// A run's title ("Fri, Oct 3, 1:00 PM") and detail ("4 messages · Weekly review sent", "Running", "Failed · …").
QPair<QString, QString> runLabel(const Run &run, const QTimeZone &zone);
// Whether a run opens: a chat ("chat"), a saved result ("document"), or nothing ("").
QString runOpens(const Run &run);

// The editor's schedule (HQ's spec 3x-jobs §6.5, §6.7, §6.10): a frequency with its time fields, or a custom line.
struct Frequency {
    QString kind = QStringLiteral("daily"); // daily, weekdays, weekly, monthly, hourly, quarter, custom
    int hour = 9;
    int minute = 0;
    QList<int> days{1};   // weekly: 0 Sunday … 6 Saturday
    int dayOfMonth = 1;
    QString custom;       // a cron line or phrase, as typed
};
// The schedule the gateway takes for it ("0 9 * * 1-5", or the custom text trimmed).
QString scheduleFor(const Frequency &frequency);
// A stored cron line as the editor's fields; Custom (with the line) when no frequency says it.
Frequency frequencyOf(const QString &expr);
// The summary under the fields: "Weekdays at 9:00 AM", "Every hour at :05", "At the top of every hour".
QString frequencyWords(const Frequency &frequency);

} // namespace Jobs
