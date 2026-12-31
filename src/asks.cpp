// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "asks.h"

#include "shopping.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QVariantList>

namespace Asks {

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Asks)
};

QString trimmed(const QJsonValue &value) {
    return value.isString() ? value.toString().trimmed() : QString();
}
// One line of at most max characters.
QString line(const QJsonValue &value, int max) {
    QStringList parts;
    for (const QString &l : trimmed(value).split(QRegularExpression(QStringLiteral("[\\r\\n]+"))))
        if (const QString t = l.trimmed(); !t.isEmpty())
            parts << t;
    const QString text = parts.join(QLatin1Char(' '));
    return text.size() <= max ? text : text.left(max - 1).trimmed() + QChar(0x2026);
}
QString oneLine(const QString &words) {
    QStringList parts;
    for (const QString &l : words.split(QLatin1Char('\n')))
        if (const QString t = l.trimmed(); !t.isEmpty())
            parts << t;
    return parts.join(QLatin1Char(' '));
}
QString sentence(const QString &choice) {
    if (choice.isEmpty() || QStringLiteral(".!?\u2026").contains(choice.back()))
        return choice;
    return choice + QLatin1Char('.');
}
QString choiceWords(const QString &l) {
    return l.endsWith(QLatin1Char('.')) && !l.endsWith(QStringLiteral("..")) ? l.chopped(1) : l;
}
QString secondLine(const QString &text) {
    const QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    return lines.size() > 1 ? lines.at(1).trimmed() : QString();
}
const QString Written = QStringLiteral(" exactly as written:");
const QString EditedLead = QStringLiteral("I edited it. ");
} // namespace

bool cardsUntold(const QJsonObject &status) {
    return status.value("actCards").toBool() && !status.value("actCardsShown").toBool();
}

QString askId(const QString &question, const QString &from, const QString &quote, const QStringList &choices) {
    QStringList parts{question.trimmed(), from.trimmed(), quote.trimmed()};
    for (const QString &c : choices)
        parts << c.trimmed();
    return QStringLiteral("a-") + QString::fromLatin1(QCryptographicHash::hash(parts.join(QLatin1Char('\n')).toUtf8(),
                                                                                QCryptographicHash::Sha256).left(4).toHex());
}

QString bareChoice(const QString &choice) {
    static const QString label = QStringLiteral("(Recommended)");
    return choice.endsWith(label) ? choice.chopped(label.size()).trimmed() : choice;
}

std::optional<Ask> parse(const QJsonObject &o) {
    Ask ask;
    ask.question = trimmed(o.value("question"));
    if (ask.question.isEmpty())
        return std::nullopt;
    for (const QJsonValue &item : o.value("choices").toArray())
        if (const QString words = trimmed(item); !words.isEmpty() && !ask.choices.contains(words))
            ask.choices << words;
    ask.choices = ask.choices.size() >= 2 ? ask.choices.mid(0, MaxChoices) : QStringList{QStringLiteral("Yes"), QStringLiteral("No")};
    const QString from = trimmed(o.value("from")), quote = trimmed(o.value("quote"));
    ask.id = askId(ask.question, from, quote, ask.choices);
    ask.then = trimmed(o.value("then"));
    ask.app = line(o.value("app"), 40);
    ask.from = line(o.value("from"), 120);
    ask.place = line(o.value("where"), 120);
    ask.when = line(o.value("when"), 60);
    ask.quote = quote;
    ask.why = line(o.value("why"), 200);
    // The bot's pick: a number, true (the first), a choice's words, or a choice that ends "(Recommended)".
    const QJsonValue pick = o.value("recommended");
    if (pick.isDouble() && pick.toInt() >= 0 && pick.toInt() < ask.choices.size() && pick.toDouble() == pick.toInt())
        ask.recommended = pick.toInt();
    else if (pick.isBool() && pick.toBool())
        ask.recommended = 0;
    else if (pick.isString() && !pick.toString().trimmed().isEmpty()) {
        const QString needle = bareChoice(pick.toString().trimmed()).toLower();
        for (int i = 0; i < ask.choices.size() && ask.recommended < 0; ++i)
            if (bareChoice(ask.choices.at(i)).toLower() == needle)
                ask.recommended = i;
    }
    for (int i = 0; i < ask.choices.size() && ask.recommended < 0; ++i)
        if (bareChoice(ask.choices.at(i)) != ask.choices.at(i))
            ask.recommended = i;
    for (const QJsonValue &value : o.value("attachments").toArray()) {
        if (ask.attachments.size() >= MaxAttachments)
            break;
        const QString name = value.isObject() ? line(value.toObject().value("name"), 80) : line(value, 80);
        if (!name.isEmpty())
            ask.attachments << Attachment{name, value.isObject() ? line(value.toObject().value("note"), 160) : QString()};
    }
    if (const QJsonObject l = o.value("link").toObject(); !l.isEmpty()) {
        const QString text = trimmed(l.value("url"));
        const QUrl url(text);
        if (!text.isEmpty() && text.size() <= 2048 && Shopping::publicHttps(url)) {
            ask.link = url;
            const QString title = line(l.value("title"), 60);
            ask.linkTitle = !title.isEmpty() ? title : ask.app.isEmpty() ? Words::tr("Open") : Words::tr("Open in %1").arg(ask.app);
        }
    }
    // Ready replies: one per choice, one at least not blank, and an app to send them on.
    const QJsonArray items = o.value("replies").toArray();
    if (items.size() == ask.choices.size()) {
        QStringList replies;
        bool any = false;
        for (const QJsonValue &item : items) {
            const QString words = trimmed(item);
            replies << (words.size() <= MaxReply ? words : QString());
            any = any || !replies.last().isEmpty();
        }
        const QJsonObject r = o.value("reply_to").toObject();
        QString app = line(r.value("app"), 40);
        if (app.isEmpty())
            app = ask.app;
        if (any && !app.isEmpty()) {
            ask.replies = replies;
            ask.replyTo = ReplyTo{app, line(r.value("to"), 300), line(r.value("subject"), 300), line(r.value("from"), 300)};
        }
    }
    return ask;
}

