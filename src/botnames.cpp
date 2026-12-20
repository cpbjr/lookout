// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "botnames.h"

#include <QRegularExpression>
#include <QStringList>

namespace BotNames {

namespace {
QString slugify(const QString &value) {
    QString out;
    bool dash = false;
    for (const QChar ch : value.toLower()) {
        const bool keep = (ch >= u'a' && ch <= u'z') || (ch >= u'0' && ch <= u'9') || ch == u'_' || ch == u'-';
        if (keep && ch != u'-') {
            out += ch;
            dash = false;
        } else if (!dash) {
            out += QLatin1Char('-');
            dash = true;
        }
    }
    while (out.startsWith(QLatin1Char('-')))
        out.remove(0, 1);
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    return out;
}
} // namespace

QString slug(const QString &name) {
    QString folded;
    const QString text = name.trimmed().normalized(QString::NormalizationForm_C);
    for (qsizetype i = 0; i < text.size(); ++i) {
        const char32_t code = text.at(i).isHighSurrogate() && i + 1 < text.size()
                                  ? QChar::surrogateToUcs4(text.at(i), text.at(i + 1)) : text.at(i).unicode();
        const QString one = QString::fromUcs4(&code, 1);
        if (code > 0xFFFF)
            ++i;
        if (!one.at(0).isLetterOrNumber() && code <= 0xFFFF) {
            folded += one;
            continue;
        }
        if (code > 0xFFFF) { // outside the basic plane: emoji and the like, which are no letters
            folded += QLatin1Char(' ');
            continue;
        }
        QString plain;
        for (const QChar c : one.normalized(QString::NormalizationForm_KD))
            if (c.category() != QChar::Mark_NonSpacing && c.category() != QChar::Mark_SpacingCombining
                && c.category() != QChar::Mark_Enclosing)
                plain += c;
        bool ascii = !plain.isEmpty();
        for (const QChar c : std::as_const(plain))
            ascii = ascii && c.unicode() < 128 && c.isLetterOrNumber();
        folded += ascii ? plain : QStringLiteral("-u%1-").arg(uint(code), 0, 16);
    }
    QString out = slugify(folded);
    if (out.size() > 64) {
        const qsizetype cut = out.left(64).lastIndexOf(QLatin1Char('-'));
        out = out.left(cut > 0 ? cut : 64);
        while (out.endsWith(QLatin1Char('-')))
            out.chop(1);
    }
    return out;
}

bool valid(const QString &slug) {
    static const QRegularExpression re(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}$"));
    return re.match(slug).hasMatch();
}

QString title(const QString &name, const QString &title) {
    const QString t = title.trimmed();
    if (!t.isEmpty())
        return t;
    for (const QChar c : name.trimmed())
        if (c.unicode() < 0x20 || c.unicode() > 0x7E)
            return name.trimmed();
    return {};
}

QString displayName(const QString &slug, const QString &title) {
    QString base = title.trimmed().isEmpty() ? slug : title.trimmed();
    base.replace(QRegularExpression(QStringLiteral("[-_]+")), QStringLiteral(" "));
    QString out;
    bool start = true;
    for (const QChar c : std::as_const(base)) {
        const bool word = c.isLetterOrNumber() || c == u'_';
        out += start && word ? c.toUpper() : c;
        start = !word;
    }
    return out;
}

QString soul(const QString &slug, const QString &title, const QString &description) {
    const QString d = displayName(slug, title);
    QStringList lines{QStringLiteral("# ") + d, QString()};
    if (!title.trimmed().isEmpty())
        lines << QStringLiteral("**Role:** ") + title.trimmed();
    if (!description.trimmed().isEmpty())
        lines << QStringLiteral("**Mission:** ") + description.trimmed();
    lines << QString()
          << QStringLiteral("You are %1, a persistent named agent (profile `%2`) on this machine.").arg(d, slug)
          << QStringLiteral("You keep your own memory, skills, and conversation history across sessions.");
    return lines.join(QLatin1Char('\n'));
}

} // namespace BotNames
