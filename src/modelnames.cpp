// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "modelnames.h"

#include <QHash>
#include <QRegularExpression>

#include <functional>

namespace {
QRegularExpression rx(const QString &pattern, bool ignoreCase = false) {
    return QRegularExpression(pattern, ignoreCase ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption);
}

// Every match of `pattern` replaced by what `with` makes of it.
QString replaced(const QString &text, const QRegularExpression &pattern,
                 const std::function<QString(const QRegularExpressionMatch &)> &with) {
    QString out;
    qsizetype last = 0;
    for (auto it = pattern.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        out += text.mid(last, match.capturedStart() - last) + with(match);
        last = match.capturedEnd();
    }
    return out + text.mid(last);
}

QString titleCase(const QString &text) {
    static const QRegularExpression wordStart = rx(QStringLiteral("\\b\\w"));
    return replaced(text, wordStart, [](const QRegularExpressionMatch &m) { return m.captured().toUpper(); }).trimmed();
}

QString vendorCasing(const QString &text) {
    static const QRegularExpression parameters = rx(QStringLiteral("\\b(a?)(\\d+(?:\\.\\d+)?)b\\b"), true);
    static const QList<QPair<QRegularExpression, QString>> vendors{
        {rx(QStringLiteral("\\bDeepseek\\b")), QStringLiteral("DeepSeek")}, {rx(QStringLiteral("\\bGlm\\b")), QStringLiteral("GLM")},
        {rx(QStringLiteral("\\bMinimax\\b")), QStringLiteral("MiniMax")}, {rx(QStringLiteral("\\bOpenai\\b")), QStringLiteral("OpenAI")},
        {rx(QStringLiteral("\\bErnie\\b")), QStringLiteral("ERNIE")}, {rx(QStringLiteral("\\bMimo\\b")), QStringLiteral("MiMo")},
        {rx(QStringLiteral("\\bBge\\b")), QStringLiteral("BGE")}, {rx(QStringLiteral("\\bVl\\b")), QStringLiteral("VL")},
        {rx(QStringLiteral("\\bIt\\b")), QStringLiteral("IT")}, {rx(QStringLiteral("\\bFp8\\b")), QStringLiteral("FP8")},
        {rx(QStringLiteral("\\bAi\\b")), QStringLiteral("AI")}};
    QString cased = replaced(text, parameters, [](const QRegularExpressionMatch &m) {
        return m.captured(1).toUpper() + m.captured(2) + QStringLiteral("B");
    });
    for (const auto &[pattern, name] : vendors)
        cased.replace(pattern, name);
    return cased;
}

QString prettifyBase(const QString &base) {
    static const QRegularExpression claude = rx(QStringLiteral("^claude-"), true);
    static const QRegularExpression digitHyphenDigit = rx(QStringLiteral("(\\d)-(?=\\d)"));
    static const QRegularExpression gpt = rx(QStringLiteral("^gpt-"), true);
    static const QRegularExpression gemini = rx(QStringLiteral("^gemini-"), true);
    if (claude.match(base).hasMatch()) {
        QString s = QString(base).remove(claude);
        s.replace(digitHyphenDigit, QStringLiteral("\\1."));
        return vendorCasing(titleCase(s.replace(QLatin1Char('-'), QLatin1Char(' '))));
    }
    if (gpt.match(base).hasMatch())
        return QString(base).replace(gpt, QStringLiteral("GPT-"));
    if (gemini.match(base).hasMatch())
        return vendorCasing(titleCase(QString(base).replace(gemini, QStringLiteral("Gemini ")).replace(QLatin1Char('-'), QLatin1Char(' '))));
    return vendorCasing(titleCase(QString(base).replace(QLatin1Char('-'), QLatin1Char(' '))));
}

struct Split {
    QString base;
    QString variant;
    QString quant;
};

// A variant tag and a GGUF quant, in either order.
Split splitTrailingTags(const QString &input) {
    static const QList<QPair<QRegularExpression, QString>> variants{
        {rx(QStringLiteral("-fast$"), true), QStringLiteral("Fast")}, {rx(QStringLiteral("-flash$"), true), QStringLiteral("Flash")},
        {rx(QStringLiteral("-thinking$"), true), QStringLiteral("Thinking")},
        {rx(QStringLiteral("-preview$"), true), QStringLiteral("Preview")}, {rx(QStringLiteral("-latest$"), true), QStringLiteral("Latest")}};
    static const QRegularExpression quant = rx(QStringLiteral("-(?:UD-)?(Q\\d(?:_[A-Z0-9]+)*|IQ\\d(?:_[A-Z0-9]+)*|F16|BF16)$"), true);
    static const QRegularExpression instructTail = rx(QStringLiteral("-(?:Instruct|Chat)(?:-\\d{4})?$"), true);
    Split split{input, {}, {}};
    bool progress = true;
    while (progress) {
        progress = false;
        if (split.variant.isEmpty()) {
            for (const auto &[pattern, label] : variants) {
                if (!pattern.match(split.base).hasMatch())
                    continue;
                split.variant = label;
                split.base.remove(pattern);
                progress = true;
                break;
            }
        }
        const QRegularExpressionMatch m = quant.match(split.base);
        if (split.quant.isEmpty() && m.hasMatch()) {
            split.quant = m.captured(1).section(QLatin1Char('_'), 0, 0).toUpper();
            split.base.chop(m.capturedLength());
            split.base.remove(instructTail);
            progress = true;
        }
    }
    return split;
}

QString baseId(const QString &model) {
    const QString t = model.trimmed();
    const qsizetype slash = t.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? t : t.mid(slash + 1);
}

// The model's own id, out of a cloud provider's wrapping: a fine-tune, a route's suffix, Bedrock's and
// Vertex's marks, a quant after a colon. What came off is given as tags.
QString unwrap(QString id, QStringList *tags) {
    static const QRegularExpression fineTune = rx(QStringLiteral("^ft:([^:]+):"));
    static const QRegularExpression route = rx(QStringLiteral(":(free|beta|extended|nitro|floor|online|thinking|exacto)$"), true);
    static const QRegularExpression bedrockVendor = rx(QStringLiteral(
        "^(?:(?:us|eu|apac|ap|au|ca|jp|global|us-gov)\\.)?(?:anthropic|amazon|meta|cohere|ai21|mistral|deepseek|qwen|openai|"
        "writer|twelvelabs|stability|luma|minimax|moonshot|moonshotai|google|nvidia)\\."), true);
    static const QRegularExpression bedrockVersion = rx(QStringLiteral("-v\\d+(?::\\d+)?$"), true);
    static const QRegularExpression vertexPin = rx(QStringLiteral("@(?:\\d{8}|\\d{3}|latest|default)$"), true);
    static const QRegularExpression colonQuant = rx(QStringLiteral(":(?=(?:UD-)?(?:Q\\d(?:_[A-Z0-9]+)*|IQ\\d(?:_[A-Z0-9]+)*|F16|BF16)$)"), true);
    if (const QRegularExpressionMatch ft = fineTune.match(id); ft.hasMatch()) {
        id = ft.captured(1);
        tags->append(QStringLiteral("Fine-tuned"));
    }
    if (const QRegularExpressionMatch suffix = route.match(id); suffix.hasMatch()) {
        id.chop(suffix.capturedLength());
        const QString word = suffix.captured(1);
        tags->append(word.left(1).toUpper() + word.mid(1).toLower());
    }
    if (bedrockVendor.match(id).hasMatch())
        id = id.remove(bedrockVendor).remove(bedrockVersion);
    id.remove(vertexPin);
    id.replace(colonQuant, QStringLiteral("-"));
    return id;
}
} // namespace

