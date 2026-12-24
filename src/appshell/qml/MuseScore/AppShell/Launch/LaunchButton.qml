// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick
import Muse.Ui
import Muse.UiComponents

// The game Welcome's slanted button: raised blue when primary, an outline otherwise.
FlatButton {
    id: root

    property bool primary: false
    // A chevron in place of the text, which then only names the button for screen readers.
    property bool isBack: false

    readonly property bool lit: root.mouseArea.containsMouse

    FontLoader { id: interSemiBoldItalic; source: "qrc:/composer/song-details/Inter-SemiBoldItalic.ttf" }

    height: 44
    width: root.isBack ? height : Math.max(root.minWidth, implicitWidth)
    minWidth: 0
    margins: 24

    backgroundItem: SlantedPlate {
        topColor: root.primary ? (root.lit ? "#5674b9" : "#4965a6") : root.lit ? "#1affffff" : "transparent"
        bottomColor: root.primary ? (root.lit ? "#4766ad" : "#3d5a9c") : topColor
        edgeColor: root.primary ? "#5d78b6" : "#8b9bc6"
        edgeWidth: root.primary ? 1 : 1.5
        lip: root.primary ? 3 : 0
        lipColor: "#2a3f6e"
        ringed: root.navigation.highlight
    }

    contentItem: root.isBack ? chevron : label

    Component {
        id: label
        Text {
            text: root.text
            color: root.primary ? "#ffffff" : "#e1e7f5"
            font.family: interSemiBoldItalic.name
            font.weight: Font.DemiBold
            font.italic: true
            font.pixelSize: 18
        }
    }

    Component {
        id: chevron
        Canvas {
            implicitWidth: 11
            implicitHeight: 18
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = "#e1e7f5"
                ctx.lineWidth = 3
                ctx.beginPath()
                ctx.moveTo(9, 2)
                ctx.lineTo(2, 9)
                ctx.lineTo(9, 16)
                ctx.stroke()
            }
        }
    }
}
