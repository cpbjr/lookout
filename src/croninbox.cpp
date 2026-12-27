// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "croninbox.h"

#include <QJsonArray>
#include <QDateTime>
#include <QLocale>
#include <QObject>
#include <cmath>

namespace CronInbox {

Item itemFromJson(const QJsonObject &json, const QString &profile) {
    Item item;
    item.sessionId = json.value("session_id").toString().trimmed();
    if (item.sessionId.isEmpty())
        return item;
    item.jobId = json.value("job_id").toString();
    const QString rawName = json.value("job_name").toString().trimmed();
    item.jobName = rawName.isEmpty() ? (item.jobId.isEmpty() ? QObject::tr("Scheduled Run") : item.jobId) : rawName;
    item.deliveredAt = json.value("delivered_at").toDouble(0);
    item.preview = json.value("preview").toString();
    item.unread = json.value("unread").toBool(false);
    item.running = json.value("running").toBool(false);
    const QString clean = profile.trimmed();
    item.profile = clean.isEmpty() || clean == QLatin1String("all") ? QStringLiteral("default") : clean;
    return item;
}

Page pageFromJson(const QJsonObject &answer, const QString &profile) {
    Page page;
    for (const QJsonValue &value : answer.value("items").toArray()) {
        const Item item = itemFromJson(value.toObject(), profile);
        if (item.valid())
            page.items.append(item);
    }
    int computed = 0;
    for (const Item &item : page.items)
        if (item.unread)
            ++computed;
    page.unreadCount = answer.contains("unread_count") ? answer.value("unread_count").toInt(computed) : computed;
    if (page.unreadCount < 0)
        page.unreadCount = 0;
    return page;
}

QString relativeTime(double deliveredAtSeconds, qint64 nowMs) {
    if (deliveredAtSeconds <= 0)
        return {};
    const qint64 ago = nowMs / 1000 - qint64(deliveredAtSeconds);
    if (ago < 60)
        return QObject::tr("just now");
    if (ago < 3600)
        return QObject::tr("%n min ago", "", int(ago / 60));
    if (ago < 86400)
        return QObject::tr("%1h ago").arg(ago / 3600);
    if (ago < 7 * 86400)
        return QObject::tr("%1d ago").arg(ago / 86400);
    const QDateTime then = QDateTime::fromSecsSinceEpoch(qint64(deliveredAtSeconds));
    return QLocale().toString(then.date(), QStringLiteral("MMM d"));
}

QString viewOnlyReason(const QString &source, bool running) {
    if (source != sessionSource() || !running)
        return {};
    return QObject::tr("Scheduled job is still running — you can reply here once it finishes.");
}

QString sessionSource() {
    return QStringLiteral("cron_inbox");
}

} // namespace CronInbox
