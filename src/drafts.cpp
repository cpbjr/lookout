// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "drafts.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QVariantList>

namespace Drafts {

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Drafts)
};

QString trimmed(const QJsonValue &value) {
    return value.isString() ? value.toString().trimmed() : QString();
}
QString oneLine(const QString &text) {
    QStringList parts;
    for (const QString &l : text.split(QRegularExpression(QStringLiteral("[\\r\\n]+"))))
        if (const QString t = l.trimmed(); !t.isEmpty())
            parts << t;
    return parts.join(QLatin1Char(' '));
}
// A recipient list, a string or an array of strings, as one line joined by ", "; line breaks separate too, so a list
// never starts a line of its own in the answer the bot reads.
QString recipients(const QJsonValue &value) {
    QStringList raw;
    if (value.isArray()) {
        for (const QJsonValue &v : value.toArray())
            raw << v.toString();
    } else {
        raw << value.toString();
    }
    QStringList out;
    for (const QString &r : raw)
        for (const QString &piece : r.split(QRegularExpression(QStringLiteral("[\\r\\n]+")))) {
            QString t = piece.trimmed();
            while (!t.isEmpty() && (t.endsWith(QLatin1Char(',')) || t.endsWith(QLatin1Char(';'))))
                t.chop(1);
            while (!t.isEmpty() && (t.startsWith(QLatin1Char(',')) || t.startsWith(QLatin1Char(';'))))
                t.remove(0, 1);
            t = t.trimmed();
            if (!t.isEmpty())
                out << t;
        }
    return out.join(QStringLiteral(", "));
}
QString first(const QJsonObject &o, std::initializer_list<const char *> keys) {
    for (const char *key : keys)
        if (const QString t = trimmed(o.value(QLatin1String(key))); !t.isEmpty())
            return t;
    return {};
}
QString name(const Draft &d) {
    return d.appName.isEmpty() ? d.app : d.appName;
}
// A newer draft to the same app and recipient replaces an older one left unanswered.
QString target(const Draft &d) {
    const QString app = name(d).trimmed().toLower(), to = d.to.trimmed().toLower();
    return to.isEmpty() ? app + QStringLiteral("||") + d.subject.trimmed().toLower() : app + QLatin1Char('|') + to;
}
const QString Written = QStringLiteral(" exactly as written:");
const QString EditedLead = QStringLiteral("I edited it. ");
} // namespace

bool cardsUntold(const QJsonObject &status) {
    return status.value("draftCards").toBool() && !status.value("draftCardsShown").toBool();
}

QString draftId(const QString &app, const QString &to, const QString &subject, const QString &body) {
    return QStringLiteral("d-") + QString::fromLatin1(QCryptographicHash::hash(QStringList{app, to, subject, body}.join(QLatin1Char('\n')).toUtf8(),
                                                                                QCryptographicHash::Sha256).left(4).toHex());
}

AppParts splitApp(const QString &app) {
    qsizetype cutAt = -1, cutEnd = -1;
    for (const char *mark : {" — ", " – ", " - ", " (", ", ", ": ", " from ", " via "}) {
        const QString m = QString::fromUtf8(mark);
        const qsizetype found = app.indexOf(m, 0, Qt::CaseInsensitive);
        if (found >= 0 && (cutAt < 0 || found < cutAt)) {
            cutAt = found;
            cutEnd = found + m.size();
        }
    }
    if (cutAt <= 0)
        return {app, {}, {}};
    const QString nameText = app.left(cutAt).trimmed();
    const QString lead = app.mid(cutAt, cutEnd - cutAt).trimmed().toLower();
    QString rest = app.mid(cutEnd);
    while (!rest.isEmpty() && (rest.endsWith(QLatin1Char(')')) || rest.endsWith(QLatin1Char(' '))))
        rest.chop(1);
    rest = rest.trimmed();
    bool isFrom = lead == QLatin1String("from");
    for (const char *word : {"from ", "via "})
        if (rest.toLower().startsWith(QLatin1String(word))) {
            isFrom = QLatin1String(word) == QLatin1String("from ");
            rest = rest.mid(int(qstrlen(word))).trimmed();
        }
    if (nameText.isEmpty() || rest.isEmpty())
        return {app, {}, {}};
    return isFrom ? AppParts{nameText, rest, {}} : AppParts{nameText, {}, rest};
}

