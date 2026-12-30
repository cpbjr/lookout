// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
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

// One more piece of the live transcript: the same speaker's pieces make one turn.
void add(QList<Turn> &turns, bool user, const QString &text);
// The message a finished conversation sends, or nothing when the person said nothing worth keeping (silence, or only
// the word that ended it).
std::optional<QString> message(const QList<Turn> &turns, double seconds, const std::optional<QStringList> &stopPhrases);

struct Found {
    QString length; // "4:12", when the first line has it
    QString words;  // "You: …" and "Voice: …", a blank line between turns
    QString title() const;
};
std::optional<Found> parse(const QString &text);
// The bot's way of saying nothing: NO_REPLY, [SILENT] and the like, the whole reply.
bool isSilence(const QString &text);

} // namespace VoiceRecord
