// SPDX-License-Identifier: MIT
#include "popuprole.h"

#include <PlasmaQuick/PlasmaShellWaylandIntegration>

void PopupRole::makeAppletPopup(QWindow *window)
{
    if (window) {
        // A no-op outside Wayland; sent once the window's surface exists.
        PlasmaShellWaylandIntegration::get(window)->setRole(QtWayland::org_kde_plasma_surface::role_appletpopup);
    }
}
