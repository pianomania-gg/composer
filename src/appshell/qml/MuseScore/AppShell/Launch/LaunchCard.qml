// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import Muse.Ui
import Muse.GraphicalEffects

// The game's first-launch Welcome card: a navy ground with clef watermarks running off its edges.
// The splash screen draws the same card in launchcard.cpp. Dragging the card moves its window.
Rectangle {
    id: root

    property rect trebleClef
    property rect bassClef

    radius: 14
    color: "#181f2f"

    component Clef: Image {
        required property rect place

        visible: place.width > 0
        x: place.x
        y: place.y
        width: place.width
        height: place.height
        sourceSize: Qt.size(width, height)
    }

    Item {
        anchors.fill: parent
        layer.enabled: ui.isEffectsAllowed
        layer.effect: RoundedCornersEffect { radius: root.radius }

        Clef {
            place: root.trebleClef
            source: "qrc:/resources/welcome/treble-clef.svg"
        }
        Clef {
            place: root.bassClef
            source: "qrc:/resources/welcome/bass-clef.svg"
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: "transparent"
        border.width: 1
        border.color: "#29344d"
    }

    DragHandler {
        target: null
        onActiveChanged: {
            if (active) {
                root.Window.window.startSystemMove()
            }
        }
    }
}
