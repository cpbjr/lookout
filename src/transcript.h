// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QVariantList>

// Turning what the gateway stores into what the chat shows.
namespace Transcript {

struct Entry {
    QString kind; // "user", "assistant" or "notice"
    QString text;
    QJsonArray steps = {}; // an assistant turn's tool calls and thoughts (see steps.h)
    // The stored row it came from: a user row's own id, or the turn's last row with words.
    qint64 rowId = 0;
    // Tapbacks on it, as the gateway keeps them: [{emoji, author, at}], one per author.
    QJsonArray reactions = {};
    // A user row's photos and files, from its @image: and @file: lines: [{kind, name, path}].
    QJsonArray attachments = {};
    // "cron": a scheduled job's run (cron.h), its words in text; the job's name here.
    QString job = {};
    // When it was said, in seconds since 1970 (its last row's timestamp); 0 when the gateway didn't say.
    double at = 0;
};

// The stored rows of a chat (GET /api/sessions/{id}/messages) as the chat shows them, folded as HQ
// does (spec 03, §6.3): one entry per user row, one per assistant turn however many rows it took,
// a line for the notices HQ shows, and nothing for hidden rows. A turn's reasoning and tool calls, with
// the tool rows that answer them, become its steps, placed between the words they came between.
QList<Entry> fromRows(const QJsonArray &rows);

// A row's reactions: `reactions` on the row, or in its display_metadata (an object, or the JSON of one
// from an older gateway). Malformed ones are left out, and an author who reacted twice keeps the newest.
QJsonArray reactions(const QJsonObject &row);
// Reactions as the chat draws them: one chip per emoji, in the order they first came, with how many and
// whether yours is among them ({emoji, count, mine}).
QVariantList reactionChips(const QJsonArray &reactions);
// The list once yours is `emoji` (or gone, for an empty one).
QJsonArray withMine(const QJsonArray &reactions, const QString &emoji);

// A reply's Markdown made ready for Qt's GitHub-flavoured renderer, as HQ shows it (spec 03, §9):
// a single newline is a line break, and <think> blocks are left out. Code is never touched.
// Math between $…$ or $$…$$ becomes Unicode in italics, so x^2 reads as x² and \alpha as α. A
// dollar sign followed by a digit, or written as \$, stays a dollar sign. Fractions and roots read
// inline, as (a)/(b) and √(x); there is no layout of stacked fractions or matrices.
QString prepareMarkdown(const QString &text);

// TeX as Unicode, as prepareMarkdown uses it.
QString texToUnicode(const QString &tex);

} // namespace Transcript
