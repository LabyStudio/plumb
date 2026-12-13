// SPDX-License-Identifier: MIT
#include "appinfo.h"

#include <KApplicationTrader>
#include <KIconLoader>
#include <KIconTheme>
#include <KService>
#include <KShell>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>

QString AppInfo::prop(const PwNode &node, const PwClient *client, const char *key)
{
    const QString k = QString::fromLatin1(key);
    QString v = node.props.value(k);
    if (v.isEmpty() && client) {
        v = client->props.value(k);
    }
    return v;
}

void AppInfo::ensureIndex() const
{
    if (m_indexed) {
        return;
    }
    m_indexed = true;
    const QString home = QDir::homePath();
    const KService::List apps = KApplicationTrader::query([](const KService::Ptr &) {
        return true;
    });
    for (const KService::Ptr &s : apps) {
        DesktopApp app{s->name(), s->icon()};
        // User-local desktop files override system ones (e.g. a custom "Discord" for vesktop).
        const bool local = s->entryPath().startsWith(home);
        auto add = [&](QString k) {
            k = k.trimmed().toLower();
            if (k.isEmpty()) {
                return;
            }
            if (!m_byKey.contains(k) || local) {
                m_byKey.insert(k, app);
            }
        };
        const QStringList exec = KShell::splitArgs(s->exec());
        if (!exec.isEmpty()) {
            QString program = exec.first();
            // "env FOO=1 app" / "flatpak run x" style launchers: take the first real program
            if (QFileInfo(program).fileName() == QLatin1String("env")) {
                for (int i = 1; i < exec.size(); ++i) {
                    if (!exec[i].contains(QLatin1Char('='))) {
                        program = exec[i];
                        break;
                    }
                }
            }
            add(QFileInfo(program).fileName());
        }
        add(s->desktopEntryName());
        add(s->desktopEntryName().section(QLatin1Char('.'), -1));
        add(s->property<QString>(QStringLiteral("StartupWMClass")));
        add(s->name());
    }
}

const AppInfo::DesktopApp *AppInfo::findDesktopApp(const QStringList &candidates) const
{
    ensureIndex();
    for (const QString &c : candidates) {
        if (c.isEmpty()) {
            continue;
        }
        auto it = m_byKey.constFind(c.toLower());
        if (it != m_byKey.cend()) {
            return &it.value();
        }
    }
    return nullptr;
}

static QString prettify(QString s)
{
    s = s.trimmed();
    if (!s.isEmpty() && s.at(0).isLower()) {
        s[0] = s.at(0).toUpper();
    }
    return s;
}

// The icon really drawn for a name at the size the matrix shows it. QIcon::hasThemeIcon
// is true even when the theme only offers a generic stand-in: e.g. PlasmaXDark answers
// "audio-speakers" with its "audio-x-generic" note icon although it inherits a real
// speaker from Breeze. Returns the name itself when it resolves as such, else the file of
// the real icon found along the theme chain (SVGs scale cleanly), or an empty string when
// no theme has an icon of that exact name.
static QString resolveIcon(const QString &name)
{
    if (name.isEmpty() || QFileInfo(name).isAbsolute()) {
        return name;
    }
    static QHash<QString, QString> cache;
    if (const auto it = cache.constFind(name); it != cache.cend()) {
        return *it;
    }
    auto exact = [&name](const QString &path) {
        return !path.isEmpty() && QFileInfo(path).completeBaseName() == name;
    };
    // The loader can prefer a theme's generic stand-in over the real icon in a theme it
    // inherits from, so find the exact name along the inheritance chain ourselves.
    QString found;
    QStringList queue{KIconTheme::current()}, seen;
    while (!queue.isEmpty() && found.isEmpty()) {
        const QString t = queue.takeFirst();
        if (seen.contains(t)) {
            continue;
        }
        seen.append(t);
        const KIconTheme theme(t);
        if (theme.isValid()) {
            found = theme.iconPathByName(name, KIconLoader::SizeMedium, KIconLoader::MatchBest);
            queue += theme.inherits();
        }
    }
    if (found.isEmpty() && !seen.contains(QStringLiteral("hicolor"))) {
        found = KIconTheme(QStringLiteral("hicolor")).iconPathByName(name, KIconLoader::SizeMedium, KIconLoader::MatchBest);
    }
    QString result;
    if (!found.isEmpty()) {
        // By name when the normal lookup draws exactly that file (keeps theme switching
        // live); by file when it would draw something else.
        result = exact(KIconLoader::global()->iconPath(name, -KIconLoader::SizeMedium, true)) ? name : found;
    }
    cache.insert(name, result);
    return result;
}

