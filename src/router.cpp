// SPDX-License-Identifier: MIT
#include "router.h"


#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>

#include <algorithm>
#include <functional>

namespace
{
quint64 pairKey(uint32_t out, uint32_t in)
{
    return (quint64(out) << 32) | in;
}

QString configPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/plumb/config.json");
}

bool informativeMediaName(const QString &mediaName, const QString &appName)
{
    static const QSet<QString> boring = {
        QStringLiteral("playback"), QStringLiteral("playback stream"), QStringLiteral("recordstream"), QStringLiteral("record stream"),
        QStringLiteral("audio stream"), QStringLiteral("output"), QStringLiteral("input"), QStringLiteral("capture"),
        QStringLiteral("audio"), QStringLiteral("simple-audio"), QStringLiteral("audiostream"), QStringLiteral("sound"),
    };
    // "audio stream #1" is as generic as "audio stream".
    static const QRegularExpression counter(QStringLiteral("\\s*#?\\d+$"));
    const QString l = mediaName.trimmed().toLower();
    if (l.isEmpty() || boring.contains(l) || boring.contains(QString(l).remove(counter)) || l == appName.toLower() || l.size() >= 80) {
        return false;
    }
    // Machine ids, e.g. TeamSpeak's "effect_input.teamspeak_speakerrender1" (its target
    // device's node name): one word with dots or underscores is not for people.
    if (!l.contains(QLatin1Char(' ')) && (l.contains(QLatin1Char('.')) || l.contains(QLatin1Char('_')))) {
        return false;
    }
    return true;
}
} // namespace

// ============================================================ EndpointModel

QVariant EndpointModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size()) {
        return {};
    }
    const Endpoint &e = m_items.at(index.row());
    switch (role) {
    case KeyRole:
        return e.key;
    case NameRole:
        return e.name;
    case IconRole:
        return e.icon;
    case SubtitleRole:
        return e.subtitle;
    case AppRole:
        return e.app;
    case ActiveRole:
        return e.active;
    case PresentRole:
        return e.present;
    case HiddenRole:
        return e.hidden;
    case FirstOfGroupRole:
        return index.row() == 0 || m_items.at(index.row() - 1).app != e.app;
    }
    return {};
}

QHash<int, QByteArray> EndpointModel::roleNames() const
{
    return {
        {KeyRole, "key"},         {NameRole, "name"},       {IconRole, "iconName"},   {SubtitleRole, "subtitle"}, {AppRole, "isApp"},
        {ActiveRole, "active"},   {PresentRole, "present"}, {HiddenRole, "isHidden"}, {FirstOfGroupRole, "firstOfGroup"},
    };
}

int EndpointModel::appCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(), [](const Endpoint &e) {
        return e.app;
    }));
}

void EndpointModel::update(const QList<Endpoint> &items)
{
    // Minimal diff so QML delegates (and their hover state) survive updates.
    QHash<QString, int> newIndex;
    for (int i = 0; i < items.size(); ++i) {
        newIndex.insert(items[i].key, i);
    }
    const int oldCount = int(m_items.size());

    for (int i = int(m_items.size()) - 1; i >= 0; --i) {
        if (!newIndex.contains(m_items[i].key)) {
            beginRemoveRows({}, i, i);
            m_items.removeAt(i);
            endRemoveRows();
        }
    }
    // Survivors must keep their relative order, otherwise just reset.
    int last = -1;
    bool ordered = true;
    for (const Endpoint &e : std::as_const(m_items)) {
        const int idx = newIndex.value(e.key);
        if (idx < last) {
            ordered = false;
            break;
        }
        last = idx;
    }
    if (!ordered) {
        beginResetModel();
        m_items = items;
        endResetModel();
    } else {
        for (int i = 0; i < items.size(); ++i) {
            if (i < m_items.size() && m_items[i].key == items[i].key) {
                const bool changed = !m_items[i].sameDisplay(items[i]);
                m_items[i] = items[i];
                if (changed) {
                    Q_EMIT dataChanged(index(i), index(i));
                }
            } else {
                beginInsertRows({}, i, i);
                m_items.insert(i, items[i]);
                endInsertRows();
            }
        }
        if (!m_items.isEmpty()) {
            Q_EMIT dataChanged(index(0), index(int(m_items.size()) - 1), {FirstOfGroupRole});
        }
    }
    if (oldCount != m_items.size() || !ordered) {
        Q_EMIT countChanged();
    }
}

// ============================================================ Router

Router::Router(QObject *parent)
    : QObject(parent)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &Router::save);

    m_appInfo.setWindowIndex(&m_windows);
    connect(&m_graph, &PwGraph::changed, this, &Router::rebuild);
    connect(&m_graph, &PwGraph::levelsChanged, this, [this] {
        ++m_levels;
        Q_EMIT levelsChanged();
    });
    connect(&m_windows, &WindowIndex::changed, this, &Router::rebuild);
    connect(&m_media, &MediaInfo::changed, this, &Router::rebuild);
    connect(&m_graph, &PwGraph::connectedChanged, this, &Router::connectedChanged);

    load();
    rebuild();
}

QString Router::nowPlaying(const Endpoint &e) const
{
    static const QString localHost = QSysInfo::machineHostName();
    QList<int> pids;
    for (uint32_t n : e.nodes) {
        const PwNode node = m_graph.nodes().value(n);
        const auto client = m_graph.clients().constFind(node.clientId);
        const PwClient *c = client != m_graph.clients().cend() ? &client.value() : nullptr;
        // A pid from another pid namespace (sandbox, container) means nothing here.
        const QString host = AppInfo::prop(node, c, "application.process.host");
        if (!host.isEmpty() && host != localHost) {
            continue;
        }
        const int pid = AppInfo::prop(node, c, "application.process.id").toInt();
        if (pid > 0 && !pids.contains(pid)) {
            pids.append(pid);
        }
    }
    const QString appId = e.key.startsWith(QLatin1String("app:")) ? e.key.mid(4) : QString();
    return m_media.nowPlaying(pids, appId);
}

QList<const PwPort *> Router::nodePorts(uint32_t node, bool output, bool monitor) const
{
    QList<const PwPort *> list;
    for (const PwPort &p : m_graph.ports()) {
        if (p.nodeId == node && p.audio && p.output == output && p.monitor == monitor) {
            list.append(&p);
        }
    }
    std::sort(list.begin(), list.end(), [](const PwPort *a, const PwPort *b) {
        return a->index < b->index;
    });
    return list;
}

QList<QPair<uint32_t, uint32_t>> Router::desiredPairs(uint32_t srcNode, bool srcMonitor, uint32_t dstNode) const
{
    QList<QPair<uint32_t, uint32_t>> pairs;
    if (srcNode == dstNode) {
        return pairs;
    }
    const auto outs = nodePorts(srcNode, true, srcMonitor);
    const auto ins = nodePorts(dstNode, false, false);
    if (outs.isEmpty() || ins.isEmpty()) {
        return pairs;
    }
    if (ins.size() == 1) { // downmix everything into a mono input
        for (const PwPort *o : outs) {
            pairs.append({o->id, ins[0]->id});
        }
        return pairs;
    }
    if (outs.size() == 1) { // spread a mono source over all inputs
        for (const PwPort *i : ins) {
            pairs.append({outs[0]->id, i->id});
        }
        return pairs;
    }
    // Match by channel position (FL->FL, FR->FR, ...).
    for (const PwPort *o : outs) {
        if (o->channel.isEmpty()) {
            continue;
        }
        for (const PwPort *i : ins) {
            if (i->channel == o->channel) {
                pairs.append({o->id, i->id});
                break;
            }
        }
    }
    if (!pairs.isEmpty()) {
        return pairs;
    }
    // No common channel names (JACK clients, AUX ports): pair by order, wrapping.
    for (int k = 0; k < outs.size(); ++k) {
        pairs.append({outs[k]->id, ins[k % ins.size()]->id});
    }
    return pairs;
}

