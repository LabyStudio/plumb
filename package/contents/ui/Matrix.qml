// SPDX-License-Identifier: MIT
// Rows: things that make sound (sources). Columns: things that take sound (sinks).
import QtQuick
import de.labystudio.plumb.private
import QtQuick.Layouts
import org.kde.plasma.components as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: matrix

    readonly property int rowHeaderWidth: Kirigami.Units.gridUnit * 12
    readonly property int colWidth: Kirigami.Units.gridUnit * 4 + Kirigami.Units.smallSpacing
    readonly property int rowHeight: Kirigami.Units.gridUnit * 2 + Kirigami.Units.smallSpacing * 2
    readonly property int groupGap: Kirigami.Units.largeSpacing
    // Height of the "APPS / DEVICES" caption line above the column headers; the
    // "DESTINATIONS" axis label sits on the same center line.
    readonly property int captionHeight: Math.round(Kirigami.Units.gridUnit * 1.2)
    readonly property int columnHeaderHeight: Kirigami.Units.gridUnit * 5
    readonly property int sinkApps: Router.sinks.appCount
    readonly property int sinkCount: Router.sinks.count
    readonly property bool splitColumns: sinkApps > 0 && sinkApps < sinkCount

    property int hoverRow: -1
    property int hoverCol: -1

    function colX(i) {
        return rowHeaderWidth + i * colWidth + (splitColumns && i >= sinkApps ? groupGap : 0)
    }

    // At the pointer, given in `item`'s coordinates: Wayland has no global pointer
    // position, so a menu opened without one lands somewhere off to the side.
    function openMenu(item, pos, key, name, hidden, present, sourceSide) {
        endpointMenu.key = key
        endpointMenu.name = name
        endpointMenu.isHidden = hidden
        endpointMenu.present = present
        endpointMenu.sourceSide = sourceSide
        endpointMenu.popup(item, pos.x, pos.y)
    }

    implicitWidth: colX(sinkCount) + Kirigami.Units.smallSpacing
    implicitHeight: content.implicitHeight

    HoverHandler {
        onHoveredChanged: if (!hovered) {
            matrix.hoverRow = -1
            matrix.hoverCol = -1
        }
    }

    // Hover feedback: the hovered arrow lights up (Cell), and so do the names at both
    // ends of it (on a name: the names it is connected to).
    function connected(r, c) {
        const st = Router.linkState(Router.sources.keyAt(r), Router.sinks.keyAt(c), Router.revision)
        return st === 1 || st === 2
    }

    Column {
        id: content
        width: parent.width

        // --------------------------------------------- column group captions
        Item {
            id: captionRow
            width: parent.width
            height: matrix.captionHeight

            // Matrix corner: spans the caption and column-header rows. A hairline
            // diagonal separates the row axis (sources) from the column axis (destinations).
            Item {
                id: corner

                readonly property real inset: Kirigami.Units.largeSpacing
                readonly property real w: width - inset * 2
                readonly property real h: height - inset * 2

                x: 0
                y: 0
                width: matrix.rowHeaderWidth
                height: matrix.captionHeight + matrix.columnHeaderHeight

                Rectangle {
                    x: corner.inset + (corner.w - width) / 2
                    y: corner.inset + corner.h / 2
                    width: Math.sqrt(corner.w * corner.w + corner.h * corner.h)
                    height: 1
                    antialiasing: true
                    color: Qt.alpha(Kirigami.Theme.textColor, 0.10)
                    rotation: Math.atan2(corner.h, corner.w) * 180 / Math.PI
                }

                AxisLabel {
                    // same center line as the column group captions
                    y: Math.round((matrix.captionHeight - height) / 2)
                    anchors.right: parent.right
                    anchors.rightMargin: corner.inset
                    icon: "audio-input-microphone-symbolic"
                    label: "Destinations"
                    arrow: "arrow-right"
                    arrowFirst: false
                }
                AxisLabel {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.bottomMargin: corner.inset - Kirigami.Units.smallSpacing
                    anchors.leftMargin: corner.inset - Kirigami.Units.smallSpacing
                    icon: "audio-speakers-symbolic"
                    label: "Sources"
                    arrow: "arrow-down"
                    arrowFirst: true
                }
            }
            GroupCaption {
                x: matrix.colX(0)
                height: parent.height
                width: (matrix.sinkApps > 0 ? matrix.sinkApps : matrix.sinkCount) * matrix.colWidth
                text: matrix.sinkApps > 0 ? "Apps" : "Devices"
            }
            GroupCaption {
                visible: matrix.splitColumns
                height: parent.height
                x: matrix.colX(matrix.sinkApps)
                width: (matrix.sinkCount - matrix.sinkApps) * matrix.colWidth
                text: "Devices"
            }
        }

        // ---------------------------------------------------- column headers
        Item {
            width: parent.width
            height: matrix.columnHeaderHeight

            Repeater {
                model: Router.sinks
                delegate: ColumnHeader {
                    required property int index
                    required property string key

                    x: matrix.colX(index)
                    width: matrix.colWidth
                    height: parent.height
                    capture: key.endsWith("#capture")
                    volume: Router.volume(key, false, Router.levels + Router.revision)
                    volumeMuted: Router.volumeMuted(key, false, Router.levels + Router.revision)
                    isDefault: Router.isDefault(key, false, Router.levels + Router.revision)
                    onVolumeRequested: volumePopup.openFor(this, key, name, false, true)
                    onVolumeStepped: steps => matrix.stepVolume(key, false, steps)
                    highlighted: matrix.hoverCol === index
                                 || (matrix.hoverCol < 0 && matrix.hoverRow >= 0 && matrix.connected(matrix.hoverRow, index) && Router.revision >= 0)
                    onHoveredChanged: if (hovered) {
                        matrix.hoverCol = index
                        matrix.hoverRow = -1
                    }
                    onMenuRequested: pos => matrix.openMenu(this, pos, key, name, isHidden, present, false)
                }
            }
        }

        // ------------------------------------------------------------- rows
        Repeater {
            model: Router.sources

            delegate: Column {
                id: rowDelegate

                readonly property int groupCaptionHeight: Math.round(Kirigami.Units.gridUnit * 1.6)

                required property int index
                required property string key
                required property string name
                required property string iconName
                required property string subtitle
                required property bool isApp
                required property bool active
                required property bool present
                required property bool isHidden
                required property bool firstOfGroup

                width: content.width

                Item {
                    visible: rowDelegate.firstOfGroup
                    width: parent.width
                    height: rowDelegate.groupCaptionHeight

                    GroupCaption {
                        x: Kirigami.Units.smallSpacing
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: Kirigami.Units.smallSpacing / 2
                        width: parent.width - Kirigami.Units.smallSpacing * 2
                        text: rowDelegate.isApp ? "Apps" : "Devices"
                    }
                }

                Item {
                    width: parent.width
                    height: matrix.rowHeight

                    EndpointHeader {
                        width: matrix.rowHeaderWidth
                        height: parent.height
                        name: rowDelegate.name
                        iconName: rowDelegate.iconName
                        subtitle: rowDelegate.subtitle
                        active: rowDelegate.active
                        present: rowDelegate.present
                        isHidden: rowDelegate.isHidden
                        volume: Router.volume(rowDelegate.key, true, Router.levels + Router.revision)
                        volumeMuted: Router.volumeMuted(rowDelegate.key, true, Router.levels + Router.revision)
                        isDefault: Router.isDefault(rowDelegate.key, true, Router.levels + Router.revision)
                        onVolumeRequested: volumePopup.openFor(this, rowDelegate.key, rowDelegate.name, true, false)
                        onVolumeStepped: steps => matrix.stepVolume(rowDelegate.key, true, steps)
                        highlighted: matrix.hoverRow === rowDelegate.index
                                     || (matrix.hoverRow < 0 && matrix.hoverCol >= 0 && matrix.connected(rowDelegate.index, matrix.hoverCol) && Router.revision >= 0)
                        onHoveredChanged: if (hovered) {
                            matrix.hoverRow = rowDelegate.index
                            matrix.hoverCol = -1
                        }
                        onMenuRequested: pos => matrix.openMenu(this, pos, rowDelegate.key, rowDelegate.name, rowDelegate.isHidden, rowDelegate.present, true)
                    }

                    Repeater {
                        model: Router.sinks
                        delegate: Cell {
                            required property int index
                            required property string key
                            required property string name

                            x: matrix.colX(index)
                            width: matrix.colWidth
                            height: matrix.rowHeight
                            srcKey: rowDelegate.key
                            dstKey: key
                            srcName: rowDelegate.name
                            dstName: name
                            dimmed: rowDelegate.isHidden
                            onHoveredChanged: if (hovered) {
                                matrix.hoverRow = rowDelegate.index
                                matrix.hoverCol = index
                            }
                        }
                    }
                }
            }
        }
    }

    // Divider between the app columns and the device columns, matching the
    // horizontal caption lines that divide the rows.
    Rectangle {
        visible: matrix.splitColumns
        x: Math.round(matrix.colX(matrix.sinkApps) - matrix.groupGap / 2)
        y: matrix.captionHeight
        width: 1
        height: Math.round(matrix.height) - y
        antialiasing: false
        color: Qt.alpha(Kirigami.Theme.textColor, 0.10)
    }

    // Mouse wheel over a header: 5% per notch, stopping once at 100% on the way past it.
    function stepVolume(key, sourceSide, steps) {
        const cur = Router.volume(key, sourceSide)
        if (cur < 0)
            return
        let next = Math.max(0, Math.min(150, Math.round((cur + steps * 5) / 5) * 5))
        if ((cur < 100 && next > 100) || (cur > 100 && next < 100))
            next = 100
        if (Router.volumeMuted(key, sourceSide) && steps > 0)
            Router.setVolumeMuted(key, sourceSide, false)
        if (next !== cur)
            Router.setVolume(key, sourceSide, next)
    }

    VolumePopup {
        id: volumePopup
    }

    PopupMenu {
        id: endpointMenu

        property string key
        property string name
        property bool isHidden
        property bool present
        property bool sourceSide

        QQC2.MenuItem {
            readonly property bool can: Router.canBeDefault(endpointMenu.key, endpointMenu.sourceSide, Router.levels + Router.revision)
            readonly property bool isDefault: Router.isDefault(endpointMenu.key, endpointMenu.sourceSide, Router.levels + Router.revision)
            visible: can
            height: visible ? implicitHeight : 0
            text: endpointMenu.sourceSide ? "Default Input" : "Default Output"
            icon.name: "checkmark"
            checkable: true
            checked: isDefault
            enabled: !isDefault
            onTriggered: Router.makeDefault(endpointMenu.key, endpointMenu.sourceSide)
        }
        QQC2.MenuItem {
            // Menu items render rich text with mnemonics: keep a name from another
            // program from becoming markup (< >) or a shortcut (&).
            readonly property string safeName: endpointMenu.name.replace(/</g, "‹").replace(/>/g, "›").replace(/&/g, "&&")
            text: endpointMenu.isHidden ? "Show “%1”".arg(safeName) : "Hide “%1”".arg(safeName)
            icon.name: endpointMenu.isHidden ? "view-visible" : "view-hidden"
            onTriggered: Router.setHidden(endpointMenu.key, !endpointMenu.isHidden)
        }
        QQC2.MenuItem {
            text: "Forget Remembered Connections"
            icon.name: "edit-clear-history"
            enabled: Router.hasRules(endpointMenu.key, Router.revision)
            onTriggered: Router.forget(endpointMenu.key)
        }
    }

    // An axis of the matrix: a mic (destinations, along the top) or a speaker
    // (sources, down the side), with the direction it runs in.
    component AxisLabel: Row {
        property alias icon: axisIcon.source
        property string label // for screen readers
        property alias arrow: axisArrow.source
        property bool arrowFirst

        spacing: Kirigami.Units.smallSpacing
        layoutDirection: arrowFirst ? Qt.LeftToRight : Qt.RightToLeft
        Accessible.name: label

        Kirigami.Icon {
            id: axisArrow
            anchors.verticalCenter: parent.verticalCenter
            width: Kirigami.Units.iconSizes.small * 0.75
            height: width
            isMask: true
            color: Kirigami.Theme.disabledTextColor
        }
        Kirigami.Icon {
            id: axisIcon
            anchors.verticalCenter: parent.verticalCenter
            width: Kirigami.Units.iconSizes.small
            height: width
            isMask: true
            color: Kirigami.Theme.disabledTextColor
        }
    }

    component GroupCaption: RowLayout {
        property alias text: caption.text
        height: Kirigami.Units.gridUnit
        spacing: Kirigami.Units.smallSpacing

        QQC2.Label {
            id: caption
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            font.weight: Font.DemiBold
            font.capitalization: Font.AllUppercase
            font.letterSpacing: 0.6
            color: Kirigami.Theme.disabledTextColor
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.rightMargin: Kirigami.Units.smallSpacing
            implicitHeight: 1
            color: Qt.alpha(Kirigami.Theme.textColor, 0.10)
        }
    }
}
