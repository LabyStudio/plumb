// SPDX-License-Identifier: MIT
// Plumb opens its own popup window (the tray's shared one has a fixed minimum size).
// Plasma's own applet popups tell KWin what they are; without that a window is an
// ordinary one, and panels stay on top of it: a popup over a bottom taskbar ends up
// half under it. This gives Plumb's popup the same applet-popup role.
#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QWindow>

class PopupRole : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using QObject::QObject;
    // Call before the window is first shown.
    Q_INVOKABLE void makeAppletPopup(QWindow *window);
};
