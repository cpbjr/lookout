// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "tidy.h"

#include <QRegularExpression>

#include <algorithm>
#include <functional>

namespace Tidy {

namespace {
const QSet<QString> Fillers{"uh", "uhh", "uhhh", "um", "umm", "ummm", "uhm", "erm"};
// Words a sentence doesn't pause after: a comma right after one was there for the filler that followed.
const QSet<QString> GluedToNext{"a", "an", "the", "of", "to", "for", "with", "and", "or", "but", "in", "on", "at", "my", "your",
                                "our", "their", "his", "her", "its", "is", "are", "was", "were", "be", "by", "from", "into",
                                "about", "some", "this", "these", "those", "can", "could", "would", "should", "will", "just", "like"};
const QSet<QString> Everyday{
    "a", "about", "after", "again", "all", "also", "am", "an", "and", "any", "are", "as", "at", "back", "be", "because",
    "been", "before", "but", "by", "can", "can't", "come", "could", "did", "do", "does", "don't", "down", "even",
    "for", "from", "get", "give", "go", "going", "good", "got", "had", "has", "have", "he", "her", "here", "him",
    "his", "how", "i", "i'm", "if", "in", "into", "is", "it", "it's", "its", "just", "know", "let", "like", "look",
    "make", "me", "more", "my", "need", "new", "no", "not", "now", "of", "off", "ok", "okay", "on", "one", "only",
    "or", "other", "our", "out", "over", "please", "right", "said", "say", "see", "send", "she", "should", "so",
    "some", "take", "tell", "than", "that", "that's", "the", "their", "them", "then", "there", "there's", "these",
    "they", "thing", "think", "this", "those", "time", "to", "two", "up", "us", "use", "want", "was", "way", "we",
    "well", "were", "what", "when", "where", "which", "who", "why", "will", "with", "would", "yeah", "yes", "you",
    "your", "you're"};

bool inWord(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('\'') || c == QChar(0x2019) || c == QLatin1Char('-');
}
bool sentenceEnd(QChar c) {
    return c == QLatin1Char('.') || c == QLatin1Char('?') || c == QLatin1Char('!') || c == QChar(0x2026);
}
QString capitalized(QString s) {
    if (!s.isEmpty())
        s[0] = s.at(0).toUpper();
    return s;
}
bool startsSentence(int index, const QList<Token> &tokens) {
    return index == 0 || tokens.at(index - 1).endsSentence();
}

QList<Token> droppingFillers(const QList<Token> &input) {
    QList<Token> out;
    bool capitalizeNext = false;
    for (int index = 0; index < input.size(); ++index) {
        Token token = input.at(index);
        if (!Fillers.contains(token.core.toLower()) || !token.lead.isEmpty()) {
            if (capitalizeNext)
                token.core = capitalized(token.core);
            capitalizeNext = false;
            out << token;
            continue;
        }
        const bool starts = out.isEmpty() || out.last().endsSentence();
        QString ending;
        for (const QChar c : std::as_const(token.trail))
            if (sentenceEnd(c))
                ending += c;
        if (!ending.isEmpty() && !out.isEmpty()) {
            // "I think, um." → "I think."
            Token &previous = out.last();
            if (!previous.endsSentence()) {
                while (previous.trail.endsWith(QLatin1Char(',')))
                    previous.trail.chop(1);
                previous.trail += ending;
            }
        } else if (!out.isEmpty() && out.last().trail == QLatin1String(",") && index + 1 < input.size()
                   && GluedToNext.contains(out.last().core.toLower())) {
            out.last().trail.clear(); // "of, um, a rainbow": the commas were only the filler's
        }
        if (starts && ending.isEmpty())
            capitalizeNext = true;
    }
    return out;
}

// Every run of tokens whose words match parts (by match), written as replacement: the first token's lead and the last
// one's trail kept. A run never crosses a comma or a sentence's end.
QList<Token> replacing(const QStringList &parts, const QString &replacement, const QList<Token> &tokens,
                       const std::function<bool(const QString &, const QString &)> &match) {
    if (parts.isEmpty() || tokens.size() < parts.size())
        return tokens;
    const QList<Token> wanted = Tidy::tokens(replacement);
    if (wanted.isEmpty())
        return tokens;
    QStringList wantedCores;
    for (const Token &t : wanted)
        wantedCores << t.core;
    QList<Token> out;
    int i = 0;
    while (i < tokens.size()) {
        const int end = i + int(parts.size());
        bool hit = end <= tokens.size();
        QStringList cores;
        for (int k = 0; hit && k < parts.size(); ++k) {
            const Token &t = tokens.at(i + k);
            hit = match(t.core, parts.at(k)) && (k == parts.size() - 1 || t.trail.isEmpty()) && (k == 0 || t.lead.isEmpty());
            cores << t.core;
        }
        if (hit && cores != wantedCores) {
            QList<Token> words = wanted;
            words.first().lead = tokens.at(i).lead + words.first().lead;
            words.last().trail += tokens.at(end - 1).trail;
            if (startsSentence(i, tokens) && !words.first().core.isEmpty() && words.first().core.at(0).isLower()
                && !tokens.at(i).core.isEmpty() && tokens.at(i).core.at(0).isUpper())
                words.first().core = capitalized(words.first().core);
            out << words;
            i = end;
        } else {
            out << tokens.at(i);
            ++i;
        }
    }
    return out;
}

QList<Token> replacingRuns(int count, const QString &squashed, const QString &name, const QList<Token> &tokens) {
    if (tokens.size() < count)
        return tokens;
    const QList<Token> wanted = Tidy::tokens(name);
    QStringList wantedCores;
    for (const Token &t : wanted)
        wantedCores << t.core;
    QList<Token> out;
    int i = 0;
    while (i < tokens.size()) {
        const int end = i + count;
        bool hit = end <= tokens.size();
        QStringList cores;
        for (int k = 0; hit && k < count; ++k) {
            const Token &t = tokens.at(i + k);
            hit = (k == count - 1 || t.trail.isEmpty()) && (k == 0 || t.lead.isEmpty()) && !t.core.isEmpty();
            cores << t.core;
        }
        if (hit && QString(cores.join(QString())).remove(QLatin1Char('-')).toLower() == squashed && cores != wantedCores) {
            QList<Token> words = wanted;
            words.first().lead = tokens.at(i).lead + words.first().lead;
            words.last().trail += tokens.at(end - 1).trail;
            out << words;
            i = end;
        } else {
            out << tokens.at(i);
            ++i;
        }
    }
    return out;
}

// name spelt with spaces ("test flight"), or, for a name with its own casing (TestFlight, CUA, iPhone), its casing lost.
QList<Token> joined(const QString &name, const QStringList &parts, const QList<Token> &tokens) {
    const QString squashed = parts.join(QString()).toLower();
    bool ownCasing = false;
    for (const QString &p : parts)
        for (int k = 1; k < p.size(); ++k)
            ownCasing = ownCasing || p.at(k).isUpper();
    QList<Token> result = tokens;
    for (int count = 3; count >= 1; --count)
        if (count > 1 || ownCasing)
            result = replacingRuns(count, squashed, name, result);
    return result;
}
} // namespace

bool Token::endsSentence() const {
    return std::any_of(trail.cbegin(), trail.cend(), sentenceEnd);
}

QList<Token> tokens(const QString &text) {
    QList<Token> out;
    static const QRegularExpression space(QStringLiteral("\\s+"));
    for (const QString &piece : text.split(space, Qt::SkipEmptyParts)) {
        qsizetype first = -1, last = -1;
        for (qsizetype k = 0; k < piece.size(); ++k)
            if (piece.at(k).isLetterOrNumber()) {
                if (first < 0)
                    first = k;
                last = k;
            }
        if (first < 0) {
            out << Token{piece, {}, {}};
            continue;
        }
        qsizetype end = last;
        while (end + 1 < piece.size() && inWord(piece.at(end + 1)) && piece.at(end + 1) != QLatin1Char('-'))
            ++end;
        out << Token{piece.left(first), piece.mid(first, end - first + 1), piece.mid(end + 1)};
    }
    return out;
}

const QStringList &builtInNames() {
    static const QStringList names{"Hermes", "HQ", "Claude Code", "Codex", "Composio", "TestFlight", "Nous Research",
                                   "Home Assistant", "GitHub", "OpenAI", "ChatGPT", "Tailscale", "Telegram", "Omarchy",
                                   "Hyprland", "Lookout", "Kanban"};
    return names;
}

QString phonetic(const QString &word) {
    QList<QChar> w;
    for (const QChar c : word.toUpper())
        if (c.isLetter() && c.unicode() < 128)
            w << c;
    if (w.isEmpty())
        return {};
    const QString start = w.size() >= 2 ? QString(w.at(0)) + w.at(1) : QString(w.at(0));
    if (start == QLatin1String("AE") || start == QLatin1String("GN") || start == QLatin1String("KN") || start == QLatin1String("PN")
        || start == QLatin1String("WR"))
        w.removeFirst();
    if (w.first() == QLatin1Char('X'))
        w[0] = QLatin1Char('S');
    if (start == QLatin1String("WH") && w.size() > 1)
        w.removeAt(1);
    QList<QChar> deduped;
    for (const QChar c : std::as_const(w))
        if (deduped.isEmpty() || c != deduped.last() || c == QLatin1Char('C'))
            deduped << c;
    w = deduped;
    const QString vowels = QStringLiteral("AEIOU");
    const auto at = [&](int i) { return i >= 0 && i < w.size() ? w.at(i) : QChar(); };
    const auto isVowel = [&](int i) { return !at(i).isNull() && vowels.contains(at(i)); };
    const auto in = [](QChar c, const char *set) { return !c.isNull() && QString::fromLatin1(set).contains(c); };
    QString out;
    for (int i = 0; i < w.size(); ++i) {
        const QChar c = w.at(i), next = at(i + 1), prev = at(i - 1);
        switch (c.toLatin1()) {
        case 'A': case 'E': case 'I': case 'O': case 'U':
            if (i == 0)
                out += c;
            break;
        case 'B':
            if (!(prev == QLatin1Char('M') && i == w.size() - 1))
                out += QLatin1Char('B');
            break;
        case 'C':
            if (next == QLatin1Char('I') && at(i + 2) == QLatin1Char('A'))
                out += QLatin1Char('X');
            else if (next == QLatin1Char('H')) {
                out += prev == QLatin1Char('S') ? QLatin1Char('K') : QLatin1Char('X');
                ++i;
            } else if (in(next, "IEY")) {
                if (prev != QLatin1Char('S'))
                    out += QLatin1Char('S');
            } else
                out += QLatin1Char('K');
            break;
        case 'D':
            if (next == QLatin1Char('G') && in(at(i + 2), "EIY")) {
                out += QLatin1Char('J');
                ++i;
            } else
                out += QLatin1Char('T');
            break;
        case 'G':
            if (next == QLatin1Char('H') && !(i + 2 >= w.size() || isVowel(i + 2)))
                break;
            if (next == QLatin1Char('N')
                && (i + 2 == w.size() || (at(i + 2) == QLatin1Char('E') && at(i + 3) == QLatin1Char('D') && i + 4 == w.size())))
                break;
            out += in(next, "IEY") && prev != QLatin1Char('G') ? QLatin1Char('J') : QLatin1Char('K');
            break;
        case 'H':
            if (in(prev, "CSPTG"))
                break;
            if (isVowel(i - 1) && !isVowel(i + 1))
                break;
            out += QLatin1Char('H');
            break;
        case 'K':
            if (prev != QLatin1Char('C'))
                out += QLatin1Char('K');
            break;
        case 'P':
            if (next == QLatin1Char('H')) {
                out += QLatin1Char('F');
                ++i;
            } else
                out += QLatin1Char('P');
            break;
        case 'Q':
            out += QLatin1Char('K');
            break;
        case 'S':
            if (next == QLatin1Char('H')) {
                out += QLatin1Char('X');
                ++i;
            } else if (next == QLatin1Char('I') && in(at(i + 2), "OA"))
                out += QLatin1Char('X');
            else
                out += QLatin1Char('S');
            break;
        case 'T':
            if (next == QLatin1Char('I') && in(at(i + 2), "OA"))
                out += QLatin1Char('X');
            else if (next == QLatin1Char('H')) {
                out += QLatin1Char('0');
                ++i;
            } else if (!(next == QLatin1Char('C') && at(i + 2) == QLatin1Char('H')))
                out += QLatin1Char('T');
            break;
        case 'V':
            out += QLatin1Char('F');
            break;
        case 'W': case 'Y':
            if (isVowel(i + 1) && (i == 0 || !isVowel(i - 1)))
                out += c;
            break;
        case 'X':
            out += QStringLiteral("KS");
            break;
        case 'Z':
            out += QLatin1Char('S');
            break;
        default:
            out += c;
        }
    }
    return out;
}

QString Pass::apply(const QString &text) const {
    QList<Token> list = tokens(text);
    if (list.isEmpty())
        return text;
    list = droppingFillers(list);
    QList<WordFix> sorted = fixes;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const WordFix &a, const WordFix &b) { return tokens(a.heard).size() > tokens(b.heard).size(); });
    for (const WordFix &fix : std::as_const(sorted)) {
        QStringList parts;
        for (const Token &t : tokens(fix.heard))
            parts << t.core;
        list = replacing(parts, fix.meant, list, [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) == 0; });
    }
    for (const QString &name : names) {
        QStringList parts;
        for (const Token &t : tokens(name))
            if (!t.core.isEmpty())
                parts << t.core;
        if (parts.isEmpty())
            continue;
        list = joined(name, parts, list);
        // By sound, names of two words or more only: one word alone sounds like too much ("Ivy" and "some").
        if (parts.size() >= 2)
            list = replacing(parts, name, list, [](const QString &heard, const QString &wanted) {
                const QString a = phonetic(heard);
                return !a.isEmpty() && a == phonetic(wanted);
            });
    }
    QStringList out;
    for (const Token &t : std::as_const(list))
        out << t.text();
    return out.join(QLatin1Char(' '));
}

