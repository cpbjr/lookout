// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "setup.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace Setup {
namespace {

const QString PluginId = QStringLiteral("lookout.bar");
const QString Service = QStringLiteral("lookout.service");
const QString HostService = QStringLiteral("lookout-host.service");
const QString Marker = QStringLiteral("-- Lookout (added by `lookout setup`; `lookout teardown` takes it out)");

QString bindingsPath(const Environment &environment) {
    return environment.config + QStringLiteral("/hypr/bindings.lua");
}

QString pluginPath(const Environment &environment) {
    return environment.config + QStringLiteral("/omarchy/plugins/") + PluginId;
}

QString read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool write(const QString &path, const QString &text, QString *error) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    file.write(text.toUtf8());
    if (!file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

bool serviceEnabled(const Environment &environment, const QString &service = Service) {
    return environment.run(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("--quiet"),
                                                         QStringLiteral("is-enabled"), service}) == 0;
}

// A systemctl --user enable --now or disable --now step.
Step serviceStep(const Environment &environment, const QString &what, const QString &verb, const QString &service) {
    const auto run = environment.run;
    return {what.arg(QStringLiteral("systemctl --user %1 --now %2").arg(verb, service)), [run, verb, service](QString *error) {
                if (run(QStringLiteral("systemctl"), {QStringLiteral("--user"), verb, QStringLiteral("--now"), service}) == 0)
                    return true;
                *error = QStringLiteral("systemctl --user %1 --now %2 failed").arg(verb, service);
                return false;
            }};
}

} // namespace

QString bindingBlock() {
    return Marker + QStringLiteral("\no.bind(\"SUPER + SHIFT + L\", \"Lookout\", { launch = \"lookout open\" })\n");
}

QList<Step> setupSteps(const Environment &environment, QStringList *notes) {
    QList<Step> steps;
    const QString bindings = bindingsPath(environment);
    const QString current = read(bindings);
    if (!QFileInfo::exists(bindings)) {
        *notes << QStringLiteral("No %1, so no keybind is added. Bind `lookout open` to a key yourself.").arg(bindings);
    } else if (current.contains(Marker) || current.contains(QStringLiteral("lookout open"))) {
        // Already bound, by setup or by hand.
    } else if (current.contains(QStringLiteral("\"SUPER + SHIFT + L\""))) {
        *notes << QStringLiteral("SUPER + SHIFT + L is already bound in %1, so no keybind is added. "
                                 "Bind `lookout open` to another key yourself.").arg(bindings);
    } else {
        steps.append({QStringLiteral("Add SUPER + SHIFT + L to open Lookout, at the end of %1").arg(bindings),
                      [bindings](QString *error) {
                          QString text = read(bindings);
                          if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n')))
                              text += QLatin1Char('\n');
                          return write(bindings, text + QLatin1Char('\n') + bindingBlock(), error);
                      }});
    }

    const QString plugin = pluginPath(environment);
    const QFileInfo installed(plugin);
    if (!QFileInfo::exists(environment.pluginSource + QStringLiteral("/manifest.json"))) {
        *notes << QStringLiteral("The bar widget isn't installed at %1, so it isn't put on the bar.").arg(environment.pluginSource);
    } else if (!environment.has(QStringLiteral("omarchy"))) {
        *notes << QStringLiteral("This isn't Omarchy (no `omarchy` command), so the bar widget isn't added.");
    } else if (!installed.exists() && !installed.isSymLink()) {
        const QString source = environment.pluginSource;
        steps.append({QStringLiteral("Link the bar widget into %1").arg(plugin), [plugin, source](QString *error) {
                          QDir().mkpath(QFileInfo(plugin).absolutePath());
                          if (QFile::link(source, plugin))
                              return true;
                          *error = QStringLiteral("couldn't link %1 to %2").arg(plugin, source);
                          return false;
                      }});
        const auto run = environment.run;
        steps.append({QStringLiteral("Put the Lookout widget on the right of the bar (omarchy bar put %1)").arg(PluginId),
                      [run](QString *error) {
                          // The shell finds a new plugin folder on its own; asking it to look makes sure.
                          run(QStringLiteral("omarchy-shell"), {QStringLiteral("shell"), QStringLiteral("rescanPlugins")});
                          if (run(QStringLiteral("omarchy"), {QStringLiteral("bar"), QStringLiteral("put"), PluginId,
                                                              QStringLiteral("--section"), QStringLiteral("right")}) == 0)
                              return true;
                          *error = QStringLiteral("omarchy bar put %1 failed; run it again once the shell is up").arg(PluginId);
                          return false;
                      }});
    }

    if (!environment.has(QStringLiteral("systemctl"))) {
        *notes << QStringLiteral("No systemctl, so Lookout isn't started at login. Run `lookout --background` yourself.");
    } else if (!serviceEnabled(environment)) {
        const auto run = environment.run;
        steps.append({QStringLiteral("Start Lookout now and at every login, in the background (systemctl --user enable --now %1)").arg(Service),
                      [run](QString *error) {
                          if (run(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("enable"),
                                                                QStringLiteral("--now"), Service}) == 0)
                              return true;
                          *error = QStringLiteral("systemctl --user enable --now %1 failed").arg(Service);
                          return false;
                      }});
    }
    // Bots on this computer, once you've used them: their jobs run at their times with Lookout closed.
    if (environment.has(QStringLiteral("systemctl")) && !environment.hostData.isEmpty() && QFileInfo(environment.hostData).isDir()
        && !serviceEnabled(environment, HostService))
        steps << serviceStep(environment, QStringLiteral("Start Bots on this computer now and at every login, so their jobs run with Lookout closed (%1)"),
                             QStringLiteral("enable"), HostService);
    return steps;
}

