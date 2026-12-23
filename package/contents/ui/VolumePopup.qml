// SPDX-License-Identifier: MIT
// Volume of one app or device: drops down under a column header (vertical slider)
// or out to the right of a row header (horizontal slider).
import QtQuick
import QtQuick.Layouts
import de.labystudio.plumb.private
import org.kde.plasma.components as PlasmaComponents3
import org.kde.kirigami as Kirigami
import org.kde.plasma.private.volume as PA
import org.kde.plasma.extras as PlasmaExtras
import org.kde.plasma.plasmoid

PlasmaComponents3.Popup {
    id: popup

    property string key
    property string name
    property bool sourceSide
    property bool vertical
    // Slider direction: top headers default to vertical, left headers to horizontal; both can be flipped in settings.
    readonly property bool sliderVertical: vertical ? !Plasmoid.configuration.topSlidersHorizontal : Plasmoid.configuration.leftSlidersVertical

    readonly property int volume: key ? Router.volume(key, sourceSide, Router.levels + Router.revision) : -1
    readonly property bool muted: key ? Router.volumeMuted(key, sourceSide, Router.levels + Router.revision) : false

    function apply(v) {
        Router.setVolume(key, sourceSide, v)
        if (muted && v > 0)
            Router.setVolumeMuted(key, sourceSide, false)
    }
    function reset() {
        apply(100)
        Router.setVolumeMuted(key, sourceSide, false)
    }

    // Opens next to `item`: under it for a column, to its right for a row.
    // Clicking the same header again closes it. The press already closed it (it is
    // outside the popup) before the click arrives, so remember what is closing.
    property string closedKey
    property double closedAt
    onAboutToHide: {
        closedKey = key + (sourceSide ? "|src" : "|dst")
        closedAt = Date.now()
    }

    function openFor(item, k, n, srcSide, vert) {
        const id = k + (srcSide ? "|src" : "|dst")
        if (opened && id === key + (sourceSide ? "|src" : "|dst")) {
            close()
            return
        }
        if (id === closedKey && Date.now() - closedAt < 400) {
            closedKey = ""
            return
        }
        key = k
        name = n
        sourceSide = srcSide
        vertical = vert
        parent = item
        x = Qt.binding(() => popup.vertical ? Math.round((item.width - popup.width) / 2) : item.width)
        y = Qt.binding(() => popup.vertical ? item.height : Math.round((item.height - popup.height) / 2))
        open()
    }

    // Drawn inside the applet popup: a separate popup window is placed by Plasma on
    // Wayland, and lands over the header instead of next to it.
    popupType: PlasmaComponents3.Popup.Item
    margins: Kirigami.Units.smallSpacing // kept inside the applet popup
    padding: Kirigami.Units.smallSpacing * 2
    closePolicy: PlasmaComponents3.Popup.CloseOnEscape | PlasmaComponents3.Popup.CloseOnPressOutside

    // Device keys are "dev:<node.name>"; node.name is the PulseAudio device name.
    readonly property string deviceName: key.startsWith("dev:") ? key.slice(4) : ""

    PA.SourceModel { id: paSources }
    PA.SinkModel { id: paSinks }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Loader {
            id: loader
            Layout.alignment: Qt.AlignHCenter
            sourceComponent: popup.sliderVertical ? columnLayout : rowLayout
            // Right-click anywhere on it (the slider is thin) resets to 100 %.
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: popup.reset()
            }
        }

        // Port selector, like Plasma's volume applet (e.g. Internal vs Headset Microphone).
        Repeater {
            model: popup.deviceName ? (popup.sourceSide ? paSources : paSinks) : null
            delegate: ColumnLayout {
                id: portBox
                readonly property var device: model.PulseObject
                readonly property var ports: model.Ports || []
                readonly property int activePort: model.ActivePortIndex
                visible: model.Name === popup.deviceName && ports.length > 1
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Separator { Layout.fillWidth: true }

                // Button showing the active port; opens a native menu with ticks, like Plasma's
                // volume applet. A menu is its own window, so it never gets squeezed by this popup.
                PlasmaComponents3.ToolButton {
                    id: portButton
                    Layout.fillWidth: true
                    icon.name: "arrow-down"
                    text: portBox.ports[portBox.activePort] ? portBox.ports[portBox.activePort].description : ""
                    onClicked: {
                        portMenu.visualParent = portButton
                        portMenu.openRelative()
                    }
                }

                PlasmaExtras.Menu {
                    id: portMenu
                    placement: PlasmaExtras.Menu.BottomPosedLeftAlignedPopup
                }
                Instantiator {
                    model: portBox.ports
                    delegate: PlasmaExtras.MenuItem {
                        required property var modelData
                        required property int index
                        // 2 = PulseAudioQt::Port::Unavailable; keep the active one visible regardless.
                        visible: modelData.availability !== 2 || index === portBox.activePort
                        text: modelData.description
                        checkable: true
                        checked: index === portBox.activePort
                        onClicked: portBox.device.activePortIndex = index
                    }
                    onObjectAdded: (index, object) => portMenu.addMenuItem(object)
                    onObjectRemoved: (index, object) => portMenu.removeMenuItem(object)
                }
            }
        }
    }
    // Sized by what is shown, not by the frame's own minimum.
    width: contentItem.implicitWidth + leftPadding + rightPadding
    height: contentItem.implicitHeight + topPadding + bottomPadding

    Component {
        id: columnLayout
        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            Percent { Layout.alignment: Qt.AlignHCenter }
            VolumeSlider {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: Kirigami.Units.gridUnit * 8
                Layout.preferredWidth: Kirigami.Units.gridUnit * 1.5
                Layout.maximumWidth: Kirigami.Units.gridUnit * 1.5
                orientation: Qt.Vertical
            }
            MuteButton { Layout.alignment: Qt.AlignHCenter }
        }
    }
    Component {
        id: rowLayout
        RowLayout {
            spacing: Kirigami.Units.smallSpacing
            MuteButton {}
            VolumeSlider {
                Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                orientation: Qt.Horizontal
            }
            Percent {}
        }
    }

    component Percent: PlasmaComponents3.Label {
        Layout.minimumWidth: percentMetrics.width
        horizontalAlignment: Text.AlignHCenter
        text: popup.muted ? "Muted" : popup.volume + "%"
        color: popup.muted || popup.volume === 0 ? Kirigami.Theme.negativeTextColor
             : popup.volume > 100 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
        font.features: { "tnum": 1 }
        TextMetrics { id: percentMetrics; text: "Muted" }
    }

    component VolumeSlider: PlasmaComponents3.Slider {
        id: slider
        from: 0
        to: 150
        stepSize: 1
        value: Math.max(0, popup.volume)
        // Past 100 % the signal is amplified and may distort.
        Rectangle {
            readonly property real at: 100 / 150
            width: (slider.orientation === Qt.Vertical) ? Kirigami.Units.smallSpacing * 2 : 1
            height: (slider.orientation === Qt.Vertical) ? 1 : Kirigami.Units.smallSpacing * 2
            x: (slider.orientation === Qt.Vertical) ? (slider.width - width) / 2 : slider.leftPadding + slider.availableWidth * at
            y: (slider.orientation === Qt.Vertical) ? slider.topPadding + slider.availableHeight * (1 - at) : (slider.height - height) / 2
            color: Kirigami.Theme.disabledTextColor
            z: -1
        }
        onMoved: {
            // Snaps to 100 % near it, so the handle stops there on the way past.
            const v = Math.abs(value - 100) <= 5 ? 100 : Math.round(value)
            if (v !== value)
                value = v
            popup.apply(v)
        }
        // Dragging replaces the binding; follow PipeWire again once released.
        onPressedChanged: if (!pressed) value = Qt.binding(() => Math.max(0, popup.volume))

    }

    component MuteButton: PlasmaComponents3.ToolButton {
        icon.name: popup.muted ? "audio-volume-muted" : "audio-volume-high"
        checkable: true
        checked: popup.muted
        display: PlasmaComponents3.AbstractButton.IconOnly
        text: popup.muted ? "Unmute" : "Mute"
        PlasmaComponents3.ToolTip.text: text
        PlasmaComponents3.ToolTip.visible: hovered
        onClicked: Router.setVolumeMuted(popup.key, popup.sourceSide, !popup.muted)
    }
}