namespace ModelNames {

QStringList reasoningEfforts() {
    return {QStringLiteral("minimal"), QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high"),
            QStringLiteral("xhigh"), QStringLiteral("max"), QStringLiteral("ultra")};
}

Parts displayParts(const QString &model) {
    static const QRegularExpression contextWindow = rx(QStringLiteral("\\[(\\d+[mk])\\]$"), true);
    static const QRegularExpression datePin = rx(QStringLiteral("-\\d{8}$"));
    static const QRegularExpression dashedDate = rx(QStringLiteral("-\\d{4}-\\d{2}-\\d{2}$"));
    static const QRegularExpression gguf = rx(QStringLiteral("-GGUF$"), true);
    QStringList wrapped;
    const Split split = splitTrailingTags(unwrap(baseId(model), &wrapped));
    QString base = split.base;
    QStringList tags;
    if (!split.variant.isEmpty())
        tags << split.variant;
    if (!split.quant.isEmpty())
        tags << split.quant;
    if (const QRegularExpressionMatch window = contextWindow.match(base); window.hasMatch()) {
        tags << window.captured(1).toUpper();
        base.chop(window.capturedLength());
    }
    for (const QString &tag : wrapped)
        if (!tags.contains(tag))
            tags << tag;
    base.remove(datePin).remove(dashedDate).remove(gguf);
    const QString pretty = prettifyBase(base);
    const QString trimmed = model.trimmed();
    return {pretty.isEmpty() ? (trimmed.isEmpty() ? QStringLiteral("No model") : trimmed) : pretty, tags.join(QLatin1Char(' '))};
}

QString displayName(const QString &model) {
    const Parts parts = displayParts(model);
    return parts.tag.isEmpty() ? parts.name : parts.name + QLatin1Char(' ') + parts.tag;
}

QString pillLabel(const QString &model, bool fast) {
    const QString name = displayParts(model).name;
    const QString tag = model.trimmed().isEmpty() ? QString() : fast ? QStringLiteral("Fast") : splitTrailingTags(baseId(model)).variant;
    return tag.isEmpty() ? name : name + QStringLiteral(" · ") + tag;
}

QString plainProviderName(const QString &name) {
    static const QHash<QString, QString> hermes{
        {"nous", "Nous Portal"}, {"fireworks", "Fireworks AI"}, {"openrouter", "OpenRouter"}, {"moa", "Mixture of Agents"},
        {"novita", "NovitaAI"}, {"lmstudio", "LM Studio"}, {"anthropic", "Anthropic"},
        {"openai-codex", "ChatGPT or Codex Subscription"}, {"openai-api", "OpenAI API"}, {"openai", "OpenAI"},
        {"alibaba", "Qwen Cloud"}, {"xai-oauth", "xAI Grok OAuth"}, {"xiaomi", "Xiaomi MiMo"},
        {"tencent-tokenhub", "Tencent TokenHub"}, {"tencent-tokenplan", "Tencent TokenPlan"}, {"nvidia", "NVIDIA NIM"},
        {"copilot", "GitHub Copilot"}, {"copilot-acp", "GitHub Copilot ACP"}, {"huggingface", "Hugging Face"},
        {"gemini", "Google AI Studio"}, {"vertex", "Google Vertex AI"}, {"deepseek", "DeepSeek"}, {"xai", "xAI"},
        {"zai", "Z.AI / GLM"}, {"kimi-coding", "Kimi / Kimi Coding Plan"}, {"kimi-coding-cn", "Kimi / Moonshot"},
        {"stepfun", "StepFun Step Plan"}, {"minimax", "MiniMax"}, {"minimax-oauth", "MiniMax"}, {"minimax-cn", "MiniMax"},
        {"ollama-cloud", "Ollama Cloud"}, {"ollama", "Ollama"}, {"arcee", "Arcee AI"}, {"gmi", "GMI Cloud"},
        {"kilocode", "Kilo Code"}, {"opencode-zen", "OpenCode Zen"}, {"opencode-go", "OpenCode Go"},
        {"bedrock", "AWS Bedrock"}, {"azure-foundry", "Azure Foundry"}, {"ai-gateway", "Vercel AI Gateway"},
        {"qwen-oauth", "Qwen OAuth"}, {"claude-code", "Claude Code"}, {"custom", "Custom endpoint"}};
    static const QRegularExpression bareSlug = rx(QStringLiteral("^[A-Za-z0-9]+(?:[_-]+[A-Za-z0-9]+)+$"));
    static const QRegularExpression bracketGroup = rx(QStringLiteral("\\s*[(\\[][^)\\]]*[)\\]]\\s*"));
    static const QRegularExpression sdkWord = rx(QStringLiteral("\\b(?:Direct)?SDK\\b"), true);
    static const QRegularExpression spaces = rx(QStringLiteral("\\s+"));
    const QString bare = name.trimmed();
    if (bareSlug.match(bare).hasMatch()) {
        if (hermes.contains(bare.toLower()))
            return hermes.value(bare.toLower());
        static const QRegularExpression separators = rx(QStringLiteral("[-_]"));
        const QStringList words = bare.split(separators, Qt::SkipEmptyParts);
        QStringList kept;
        for (const QString &word : words)
            if (!QStringList{"sdk", "directsdk", "experimental"}.contains(word.toLower()))
                kept << word;
        return vendorCasing(titleCase((kept.isEmpty() ? words : kept).join(QLatin1Char(' '))));
    }
    QString plain = QString(name).replace(bracketGroup, QStringLiteral(" ")).replace(sdkWord, QStringLiteral(" "));
    plain = plain.replace(spaces, QStringLiteral(" ")).trimmed();
    return plain.isEmpty() ? name.trimmed() : plain;
}

QString effortLabel(const QString &level) {
    static const QHash<QString, QString> names{{"none", "Off"}, {"minimal", "Minimal"}, {"low", "Low"}, {"medium", "Medium"},
                                               {"high", "High"}, {"xhigh", "Extra High"}, {"max", "Max"}, {"ultra", "Ultra"}};
    if (names.contains(level))
        return names.value(level);
    static const QRegularExpression separators = rx(QStringLiteral("[_-]+"));
    static const QRegularExpression wordStart = rx(QStringLiteral("\\b\\w"));
    return replaced(QString(level).replace(separators, QStringLiteral(" ")), wordStart,
                    [](const QRegularExpressionMatch &m) { return m.captured().toUpper(); });
}

} // namespace ModelNames
