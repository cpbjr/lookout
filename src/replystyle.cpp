// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "replystyle.h"

#include <QHash>
#include <memory>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>

#ifdef LOOKOUT_HIGHLIGHTING
#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#endif

namespace {

bool isCode(const QTextBlock &block) {
    const QTextBlockFormat format = block.blockFormat();
    return format.hasProperty(QTextFormat::BlockCodeFence) || format.hasProperty(QTextFormat::BlockCodeLanguage)
        || block.charFormat().fontFixedPitch();
}

#ifdef LOOKOUT_HIGHLIGHTING
namespace Syntax = KSyntaxHighlighting;

Syntax::Repository &repository() {
    static Syntax::Repository repository; // reading every definition takes a moment, so once
    return repository;
}

// A fence's language as the repository knows it: "python", "sh" and "cpp" name no definition
// themselves, so a file of that extension is tried too.
Syntax::Definition definitionFor(const QString &language) {
    static const QHash<QString, QString> aliases{{"shell", "Bash"}, {"console", "Bash"}, {"zsh", "Zsh"},
                                                 {"js", "JavaScript"}, {"ts", "TypeScript"}, {"yml", "YAML"}};
    const QString wanted = language.trimmed().toLower();
    if (wanted.isEmpty())
        return {};
    Syntax::Repository &repo = repository();
    Syntax::Definition definition = repo.definitionForName(aliases.value(wanted, wanted));
    if (!definition.isValid())
        definition = repo.definitionForFileName(QStringLiteral("code.") + wanted);
    return definition;
}

// Colours one code block's lines, word kind by word kind, with the theme's palette.
class CodeHighlighter : public Syntax::AbstractHighlighter {
public:
    CodeHighlighter(const Syntax::Definition &definition, const ReplyColors &colors) : m_colors(colors) {
        setDefinition(definition);
        setTheme(repository().defaultTheme());
    }

    // Highlights the block's text from state on, and gives the state the next line starts in.
    Syntax::State colour(QTextCursor &cursor, const QTextBlock &block, const Syntax::State &state) {
        m_cursor = &cursor;
        m_block = block;
        return highlightLine(block.text(), state);
    }

protected:
    void applyFormat(int offset, int length, const Syntax::Format &format) override {
        if (length <= 0)
            return;
        const QColor colour = colourFor(format.textStyle());
        if (!colour.isValid())
            return;
        QTextCharFormat chars;
        chars.setForeground(colour);
        if (format.isItalic(theme()))
            chars.setFontItalic(true);
        m_cursor->setPosition(m_block.position() + offset);
        m_cursor->setPosition(m_block.position() + offset + length, QTextCursor::KeepAnchor);
        m_cursor->mergeCharFormat(chars);
    }

private:
    QColor colourFor(Syntax::Theme::TextStyle style) const {
        using S = Syntax::Theme::TextStyle;
        switch (style) {
        case S::Keyword:
        case S::ControlFlow:
        case S::Operator:
        case S::Import: return m_colors.keyword;
        case S::DataType:
        case S::BuiltIn:
        case S::Attribute: return m_colors.type;
        case S::Function:
        case S::Extension: return m_colors.function;
        case S::String:
        case S::VerbatimString:
        case S::SpecialString:
        case S::Char:
        case S::SpecialChar: return m_colors.string;
        case S::DecVal:
        case S::BaseN:
        case S::Float:
        case S::Constant: return m_colors.number;
        case S::Comment:
        case S::Documentation:
        case S::CommentVar:
        case S::RegionMarker: return m_colors.comment;
        case S::Preprocessor:
        case S::Annotation: return m_colors.preprocessor;
        case S::Error:
        case S::Alert: return m_colors.error;
        default: return {};
        }
    }

    ReplyColors m_colors;
    QTextCursor *m_cursor = nullptr;
    QTextBlock m_block;
};
#endif

} // namespace

bool highlightsCode() {
#ifdef LOOKOUT_HIGHLIGHTING
    return true;
#else
    return false;
#endif
}

void styleReply(QTextDocument *document, const ReplyColors &colors, qreal gap) {
    if (!document || document->isEmpty())
        return;
    QTextCursor cursor(document);
    cursor.beginEditBlock();
    QTextBlock previous;
#ifdef LOOKOUT_HIGHLIGHTING
    std::unique_ptr<CodeHighlighter> highlighter;
    Syntax::State state;
#endif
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
            format.setBackground(colors.codePanel);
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
                chars.setForeground(colors.link);
                chars.setFontUnderline(true);
                touched = true;
            } else if (!code && chars.fontFixedPitch()) {
                chars.setBackground(colors.codePanel); // inline code
                touched = true;
            }
            if (touched) {
                cursor.setPosition(fragment.position());
                cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
                cursor.setCharFormat(chars);
            }
        }

#ifdef LOOKOUT_HIGHLIGHTING
        // A new code block starts its language over; its lines carry the state from one to the next.
        if (code && !(previous.isValid() && isCode(previous))) {
            highlighter.reset();
            state = {};
            const Syntax::Definition definition =
                definitionFor(block.blockFormat().property(QTextFormat::BlockCodeLanguage).toString());
            if (definition.isValid())
                highlighter = std::make_unique<CodeHighlighter>(definition, colors);
        }
        if (code && highlighter)
            state = highlighter->colour(cursor, block, state);
        else if (!code)
            highlighter.reset();
#endif
        previous = block;
    }
    cursor.endEditBlock();
}
