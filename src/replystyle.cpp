// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "replystyle.h"

#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>

namespace {
bool isCode(const QTextBlock &block) {
    const QTextBlockFormat format = block.blockFormat();
    return format.hasProperty(QTextFormat::BlockCodeFence) || format.hasProperty(QTextFormat::BlockCodeLanguage)
        || block.charFormat().fontFixedPitch();
}
} // namespace

void styleReply(QTextDocument *document, const QColor &link, const QColor &codePanel, qreal gap) {
    if (!document || document->isEmpty())
        return;
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    QTextBlock previous;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const bool code = isCode(block);
        QTextBlockFormat format = block.blockFormat();
        qreal top = gap;
        if (!previous.isValid())
            top = 0;
        else if (code && isCode(previous))
            top = 0; // the lines of one code block stay together
        else if (block.textList() && previous.textList())
            top = gap / 4; // items of a list sit close
        format.setTopMargin(top);
        format.setBottomMargin(0);
        if (code) {
            format.setBackground(codePanel);
            format.setLeftMargin(6);
            format.setRightMargin(6);
        }
        cursor.setPosition(block.position());
        cursor.setBlockFormat(format);

        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;
            QTextCharFormat chars = fragment.charFormat();
            bool touched = false;
            if (chars.isAnchor()) {
                chars.setForeground(link);
                chars.setFontUnderline(true);
                touched = true;
            } else if (!code && chars.fontFixedPitch()) {
                chars.setBackground(codePanel); // inline code
                touched = true;
            }
            if (touched) {
                cursor.setPosition(fragment.position());
                cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
                cursor.setCharFormat(chars);
            }
        }
        previous = block;
    }
    cursor.endEditBlock();
}
