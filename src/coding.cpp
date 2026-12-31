// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "coding.h"

#include <QCoreApplication>
#include <QJsonArray>

namespace Coding {

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Coding)
};
} // namespace

std::optional<PR> fromJson(const QJsonObject &o) {
    static const QStringList states{"none", "draft", "open", "merged", "closed", "unknown"};
    PR pr;
    pr.state = o.value("state").toString();
    if (!states.contains(pr.state))
        return std::nullopt;
    pr.repo = o.value("repo").toString().trimmed();
    pr.branch = o.value("branch").toString().trimmed();
    pr.title = o.value("title").toString().trimmed();
    const double number = o.value("number").toDouble();
    pr.number = number > 0 && number < 1e9 ? int(number) : 0;
    const QUrl url(o.value("url").toString());
    if (url.scheme() == QLatin1String("https") && url.host() == QLatin1String("github.com"))
        pr.url = url;
    pr.manual = o.value("manual").toBool();
    const QJsonObject checks = o.value("checks").toObject();
    const QString cs = checks.value("state").toString();
    if (cs == QLatin1String("passed") || cs == QLatin1String("failed") || cs == QLatin1String("running"))
        pr.checks = Checks{cs, checks.value("passed").toInt(), checks.value("failed").toInt(), checks.value("running").toInt()};
    if (o.value("items").isArray()) {
        int waiting = 0;
        for (const QJsonValue &item : o.value("items").toArray()) {
            const QString s = item.toObject().value("state").toString();
            waiting += s == QLatin1String("draft") || s == QLatin1String("open") ? 1 : 0;
        }
        pr.waiting = waiting;
    } else {
        pr.waiting = pr.state == QLatin1String("draft") || pr.state == QLatin1String("open") ? 1 : 0;
    }
    return pr;
}

QString mark(const PR &pr) {
    if (pr.state == QLatin1String("none") || pr.state == QLatin1String("unknown"))
        return {};
    if (pr.state == QLatin1String("merged"))
        return Words::tr("Merged");
    if (pr.state == QLatin1String("closed"))
        return Words::tr("Closed");
    const QString name = pr.number > 0 ? QStringLiteral("#%1").arg(pr.number) : Words::tr("Branch");
    if (pr.state == QLatin1String("draft"))
        return pr.number > 0 ? Words::tr("%1 Draft").arg(name) : Words::tr("Draft");
    const QString sign = pr.checks.state == QLatin1String("passed") ? QStringLiteral(" ✓")
                       : pr.checks.state == QLatin1String("failed") ? QStringLiteral(" ✗")
                       : pr.checks.state == QLatin1String("running") ? QStringLiteral(" …") : QString();
    return name + sign;
}

QString words(const PR &pr) {
    if (pr.state == QLatin1String("none") || pr.state == QLatin1String("unknown"))
        return {};
    const QString name = pr.number > 0 ? Words::tr("Pull request #%1").arg(pr.number) : Words::tr("The branch");
    QString out = pr.state == QLatin1String("merged") ? Words::tr("%1 is merged.").arg(name)
                : pr.state == QLatin1String("closed") ? (pr.manual ? Words::tr("You marked %1 closed.").arg(name) : Words::tr("%1 is closed.").arg(name))
                : pr.state == QLatin1String("draft") ? Words::tr("%1 is a draft.").arg(name)
                                                     : Words::tr("%1 is open.").arg(name);
    if (pr.state == QLatin1String("open") || pr.state == QLatin1String("draft")) {
        if (pr.checks.state == QLatin1String("passed"))
            out += QLatin1Char(' ') + Words::tr("Checks pass.");
        else if (pr.checks.state == QLatin1String("failed"))
            out += QLatin1Char(' ') + Words::tr("%n checks failed.", nullptr, qMax(1, pr.checks.failed));
        else if (pr.checks.state == QLatin1String("running"))
            out += QLatin1Char(' ') + Words::tr("Checks are running.");
    }
    if (!pr.title.isEmpty())
        out = pr.title + QStringLiteral(" · ") + out;
    return out;
}

bool failing(const std::optional<PR> &pr, bool archived) {
    if (!pr || archived)
        return false;
    return (pr->state == QLatin1String("open") || pr->state == QLatin1String("draft"))
        && (pr->checks.state == QLatin1String("failed") || pr->checks.failed > 0);
}

Bucket bucket(const ChatState &chat, const std::optional<PR> &pr) {
    if (chat.needsInput)
        return Bucket::NeedsYou;
    if (chat.unread && !chat.working)
        return Bucket::NeedsYou;
    if (!chat.working && chat.archived)
        return Bucket::Done;
    if (failing(pr, chat.archived))
        return Bucket::NeedsYou;
    if (pr && pr->state == QLatin1String("open") && !chat.working && pr->checks.state == QLatin1String("passed")
        && pr->checks.passed > 0 && pr->checks.failed == 0 && pr->checks.running == 0)
        return Bucket::Ready;
    if (pr && (pr->state == QLatin1String("merged") || pr->state == QLatin1String("closed")) && !chat.working)
        return Bucket::Done;
    return Bucket::Active;
}

QString title(Bucket bucket) {
    switch (bucket) {
    case Bucket::NeedsYou:
        return Words::tr("Needs You");
    case Bucket::Ready:
        return Words::tr("Ready for Review");
    case Bucket::Active:
        return Words::tr("Active");
    case Bucket::Done:
        return Words::tr("Done");
    }
    return {};
}

} // namespace Coding
