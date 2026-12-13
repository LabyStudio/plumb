// SPDX-License-Identifier: MIT
// What media players report they are playing, read from MPRIS on the session bus.
// Any player that implements MPRIS (Spotify, browsers, VLC, mpv with a plugin, ...)
// is picked up; nothing here knows about a particular app.
#pragma once

#include <QDBusContext>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class MediaInfo : public QObject, protected QDBusContext
{
    Q_OBJECT
public:
    explicit MediaInfo(QObject *parent = nullptr);

    // "Title – Artist" of the player behind an app, or empty. A player belongs to the
    // app when it runs in the same process tree as one of the app's audio streams
    // (a browser plays from a child process of the one on the bus), or when its
    // desktop entry is the app's id.
    QString nowPlaying(const QList<int> &streamPids, const QString &appId) const;

Q_SIGNALS:
    void changed();

private Q_SLOTS:
    void onNameOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    struct Player {
        QString service; // org.mpris.MediaPlayer2.*
        int pid = 0;
        QString desktopEntry;
        QString title;
        QStringList artists;
        QString status; // Playing, Paused, Stopped
    };

    void add(const QString &service, const QString &owner);
    void applyPlayer(Player &p, const QVariantMap &props);
    void notify();

    QHash<QString, Player> m_players; // by unique bus name, which signals come from
    QTimer m_notify;
};
