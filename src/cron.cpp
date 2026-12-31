// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "cron.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace Cron {

namespace {
QString withoutUrls(const QString &text) {
    static const QRegularExpression url(QStringLiteral("https?://\\S+"), QRegularExpression::CaseInsensitiveOption);
    return text.contains(QStringLiteral("://")) ? QString(text).remove(url) : text;
}
bool startsWithName(const QString &text, const QString &name, const QString &separators, int *after) {
    if (name.isEmpty() || text.size() <= name.size() || text.left(name.size()).compare(name, Qt::CaseInsensitive) != 0)
        return false;
    if (!separators.contains(text.at(name.size())))
        return false;
    int i = int(name.size());
    while (i < text.size() && separators.contains(text.at(i)))
        ++i;
    *after = i;
    return true;
}
// Markdown marks, heading hashes and link addresses off, every run of white space as one space.
QString plainLine(const QString &text) {
    QString t = text;
    static const QRegularExpression link(QStringLiteral("!?\\[([^\\]]*)\\]\\([^)]*\\)"));
    static const QRegularExpression heading(QStringLiteral("(?m)^\\s{0,3}#{1,6}\\s+"));
    static const QRegularExpression bullet(QStringLiteral("(?m)^\\s*(?:[-*+]|>)\\s+"));
    static const QRegularExpression marks(QStringLiteral("(\\*\\*|__|\\*|`+|~~)"));
    static const QRegularExpression space(QStringLiteral("\\s+"));
    t.replace(link, QStringLiteral("\\1"));
    t.remove(heading);
    t.remove(bullet);
    t.remove(marks);
    t = t.replace(space, QStringLiteral(" ")).trimmed();
    return t.size() > 400 ? t.left(399).trimmed() + QChar(0x2026) : t;
}
} // namespace

std::optional<Delivery> parse(const QString &text) {
    static const QRegularExpression wrapper(QStringLiteral(
        "^(?:\\[Cron delivery: ([^\\]\\n]{1,160})\\]|Cronjob Response: ([^\\n]{1,160})|\\[Cronjob \"([^\"\\n]{1,160})\" output\\b[^\\]\\n]*\\])[ \\t]*(?:\\r?\\n|$)"));
    static const QRegularExpression jobId(QStringLiteral("^\\(job_id: [^)\\n]*\\)[ \\t]*\\n"));
    static const QRegularExpression rule(QStringLiteral("^-{3,}[ \\t]*\\n"));
    static const QRegularExpression footer(QStringLiteral(
        "\\n+(?:To stop or manage this job, send me a new message[^\\n]*|Note: The agent cannot see this message[^\\n]*)\\s*$"));
    qsizetype start = 0;
    while (start < text.size() && text.at(start).isSpace())
        ++start;
    const QString head = text.mid(start);
    if (!head.startsWith(QLatin1String("[Cron delivery: ")) && !head.startsWith(QLatin1String("Cronjob Response: "))
        && !head.startsWith(QLatin1String("[Cronjob \"")))
        return std::nullopt;
    const auto m = wrapper.match(head);
    if (!m.hasMatch())
        return std::nullopt;
    const QString job = (m.captured(1) + m.captured(2) + m.captured(3)).trimmed();
    if (job.isEmpty())
        return std::nullopt;
    QString body = head.mid(m.capturedEnd(0));
    body.remove(jobId);
    body.remove(rule);
    body = QString(QLatin1Char('\n') + body).remove(footer);
    return Delivery{job, body.trimmed()};
}

