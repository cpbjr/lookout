// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// A scheduled job's output mirrored into its chat (HQ's CronDeliveries, docs/spec/3x-transcript.md §2.1) arrives
// wrapped: "[Cron delivery: <job>]", "Cronjob Response: <job>" or '[Cronjob "<job>" output …]'. The wrapper goes,
// and the run draws as one line, "Inbox watch: 1 new inbound email", that opens on the whole report; a run that asks
// you questions draws as the bot's own bubble, and a silent run draws nothing.

#include <QHash>
#include <QString>

#include <optional>

namespace Cron {
inline const QString SilentBody = QStringLiteral("[SILENT]");

struct Delivery {
    QString job, body;
};
std::optional<Delivery> parse(const QString &text);

// "morning-inbox-triage" → "Morning inbox triage"; a name that is already words stays.
QString humanJobTitle(const QString &name);
// The job's name as a chat line says it: the bot's own name off the front, a slug as words, a capital first.
QString jobName(const QString &job, const QString &bot);
// The report without a first line that only restates the job ("Inbox watch: 1 new" → "1 new").
QString withoutJobLead(const QString &body, const QString &job);
// The bot a job belongs to: the longest roster name (or profile) the job's name starts with; "" for none.
QString botFor(const QString &job, const QHash<QString, QString> &roster);
// The run's line: "<job>: <the report's words on one line, as plain words>".
QString title(const QString &job, const QString &bot, const QString &body);
// The report asks you questions itself (a job about questions, or two numbered questions).
bool asksQuestions(const QString &job, const QString &body);
// The bot's reply right after already asked them again (so a bubble would say it twice).
bool replyRepeats(const QString &body, const QString &reply);
} // namespace Cron
