// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantList>
#include <optional>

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

// HQ's Tool Call Style and Tool Calls After Reply (spec 1x-activity, §10; HQ 2's Settings › Tool calls), as the chat
// draws a reply's steps. `style` is "rows" (each run of steps a quiet line), "line" (a reply's thoughts and steps
// as one line above its words), "bottom" (that line once the reply is done; while it runs, only the line under the
// chat names each step), "bubbles" (each run a bubble, a line for each call, commands as code) or "header" (no
// steps in the chat: the header names the step under way). `hide`: a finished reply's steps go unless one failed;
// `shown` brings them back for this reply. `steps`: HQ 2's Show tool steps. `working`: this reply is still going.
struct Look {
    QString style = QStringLiteral("rows");
    bool hide = false;
    bool shown = false;
    bool steps = true;
    bool working = false;
};
// The parts as the look draws them. A line part is {kind: "line", title, running, failed (a count), thought
// (its text, when there was one), steps}; a bubbles part is {kind: "bubbles", lines: [{emoji, text, code, failed,
// exit, running, step}], earlier (lines left out above the newest seven)}. `hidden` says steps were left out.
QVariantList parts(const QString &text, const QJsonArray &steps, bool live, const Look &look, bool *hidden = nullptr);

// One call as a line, in Hermes's own Telegram words (spec 1x-activity, §10.3; HQ's ToolLine): the registry's
// emoji, a friendly verb and the call's main argument; a command or code apart.
struct ToolLine {
    QString emoji, text, code;
    // "💻 npm test" (the code's first line) or "🔍 Searching the web for kv cache": In Header's status words.
    QString statusWords() const;
    // What Copy takes: the emoji and text, then the code.
    QString copyText() const;
    bool operator==(const ToolLine &o) const { return emoji == o.emoji && text == o.text && code == o.code; }
};
// `args` an object, a JSON string (unreadable is no arguments) or nothing.
ToolLine toolLine(const QString &name, const QJsonValue &args);
// The line's words in the past: "Reading big.txt" is "Read big.txt"; words that start with no known verb stay.
QString doneWords(const QString &text);
// The step under way in a reply, when the newest thing it did is a call: its line. Empty when it is writing.
std::optional<ToolLine> liveLine(const QString &text, const QJsonArray &steps);

// "Ran 2 commands, explored app.ts": one clause per kind of tool, in the order they first ran (spec 03,
// §8.3). Live, the kind running now is in the present tense.
QString summarize(const QList<QJsonObject> &tools, bool live);
// "git status && npm test" reads "git status + 1 more command".
QString shellTitle(const QString &command);

bool hidden(const QJsonObject &step);     // a to-do or reaction update that went fine draws nothing
bool standsAlone(const QString &name);    // file edits and card tools draw their own row

} // namespace Steps
