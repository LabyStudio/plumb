// SPDX-License-Identifier: MIT
// Turns PipeWire node/client properties into something a human recognises:
// a stable identity key, a pretty name and an icon.
#pragma once

#include "pwgraph.h"
#include "windowindex.h"

#include <QHash>
#include <QString>

struct Identity {
    QString key; // stable across restarts, used for remembered connections
    QString name;
    QString icon; // theme icon name or absolute file path
    bool app = false; // application stream (vs. hardware / virtual device)
    QString owner; // app that created this virtual device, if any
};

class AppInfo
{
public:
    // sinkSide: the node is being looked at as something that receives audio.
    Identity identify(const PwNode &node, const PwClient *client, bool sinkSide) const;
    Identity identifyRaw(const PwNode &node, const PwClient *client, bool sinkSide) const;

    static QString prop(const PwNode &node, const PwClient *client, const char *key);
    void setWindowIndex(const WindowIndex *windows) { m_windows = windows; }

private:
    struct DesktopApp {
        QString name;
        QString icon;
    };
    const DesktopApp *findDesktopApp(const QStringList &candidates) const;
    void ensureIndex() const;
public:
    QString taskIcon(const WindowTask &task, const QString &key) const;
    static QString cleanAppName(QString name);
    static QString prettifyNodeName(const QString &nodeName);
private:

    mutable bool m_indexed = false;
    mutable QHash<QString, DesktopApp> m_byKey; // lowercase exec basename / desktop id / wm class / name
    mutable QHash<QString, qint64> m_savedIcons; // cached icon file -> QIcon::cacheKey written
    const WindowIndex *m_windows = nullptr;
};
