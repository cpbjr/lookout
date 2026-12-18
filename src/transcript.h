// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>

// Turning what the gateway stores into what the chat shows.
namespace Transcript {

struct Entry {
    QString kind; // "user", "assistant" or "notice"
    QString text;
};

// The stored rows of a chat (GET /api/sessions/{id}/messages) as the chat shows them, folded as HQ
// does (spec 03, §6.3): one entry per user row, one per assistant turn however many rows it took,
// a line for the notices HQ shows, and nothing for hidden rows or tool output. Tool steps come later.
QList<Entry> fromRows(const QJsonArray &rows);

// A reply's Markdown made ready for Qt's GitHub-flavoured renderer, as HQ shows it (spec 03, §9):
// a single newline is a line break, and <think> blocks are left out. Code is never touched.
// Math between $…$ or $$…$$ becomes Unicode in italics, so x^2 reads as x² and \alpha as α. A
// dollar sign followed by a digit, or written as \$, stays a dollar sign. Fractions and roots read
// inline, as (a)/(b) and √(x); there is no layout of stacked fractions or matrices.
QString prepareMarkdown(const QString &text);

// TeX as Unicode, as prepareMarkdown uses it.
QString texToUnicode(const QString &tex);

} // namespace Transcript
