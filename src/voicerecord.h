// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

// What was said in a live voice chat (Grok Live, later GPT-Live), kept with the chat (HQ's VoiceChatRecord, spec
// 3x-gpt-live §4.1). The gateway can't add words to a chat without a turn, so when the conversation ends one message
// goes: a marked first line, a note asking the bot to keep it and reply NO_REPLY, then the exchange. The chat draws it
// as one "Voice Chat · 4:12" line that opens on the words. Lookout doesn't fold the call's turns into it, so its note
// says [folded: none], and HQ never hides them either.
namespace VoiceRecord {

struct Turn {
    bool user = false;
    QString text;
    bool operator==(const Turn &other) const { return user == other.user && text == other.text; }
};

inline const QString MarkLead = QStringLiteral("[Voice chat transcript");
constexpr int MaxChars = 24000;

// A delegated turn's stable content tag (HQ's VoiceChatRecord.foldTag): "u:" or "a:" and the FNV-1a hash of its
// normalized words, the same on every device and after a chat's rows are renumbered.
QString foldTag(bool user, const QString &text);
// A turn of the call that was heard, folded into the record's line: its prompt's tags, then its replies'.
struct FoldedTurn {
    QStringList users, assistants;
    QString token() const { return (users + assistants).join(QLatin1Char('+')); }
    static std::optional<FoldedTurn> parse(const QString &token);
};
// A reply whose pictures, code, tables or links stay in view, so its turn isn't folded.
bool hasDeliverable(const QString &text);

// One more piece of the live transcript: the same speaker's pieces make one turn.
void add(QList<Turn> &turns, bool user, const QString &text);
// The message a finished conversation sends, or nothing when the person said nothing worth keeping (silence, or only
// the word that ended it).
// folded: the heard turns' tokens; none (or a record cut for length) says [folded: none].
std::optional<QString> message(const QList<Turn> &turns, double seconds, const std::optional<QStringList> &stopPhrases,
                               const QStringList &folded = {});

struct Found {
    QString length; // "4:12", when the first line has it
    QString words;  // "You: …" and "Voice: …", a blank line between turns
    bool explicitFolds = false;     // the note says [folded: …], none included
    QList<FoldedTurn> foldedTurns;
    QString title() const;
};
std::optional<Found> parse(const QString &text);
// The bot's way of saying nothing: NO_REPLY, [SILENT] and the like, the whole reply.
bool isSilence(const QString &text);

// The chat's rows the records fold into their lines: each record's turns, matched newest first among the 200 rows
// before it by their tags (HQ's foldedIndices, for records that name their turns).
struct Row {
    bool user = false;      // the person's message (not a memo, a record or anything else)
    bool assistant = false; // the bot's reply
    QString text;           // the person's words, or the reply's final words (after its last tool)
    bool settled = true;    // not streaming, no tapbacks
    bool record = false;
};
QSet<int> foldedRows(const QList<Row> &rows);

} // namespace VoiceRecord
