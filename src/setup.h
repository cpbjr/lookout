// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// `lookout setup` and `lookout teardown`: what the package can't do for you, because it lives in your
// own home folder. Setup adds the SUPER + SHIFT + L keybind, puts the bar widget on Omarchy's bar, and
// starts Lookout at login, and Bots on this computer too once you use them, so their jobs run with Lookout closed;
// teardown takes each of them away again. Each step is shown before it runs,
// and only steps still needed are offered, so running either twice changes nothing the second time.
namespace Setup {

struct Environment {
    QString config;        // ~/.config, or $XDG_CONFIG_HOME
    QString pluginSource;  // the installed bar widget, share/lookout/omarchy-plugin/lookout.bar
    // Bots on this computer's folder, ~/.local/share/lookout/host: once it's there, their program starts at login too.
    QString hostData;
    // Runs a program and gives its exit code (-1 when it can't start).
    std::function<int(const QString &program, const QStringList &arguments)> run;
    // Whether a program is on PATH.
    std::function<bool(const QString &program)> has;
};

struct Step {
    QString what;                       // shown before it runs, as "Add …"
    std::function<bool(QString *error)> apply;
};

// What setup would change now, and notes on what it leaves alone and why.
QList<Step> setupSteps(const Environment &environment, QStringList *notes);
QList<Step> teardownSteps(const Environment &environment, QStringList *notes);

// The lines setup adds to bindings.lua, which teardown looks for to take out.
QString bindingBlock();

} // namespace Setup