QList<Step> teardownSteps(const Environment &environment, QStringList *notes) {
    QList<Step> steps;
    const QString bindings = bindingsPath(environment);
    if (read(bindings).contains(Marker)) {
        steps.append({QStringLiteral("Take Lookout's keybind out of %1").arg(bindings), [bindings](QString *error) {
                          QString text = read(bindings);
                          const QString block = bindingBlock();
                          if (text.contains(QLatin1Char('\n') + block))
                              text.remove(QLatin1Char('\n') + block);
                          else
                              text.remove(block);
                          return write(bindings, text, error);
                      }});
    } else if (read(bindings).contains(QStringLiteral("lookout open"))) {
        *notes << QStringLiteral("%1 binds `lookout open` in a line setup didn't add, so it stays.").arg(bindings);
    }

    const QString plugin = pluginPath(environment);
    const QFileInfo installed(plugin);
    if (installed.isSymLink()) {
        const auto run = environment.run;
        const bool omarchy = environment.has(QStringLiteral("omarchy"));
        steps.append({QStringLiteral("Take the Lookout widget off the bar and remove %1").arg(plugin),
                      [run, omarchy, plugin](QString *error) {
                          if (omarchy)
                              run(QStringLiteral("omarchy"), {QStringLiteral("plugin"), QStringLiteral("disable"), PluginId});
                          if (QFile::remove(plugin))
                              return true;
                          *error = QStringLiteral("couldn't remove %1").arg(plugin);
                          return false;
                      }});
    } else if (installed.exists()) {
        *notes << QStringLiteral("%1 is a folder of its own, not setup's link, so it stays.").arg(plugin);
    }

    if (environment.has(QStringLiteral("systemctl")) && serviceEnabled(environment)) {
        const auto run = environment.run;
        steps.append({QStringLiteral("Stop Lookout and no longer start it at login (systemctl --user disable --now %1)").arg(Service),
                      [run](QString *error) {
                          if (run(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("disable"),
                                                                QStringLiteral("--now"), Service}) == 0)
                              return true;
                          *error = QStringLiteral("systemctl --user disable --now %1 failed").arg(Service);
                          return false;
                      }});
    }
    if (environment.has(QStringLiteral("systemctl")) && serviceEnabled(environment, HostService))
        steps << serviceStep(environment, QStringLiteral("Stop Bots on this computer and no longer start them at login (%1)"),
                             QStringLiteral("disable"), HostService);
    *notes << QStringLiteral("Your saved gateways stay, with their passwords in the keyring. "
                             "`lookout remove-gateway NAME` removes one.");
    return steps;
}

} // namespace Setup
