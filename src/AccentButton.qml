// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls

// The one button a card wants pressed, drawn here so it reads the same on every Qt and theme.
Button {
    id: control
    highlighted: true
    font.capitalization: Font.MixedCase
    focusPolicy: Qt.TabFocus
    background: Rectangle {
        implicitWidth: 96
        implicitHeight: 36
        radius: theme.radius
        color: control.down ? Qt.darker(theme.accent, 1.2)
             : control.hovered && control.enabled ? Qt.lighter(theme.accent, 1.1) : theme.accent
        // Dimmed, not gone, so a card shows where its answer goes before it can be sent.
        opacity: control.enabled ? 1 : 0.4
    }
    contentItem: Label {
        text: control.text
        font: control.font
        color: theme.accentForeground
        opacity: control.enabled ? 1 : 0.6
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
