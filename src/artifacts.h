// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>

// The Artifacts page's collector and words (HQ's spec 1x-pages §5, ported from HQ's ArtifactCollector): the files,
// pictures and links bots made or shared, found in their recent chats. Pure; every time word takes `now`.
namespace Artifacts {

enum class Kind { Image, File, Link };
QString kindName(Kind kind); // "image", "file", "link"

// A chat the collector reads.
struct Session {
    QString id;
    QString profile; // "default" when the row names none
    QString title;
    QString preview;
    double lastActive = 0; // seconds since 1970, 0 when unknown
    double startedAt = 0;
    int messageCount = 0;
    bool hasCwd = false;   // the row says where it works
    QString cwd;
    // "<title>", else the preview, else "Untitled session".
    QString displayTitle() const;
    // A relative path can't be placed in a chat whose row has an empty working folder.
    bool lacksCwd() const { return hasCwd && cwd.trimmed().isEmpty(); }
};
Session sessionFromJson(const QJsonObject &row, const QString &listedProfile);

struct Record {
    QString id;      // "<profile>\x1f<sessionId>:<value>"
    Kind kind = Kind::Link;
    QString value;   // the path or URL as found, normalised
    QString href;    // http(s) and data as is; a path as a file:// address
    QString label;   // the file's name, or a link's title
    QString sessionId;
    QString profile;
    QString sessionTitle;
    double timestamp = 0; // ms since 1970
    int repeats = 0;      // further mentions of it, counted on the row kept
};

// The pieces, for the tests.
QString normalizeValue(const QString &value);
QStringList mediaTagValues(const QString &text);
QStringList splitValue(const QString &value);
bool looksLikeArtifact(const QString &value, bool explicitly = false);
bool isJunk(const QString &value);
bool urlCutOff(const QString &raw, const QString &next = {});
QString label(const QString &value, Kind kind);
Kind kindOf(const QString &value);
QString href(const QString &value);
QString previewPath(const QString &line);
bool isArtifactFilePath(const QString &value);
bool relativePath(const QString &value);

// Artifacts in one page of a chat's transcript, first mention per value (later ones counted as repeats).
QList<Record> collect(const Session &session, const QJsonArray &messages, double nowMs);
// Across chats, one per [profile, kind, value, href] (a relative path stays one per chat), newest first.
QList<Record> unique(const QList<Record> &items);

// The day heading a file or link sits under: Today, Yesterday, a weekday within the week, "September 10", or
// "September 10, 2025".
QString dayHeading(double ms, const QDateTime &now, const QTimeZone &zone);
// A row's second line: "<chat title> · 6:20 PM" within a week, else "<chat title> · Sep 10".
QString rowSubtitle(const Record &record, const QDateTime &now, const QTimeZone &zone);
// The glyph a file row shows for its kind of file.
QString fileGlyph(const Record &record);
// What opening it does: "link", "image", "text" or "file".
QString opens(const Record &record);
// A failed read in words, from the gateway's status and its answer.
QString failureWords(int status, const QByteArray &body, bool image);

// What an empty list says, {title, description}: `filter` is "all", "images", "files" or "links"; `bot` the one bot
// looked through, or empty for every bot.
QStringList emptyWords(const QString &filter, const QString &bot);

} // namespace Artifacts
