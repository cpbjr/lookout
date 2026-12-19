// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "find.h"

#include <QTextBlock>
#include <QTextDocument>

namespace {
// The text as it's compared: accents taken off and case folded, and for each character of that, the one in
// the original text it came from.
QString folded(const QString &text, QList<int> *origin = nullptr) {
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        const QString decomposed = QString(text.at(i)).normalized(QString::NormalizationForm_D);
        for (const QChar c : decomposed) {
            if (c.category() == QChar::Mark_NonSpacing)
                continue;
            const QString piece = QString(c).toCaseFolded();
            out += piece;
            if (origin)
                for (qsizetype n = 0; n < piece.size(); ++n)
                    origin->append(i);
        }
    }
    return out;
}
} // namespace

namespace Find {

QList<Range> ranges(const QString &query, const QString &text) {
    QList<Range> found;
    const QString needle = folded(query.trimmed());
    if (needle.isEmpty() || text.isEmpty())
        return found;
    QList<int> origin;
    const QString haystack = folded(text, &origin);
    qsizetype from = 0;
    while (from < haystack.size()) {
        const qsizetype at = haystack.indexOf(needle, from);
        if (at < 0)
            break;
        const int start = origin.at(at);
        const int end = origin.at(at + needle.size() - 1) + 1;
        found.append({start, end - start});
        from = at + needle.size();
    }
    return found;
}

QList<Range> ranges(const QString &query, const QTextDocument &document) {
    QList<Range> found;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
        for (const Range &range : ranges(query, block.text()))
            found.append({block.position() + range.start, range.length});
    return found;
}

Highlighter::Highlighter(QTextDocument *document) : QSyntaxHighlighter(document) {}

void Highlighter::set(const QString &query, int current, const QColor &match, const QColor &currentMatch) {
    if (query == m_query && current == m_current && match == m_match && currentMatch == m_currentMatch)
        return;
    m_query = query;
    m_current = current;
    m_match = match;
    m_currentMatch = currentMatch;
    rehighlight();
}

void Highlighter::highlightBlock(const QString &text) {
    const int position = currentBlock().position();
    for (const Range &range : ranges(m_query, text)) {
        QTextCharFormat format;
        const bool current = position + range.start == m_current;
        format.setBackground(current ? m_currentMatch : m_match);
        setFormat(range.start, range.length, format);
    }
}

} // namespace Find
