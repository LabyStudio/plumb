// SPDX-License-Identifier: MIT
// Knows which process owns which taskbar window, using Plasma's own task manager
// library, so apps get exactly the icon and name the taskbar shows.
#pragma once

#include <QHash>
#include <QSet>
#include <QIcon>
#include <QObject>
#include <QTimer>

namespace TaskManager
{
class WindowTasksModel;
}

struct WindowTask {
    QString appId; // desktop file id, e.g. "vesktop" — stable across restarts
    QString appName; // e.g. "Discord"
    QIcon icon; // the taskbar icon
};

class WindowIndex : public QObject
{
    Q_OBJECT
public:
    explicit WindowIndex(QObject *parent = nullptr);
    ~WindowIndex() override;

    // The window task for a process, or for its nearest ancestor that owns a window
    // (browsers and Electron apps play audio from helper processes).
    const WindowTask *forPid(int pid) const;
    // The window task whose desktop id matches (case-insensitive), e.g. for a stream
    // from a sandbox whose process ids mean nothing on the host.
    const WindowTask *forAppId(const QString &appId) const;
    // True once the window list has arrived (or after a short timeout without one).
    bool isReady() const { return m_ready; }
    // Whether the app (by its lowercase desktop id) has a window open right now.
    bool hasApp(const QString &appIdLower) const { return m_appIds.contains(appIdLower); }
    // One entry per running app (by desktop id), for listing apps before they make sound.
    QList<WindowTask> apps() const;

Q_SIGNALS:
    // Only when something relevant (apps, pids, icons) changed — not on title changes.
    void changed();

private:
    void reindex();
    static int parentPid(int pid);

    TaskManager::WindowTasksModel *m_model = nullptr;
    QHash<int, WindowTask> m_byPid;
    QSet<QString> m_appIds;
    QTimer m_reindexTimer;
    bool m_ready = false;
};
