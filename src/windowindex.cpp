// SPDX-License-Identifier: MIT
#include "windowindex.h"

#include <taskmanager/abstracttasksmodel.h>
#include <taskmanager/windowtasksmodel.h>

#include <QCoreApplication>
#include <QFile>

using TaskManager::AbstractTasksModel;

WindowIndex::WindowIndex(QObject *parent)
    : QObject(parent)
    , m_model(new TaskManager::WindowTasksModel(this))
{
    m_reindexTimer.setSingleShot(true);
    m_reindexTimer.setInterval(100);
    connect(&m_reindexTimer, &QTimer::timeout, this, &WindowIndex::reindex);

    auto schedule = [this] {
        m_reindexTimer.start();
    };
    connect(m_model, &QAbstractItemModel::rowsInserted, this, schedule);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, schedule);
    connect(m_model, &QAbstractItemModel::modelReset, this, schedule);
    connect(m_model, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
        // Window titles change constantly; only identity and icon matter here.
        static const QList<int> relevant = {Qt::DecorationRole, AbstractTasksModel::AppId, AbstractTasksModel::AppName, AbstractTasksModel::AppPid, AbstractTasksModel::SkipTaskbar};
        if (roles.isEmpty() || std::any_of(roles.cbegin(), roles.cend(), [](int r) {
                return relevant.contains(r);
            })) {
            m_reindexTimer.start();
        }
    });
    reindex();
    // The compositor sends the window list asynchronously; don't wait forever if
    // there are no windows (or no Plasma at all).
    QTimer::singleShot(1000, this, [this] {
        if (!m_ready) {
            m_ready = true;
            Q_EMIT changed();
        }
    });
}

WindowIndex::~WindowIndex() = default;

void WindowIndex::reindex()
{
    QHash<int, WindowTask> byPid;
    QHash<int, QString> titles;
    static const int ownPid = int(QCoreApplication::applicationPid());
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex idx = m_model->index(row, 0);
        const int pid = idx.data(AbstractTasksModel::AppPid).toInt();
        if (pid <= 0 || byPid.contains(pid)) {
            continue;
        }
        // Only what the taskbar shows: not Plasma's own popups/panels (that includes
        // this very popup, which runs inside plasmashell), docks or other helpers.
        if (pid == ownPid || idx.data(AbstractTasksModel::SkipTaskbar).toBool()) {
            continue;
        }
        WindowTask t;
        t.appId = idx.data(AbstractTasksModel::AppId).toString();
        t.appName = idx.data(AbstractTasksModel::AppName).toString();
        t.icon = idx.data(Qt::DecorationRole).value<QIcon>();
        t.id = t.appId.toLower();
        titles.insert(pid, idx.data(Qt::DisplayRole).toString());
        byPid.insert(pid, t);
    }

    // A window whose process was started by another process with a window of the same
    // app id, but runs a different program, is an app of its own: Plasma files a game
    // under the launcher that started it, yet the two play and record separately.
    // Several windows of one process, or several processes of one program (helpers,
    // instances), stay one app.
    for (auto it = byPid.begin(); it != byPid.end(); ++it) {
        if (it->appId.isEmpty()) {
            continue;
        }
        int ancestor = parentPid(it.key());
        for (int depth = 0; ancestor > 1 && depth < 4; ++depth, ancestor = parentPid(ancestor)) {
            const auto parent = byPid.constFind(ancestor);
            if (parent == byPid.cend() || parent->appId.compare(it->appId, Qt::CaseInsensitive) != 0) {
                continue;
            }
            const QString program = programName(it.key());
            if (program.isEmpty() || program == programName(ancestor)) {
                break;
            }
            it->split = true;
            it->id = it->appId.toLower() + QLatin1Char('/') + program.toLower();
            // Named after its window ("Minecraft 26.3 | Laby Client" -> "Minecraft 26.3"),
            // since the shared desktop file names the parent.
            QString title = titles.value(it.key()).trimmed();
            for (const QString &sep : {QStringLiteral(" | "), QStringLiteral(" — "), QStringLiteral(" – "), QStringLiteral(" - ")}) {
                if (const int cut = title.indexOf(sep); cut > 0) {
                    title.truncate(cut);
                }
            }
            it->appName = !title.isEmpty() ? title : program;
            break;
        }
    }

    bool same = byPid.size() == m_byPid.size();
    for (auto it = byPid.cbegin(); same && it != byPid.cend(); ++it) {
        const auto old = m_byPid.constFind(it.key());
        same = old != m_byPid.cend() && old->appId == it->appId && old->id == it->id && old->appName == it->appName && old->icon.cacheKey() == it->icon.cacheKey();
    }
    const bool becameReady = !m_ready && !byPid.isEmpty();
    if (same && !becameReady) {
        return;
    }
    m_ready = m_ready || becameReady;
    m_byPid = std::move(byPid);
    m_appIds.clear();
    for (const WindowTask &t : std::as_const(m_byPid)) {
        m_appIds.insert(t.id);
    }
    Q_EMIT changed();
}

QList<WindowTask> WindowIndex::apps() const
{
    QList<WindowTask> list;
    QSet<QString> seen;
    for (const WindowTask &t : m_byPid) {
        if (!t.appId.isEmpty() && !seen.contains(t.id)) {
            seen.insert(t.id);
            list.append(t);
        }
    }
    return list;
}

const WindowTask *WindowIndex::forAppId(const QString &appId) const
{
    if (appId.isEmpty()) {
        return nullptr;
    }
    // The app the desktop id names, not a program it started (see reindex()).
    const WindowTask *fallback = nullptr;
    for (const WindowTask &t : m_byPid) {
        if (t.appId.compare(appId, Qt::CaseInsensitive) == 0) {
            if (!t.split) {
                return &t;
            }
            fallback = fallback ? fallback : &t;
        }
    }
    return fallback;
}

QString WindowIndex::programName(int pid)
{
    QFile f(QStringLiteral("/proc/%1/comm").arg(pid));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll()).trimmed();
}

int WindowIndex::parentPid(int pid)
{
    QFile f(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    // "pid (comm) state ppid ..." — comm may contain spaces/parens, so parse after the last ')'.
    const QByteArray stat = f.read(512);
    const int close = stat.lastIndexOf(')');
    if (close < 0) {
        return 0;
    }
    const QList<QByteArray> fields = stat.mid(close + 2).split(' ');
    return fields.size() > 1 ? fields.at(1).toInt() : 0;
}

const WindowTask *WindowIndex::forPid(int pid) const
{
    // A few levels are enough for helper processes; going further would end up
    // attributing unrelated audio to a session-wide parent (e.g. a game launcher).
    for (int depth = 0; pid > 1 && depth < 4; ++depth) {
        const auto it = m_byPid.constFind(pid);
        if (it != m_byPid.cend()) {
            return &it.value();
        }
        pid = parentPid(pid);
    }
    return nullptr;
}
