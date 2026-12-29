// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Lookout on the bar: how many approvals, questions and prompts wait for you, and whether every saved
// gateway is reached. It reads the small file Lookout keeps next to its control socket, which changes
// only when one of those does, so the widget runs no timer while Lookout is up. Clicking opens Lookout.
BarWidget {
  id: root
  moduleName: "lookout.bar"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  property bool running: false
  property int waiting: 0
  property int gateways: 0
  property int reached: 0
  // "Ivy · Using its computer", one line for each bot doing something outside its chat (spec 3x-presence).
  property var present: []
  readonly property bool offline: running && gateways > 0 && reached < gateways
  readonly property string presentText: present.length > 0 ? present.join("\n") : ""

  Translations { id: strings; directory: Qt.resolvedUrl("i18n") }

  // A count from the file, kept to a sane range: the file is Lookout's, but nothing read is trusted.
  function count(value) {
    var n = Number(value)
    return isFinite(n) && n >= 0 ? Math.min(Math.floor(n), 9999) : 0
  }

  FileView {
    id: stateFile
    path: (Quickshell.env("XDG_RUNTIME_DIR") || "/tmp") + "/lookout/bar.json"
    watchChanges: true
    printErrors: false
    onLoaded: {
      var parsed = {}
      try { parsed = JSON.parse(text().slice(0, 4096)) } catch (e) { parsed = {} }
      root.running = parsed.running === true
      root.waiting = root.count(parsed.waiting)
      root.gateways = root.count(parsed.gateways)
      root.reached = root.count(parsed.connected)
      var lines = []
      if (Array.isArray(parsed.present)) {
        for (var i = 0; i < parsed.present.length && lines.length < 5; ++i) {
          var item = parsed.present[i]
          if (item && typeof item.name === "string" && typeof item.line === "string" && item.name.length > 0 && item.line.length > 0)
            lines.push(item.name.slice(0, 80) + " · " + item.line.slice(0, 120))
        }
      }
      root.present = lines
    }
    onLoadFailed: {
      root.running = false
      root.waiting = 0
      root.present = []
    }
    onFileChanged: reload()
  }

  // While Lookout isn't running there is no file to watch, so look again now and then.
  Timer {
    interval: 15000
    repeat: true
    running: !root.running
    onTriggered: stateFile.reload()
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    // Binoculars, with the count beside them when something waits; an eye struck through when a
    // gateway can't be reached; a display when a bot is using its browser or computer.
    text: root.waiting > 0 ? "\u{F00A5} " + Commons.I18n.formatNumber(root.waiting)
        : root.offline ? "\u{F06D1}"
        : root.present.length > 0 ? "\u{F108}" : "\u{F00A5}"
    active: root.waiting > 0 || (root.present.length > 0 && !root.offline)
    opacity: root.running ? 1 : 0.5
    tooltipText: !root.running ? strings.t("tooltip.stopped")
        : root.waiting > 0 ? strings.tn("tooltip.waiting", root.waiting).arg(Commons.I18n.formatNumber(root.waiting))
                             + (root.presentText.length > 0 ? "\n" + root.presentText : "")
        : root.offline ? strings.t("tooltip.offline").arg(Commons.I18n.formatNumber(root.gateways - root.reached))
                                             .arg(Commons.I18n.formatNumber(root.gateways))
                          + (root.presentText.length > 0 ? "\n" + root.presentText : "")
        : root.presentText.length > 0 ? root.presentText
        : strings.t("tooltip.connected")
    onPressed: function(mouseButton) {
      root.bar.run("lookout open")
    }
  }
}
