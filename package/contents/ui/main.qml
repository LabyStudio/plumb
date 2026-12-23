// SPDX-License-Identifier: MIT
// Plumb as a Plasma system tray entry. It opens its own Plasma popup instead of the
// tray's shared one, because the tray forces every popup to a fixed minimum size;
// this one is always exactly as big as the matrix.
import QtQuick
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami
import org.kde.ksvg as KSvg
import de.labystudio.plumb.private
import org.kde.plasma.private.volume as PA

PlasmoidItem {
    id: root

    readonly property bool piping: Router.activePipes.length > 0

    readonly property string plumbIconName: piping ? "plumb-tray-active-symbolic" : "plumb-tray-symbolic"
    // Same expression as Plasma's own volume applet (org.kde.plasma.volume).
    readonly property string volumeIconName: PA.PreferredDevice.sink && PA.PreferredDevice.sink.name !== "auto_null"
        ? PA.AudioIcon.forVolume(Math.round(PA.PreferredDevice.sink.volume / PA.PulseAudio.NormalVolume * 100.0), PA.PreferredDevice.sink.muted, "")
        : PA.AudioIcon.forVolume(0, true, "")
    readonly property bool useVolumeIcon: Plasmoid.configuration.iconStyle === "volume"

    Plasmoid.icon: useVolumeIcon ? volumeIconName : plumbIconName
    Plasmoid.status: PlasmaCore.Types.ActiveStatus
    toolTipMainText: Plasmoid.title
    toolTipTextFormat: Text.PlainText // the routes name apps, which name themselves
    toolTipSubText: piping ? Router.activePipes.join("\n") : "Route audio between apps and devices"

    // Freeze the row/column order while the popup is open, so nothing moves under the cursor.
    readonly property bool popupOpen: popup.visible
    onPopupOpenChanged: Router.orderFrozen = popupOpen

    // When the hide was caused by this very click on the icon (focus moved to the
    // panel), the click must not reopen it.
    property double lastHidden: 0
    function togglePopup() {
        if (popup.visible) {
            popup.visible = false
        } else if (Date.now() - lastHidden > 250) {
            popup.visible = true
            popup.requestActivate()
        }
    }

    // Anything that asks Plasma to expand the applet (the tray, a global shortcut)
    // opens Plumb's own popup instead of the tray's.
    onExpandedChanged: if (expanded) {
        expanded = false
        if (!popup.visible) {
            popup.visible = true
            popup.requestActivate()
        }
    }

    Plasmoid.contextualActions: [
        PlasmaCore.Action {
            text: "Show Device Monitors"
            checkable: true
            checked: Router.showMonitors
            onTriggered: checked => Router.showMonitors = checked
        },
        PlasmaCore.Action {
            text: "Forget All Remembered Connections"
            icon.name: "edit-clear-history"
            enabled: Router.ruleCount > 0
            onTriggered: Router.forgetAll()
        }
    ]

    // The tray's "active" look: the theme's active-tab frame behind the icon cell,
    // drawn while the popup is open, like the tray does for its own popups.
    readonly property Item trayCell: {
        let p = root.parent
        while (p && p.inVisibleLayout === undefined) {
            p = p.parent
        }
        return p ?? root
    }
    KSvg.FrameSvgItem {
        parent: root.trayCell
        anchors.fill: parent
        z: -1
        imagePath: "widgets/tabbar"
        prefix: {
            let p
            switch (Plasmoid.location) {
            case PlasmaCore.Types.LeftEdge: p = "west-active-tab"; break
            case PlasmaCore.Types.TopEdge: p = "north-active-tab"; break
            case PlasmaCore.Types.RightEdge: p = "east-active-tab"; break
            default: p = "south-active-tab"
            }
            return hasElementPrefix(p) ? p : "active-tab"
        }
        opacity: root.popupOpen ? 1 : 0
        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.shortDuration
                easing.type: root.popupOpen ? Easing.OutCubic : Easing.InCubic
            }
        }
    }

    // Never shown (the popup below replaces it), but Plasma only creates the tray
    // icon for applets that have a full representation.
    fullRepresentation: Item {}

    compactRepresentation: MouseArea {
        hoverEnabled: true
        onClicked: root.togglePopup()

        readonly property int fit: Math.min(width, height)
        readonly property int iconPx: Plasmoid.configuration.iconSize > 0 ? Math.min(Plasmoid.configuration.iconSize, fit) : fit

        Kirigami.Icon {
            anchors.centerIn: parent
            width: parent.iconPx
            height: parent.iconPx
            source: Plasmoid.icon
            active: parent.containsMouse
        }
    }

    PlasmaCore.PopupPlasmaWindow {
        id: popup

        visualParent: root.trayCell
        popupDirection: switch (Plasmoid.location) {
            case PlasmaCore.Types.TopEdge: return Qt.BottomEdge
            case PlasmaCore.Types.LeftEdge: return Qt.RightEdge
            case PlasmaCore.Types.RightEdge: return Qt.LeftEdge
            default: return Qt.TopEdge
        }
        // As Plasma's own applet popups (CompactApplet.qml): a floating panel keeps its
        // popups a gap away, and follows the panel when it stops floating. Inside the
        // system tray the applet's own hints don't carry the panel's floating state (the
        // tray shows its items' popups itself), so ask the containment too.
        // "floating" is only for applets placed on the desktop.
        margin: ((Plasmoid.containmentDisplayHints | (Plasmoid.containment?.containmentDisplayHints ?? 0))
                 & PlasmaCore.Types.ContainmentPrefersFloatingApplets) ? Kirigami.Units.largeSpacing : 0
        floating: Plasmoid.location === PlasmaCore.Types.Floating
        removeBorderStrategy: floating ? PlasmaCore.PopupPlasmaWindow.AtScreenEdges
                                       : PlasmaCore.PopupPlasmaWindow.AtScreenEdges | PlasmaCore.PopupPlasmaWindow.AtPanelEdges
        hideOnWindowDeactivate: true
        animated: true

        width: content.fitWidth + leftPadding + rightPadding
        height: content.fitHeight + topPadding + bottomPadding

        onVisibleChanged: if (!visible) root.lastHidden = Date.now()
        // Shown above panels like Plasma's own applet popups, not under a bottom taskbar.
        Component.onCompleted: PopupRole.makeAppletPopup(popup)

        mainItem: PopupContent {
            id: content
            onCloseRequested: popup.visible = false
        }
    }
}
