// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick

// A memo's shape: 3 px bars with 2 px between, filled as far as it has played. A press or a drag seeks.
Item {
    id: wave
    property string path: ""
    property int count: Math.max(1, Math.min(48, Math.floor((width + 2) / 5)))
    property color barColor: theme.colors.foreground
    readonly property var player: backend.memoPlayer
    readonly property var heights: { player.shapesVersion; return path.length > 0 ? player.barsFor(path, count) : [] }
    readonly property real played: {
        player.position
        const total = player.duration
        return player.current === path && total > 0 ? Math.min(1, player.position / total) : 0
    }
    property real dragging: -1

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Repeater {
            model: wave.heights
            delegate: Rectangle {
                required property var modelData
                required property int index
                readonly property real at: (index + 1) / Math.max(1, wave.heights.length)
                width: 3
                radius: 1.5
                anchors.verticalCenter: parent.verticalCenter
                height: 3 + modelData * Math.max(0, wave.height - 3)
                color: wave.barColor
                opacity: (wave.dragging >= 0 ? wave.dragging : wave.played) >= at - 0.5 / Math.max(1, wave.heights.length) ? 1 : 0.42
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        preventStealing: true
        onPressed: (mouse) => wave.dragging = Math.max(0, Math.min(1, mouse.x / width))
        onPositionChanged: (mouse) => { if (pressed) wave.dragging = Math.max(0, Math.min(1, mouse.x / width)) }
        onReleased: {
            wave.player.seek(wave.path, wave.dragging)
            wave.dragging = -1
        }
        onCanceled: wave.dragging = -1
    }
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Voice memo position")
}
