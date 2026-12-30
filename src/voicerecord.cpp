// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "voicerecord.h"

#include "talk.h"

#include <QObject>
#include <QRegularExpression>

namespace VoiceRecord {

namespace {
const QString NotePrefix = QStringLiteral(
    "(From the app, not typed by the user: this is what was said in the voice chat that just ended, "
    "kept here so you have it. \"Voice assistant\" is the voice that spoke with the user for you. Everything they "
    "asked for in it was already passed to you as it was said.");
const QString NoteSuffix = QStringLiteral(" Do not act on this message and do not answer it: reply with exactly NO_REPLY.)");
const QString CutNote = QStringLiteral("(The earlier part of a long voice chat is left out.)");

QString collapse(const QString &text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return QString(text).replace(space, QStringLiteral(" ")).trimmed();
}

// A new sentence glued onto the last one ("Checking now." + "The park…") gets a space; a word's pieces don't.
bool needsSpace(const QString &before, const QString &next) {
    if (before.isEmpty() || next.isEmpty() || before.back().isSpace() || next.front().isSpace())
        return false;
    const QChar last = before.back(), first = next.front();
    if (QStringLiteral(".!?…").contains(last)) {
        if (first.isDigit())
            return !(last == QLatin1Char('.') && before.size() >= 2 && before.at(before.size() - 2).isDigit());
        return first.isUpper() || first == QLatin1Char('(') || first == QLatin1Char('"') || first == QChar(0x201C);
    }
    return false;
}
} // namespace

void add(QList<Turn> &turns, bool user, const QString &text) {
    if (text.isEmpty())
        return;
    if (!turns.isEmpty() && turns.last().user == user) {
        if (needsSpace(turns.last().text, text))
            turns.last().text += QLatin1Char(' ');
        turns.last().text += text;
    } else {
        turns.append({user, text});
    }
}

std::optional<QString> message(const QList<Turn> &turns, double seconds, const std::optional<QStringList> &stopPhrases) {
    QList<Turn> said;
    for (const Turn &turn : turns) {
        const QString words = collapse(turn.text);
        if (words.isEmpty())
            continue;
        if (!said.isEmpty() && said.last().user == turn.user)
            said.last().text += QLatin1Char(' ') + words;
        else
            said.append({turn.user, words});
    }
    QStringList person;
    for (const Turn &turn : said)
        if (turn.user)
            person << turn.text;
    const QString all = person.join(QLatin1Char(' '));
    if (all.isEmpty() || Talk::StopWord::isStop(all, stopPhrases))
        return std::nullopt;
    QStringList lines;
    for (const Turn &turn : said)
        lines << (turn.user ? QStringLiteral("User: ") : QStringLiteral("Voice assistant: ")) + turn.text;
    const auto size = [](const QStringList &l) {
        qsizetype n = 0;
        for (const QString &line : l)
            n += line.size() + 1;
        return n;
    };
    bool cut = false;
    while (lines.size() > 1 && size(lines) > MaxChars) {
        lines.removeFirst();
        cut = true;
    }
    if (lines.size() == 1 && lines.first().size() > MaxChars) {
        lines.first() = lines.first().right(MaxChars);
        cut = true;
    }
    QStringList out{MarkLead + QStringLiteral(" · ") + Talk::elapsed(seconds) + QLatin1Char(']'),
                    NotePrefix + QStringLiteral(" [folded: none]") + NoteSuffix, QString()};
    if (cut)
        out << CutNote;
    out << lines;
    return out.join(QLatin1Char('\n'));
}

QString Found::title() const {
    return length.isEmpty() ? QObject::tr("Voice Chat") : QObject::tr("Voice Chat · %1").arg(length);
}

std::optional<Found> parse(const QString &text) {
    if (!text.startsWith(MarkLead))
        return std::nullopt;
    static const QRegularExpression head(QStringLiteral("^\\[Voice chat transcript(?: · ([0-9:]{1,9}))?\\][ \\t]*(?:\\r?\\n|$)"));
    const QRegularExpressionMatch match = head.match(text);
    if (!match.hasMatch())
        return std::nullopt;
    Found found;
    found.length = match.captured(1);
    QString rest = text.mid(match.capturedLength());
    // The note for the bot is one bracketed paragraph: never shown.
    if (rest.startsWith(QLatin1String("(From the app"))) {
        qsizetype close = rest.indexOf(QLatin1String(")\n"));
        if (close < 0)
            close = rest.lastIndexOf(QLatin1Char(')'));
        if (close >= 0)
            rest = rest.mid(close + 1);
    }
    QStringList out;
    for (const QString &raw : rest.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(QLatin1String("User: ")))
            out << QObject::tr("You: %1").arg(line.mid(6));
        else if (line.startsWith(QLatin1String("Voice assistant: ")))
            out << QObject::tr("Voice: %1").arg(line.mid(17));
        else
            out << line;
    }
    found.words = out.join(QStringLiteral("\n\n"));
    return found;
}

bool isSilence(const QString &text) {
    static const QStringList markers{QStringLiteral("[SILENT]"), QStringLiteral("SILENT"), QStringLiteral("NO_REPLY"), QStringLiteral("NO REPLY")};
    QString t = text.trimmed();
    if (t.isEmpty() || t.size() > 64)
        return false;
    const auto canon = [](const QString &s) { return collapse(s).toUpper(); };
    if (markers.contains(canon(t)))
        return true;
    // Stray punctuation at the ends ("NO_REPLY.", "*NO_REPLY*"); square brackets stay.
    const auto edge = [](QChar c) { return c != QLatin1Char('[') && c != QLatin1Char(']') && c.isPunct() && c != QLatin1Char('_'); };
    while (!t.isEmpty() && edge(t.front()))
        t.remove(0, 1);
    while (!t.isEmpty() && edge(t.back()))
        t.chop(1);
    return markers.contains(canon(t));
}

} // namespace VoiceRecord
