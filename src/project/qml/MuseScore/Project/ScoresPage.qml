/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import Muse.Ui
import Muse.UiComponents
import Muse.GraphicalEffects
import MuseScore.Project
import "internal/ScoresPage"

// Home matches the game's Profile > Composer tab: one panel of score rows, each over the painting
// the score was last exported with, and the game's raised plastic keys.
FocusScope {
    id: root

    // Composer's smallest window is 1050 wide; below 1200 everything steps down a size.
    readonly property bool compact: width < 1200
    readonly property bool hasRecentScores: recentScoresModel.rowCount > 2
    readonly property int sideMargin: compact ? 32 : 52
    readonly property int topMargin: compact ? 14 : 22
    readonly property int sectionGap: compact ? 16 : 24
    readonly property int panelPadding: compact ? 18 : 26
    readonly property int rowInset: compact ? 32 : 44
    readonly property int rowTextSize: compact ? 14 : 16
    readonly property color focusColor: "#afd3ff"
    // Rows stop short of the panel's right padding so the scroll bar has its own lane.
    readonly property int scrollLane: 22
    // Room the list keeps round each row for its focus ring.
    readonly property int ringRoom: 6

    FontLoader { id: interMedium; source: "qrc:/composer/song-details/Inter-Medium.ttf" }
    FontLoader { id: interBlackItalic; source: "qrc:/composer/song-details/Inter-BlackItalic.ttf" }
    FontLoader { id: hybrid; source: "qrc:/composer/song-details/Hybrid-Medium.ttf" }
    ScoresPageModel { id: scoresPageModel }
    RecentScoresModel { id: recentScoresModel }
    Component.onCompleted: recentScoresModel.load()

    NavigationSection {
        id: navSec
        name: "RecentScores"
        enabled: root.enabled && root.visible
        order: 3
        onActiveChanged: function(active) {
            if (active) root.forceActiveFocus()
        }
    }
    NavigationPanel {
        id: actionsNav
        name: "ScoreActions"
        section: navSec
        order: 1
        direction: NavigationPanel.Horizontal
    }

    // Traces a key: a rounded parallelogram leaning 5° about its centre, like the game's keys.
    function tracePlate(ctx, x, y, w, h, radius) {
        const lean = h / 2 * Math.tan(5 * Math.PI / 180)
        const points = [[x + lean, y], [x + w + lean, y], [x + w - lean, y + h], [x - lean, y + h]]
        ctx.beginPath()
        // Begin on the left edge, midway between corners, to give arcTo an incoming tangent.
        ctx.moveTo((points[3][0] + points[0][0]) / 2, (points[3][1] + points[0][1]) / 2)
        for (let i = 0; i < 4; ++i) {
            const corner = points[i]
            const next = points[(i + 1) % 4]
            ctx.arcTo(corner[0], corner[1], next[0], next[1], radius)
        }
        ctx.closePath()
    }

    component ScoreKey: FlatButton {
        id: key

        // Light green with dark ink for the primary key, plain grey for the other.
        property bool primary: false
        readonly property int margin: 14
        readonly property int labelSize: root.compact ? 19 : 23

        implicitHeight: root.compact ? 48 : 60
        margins: root.compact ? 26 : 34
        transformOrigin: Item.Center
        scale: key.mouseArea.containsMouse ? 1.033 : 1
        Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }

        backgroundItem: Canvas {
            id: plate
            readonly property bool lit: key.mouseArea.containsMouse
            readonly property bool ringed: key.navigation.highlight
            anchors.fill: parent
            anchors.margins: -key.margin
            onLitChanged: requestPaint()
            onRingedChanged: requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const m = key.margin
                const w = key.width
                const h = key.height
                const radius = 9

                // The lip under the key, casting its shadow.
                ctx.save()
                ctx.shadowColor = "rgba(0, 0, 0, 0.3)"
                ctx.shadowBlur = key.primary ? 9 : 8
                ctx.shadowOffsetY = 2
                root.tracePlate(ctx, m, m + 2, w, h, radius)
                ctx.fillStyle = key.primary ? "#3f8a55" : "#3c3d40"
                ctx.fill()
                ctx.restore()

                // The face, with a thin light catch along its top edge.
                root.tracePlate(ctx, m, m, w, h, radius)
                ctx.fillStyle = key.primary ? "rgba(255, 255, 255, 0.5)" : "rgba(255, 255, 255, 0.25)"
                ctx.fill()
                ctx.save()
                ctx.clip()
                const face = ctx.createLinearGradient(0, m, 0, m + h)
                if (key.primary) {
                    face.addColorStop(0, plate.lit ? "#aee6b8" : "#9edcaa")
                    face.addColorStop(0.85, plate.lit ? "#7dca91" : "#6fbd84")
                    face.addColorStop(1, plate.lit ? "#7dca91" : "#6fbd84")
                } else {
                    face.addColorStop(0, plate.lit ? "#7b7d82" : "#6d6f73")
                    face.addColorStop(1, plate.lit ? "#64666a" : "#58595d")
                }
                root.tracePlate(ctx, m, m + (key.primary ? 1.5 : 1), w, h, radius)
                ctx.fillStyle = face
                ctx.fill()
                ctx.restore()

                if (plate.ringed) {
                    root.tracePlate(ctx, m - 5.5, m - 5.5, w + 11, h + 11, 13.5)
                    ctx.strokeStyle = root.focusColor
                    ctx.lineWidth = 3
                    ctx.stroke()
                }
            }
        }
        contentItem: Text {
            topPadding: 1
            text: key.text.toUpperCase()
            color: key.primary ? "#13241a" : "#ffffff"
            style: Text.Raised
            styleColor: key.primary ? Qt.rgba(1, 1, 1, 0.25) : Qt.rgba(0, 0, 0, 0.28)
            font.family: interBlackItalic.name
            font.weight: Font.Black
            font.italic: true
            font.pixelSize: key.labelSize
            font.letterSpacing: key.labelSize * 0.01
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "#1a1f27"
    }

    Text {
        id: heading
        visible: root.hasRecentScores
        anchors.top: parent.top
        anchors.topMargin: root.topMargin
        anchors.left: parent.left
        anchors.leftMargin: root.sideMargin + 2
        anchors.right: parent.right
        anchors.rightMargin: root.sideMargin
        text: qsTrc("project", "Recent scores")
        color: "#f1f3f6"
        font.family: interBlackItalic.name
        font.weight: Font.Black
        font.italic: true
        font.pixelSize: root.compact ? 38 : 52
        elide: Text.ElideRight
    }

    // The panel's faint top edge is the lighter fill showing above it.
    Rectangle {
        id: panel
        anchors.top: root.hasRecentScores ? heading.bottom : parent.top
        anchors.topMargin: root.hasRecentScores ? root.sectionGap : root.topMargin
        anchors.left: parent.left
        anchors.leftMargin: root.sideMargin
        anchors.right: parent.right
        anchors.rightMargin: root.sideMargin
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.sideMargin
        radius: 12
        color: "#30353e"

        Rectangle {
            anchors.fill: parent
            anchors.topMargin: 1
            radius: 12
            color: "#272d36"
        }
    }

    Item {
        id: topRow
        visible: root.hasRecentScores
        anchors.top: panel.top
        anchors.topMargin: root.panelPadding
        anchors.left: panel.left
        anchors.leftMargin: root.panelPadding
        anchors.right: panel.right
        anchors.rightMargin: root.panelPadding
        height: Math.max(searchField.height, keys.height)

        SearchField {
            id: searchField
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 300 : 400
            height: root.compact ? 38 : 46
            hint: qsTrc("project", "Search recent scores")
            hintIcon: IconCode.NONE
            clearTextButtonVisible: false
            textSidePadding: height * 0.95
            inputField.color: "#ffffff"
            inputField.placeholderTextColor: "#8a95a3"
            inputField.selectedTextColor: "#ffffff"
            inputField.font.family: interMedium.name
            inputField.font.pixelSize: root.compact ? 15 : 17
            // The recessed well below replaces the stock box and its accent border.
            background.visible: false
            navigation.name: "ScoresSearch"
            navigation.panel: actionsNav
            navigation.column: 1

            Rectangle {
                z: -2
                anchors.fill: parent
                anchors.bottomMargin: -1
                radius: 8
                color: Qt.rgba(1, 1, 1, 0.06)
            }
            Rectangle {
                z: -1
                anchors.fill: parent
                radius: 8
                gradient: Gradient {
                    GradientStop { position: 0; color: "#0b0e12" }
                    GradientStop { position: 0.12; color: "#161b22" }
                    GradientStop { position: 1; color: "#161b22" }
                }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -2
                radius: 10
                color: "transparent"
                border.width: 2
                border.color: root.focusColor
                visible: searchField.inputField.activeFocus
            }
            Canvas {
                id: magnifier
                x: searchField.height * 0.32
                anchors.verticalCenter: parent.verticalCenter
                width: searchField.height * 0.42
                height: width
                onWidthChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const unit = width / 24
                    ctx.strokeStyle = "rgba(255, 255, 255, 0.8)"
                    ctx.lineWidth = 2.6 * unit
                    ctx.lineCap = "round"
                    ctx.beginPath()
                    ctx.arc(10.5 * unit, 10.5 * unit, 6.8 * unit, 0, 2 * Math.PI)
                    ctx.moveTo(15.6 * unit, 15.6 * unit)
                    ctx.lineTo(21 * unit, 21 * unit)
                    ctx.stroke()
                }
            }
        }
    }

    // In the top row beside the search field; alone in the middle of the panel before any score is opened.
    // Placed by x and y: anchors swapped by bindings do not settle when the list arrives after the page.
    Row {
        id: keys
        x: root.hasRecentScores ? topRow.x + topRow.width - width : panel.x + (panel.width - width) / 2
        y: root.hasRecentScores ? topRow.y + (topRow.height - height) / 2 : panel.y + (panel.height - height) / 2
        spacing: root.compact ? 14 : 20

        ScoreKey {
            text: qsTrc("project", "Open…")
            navigation.name: "OpenScore"
            navigation.panel: actionsNav
            navigation.column: 2
            onClicked: scoresPageModel.openOther()
        }
        ScoreKey {
            primary: true
            text: qsTrc("project", "New score")
            navigation.name: "NewScore"
            navigation.panel: actionsNav
            navigation.column: 3
            onClicked: scoresPageModel.createNewScore()
        }
    }

    Rectangle {
        id: rule
        visible: root.hasRecentScores
        height: 1
        color: "#4a525e"
        anchors.top: topRow.bottom
        anchors.topMargin: root.sectionGap
        anchors.left: topRow.left
        anchors.right: topRow.right
    }

    SortFilterProxyModel {
        id: filteredScores
        sourceModel: recentScoresModel
        alwaysExcludeIndices: recentScoresModel.nonScoreItemIndices
        filters: FilterValue {
            roleName: "name"
            roleValue: searchField.searchText
            compareType: CompareType.Contains
        }
    }

    StyledListView {
        id: scores
        visible: root.hasRecentScores
        anchors.top: rule.bottom
        anchors.topMargin: root.sectionGap + 4 - root.ringRoom
        anchors.bottom: panel.bottom
        anchors.bottomMargin: root.panelPadding * 0.6 + 4 - root.ringRoom
        anchors.left: rule.left
        anchors.leftMargin: -root.ringRoom
        anchors.right: rule.right
        topMargin: root.ringRoom
        bottomMargin: root.ringRoom
        leftMargin: root.ringRoom
        spacing: root.compact ? 12 : 16
        model: filteredScores
        navigation.name: "RecentScoresList"
        navigation.section: navSec
        navigation.order: 2
        accessible.name: qsTrc("project", "Recent scores")

        delegate: ListItemBlank {
            id: scoreRow
            required property var score
            required property int index
            readonly property bool lit: scoreRow.mouseArea.containsMouse
            readonly property bool hasCover: card.isLoaded && card.background.toString() !== ""
            readonly property bool plain: card.isLoaded && !scoreRow.hasCover

            width: scores.width - root.ringRoom - root.scrollLane
            height: root.compact ? 84 : 116
            normalColor: "transparent"
            hoverHitColor: "transparent"
            selectedColor: "transparent"
            background.border.width: 0
            focusBorder.drawOutsideParent: true
            focusBorder.padding: 3
            focusBorder.border.width: 3
            focusBorder.border.color: root.focusColor
            focusBorder.radius: 14
            hint: score.path ?? ""
            navigation.panel: scores.navigation
            navigation.row: index
            navigation.accessible.name: score.name ?? ""
            navigation.onActiveChanged: {
                if (navigation.active) scores.positionViewAtIndex(index, ListView.Contain)
            }
            onClicked: Qt.callLater(scoresPageModel.openScore, score.path, score.name)

            ScoreCardLoader {
                id: card
                scorePath: scoreRow.score.path ?? ""
            }

            Item {
                anchors.fill: parent
                layer.enabled: ui.isEffectsAllowed
                layer.effect: RoundedCornersEffect { radius: 9 }

                // Shown until the score's details are read, so a row never flashes the wrong backdrop.
                Rectangle {
                    anchors.fill: parent
                    visible: !card.isLoaded || (scoreRow.hasCover && painting.status !== Image.Ready)
                    color: "#323842"
                }
                // A score that has never been exported has no painting.
                Rectangle {
                    anchors.fill: parent
                    visible: scoreRow.plain
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: "#5d6066" }
                        GradientStop { position: 0.45; color: "#8e9196" }
                        GradientStop { position: 1; color: "#c7c9cc" }
                    }
                }
                Image {
                    id: painting
                    readonly property real coverScale: Math.max(parent.width / Math.max(1, implicitWidth),
                                                                parent.height / Math.max(1, implicitHeight))
                    visible: scoreRow.hasCover && status === Image.Ready
                    source: scoreRow.hasCover ? card.background : ""
                    asynchronous: true
                    // Stored backgrounds are at most 2560 wide. A fixed decode size means resizing the window
                    // never reloads a painting.
                    sourceSize: Qt.size(2560, 2560)
                    width: implicitWidth * coverScale
                    height: implicitHeight * coverScale
                    x: (parent.width - width) / 2
                    y: (parent.height - height) * 0.55
                }
                Rectangle {
                    anchors.fill: parent
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: Qt.rgba(0.04, 0.047, 0.063, scoreRow.plain ? 0.18 : scoreRow.lit ? 0.45 : 0.62) }
                        GradientStop { position: 0.45; color: Qt.rgba(0.04, 0.047, 0.063, scoreRow.plain ? 0.045 : scoreRow.lit ? 0.22 : 0.38) }
                        GradientStop { position: 0.6; color: Qt.rgba(0.04, 0.047, 0.063, scoreRow.plain ? 0 : scoreRow.lit ? 0.16 : 0.31) }
                        GradientStop { position: 1; color: Qt.rgba(0.04, 0.047, 0.063, scoreRow.plain || scoreRow.lit ? 0 : 0.12) }
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: 9
                color: "transparent"
                border.width: scoreRow.lit ? 2.5 : 1
                border.color: scoreRow.lit ? "#ffffff" : Qt.rgba(1, 1, 1, 0.16)
            }

            Column {
                anchors.left: parent.left
                anchors.leftMargin: root.rowInset
                anchors.right: parent.right
                anchors.rightMargin: parent.width * 0.24
                anchors.verticalCenter: parent.verticalCenter
                spacing: root.compact ? 5 : 8
                layer.enabled: ui.isEffectsAllowed
                layer.effect: MultiEffect {
                    shadowEnabled: true
                    shadowColor: Qt.rgba(0, 0, 0, 0.55)
                    shadowVerticalOffset: 1
                    shadowHorizontalOffset: 0
                    blurMax: 8
                    shadowBlur: 0.6
                }

                Text {
                    width: parent.width
                    text: scoreRow.score.name ?? ""
                    color: "#ffffff"
                    font.family: hybrid.name
                    font.weight: Font.Medium
                    font.italic: true
                    font.pixelSize: root.compact ? 24 : 30
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                Text {
                    width: parent.width
                    visible: text !== ""
                    text: card.composer
                    color: "#eef0f2"
                    font.family: interMedium.name
                    font.pixelSize: root.rowTextSize
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
            }
            Text {
                anchors.right: parent.right
                anchors.rightMargin: root.rowInset
                anchors.verticalCenter: parent.verticalCenter
                text: scoreRow.score.timeSinceModified ?? ""
                color: scoreRow.plain ? "#23282f" : "#ffffff"
                font.family: interBlackItalic.name
                font.weight: Font.Black
                font.italic: true
                font.pixelSize: root.rowTextSize
                font.letterSpacing: root.rowTextSize * 0.01
                layer.enabled: ui.isEffectsAllowed && !scoreRow.plain
                layer.effect: MultiEffect {
                    shadowEnabled: true
                    shadowColor: Qt.rgba(0, 0, 0, 0.65)
                    shadowVerticalOffset: 1
                    shadowHorizontalOffset: 0
                    blurMax: 6
                    shadowBlur: 0.6
                }
            }
        }
    }
}
