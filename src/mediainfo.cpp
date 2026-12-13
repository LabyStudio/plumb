// SPDX-License-Identifier: MIT
#include "mediainfo.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QFile>
#include <QSet>

namespace
{
const QString kPrefix = QStringLiteral("org.mpris.MediaPlayer2.");
const QString kPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kRoot = QStringLiteral("org.mpris.MediaPlayer2");
const QString kPlayer = QStringLiteral("org.mpris.MediaPlayer2.Player");
const QString kProps = QStringLiteral("org.freedesktop.DBus.Properties");

int parentPid(int pid)
{
    QFile f(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    // "pid (comm) state ppid ...": comm may contain spaces and parentheses.
    const QByteArray s = f.readAll();
    const int close = s.lastIndexOf(')');
    if (close < 0) {
        return 0;
    }
    const QList<QByteArray> rest = s.mid(close + 2).split(' ');
    return rest.size() > 1 ? rest.at(1).toInt() : 0;
}

// The process and all its ancestors, up to (not including) init.
QSet<int> lineage(int pid)
{
    QSet<int> out;
    for (int i = 0; pid > 1 && i < 64 && !out.contains(pid); ++i) {
        out.insert(pid);
        pid = parentPid(pid);
    }
    return out;
}

QVariantMap toMap(const QVariant &v)
{
    if (v.canConvert<QDBusArgument>()) {
        return qdbus_cast<QVariantMap>(v.value<QDBusArgument>());
    }
    return v.toMap();
}

QStringList toStrings(const QVariant &v)
{
    if (v.canConvert<QDBusArgument>()) {
        return qdbus_cast<QStringList>(v.value<QDBusArgument>());
    }
    if (v.typeId() == QMetaType::QString) {
        return {v.toString()};
    }
    return v.toStringList();
}
} // namespace

MediaInfo::MediaInfo(QObject *parent)
    : QObject(parent)
{
    // Song changes come in bursts (title, artist, art, status): rebuild once for them.
    m_notify.setSingleShot(true);
    m_notify.setInterval(150);
    connect(&m_notify, &QTimer::timeout, this, &MediaInfo::changed);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }
    bus.connect(QString(), kPath, kProps, QStringLiteral("PropertiesChanged"), this,
                SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
    bus.connect(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"), QStringLiteral("org.freedesktop.DBus"),
                QStringLiteral("NameOwnerChanged"), this, SLOT(onNameOwnerChanged(QString, QString, QString)));

    // Players already running: listed without blocking the shell.
    const QDBusMessage list = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                                             QStringLiteral("org.freedesktop.DBus"), QStringLiteral("ListNames"));
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(list), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QStringList> reply = *w;
        if (reply.isError()) {
            return;
        }
        for (const QString &name : reply.value()) {
            if (name.startsWith(kPrefix)) {
                add(name, QString());
            }
        }
    });
}

void MediaInfo::onNameOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner)
{
    if (!name.startsWith(kPrefix)) {
        return;
    }
    if (!oldOwner.isEmpty() && m_players.remove(oldOwner)) {
        notify();
    }
    if (!newOwner.isEmpty()) {
        add(name, newOwner);
    }
}

void MediaInfo::add(const QString &service, const QString &owner)
{
    QDBusConnection bus = QDBusConnection::sessionBus();

    // Who owns it (its unique name, which property signals carry) and its process.
    auto resolve = [this, bus, service](const QString &unique) mutable {
        Player &p = m_players[unique];
        p.service = service;

        const QDBusMessage pidCall = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                                                    QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetConnectionUnixProcessID"))
            << unique;
        auto *pw = new QDBusPendingCallWatcher(bus.asyncCall(pidCall), this);
        connect(pw, &QDBusPendingCallWatcher::finished, this, [this, unique](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            const QDBusPendingReply<uint> r = *w;
            if (!r.isError() && m_players.contains(unique)) {
                m_players[unique].pid = int(r.value());
                notify();
            }
        });

        for (const QString &iface : {kRoot, kPlayer}) {
            const QDBusMessage getAll = QDBusMessage::createMethodCall(service, kPath, kProps, QStringLiteral("GetAll")) << iface;
            auto *gw = new QDBusPendingCallWatcher(bus.asyncCall(getAll), this);
            connect(gw, &QDBusPendingCallWatcher::finished, this, [this, unique](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusPendingReply<QVariantMap> r = *w;
                if (!r.isError() && m_players.contains(unique)) {
                    applyPlayer(m_players[unique], r.value());
                    notify();
                }
            });
        }
    };

    if (!owner.isEmpty()) {
        resolve(owner);
        return;
    }
    const QDBusMessage ownerCall = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                                                  QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetNameOwner"))
        << service;
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(ownerCall), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [resolve](QDBusPendingCallWatcher *w) mutable {
        w->deleteLater();
        const QDBusPendingReply<QString> r = *w;
        if (!r.isError()) {
            resolve(r.value());
        }
    });
}

void MediaInfo::applyPlayer(Player &p, const QVariantMap &props)
{
    if (props.contains(QStringLiteral("DesktopEntry"))) {
        p.desktopEntry = props.value(QStringLiteral("DesktopEntry")).toString();
    }
    if (props.contains(QStringLiteral("PlaybackStatus"))) {
        p.status = props.value(QStringLiteral("PlaybackStatus")).toString();
    }
    if (props.contains(QStringLiteral("Metadata"))) {
        const QVariantMap meta = toMap(props.value(QStringLiteral("Metadata")));
        p.title = meta.value(QStringLiteral("xesam:title")).toString().trimmed();
        p.artists = toStrings(meta.value(QStringLiteral("xesam:artist")));
        p.artists.removeAll(QString());
    }
}

void MediaInfo::onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated)
{
    Q_UNUSED(invalidated)
    if (interface != kPlayer && interface != kRoot) {
        return;
    }
    auto it = m_players.find(message().service());
    if (it == m_players.end()) {
        return; // not a player we know (yet): its GetAll will fill it in
    }
    const Player before = *it;
    applyPlayer(*it, changed);
    if (it->title != before.title || it->artists != before.artists || it->status != before.status) {
        notify();
    }
}

void MediaInfo::notify()
{
    m_notify.start();
}

QString MediaInfo::nowPlaying(const QList<int> &streamPids, const QString &appId) const
{
    if (m_players.isEmpty()) {
        return {};
    }
    QSet<int> streamLine;
    for (int pid : streamPids) {
        if (pid > 0) {
            streamLine.unite(lineage(pid));
        }
    }

    const Player *best = nullptr;
    for (const Player &p : m_players) {
        if (p.title.isEmpty() || (p.status != QLatin1String("Playing") && p.status != QLatin1String("Paused"))) {
            continue;
        }
        bool mine = !appId.isEmpty() && p.desktopEntry.compare(appId, Qt::CaseInsensitive) == 0;
        if (!mine && p.pid > 0 && !streamLine.isEmpty()) {
            // The player is the stream's process or one of its parents, or the other way round.
            mine = streamLine.contains(p.pid);
            if (!mine) {
                const QSet<int> playerLine = lineage(p.pid);
                for (int pid : streamPids) {
                    if (playerLine.contains(pid)) {
                        mine = true;
                        break;
                    }
                }
            }
        }
        if (!mine) {
            continue;
        }
        if (!best || (p.status == QLatin1String("Playing") && best->status != QLatin1String("Playing"))) {
            best = &p;
        }
    }
    if (!best) {
        return {};
    }
    return best->artists.isEmpty() ? best->title : best->title + QStringLiteral(" – ") + best->artists.join(QStringLiteral(", "));
}
