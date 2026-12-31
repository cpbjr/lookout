// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "transcript.h"
#include "shopping.h"

#include "cron.h"

#include "attachments.h"
#include "steps.h"

#include <algorithm>

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

namespace Transcript {
namespace {

// Text out of whatever shape a row's content has (HQ's textFromUnknown).
QString textOf(const QJsonValue &value) {
    if (value.isString())
        return value.toString();
    if (value.isArray()) {
        QString text;
        for (const QJsonValue &part : value.toArray())
            text += textOf(part);
        return text;
    }
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (const char *key : {"text", "output_text", "content", "message"})
            if (object.contains(QLatin1String(key)))
                return textOf(object.value(QLatin1String(key)));
    }
    return {};
}

QString rowText(const QJsonObject &row) {
    for (const char *key : {"display_content", "content", "text"}) {
        const QString text = textOf(row.value(QLatin1String(key)));
        if (!text.isEmpty())
            return text;
    }
    return {};
}

// The words HQ puts on a notice row (spec 03, §6.3).
QString noticeText(const QString &kind, const QJsonObject &row) {
    QJsonValue metadata = row.value("display_metadata");
    if (metadata.isString())
        metadata = QJsonDocument::fromJson(metadata.toString().toUtf8()).object();
    const QString display = metadata.toObject().value("display_text").toString();
    if (kind == QLatin1String("model_switch"))
        return QStringLiteral("Model changed");
    if (kind == QLatin1String("auto_continue"))
        return QStringLiteral("Resumed an interrupted turn");
    if (kind == QLatin1String("personality_switch"))
        return QStringLiteral("Personality changed");
    if (kind == QLatin1String("async_delegation_complete"))
        return display.isEmpty() ? QStringLiteral("Background agents finished") : display;
    if (kind == QLatin1String("process_complete"))
        return display.isEmpty() ? QStringLiteral("Background process finished") : display;
    if (kind == QLatin1String("failed_turn")) {
        const QString text = rowText(row).trimmed();
        return text.isEmpty() ? QStringLiteral("This turn failed") : text;
    }
    return {};
}

// What the gateway adds to a user's message for the model, not for the chat (spec 03, §6.3).
QString cleanUserText(QString text) {
    for (const QString &marker : {QStringLiteral("--- Attached Context ---"), QStringLiteral("--- Context Warnings ---")}) {
        const int at = text.indexOf(marker);
        if (at >= 0)
            text.truncate(at);
    }
    return text.trimmed();
}

bool isFence(const QString &line) {
    const QString trimmed = line.trimmed();
    return trimmed.startsWith(QLatin1String("```")) || trimmed.startsWith(QLatin1String("~~~"));
}

// Whether a prose line carries on the paragraph above it, rather than starting a block of its own.
bool joinsPrevious(const QString &previous, const QString &line) {
    static const QRegularExpression startsBlock(
        QStringLiteral("^\\s*([-*+]\\s|\\d{1,9}[.)]\\s|#{1,6}(\\s|$)|>|\\||```|~~~|[=-]+\\s*$|[*_-]{3,}\\s*$)"));
    static const QRegularExpression endsBlock(QStringLiteral("^\\s*(#{1,6}(\\s|$)|\\||```|~~~)"));
    if (previous.trimmed().isEmpty() || line.trimmed().isEmpty())
        return false;
    if (line.startsWith(QLatin1String("    ")) || line.startsWith(QLatin1Char('\t')))
        return false; // indented: a list's own lines, or code
    return !startsBlock.match(line).hasMatch() && !endsBlock.match(previous).hasMatch();
}


// TeX as Unicode: letters and symbols by name, ^ and _ as raised and lowered characters where Unicode
// has them, and \frac and \sqrt inline.
namespace tex {

const QHash<QString, QString> &symbols() {
    static const QHash<QString, QString> table{
        {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"}, {"epsilon", "ε"}, {"varepsilon", "ε"},
        {"zeta", "ζ"}, {"eta", "η"}, {"theta", "θ"}, {"vartheta", "ϑ"}, {"iota", "ι"}, {"kappa", "κ"},
        {"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"}, {"pi", "π"}, {"varpi", "ϖ"}, {"rho", "ρ"},
        {"sigma", "σ"}, {"tau", "τ"}, {"upsilon", "υ"}, {"phi", "φ"}, {"varphi", "φ"}, {"chi", "χ"},
        {"psi", "ψ"}, {"omega", "ω"}, {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
        {"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"}, {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
        {"cdot", "·"}, {"times", "×"}, {"div", "÷"}, {"pm", "±"}, {"mp", "∓"}, {"le", "≤"}, {"leq", "≤"},
        {"ge", "≥"}, {"geq", "≥"}, {"ne", "≠"}, {"neq", "≠"}, {"approx", "≈"}, {"equiv", "≡"}, {"sim", "∼"},
        {"propto", "∝"}, {"infty", "∞"}, {"to", "→"}, {"rightarrow", "→"}, {"leftarrow", "←"},
        {"Rightarrow", "⇒"}, {"Leftarrow", "⇐"}, {"leftrightarrow", "↔"}, {"Leftrightarrow", "⇔"},
        {"implies", "⇒"}, {"iff", "⇔"}, {"mapsto", "↦"}, {"in", "∈"}, {"notin", "∉"}, {"ni", "∋"},
        {"subset", "⊂"}, {"subseteq", "⊆"}, {"supset", "⊃"}, {"supseteq", "⊇"}, {"cup", "∪"}, {"cap", "∩"},
        {"emptyset", "∅"}, {"varnothing", "∅"}, {"forall", "∀"}, {"exists", "∃"}, {"neg", "¬"}, {"lnot", "¬"},
        {"land", "∧"}, {"wedge", "∧"}, {"lor", "∨"}, {"vee", "∨"}, {"partial", "∂"}, {"nabla", "∇"},
        {"sum", "∑"}, {"prod", "∏"}, {"int", "∫"}, {"iint", "∬"}, {"oint", "∮"}, {"ldots", "…"},
        {"cdots", "⋯"}, {"dots", "…"}, {"circ", "∘"}, {"degree", "°"}, {"angle", "∠"}, {"perp", "⊥"},
        {"parallel", "∥"}, {"mid", "∣"}, {"langle", "⟨"}, {"rangle", "⟩"}, {"lfloor", "⌊"}, {"rfloor", "⌋"},
        {"lceil", "⌈"}, {"rceil", "⌉"}, {"hbar", "ℏ"}, {"ell", "ℓ"}, {"Re", "ℜ"}, {"Im", "ℑ"},
        {"aleph", "ℵ"}, {"star", "⋆"}, {"ast", "∗"}, {"bullet", "•"}, {"prime", "′"}, {"sqrt", "√"},
        {"quad", "  "}, {"qquad", "    "}, {",", " "}, {";", " "}, {":", " "}, {"!", ""}, {" ", " "},
        {"{", "{"}, {"}", "}"}, {"$", "$"}, {"%", "%"}, {"&", "&"}, {"#", "#"}, {"_", "_"},
        {"lim", "lim"}, {"sin", "sin"}, {"cos", "cos"}, {"tan", "tan"}, {"log", "log"}, {"ln", "ln"},
        {"exp", "exp"}, {"max", "max"}, {"min", "min"}, {"det", "det"}, {"mod", "mod"},
    };
    return table;
}

QChar raised(QChar c) {
    static const QHash<QChar, QChar> table{
        {'0', u'⁰'}, {'1', u'¹'}, {'2', u'²'}, {'3', u'³'}, {'4', u'⁴'}, {'5', u'⁵'}, {'6', u'⁶'}, {'7', u'⁷'},
        {'8', u'⁸'}, {'9', u'⁹'}, {'+', u'⁺'}, {'-', u'⁻'}, {'=', u'⁼'}, {'(', u'⁽'}, {')', u'⁾'}, {'n', u'ⁿ'},
        {'i', u'ⁱ'}, {'a', u'ᵃ'}, {'b', u'ᵇ'}, {'c', u'ᶜ'}, {'d', u'ᵈ'}, {'e', u'ᵉ'}, {'k', u'ᵏ'}, {'m', u'ᵐ'},
        {'o', u'ᵒ'}, {'p', u'ᵖ'}, {'t', u'ᵗ'}, {'x', u'ˣ'}, {'y', u'ʸ'}, {'T', u'ᵀ'}};
    return table.value(c);
}

QChar lowered(QChar c) {
    static const QHash<QChar, QChar> table{
        {'0', u'₀'}, {'1', u'₁'}, {'2', u'₂'}, {'3', u'₃'}, {'4', u'₄'}, {'5', u'₅'}, {'6', u'₆'}, {'7', u'₇'},
        {'8', u'₈'}, {'9', u'₉'}, {'+', u'₊'}, {'-', u'₋'}, {'=', u'₌'}, {'(', u'₍'}, {')', u'₎'}, {'a', u'ₐ'},
        {'e', u'ₑ'}, {'i', u'ᵢ'}, {'j', u'ⱼ'}, {'k', u'ₖ'}, {'n', u'ₙ'}, {'o', u'ₒ'}, {'t', u'ₜ'}, {'x', u'ₓ'}};
    return table.value(c);
}

struct Reader {
    const QString &s;
    int at = 0;
    bool done() const { return at >= s.size(); }
};

QString group(Reader &r);
QString expression(Reader &r, QChar until);

// One argument: a {group}, a \command, or a single character.
QString argument(Reader &r) {
    while (!r.done() && r.s.at(r.at).isSpace())
        ++r.at;
    if (r.done())
        return {};
    if (r.s.at(r.at) == '{')
        return group(r);
    return expression(r, QChar(0xFFFF)); // one token
}

QString group(Reader &r) {
    ++r.at; // {
    QString inside = expression(r, '}');
    if (!r.done())
        ++r.at; // }
    return inside;
}

QString wrapped(const QString &part) {
    return part.size() <= 1 ? part : QStringLiteral("(") + part + QStringLiteral(")");
}

QString script(const QString &part, bool up) {
    QString out;
    for (const QChar c : part) {
        const QChar mapped = up ? raised(c) : lowered(c);
        if (mapped.isNull())
            return (up ? QStringLiteral("^") : QStringLiteral("_")) + wrapped(part);
        out += mapped;
    }
    return out;
}

// Reads until the closing character (or, with U+FFFF, one token only).
QString expression(Reader &r, QChar until) {
    const bool single = until == QChar(0xFFFF);
    QString out;
    while (!r.done()) {
        const QChar c = r.s.at(r.at);
        if (!single && c == until)
            break;
        if (c == '{') {
            out += group(r);
        } else if (c == '}') {
            ++r.at; // stray
        } else if (c == '^' || c == '_') {
            ++r.at;
            out += script(argument(r), c == '^');
        } else if (c == '\\') {
            ++r.at;
            QString name;
            if (!r.done() && !r.s.at(r.at).isLetter()) {
                name = r.s.at(r.at++);
            } else {
                while (!r.done() && r.s.at(r.at).isLetter())
                    name += r.s.at(r.at++);
            }
            if (name == QLatin1String("frac") || name == QLatin1String("dfrac") || name == QLatin1String("tfrac")) {
                const QString top = argument(r), bottom = argument(r);
                out += wrapped(top) + QStringLiteral("⁄") + wrapped(bottom);
            } else if (name == QLatin1String("sqrt")) {
                out += QStringLiteral("√") + wrapped(argument(r));
            } else if (name == QLatin1String("text") || name == QLatin1String("mathrm") || name == QLatin1String("mathbf")
                       || name == QLatin1String("mathit") || name == QLatin1String("operatorname")
                       || name == QLatin1String("textbf") || name == QLatin1String("mathsf") || name == QLatin1String("boldsymbol")) {
                out += argument(r);
            } else if (name == QLatin1String("left") || name == QLatin1String("right") || name == QLatin1String("big")
                       || name == QLatin1String("Big") || name == QLatin1String("displaystyle")) {
                // sizes only
            } else if (symbols().contains(name)) {
                out += symbols().value(name);
            } else {
                out += QLatin1Char('\\') + name; // a command Lookout doesn't know shows as written
            }
        } else {
            out += c;
            ++r.at;
        }
        if (single)
            break;
    }
    return out;
}

} // namespace tex

// Markdown's own characters in math are escaped, so a_1 * b doesn't turn italic halfway.
QString escapeMarkdown(const QString &text) {
    QString out;
    for (const QChar c : text) {
        if (QStringLiteral("\\*_`[]<>#|~").contains(c))
            out += QLatin1Char('\\');
        out += c;
    }
    return out;
}

QString mathSpan(const QString &tex) {
    const QString unicode = texToUnicode(tex).trimmed();
    return unicode.isEmpty() ? QString() : QStringLiteral("*") + escapeMarkdown(unicode) + QStringLiteral("*");
}

// Inline $…$ in one line of prose: an opening $ is followed by something other than a space, a closing
// $ comes after something other than a space and isn't followed by a digit, and \$ is a dollar sign.
// Code spans are left as they are.
QString inlineMath(const QString &line) {
    QString out;
    int i = 0;
    while (i < line.size()) {
        const QChar c = line.at(i);
        if (c == '`') {
            const int end = line.indexOf('`', i + 1);
            const int stop = end < 0 ? line.size() : end + 1;
            out += line.mid(i, stop - i);
            i = stop;
            continue;
        }
        if (c == '\\' && i + 1 < line.size() && line.at(i + 1) == '$') {
            out += QStringLiteral("\\$");
            i += 2;
            continue;
        }
        if (c == '$' && i + 1 < line.size() && !line.at(i + 1).isSpace() && line.at(i + 1) != '$') {
            int end = i + 1;
            while (end < line.size()) {
                if (line.at(end) == '\\') {
                    end += 2;
                    continue;
                }
                if (line.at(end) == '$')
                    break;
                ++end;
            }
            const bool closes = end < line.size() && !line.at(end - 1).isSpace()
                             && !(end + 1 < line.size() && line.at(end + 1).isDigit());
            if (closes) {
                out += mathSpan(line.mid(i + 1, end - i - 1));
                i = end + 1;
                continue;
            }
        }
        out += c;
        ++i;
    }
    return out;
}

} // namespace

QString texToUnicode(const QString &tex) {
    tex::Reader reader{tex};
    return tex::expression(reader, QChar());
}

QList<Entry> fromRows(const QJsonArray &rows) {
    static const QStringList notices{"model_switch",  "async_delegation_complete", "process_complete",
                                     "auto_continue", "personality_switch",        "failed_turn"};
    QList<Entry> entries;
    bool inTurn = false; // the last entry is an assistant turn still taking rows
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        const QString role = row.value("role").toString();
        const QString kind = row.value("display_kind").toString();
        if (kind == QLatin1String("hidden"))
            continue;
        if (role == QLatin1String("tool")) {
            // The output of a call the turn made: it goes on that call's step.
            if (!inTurn || entries.isEmpty())
                continue;
            QJsonArray &steps = entries.last().steps;
            const QString id = row.value("tool_call_id").toString();
            int match = -1;
            for (int i = 0; i < steps.size() && match < 0; ++i) {
                const QJsonObject step = steps.at(i).toObject();
                if (step.value("status").toString() == QLatin1String("pending") && step.value("id").toString() == id)
                    match = i;
            }
            QJsonObject step = match >= 0 ? steps.at(match).toObject()
                                          : Steps::stored(QJsonObject{{"id", id}, {"tool_name", row.value("tool_name")}},
                                                          int(entries.last().text.size()));
            Steps::storedResult(step, row);
            if (match >= 0)
                steps.replace(match, step);
            else
                steps.append(step);
            continue;
        }
        if (notices.contains(kind)) {
            const QString text = noticeText(kind, row);
            if (!text.isEmpty())
                entries.append(Entry{QStringLiteral("notice"), text, {}});
            inTurn = false;
            continue;
        }
        const qint64 rowId = row.value("id").toInteger();
        if (role == QLatin1String("user")) {
            const QString text = cleanUserText(rowText(row));
            const Attachments::Parsed parsed = Attachments::parseUserText(text);
            // A background heartbeat the gateway once stored as a user row.
            if ((!parsed.text.isEmpty() || !parsed.attachments.isEmpty()) && !text.startsWith(QLatin1String("[Background process")))
            {
                entries.append(Entry{QStringLiteral("user"), parsed.text, {}, rowId, reactions(row), parsed.attachments});
                entries.last().at = row.value("timestamp").toDouble();
            }
            inTurn = false;
        } else if (role == QLatin1String("assistant")) {
            const QString text = rowText(row).trimmed();
            QString reasoning = row.value("display_reasoning").toString();
            for (const char *key : {"reasoning", "reasoning_content", "reasoning_details"})
                if (reasoning.trimmed().isEmpty() && row.value(QLatin1String(key)).isString())
                    reasoning = row.value(QLatin1String(key)).toString();
            const QJsonArray calls = row.value("tool_calls").toArray();
            if (text.isEmpty() && calls.isEmpty() && reasoning.trimmed().isEmpty())
                continue;
            if (!inTurn || entries.isEmpty())
                entries.append(Entry{QStringLiteral("assistant"), QString(), {}});
            inTurn = true;
            Entry &turn = entries.last();
            if (!reasoning.trimmed().isEmpty())
                turn.steps.append(Steps::thought(reasoning, int(turn.text.size()), false));
            if (!text.isEmpty())
                turn.text += (turn.text.isEmpty() ? QString() : QStringLiteral("\n\n")) + text;
            if (!text.isEmpty() || turn.rowId == 0) {
                turn.rowId = rowId;
                turn.reactions = reactions(row);
            }
            if (const double at = row.value("timestamp").toDouble(); at > 0)
                turn.at = at;
            for (const QJsonValue &call : calls)
                turn.steps.append(Steps::stored(call.toObject(), int(turn.text.size())));
        }
    }
    QList<Entry> shown;
    for (Entry &entry : entries) {
        // A call no tool row answered: the turn stopped first, so the step reads done.
        for (int i = 0; i < entry.steps.size(); ++i) {
            QJsonObject step = entry.steps.at(i).toObject();
            if (step.value("status").toString() == QLatin1String("pending")) {
                step.insert("status", "done");
                entry.steps.replace(i, step);
            }
        }
        // A turn of nothing but a to-do update shows nothing.
        if (entry.kind == QLatin1String("assistant") && entry.text.isEmpty()
            && std::all_of(entry.steps.cbegin(), entry.steps.cend(), [](const QJsonValue &s) {
                   return Steps::hidden(s.toObject()) || s.toObject().value("type").toString() == QLatin1String("thought");
               }))
            continue;
        shown.append(entry);
    }
    // A scheduled job's run, mirrored into the chat: one line that opens on the report, the bot's own bubble when it
    // asks you questions the reply right after doesn't ask again, and nothing when the run was silent.
    for (int i = 0; i < shown.size(); ++i) {
        Entry &entry = shown[i];
        if ((entry.kind != QLatin1String("user") && entry.kind != QLatin1String("assistant")) || !entry.steps.isEmpty())
            continue;
        const auto delivery = Cron::parse(entry.text);
        if (!delivery)
            continue;
        if (delivery->body == Cron::SilentBody || delivery->body.isEmpty()) {
            shown.removeAt(i--);
            continue;
        }
        const QString next = i + 1 < shown.size() && shown.at(i + 1).kind == QLatin1String("assistant") ? shown.at(i + 1).text : QString();
        entry.kind = Cron::asksQuestions(delivery->job, delivery->body) && !Cron::replyRepeats(delivery->body, next)
                         ? QStringLiteral("assistant") : QStringLiteral("cron");
        entry.text = delivery->body;
        entry.job = delivery->job;
        entry.attachments = {};
    }
    return shown;
}

namespace {
// A Link approval address, bare or as `<https://…>`, reads as what it does ("Approve in Link"), as in HQ; the link
// still opens it. Addresses already written as a link's target, and those inside `code`, are left alone.
QString approvalWords(const QString &line) {
    if (!line.contains(QLatin1String("https://")))
        return line;
    static const QRegularExpression address(QStringLiteral("(?<![\\(\\[\\w])<?https://[^\\s<>()\\[\\]`]+>?"));
    QString out;
    qsizetype at = 0;
    QRegularExpressionMatchIterator it = address.globalMatch(line);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (line.left(m.capturedStart()).count(QLatin1Char('`')) % 2 == 1)
            continue; // inside inline code
        QString found = m.captured();
        const bool angled = found.startsWith(QLatin1Char('<'));
        if (angled != found.endsWith(QLatin1Char('>')))
            continue;
        if (angled)
            found = found.mid(1, found.size() - 2);
        qsizetype length = found.size();
        while (length > 0 && QStringLiteral(".,;:!?").contains(found.at(length - 1)))
            --length;
        const QString url = found.left(length);
        if (url.size() > 2048 || Shopping::approvalService(QUrl(url, QUrl::StrictMode)) != QLatin1String("Link"))
            continue;
        out += line.mid(at, m.capturedStart() - at);
        out += QStringLiteral("[%1](%2)").arg(Shopping::approveLabel(QStringLiteral("Link")), url);
        out += found.mid(length);
        at = m.capturedEnd();
    }
    return at == 0 ? line : out + line.mid(at);
}
} // namespace

QString prepareMarkdown(const QString &text) {
    static const QRegularExpression thinking(
        QStringLiteral("^[ \\t]*<(think|thinking|reasoning|thought|reasoning_scratchpad|scratchpad|analysis)>"),
        QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = text.split(QLatin1Char('\n'));
    QStringList out;
    bool inFence = false;
    QString thinkingTag; // set while inside a thinking block
    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines.at(i);
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (!inFence && thinkingTag.isEmpty()) {
            const QRegularExpressionMatch open = thinking.match(line);
            if (open.hasMatch()) {
                const QString close = QStringLiteral("</%1>").arg(open.captured(1));
                const int end = line.indexOf(close, 0, Qt::CaseInsensitive);
                if (end < 0) {
                    thinkingTag = close;
                    continue;
                }
                line = line.mid(end + close.size());
                if (line.trimmed().isEmpty())
                    continue;
            }
        } else if (!thinkingTag.isEmpty()) {
            const int end = line.indexOf(thinkingTag, 0, Qt::CaseInsensitive);
            if (end < 0)
                continue;
            line = line.mid(end + thinkingTag.size());
            thinkingTag.clear();
            if (line.trimmed().isEmpty())
                continue;
        }
        if (isFence(line)) {
            inFence = !inFence;
            out.append(line);
            continue;
        }
        if (!inFence && line.trimmed().startsWith(QLatin1String("$$"))) {
            // Display math, on its own lines or one: a paragraph of its own.
            QString tex = line.trimmed().mid(2);
            while (!tex.contains(QLatin1String("$$")) && i + 1 < lines.size())
                tex += QLatin1Char(' ') + lines.at(++i).trimmed();
            const int close = tex.indexOf(QLatin1String("$$"));
            const QString after = close >= 0 ? tex.mid(close + 2).trimmed() : QString();
            if (close >= 0)
                tex.truncate(close);
            if (!out.isEmpty() && !out.last().trimmed().isEmpty())
                out.append(QString());
            out.append(mathSpan(tex));
            out.append(QString());
            if (!after.isEmpty())
                out.append(inlineMath(after));
            continue;
        }
        if (!inFence)
            line = approvalWords(inlineMath(line));
        // A single newline in prose is a line break, as in HQ. Markdown's own hard break makes Qt start a
        // new block, which draws as a paragraph, so the next line joins this one after a Unicode line
        // separator instead: Qt breaks the line there and the paragraph stays one.
        if (!inFence && !out.isEmpty() && joinsPrevious(out.last(), line)) {
            out.last() += QChar(QChar::LineSeparator) + line.trimmed();
            continue;
        }
        out.append(line);
    }
    return out.join(QLatin1Char('\n'));
}

QJsonArray reactions(const QJsonObject &row) {
    QJsonArray listed = row.value("reactions").toArray();
    if (!row.value("reactions").isArray()) {
        QJsonValue meta = row.value("display_metadata");
        if (meta.isString())
            meta = QJsonDocument::fromJson(meta.toString().toUtf8()).object();
        listed = meta.toObject().value("reactions").toArray();
    }
    QJsonArray kept;
    for (const QJsonValue &value : listed) {
        const QJsonObject item = value.toObject();
        const QString emoji = item.value("emoji").toString().trimmed();
        if (emoji.isEmpty() || emoji.size() > 32)
            continue;
        const QString author = item.value("author").toString().trimmed().toLower();
        QJsonObject reaction{{"emoji", emoji}, {"author", author.isEmpty() ? QStringLiteral("user") : author}};
        if (item.value("at").isDouble())
            reaction.insert("at", item.value("at"));
        bool replaced = false;
        for (int i = 0; i < kept.size() && !replaced; ++i)
            if (kept.at(i).toObject().value("author") == reaction.value("author")) {
                kept.replace(i, reaction);
                replaced = true;
            }
        if (!replaced && kept.size() < 64)
            kept.append(reaction);
    }
    return kept;
}

QVariantList reactionChips(const QJsonArray &reactions) {
    QVariantList chips;
    for (const QJsonValue &value : reactions) {
        const QJsonObject reaction = value.toObject();
        const QString emoji = reaction.value("emoji").toString();
        const bool mine = reaction.value("author").toString() == QLatin1String("user");
        bool counted = false;
        for (QVariant &chip : chips) {
            QVariantMap map = chip.toMap();
            if (map.value("emoji").toString() == emoji) {
                map.insert("count", map.value("count").toInt() + 1);
                map.insert("mine", map.value("mine").toBool() || mine);
                chip = map;
                counted = true;
                break;
            }
        }
        if (!counted)
            chips.append(QVariantMap{{"emoji", emoji}, {"count", 1}, {"mine", mine}});
    }
    return chips;
}

QJsonArray withMine(const QJsonArray &reactions, const QString &emoji) {
    QJsonArray out;
    bool placed = false;
    for (const QJsonValue &value : reactions) {
        if (value.toObject().value("author").toString() != QLatin1String("user")) {
            out.append(value);
        } else if (!emoji.isEmpty() && !placed) {
            out.append(QJsonObject{{"emoji", emoji}, {"author", "user"}});
            placed = true;
        }
    }
    if (!emoji.isEmpty() && !placed)
        out.append(QJsonObject{{"emoji", emoji}, {"author", "user"}});
    return out;
}

} // namespace Transcript
