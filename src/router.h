// SPDX-License-Identifier: MIT
// Groups PipeWire nodes into "endpoints" (one per app or device), exposes them
// to QML, and keeps remembered connections alive across app/stream restarts.
#pragma once

#include "appinfo.h"
#include "mediainfo.h"
#include "pwgraph.h"
#include "windowindex.h"

#include <QAbstractListModel>
#include <QHash>
#include <QSet>
#include <QTimer>

struct Endpoint {
    QString key;
    QString name;
    QString icon;
    QString subtitle;
    QString owner; // creator app of a virtual device
    bool app = false;
    bool active = false; // something is running through it right now
    bool present = false; // false: remembered but not running ("ghost")
    bool hidden = false; // hidden by the user or by the junk filter
    bool monitor = false; // a sink's monitor (only on the source side)
    bool sharing = false; // a capture column of an app that is sharing its screen right now
    QList<uint32_t> nodes;
    QList<uint32_t> junkNodes; // internal helpers, kept out of routing
    // Streams that consume what this destination collects (e.g. the app's own recording
    // of its screen-share device). Anything linked into them ends up here too, so it is
    // shown and can be cut; new connections never go to them directly.
    QList<uint32_t> taps;
    QList<uint32_t> allNodes() const { return nodes + taps; }

    bool sameDisplay(const Endpoint &o) const
    {
        return key == o.key && name == o.name && icon == o.icon && subtitle == o.subtitle && app == o.app && active == o.active && present == o.present
            && hidden == o.hidden;
    }
};

class EndpointModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int appCount READ appCount NOTIFY countChanged)
public:
    enum Roles { KeyRole = Qt::UserRole + 1, NameRole, IconRole, SubtitleRole, AppRole, ActiveRole, PresentRole, HiddenRole, FirstOfGroupRole };
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void update(const QList<Endpoint> &items);
    const QList<Endpoint> &items() const { return m_items; }
    int appCount() const;
    Q_INVOKABLE QString keyAt(int row) const { return row >= 0 && row < m_items.size() ? m_items[row].key : QString(); }

Q_SIGNALS:
    void countChanged();

private:
    QList<Endpoint> m_items;
};

class Router : public QObject
{
    Q_OBJECT
    Q_PROPERTY(EndpointModel *sources READ sources CONSTANT)
    Q_PROPERTY(EndpointModel *sinks READ sinks CONSTANT)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Bumped when volumes, mute switches or the default devices change.
    Q_PROPERTY(int levels READ levels NOTIFY levelsChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY settingsChanged)
    Q_PROPERTY(bool showMonitors READ showMonitors WRITE setShowMonitors NOTIFY settingsChanged)
    Q_PROPERTY(bool orderFrozen READ orderFrozen WRITE setOrderFrozen NOTIFY orderFrozenChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY revisionChanged)
    Q_PROPERTY(int ruleCount READ ruleCount NOTIFY revisionChanged)
    Q_PROPERTY(QStringList activePipes READ activePipes NOTIFY activePipesChanged)

public:
    enum LinkState { Off = 0, Partial = 1, On = 2, RememberedOn = 3, RememberedOff = 4, Unavailable = 5 };
    Q_ENUM(LinkState)

    explicit Router(QObject *parent = nullptr);

    EndpointModel *sources() { return &m_sources; }
    EndpointModel *sinks() { return &m_sinks; }
    int revision() const { return m_revision; }
    int levels() const { return m_levels; }
    bool connected() const { return m_graph.isConnected(); }

    bool showHidden() const { return m_showHidden; }
    void setShowHidden(bool v);
    bool showMonitors() const { return m_showMonitors; }
    void setShowMonitors(bool v);
    bool orderFrozen() const { return m_orderFrozen; }
    void setOrderFrozen(bool v);
    int hiddenCount() const { return m_hiddenCount; }
    int ruleCount() const { return int(m_rules.size()); }
    QStringList activePipes() const { return m_activePipes; }

    // `rev` is unused: QML passes router.revision so bindings re-evaluate on change.
    Q_INVOKABLE int linkState(const QString &src, const QString &dst, int rev = 0) const;
    Q_INVOKABLE bool isRemembered(const QString &src, const QString &dst, int rev = 0) const;
    // Connected, but every path is muted somewhere (nothing is heard).
    Q_INVOKABLE bool isMuted(const QString &src, const QString &dst, int rev = 0) const;
    // Connected only through processing other apps share: can't be switched off alone.
    Q_INVOKABLE bool isLocked(const QString &src, const QString &dst, int rev = 0) const;
    // A line for the tooltip: what it passes through, or where it is muted.
    Q_INVOKABLE QString flowNote(const QString &src, const QString &dst, int rev = 0) const;
    Q_INVOKABLE void toggle(const QString &src, const QString &dst);
    Q_INVOKABLE void setHidden(const QString &key, bool hidden);
    Q_INVOKABLE bool hasRules(const QString &key, int rev = 0) const;
    Q_INVOKABLE void forget(const QString &key);
    Q_INVOKABLE void forgetAll();

