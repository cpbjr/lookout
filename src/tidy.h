// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

// The tidy pass over heard words (HQ's LiveWordsTidy, spec 3x-live-words §2.1), for every listening: memos, Dictate,
// Talk and Live Words. "uh" and "um" go; the person's word fixes are written; names are written as names, spelt apart
// or together ("test flight" → TestFlight), with their own casing ("iphone" → iPhone), and, for names of two words or
// more, by sound word for word ("clawed code" → Claude Code). A match never reaches across a comma or a sentence's end.
namespace Tidy {

struct WordFix {
    QString heard, meant;
    bool operator==(const WordFix &o) const { return heard == o.heard && meant == o.meant; }
};

struct Token {
    QString lead, core, trail;
    QString text() const { return lead + core + trail; }
    bool endsSentence() const;
};
QList<Token> tokens(const QString &text);

const QStringList &builtInNames();
QString phonetic(const QString &word); // Metaphone, with a W or Y after a vowel silent

struct Pass {
    QList<WordFix> fixes;
    QStringList names;
    QString apply(const QString &text) const;
};

// What correcting heard words into meant ones teaches: each run of one to three heard words replaced by one to four
// others, when one of the heard words isn't an everyday word.
QList<WordFix> lessons(const QString &heard, const QString &meant);

} // namespace Tidy
