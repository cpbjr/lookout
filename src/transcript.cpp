// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "transcript.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

namespace Transcript {
namespace {

// Text out of whatever shape a row's content has (HQ's textFromUnknown).
QString textOf(const QJsonValue &value) {
    if (value.isString())
        return value.toString();
    if (value.isArray()) {
        QString text;
        for (const QJsonValue &part : value.toArray())
            text += textOf(part);
        return text;
    }
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (const char *key : {"text", "output_text", "content", "message"})
            if (object.contains(QLatin1String(key)))
                return textOf(object.value(QLatin1String(key)));
    }
    return {};
}

QString rowText(const QJsonObject &row) {
    for (const char *key : {"display_content", "content", "text"}) {
        const QString text = textOf(row.value(QLatin1String(key)));
        if (!text.isEmpty())
            return text;
    }
    return {};
}

// The words HQ puts on a notice row (spec 03, §6.3).
QString noticeText(const QString &kind, const QJsonObject &row) {
    QJsonValue metadata = row.value("display_metadata");
    if (metadata.isString())
        metadata = QJsonDocument::fromJson(metadata.toString().toUtf8()).object();
    const QString display = metadata.toObject().value("display_text").toString();
    if (kind == QLatin1String("model_switch"))
        return QStringLiteral("Model changed");
    if (kind == QLatin1String("auto_continue"))
        return QStringLiteral("Resumed an interrupted turn");
    if (kind == QLatin1String("personality_switch"))
        return QStringLiteral("Personality changed");
    if (kind == QLatin1String("async_delegation_complete"))
        return display.isEmpty() ? QStringLiteral("Background agents finished") : display;
    if (kind == QLatin1String("process_complete"))
        return display.isEmpty() ? QStringLiteral("Background process finished") : display;
    if (kind == QLatin1String("failed_turn")) {
        const QString text = rowText(row).trimmed();
        return text.isEmpty() ? QStringLiteral("This turn failed") : text;
    }
    return {};
}

// What the gateway adds to a user's message for the model, not for the chat (spec 03, §6.3).
QString cleanUserText(QString text) {
    for (const QString &marker : {QStringLiteral("--- Attached Context ---"), QStringLiteral("--- Context Warnings ---")}) {
        const int at = text.indexOf(marker);
        if (at >= 0)
            text.truncate(at);
    }
    return text.trimmed();
}

bool isFence(const QString &line) {
    const QString trimmed = line.trimmed();
    return trimmed.startsWith(QLatin1String("```")) || trimmed.startsWith(QLatin1String("~~~"));
}

// Whether a prose line carries on the paragraph above it, rather than starting a block of its own.
bool joinsPrevious(const QString &previous, const QString &line) {
    static const QRegularExpression startsBlock(
        QStringLiteral("^\\s*([-*+]\\s|\\d{1,9}[.)]\\s|#{1,6}(\\s|$)|>|\\||```|~~~|[=-]+\\s*$|[*_-]{3,}\\s*$)"));
    static const QRegularExpression endsBlock(QStringLiteral("^\\s*(#{1,6}(\\s|$)|\\||```|~~~)"));
    if (previous.trimmed().isEmpty() || line.trimmed().isEmpty())
        return false;
    if (line.startsWith(QLatin1String("    ")) || line.startsWith(QLatin1Char('\t')))
        return false; // indented: a list's own lines, or code
    return !startsBlock.match(line).hasMatch() && !endsBlock.match(previous).hasMatch();
}

} // namespace

QList<Entry> fromRows(const QJsonArray &rows) {
    static const QStringList notices{"model_switch",  "async_delegation_complete", "process_complete",
                                     "auto_continue", "personality_switch",        "failed_turn"};
    QList<Entry> entries;
    bool inTurn = false; // the last entry is an assistant turn still taking rows
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        const QString role = row.value("role").toString();
        const QString kind = row.value("display_kind").toString();
        if (kind == QLatin1String("hidden") || role == QLatin1String("tool"))
            continue;
        if (notices.contains(kind)) {
            const QString text = noticeText(kind, row);
            if (!text.isEmpty())
                entries.append({QStringLiteral("notice"), text});
            inTurn = false;
            continue;
        }
        if (role == QLatin1String("user")) {
            const QString text = cleanUserText(rowText(row));
            // A background heartbeat the gateway once stored as a user row.
            if (!text.isEmpty() && !text.startsWith(QLatin1String("[Background process")))
                entries.append({QStringLiteral("user"), text});
            inTurn = false;
        } else if (role == QLatin1String("assistant")) {
            const QString text = rowText(row).trimmed();
            if (text.isEmpty())
                continue; // tool calls only; the turn goes on
            if (inTurn && !entries.isEmpty())
                entries.last().text += QStringLiteral("\n\n") + text;
            else
                entries.append({QStringLiteral("assistant"), text});
            inTurn = true;
        }
    }
    return entries;
}

QString prepareMarkdown(const QString &text) {
    static const QRegularExpression thinking(
        QStringLiteral("^[ \\t]*<(think|thinking|reasoning|thought|reasoning_scratchpad|scratchpad|analysis)>"),
        QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = text.split(QLatin1Char('\n'));
    QStringList out;
    bool inFence = false;
    QString thinkingTag; // set while inside a thinking block
    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines.at(i);
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (!inFence && thinkingTag.isEmpty()) {
            const QRegularExpressionMatch open = thinking.match(line);
            if (open.hasMatch()) {
                const QString close = QStringLiteral("</%1>").arg(open.captured(1));
                const int end = line.indexOf(close, 0, Qt::CaseInsensitive);
                if (end < 0) {
                    thinkingTag = close;
                    continue;
                }
                line = line.mid(end + close.size());
                if (line.trimmed().isEmpty())
                    continue;
            }
        } else if (!thinkingTag.isEmpty()) {
            const int end = line.indexOf(thinkingTag, 0, Qt::CaseInsensitive);
            if (end < 0)
                continue;
            line = line.mid(end + thinkingTag.size());
            thinkingTag.clear();
            if (line.trimmed().isEmpty())
                continue;
        }
        if (isFence(line)) {
            inFence = !inFence;
            out.append(line);
            continue;
        }
        // A single newline in prose is a line break, as in HQ. Markdown's own hard break makes Qt start a
        // new block, which draws as a paragraph, so the next line joins this one after a Unicode line
        // separator instead: Qt breaks the line there and the paragraph stays one.
        if (!inFence && !out.isEmpty() && joinsPrevious(out.last(), line)) {
            out.last() += QChar(QChar::LineSeparator) + line.trimmed();
            continue;
        }
        out.append(line);
    }
    return out.join(QLatin1Char('\n'));
}

} // namespace Transcript