QString reply(const Ask &ask, int index) {
    return ask.replyTo && index >= 0 && index < ask.replies.size() ? ask.replies.at(index) : QString();
}

QString choiceMessage(const Ask &ask, int index) {
    if (index < 0 || index >= ask.choices.size())
        return {};
    const QString then = ask.then.isEmpty() ? QString() : QStringLiteral(" Go on as you said: ") + ask.then;
    return QStringList{QStringLiteral("[Hermes HQ ask %1: %2]").arg(ask.id).arg(index + 1), sentence(ask.choices.at(index)),
                       QStringLiteral("(Your question was: \"%1\"%2)").arg(ask.question, then)}.join(QLatin1Char('\n'));
}

QString otherMessage(const Ask &ask, const QString &text) {
    return QStringList{QStringLiteral("[Hermes HQ ask %1: other]").arg(ask.id), text.trimmed(),
                       QStringLiteral("(Your question was: \"%1\")").arg(ask.question)}.join(QLatin1Char('\n'));
}

QString sendMessage(const Ask &ask, int index, const QString &words) {
    const QString own = reply(ask, index);
    if (own.isEmpty() || index >= ask.choices.size())
        return {};
    const ReplyTo &to = *ask.replyTo;
    const QString final = words.trimmed();
    const QString place = to.to.isEmpty() ? QStringLiteral("Send this on ") + to.app : QStringLiteral("Send this to %1 (%2)").arg(to.to, to.app);
    QStringList lines{QStringLiteral("[Hermes HQ ask %1: %2 send]").arg(ask.id).arg(index + 1),
                      (final != own ? EditedLead : QString()) + sentence(ask.choices.at(index)) + QLatin1Char(' ') + place
                          + (to.from.isEmpty() ? QString() : QStringLiteral(" from ") + to.from) + Written};
    if (!to.subject.isEmpty())
        lines << QStringLiteral("Subject: ") + to.subject;
    return lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n") + final;
}

std::optional<Answer> answer(const QString &text) {
    static const QRegularExpression mark(QStringLiteral("^\\s*\\[Hermes HQ ask (a-[0-9a-f]{8}): ([1-3])?( send)?(other)?\\]"));
    const auto m = mark.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    const bool other = !m.captured(4).isEmpty(), number = !m.captured(2).isEmpty(), send = !m.captured(3).isEmpty();
    if (other == number || (send && !number) || (other && send))
        return std::nullopt; // "other send" isn't an answer: only a choice carries a reply
    Answer a;
    a.id = m.captured(1);
    if (other) {
        a.kind = Answer::Other;
        QStringList lines = text.trimmed().split(QLatin1Char('\n')).mid(1);
        for (int i = lines.size() - 1; i >= 0; --i)
            if (lines.at(i).startsWith(QStringLiteral("(Your question was:"))) {
                lines = lines.mid(0, i);
                break;
            }
        for (QString &l : lines)
            l = l.trimmed();
        a.words = lines.join(QLatin1Char('\n')).trimmed();
        return a;
    }
    a.number = m.captured(2).toInt();
    const QString second = secondLine(text);
    if (!send) {
        a.words = second;
        return a;
    }
    a.kind = Answer::Sent;
    static const QRegularExpression sendLine(QStringLiteral("^(?:I edited it\\. )?(.*?) Send this (?:to|on) "));
    a.words = sendLine.match(second).captured(1);
    const QString rest = text.mid(m.capturedEnd(0));
    if (const qsizetype gap = rest.indexOf(QStringLiteral("\n\n")); gap >= 0)
        a.reply = rest.mid(gap + 2).trimmed();
    return a;
}

