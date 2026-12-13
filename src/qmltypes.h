// SPDX-License-Identifier: MIT
// QML registration for the applet. The router is one object per process: the
// system tray may create the applet more than once (or recreate it), but there
// must only ever be one thing enforcing connections.
#pragma once

#include "router.h"

#include <QJSEngine>
#include <QQmlEngine>

#include <pipewire/pipewire.h>

struct RouterForeign {
    Q_GADGET
    QML_FOREIGN(Router)
    QML_NAMED_ELEMENT(Router)
    QML_SINGLETON

public:
    static Router *create(QQmlEngine *, QJSEngine *)
    {
        static Router *instance = [] {
            pw_init(nullptr, nullptr);
            return new Router;
        }();
        QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
        return instance;
    }
};
