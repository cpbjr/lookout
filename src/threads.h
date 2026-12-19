// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

// Threads in a bot's chat (HQ's spec 3x-threads): a second chat with the same bot, started from inside its
// chat, so its reply runs beside the main one. It's an ordinary chat on the gateway; the bot's chat draws it in
// place under the message it hangs under.
namespace Threads {

struct Row {
    QString role; // "user" or "assistant"
    QString text;
};

struct Thread {
    QString key;        // this computer's name for it
    QString profile;
    QString parentChat; // the stored id of the chat it hangs in
    QString storedId;
    QString runtimeId;  // while it's live on this connection
    qint64 anchorRowId = 0;
    int anchorKey = 0;
    QString title;
    QString lastUser;
    QString reply;
    bool streaming = false;
    bool movedOn = false; // the main chat has said more since, so it folds to one line
    int count = 0;        // messages in it that were said here, yours and the bot's

    QJsonObject toJson() const;
    static Thread fromJson(const QJsonObject &json);
};

// What the thread starts out knowing (spec §3): the newest part of the chat, yours and the bot's words only, as
// hidden seed rows (neighbours of one role merged, 24 rows and 16,000 characters at most, 4,000 a row with its
// start and end kept), ending with a note in the bot's voice that says it's a side thread and where it hangs.
QJsonArray seed(const QList<Row> &chat, bool mainBusy, qint64 anchorRowId);
// Its name in the list: its own title once it has one, else its first words.
QString name(const Thread &thread);

} // namespace Threads