bool Router::junk(const PwNode &node, const PwClient *client) const
{
    const Props &p = node.props;
    const QString mc = p.value(QStringLiteral("media.class"));
    const QString name = p.value(QStringLiteral("node.name"));
    if (mc.contains(QLatin1String("Internal"))) {
        return true;
    }
    if (p.value(QStringLiteral("stream.monitor")) == QLatin1String("true")) {
        return true; // volume meters / peak detection
    }
    if (mc.startsWith(QLatin1String("Stream/")) && p.contains(QStringLiteral("node.link-group"))) {
        return true; // inner half of filter-chains / loopbacks
    }
    const QString role = AppInfo::prop(node, client, "media.role").toLower();
    if (role == QLatin1String("event") || role == QLatin1String("notification")) {
        return true; // notification sounds
    }
    const QString media = p.value(QStringLiteral("media.name"));
    if (media == QLatin1String("Peak detect") || media.startsWith(QLatin1String("pavucontrol"))) {
        return true;
    }
    if (name.startsWith(QLatin1String("speech-dispatcher")) || name == QLatin1String("auto_null")) {
        return true;
    }
    if (ownDeviceTarget(node, client) != 0) {
        return true;
    }
    return false;
}

// The node a stream asks to be connected to (target.object / node.target: a name,
// serial or id), if it exists.
const PwNode *Router::streamTarget(const PwNode &node) const
{
    QString target = node.props.value(QStringLiteral("target.object"));
    if (target.isEmpty()) {
        target = node.props.value(QStringLiteral("node.target"));
    }
    if (target.isEmpty()) {
        return nullptr;
    }
    for (const PwNode &n : m_graph.nodes()) {
        if (n.props.value(QStringLiteral("node.name")) == target || n.props.value(QStringLiteral("object.serial")) == target
            || QString::number(n.id) == target) {
            return &n;
        }
    }
    return nullptr;
}

// A recording stream that takes other audio rather than a microphone, as PipeWire
// reports it: it asks for another app's playback stream (Discord's screen share, an
// app-audio source in a recorder) or for a speaker's monitor. It gets a column of its own,
// so the mic can go into a call without going into the screen share, and the other
// way round.
bool Router::capturesOtherAudio(const PwNode &node) const
{
    const Props &p = node.props;
    if (!p.value(QStringLiteral("media.class")).startsWith(QLatin1String("Stream/Input/Audio"))) {
        return false;
    }
    if (p.value(QStringLiteral("stream.capture.sink")) == QLatin1String("true")) {
        return true;
    }
    if (const PwNode *t = streamTarget(node); t && t->props.value(QStringLiteral("media.class")).startsWith(QLatin1String("Stream/Output/"))) {
        return true;
    }
    return false;
}

// The destination nodes a source's audio goes into. Normally all of them, but an app
// can make one capture stream per app it records, each pinned to that app's playback
// stream (Discord's screen share does): a source belongs only in its own one.
QList<uint32_t> Router::targetNodes(const Endpoint &s, const Endpoint &d) const
{
    QList<uint32_t> mine, free, others;
    for (uint32_t dn : d.nodes) {
        const PwNode *t = nullptr;
        if (const auto n = m_graph.nodes().constFind(dn); n != m_graph.nodes().cend() && capturesOtherAudio(*n)) {
            t = streamTarget(*n);
            if (t && !t->props.value(QStringLiteral("media.class")).startsWith(QLatin1String("Stream/Output/"))) {
                t = nullptr;
            }
        }
        if (!t) {
            free.append(dn);
        } else if (s.nodes.contains(t->id)) {
            mine.append(dn);
        } else {
            others.append(dn);
        }
    }
    if (!mine.isEmpty()) {
        return mine;
    }
    if (!free.isEmpty()) {
        return free;
    }
    // A screen share mixes all of them into what it sends: one is enough, more would
    // make the source louder. Anything else (a recorder with one source per app) keeps
    // them apart, so the source goes into each.
    // The lowest id, so the choice does not change with hash order between rebuilds.
    return d.sharing ? QList<uint32_t>{*std::min_element(others.cbegin(), others.cend())} : others;
}

// A capture stream an app pins to a virtual device it made itself is part of that
// app's own plumbing, e.g. Discord/Vesktop recording its screen-share sink. Rules for
// the app's microphone input must never feed into it: that would put the mic into the
// screen share. Returns that device's node id, or 0.
uint32_t Router::ownDeviceTarget(const PwNode &node, const PwClient *client) const
{
    const Props &p = node.props;
    if (!p.value(QStringLiteral("media.class")).startsWith(QLatin1String("Stream/Input/"))) {
        return 0;
    }
    const PwNode *dev = streamTarget(node);
    if (!dev || !dev->props.value(QStringLiteral("media.class")).startsWith(QLatin1String("Audio/"))
        || dev->props.contains(QStringLiteral("device.id"))) {
        return 0; // pinned to real hardware (or something gone): a normal input
    }
    const auto devClient = m_graph.clients().constFind(dev->clientId);
    const int streamPid = AppInfo::prop(node, client, "application.process.id").toInt();
    const int devPid = AppInfo::prop(*dev, devClient != m_graph.clients().cend() ? &devClient.value() : nullptr, "application.process.id").toInt();
    if (streamPid <= 0 || devPid <= 0) {
        return 0;
    }
    if (streamPid == devPid) {
        return dev->id;
    }
    // Different processes of one app (Electron's audio helper vs. its main process).
    const WindowTask *a = m_windows.forPid(streamPid);
    const WindowTask *b = m_windows.forPid(devPid);
    return a && b && !a->appId.isEmpty() && a->appId == b->appId ? dev->id : 0;
}

