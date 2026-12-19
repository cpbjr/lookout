// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "groups.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <cmath>

namespace Groups {

std::optional<Room> roomFromJson(const QJsonValue &json, const QString &owner) {
    const QJsonObject object = json.toObject();
    const QString roomId = object.value("room_id").toString();
    if (roomId.isEmpty() || object.value("disbanded_at").isDouble())
        return std::nullopt;
    Room room;
    room.owner = owner;
    room.roomId = roomId;
    room.name = object.value("name").toString().trimmed();
    if (room.name.isEmpty())
        room.name = QObject::tr("Group Chat");
    room.members = membersFromJson(object.value("members").toArray());
    room.latest = object.value("latest_seq").toInt();
    room.revision = object.value("revision").toInt();
    return room;
}

QList<Member> membersFromJson(const QJsonArray &json) {
    QList<Member> out;
    for (const QJsonValue &value : json) {
        const QJsonObject object = value.toObject();
        const QString profile = object.value("profile").toString();
        if (profile.isEmpty())
            continue;
        Member member;
        member.profile = profile;
        member.id = object.value("member_id").toString(profile);
        member.handle = object.value("handle").toString();
        member.title = object.value("display_name").toString().trimmed();
        member.peer = object.value("target").toObject().value("kind").toString() == QLatin1String("peer");
        out.append(member);
    }
    return out;
}

QString handleFor(const QString &profile, const QString &saved) {
    if (profile == QLatin1String("default"))
        return QStringLiteral("hermes");
    const QString handle = saved.trimmed();
    return handle.isEmpty() || handle == QLatin1String("default") ? profile : handle;
}

bool isIdentifier(const QString &value) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:-]*$"));
    return value.size() <= 128 && pattern.match(value).hasMatch();
}

std::optional<QJsonArray> roster(const QStringList &profiles) {
    if (profiles.size() < MinMembers || profiles.size() > MaxMembers)
        return std::nullopt;
    QSet<QString> seen;
    QSet<QString> handles{QStringLiteral("all"), QStringLiteral("everyone")};
    QJsonArray out;
    for (const QString &raw : profiles) {
        const QString profile = raw.trimmed();
        const QString handle = handleFor(profile);
        if (!isIdentifier(profile) || !isIdentifier(handle) || seen.contains(profile.toLower())
            || handles.contains(handle.toLower()))
            return std::nullopt;
        seen.insert(profile.toLower());
        handles.insert(handle.toLower());
        out.append(QJsonObject{{"member_id", profile}, {"profile", profile}, {"handle", handle},
                               {"target", QJsonObject{{"kind", "local"}, {"profile", profile}}}});
    }
    return out;
}

bool canHost(const QJsonObject &capabilities, const QStringList &profiles) {
    if (!capabilities.value("driver").toBool())
        return false;
    if (capabilities.value("methods").isArray()
        && !capabilities.value("methods").toArray().contains(QJsonValue(QStringLiteral("groups.create"))))
        return false;
    if (capabilities.value("seatable_profiles").isArray()) {
        QSet<QString> seatable;
        for (const QJsonValue &value : capabilities.value("seatable_profiles").toArray())
            seatable.insert(value.toString());
        for (const QString &profile : profiles)
            if (!seatable.contains(profile))
                return false;
    }
    return true;
}

