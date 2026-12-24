// SPDX-License-Identifier: GPL-3.0-only
pragma ComponentBehavior: Bound

import QtQuick
import Muse.Ui
import Muse.UiComponents
import Muse.GraphicalEffects
import MuseScore.AppShell

// The four-step tutorial Composer opens over Home until it is finished or turned off.
StyledDialogView {
    id: root

    readonly property bool compact: welcome.compact
    readonly property int sidePadding: compact ? 38 : 48
    readonly property var steps: [
        {
            title: qsTrc("appshell/welcome", "Welcome to Pianomania Composer"),
            body: qsTrc("appshell/welcome", "Follow this quick tutorial or check out the full guide on our website."),
            art: heroArt
        },
        {
            title: qsTrc("appshell/welcome", "Log in once"),
            body: qsTrc("appshell/welcome", "Open a piano score, then choose File > Log in to Pianomania. Use the same account as the game. Composer remembers your login. Masterworks is required to export."),
            art: logInArt
        },
        {
            title: qsTrc("appshell/welcome", "Export your song"),
            body: qsTrc("appshell/welcome", "Choose File > Export Pianomania file (.piano). Pick a song background, then save your .piano file."),
            art: exportArt
        },
        {
            title: qsTrc("appshell/welcome", "Import into Pianomania"),
            body: qsTrc("appshell/welcome", "Move the .piano file to the device you play on. In Pianomania, choose Import Music… in Profile > Composer. Use the same account, then find your song in Song Selection."),
            art: importArt
        }
    ]
    property int stepIndex: 0
    readonly property var step: steps[stepIndex]
    readonly property bool isLastStep: stepIndex === steps.length - 1

    title: qsTrc("appshell/welcome", "Welcome")
    frameless: true
    background.visible: false

    contentWidth: compact ? 860 : 900
    contentHeight: footer.y + footer.height + (compact ? 16 : 26)

    onNavigationActivateRequested: nextButton.navigation.requestActive()

    WelcomeDialogModel {
        id: welcome
        Component.onCompleted: load()
    }
    ComposerAccountModel { id: account }

    FontLoader { id: inter; source: "qrc:/composer/song-details/Inter-Regular.ttf" }
    FontLoader { id: interSemiBold; source: "qrc:/composer/song-details/Inter-SemiBold.ttf" }
    FontLoader { id: hybrid; source: "qrc:/composer/song-details/Hybrid-Medium.ttf" }

    LaunchCard {
        anchors.fill: parent
        trebleClef: root.compact ? Qt.rect(-60, -291, 282, 737) : Qt.rect(-60, -411, 416, 1089)
        bassClef: root.compact ? Qt.rect(717, 127, 193, 251) : Qt.rect(674, 205, 276, 359)
    }

    Text {
        id: heading
        x: root.sidePadding
        y: root.compact ? 20 : 34
        width: root.contentWidth - 2 * x
        height: root.compact ? 35 : 46
        text: root.step.title
        color: "#f2f4f7"
        font.family: hybrid.name
        font.pixelSize: root.compact ? 30 : 40
        verticalAlignment: Text.AlignVCenter
        fontSizeMode: Text.HorizontalFit
    }

    Text {
        id: body
        anchors.top: heading.bottom
        anchors.topMargin: root.compact ? 10 : 16
        x: root.sidePadding
        width: root.compact ? 610 : 692
        height: Math.max(implicitHeight, root.compact ? 45 : 51)
        text: root.step.body
        color: "#dfe5ee"
        font.family: inter.name
        font.pixelSize: root.compact ? 15 : 17
        lineHeightMode: Text.FixedHeight
        lineHeight: root.compact ? 22.5 : 25.5
        wrapMode: Text.WordWrap
    }

    Rectangle {
        id: artPanel
        anchors.top: body.bottom
        anchors.topMargin: root.compact ? 10 : 16
        x: root.sidePadding
        width: root.contentWidth - 2 * x
        height: root.compact ? 190 : 318
        radius: 10
        color: Qt.rgba(10 / 255, 15 / 255, 26 / 255, 0.72)
        border.width: 1
        border.color: "#29344d"

        Loader {
            anchors.centerIn: parent
            sourceComponent: root.step.art
        }
    }

    Item {
        id: footer
        anchors.top: artPanel.bottom
        anchors.topMargin: root.compact ? 14 : 20
        x: root.sidePadding
        width: root.contentWidth - 2 * x
        height: nextButton.height

        NavigationPanel {
            id: footerPanel
            name: "WelcomeFooter"
            section: root.navigationSection
            direction: NavigationPanel.Horizontal
            order: 1
        }

        FocusScope {
            id: dontShow
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: dontShowLabel.x + dontShowLabel.implicitWidth
            height: 28

            function toggle() {
                welcome.showOnStartup = !welcome.showOnStartup
            }

            NavigationControl {
                id: dontShowNavigation
                name: "DontShowWelcome"
                enabled: dontShow.enabled && dontShow.visible
                panel: footerPanel
                column: 1
                accessible.role: MUAccessible.CheckBox
                accessible.name: dontShowLabel.text
                accessible.checked: !welcome.showOnStartup
                accessible.visualItem: dontShow
                onTriggered: dontShow.toggle()
            }

            Rectangle {
                id: box
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                radius: 4
                color: welcome.showOnStartup ? "transparent" : "#e1e7f5"
                border.width: 1.5
                border.color: !welcome.showOnStartup ? "#e1e7f5" : dontShowArea.containsMouse ? "#a9b5c4" : "#6c7a8f"

                Image {
                    anchors.fill: parent
                    visible: !welcome.showOnStartup
                    source: "qrc:/composer/song-details/check.svg"
                    sourceSize: Qt.size(width, height)
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: -4
                    visible: dontShowNavigation.highlight
                    radius: 8
                    color: "transparent"
                    border.width: 2
                    border.color: "#afd3ff"
                }
            }
            Text {
                id: dontShowLabel
                anchors.verticalCenter: parent.verticalCenter
                x: box.width + 9
                text: qsTrc("appshell/welcome", "Don’t show welcome dialog on startup")
                color: "#a9b5c4"
                font.family: inter.name
                font.pixelSize: 14
            }
            MouseArea {
                id: dontShowArea
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    dontShowNavigation.requestActiveByInteraction()
                    dontShow.toggle()
                }
            }
        }

        Row {
            anchors.right: parent.right
            spacing: 14

            Row {
                anchors.verticalCenter: parent.verticalCenter
                rightPadding: 10
                spacing: 7
                Repeater {
                    model: root.steps.length
                    Rectangle {
                        required property int index
                        width: 9
                        height: 9
                        radius: 4.5
                        color: index === root.stepIndex ? "#e1e7f5" : "#3a4766"
                    }
                }
            }
            LaunchButton {
                visible: root.stepIndex > 0
                isBack: true
                text: qsTrc("global", "Back")
                navigation.panel: footerPanel
                navigation.column: 2
                onClicked: root.stepIndex--
            }
            LaunchButton {
                text: qsTrc("appshell/welcome", "Composer Guide")
                navigation.panel: footerPanel
                navigation.column: 3
                onClicked: api.launcher.openUrl(welcome.guideUrl)
            }
            LaunchButton {
                id: nextButton
                primary: true
                minWidth: 140
                text: root.isLastStep ? qsTrc("global", "Done") : qsTrc("global", "Next")
                navigation.panel: footerPanel
                navigation.column: 4
                accessible.description: root.step.title + ". " + root.step.body
                onClicked: {
                    if (root.isLastStep) {
                        welcome.showOnStartup = false
                        root.accept()
                    } else {
                        root.stepIndex++
                    }
                }
            }
        }
    }

    Component {
        id: heroArt
        Column {
            spacing: root.compact ? 14 : 22

            Image {
                anchors.horizontalCenter: parent.horizontalCenter
                height: root.compact ? 48 : 84
                width: height * 168 / 192
                source: "qrc:/resources/welcome/pianomania-p.png"
                mipmap: true
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTrc("appshell/welcome", "Add your own music to Pianomania!")
                color: "#f1f4f8"
                font.family: hybrid.name
                font.pixelSize: root.compact ? 28 : 38
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 10
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTrc("appshell/welcome", "Powered by")
                    color: "#c3cede"
                    font.family: inter.name
                    font.pixelSize: 16
                }
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 26
                    height: 26
                    source: "../resources/mu_logo.svg"
                    sourceSize: Qt.size(width, height)
                }
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    height: 19
                    width: height * 600 / 92
                    source: "qrc:/resources/welcome/musescore-studio-wordmark.png"
                    mipmap: true
                }
            }
        }
    }

    Component {
        id: logInArt
        Row {
            spacing: 36
            WelcomeFileMenu {
                compact: root.compact
                titles: welcome.menuTitles
                accountTitle: (account.signedIn ? welcome.menuTitles.loggedIn : welcome.menuTitles.logIn) ?? ""
                highlightedTitle: accountTitle
                textFamily: inter.name
                tabFamily: interSemiBold.name
            }
            SlantedPlate {
                anchors.verticalCenter: parent.verticalCenter
                visible: account.signedIn
                width: Math.max(230, chipText.implicitWidth + 44)
                height: chipText.implicitHeight + 20
                radius: 8
                topColor: "#2b3542"
                bottomColor: "#1a222c"
                edgeColor: "#4c5b70"

                Column {
                    id: chipText
                    x: 22
                    y: 10
                    spacing: 2
                    Text {
                        text: qsTrc("appshell", "Logged in as")
                        color: "#a9b5c4"
                        font.family: inter.name
                        font.pixelSize: 12
                    }
                    Text {
                        width: Math.min(implicitWidth, 260)
                        text: account.email
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: "#f1f4f8"
                        font.family: interSemiBold.name
                        font.weight: Font.DemiBold
                        font.pixelSize: 15
                    }
                }
            }
        }
    }

    Component {
        id: exportArt
        Row {
            spacing: 36
            WelcomeFileMenu {
                compact: root.compact
                titles: welcome.menuTitles
                accountTitle: welcome.menuTitles.loggedIn ?? ""
                highlightedTitle: welcome.menuTitles.exportPianomania ?? ""
                textFamily: inter.name
                tabFamily: interSemiBold.name
            }
            Grid {
                anchors.verticalCenter: parent.verticalCenter
                columns: 2
                columnSpacing: root.compact ? 20 : 10
                rowSpacing: root.compact ? 6 : 10
                Repeater {
                    model: welcome.paintings
                    Column {
                        id: painting
                        required property int index
                        required property var modelData
                        width: root.compact ? 84 : 120
                        spacing: root.compact ? 2 : 4

                        Rectangle {
                            width: painting.width
                            height: root.compact ? 47 : 67
                            radius: 4
                            color: painting.index === 0 ? "#4965a6" : "transparent"
                            Image {
                                anchors.fill: parent
                                anchors.margins: 2
                                source: painting.modelData.url
                                sourceSize: Qt.size(width * 2, 0)
                                fillMode: Image.PreserveAspectCrop
                                mipmap: true
                                layer.enabled: ui.isEffectsAllowed
                                layer.effect: RoundedCornersEffect { radius: 2 }
                            }
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: painting.modelData.title
                            color: "#a9b5c4"
                            font.family: inter.name
                            font.pixelSize: root.compact ? 10 : 11
                        }
                    }
                }
            }
        }
    }

    Component {
        id: importArt
        Image {
            height: root.compact ? 172 : 288
            width: height * 1500 / 586
            source: "qrc:/resources/welcome/import-music.png"
            mipmap: true
            layer.enabled: ui.isEffectsAllowed
            layer.effect: RoundedCornersEffect { radius: 6 }
        }
    }
}
