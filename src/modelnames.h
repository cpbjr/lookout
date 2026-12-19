// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QString>
#include <QStringList>

// Model and provider names as people read them (HQ's spec 1x-menus, §2.2): "claude-opus-4-5-20251101" reads
// "Opus 4.5", "gpt-5.5-fast" "GPT-5.5 Fast". Pure functions, the same rules as HQ's.
namespace ModelNames {

// Hermes' reasoning levels, lowest first; "none" is thinking off, not a level.
QStringList reasoningEfforts();

// The name and its tags ("Fast", "Q4", "1M", "Fine-tuned"), apart.
struct Parts {
    QString name;
    QString tag;
};
Parts displayParts(const QString &model);
// "Opus 4.5", "GPT-5.5 Fast", "Sonnet 5 1M"; "No model" for "".
QString displayName(const QString &model);
// "GPT-5.5 · Fast": what the switch's notices say.
QString pillLabel(const QString &model, bool fast = false);

// A provider's catalog name without its build notes, or Hermes' own name for a bare slug.
QString plainProviderName(const QString &name);
// "Off", "Extra High"; anything else in words ("extra_deep" reads "Extra Deep").
QString effortLabel(const QString &level);

} // namespace ModelNames
