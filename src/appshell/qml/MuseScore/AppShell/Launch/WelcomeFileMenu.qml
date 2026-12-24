// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects

// A picture of the part of the File menu the tutorial talks about, with one item highlighted.
Item {
    id: root

    required property var titles
    required property string accountTitle
    required property string highlightedTitle
    required property string textFamily
    required property string tabFamily
    property bool compact: false

    readonly property int tabHeight: 27

    implicitWidth: compact ? 270 : 300
    implicitHeight: tabHeight + 3 + menu.height

    Rectangle {
        width: tab.implicitWidth + 24
        height: root.tabHeight
        radius: 6
        color: "#4965a6"
        Text {
            id: tab
            anchors.centerIn: parent
            text: qsTrc("appshell/menu/file", "File")
            color: "#ffffff"
            font.family: root.tabFamily
            font.weight: Font.DemiBold
            font.pixelSize: 14
        }
    }

    component MenuRow: Rectangle {
        id: row
        required property string title
        property bool faded: false
        readonly property bool highlighted: title === root.highlightedTitle

        width: rows.width
        height: rowText.implicitHeight + (root.compact ? 8 : 12)
        radius: 5
        color: highlighted ? "#4965a6" : "transparent"
        opacity: faded ? 0.45 : 1
        Text {
            id: rowText
            x: root.compact ? 10 : 12
            width: parent.width - 2 * x
            anchors.verticalCenter: parent.verticalCenter
            text: row.title
            elide: Text.ElideRight
            color: row.highlighted ? "#ffffff" : "#e8ecf2"
            font.family: root.textFamily
            font.pixelSize: root.compact ? 13 : 14
        }
    }
    component MenuRule: Item {
        width: rows.width
        height: 11
        Rectangle {
            x: 8
            y: 5
            width: parent.width - 16
            height: 1
            color: "#34405a"
        }
    }

    RectangularShadow {
        anchors.fill: menu
        radius: menu.radius
        offset.y: 14
        blur: 36
        color: Qt.rgba(0, 0, 0, 0.45)
    }
    Rectangle {
        id: menu
        y: root.tabHeight + 3
        width: parent.width
        height: rows.height + 14
        radius: 8
        color: "#1f2738"
        border.width: 1
        border.color: "#34405a"

        Column {
            id: rows
            x: 7
            y: 5
            width: parent.width - 2 * x

            // The compact picture keeps the Pianomania section and the item above it.
            MenuRow { visible: !root.compact; title: root.titles.saveOther ?? ""; faded: true }
            MenuRule { visible: !root.compact }
            MenuRow { title: root.titles.export ?? ""; faded: root.compact }
            MenuRule {}
            MenuRow { title: root.accountTitle }
            MenuRow { title: root.titles.songDetails ?? "" }
            MenuRow { title: root.titles.exportPianomania ?? "" }
            MenuRule { visible: !root.compact }
            MenuRow { visible: !root.compact; title: root.titles.projectProperties ?? ""; faded: true }
        }
    }
}
