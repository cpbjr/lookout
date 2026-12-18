// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantList>

// A turn's tool calls and thoughts, as the chat keeps them beside the reply's text (HQ's spec 03, §8, and
// spec 1x-activity, §9 and §10). Each step is a JSON object with the text offset it came at ("at"), so the
// rows sit between the words they came between:
//   {"type": "tool", "at", "id", "name", "args", "status": "running" | "done" | "failed",
//    "duration", "output", "stderr", "error", "exit", "diff"}
//   {"type": "thought", "at", "text", "seconds", "live"}
namespace Steps {

// From the live events (spec 04, §3.2).
QJsonObject started(const QJsonObject &payload, int at);
void completed(QJsonObject &step, const QJsonObject &payload);
// From a stored assistant row's tool_calls entry, and the tool row that answers it (spec 03, §6.3).
QJsonObject stored(const QJsonObject &call, int at);
void storedResult(QJsonObject &step, const QJsonObject &row);
QJsonObject thought(const QString &text, int at, bool live);
// A step without its outputs, which the transcript cache leaves out.
QJsonObject withoutOutput(const QJsonObject &step);

// What the chat draws for a reply: its text in pieces, with the runs of tool calls, file edits and
// thoughts between them. Each part is {kind: "text", text} (Markdown, ready to draw), {kind: "run",
// title, running, failed, steps: [step]}, or {kind: "thought", title, text, running}. A step is
// {title, running, failed, sections: [{label, text}]}. Empty when there is nothing but text.
QVariantList parts(const QString &text, const QJsonArray &steps, bool live);

// "Ran 2 commands, explored app.ts": one clause per kind of tool, in the order they first ran (spec 03,
// §8.3). Live, the kind running now is in the present tense.
QString summarize(const QList<QJsonObject> &tools, bool live);
// "git status && npm test" reads "git status + 1 more command".
QString shellTitle(const QString &command);

bool hidden(const QJsonObject &step);     // a to-do or reaction update that went fine draws nothing
bool standsAlone(const QString &name);    // file edits and card tools draw their own row

} // namespace Steps
