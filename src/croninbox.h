// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

// Hermes v0.23.6 Cron Inbox (inbox.list / inbox.read, HQ's CronInbox.swift): scheduled job runs filed by
// deliver=inbox, with optimistic mark-read/unread and a view-only lock while the run is still active.
namespace CronInbox {

struct Item {
    QString sessionId;
    QString jobId;
    QString jobName;
    double deliveredAt = 0; // seconds since 1970
    QString preview;
    bool unread = false;
    bool running = false;
    QString profile = QStringLiteral("default");
    bool valid() const { return !sessionId.isEmpty(); }
};

// A missing or empty session_id gives an item with valid() false (dropped by the page).
Item itemFromJson(const QJsonObject &json, const QString &profile = QStringLiteral("default"));
struct Page {
    QList<Item> items;
    int unreadCount = 0;
};
Page pageFromJson(const QJsonObject &answer, const QString &profile = QStringLiteral("default"));
// "just now", "5 min ago", "2h ago", "3d ago"; empty at 0.
QString relativeTime(double deliveredAtSeconds, qint64 nowMs);
// "Scheduled job is still running — you can reply here once it finishes." for a running cron_inbox chat.
QString viewOnlyReason(const QString &source, bool running);
QString sessionSource();

} // namespace CronInbox