QList<WordFix> lessons(const QString &heard, const QString &meant) {
    QStringList a, b;
    for (const Token &t : tokens(heard))
        if (!t.core.isEmpty())
            a << t.core;
    for (const Token &t : tokens(meant))
        if (!t.core.isEmpty())
            b << t.core;
    if (a.isEmpty() || b.isEmpty() || a.size() > 400 || b.size() > 400)
        return {};
    QStringList la, lb;
    for (const QString &s : std::as_const(a))
        la << s.toLower();
    for (const QString &s : std::as_const(b))
        lb << s.toLower();
    QList<QList<int>> table(a.size() + 1, QList<int>(b.size() + 1, 0));
    for (int i = int(a.size()) - 1; i >= 0; --i)
        for (int j = int(b.size()) - 1; j >= 0; --j)
            table[i][j] = la.at(i) == lb.at(j) ? table[i + 1][j + 1] + 1 : std::max(table[i + 1][j], table[i][j + 1]);
    QList<WordFix> out;
    QStringList runA, runB;
    const auto close = [&] {
        bool unusual = false;
        for (const QString &w : std::as_const(runA))
            unusual = unusual || !Everyday.contains(w.toLower());
        if (runA.size() >= 1 && runA.size() <= 3 && runB.size() >= 1 && runB.size() <= 4 && unusual
            && runA.join(QLatin1Char(' ')) != runB.join(QLatin1Char(' ')))
            out << WordFix{runA.join(QLatin1Char(' ')), runB.join(QLatin1Char(' '))};
        runA.clear();
        runB.clear();
    };
    int i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        if (i < a.size() && j < b.size() && la.at(i) == lb.at(j)) {
            // A casing fix ("kua" → "CUA") is a change too; a word made lowercase is a sentence rejoined, not a fix.
            if (a.at(i) != b.at(j) && b.at(j) != lb.at(j)) {
                runA << a.at(i);
                runB << b.at(j);
            }
            close();
            ++i;
            ++j;
        } else if (j < b.size() && (i == a.size() || table[i][j + 1] >= table[i + 1][j])) {
            runB << b.at(j++);
        } else {
            runA << a.at(i++);
        }
    }
    close();
    return out;
}

} // namespace Tidy