QString bubbleWords(const QString &text) {
    const auto found = answer(text);
    if (!found)
        return {};
    const QString choice = choiceWords(found->words);
    switch (found->kind) {
    case Answer::Other:
        return found->words.isEmpty() ? Words::tr("Something else") : found->words;
    case Answer::Sent:
        return (choice.isEmpty() ? Words::tr("Choice %1").arg(found->number) : choice) + QStringLiteral(" · ")
             + (secondLine(text).startsWith(EditedLead) ? Words::tr("Send it with my edits") : Words::tr("Send the reply"));
    case Answer::Choice:
        break;
    }
    return choice.isEmpty() ? Words::tr("Choice %1").arg(found->number) : choice;
}

QString status(const Ask &ask, const Answer &a) {
    if (a.kind == Answer::Other)
        return Words::tr("You answered: %1").arg(a.words.isEmpty() ? Words::tr("something else") : oneLine(a.words));
    const QString words = a.number >= 1 && a.number <= ask.choices.size() ? bareChoice(ask.choices.at(a.number - 1)) : choiceWords(a.words);
    return a.kind == Answer::Sent ? Words::tr("You answered: %1 · Reply approved").arg(words) : Words::tr("You answered: %1").arg(words);
}

QMap<QString, CardState> states(const QList<Row> &rows) {
    QMap<QString, CardState> out;
    QMap<QString, QString> latest; // ask id → the newest card's call id drawn so far
    int lastTurnOrAsk = -1;
    for (int r = 0; r < rows.size(); ++r) {
        const Row &row = rows.at(r);
        if (row.user && row.normalTurn)
            lastTurnOrAsk = r;
        for (const Row::Call &call : row.calls)
            if (parse(call.args))
                lastTurnOrAsk = r;
    }
    for (int r = 0; r < rows.size(); ++r) {
        const Row &row = rows.at(r);
        if (row.user) {
            if (const auto found = answer(row.text); found && latest.contains(found->id))
                out[latest.value(found->id)].answer = found;
            continue;
        }
        for (const Row::Call &call : row.calls)
            if (const auto ask = parse(call.args)) {
                latest[ask->id] = call.id;
                out[call.id].stale = r < lastTurnOrAsk;
            }
    }
    return out;
}

QVariantMap view(const Ask &ask, const QString &callId, const CardState &state) {
    QVariantList choices;
    for (int i = 0; i < ask.choices.size(); ++i)
        choices << QVariantMap{{"label", bareChoice(ask.choices.at(i))}, {"recommended", i == ask.recommended},
                               {"message", choiceMessage(ask, i)}, {"reply", reply(ask, i)}, {"index", i}};
    QVariantList attachments;
    for (const Attachment &a : ask.attachments)
        attachments << QVariantMap{{"name", a.name}, {"note", a.note}};
    QStringList detail;
    for (const QString &part : {ask.from, ask.place, ask.when})
        if (!part.isEmpty())
            detail << part;
    QString replyHeading;
    if (ask.replyTo) {
        const ReplyTo &to = *ask.replyTo;
        replyHeading = (to.to.isEmpty() ? Words::tr("Reply on %1").arg(to.app) : Words::tr("Reply to %1 · %2").arg(to.to, to.app))
                     + (to.from.isEmpty() ? QString() : Words::tr(" · from %1").arg(to.from));
    }
    const bool answered = state.answer.has_value();
    int picked = -1;
    if (answered && state.answer->kind != Answer::Other)
        picked = state.answer->number - 1;
    return {{"kind", "ask"}, {"callId", callId}, {"id", ask.id}, {"question", ask.question}, {"then", ask.then},
            {"app", ask.app}, {"source", detail.join(QStringLiteral(" · "))}, {"quote", ask.quote}, {"why", ask.why},
            {"attachments", attachments}, {"linkTitle", ask.linkTitle}, {"link", ask.link.toString()},
            {"choices", choices}, {"replyHeading", replyHeading}, {"answered", answered}, {"picked", picked},
            {"sentReply", answered && state.answer->kind == Answer::Sent ? state.answer->reply : QString()},
            {"stale", !answered && state.stale}, {"waiting", !answered && !state.stale},
            {"statusText", answered ? status(ask, *state.answer) : state.stale ? Words::tr("Not answered. The chat moved on.") : QString()}};
}

} // namespace Asks
