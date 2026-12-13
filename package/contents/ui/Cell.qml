// SPDX-License-Identifier: MIT
// One crossing in the matrix: a corner-arrow toggle (from the row, up into the column).
import QtQuick
import QtQuick.Shapes
import de.labystudio.plumb.private
import org.kde.plasma.components as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: cell

    property string srcKey
    property string dstKey
    property string srcName
    property string dstName
    property bool dimmed: false
    readonly property alias hovered: hover.hovered

    // Router.LinkState: 0 off, 2 on (1, partial, is no longer reported), 3 remembered on (not running), 4 remembered off, 5 n/a
    readonly property int linkState: Router.linkState(srcKey, dstKey, Router.revision)
    readonly property bool remembered: Router.isRemembered(srcKey, dstKey, Router.revision)
    readonly property bool available: linkState !== 5
    readonly property bool connected: linkState === 2 || linkState === 3
    // Audio arrives, but a mute on the way (or at the end) silences it.
    readonly property bool muted: (linkState === 2 || linkState === 1) && Router.isMuted(srcKey, dstKey, Router.revision)
    // Flows only through processing other apps share: can't be turned off alone.
    readonly property bool locked: linkState === 2 && Router.isLocked(srcKey, dstKey, Router.revision)
    readonly property color accent: Kirigami.Theme.highlightColor

    // Dimmed rows fade their colors instead of using item opacity: an opacity layer in
    // the software renderer rounds the shapes differently and they no longer line up.
    readonly property real fade: dimmed ? 0.55 : 1
    // Normal rows keep the theme colors untouched.
    function tint(c, a) { return (a * fade) >= 1 ? c : Qt.alpha(c, a * fade) }

    HoverHandler {
        id: hover
        enabled: cell.available
        cursorShape: cell.locked ? Qt.ArrowCursor : Qt.PointingHandCursor
    }

    TapHandler {
        id: tap
        enabled: cell.available && !cell.locked
        onTapped: Router.toggle(cell.srcKey, cell.dstKey)
    }

    // "Not possible" marker: an app or device into itself.
    Rectangle {
        visible: !cell.available
        width: 2 * Math.round(Kirigami.Units.smallSpacing * 0.75)
        height: width
        x: Math.round((cell.width - width) / 2)
        y: Math.round((cell.height - height) / 2)
        radius: width / 2
        color: cell.tint(Kirigami.Theme.textColor, 0.12)
    }

    // The crossing as a corner arrow: audio comes in from the source row on the left
    // and turns up into the destination column.
    Item {
        id: dot

        visible: cell.available
        width: 2 * Math.round(Kirigami.Units.gridUnit * 0.75)
        height: width
        x: Math.round((cell.width - width) / 2)
        y: Math.round((cell.height - height) / 2)

        readonly property bool on: cell.linkState === 2 || cell.linkState === 1
        // Drawn in one opaque color and faded as a whole (see the layer below), so the
        // shaft and head never double up where they meet.
        // Hovering an off arrow only brightens it in the text color: the accent color
        // stays reserved for connections, so on and off never look alike.
        readonly property color stroke: cell.muted ? Kirigami.Theme.textColor
                                      : on || cell.linkState === 3 ? cell.accent
                                      : Kirigami.Theme.textColor
        readonly property real strength: cell.muted ? 0.55
                                       : on ? 1
                                       : cell.linkState === 3 ? 1
                                       : hover.hovered ? 1
                                       : cell.linkState === 4 ? 0.08 : 0.16
        readonly property real lineWidth: on || cell.linkState === 3 ? 3 : 2

        // Hover / press feedback behind the arrow.
        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            radius: Kirigami.Units.cornerRadius
            color: tap.pressed ? cell.tint(dot.on ? cell.accent : Kirigami.Theme.textColor, 0.2)
                 : hover.hovered ? cell.tint(dot.on ? cell.accent : Kirigami.Theme.textColor, 0.08) : "transparent"
            Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }
        }

        Shape {
            id: arrow
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            opacity: dot.strength * cell.fade
            layer.enabled: opacity < 1
            layer.smooth: true
            Behavior on opacity { NumberAnimation { duration: Kirigami.Units.shortDuration } }

            readonly property real s: dot.width
            readonly property real w: dot.lineWidth
            // Centre lines on the pixel grid for the stroke width, so they stay crisp.
            readonly property real cx: Math.round(s * 0.58) + (w % 2) / 2
            readonly property real cy: Math.round(s * 0.74) + (w % 2) / 2
            readonly property real r: s * 0.12 // a tight bend, not a curve
            readonly property real tipY: s * 0.12
            readonly property real head: s * 0.22

            ShapePath {
                strokeColor: dot.stroke
                Behavior on strokeColor { ColorAnimation { duration: Kirigami.Units.shortDuration } }
                strokeWidth: arrow.w
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                // Partly connected: some channels or some of the app's streams.
                strokeStyle: ShapePath.SolidLine

                startX: arrow.s * 0.08; startY: arrow.cy
                PathLine { x: arrow.cx - arrow.r; y: arrow.cy }
                PathArc { x: arrow.cx; y: arrow.cy - arrow.r; radiusX: arrow.r; radiusY: arrow.r; direction: PathArc.Counterclockwise }
                PathLine { x: arrow.cx; y: arrow.tipY }
            }
            ShapePath {
                strokeColor: dot.stroke
                Behavior on strokeColor { ColorAnimation { duration: Kirigami.Units.shortDuration } }
                strokeWidth: arrow.w
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin

                startX: arrow.cx - arrow.head; startY: arrow.tipY + arrow.head
                PathLine { x: arrow.cx; y: arrow.tipY }
                PathLine { x: arrow.cx + arrow.head; y: arrow.tipY + arrow.head }
            }
        }

        // Audio arrives but is muted on the way: say so next to the arrow.
        Kirigami.Icon {
            visible: cell.muted
            width: Math.round(dot.width * 0.42)
            height: width
            x: dot.width - width + 2
            y: -2
            source: "audio-volume-muted-symbolic"
            isMask: true
            color: cell.tint(Kirigami.Theme.negativeTextColor, 1)
        }
    }

    // Small pin under remembered choices.
    Rectangle {
        visible: cell.remembered && cell.available
        width: 4
        height: 4
        x: dot.x + (dot.width - width) / 2
        y: dot.y + dot.height + 3
        radius: 2
        color: cell.linkState === 4 || cell.linkState === 0 ? cell.tint(Kirigami.Theme.textColor, 0.35) : cell.tint(cell.accent, 1)
    }
}