static bool hasThemeIcon(const QString &name)
{
    return !resolveIcon(name).isEmpty();
}

QString AppInfo::cleanAppName(QString name)
{
    // "Some App (3.2.4-nightly.4086)" -> "Some App": drop a trailing version in parentheses.
    static const QRegularExpression version(QStringLiteral("\\s*\\([^()]*\\d[^()]*\\)\\s*$"));
    const QString cleaned = name.remove(version).trimmed();
    return cleaned;
}

QString AppInfo::taskIcon(const WindowTask &task, const QString &key) const
{
    const QString themed = task.icon.name();
    if (!themed.isEmpty() && QIcon::hasThemeIcon(themed)) {
        return themed;
    }
    if (task.icon.isNull()) {
        return {};
    }
    // Pixmap-only icon (e.g. set by the window itself): keep a copy on disk so the row
    // keeps its icon after the app closes.
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/plumb/icons");
    const QString file = dir + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png");
    if (m_savedIcons.value(file) != task.icon.cacheKey() || !QFile::exists(file)) {
        QDir().mkpath(dir);
        task.icon.pixmap(96, 96).save(file);
        m_savedIcons.insert(file, task.icon.cacheKey());
    }
    return file;
}

QString AppInfo::prettifyNodeName(const QString &nodeName)
{
    QString s = nodeName;
    s.replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    return prettify(s);
}

Identity AppInfo::identify(const PwNode &node, const PwClient *client, bool sinkSide) const
{
    Identity id = identifyRaw(node, client, sinkSide);
    if (const QString icon = resolveIcon(id.icon); !icon.isEmpty()) {
        id.icon = icon;
    }
    return id;
}