QList<Endpoint> Router::ordered(const QHash<QString, Endpoint> &present, bool sourceSide, QStringList &frozenOrder)
{
    QList<Endpoint> list;
    for (const Endpoint &e : present) {
        if (e.hidden) {
            ++m_hiddenCount;
            if (!m_showHidden) {
                continue;
            }
        }
        list.append(e);
    }
    // Only running things are listed. Every running app is listed and connectable,
    // also before it opens any audio (e.g. a paused video in a browser): a click
    // stores the connection for when its stream appears. Anything closed or
    // unplugged is not listed at all; its connections come back when it returns.
    QSet<QString> ghosts;
    QHash<QString, WindowTask> running;
    for (const WindowTask &t : m_windows.apps()) {
        const QString k = QStringLiteral("app:") + t.appId.toLower();
        running.insert(k, t);
        ghosts.insert(k);
    }
    for (const Rule &r : std::as_const(m_rules)) {
        ghosts.insert(sourceSide ? r.src : r.dst);
    }
    for (auto it = m_meta.cbegin(); it != m_meta.cend(); ++it) {
        if (sourceSide ? it->src : it->dst) {
            ghosts.insert(it.key());
        }
    }
    for (const QString &k : std::as_const(ghosts)) {
        if (present.contains(k) || !appWindowOpen(k)) {
            continue;
        }
        Meta m = m_meta.value(k);
        if (const auto t = running.constFind(k); t != running.cend()) {
            // The taskbar's current name and icon, as for running streams.
            // Some windows (e.g. Wine games) have no app name: keep the name their
            // stream gave rather than showing the bare id.
            if (const QString n = AppInfo::cleanAppName(t->appName); !n.isEmpty()) {
                m.name = n;
            }
            m.icon = m_appInfo.taskIcon(*t, k);
            m.app = true;
        }
        Endpoint e;
        e.key = k;
        e.name = m.name.isEmpty() ? k.section(QLatin1Char(':'), 1) : m.name;
        e.icon = m.icon;
        e.app = m.app;
        e.present = false;
        // An open app that has never played (or, as a destination, never recorded)
        // anything is clutter: hidden until it does, or until the user shows it.
        // Having had audio is remembered across restarts (m_meta).
        const bool hadAudio = sourceSide ? m_meta.value(k).src : m_meta.value(k).dst;
        const bool hasRule = std::any_of(m_rules.cbegin(), m_rules.cend(), [&](const Rule &r) {
            return (sourceSide ? r.src : r.dst) == k;
        });
        e.hidden = m_userHidden.contains(k) || (!hadAudio && !hasRule && !m_userShown.contains(k));
        // No "not playing" label: only what its media player reports, if anything (a paused video).
        e.subtitle = sourceSide ? nowPlaying(e) : QString();
        if (qEnvironmentVariableIsSet("PLUMB_DEBUG")) {
            qWarning().noquote() << "plumb: ghost" << (sourceSide ? "src" : "dst") << e.key << "|" << e.subtitle << "| hidden" << e.hidden;
        }
        if (e.hidden) {
            ++m_hiddenCount;
            if (!m_showHidden) {
                continue;
            }
        }
        list.append(e);
    }

    std::sort(list.begin(), list.end(), [](const Endpoint &a, const Endpoint &b) {
        // Deliberately stable: apps, then devices, each alphabetical. Activity is shown
        // by the green dot instead, so nothing moves when audio starts or gets routed.
        if (a.app != b.app) {
            return a.app;
        }
        if (a.hidden != b.hidden) {
            return b.hidden; // hidden ones (only listed in "show hidden" mode) go last
        }
        const int c = a.name.compare(b.name, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.key < b.key;
    });
    if (m_orderFrozen) {
        // While the popup is open nothing jumps around under the cursor.
        std::stable_sort(list.begin(), list.end(), [&](const Endpoint &a, const Endpoint &b) {
            if (a.app != b.app) {
                return a.app;
            }
            const auto ia = frozenOrder.indexOf(a.key);
            const auto ib = frozenOrder.indexOf(b.key);
            return (ia < 0 ? INT_MAX : ia) < (ib < 0 ? INT_MAX : ib);
        });
    }
    frozenOrder.clear();
    for (const Endpoint &e : std::as_const(list)) {
        frozenOrder.append(e.key);
    }
    return list;
}

void Router::rebuild()
{
    m_junk.clear();
    // App names and keys come from the taskbar's window list; building before it
    // has arrived would briefly show (and match rules against) fallback identities.
    if (!m_windows.isReady()) {
        return;
    }
    m_src.endpoints.clear();
    m_dst.endpoints.clear();
    m_linked.clear();
    m_hiddenCount = 0;

    for (const PwLink &l : m_graph.links()) {
        m_linked.insert(pairKey(l.outPort, l.inPort));
    }

    QSet<uint32_t> hasOut, hasIn, hasMon;
    for (const PwPort &p : m_graph.ports()) {
        if (!p.audio) {
            continue;
        }
        if (!p.output) {
            hasIn.insert(p.nodeId);
        } else if (p.monitor) {
            hasMon.insert(p.nodeId);
        } else {
            hasOut.insert(p.nodeId);
        }
    }

    auto add = [&](Side &side, const Identity &id, const PwNode &node, bool isJunk, bool monitor) {
        auto it = side.endpoints.find(id.key);
        if (it == side.endpoints.end()) {
            Endpoint e;
            e.key = id.key;
            e.name = id.name;
            e.icon = id.icon;
            e.app = id.app;
            e.owner = id.owner;
            e.present = true;
            e.hidden = true; // AND-ed below: only hidden when every node is junk
            e.monitor = monitor;
            it = side.endpoints.insert(id.key, e);
        }
        // Internal nodes (e.g. an app's loopback helpers) never take part in routing
        // when the endpoint has real nodes; otherwise a rule like "mic -> Discord" would
        // also feed the mic into Discord's screen-share helpers.
        if (isJunk) {
            it->junkNodes.append(node.id);
        } else {
            it->nodes.append(node.id);
            it->active = it->active || node.running;
        }
        it->hidden = it->hidden && isJunk;
    };

    bool metaChanged = false;
    QSet<QString> ruleKeys;
    for (const Rule &r : std::as_const(m_rules)) {
        ruleKeys.insert(r.src);
        ruleKeys.insert(r.dst);
    }

    // Apps sending video right now (a screen share or camera to a call): their audio
    // captures are what goes along with it.
    QSet<QString> sharing;
    for (const PwNode &node : m_graph.nodes()) {
        if (!node.ready || !node.props.value(QStringLiteral("media.class")).startsWith(QLatin1String("Stream/Input/Video"))) {
            continue;
        }
        const auto cit = m_graph.clients().constFind(node.clientId);
        sharing.insert(m_appInfo.identify(node, cit != m_graph.clients().cend() ? &cit.value() : nullptr, true).key + QStringLiteral("#capture"));
    }

    for (const PwNode &node : m_graph.nodes()) {
        const bool out = hasOut.contains(node.id);
        const bool in = hasIn.contains(node.id);
        const bool mon = hasMon.contains(node.id) && m_showMonitors;
        if (!out && !in && !mon) {
            continue;
        }
        const PwClient *client = nullptr;
        auto cit = m_graph.clients().constFind(node.clientId);
        if (cit != m_graph.clients().cend()) {
            client = &cit.value();
        }
        // Until a new node's properties (and its client's) have arrived it can't be told
        // apart from others: e.g. an app's screen-share recorder looks like its mic input.
        // Wait for the next rebuild rather than routing anything into it.
        if (!node.ready || (node.clientId != 0 && (!client || client->props.isEmpty()))) {
            continue;
        }
        const bool isJunk = junk(node, client);
        if (isJunk) {
            m_junk.insert(node.id);
        }
        if (out) {
            add(m_src, m_appInfo.identify(node, client, false), node, isJunk, false);
        }
        if (in) {
            Identity id = m_appInfo.identify(node, client, true);
            if (id.app && capturesOtherAudio(node)) {
                id.key += QStringLiteral("#capture");
            }
            add(m_dst, id, node, isJunk, false);
        }
        if (mon) {
            Identity id = m_appInfo.identify(node, client, false);
            id.key = QStringLiteral("mon:") + node.props.value(QStringLiteral("node.name"));
            id.app = false;
            add(m_src, id, node, isJunk, true);
        }
    }

    for (Side *side : {&m_src, &m_dst}) {
        for (Endpoint &e : side->endpoints) {
            if (e.nodes.isEmpty()) { // only internal nodes: shown when "show hidden" is on
                e.nodes = e.junkNodes;
                for (uint32_t n : std::as_const(e.nodes)) {
                    e.active = e.active || m_graph.nodes().value(n).running;
                }
            }
        }
    }

    shortenDeviceNames();
    collapseChains();
    attachTaps();

    // Finish endpoints: subtitles, user-hidden flags, metadata for remembered ones.
    for (Side *side : {&m_src, &m_dst}) {
        for (Endpoint &e : side->endpoints) {
            if (m_userHidden.contains(e.key)) {
                e.hidden = true;
            } else if (m_userShown.contains(e.key)) {
                e.hidden = false;
            }
            if (e.monitor) {
                e.subtitle = QStringLiteral("Monitor");
            } else if (e.key.endsWith(QLatin1String("#capture"))) {
                e.sharing = side == &m_dst && sharing.contains(e.key);
                e.subtitle = e.sharing ? QStringLiteral("Screen share") : QStringLiteral("Audio capture");
            } else if (!e.owner.isEmpty()) {
                e.subtitle = e.owner;
            } else if (e.app && side == &m_src && !(e.subtitle = nowPlaying(e)).isEmpty()) {
                // What its media player reports (song, video title), when it has one.
            } else if (e.app) {
                QStringList titles;
                for (uint32_t n : std::as_const(e.nodes)) {
                    const QString mn = m_graph.nodes().value(n).props.value(QStringLiteral("media.name"));
                    if (informativeMediaName(mn, e.name) && !titles.contains(mn)) {
                        titles.append(mn);
                    }
                }
                if (titles.size() == 1) {
                    e.subtitle = titles.first();
                } else if (e.nodes.size() > 1) {
                    e.subtitle = QStringLiteral("%1 streams").arg(e.nodes.size());
                }
            }
            // Remember apps (and anything with rules) so they can still be shown and
            // wired while they're open but silent, e.g. a paused video in a browser.
            if (ruleKeys.contains(e.key) || (e.app && e.key.startsWith(QLatin1String("app:")) && !e.hidden)) {
                Meta &m = m_meta[e.key];
                const bool isSrc = side == &m_src;
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (m.name != e.name || m.icon != e.icon || m.app != e.app || (isSrc ? !m.src : !m.dst)
                    || now - m.lastSeen > 24LL * 3600 * 1000) {
                    m.name = e.name;
                    m.icon = e.icon;
                    m.app = e.app;
                    (isSrc ? m.src : m.dst) = true;
                    m.lastSeen = now;
                    metaChanged = true;
                }
            }
        }
    }
    if (metaChanged) {
        scheduleSave();
    }

    if (qEnvironmentVariableIsSet("PLUMB_DEBUG")) {
        for (const Side *side : {&m_src, &m_dst}) {
            for (const Endpoint &e : side->endpoints) {
                qWarning().noquote() << "plumb:" << (side == &m_src ? "src" : "dst") << e.key << "|" << e.name << "|" << e.icon;
            }
        }
    }

    m_sources.update(ordered(m_src.endpoints, true, m_srcOrder));
    m_sinks.update(ordered(m_dst.endpoints, false, m_dstOrder));

    computeFlows();
    reconcile();
    computeActivePipes();
    bump();
}

// A virtual device an app made that is fed only by another virtual device of the same
// app is an internal stage (e.g. a screen-share sink feeding a screen-share source).
// Show the chain as one destination: the entry point, named after the end of the chain.
// An app's recorder of its own virtual device (Discord recording its screen-share
// source) is where that device's audio really ends up. Anything linked into the recorder
// therefore goes to the same place: count it for the destination that feeds the device.
void Router::attachTaps()
{
    for (Endpoint &owner : m_dst.endpoints) {
        for (int i = owner.junkNodes.size() - 1; i >= 0; --i) {
            const uint32_t n = owner.junkNodes[i];
            const PwNode node = m_graph.nodes().value(n);
            const auto cit = m_graph.clients().constFind(node.clientId);
            const uint32_t device = ownDeviceTarget(node, cit != m_graph.clients().cend() ? &cit.value() : nullptr);
            if (device == 0) {
                continue;
            }
            Endpoint *target = nullptr;
            for (Endpoint &e : m_dst.endpoints) {
                if (e.nodes.contains(device)) {
                    target = &e;
                    break;
                }
                for (const PwLink &l : m_graph.links()) {
                    if (l.inNode == device && e.nodes.contains(l.outNode)) {
                        target = &e;
                        break;
                    }
                }
                if (target) {
                    break;
                }
            }
            if (target && target != &owner) {
                owner.junkNodes.removeAt(i);
                target->taps.append(n);
            }
        }
    }
}

void Router::collapseChains()
{
    auto nodeName = [this](uint32_t id) {
        return m_graph.nodes().value(id).props.value(QStringLiteral("node.name"));
    };
    QHash<uint32_t, QString> ownerOf; // node -> dst endpoint key, for app-owned devices
    for (const Endpoint &e : std::as_const(m_dst.endpoints)) {
        if (!e.owner.isEmpty()) {
            for (uint32_t n : e.nodes) {
                ownerOf.insert(n, e.key);
            }
        }
    }
    QStringList absorbed;
    for (const Endpoint &e : std::as_const(m_dst.endpoints)) {
        if (e.owner.isEmpty() || m_meta.contains(e.key)) {
            continue; // keep anything the user already has rules for
        }
        QString feeder;
        bool onlyFromSibling = false;
        for (const PwLink &l : m_graph.links()) {
            if (!e.nodes.contains(l.inNode)) {
                continue;
            }
            const QString from = ownerOf.value(l.outNode);
            const auto f = m_dst.endpoints.constFind(from);
            if (from.isEmpty() || from == e.key || f == m_dst.endpoints.cend() || f->owner != e.owner || (!feeder.isEmpty() && feeder != from)) {
                onlyFromSibling = false;
                feeder.clear();
                break;
            }
            feeder = from;
            onlyFromSibling = true;
        }
        if (!onlyFromSibling) {
            continue;
        }
        Endpoint &entry = m_dst.endpoints[feeder];
        // Name it after the chain's end, minus the prefix both device names share
        // ("vendor-sink" + "vendor-screen-share" -> "Screen share").
        const QString a = nodeName(e.nodes.first()), b = nodeName(entry.nodes.first());
        int common = 0;
        while (common < a.size() && common < b.size() && a[common] == b[common]) {
            ++common;
        }
        while (common > 0 && a[common - 1] != QLatin1Char('-') && a[common - 1] != QLatin1Char('_') && a[common - 1] != QLatin1Char('.')) {
            --common;
        }
        const QString rest = a.mid(common);
        entry.name = rest.isEmpty() ? e.name : AppInfo::prettifyNodeName(rest);
        entry.active = entry.active || e.active;
        absorbed.append(e.key);
    }
    for (const QString &k : std::as_const(absorbed)) {
        m_dst.endpoints.remove(k);
    }
}

// The audio graph as it really carries sound. Every link is an edge; inside a filter
// chain or loopback (nodes sharing a node.link-group) whatever enters any of its inputs
// leaves through its outputs. Walking that from each source node tells, per pair of
// endpoints, whether audio arrives, whether it is muted on the way, and which single
// link could be removed to stop exactly that pair without touching anyone else.
void Router::computeFlows()
{
    m_flows.clear();
    const auto &nodes = m_graph.nodes();

    QHash<uint32_t, bool> hasIn, hasOut; // audio ports per node (non-monitor outputs)
    for (const PwPort &p : m_graph.ports()) {
        if (!p.audio) {
            continue;
        }
        if (!p.output) {
            hasIn[p.nodeId] = true;
        } else if (!p.monitor) {
            hasOut[p.nodeId] = true;
        }
    }
    auto group = [&](uint32_t n) {
        return nodes.value(n).props.value(QStringLiteral("node.link-group"));
    };
    auto passThrough = [&](uint32_t n) {
        return !group(n).isEmpty();
    };

    struct Edge {
        uint32_t from = 0, to = 0;
        QList<uint32_t> links; // empty for the inside of a chain
        bool muted = false;
    };
    QHash<uint32_t, QList<Edge>> out, in;
    {
        QHash<QPair<uint32_t, uint32_t>, int> index; // (from, to) -> position in out[from]
        for (const PwLink &l : m_graph.links()) {
            const PwPort op = m_graph.ports().value(l.outPort);
            if (!op.audio || !nodes.contains(l.outNode) || !nodes.contains(l.inNode)) {
                continue;
            }
            const PwNode &from = nodes[l.outNode];
            const bool muted = op.monitor ? from.monitorMute : from.mute;
            const auto key = qMakePair(l.outNode, l.inNode);
            if (auto it = index.constFind(key); it != index.cend()) {
                Edge &e = out[l.outNode][*it];
                e.links.append(l.id);
                e.muted = e.muted && muted; // one unmuted channel is enough to be heard
                continue;
            }
            index.insert(key, out[l.outNode].size());
            out[l.outNode].append(Edge{l.outNode, l.inNode, {l.id}, muted});
        }
        QHash<QString, QList<uint32_t>> groups;
        for (const PwNode &n : nodes) {
            if (const QString g = group(n.id); !g.isEmpty()) {
                groups[g].append(n.id);
            }
        }
        for (const QList<uint32_t> &members : std::as_const(groups)) {
            for (uint32_t a : members) {
                for (uint32_t b : members) {
                    if (a != b && hasIn.value(a) && hasOut.value(b)) {
                        out[a].append(Edge{a, b, {}, nodes[a].mute});
                    }
                }
            }
        }
        for (const QList<Edge> &edges : std::as_const(out)) {
            for (const Edge &e : edges) {
                in[e.to].append(e);
            }
        }
    }

    // Which endpoint a node stands for (its real nodes; helpers are not endpoints).
    QHash<uint32_t, QString> srcOf, dstOf;
    QHash<QString, QSet<uint32_t>> srcAll, dstAll; // including helper nodes
    for (const Endpoint &e : std::as_const(m_src.endpoints)) {
        for (uint32_t n : e.nodes) {
            if (!m_junk.contains(n)) {
                srcOf.insert(n, e.key);
            }
            srcAll[e.key].insert(n);
        }
        for (uint32_t n : e.junkNodes) {
            srcAll[e.key].insert(n);
        }
    }
    for (const Endpoint &e : std::as_const(m_dst.endpoints)) {
        for (uint32_t n : e.allNodes()) {
            dstOf.insert(n, e.key);
            dstAll[e.key].insert(n);
        }
        for (uint32_t n : e.junkNodes) {
            dstAll[e.key].insert(n);
        }
    }

    // Where audio entering an edge comes from / where it ends up: walk through chains,
    // stop at anything that is not a chain or that is an endpoint of its own.
    std::function<void(uint32_t, QSet<uint32_t> &, QSet<uint32_t> &)> upstream, downstream;
    upstream = [&](uint32_t n, QSet<uint32_t> &acc, QSet<uint32_t> &seen) {
        if (seen.contains(n)) {
            return;
        }
        seen.insert(n);
        if (!passThrough(n) || srcOf.contains(n)) {
            acc.insert(n);
            return;
        }
        for (const Edge &e : in.value(n)) {
            upstream(e.from, acc, seen);
        }
    };
    downstream = [&](uint32_t n, QSet<uint32_t> &acc, QSet<uint32_t> &seen) {
        if (seen.contains(n)) {
            return;
        }
        seen.insert(n);
        if (!passThrough(n) || dstOf.contains(n)) {
            acc.insert(n);
            if (!passThrough(n)) {
                return;
            }
        }
        for (const Edge &e : out.value(n)) {
            downstream(e.to, acc, seen);
        }
    };
    QHash<uint32_t, QSet<uint32_t>> originsMemo, terminalsMemo;
    auto origins = [&](uint32_t n) -> const QSet<uint32_t> & {
        auto it = originsMemo.find(n);
        if (it == originsMemo.end()) {
            QSet<uint32_t> acc, seen;
            upstream(n, acc, seen);
            it = originsMemo.insert(n, acc);
        }
        return *it;
    };
    auto terminals = [&](uint32_t n) -> const QSet<uint32_t> & {
        auto it = terminalsMemo.find(n);
        if (it == terminalsMemo.end()) {
            QSet<uint32_t> acc, seen;
            downstream(n, acc, seen);
            it = terminalsMemo.insert(n, acc);
        }
        return *it;
    };
    auto within = [&](const QSet<uint32_t> &set, const QSet<uint32_t> &allowed) {
        for (uint32_t n : set) {
            if (!allowed.contains(n) && !m_junk.contains(n)) {
                return false;
            }
        }
        return true;
    };

    auto label = [&](uint32_t n) {
        const Props &p = nodes.value(n).props;
        const QString d = p.value(QStringLiteral("node.description"));
        return !d.isEmpty() ? d : p.value(QStringLiteral("node.nick"), p.value(QStringLiteral("node.name")));
    };
    // A destination that is silenced itself: a muted capture stream, a muted speaker,
    // or a virtual sink whose monitor (the only thing reading it) is muted.
    auto destMuted = [&](uint32_t n) {
        const PwNode &node = nodes.value(n);
        const QString mc = node.props.value(QStringLiteral("media.class"));
        if (mc.startsWith(QLatin1String("Audio/Sink"))) {
            const bool real = node.props.contains(QStringLiteral("device.id")) || passThrough(n);
            return real ? node.mute : node.monitorMute;
        }
        return mc.startsWith(QLatin1String("Stream/Input")) && node.mute;
    };

    QList<Edge> path;
    QSet<uint32_t> onPath;
    std::function<void(uint32_t, uint32_t)> walk = [&](uint32_t sn, uint32_t n) {
        for (const Edge &e : out.value(n)) {
            const uint32_t t = e.to;
            if (onPath.contains(t) || t == sn) {
                continue;
            }
            path.append(e);
            if (const auto dk = dstOf.constFind(t); dk != dstOf.cend()) {
                Flow &f = m_flows[(quint64(sn) << 32) | t];
                bool audible = !destMuted(t);
                QString mutedAt = audible ? QString() : label(t);
                for (const Edge &pe : std::as_const(path)) {
                    if (pe.muted && audible) {
                        audible = false;
                        mutedAt = label(pe.from);
                    }
                }
                f.audible = f.audible || audible;
                if (!audible && f.mutedAt.isEmpty()) {
                    f.mutedAt = mutedAt;
                }
                if (path.size() == 1) {
                    f.direct = true;
                } else {
                    f.indirect = true;
                    for (const Edge &pe : std::as_const(path)) {
                        if (pe.links.isEmpty() && !f.via.contains(label(pe.from))) {
                            f.via.append(label(pe.from));
                        }
                    }
                    // The link nearest the destination that carries only this source's
                    // audio and only towards this destination.
                    const QSet<uint32_t> &S = srcAll[srcOf.value(sn)];
                    const QSet<uint32_t> &D = dstAll[*dk];
                    bool found = false;
                    for (int i = path.size() - 1; i >= 0 && !found; --i) {
                        const Edge &pe = path[i];
                        if (!pe.links.isEmpty() && within(origins(pe.from), S) && within(terminals(pe.to), D)) {
                            for (uint32_t id : pe.links) {
                                if (!f.cut.contains(id)) {
                                    f.cut.append(id);
                                }
                            }
                            found = true;
                        }
                    }
                    f.cuttable = f.cuttable && found;
                }
            }
            if (passThrough(t) && path.size() < 8) {
                onPath.insert(t);
                walk(sn, t);
                onPath.remove(t);
            }
            path.removeLast();
        }
    };
    for (auto it = srcOf.cbegin(); it != srcOf.cend(); ++it) {
        walk(it.key(), it.key());
    }
    // Endpoints made of helper nodes only (shown with "show hidden") start walks too.
    for (const Endpoint &e : std::as_const(m_src.endpoints)) {
        for (uint32_t n : e.nodes) {
            if (!srcOf.contains(n)) {
                srcOf.insert(n, e.key);
                walk(n, n);
            }
        }
    }
}

bool Router::isMuted(const QString &src, const QString &dst, int) const
{
    const auto s = m_src.endpoints.constFind(src);
    const auto d = m_dst.endpoints.constFind(dst);
    if (s == m_src.endpoints.cend() || d == m_dst.endpoints.cend()) {
        return false;
    }
    bool reached = false;
    for (uint32_t sn : s->nodes) {
        for (uint32_t dn : d->allNodes()) {
            const Flow f = flow(sn, dn);
            if (f.direct || f.indirect) {
                if (f.audible) {
                    return false;
                }
                reached = true;
            }
        }
    }
    return reached;
}

bool Router::isLocked(const QString &src, const QString &dst, int) const
{
    const auto s = m_src.endpoints.constFind(src);
    const auto d = m_dst.endpoints.constFind(dst);
    if (s == m_src.endpoints.cend() || d == m_dst.endpoints.cend()) {
        return false;
    }
    for (uint32_t sn : s->nodes) {
        for (uint32_t dn : d->allNodes()) {
            const Flow f = flow(sn, dn);
            if (f.indirect && !f.cuttable) {
                return true;
            }
        }
    }
    return false;
}

QString Router::flowNote(const QString &src, const QString &dst, int) const
{
    const auto s = m_src.endpoints.constFind(src);
    const auto d = m_dst.endpoints.constFind(dst);
    if (s == m_src.endpoints.cend() || d == m_dst.endpoints.cend()) {
        return {};
    }
    QStringList via;
    QString mutedAt;
    for (uint32_t sn : s->nodes) {
        for (uint32_t dn : d->allNodes()) {
            const Flow f = flow(sn, dn);
            for (const QString &v : f.via) {
                if (!via.contains(v)) {
                    via.append(v);
                }
            }
            if (mutedAt.isEmpty()) {
                mutedAt = f.mutedAt;
            }
        }
    }
    QStringList lines;
    if (!via.isEmpty()) {
        lines.append(QStringLiteral("Through %1").arg(via.join(QStringLiteral(", "))));
    }
    if (isMuted(src, dst)) {
        lines.append(QStringLiteral("Muted at %1, nothing is heard").arg(mutedAt));
    }
    if (isLocked(src, dst)) {
        lines.append(QStringLiteral("Other apps share this path; it can't be switched off for this one alone"));
    }
    return lines.join(QLatin1Char('\n'));
}

bool Router::appWindowOpen(const QString &key) const
{
    return key.startsWith(QLatin1String("app:")) && m_windows.hasApp(key.mid(4));
}

bool Router::knownOn(const QString &key, bool sourceSide) const
{
    Q_UNUSED(sourceSide)
    // Any running app can be wired up ahead of time.
    return appWindowOpen(key);
}

void Router::shortenDeviceNames()
{
    // "USB Interface Input 1 Mic/Line" + "USB Interface Headphones"
    //   -> "Input 1 Mic/Line" / "Headphones", with "USB Interface" as subtitle.
    QList<Endpoint *> devices;
    for (Side *side : {&m_src, &m_dst}) {
        for (Endpoint &e : side->endpoints) {
            if (!e.app && !e.monitor) {
                devices.append(&e);
            }
        }
    }
    QHash<Endpoint *, QString> prefixes;
    for (Endpoint *a : std::as_const(devices)) {
        const QStringList wa = a->name.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        int best = 0;
        for (Endpoint *b : std::as_const(devices)) {
            if (a == b || a->name == b->name) {
                continue;
            }
            const QStringList wb = b->name.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            int n = 0;
            while (n < wa.size() && n < wb.size() && wa[n] == wb[n]) {
                ++n;
            }
            best = std::max(best, n);
        }
        // Never split "Input | 2 ..." apart: keep a word that is followed by a number.
        while (best > 0 && best < wa.size() && wa[best].at(0).isDigit()) {
            --best;
        }
        if (best >= 2 && best < wa.size()) {
            prefixes.insert(a, wa.mid(0, best).join(QLatin1Char(' ')));
        }
    }
    for (auto it = prefixes.cbegin(); it != prefixes.cend(); ++it) {
        Endpoint *e = it.key();
        const QString rest = e->name.mid(it.value().size()).trimmed();
        if (rest.size() >= 3) {
            e->name = rest;
            e->subtitle = it.value();
        }
    }
}

void Router::bump()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

void Router::reconcile()
{
    if (!m_graph.isConnected()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_rules.cbegin(); it != m_rules.cend(); ++it) {
        const Rule &r = it.value();
        if (r.src == r.dst) {
            continue;
        }
        auto s = m_src.endpoints.constFind(r.src);
        auto d = m_dst.endpoints.constFind(r.dst);
        if (s == m_src.endpoints.cend() || d == m_dst.endpoints.cend()) {
            continue;
        }

        // Guard against a tug-of-war with another tool that keeps undoing us.
        QList<qint64> &log = m_enforceLog[it.key()];
        log.erase(std::remove_if(log.begin(), log.end(),
                                 [now](qint64 t) {
                                     return now - t > 10000;
                                 }),
                  log.end());
        if (log.size() > 40) {
            continue;
        }

        int actions = 0;
        if (r.connect) {
            const QList<uint32_t> into = targetNodes(*s, *d);
            // Links into the destination's other nodes double the audio, e.g. into
            // every capture of a screen share once it is known to be one.
            for (const PwLink &l : m_graph.links()) {
                if (s->nodes.contains(l.outNode) && d->nodes.contains(l.inNode) && !into.contains(l.inNode)) {
                    m_graph.destroyLink(l.id);
                    ++actions;
                }
            }
            for (uint32_t sn : s->nodes) {
                for (uint32_t dn : into) {
                    if (flow(sn, dn).indirect) {
                        continue; // already flows through a filter chain or loopback
                    }
                    for (const auto &[o, i] : desiredPairs(sn, s->monitor, dn)) {
                        if (!m_linked.contains(pairKey(o, i)) && !m_graph.isPending(o, i)) {
                            m_graph.createLink(m_graph.ports().value(o), m_graph.ports().value(i));
                            ++actions;
                        }
                    }
                }
            }
        } else {
            const QList<uint32_t> dstNodes = d->allNodes();
            for (const PwLink &l : m_graph.links()) {
                if (s->nodes.contains(l.outNode) && dstNodes.contains(l.inNode)) {
                    const PwPort op = m_graph.ports().value(l.outPort);
                    if (op.monitor == s->monitor) {
                        m_graph.destroyLink(l.id);
                        ++actions;
                    }
                }
            }
            for (uint32_t sn : s->nodes) {
                for (uint32_t dn : dstNodes) {
                    for (uint32_t id : flow(sn, dn).cut) {
                        if (m_graph.links().contains(id)) {
                            m_graph.destroyLink(id);
                            ++actions;
                        }
                    }
                }
            }
        }
        if (actions > 0) {
            log.append(now);
            if (log.size() == 40) {
                qWarning() << "plumb: something keeps undoing" << r.src << "->" << r.dst << "- backing off";
            }
        }
    }
}

int Router::linkState(const QString &src, const QString &dst, int) const
{
    // An app (or device) into itself would loop its own output back into its own
    // inputs, e.g. game sound into the game's voice chat mic. Never offered.
    if (src == dst) {
        return Unavailable;
    }
    auto s = m_src.endpoints.constFind(src);
    auto d = m_dst.endpoints.constFind(dst);
    const auto rule = m_rules.constFind(ruleKey(src, dst));
    if (s == m_src.endpoints.cend() || d == m_dst.endpoints.cend()) {
        if (rule != m_rules.cend()) {
            return rule->connect ? RememberedOn : RememberedOff;
        }
        // Not playing right now, but known: a click stores the wish for when it does.
        const bool srcOk = s != m_src.endpoints.cend() || knownOn(src, true);
        const bool dstOk = d != m_dst.endpoints.cend() || knownOn(dst, false);
        return srcOk && dstOk ? Off : Unavailable;
    }
    int total = 0, have = 0;
    const QList<uint32_t> into = targetNodes(*s, *d);
    for (uint32_t sn : s->nodes) {
        for (uint32_t dn : into) {
            if (flow(sn, dn).indirect) {
                ++total;
                ++have;
                continue;
            }
            for (const auto &[o, i] : desiredPairs(sn, s->monitor, dn)) {
                ++total;
                if (m_linked.contains(pairKey(o, i)) || m_graph.isPending(o, i)) {
                    ++have;
                }
            }
        }
    }
    // Audio fed straight into the destination's recorder arrives just the same.
    for (uint32_t sn : s->nodes) {
        for (uint32_t tn : d->taps) {
            const Flow f = flow(sn, tn);
            if (f.direct || f.indirect) {
                return On;
            }
        }
    }
    if (total == 0) {
        return Unavailable;
    }
    // Either the audio gets there or it doesn't: any of it arriving is "on", and a
    // click then cuts all of it.
    if (have > 0) {
        return On;
    }
    for (const PwLink &l : m_graph.links()) {
        if (s->nodes.contains(l.outNode) && d->nodes.contains(l.inNode)) {
            return On;
        }
    }
    return Off;
}

bool Router::isRemembered(const QString &src, const QString &dst, int) const
{
    return m_rules.contains(ruleKey(src, dst));
}

bool Router::hasRules(const QString &key, int) const
{
    for (const Rule &r : m_rules) {
        if (r.src == key || r.dst == key) {
            return true;
        }
    }
    return false;
}

void Router::toggle(const QString &src, const QString &dst)
{
    const int state = linkState(src, dst);
    if (state == Unavailable) {
        return;
    }
    const QString k = ruleKey(src, dst);
    const bool connectNow = !(state == On || state == RememberedOn);
    if (!connectNow && isLocked(src, dst)) {
        return; // only reachable through processing other apps share: nothing to cut
    }
    auto it = m_rules.find(k);

    // A click either states an explicit wish (remembered), or cancels the opposite
    // wish and hands the pair back to the system's default routing.
    if (connectNow) {
        if (it != m_rules.end() && !it->connect) {
            m_rules.erase(it);
        } else {
            m_rules.insert(k, Rule{src, dst, true});
        }
    } else {
        if (it != m_rules.end() && it->connect) {
            m_rules.erase(it);
        } else {
            m_rules.insert(k, Rule{src, dst, false});
        }
    }

    // Remember how to draw both ends while they're not running.
    for (const auto &[key, side] : {std::pair{src, &m_src}, std::pair{dst, &m_dst}}) {
        auto e = side->endpoints.constFind(key);
        if (e != side->endpoints.cend()) {
            Meta &m = m_meta[key];
            m.name = e->name;
            m.icon = e->icon;
            m.app = e->app;
            (side == &m_src ? m.src : m.dst) = true;
            m.lastSeen = QDateTime::currentMSecsSinceEpoch();
        }
    }

    // Apply right now, also when the wish was just cancelled.
    auto s = m_src.endpoints.constFind(src);
    auto d = m_dst.endpoints.constFind(dst);
    if (s != m_src.endpoints.cend() && d != m_dst.endpoints.cend()) {
        if (connectNow) {
            const QList<uint32_t> into = targetNodes(*s, *d);
            for (uint32_t sn : s->nodes) {
                for (uint32_t dn : into) {
                    if (flow(sn, dn).indirect) {
                        continue;
                    }
                    for (const auto &[o, i] : desiredPairs(sn, s->monitor, dn)) {
                        if (!m_linked.contains(pairKey(o, i))) {
                            m_graph.createLink(m_graph.ports().value(o), m_graph.ports().value(i));
                        }
                    }
                }
            }
        } else {
            const QList<uint32_t> dstNodes = d->allNodes();
            for (const PwLink &l : m_graph.links()) {
                if (s->nodes.contains(l.outNode) && dstNodes.contains(l.inNode)) {
                    m_linked.remove(pairKey(l.outPort, l.inPort)); // optimistic
                    m_graph.destroyLink(l.id);
                }
            }
            for (uint32_t sn : s->nodes) {
                for (uint32_t dn : dstNodes) {
                    for (uint32_t id : m_flows.take(pairKey(sn, dn)).cut) {
                        if (m_graph.links().contains(id)) {
                            m_graph.destroyLink(id);
                        }
                    }
                }
            }
        }
    }
    m_enforceLog.remove(k);
    // Ghost rows may (dis)appear when rules change.
    m_sources.update(ordered(m_src.endpoints, true, m_srcOrder));
    m_sinks.update(ordered(m_dst.endpoints, false, m_dstOrder));
    computeActivePipes();
    bump();
    scheduleSave();
}

void Router::setHidden(const QString &key, bool hidden)
{
    if (hidden) {
        m_userHidden.insert(key);
        m_userShown.remove(key);
    } else {
        m_userHidden.remove(key);
        m_userShown.insert(key);
    }
    scheduleSave();
    rebuild();
}

void Router::forget(const QString &key)
{
    for (auto it = m_rules.begin(); it != m_rules.end();) {
        if (it->src == key || it->dst == key) {
            it = m_rules.erase(it);
        } else {
            ++it;
        }
    }
    scheduleSave();
    rebuild();
}

void Router::forgetAll()
{
    m_rules.clear();
    m_meta.clear();
    scheduleSave();
    rebuild();
}

void Router::computeActivePipes()
{
    QStringList pipes;
    for (const Rule &r : std::as_const(m_rules)) {
        if (!r.connect) {
            continue;
        }
        const int st = linkState(r.src, r.dst);
        if (st == On || st == Partial) {
            pipes.append(m_src.endpoints.value(r.src).name + QStringLiteral(" → ") + m_dst.endpoints.value(r.dst).name);
        }
    }
    pipes.sort(Qt::CaseInsensitive);
    if (pipes != m_activePipes) {
        m_activePipes = pipes;
        Q_EMIT activePipesChanged();
    }
}

void Router::setShowHidden(bool v)
{
    if (m_showHidden == v) {
        return;
    }
    m_showHidden = v;
    Q_EMIT settingsChanged();
    rebuild();
}

void Router::setShowMonitors(bool v)
{
    if (m_showMonitors == v) {
        return;
    }
    m_showMonitors = v;
    Q_EMIT settingsChanged();
    scheduleSave();
    rebuild();
}

void Router::setOrderFrozen(bool v)
{
    if (m_orderFrozen == v) {
        return;
    }
    // While the popup is closed the order stays live (new apps go to their
    // alphabetical spot right away), so opening it changes nothing on screen;
    // while it's open the order is frozen so nothing moves under the cursor.
    m_orderFrozen = v;
    if (!v) {
        rebuild();
    }
    Q_EMIT orderFrozenChanged();
}

void Router::scheduleSave()
{
    m_saveTimer.start();
}

void Router::load()
{
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("rules")).toArray()) {
        const QJsonObject o = v.toObject();
        Rule r{o.value(QStringLiteral("from")).toString(), o.value(QStringLiteral("to")).toString(), o.value(QStringLiteral("connect")).toBool(true)};
        if (!r.src.isEmpty() && !r.dst.isEmpty() && r.src != r.dst) { // self-loops are not allowed
            m_rules.insert(ruleKey(r.src, r.dst), r);
        }
    }
    for (const QJsonValue &v : root.value(QStringLiteral("hidden")).toArray()) {
        m_userHidden.insert(v.toString());
    }
    for (const QJsonValue &v : root.value(QStringLiteral("shown")).toArray()) {
        m_userShown.insert(v.toString());
    }
    const QJsonObject meta = root.value(QStringLiteral("meta")).toObject();
    for (auto it = meta.begin(); it != meta.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Meta m{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("icon")).toString(), o.value(QStringLiteral("app")).toBool()};
        m.src = o.value(QStringLiteral("src")).toBool();
        m.dst = o.value(QStringLiteral("dst")).toBool();
        m.lastSeen = qint64(o.value(QStringLiteral("lastSeen")).toDouble());
        m_meta.insert(it.key(), m);
    }
    m_showMonitors = root.value(QStringLiteral("showMonitors")).toBool(false);
    pruneMeta();
}