QString userEventId(const QString &clientEventId) {
    return QStringLiteral("user:")
        + QString::fromLatin1(QCryptographicHash::hash(clientEventId.trimmed().toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString newRoomId() {
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    QString random;
    for (int i = 0; i < 5; ++i)
        random += QLatin1Char(digits[QRandomGenerator::global()->bounded(36)]);
    return QStringLiteral("r") + QString::number(QDateTime::currentMSecsSinceEpoch(), 36) + QLatin1Char('-') + random;
}

QString PendingAction::id() const {
    return kind + QLatin1Char(':') + taskId + QLatin1Char(':') + QString::number(generation) + QLatin1Char(':') + requestId;
}

bool PendingAction::reviewable() const {
    return isApproval() && !requestId.isEmpty() && (!command.trimmed().isEmpty() || !description.trimmed().isEmpty());
}

std::optional<PendingAction> pendingFromJson(const QJsonValue &json) {
    const QJsonObject object = json.toObject();
    PendingAction action;
    action.kind = object.value("kind").toString();
    action.memberId = object.value("member_id").toString();
    action.taskId = object.value("task_id").toString();
    action.generation = object.value("execution_generation").toInt();
    if (action.kind.isEmpty() || action.memberId.isEmpty() || action.taskId.isEmpty() || action.generation < 1)
        return std::nullopt;
    const QJsonObject approval = object.value("approval").toObject();
    QString request = object.value("request_id").toString();
    if (request.isEmpty())
        request = approval.value("request_id").toString(approval.value("prompt_id").toString());
    action.requestId = request.trimmed();
    action.command = approval.value("command").toString();
    action.description = approval.value("description").toString();
    for (const QJsonValue &choice : approval.value("choices").toArray())
        if (!choice.toString().isEmpty())
            action.choices.append(choice.toString());
    return action;
}

std::optional<Context> contextFromJson(const QJsonValue &json) {
    if (!json.isObject())
        return std::nullopt;
    const QJsonObject object = json.toObject();
    Context context;
    context.purpose = object.value("purpose").toString();
    context.notes = object.value("notes").toString();
    const QString routing = object.value("routing").toString();
    context.routing = routing.isEmpty() ? QStringLiteral("everyone") : routing;
    context.lead = object.value("lead_member_id").toString();
    return context;
}

QString normalizePurpose(const QString &purpose) {
    return purpose.simplified().left(Context::MaxPurpose);
}

QString plainReason(const QString &code) {
    return code.contains(QLatin1Char(' ')) ? code : QString(code).replace(QLatin1Char('_'), QLatin1Char(' '));
}

Applied read(const QJsonArray &events, const QList<Member> &members) {
    auto speaker = [&](const QString &id, const QString &profile) -> QString {
        for (const Member &member : members)
            if (!id.isEmpty() && member.id == id)
                return member.profile;
        for (const Member &member : members)
            if (!profile.isEmpty() && member.profile == profile && !member.peer)
                return member.profile;
        return profile.isEmpty() ? id : profile;
    };
    Applied out;
    for (const QJsonValue &value : events) {
        const QJsonObject event = value.toObject();
        const QString kind = event.value("kind").toString();
        const QJsonObject payload = event.value("payload").toObject();
        const QJsonObject actor = event.value("actor").toObject();
        Message message;
        message.id = event.value("event_id").toString();
        message.thread = payload.value("thread_id").toString();
        message.at = std::round((event.value("created_at").isDouble() ? event.value("created_at").toDouble()
                                                                       : QDateTime::currentMSecsSinceEpoch() / 1000.0)
                                * 1000);
        const QString text = (payload.contains("text") ? payload.value("text") : payload.value("content")).toString().trimmed();
        if (kind == QLatin1String("message.user")) {
            message.text = text;
            const int files = payload.value("attachments").toArray().size();
            if (files > 0)
                message.text += (message.text.isEmpty() ? QString() : QStringLiteral("\n\n"))
                    + QObject::tr("(%n attachments)", nullptr, files);
            message.kind = actor.value("id").toString().startsWith(QLatin1String("cron")) ? QStringLiteral("scheduled")
                                                                                         : QStringLiteral("user");
            out.entries.append(message);
            out.settled = false;
            out.pausedAt.clear();
            out.unpaused = true;
        } else if (kind == QLatin1String("message.member")) {
            if (text.isEmpty())
                continue;
            message.kind = QStringLiteral("member");
            message.name = speaker(actor.value("id").toString(payload.value("member_id").toString()), actor.value("profile").toString());
            if (message.name.isEmpty())
                message.name = QStringLiteral("bot");
            message.text = text;
            out.entries.append(message);
        } else if (kind == QLatin1String("turn.failed") || kind == QLatin1String("member.unavailable")) {
            QString reason = payload.value("error").toString();
            if (reason.isEmpty())
                reason = payload.value("reason").toString(payload.value("reason_code").toString());
            const QString who = speaker(payload.value("member_id").toString(), {});
            out.failures.append(reason.isEmpty() ? who : who + QStringLiteral(": ") + plainReason(reason));
        } else if (kind == QLatin1String("room.stop_requested")) {
            out.stopped = true;
            out.pausedAt.clear();
            out.unpaused = true;
        } else if (kind == QLatin1String("room.continued") || kind == QLatin1String("discussion.continued")) {
            out.pausedAt.clear();
            out.unpaused = true;
        } else if (kind == QLatin1String("room.context_set") || kind == QLatin1String("room.context")
                   || kind == QLatin1String("room.context_updated")) {
            if (auto context = contextFromJson(payload))
                out.context = context;
        } else if (kind == QLatin1String("room.activity")) {
            const QString status = payload.value("status").toString();
            if (status == QLatin1String("settled")) {
                out.settled = true;
                out.pausedAt.clear();
                out.unpaused = true;
            } else if (status == QLatin1String("bounded")) {
                // The bots stopped at the room's round limit; Continue lets them go on.
                out.settled = true;
                const QString discussion = payload.value("discussion_event_id").toString().trimmed();
                if (!discussion.isEmpty()) {
                    out.pausedAt = discussion;
                    out.unpaused = false;
                }
            }
        } else if (kind == QLatin1String("room.renamed")) {
            const QString name = payload.value("name").toString().trimmed();
            if (!name.isEmpty())
                out.renamed = name;
        } else if (kind == QLatin1String("room.disbanded")) {
            out.disbanded = true;
        }
    }
    return out;
}

QList<Message> merge(const QList<Message> &log, const QList<Message> &entries) {
    QList<Message> out = log;
    QSet<QString> known;
    for (const Message &message : out) {
        if (message.id.isEmpty())
            continue;
        known.insert(message.id);
        if (message.kind == QLatin1String("user") && !message.id.startsWith(QLatin1String("user:")))
            known.insert(userEventId(message.id));
    }
    for (const Message &message : entries) {
        if (message.id.isEmpty()) {
            out.append(message);
            continue;
        }
        if (known.contains(message.id))
            continue;
        out.append(message);
        known.insert(message.id);
    }
    return out;
}

QString replying(const QStringList &names) {
    switch (names.size()) {
    case 0:
        return QObject::tr("Replying…");
    case 1:
        return QObject::tr("%1 is replying…").arg(names.at(0));
    case 2:
        return QObject::tr("%1 and %2 are replying…").arg(names.at(0), names.at(1));
    default:
        return QObject::tr("%1, %2 and %3 more are replying…").arg(names.at(0), names.at(1)).arg(names.size() - 2);
    }
}

QString bots(int count) {
    return QObject::tr("%n bots", nullptr, count);
}

QString preview(const Message &message, const QString &speaker) {
    const QString who = message.kind == QLatin1String("user") ? QObject::tr("You") : speaker;
    QString flat = message.text;
    flat.remove(QRegularExpression(QStringLiteral("[*_`#>]")));
    flat = flat.simplified().left(160);
    return who + QStringLiteral(": ") + (flat.isEmpty() ? QStringLiteral("…") : flat);
}

} // namespace Groups
