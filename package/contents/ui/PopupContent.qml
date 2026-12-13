// SPDX-License-Identifier: MIT
// The popup's content: header with options, then the routing matrix at its full size.
import QtQuick
import QtQuick.Layouts
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.plasmoid
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami
import de.labystudio.plumb.private

PlasmaExtras.Representation {
    id: full

    signal closeRequested()

    readonly property bool empty: Router.sources.count === 0 || Router.sinks.count === 0
    readonly property bool showMatrix: Router.connected && !empty

    // No scrolling: the popup always takes exactly the size of the whole matrix.
    readonly property real fitWidth: Math.max(header.implicitWidth,
                                                  showMatrix ? matrix.implicitWidth + Kirigami.Units.largeSpacing * 2
                                                             : Kirigami.Units.gridUnit * 22)
    readonly property real fitHeight: header.implicitHeight
                                          + (showMatrix ? matrix.implicitHeight : Kirigami.Units.gridUnit * 10)
                                          + Kirigami.Units.largeSpacing * 2

    collapseMarginsHint: true
    Layout.minimumWidth: fitWidth
    Layout.preferredWidth: fitWidth
    Layout.maximumWidth: fitWidth
    Layout.minimumHeight: fitHeight
    Layout.preferredHeight: fitHeight
    Layout.maximumHeight: fitHeight

    Keys.onEscapePressed: full.closeRequested()

    header: PlasmaExtras.PlasmoidHeading {
        id: header

        RowLayout {
            anchors.fill: parent
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Heading {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.smallSpacing
                level: 1
                text: Plasmoid.title
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }

            PlasmaComponents3.ToolButton {
                visible: Router.hiddenCount > 0 || Router.showHidden
                icon.name: Router.showHidden ? "view-visible" : "view-hidden"
                checkable: true
                checked: Router.showHidden
                onToggled: Router.showHidden = checked
                text: Router.showHidden ? "Hide extras" : Router.hiddenCount + " hidden"
                display: PlasmaComponents3.AbstractButton.TextBesideIcon
                PlasmaComponents3.ToolTip.text: Router.showHidden ? "Hide system streams and things you hid"
                                                                  : "Show system streams and things you hid"
                PlasmaComponents3.ToolTip.visible: hovered
                PlasmaComponents3.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            PlasmaComponents3.ToolButton {
                id: menuButton
                icon.name: "application-menu"
                checkable: true
                checked: mainMenu.status === PlasmaExtras.Menu.Open
                onClicked: mainMenu.openRelative()
                PlasmaComponents3.ToolTip.text: "Options"
                PlasmaComponents3.ToolTip.visible: hovered && !checked
                PlasmaComponents3.ToolTip.delay: Kirigami.Units.toolTipDelay

                PlasmaExtras.Menu {
                    id: mainMenu
                    visualParent: menuButton
                    placement: PlasmaExtras.Menu.BottomPosedRightAlignedPopup

                    PlasmaExtras.MenuItem {
                        text: "Show Device Monitors"
                        checkable: true
                        checked: Router.showMonitors
                        onClicked: Router.showMonitors = !Router.showMonitors
                    }
                    PlasmaExtras.MenuItem {
                        separator: true
                    }
                    PlasmaExtras.MenuItem {
                        text: "Forget All Remembered Connections"
                        icon: "edit-clear-history"
                        enabled: Router.ruleCount > 0
                        onClicked: Router.forgetAll()
                    }
                }
            }
        }
    }

    PlasmaExtras.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.gridUnit * 4
        visible: !full.showMatrix
        iconName: !Router.connected ? "dialog-warning" : "audio-volume-muted"
        text: !Router.connected ? "Can't reach PipeWire" : "Nothing to route yet"
        explanation: !Router.connected ? "Plumb reconnects automatically as soon as the audio server is back."
                                       : "Start an app that plays or records audio and it shows up here."
    }

    Matrix {
        id: matrix
        x: Kirigami.Units.largeSpacing
        y: Kirigami.Units.largeSpacing
        width: implicitWidth
        height: implicitHeight
        visible: full.showMatrix
    }
}