std::optional<Draft> draft(const QJsonObject &args) {
    const QString body = trimmed(args.value("body")), rawApp = trimmed(args.value("app"));
    if (body.isEmpty() || rawApp.isEmpty())
        return std::nullopt;
    const QString rawTo = trimmed(args.value("to")), rawSubject = trimmed(args.value("subject"));
    Draft d;
    d.id = draftId(rawApp, rawTo, rawSubject, body);
    d.app = oneLine(rawApp);
    d.to = oneLine(rawTo);
    d.subject = oneLine(rawSubject);
    d.cc = recipients(args.value("cc"));
    d.bcc = recipients(args.value("bcc"));
    d.body = body;
    const AppParts parts = splitApp(d.app);
    d.appName = oneLine(parts.name);
    d.via = oneLine(parts.via);
    const QString from = oneLine(trimmed(args.value("from")));
    d.from = from.isEmpty() ? oneLine(parts.from) : from;
    for (const QJsonValue &item : args.value("thread").toArray()) {
        if (item.isObject()) {
            const QJsonObject o = item.toObject();
            const QString text = first(o, {"text", "body", "content", "message"});
            if (!text.isEmpty())
                d.thread << Message{first(o, {"from", "sender", "author", "name"}), first(o, {"when", "time", "date", "sent"}), text};
        } else if (const QString text = trimmed(item); !text.isEmpty()) {
            d.thread << Message{{}, {}, text};
        }
    }
    while (d.thread.size() > MaxThread)
        d.thread.removeFirst();
    return d;
}

QString sendMessage(const Draft &d, const QString &body) {
    const QString final = body.trimmed();
    const bool edited = final != d.body;
    const QString app = oneLine(name(d)), to = oneLine(d.to);
    const QString place = to.isEmpty() ? app : to + QStringLiteral(" (") + app + QLatin1Char(')');
    QStringList lines{QStringLiteral("[Hermes HQ draft %1: send]").arg(d.id),
                      (edited ? EditedLead : QString()) + (to.isEmpty() ? QStringLiteral("Send this on ") + app : QStringLiteral("Send this to ") + place)
                          + (d.from.isEmpty() ? QString() : QStringLiteral(" from ") + oneLine(d.from))
                          + (d.via.isEmpty() ? QString() : QStringLiteral(" (") + oneLine(d.via) + QLatin1Char(')')) + Written};
    if (!d.cc.isEmpty())
        lines << QStringLiteral("Cc: ") + oneLine(d.cc);
    if (!d.bcc.isEmpty())
        lines << QStringLiteral("Bcc: ") + oneLine(d.bcc);
    if (!d.subject.isEmpty())
        lines << QStringLiteral("Subject: ") + oneLine(d.subject);
    return lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n") + final;
}

QString skipMessage(const Draft &d) {
    return QStringLiteral("[Hermes HQ draft %1: skip]\nDon't send this draft.").arg(d.id);
}

std::optional<Answer> answer(const QString &text) {
    static const QRegularExpression mark(QStringLiteral("^\\s*\\[Hermes HQ draft (d-[0-9a-f]{8}): (send|skip)\\]"));
    const auto m = mark.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    Answer a{m.captured(1), m.captured(2) == QLatin1String("send"), {}};
    if (a.send) {
        const QString rest = text.mid(m.capturedEnd(0));
        const qsizetype gap = rest.indexOf(QStringLiteral("\n\n"));
        if (gap >= 0)
            a.body = rest.mid(gap + 2).trimmed();
    }
    return a;
}

QString bubbleWords(const QString &text) {
    const auto found = answer(text);
    if (!found)
        return {};
    if (!found->send)
        return Words::tr("Don’t send it");
    const QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    return lines.size() > 1 && lines.at(1).startsWith(EditedLead) ? Words::tr("Send it with my edits") : Words::tr("Send it");
}

