// SPDX-License-Identifier: MIT
// Thin, single-threaded mirror of the PipeWire graph.
// The PipeWire loop is driven from the Qt event loop through its fd,
// so there is no extra thread, no locking and zero wakeups while idle.
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <memory>

struct pw_loop;
struct pw_context;
struct pw_core;
struct pw_registry;
struct pw_proxy;
class QSocketNotifier;

using Props = QHash<QString, QString>;

struct PwPort {
    uint32_t id = 0;
    uint32_t nodeId = 0;
    bool output = false;
    bool monitor = false;
    bool audio = false;
    QString name;
    QString channel; // FL, FR, MONO, AUX0, ... (may be empty for JACK ports)
    int index = 0; // port.id within the node and direction
};

struct PwLink {
    uint32_t id = 0;
    uint32_t outNode = 0, outPort = 0, inNode = 0, inPort = 0;
};

struct PwNode {
    uint32_t id = 0;
    uint32_t clientId = 0;
    Props props; // merged global + info props
    bool running = false;
    bool ready = false; // its full properties (info) have arrived, not just the global's
    // From the node's Props param. A muted (or zero-volume) node passes silence on its
    // normal outputs; monitorMute does the same for a sink's monitor outputs.
    bool mute = false;
    bool monitorMute = false;
    // For the volume controls: the loudest channel on the user-facing (cubic) scale,
    // 1.0 = 100 %, or -1 when the node has no volume; and its own mute switch.
    float volume = -1.0f;
    int channels = 0;
    bool muteSwitch = false;
};

struct PwClient {
    uint32_t id = 0;
    Props props;
};

class PwGraph : public QObject
{
    Q_OBJECT
public:
    explicit PwGraph(QObject *parent = nullptr);
    ~PwGraph() override;

    bool isConnected() const { return m_core != nullptr; }

    const QHash<uint32_t, PwNode> &nodes() const { return m_nodes; }
    const QHash<uint32_t, PwPort> &ports() const { return m_ports; }
    const QHash<uint32_t, PwLink> &links() const { return m_links; }
    const QHash<uint32_t, PwClient> &clients() const { return m_clients; }

    // Creates a lingering link (it survives this process).
    void createLink(const PwPort &out, const PwPort &in);
    void destroyLink(uint32_t linkId);
    bool isPending(uint32_t outPort, uint32_t inPort) const;

    // Volume (cubic scale, 1.0 = 100 %) and mute of a node. Device nodes are set
    // through their device's active route, as other mixers do, so the hardware
    // mixer is used and the session manager keeps the value.
    void setVolume(uint32_t nodeId, float volume);
    void setMute(uint32_t nodeId, bool mute);

    // The "default" metadata: the node names of the current default sink / source,
    // and choosing new ones.
    QString defaultSink() const { return m_defaults.value(QStringLiteral("default.audio.sink")); }
    QString defaultSource() const { return m_defaults.value(QStringLiteral("default.audio.source")); }
    void setDefault(bool sink, const QString &nodeName);

Q_SIGNALS:
    // Coalesced: emitted at most once per event-loop pass after graph mutations.
    void changed();
    void connectedChanged();
    // Volumes, mute switches or the defaults changed (coalesced like changed()).
    void levelsChanged();

public:
    // Called from C callbacks. Not part of the public API.
    struct Private;
    std::unique_ptr<Private> d;

    void markChanged();
    void onNodeInfo(uint32_t id, const Props &props, bool hasProps, int state);
    void onNodeMute(uint32_t id, bool mute, bool monitorMute, float volume, int channels, bool muteSwitch);
    void onDeviceRoute(uint32_t deviceId, int routeIndex, int routeDevice);
    void onMetadata(const char *key, const char *value);
    void onClientInfo(uint32_t id, const Props &props);
    void onGlobal(uint32_t id, const char *type, const Props &props);
    void onGlobalRemove(uint32_t id);
    void onCoreError(uint32_t id, int res, const char *message);
    void onLinkProxyDone(quint64 pendingKey, pw_proxy *proxy, bool failed);

private:
    void connectToPipeWire();
    void disconnectFromPipeWire();
    void iterate();

    pw_loop *m_loop = nullptr;
    pw_context *m_context = nullptr;
    pw_core *m_core = nullptr;
    pw_registry *m_registry = nullptr;
    QSocketNotifier *m_notifier = nullptr;
    QTimer m_reconnectTimer;
    QTimer m_changeTimer;
    QTimer m_levelsTimer;
    void markLevelsChanged();
    bool setRouteProps(uint32_t nodeId, bool isMute, float volume, bool mute);

    QHash<uint32_t, PwNode> m_nodes;
    QHash<uint32_t, PwPort> m_ports;
    QHash<uint32_t, PwLink> m_links;
    QHash<uint32_t, PwClient> m_clients;
    QHash<uint32_t, QHash<int, int>> m_routes; // device id -> route device -> active route index
    QHash<QString, QString> m_defaults; // "default.audio.sink" -> node name
    QHash<quint64, qint64> m_pending; // (outPort << 32) | inPort -> msecs since epoch
};
