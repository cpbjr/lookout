// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QSyntaxHighlighter>

class QTextDocument;

// Find in the chat (HQ's ChatFind): the words as they are drawn, without regard to case or accents, one
// line at a time. Only what you wrote and the bot's words are searched, not its steps or notices.
namespace Find {

struct Range {
    int start = 0;
    int length = 0;
};

// Every occurrence of `query` in `text`, in order and never overlapping; "" or spaces find nothing.
QList<Range> ranges(const QString &query, const QString &text);

// Every occurrence in a drawn document, as positions in it, searched a line (a block) at a time.
QList<Range> ranges(const QString &query, const QTextDocument &document);

// Marks every occurrence in a reply's or a message's document, and the current one more strongly. It only
// lays colour over the text, and leaves the document's own formats alone.
class Highlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit Highlighter(QTextDocument *document);
    // `current`: the document position the current match starts at, or -1 for none here.
    void set(const QString &query, int current, const QColor &match, const QColor &currentMatch);

protected:
    void highlightBlock(const QString &text) override;

private:
    QString m_query;
    int m_current = -1;
    QColor m_match;
    QColor m_currentMatch;
};

} // namespace Find