    // Volume of an endpoint on one side (an app's playback as a source, its recording
    // as a destination) in percent, or -1 if it has none. Pass Router.levels as `lv`.
    Q_INVOKABLE int volume(const QString &key, bool sourceSide, int lv = 0) const;
    Q_INVOKABLE bool volumeMuted(const QString &key, bool sourceSide, int lv = 0) const;
    Q_INVOKABLE void setVolume(const QString &key, bool sourceSide, int percent);
    Q_INVOKABLE void setVolumeMuted(const QString &key, bool sourceSide, bool muted);
    // The system default output (destination side) or input (source side).
    Q_INVOKABLE bool canBeDefault(const QString &key, bool sourceSide, int lv = 0) const;
    Q_INVOKABLE bool isDefault(const QString &key, bool sourceSide, int lv = 0) const;
    Q_INVOKABLE void makeDefault(const QString &key, bool sourceSide);


Q_SIGNALS:
    void revisionChanged();
    void levelsChanged();
    void connectedChanged();
    void settingsChanged();
    void orderFrozenChanged();
    void activePipesChanged();

private:
    struct Rule {
        QString src, dst;
        bool connect = true;
    };
    struct Meta {
        QString name, icon;
        bool app = false;
        bool src = false, dst = false; // has been seen as a source / destination
        qint64 lastSeen = 0; // ms since epoch, day precision is enough
    };
    bool appWindowOpen(const QString &key) const;
    bool knownOn(const QString &key, bool sourceSide) const;
    struct Side {
        QHash<QString, Endpoint> endpoints; // present endpoints by key
    };

    void rebuild();
    void reconcile();
    void scheduleSave();
    void pruneMeta();
    void load();
    void save();

    QList<QPair<uint32_t, uint32_t>> desiredPairs(uint32_t srcNode, bool srcMonitor, uint32_t dstNode) const;
    QList<const PwPort *> nodePorts(uint32_t node, bool output, bool monitor) const;
    bool junk(const PwNode &node, const PwClient *client) const;
    uint32_t ownDeviceTarget(const PwNode &node, const PwClient *client) const;
    const PwNode *streamTarget(const PwNode &node) const;
    QString nowPlaying(const Endpoint &e) const;
    bool capturesOtherAudio(const PwNode &node) const;
    QList<uint32_t> targetNodes(const Endpoint &s, const Endpoint &d) const;
    QList<Endpoint> ordered(const QHash<QString, Endpoint> &present, bool sourceSide, QStringList &frozenOrder);
    void computeActivePipes();
    void shortenDeviceNames();
    void bump();

    static QString ruleKey(const QString &src, const QString &dst) { return src + QLatin1Char('\x1f') + dst; }

    PwGraph m_graph;
    WindowIndex m_windows;
    AppInfo m_appInfo;
    MediaInfo m_media;
    EndpointModel m_sources;
    EndpointModel m_sinks;
    Side m_src, m_dst;
    QSet<quint64> m_linked; // (outPort << 32) | inPort
    // How audio actually gets from a source node to a destination node, following
    // links and passing through filter chains and loopbacks (nodes in a link group).
    struct Flow {
        bool direct = false; // a plain link between the two
        bool indirect = false; // through at least one filter chain / loopback
        bool audible = false; // some path is not muted anywhere
        bool cuttable = true; // every indirect path has a link only this pair uses
        QList<uint32_t> cut; // those links: removing them stops just this pair
        QStringList via; // names of the chains it passes through
        QString mutedAt; // where the (first) muted path goes silent
    };
    QHash<quint64, Flow> m_flows; // (srcNode << 32) | dstNode
    QSet<uint32_t> m_junk; // internal helper nodes of this rebuild
    void computeFlows();
    void collapseChains();
    void attachTaps();
    Flow flow(uint32_t srcNode, uint32_t dstNode) const
    {
        return m_flows.value((quint64(srcNode) << 32) | dstNode);
    }

    QHash<QString, Rule> m_rules;
    QHash<QString, Meta> m_meta;
    QSet<QString> m_userHidden;
    QSet<QString> m_userShown; // junk the user explicitly wants to see
    QHash<QString, QList<qint64>> m_enforceLog; // anti-tug-of-war guard per rule

    QStringList m_srcOrder, m_dstOrder;
    QStringList m_activePipes;
    bool m_showHidden = false;
    bool m_showMonitors = false;
    bool m_orderFrozen = false;
    int m_hiddenCount = 0;
    int m_revision = 0;
    int m_levels = 0;
    QList<uint32_t> levelNodes(const QString &key, bool sourceSide) const;
    QString defaultCandidate(const QString &key, bool sourceSide) const;

    QTimer m_rebuildTimer;
    QTimer m_saveTimer;
};
