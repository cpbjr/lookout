// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

// Coding chats (HQ's CodingPipeline and SessionPRStatus): where a chat's code changes stand, from the push add-on's
// POST /sessions/pr-status (it asks GitHub only about pull requests the chat's own tool calls opened), and the four
// buckets a project's chats sort into By Status: Needs You, Ready for Review, Active and Done.

#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <optional>

namespace Coding {
inline const QString StatusPath = QStringLiteral("/api/plugins/hermes-hq-push/sessions/pr-status");
constexpr int MaxBatch = 32;

struct Checks {
    QString state; // "passed", "failed", "running", or "" when none are known
    int passed = 0, failed = 0, running = 0;
};
struct PR {
    QString state; // none, draft, open, merged, closed, unknown
    QString repo, branch, title;
    int number = 0;
    QUrl url;     // only a public https link to GitHub
    bool manual = false; // you marked it closed yourself
    Checks checks;
    int waiting = 1; // the chat's pull requests and branches not merged yet
};
// One answer of the batch: {profile, id, state, repo, branch, number, url, checks, title, manual, items}.
std::optional<PR> fromJson(const QJsonObject &answer);
// The short mark a chat row shows: "#12 ✓", "#12 ✗", "#12 …", "Draft", "Merged", "Closed"; "" when none.
QString mark(const PR &pr);
// The longer words: "Pull request #12 is open. Checks pass." for a tooltip and the project strip.
QString words(const PR &pr);

enum class Bucket { NeedsYou, Ready, Active, Done };
struct ChatState {
    bool unread = false, working = false, needsInput = false, archived = false;
};
Bucket bucket(const ChatState &chat, const std::optional<PR> &pr);
bool failing(const std::optional<PR> &pr, bool archived);
QString title(Bucket bucket); // "Needs You", "Ready for Review", "Active", "Done"
} // namespace Coding