QString shownPeople(const QString &value) {
    QStringList names;
    for (const QString &n : value.split(QLatin1Char(',')))
        if (const QString t = n.trimmed(); !t.isEmpty())
            names << (t.size() > 80 ? t.left(80) + QChar(0x2026) : t);
    if (names.size() <= 13)
        return names.join(QStringLiteral(", "));
    return names.mid(0, 12).join(QStringLiteral(", ")) + Words::tr(", and %n more", nullptr, int(names.size()) - 12);
}

QMap<QString, std::pair<State, QString>> states(const QList<Row> &rows) {
    QMap<QString, std::pair<State, QString>> out;
    QMap<QString, QString> newest;                    // draft id → the newest card's call id with it so far
    QMap<QString, std::pair<QString, int>> byTarget;  // target → (call id, row) of the newest draft to it
    QList<std::tuple<QString, QString, int>> all;     // (call id, target, row)
    int humanTurns = 0;
    for (const Row &row : rows)
        if (row.user && !row.answerOrCard)
            ++humanTurns;
    int turnsSoFar = 0;
    QSet<QString> stale;
    for (int r = 0; r < rows.size(); ++r) {
        const Row &row = rows.at(r);
        if (row.user) {
            if (!row.answerOrCard)
                ++turnsSoFar;
            if (const auto found = answer(row.text); found && newest.contains(found->id))
                out[newest.value(found->id)] = {found->send ? State::Sent : State::Skipped, found->body};
            continue;
        }
        for (const Row::Call &call : row.calls) {
            const auto d = draft(call.args);
            if (!d)
                continue;
            newest[d->id] = call.id;
            byTarget[target(*d)] = {call.id, r};
            all.append({call.id, target(*d), r});
            if (humanTurns - turnsSoFar >= 2)
                stale.insert(call.id);
        }
    }
    for (const auto &[callId, tgt, r] : std::as_const(all)) {
        if (out.contains(callId))
            continue; // answered: it keeps what happened
        const auto latest = byTarget.value(tgt);
        if (latest.first != callId && latest.second != r)
            out[callId] = {State::Replaced, {}};
        else if (stale.contains(callId))
            out[callId] = {State::Stale, {}};
        else
            out[callId] = {State::Waiting, {}};
    }
    return out;
}

QVariantMap view(const Draft &d, const QString &callId, State state, const QString &sentBody) {
    QVariantList fields;
    const auto field = [&](const QString &label, const QString &value, bool strong = false) {
        if (!value.isEmpty())
            fields << QVariantMap{{"label", label}, {"value", value}, {"strong", strong}};
    };
    field(Words::tr("To"), shownPeople(d.to));
    field(Words::tr("Cc"), shownPeople(d.cc));
    field(Words::tr("Bcc"), shownPeople(d.bcc));
    field(Words::tr("From"), d.from);
    field(Words::tr("Via"), d.via);
    field(Words::tr("Subject"), d.subject, true);
    QVariantList thread;
    for (const Message &m : d.thread)
        thread << QVariantMap{{"from", m.from}, {"when", m.when}, {"text", m.text}};
    const QString stateName = state == State::Waiting ? "waiting" : state == State::Sent ? "sent" : state == State::Skipped ? "skipped"
                            : state == State::Replaced ? "replaced" : "stale";
    const QString status = state == State::Sent ? (sentBody.isEmpty() || sentBody == d.body ? Words::tr("Sent to the bot to send")
                                                                                             : Words::tr("Sent to the bot to send, with your edits"))
                         : state == State::Skipped ? Words::tr("Not sent")
                         : state == State::Replaced ? Words::tr("A newer draft replaced this one")
                         : state == State::Stale ? Words::tr("Not sent. The chat moved on.") : QString();
    return {{"kind", "draft"}, {"callId", callId}, {"id", d.id}, {"heading", Words::tr("%1 draft").arg(name(d))},
            {"app", name(d)}, {"fields", fields}, {"body", state == State::Sent && !sentBody.isEmpty() ? sentBody : d.body},
            {"original", d.body}, {"thread", thread}, {"state", stateName}, {"waiting", state == State::Waiting},
            {"statusText", status}, {"skipMessage", skipMessage(d)},
            {"threadTitle", d.thread.size() == 1 ? Words::tr("Show Whole Message") : Words::tr("Show Conversation (%1)").arg(d.thread.size())}};
}

} // namespace Drafts