// Every app and device ever seen gets a meta entry. Forget the ones not seen for
// 90 days that nothing refers to (no rule, not hidden or shown by hand), so the
// config does not grow forever. Entries from before lastSeen existed start aging now.
void Router::pruneMeta()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 maxAge = 90LL * 24 * 3600 * 1000;
    QSet<QString> used(m_userHidden.cbegin(), m_userHidden.cend());
    used.unite(m_userShown);
    for (const Rule &r : std::as_const(m_rules)) {
        used.insert(r.src);
        used.insert(r.dst);
    }
    bool changed = false;
    for (auto it = m_meta.begin(); it != m_meta.end();) {
        if (it->lastSeen <= 0) {
            it->lastSeen = now;
            changed = true;
        }
        if (now - it->lastSeen > maxAge && !used.contains(it.key())) {
            it = m_meta.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) {
        scheduleSave();
    }
}

void Router::save()
{
    QJsonArray rules;
    QStringList ruleKeys = m_rules.keys();
    ruleKeys.sort();
    for (const QString &k : std::as_const(ruleKeys)) {
        const Rule &r = m_rules[k];
        rules.append(QJsonObject{{QStringLiteral("from"), r.src}, {QStringLiteral("to"), r.dst}, {QStringLiteral("connect"), r.connect}});
    }
    QStringList hiddenList(m_userHidden.cbegin(), m_userHidden.cend());
    hiddenList.sort();
    QStringList shownList(m_userShown.cbegin(), m_userShown.cend());
    shownList.sort();
    QJsonObject meta;
    for (auto it = m_meta.cbegin(); it != m_meta.cend(); ++it) {
        meta.insert(it.key(), QJsonObject{{QStringLiteral("name"), it->name}, {QStringLiteral("icon"), it->icon}, {QStringLiteral("app"), it->app},
                                          {QStringLiteral("src"), it->src}, {QStringLiteral("dst"), it->dst},
                                          {QStringLiteral("lastSeen"), double(it->lastSeen)}});
    }
    const QJsonObject root{
        {QStringLiteral("version"), 1},
        {QStringLiteral("rules"), rules},
        {QStringLiteral("hidden"), QJsonArray::fromStringList(hiddenList)},
        {QStringLiteral("shown"), QJsonArray::fromStringList(shownList)},
        {QStringLiteral("meta"), meta},
        {QStringLiteral("showMonitors"), m_showMonitors},
    };
    QDir().mkpath(QFileInfo(configPath()).absolutePath());
    QSaveFile f(configPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

// ============================================================ volume, default device

QList<uint32_t> Router::levelNodes(const QString &key, bool sourceSide) const
{
    const Side &side = sourceSide ? m_src : m_dst;
    const auto e = side.endpoints.constFind(key);
    QList<uint32_t> list;
    if (e == side.endpoints.cend() || e->monitor) {
        return list; // a monitor's level is its sink's: set that on the sink
    }
    for (uint32_t n : e->nodes) {
        if (m_graph.nodes().value(n).volume >= 0) {
            list.append(n);
        }
    }
    return list;
}

int Router::volume(const QString &key, bool sourceSide, int) const
{
    float v = -1;
    for (uint32_t n : levelNodes(key, sourceSide)) {
        v = std::max(v, m_graph.nodes().value(n).volume);
    }
    return v < 0 ? -1 : int(std::lround(v * 100));
}

bool Router::volumeMuted(const QString &key, bool sourceSide, int) const
{
    const auto nodes = levelNodes(key, sourceSide);
    return !nodes.isEmpty() && std::all_of(nodes.cbegin(), nodes.cend(), [this](uint32_t n) {
        return m_graph.nodes().value(n).muteSwitch;
    });
}

void Router::setVolume(const QString &key, bool sourceSide, int percent)
{
    for (uint32_t n : levelNodes(key, sourceSide)) {
        m_graph.setVolume(n, std::clamp(percent, 0, 150) / 100.0f);
    }
}

void Router::setVolumeMuted(const QString &key, bool sourceSide, bool muted)
{
    for (uint32_t n : levelNodes(key, sourceSide)) {
        m_graph.setMute(n, muted);
    }
}

// The node name the system would use if this endpoint became the default: a sink on
// the destination side, a source on the source side (any device, filter or virtual).
QString Router::defaultCandidate(const QString &key, bool sourceSide) const
{
    const Side &side = sourceSide ? m_src : m_dst;
    const auto e = side.endpoints.constFind(key);
    if (e == side.endpoints.cend() || e->monitor || e->app) {
        return {};
    }
    const QLatin1String cls = sourceSide ? QLatin1String("Audio/Source") : QLatin1String("Audio/Sink");
    for (uint32_t n : e->nodes) {
        const Props &p = m_graph.nodes().value(n).props;
        if (p.value(QStringLiteral("media.class")).startsWith(cls)) {
            return p.value(QStringLiteral("node.name"));
        }
    }
    return {};
}

bool Router::canBeDefault(const QString &key, bool sourceSide, int) const
{
    return !defaultCandidate(key, sourceSide).isEmpty();
}

bool Router::isDefault(const QString &key, bool sourceSide, int) const
{
    const QString name = defaultCandidate(key, sourceSide);
    return !name.isEmpty() && name == (sourceSide ? m_graph.defaultSource() : m_graph.defaultSink());
}

void Router::makeDefault(const QString &key, bool sourceSide)
{
    const QString name = defaultCandidate(key, sourceSide);
    if (!name.isEmpty()) {
        m_graph.setDefault(!sourceSide, name);
    }
}
