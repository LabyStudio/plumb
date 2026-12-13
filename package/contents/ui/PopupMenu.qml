// SPDX-License-Identifier: MIT
// Plasma-styled menu, drawn inside the applet popup: as a separate popup window
// Plasma places it on Wayland, often away from the pointer.
import QtQuick
import org.kde.plasma.components as PlasmaComponents3

PlasmaComponents3.Menu {
    popupType: PlasmaComponents3.Popup.Item
}