QString humanJobTitle(const QString &name) {
    static const QRegularExpression slug(QStringLiteral("^[a-z0-9]+(?:[-_][a-z0-9]+)+$"));
    static const QSet<QString> acronyms{"ai", "api", "ap", "ci", "cpu", "crm", "csv", "dm", "dns", "gpu", "http", "id", "ios", "json",
                                        "kpi", "llm", "mcp", "os", "pdf", "pr", "qa", "rss", "seo", "sms", "sql", "ssh", "tts", "ui",
                                        "url", "ux"};
    static const QHash<QString, QString> known{{"ios", "iOS"}, {"macos", "macOS"}, {"iphone", "iPhone"}, {"ipad", "iPad"}};
    const QString text = name.trimmed();
    if (!slug.match(text).hasMatch())
        return name;
    QStringList words = text.split(QRegularExpression(QStringLiteral("[-_]")));
    for (int i = 0; i < words.size(); ++i) {
        QString &w = words[i];
        if (known.contains(w))
            w = known.value(w);
        else if (acronyms.contains(w))
            w = w.toUpper();
        else if (i == 0)
            w[0] = w.at(0).toUpper();
    }
    return words.join(QLatin1Char(' '));
}

QString jobName(const QString &job, const QString &bot) {
    const QString name = bot.trimmed(), whole = job.trimmed();
    QString rest = whole;
    int after = 0;
    if (startsWithName(rest, name, QStringLiteral(" :-\u2013\u2014_"), &after))
        rest = rest.mid(after);
    if (rest.isEmpty())
        rest = whole;
    QString words = humanJobTitle(rest);
    if (!words.isEmpty())
        words[0] = words.at(0).toUpper();
    return words;
}

QString withoutJobLead(const QString &body, const QString &job) {
    const auto squash = [](const QString &s) {
        QString out;
        for (const QChar c : s)
            if (c.isLetterOrNumber())
                out += c.toLower();
        return out;
    };
    const QString key = squash(job);
    const qsizetype colon = body.indexOf(QLatin1Char(':'));
    if (key.isEmpty() || colon < 0 || body.left(colon).contains(QLatin1Char('\n')) || squash(body.left(colon)) != key)
        return body;
    const QString rest = body.mid(colon + 1).trimmed();
    return rest.isEmpty() ? body : rest;
}

QString botFor(const QString &job, const QHash<QString, QString> &roster) {
    const QString text = job.trimmed().toLower();
    QString best;
    int length = 0;
    static const QString separators = QStringLiteral(" \t:\u00b7\u2013\u2014-");
    for (auto it = roster.cbegin(); it != roster.cend(); ++it) {
        const QString profile = it.key();
        for (const QString &label : {it.value(), profile, profile == QLatin1String("default") ? QStringLiteral("Hermes") : QString()}) {
            const QString value = label.trimmed().toLower();
            if (value.isEmpty() || !text.startsWith(value))
                continue;
            if (text.size() > value.size() && !separators.contains(text.at(value.size())))
                continue;
            if (value.size() > length) {
                length = int(value.size());
                best = it.value().isEmpty() ? profile : it.value();
            }
        }
    }
    return best;
}

QString title(const QString &job, const QString &bot, const QString &body) {
    const QString name = jobName(job, bot), words = plainLine(withoutJobLead(body, job));
    return words.isEmpty() ? name : name + QStringLiteral(": ") + words;
}

bool asksQuestions(const QString &job, const QString &body) {
    const QString trimmed = body.trimmed();
    if (trimmed.isEmpty() || trimmed == SilentBody)
        return false;
    const QString clean = withoutUrls(trimmed);
    if (!clean.contains(QLatin1Char('?')))
        return false;
    static const QRegularExpression questionJob(QStringLiteral("\\bquestions?\\b"), QRegularExpression::CaseInsensitiveOption);
    if (questionJob.match(job).hasMatch())
        return true;
    static const QRegularExpression numbered(QStringLiteral("^\\s*\\d+[.)]\\s+"));
    int count = 0;
    for (const QString &l : clean.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        if (numbered.match(l).hasMatch() && l.contains(QLatin1Char('?')))
            ++count;
    return count >= 2;
}

bool replyRepeats(const QString &body, const QString &reply) {
    const int asked = int(withoutUrls(body).count(QLatin1Char('?')));
    const QString words = reply.trimmed();
    if (asked < 1 || words.isEmpty() || words == SilentBody)
        return false;
    const int again = int(withoutUrls(words).count(QLatin1Char('?')));
    return asked == 1 ? again >= 1 : again >= 2;
}

} // namespace Cron
