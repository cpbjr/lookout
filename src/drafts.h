// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QVariantMap>

#include <optional>

// A bot's draft for review (HQ's DraftCards, the add-on's draft_message): a message the bot wrote for the person to
// send to someone else (Slack, email, a text), drawn as a card with Send, Edit and Don't Send. The tool sends nothing:
// the person's answer goes back as an ordinary message whose first line names the draft,
//
//     [Hermes HQ draft d-1a2b3c4d: send]
//     Send this to #finance (Slack) exactly as written:
//
//     <the final text, edits included>
//
// and the bot sends that text with its own tool. Everything is read from the chat alone.
namespace Drafts {
inline const QString Tool = QStringLiteral("draft_message");
constexpr int MaxArgsBytes = 256000;
constexpr int MaxThread = 30;
inline const QString CardsPath = QStringLiteral("/api/plugins/hermes-hq-push/drafts/cards");
bool cardsUntold(const QJsonObject &status);

struct Message {
    QString from, when, text;
};
struct Draft {
    QString id, app, to, cc, bcc, subject, body, from, appName, via;
    QList<Message> thread;
};
std::optional<Draft> draft(const QJsonObject &args);
// "d-" and the first 8 hex digits of SHA-256 over app\nto\nsubject\nbody, as the add-on's draft_id.
QString draftId(const QString &app, const QString &to, const QString &subject, const QString &body);
// A bot may say more than the app's name ("Email — from me@x.com", "Slack (Acme workspace)").
struct AppParts {
    QString name, from, via;
};
AppParts splitApp(const QString &app);

QString sendMessage(const Draft &d, const QString &body);
QString skipMessage(const Draft &d);

struct Answer {
    QString id;
    bool send = false;
    QString body; // what went back with Send, edits included
};
std::optional<Answer> answer(const QString &text);
// "Send it", "Send it with my edits", "Don’t send it".
QString bubbleWords(const QString &text);
// A list of people as the card shows it: every name while there are few, then the first 12 and how many more.
QString shownPeople(const QString &value);

struct Row {
    bool user = false;
    QString text;
    bool answerOrCard = false; // a card's answer, which isn't a turn of yours
    struct Call {
        QString id;
        QJsonObject args;
    };
    QList<Call> calls;
};
enum class State { Waiting, Sent, Skipped, Replaced, Stale };
// How each draft card (by call id) stands: answered by the newest message of yours naming it, replaced by a newer draft
// to the same place in a later reply, or left behind once you've written twice since.
QMap<QString, std::pair<State, QString>> states(const QList<Row> &rows);

QVariantMap view(const Draft &d, const QString &callId, State state, const QString &sentBody);
} // namespace Drafts