Identity AppInfo::identifyRaw(const PwNode &node, const PwClient *client, bool sinkSide) const
{
    const QString nodeName = node.props.value(QStringLiteral("node.name"));
    const QString mediaClass = node.props.value(QStringLiteral("media.class"));
    const QString description = node.props.value(QStringLiteral("node.description"));
    const int pid = prop(node, client, "application.process.id").toInt();

    // The taskbar's view of the owning app: same icon and name as in the panel.
    // A process in another pid namespace (a bwrap/flatpak sandbox, a container) reports
    // its namespace pid, which on the host belongs to some unrelated process; such a
    // stream is matched to its window by name instead.
    static const QString localHost = QSysInfo::machineHostName();
    const QString host = prop(node, client, "application.process.host");
    const bool foreignPid = !host.isEmpty() && host != localHost;
    const WindowTask *task = m_windows && pid > 0 && !foreignPid ? m_windows->forPid(pid) : nullptr;
    if (!task && m_windows) {
        for (const char *key : {"pipewire.access.portal.app_id", "application.id", "application.name", "application.process.binary"}) {
            if ((task = m_windows->forAppId(prop(node, client, key)))) {
                break;
            }
        }
    }

    if (mediaClass.startsWith(QLatin1String("Audio/"))) {
        // A virtual endpoint created by an app with a window (e.g. a screen-share capture)
        // belongs to that app; real hardware and system-made virtual sinks are devices.
        const bool hardware = node.props.contains(QStringLiteral("device.id"));
        if (task && !hardware) {
            Identity id;
            id.key = QStringLiteral("dev:") + nodeName;
            id.name = !description.isEmpty() ? description : prettifyNodeName(nodeName);
            id.icon = taskIcon(*task, id.key);
            id.app = true;
            id.owner = cleanAppName(task->appName);
            return id;
        }

        Identity id;
        id.key = QStringLiteral("dev:") + nodeName;
        id.name = !description.isEmpty() ? description : node.props.value(QStringLiteral("node.nick"), nodeName);
        // HDMI/DP outputs: the nick is the monitor's own name (from its EDID), e.g. "DELL U2720Q".
        const QString nick = node.props.value(QStringLiteral("node.nick"));
        if (nodeName.contains(QLatin1String("HDMI")) && !nick.isEmpty() && !nick.contains(QLatin1String("HDMI"))
            && description.contains(nick)) {
            id.name = nick;
        }
        const QString lower = (nodeName + QLatin1Char(' ') + id.name).toLower();
        const QString iconProp = node.props.value(QStringLiteral("device.icon-name"));
        if (hasThemeIcon(iconProp)) {
            id.icon = iconProp;
        } else if (lower.contains(QLatin1String("bluez"))) {
            id.icon = QStringLiteral("audio-headset");
        } else if (mediaClass.startsWith(QLatin1String("Audio/Sink"))) {
            if (lower.contains(QLatin1String("headphone")) || lower.contains(QLatin1String("headset"))) {
                id.icon = QStringLiteral("audio-headphones");
            } else if (lower.contains(QLatin1String("hdmi")) || lower.contains(QLatin1String("displayport"))) {
                id.icon = QStringLiteral("video-display");
            } else if (node.props.value(QStringLiteral("node.virtual")) == QLatin1String("true")
                       || nodeName.startsWith(QLatin1String("effect_")) || nodeName.contains(QLatin1String("filter"))) {
                id.icon = QStringLiteral("audio-card");
            } else {
                id.icon = QStringLiteral("audio-speakers");
            }
        } else {
            id.icon = sinkSide ? QStringLiteral("audio-card") : QStringLiteral("audio-input-microphone");
        }
        return id;
    }

    // --- Applications --------------------------------------------------------
    Identity id;
    id.app = true;

    if (task && !task->appId.isEmpty()) {
        id.key = QStringLiteral("app:") + task->appId.toLower();
        id.name = cleanAppName(task->appName);
        id.icon = taskIcon(*task, id.key);
        if (!id.name.isEmpty() && !id.icon.isEmpty()) {
            return id;
        }
    }

    // No window (tray-only or background audio): fall back to the app's .desktop file.
    const QString binary = prop(node, client, "application.process.binary");
    const QString appName = prop(node, client, "application.name");
    const QString appId = prop(node, client, "application.id");
    const QString portalId = prop(node, client, "pipewire.access.portal.app_id");
    const QString iconName = prop(node, client, "application.icon-name");

    if (id.key.isEmpty()) {
        const QString ident = !portalId.isEmpty() ? portalId : !appId.isEmpty() ? appId : !binary.isEmpty() ? binary : !appName.isEmpty() ? appName : nodeName;
        id.key = QStringLiteral("app:") + ident.toLower();
    }
    const DesktopApp *d = findDesktopApp({portalId, appId, binary, appName, nodeName});
    if (d) {
        if (id.name.isEmpty()) {
            id.name = d->name;
        }
        if (id.icon.isEmpty()) {
            id.icon = d->icon;
        }
    }
    if (id.name.isEmpty()) {
        id.name = prettify(!appName.isEmpty() ? appName : !description.isEmpty() ? description : !binary.isEmpty() ? binary : nodeName);
    }
    if (id.icon.isEmpty() || !hasThemeIcon(id.icon)) {
        if (hasThemeIcon(iconName)) {
            id.icon = iconName;
        } else if (hasThemeIcon(binary.toLower())) {
            id.icon = binary.toLower();
        } else if (client && client->props.value(QStringLiteral("client.api")) == QLatin1String("jack")) {
            id.icon = QStringLiteral("audio-x-generic");
        } else {
            id.icon = sinkSide ? QStringLiteral("audio-input-microphone") : QStringLiteral("audio-volume-high");
        }
    }
    return id;
}
