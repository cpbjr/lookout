// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QColor>

class QTextDocument;

// Qt draws Markdown with no space between paragraphs, links in plain blue and code like prose. This
// sets a reply in the theme instead: a gap between blocks, links in the accent colour, and code on a
// faint panel. Text is never changed, only how it looks, so running it again changes nothing.
void styleReply(QTextDocument *document, const QColor &link, const QColor &codePanel, qreal gap);
