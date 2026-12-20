// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QString>

// A new bot's names, as HQ makes them (spec 1x-settings §8.1): the profile name (slug) from what was typed, the name
// shown, and the SOUL.md it starts with. Pure.
namespace BotNames {

// "Inbox Triage" → "inbox-triage"; "Café Résumé" → "cafe-resume"; "小助手" → "u5c0f-u52a9-u624b"; "🤖" → "".
QString slug(const QString &name);
// Whether a slug can be a profile name: ^[a-z0-9][a-z0-9_-]{0,63}$.
bool valid(const QString &slug);
// The title kept: what was typed, else the name when it has letters outside plain ASCII, else nothing.
QString title(const QString &name, const QString &title);
// The name shown: the title, else the slug in words ("inbox-triage" → "Inbox Triage").
QString displayName(const QString &slug, const QString &title);
// The SOUL.md HQ writes for a new bot.
QString soul(const QString &slug, const QString &title, const QString &description);

} // namespace BotNames
