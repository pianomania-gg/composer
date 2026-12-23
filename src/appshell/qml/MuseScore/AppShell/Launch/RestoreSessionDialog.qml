// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick
import Muse.Ui
import Muse.UiComponents

// Asked after a crash that left unsaved scores. "No" deletes those changes, so only a button answers it.
StyledDialogView {
    id: root

    title: heading.text
    frameless: true
    closeOnEscape: false
    background.visible: false

    contentWidth: 540
    contentHeight: content.height + 56

    function answer(restore) {
        root.ret = { errcode: 0, value: restore }
        root.hide()
    }

    onNavigationActivateRequested: yesButton.navigation.requestActive()

    FontLoader { id: inter; source: "qrc:/composer/song-details/Inter-Regular.ttf" }
    FontLoader { id: hybrid; source: "qrc:/composer/song-details/Hybrid-Medium.ttf" }

    LaunchCard {
        anchors.fill: parent
        trebleClef: Qt.rect(-40, -297, 255, 667)
    }

    Column {
        id: content
        x: 38
        y: 30
        width: root.contentWidth - 2 * x
        spacing: 12

        Text {
            id: heading
            width: parent.width
            text: qsTrc("appshell", "The previous session quit unexpectedly.")
            color: "#f2f4f7"
            font.family: hybrid.name
            font.pixelSize: 28
            lineHeightMode: Text.FixedHeight
            lineHeight: 34
            wrapMode: Text.WordWrap
        }
        Text {
            id: question
            width: parent.width
            text: qsTrc("appshell", "Do you want to restore the session?")
            color: "#dfe5ee"
            font.family: inter.name
            font.pixelSize: 17
            lineHeightMode: Text.FixedHeight
            lineHeight: 25.5
            wrapMode: Text.WordWrap
        }
        Row {
            anchors.right: parent.right
            topPadding: 10
            spacing: 14

            NavigationPanel {
                id: buttonsPanel
                name: "RestoreSessionButtons"
                section: root.navigationSection
                direction: NavigationPanel.Horizontal
                order: 1
            }

            LaunchButton {
                text: qsTrc("global", "No")
                navigation.panel: buttonsPanel
                navigation.column: 1
                onClicked: root.answer(false)
            }
            LaunchButton {
                id: yesButton
                primary: true
                text: qsTrc("global", "Yes")
                navigation.panel: buttonsPanel
                navigation.column: 2
                accessible.description: heading.text + " " + question.text
                onClicked: root.answer(true)
            }
        }
    }
}
