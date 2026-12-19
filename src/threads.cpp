// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "threads.h"

#include <QObject>

namespace Threads {

QJsonObject Thread::toJson() const {
    return {{"key", key}, {"profile", profile}, {"parent", parentChat}, {"stored", storedId}, {"anchorRow", anchorRowId},
            {"title", title}, {"user", lastUser}, {"reply", reply}, {"movedOn", movedOn}, {"count", count}};
}

Thread Thread::fromJson(const QJsonObject &json) {
    Thread thread;
    thread.key = json.value("key").toString();
    thread.profile = json.value("profile").toString();
    thread.parentChat = json.value("parent").toString();
    thread.storedId = json.value("stored").toString();
    thread.anchorRowId = json.value("anchorRow").toInteger();
    thread.title = json.value("title").toString();
    thread.lastUser = json.value("user").toString();
    thread.reply = json.value("reply").toString();
    thread.movedOn = json.value("movedOn").toBool(true);
    thread.count = json.value("count").toInt();
    return thread;
}

QJsonArray seed(const QList<Row> &chat, bool mainBusy, qint64 anchorRowId) {
    constexpr int MaxRows = 24, MaxChars = 16000, MaxRow = 4000;
    // Neighbours of one role become one row.
    QList<Row> merged;
    for (const Row &row : chat) {
        const QString text = row.text.trimmed();
        if (text.isEmpty() || (row.role != QLatin1String("user") && row.role != QLatin1String("assistant")))
            continue;
        if (!merged.isEmpty() && merged.last().role == row.role)
            merged.last().text += QStringLiteral("\n\n") + text;
        else
            merged.append({row.role, text});
    }
    const auto clip = [](const QString &text) {
        if (text.size() <= MaxRow)
            return text;
        return text.left(MaxRow / 2 - 1) + QStringLiteral("\n…\n") + text.right(MaxRow / 2 - 2);
    };
    // The newest rows that fit.
    QList<Row> kept;
    int chars = 0;
    for (auto it = merged.crbegin(); it != merged.crend() && kept.size() < MaxRows; ++it) {
        const QString text = clip(it->text);
        if (chars + text.size() > MaxChars)
            break;
        chars += int(text.size());
        kept.prepend({it->role, text});
    }
    const QString anchor = anchorRowId > 0 ? QStringLiteral(" [thread anchor: row %1]").arg(anchorRowId) : QString();
    const QString note = mainBusy
        ? QStringLiteral("(I am still working on that in the main chat. This is a side thread of the same chat: here I answer "
                         "only what is asked in this thread, and I leave that job to the main chat.)")
        : QStringLiteral("(This is a side thread of the main chat above: here I answer only what is asked in this thread.)");
    // The note keeps the roles taking turns: on the bot's last words, or a row of its own.
    if (!kept.isEmpty() && kept.last().role == QLatin1String("assistant"))
        kept.last().text += QStringLiteral("\n\n") + note + anchor;
    else
        kept.append({QStringLiteral("assistant"), note + anchor});
    QJsonArray rows;
    for (const Row &row : std::as_const(kept))
        rows.append(QJsonObject{{"role", row.role}, {"content", row.text}, {"display_kind", "hidden"}});
    return rows;
}

QString name(const Thread &thread) {
    if (!thread.title.trimmed().isEmpty())
        return thread.title.trimmed();
    const QString words = thread.lastUser.simplified();
    if (words.isEmpty())
        return QObject::tr("Thread");
    return words.size() > 40 ? words.left(39) + QStringLiteral("…") : words;
}

} // namespace Threads
