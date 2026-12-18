// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QColor>

class QTextDocument;

// The theme's colours a reply is set in.
struct ReplyColors {
    QColor link;
    QColor codePanel;
    // Code, when it is highlighted: the Omarchy palette's own colours for each kind of word.
    QColor keyword, type, function, string, number, comment, preprocessor, error;
};

// Qt draws Markdown with no space between paragraphs, links in plain blue and code like prose. This
// sets a reply in the theme instead: a gap between blocks, links in the accent colour, and code on a
// faint panel, highlighted for its fence's language where Lookout was built with KDE's syntax
// highlighting. Text is never changed, only how it looks, so running it again changes nothing.
void styleReply(QTextDocument *document, const ReplyColors &colors, qreal gap);

// Whether this build highlights code (it does when KDE's syntax highlighting was found).
bool highlightsCode();
