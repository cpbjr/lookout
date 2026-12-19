// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// Group chats Hermes runs on its gateway (`groups.*`), as HQ's HostedRooms reads them (spec 3x-groups, D1 as
// reversed on 2026-11-22: every new group chat runs on the gateway). The gateway drives the rounds; the app lists
// each bot profile's rooms, reads each room's append-only log from a cursor, shows who is working, and sends,
// stops, renames and deletes. Rooms an older desktop ran itself, kept only in its mirror, are not listed: Hermes
// Desktop no longer runs those either.
namespace Groups {

constexpr int MinMembers = 2;
constexpr int MaxMembers = 6;

struct Member {
    QString id;      // the gateway's member_id
    QString profile; // the bot's profile on this gateway
    QString handle;  // how it is @mentioned
    QString title;   // its display name, when the room gives one
    bool peer = false; // lent by another computer's gateway: shown, never driven here
};

struct Message {
    QString id;
    double at = 0; // ms since 1970
    QString kind;  // "user" (you), "member" or "scheduled" (a post the gateway's scheduler made)
    QString name;  // a member's profile, else empty
    QString text;
    QString thread;
};

struct Room {
    QString owner;  // the profile whose rooms list it: the one that made it
    QString roomId;
    QString name;
    QList<Member> members;
    int cursor = 0;   // the last log seq read
    int latest = 0;   // the newest seq the gateway has
    int revision = 0;
    int epoch = -1;   // the log's authority epoch, once read (-1: not yet)
    QList<Message> log;
    QString key() const { return QStringLiteral("gw:") + owner + QLatin1Char('/') + roomId; }
};

// A room object of groups.list, groups.state or groups.create, owned by `owner`; nothing for a disbanded room.
std::optional<Room> roomFromJson(const QJsonValue &json, const QString &owner);
QList<Member> membersFromJson(const QJsonArray &json);
// How a bot is @mentioned: "hermes" for the default profile, else its saved handle or profile name.
QString handleFor(const QString &profile, const QString &saved = {});
// H:gateway/hosted_rooms_common.py's IDENTIFIER_RE, 128 characters at most.
bool isIdentifier(const QString &value);
// The members groups.create takes for these profiles, or nothing when the gateway would refuse them: 2 to 6,
// each profile and handle an identifier, handles distinct, "all" and "everyone" reserved.
std::optional<QJsonArray> roster(const QStringList &profiles);
// Whether a groups.capabilities answer runs a new room with these bots: its room driver is up, it lists
// groups.create when it lists methods, and it can seat every bot when it says whom it seats.
bool canHost(const QJsonObject &capabilities, const QStringList &profiles);
// The id the gateway gives your send: "user:" + sha256 of the client's event id.
QString userEventId(const QString &clientEventId);
// A new room id, "r<base36 ms>-<5 random>".
QString newRoomId();

// A member waiting on your answer inside a room (groups.state's driver_status.pending_actions), answered with
// groups.approve. Rooms take Allow Once or Deny only, and Allow Once only for a command or description you can read.
struct PendingAction {
    QString kind; // "approval", or another kind of question
    QString memberId;
    QString taskId;
    int generation = 0;
    QString requestId;
    QString command;
    QString description;
    QStringList choices;
    QString id() const;
    bool isApproval() const { return kind == QLatin1String("approval"); }
    bool reviewable() const;
    bool offers(const QString &choice) const { return choices.isEmpty() || choices.contains(choice); }
};
std::optional<PendingAction> pendingFromJson(const QJsonValue &json);

// What the room is for and the notes its bots share (groups.context).
struct Context {
    QString purpose;
    QString notes;
    QString routing = QStringLiteral("everyone");
    QString lead;
    static constexpr int MaxNotesBytes = 4096;
    static constexpr int MaxPurpose = 500;
};
std::optional<Context> contextFromJson(const QJsonValue &json);
// Whitespace collapsed and trimmed, 500 characters at most, as groups.context keeps it.
QString normalizePurpose(const QString &purpose);

// What one page of groups.log adds.
struct Applied {
    QList<Message> entries;
    QString renamed;
    bool disbanded = false;
    bool settled = false;   // the discussion came to rest
    bool stopped = false;
    QStringList failures;   // "<member>: <reason>" for turns that failed
    QString pausedAt;       // a discussion paused at its round limit: its event id, for groups.continue
    bool unpaused = false;  // a later event ends any pause
    std::optional<Context> context;
};
Applied read(const QJsonArray &events, const QList<Member> &members);
// The log with a page merged in, by id. Your own send keeps the id its bubble was drawn with; the gateway's copy
// of it ("user:" + sha256 of that id) is the same message, so it is not added again.
QList<Message> merge(const QList<Message> &log, const QList<Message> &entries);
// A gateway reason code as words ("member_offline" → "member offline").
QString plainReason(const QString &code);

// "Ivy is replying…", "Ivy and Otto are replying…", "Ivy, Otto and 2 more are replying…".
QString replying(const QStringList &names);
// "1 bot", "3 bots".
QString bots(int count);
// A row's preview of a message: "You: …" or "Ivy: …" on one line.
QString preview(const Message &message, const QString &speaker);

} // namespace Groups
