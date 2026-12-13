// SPDX-License-Identifier: MIT
// Column header: icon on top, name underneath (two lines max).
import QtQuick
import de.labystudio.plumb.private
import org.kde.plasma.components as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: header

    // Filled straight from the model roles.
    required property string name
    required property string iconName
    required property string subtitle
    required property bool active
    required property bool present
    required property bool isHidden
    property bool highlighted
    property int volume: -1 // percent, -1: none
    property bool volumeMuted
    property bool isDefault
    // An app's recording of other apps (its screen-share audio, or a recorder's app
    // source), as opposed to its mic input: same app icon, so it carries a badge and
    // says what it is (the subtitle) instead of the app name.
    property bool capture
    readonly property bool screenShare: capture && subtitle === "Screen share"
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

    Item {
        id: iconBox
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Kirigami.Units.smallSpacing
        width: Kirigami.Units.iconSizes.medium
        height: width

        Kirigami.Icon {
            anchors.fill: parent
            source: header.iconName.startsWith("/") ? "file://" + header.iconName : (header.iconName || "audio-x-generic")
            fallback: "audio-x-generic"
        }
        DefaultBadge {
            visible: header.isDefault
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: -3
        }
        Rectangle {
            visible: header.capture
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: -3
            width: Kirigami.Units.iconSizes.small + 2
            height: width
            radius: 3
            color: Kirigami.Theme.backgroundColor
            Kirigami.Icon {
                anchors.fill: parent
                anchors.margins: 1
                source: header.screenShare ? "video-display" : "media-record"
            }
        }
        Rectangle {
            visible: header.active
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

    QQC2.Label {
        id: nameLabel
        anchors.top: iconBox.bottom
        anchors.topMargin: Kirigami.Units.smallSpacing
        anchors.horizontalCenter: parent.horizontalCenter
        width: parent.width - Kirigami.Units.smallSpacing
        horizontalAlignment: Text.AlignHCenter
        text: header.capture ? header.subtitle : header.name
        textFormat: Text.PlainText // app and device names come from other programs
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.italic: header.isHidden
        // Accent color, not a bolder weight: that would re-wrap the name and shift it.
        color: header.highlighted ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
        Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        lineHeight: 0.95
    }

    QQC2.Label {
        visible: header.volume >= 0
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        text: header.volumeMuted ? "Muted" : header.volume + "%"
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.features: { "tnum": 1 }
        color: header.volumeMuted || header.volume === 0 ? Kirigami.Theme.negativeTextColor
             : header.volume > 100 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.disabledTextColor
    }

    // Only when the name doesn't fit, or to say it is the default output.
    // Its own tooltip (not the shared attached one) so it can show plain text:
    // the name comes from another program.
    QQC2.ToolTip {
        visible: hover.hovered && !header.capture && (nameLabel.truncated || header.isDefault)
        delay: Kirigami.Units.toolTipDelay
        textFormat: Text.PlainText
        text: header.name + (header.isDefault ? "\nDefault output" : "")
    }
}
