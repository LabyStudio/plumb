// SPDX-License-Identifier: MIT
// Row header: icon + name (+ what it's playing).
import QtQuick
import de.labystudio.plumb.private
import QtQuick.Layouts
import org.kde.plasma.components as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: header

    property string name
    property string iconName
    property string subtitle
    property bool active
    property bool present: true
    property bool isHidden
    property bool highlighted // an end of the route under the pointer
    property int volume: -1 // percent, -1: none
    property bool volumeMuted
    property bool isDefault
    readonly property alias hovered: hover.hovered

    signal menuRequested(point pos)
    signal volumeRequested()
    signal volumeStepped(int steps)

    opacity: isHidden ? 0.45 : 1

    HoverHandler { id: hover }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => header.menuRequested(eventPoint.position)
    }
    TapHandler {
        id: leftTap
        acceptedButtons: Qt.LeftButton
        onTapped: if (header.volume >= 0) header.volumeRequested()
        onLongPressed: header.menuRequested(leftTap.point.position)
    }
    // Scrolling over the header steps the volume, like Plasma's own volume applet.
    WheelHandler {
        enabled: header.volume >= 0
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        property real acc: 0
        onWheel: event => {
            // One notch is 120; a touchpad sends smaller deltas, so add them up.
            acc += event.angleDelta.y !== 0 ? event.angleDelta.y : -event.angleDelta.x
            const steps = Math.trunc(acc / 120)
            if (steps !== 0) {
                acc -= steps * 120
                header.volumeStepped(steps)
            }
        }
    }
    HoverHandler {
        cursorShape: header.volume >= 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Kirigami.Units.smallSpacing * 2
        anchors.rightMargin: Kirigami.Units.smallSpacing
        spacing: Kirigami.Units.smallSpacing * 2

        AppIcon {
            Layout.preferredWidth: Kirigami.Units.iconSizes.medium
            Layout.preferredHeight: Kirigami.Units.iconSizes.medium
            iconName: header.iconName
            active: header.active
            isDefault: header.isDefault
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            QQC2.Label {
                Layout.fillWidth: true
                text: header.name
                textFormat: Text.PlainText // app and device names come from other programs
                elide: Text.ElideRight
                font.italic: header.isHidden
                color: header.highlighted ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
            }
            QQC2.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: header.subtitle
                textFormat: Text.PlainText // app and device names come from other programs
                elide: Text.ElideRight
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }
        }

        QQC2.Label {
            visible: header.volume >= 0
            text: header.volumeMuted ? "Muted" : header.volume + "%"
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            font.features: { "tnum": 1 }
            color: header.volumeMuted || header.volume === 0 ? Kirigami.Theme.negativeTextColor
                 : header.volume > 100 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.disabledTextColor
        }
    }

    // Its own tooltip (not the shared attached one) so it can show plain text:
    // names come from other programs.
    QQC2.ToolTip {
        visible: hover.hovered && (header.name.length > 22 || header.isDefault)
        delay: Kirigami.Units.toolTipDelay
        textFormat: Text.PlainText
        text: (header.subtitle ? header.name + "\n" + header.subtitle : header.name) + (header.isDefault ? "\nDefault input" : "")
    }

    component AppIcon: Item {
        property string iconName
        property bool active
        property bool isDefault

        Kirigami.Icon {
            anchors.fill: parent
            source: parent.iconName.startsWith("/") ? "file://" + parent.iconName : (parent.iconName || "audio-x-generic")
            fallback: "audio-x-generic"
        }
        DefaultBadge {
            visible: parent.isDefault
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: -3
        }
        // "Something is flowing right now" indicator.
        Rectangle {
            visible: parent.active
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: -2
            width: 9
            height: 9
            radius: 4.5
            color: Kirigami.Theme.positiveTextColor
            border.width: 1.5
            border.color: Kirigami.Theme.backgroundColor
        }
    }
}
