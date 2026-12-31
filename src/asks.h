// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// A bot asks before it acts for you (the add-on's ask_to_act, HQ's AskCards): someone wrote to you, and the bot wants
// your one-word answer before it drafts or sends the reply. The card is the tool call, and your answer goes back as
// an ordinary message whose first line names the card ("[Hermes HQ ask a-1a2b3c4d: 1]"), so every state is read
// from the transcript alone.

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QUrl>
#include <QVariantMap>

#include <optional>

namespace Asks {
inline const QString Tool = QStringLiteral("ask_to_act");
inline const QString CardsPath = QStringLiteral("/api/plugins/hermes-hq-push/asks/cards");
constexpr int MaxChoices = 3, MaxAttachments = 4, MaxReply = 20000;
// The add-on has ask_to_act (actCards) and hasn't heard from an app that draws it (actCardsShown).
bool cardsUntold(const QJsonObject &status);

struct Attachment {
    QString name, note;
};
struct ReplyTo {
    QString app, to, subject, from;
};
struct Ask {
    QString id, question, then;
    QStringList choices; // two or three; Yes and No when the bot gave none
    QString app, from, place, when, quote, why;
    QList<Attachment> attachments;
    QString linkTitle;
    QUrl link;
    QStringList replies; // one per choice, "" for none; empty without replyTo
    std::optional<ReplyTo> replyTo;
    int recommended = -1;
};
std::optional<Ask> parse(const QJsonObject &args);
QString askId(const QString &question, const QString &from, const QString &quote, const QStringList &choices);
QString bareChoice(const QString &choice);
QString reply(const Ask &ask, int index); // the ready reply for a choice, "" for none

QString choiceMessage(const Ask &ask, int index);
QString otherMessage(const Ask &ask, const QString &text);
QString sendMessage(const Ask &ask, int index, const QString &reply);

struct Answer {
    enum Kind { Choice, Other, Sent } kind = Choice;
    QString id;
    int number = 0;   // 1-based, for Choice and Sent
    QString words;    // the choice's words, or what you typed
    QString reply;    // Sent: the reply that went
};
std::optional<Answer> answer(const QString &text);
QString bubbleWords(const QString &text);
QString status(const Ask &ask, const Answer &answer);

struct Row {
    bool user = false;
    QString text;
    bool normalTurn = false; // a message of yours that isn't a card's answer
    struct Call {
        QString id;
        QJsonObject args;
    };
    QList<Call> calls;
};
struct CardState {
    std::optional<Answer> answer;
    bool stale = false; // left unanswered once you wrote again, or a later message asked again
};
// By call id: the answer that settles it (each answer settles the newest card with its id drawn before it).
QMap<QString, CardState> states(const QList<Row> &rows);

QVariantMap view(const Ask &ask, const QString &callId, const CardState &state);
} // namespace Asks
