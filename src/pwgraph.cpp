// SPDX-License-Identifier: MIT
#include "pwgraph.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QSocketNotifier>

#include <pipewire/pipewire.h>
#include <pipewire/extensions/metadata.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/parser.h>
#include <spa/utils/json.h>
#include <spa/pod/iter.h>
#include <spa/utils/result.h>

#include <cerrno>
#include <cmath>

namespace
{
Props toProps(const spa_dict *dict)
{
    Props p;
    if (!dict) {
        return p;
    }
    const spa_dict_item *item;
    spa_dict_for_each(item, dict)
    {
        p.insert(QString::fromUtf8(item->key), QString::fromUtf8(item->value ? item->value : ""));
    }
    return p;
}

quint64 pairKey(uint32_t out, uint32_t in)
{
    return (quint64(out) << 32) | in;
}

struct BoundObj {
    PwGraph *graph = nullptr;
    uint32_t id = 0;
    pw_proxy *proxy = nullptr;
    spa_hook objListener{};
};

struct LinkRequest {
    PwGraph *graph = nullptr;
    quint64 key = 0;
    pw_proxy *proxy = nullptr;
    spa_hook proxyListener{};
    bool finished = false;
};
} // namespace

struct PwGraph::Private {
    spa_hook coreListener{};
    spa_hook registryListener{};
    QHash<uint32_t, BoundObj *> nodeProxies;
    QHash<uint32_t, BoundObj *> clientProxies;
    QHash<uint32_t, BoundObj *> deviceProxies;
    BoundObj *metadata = nullptr; // the "default" metadata
    QList<LinkRequest *> linkRequests;
};

// ---------------------------------------------------------------- callbacks

static void nodeInfo(void *data, const pw_node_info *info)
{
    auto *b = static_cast<BoundObj *>(data);
    const bool hasProps = info->change_mask & PW_NODE_CHANGE_MASK_PROPS;
    const int state = (info->change_mask & PW_NODE_CHANGE_MASK_STATE) ? int(info->state) : -100;
    b->graph->onNodeInfo(b->id, hasProps ? toProps(info->props) : Props{}, hasProps, state);
}

// True if a float array pod is non-empty and all zero (every channel at 0 volume).
static bool allZero(const spa_pod *pod)
{
    float v[64];
    const uint32_t n = spa_pod_copy_array(pod, SPA_TYPE_Float, v, 64);
    if (n == 0) {
        return false;
    }
    for (uint32_t i = 0; i < n; ++i) {
        if (v[i] > 0.0f) {
            return false;
        }
    }
    return true;
}

static void nodeParam(void *data, int, uint32_t id, uint32_t, uint32_t, const spa_pod *param)
{
    if (id != SPA_PARAM_Props || !param || !spa_pod_is_object_type(param, SPA_TYPE_OBJECT_Props)) {
        return;
    }
    bool mute = false, softMute = false, monitorMute = false, silent = false, monitorSilent = false;
    float loudest = -1.0f;
    int channels = 0;
    bool any = false; // devices send a second Props object with only their own controls
    const auto *obj = reinterpret_cast<const spa_pod_object *>(param);
    const spa_pod_prop *prop;
    SPA_POD_OBJECT_FOREACH(obj, prop)
    {
        bool b = false;
        float f = 1.0f;
        switch (prop->key) {
        case SPA_PROP_mute:
            any = true;
            if (spa_pod_get_bool(&prop->value, &b) == 0) {
                mute = b;
            }
            break;
        case SPA_PROP_softMute:
            any = true;
            if (spa_pod_get_bool(&prop->value, &b) == 0) {
                softMute = b;
            }
            break;
        case SPA_PROP_monitorMute:
            any = true;
            if (spa_pod_get_bool(&prop->value, &b) == 0) {
                monitorMute = b;
            }
            break;
        case SPA_PROP_volume:
            any = true;
            if (spa_pod_get_float(&prop->value, &f) == 0 && f <= 0.0f) {
                silent = true;
            }
            break;
        case SPA_PROP_channelVolumes: {
            any = true;
            silent = silent || allZero(&prop->value);
            float v[64];
            const uint32_t n = spa_pod_copy_array(&prop->value, SPA_TYPE_Float, v, 64);
            channels = int(n);
            for (uint32_t i = 0; i < n; ++i) {
                loudest = std::max(loudest, v[i]);
            }
            break;
        }
        case SPA_PROP_monitorVolumes:
            any = true;
            monitorSilent = allZero(&prop->value);
            break;
        default:
            break;
        }
    }
    if (!any) {
        return;
    }
    auto *b = static_cast<BoundObj *>(data);
    b->graph->onNodeMute(b->id, mute || softMute || silent, monitorMute || monitorSilent,
                         loudest < 0 ? -1.0f : std::cbrt(loudest), channels, mute);
}

// A device's active routes (output port / input port in use), to set device volumes
// the way the session manager expects.
static void deviceParam(void *data, int, uint32_t id, uint32_t, uint32_t, const spa_pod *param)
{
    if (id != SPA_PARAM_Route || !param) {
        return;
    }
    int32_t index = -1, device = -1;
    if (spa_pod_parse_object(param, SPA_TYPE_OBJECT_ParamRoute, nullptr, SPA_PARAM_ROUTE_index, SPA_POD_Int(&index),
                             SPA_PARAM_ROUTE_device, SPA_POD_Int(&device))
        < 0) {
        return;
    }
    auto *b = static_cast<BoundObj *>(data);
    b->graph->onDeviceRoute(b->id, index, device);
}

static const pw_device_events kDeviceEvents = {
    .version = PW_VERSION_DEVICE_EVENTS,
    .info = nullptr,
    .param = deviceParam,
};

static int metadataProperty(void *data, uint32_t subject, const char *key, const char *, const char *value)
{
    if (subject == PW_ID_CORE) {
        static_cast<BoundObj *>(data)->graph->onMetadata(key, value);
    }
    return 0;
}

static const pw_metadata_events kMetadataEvents = {
    .version = PW_VERSION_METADATA_EVENTS,
    .property = metadataProperty,
};

static const pw_node_events kNodeEvents = {
    .version = PW_VERSION_NODE_EVENTS,
    .info = nodeInfo,
    .param = nodeParam,
};

static void clientInfo(void *data, const pw_client_info *info)
{
    auto *b = static_cast<BoundObj *>(data);
    if (info->change_mask & PW_CLIENT_CHANGE_MASK_PROPS) {
        b->graph->onClientInfo(b->id, toProps(info->props));
    }
}

static const pw_client_events kClientEvents = {
    .version = PW_VERSION_CLIENT_EVENTS,
    .info = clientInfo,
    .permissions = nullptr,
};

static void registryGlobal(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props)
{
    static_cast<PwGraph *>(data)->onGlobal(id, type, toProps(props));
}

static void registryGlobalRemove(void *data, uint32_t id)
{
    static_cast<PwGraph *>(data)->onGlobalRemove(id);
}

static const pw_registry_events kRegistryEvents = {
    .version = PW_VERSION_REGISTRY_EVENTS,
    .global = registryGlobal,
    .global_remove = registryGlobalRemove,
};

static void coreError(void *data, uint32_t id, int, int res, const char *message)
{
    static_cast<PwGraph *>(data)->onCoreError(id, res, message);
}

static const pw_core_events kCoreEvents = {
    .version = PW_VERSION_CORE_EVENTS,
    .info = nullptr,
    .done = nullptr,
    .ping = nullptr,
    .error = coreError,
    .remove_id = nullptr,
    .bound_id = nullptr,
    .add_mem = nullptr,
    .remove_mem = nullptr,
    .bound_props = nullptr,
};

static void linkBound(void *data, uint32_t)
{
    auto *r = static_cast<LinkRequest *>(data);
    r->graph->onLinkProxyDone(r->key, r->proxy, false);
}

static void linkError(void *data, int, int res, const char *message)
{
    auto *r = static_cast<LinkRequest *>(data);
    qWarning() << "plumb: link creation failed:" << spa_strerror(res) << message;
    r->graph->onLinkProxyDone(r->key, r->proxy, true);
}

static const pw_proxy_events kLinkProxyEvents = {
    .version = PW_VERSION_PROXY_EVENTS,
    .destroy = nullptr,
    .bound = linkBound,
    .removed = nullptr,
    .done = nullptr,
    .error = linkError,
    .bound_props = nullptr,
};

// ---------------------------------------------------------------- PwGraph

PwGraph::PwGraph(QObject *parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
    m_changeTimer.setSingleShot(true);
    m_changeTimer.setInterval(15); // batch bursts of registry events
    connect(&m_changeTimer, &QTimer::timeout, this, &PwGraph::changed);
    m_levelsTimer.setSingleShot(true);
    m_levelsTimer.setInterval(15);
    connect(&m_levelsTimer, &QTimer::timeout, this, &PwGraph::levelsChanged);

    m_reconnectTimer.setSingleShot(true);
    m_reconnectTimer.setInterval(1500);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &PwGraph::connectToPipeWire);

    m_loop = pw_loop_new(nullptr);
    pw_loop_enter(m_loop); // the Qt main thread owns this loop for its whole life
    m_context = pw_context_new(m_loop,
                               pw_properties_new(PW_KEY_APP_NAME, "Plumb", PW_KEY_APP_ID, "de.labystudio.plumb",
                                                 PW_KEY_APP_ICON_NAME, "de.labystudio.plumb", nullptr),
                               0);

    m_notifier = new QSocketNotifier(pw_loop_get_fd(m_loop), QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &PwGraph::iterate);

    connectToPipeWire();
}

PwGraph::~PwGraph()
{
    disconnectFromPipeWire();
    if (m_context) {
        pw_context_destroy(m_context);
    }
    if (m_loop) {
        pw_loop_leave(m_loop);
        pw_loop_destroy(m_loop);
    }
}

void PwGraph::iterate()
{
    pw_loop_iterate(m_loop, 0);
}

void PwGraph::connectToPipeWire()
{
    if (m_core) {
        return;
    }
    m_core = pw_context_connect(m_context, nullptr, 0);
    if (!m_core) {
        qWarning() << "plumb: cannot connect to PipeWire, retrying";
        m_reconnectTimer.start();
        return;
    }
    pw_core_add_listener(m_core, &d->coreListener, &kCoreEvents, this);
    m_registry = pw_core_get_registry(m_core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(m_registry, &d->registryListener, &kRegistryEvents, this);
    Q_EMIT connectedChanged();
}

void PwGraph::disconnectFromPipeWire()
{
    for (auto *b : std::as_const(d->nodeProxies)) {
        spa_hook_remove(&b->objListener);
        pw_proxy_destroy(b->proxy);
        delete b;
    }
    for (auto *b : std::as_const(d->clientProxies)) {
        spa_hook_remove(&b->objListener);
        pw_proxy_destroy(b->proxy);
        delete b;
    }
    for (auto *r : std::as_const(d->linkRequests)) {
        spa_hook_remove(&r->proxyListener);
        pw_proxy_destroy(r->proxy);
        delete r;
    }
    for (auto *b : std::as_const(d->deviceProxies)) {
        spa_hook_remove(&b->objListener);
        pw_proxy_destroy(b->proxy);
        delete b;
    }
    if (d->metadata) {
        spa_hook_remove(&d->metadata->objListener);
        pw_proxy_destroy(d->metadata->proxy);
        delete d->metadata;
        d->metadata = nullptr;
    }
    d->deviceProxies.clear();
    m_routes.clear();
    m_defaults.clear();
    d->nodeProxies.clear();
    d->clientProxies.clear();
    d->linkRequests.clear();

    if (m_registry) {
        spa_hook_remove(&d->registryListener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(m_registry));
        m_registry = nullptr;
    }
    if (m_core) {
        spa_hook_remove(&d->coreListener);
        pw_core_disconnect(m_core);
        m_core = nullptr;
    }
    m_nodes.clear();
    m_ports.clear();
    m_links.clear();
    m_clients.clear();
    m_pending.clear();
    markChanged();
    Q_EMIT connectedChanged();
}

void PwGraph::markChanged()
{
    if (!m_changeTimer.isActive()) {
        m_changeTimer.start();
    }
}

void PwGraph::onCoreError(uint32_t id, int res, const char *message)
{
    if (id == PW_ID_CORE && res == -EPIPE) {
        qWarning() << "plumb: PipeWire went away, reconnecting";
        // Tear down outside the callback.
        QTimer::singleShot(0, this, [this] {
            disconnectFromPipeWire();
            m_reconnectTimer.start();
        });
        return;
    }
    if (id == PW_ID_CORE) {
        qWarning() << "plumb: PipeWire core error" << spa_strerror(res) << message;
    }
}

void PwGraph::onGlobal(uint32_t id, const char *type, const Props &props)
{
    if (qstrcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
        PwNode node;
        node.id = id;
        node.props = props;
        node.clientId = props.value(QStringLiteral(PW_KEY_CLIENT_ID)).toUInt();
        m_nodes.insert(id, node);

        auto *b = new BoundObj;
        b->graph = this;
        b->id = id;
        b->proxy = static_cast<pw_proxy *>(pw_registry_bind(m_registry, id, type, PW_VERSION_NODE, 0));
        if (b->proxy) {
            pw_node_add_listener(reinterpret_cast<pw_node *>(b->proxy), &b->objListener, &kNodeEvents, b);
            // Mute/volume changes arrive as Props param events from now on.
            uint32_t ids[] = {SPA_PARAM_Props};
            pw_node_subscribe_params(reinterpret_cast<pw_node *>(b->proxy), ids, 1);
            d->nodeProxies.insert(id, b);
        } else {
            delete b;
        }
    } else if (qstrcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
        PwPort port;
        port.id = id;
        port.nodeId = props.value(QStringLiteral(PW_KEY_NODE_ID)).toUInt();
        port.output = props.value(QStringLiteral(PW_KEY_PORT_DIRECTION)) == QLatin1String("out");
        port.monitor = props.value(QStringLiteral(PW_KEY_PORT_MONITOR)) == QLatin1String("true");
        port.audio = props.value(QStringLiteral(PW_KEY_FORMAT_DSP)).contains(QLatin1String("audio"));
        port.name = props.value(QStringLiteral(PW_KEY_PORT_NAME));
        port.channel = props.value(QStringLiteral(PW_KEY_AUDIO_CHANNEL));
        port.index = props.value(QStringLiteral(PW_KEY_PORT_ID)).toInt();
        m_ports.insert(id, port);
    } else if (qstrcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
        PwLink link;
        link.id = id;
        link.outNode = props.value(QStringLiteral(PW_KEY_LINK_OUTPUT_NODE)).toUInt();
        link.outPort = props.value(QStringLiteral(PW_KEY_LINK_OUTPUT_PORT)).toUInt();
        link.inNode = props.value(QStringLiteral(PW_KEY_LINK_INPUT_NODE)).toUInt();
        link.inPort = props.value(QStringLiteral(PW_KEY_LINK_INPUT_PORT)).toUInt();
        m_links.insert(id, link);
        m_pending.remove(pairKey(link.outPort, link.inPort));
    } else if (qstrcmp(type, PW_TYPE_INTERFACE_Client) == 0) {
        PwClient client;
        client.id = id;
        client.props = props;
        m_clients.insert(id, client);

        auto *b = new BoundObj;
        b->graph = this;
        b->id = id;
        b->proxy = static_cast<pw_proxy *>(pw_registry_bind(m_registry, id, type, PW_VERSION_CLIENT, 0));
        if (b->proxy) {
            pw_client_add_listener(reinterpret_cast<pw_client *>(b->proxy), &b->objListener, &kClientEvents, b);
            d->clientProxies.insert(id, b);
        } else {
            delete b;
        }
    } else if (qstrcmp(type, PW_TYPE_INTERFACE_Device) == 0) {
        auto *b = new BoundObj;
        b->graph = this;
        b->id = id;
        b->proxy = static_cast<pw_proxy *>(pw_registry_bind(m_registry, id, type, PW_VERSION_DEVICE, 0));
        if (b->proxy) {
            pw_device_add_listener(reinterpret_cast<pw_device *>(b->proxy), &b->objListener, &kDeviceEvents, b);
            uint32_t ids[] = {SPA_PARAM_Route};
            pw_device_subscribe_params(reinterpret_cast<pw_device *>(b->proxy), ids, 1);
            d->deviceProxies.insert(id, b);
        } else {
            delete b;
        }
        return;
    } else if (qstrcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
        if (d->metadata || props.value(QStringLiteral("metadata.name")) != QLatin1String("default")) {
            return;
        }
        auto *b = new BoundObj;
        b->graph = this;
        b->id = id;
        b->proxy = static_cast<pw_proxy *>(pw_registry_bind(m_registry, id, type, PW_VERSION_METADATA, 0));
        if (b->proxy) {
            pw_metadata_add_listener(reinterpret_cast<pw_metadata *>(b->proxy), &b->objListener, &kMetadataEvents, b);
            d->metadata = b;
        } else {
            delete b;
        }
        return;
    } else {
        return;
    }
    markChanged();
}

void PwGraph::onGlobalRemove(uint32_t id)
{
    if (m_nodes.remove(id)) {
        if (auto *b = d->nodeProxies.take(id)) {
            spa_hook_remove(&b->objListener);
            pw_proxy_destroy(b->proxy);
            delete b;
        }
    } else if (m_ports.remove(id) || m_links.remove(id)) {
        // nothing else to clean
    } else if (m_clients.remove(id)) {
        if (auto *b = d->clientProxies.take(id)) {
            spa_hook_remove(&b->objListener);
            pw_proxy_destroy(b->proxy);
            delete b;
        }
    } else if (auto *b = d->deviceProxies.take(id)) {
        spa_hook_remove(&b->objListener);
        pw_proxy_destroy(b->proxy);
        delete b;
        m_routes.remove(id);
        return;
    } else if (d->metadata && d->metadata->id == id) {
        spa_hook_remove(&d->metadata->objListener);
        pw_proxy_destroy(d->metadata->proxy);
        delete d->metadata;
        d->metadata = nullptr;
        m_defaults.clear();
        markLevelsChanged();
        return;
    } else {
        return;
    }
    markChanged();
}

void PwGraph::onNodeInfo(uint32_t id, const Props &props, bool hasProps, int state)
{
    auto it = m_nodes.find(id);
    if (it == m_nodes.end()) {
        return;
    }
    bool dirty = false;
    if (hasProps) {
        for (auto p = props.cbegin(); p != props.cend(); ++p) {
            if (it->props.value(p.key()) != p.value()) {
                it->props.insert(p.key(), p.value());
                dirty = true;
            }
        }
        it->clientId = it->props.value(QStringLiteral(PW_KEY_CLIENT_ID)).toUInt();
        if (!it->ready) {
            it->ready = true;
            dirty = true;
        }
    }
    if (state != -100) {
        const bool running = state == PW_NODE_STATE_RUNNING;
        if (running != it->running) {
            it->running = running;
            dirty = true;
        }
    }
    if (dirty) {
        markChanged();
    }
}

void PwGraph::onNodeMute(uint32_t id, bool mute, bool monitorMute, float volume, int channels, bool muteSwitch)
{
    auto it = m_nodes.find(id);
    if (it == m_nodes.end()) {
        return;
    }
    if (it->volume != volume || it->channels != channels || it->muteSwitch != muteSwitch) {
        it->volume = volume;
        it->channels = channels;
        it->muteSwitch = muteSwitch;
        markLevelsChanged();
    }
    if (it->mute == mute && it->monitorMute == monitorMute) {
        return; // volume changes that don't silence anything need no rebuild
    }
    it->mute = mute;
    it->monitorMute = monitorMute;
    markChanged();
}

void PwGraph::markLevelsChanged()
{
    if (!m_levelsTimer.isActive()) {
        m_levelsTimer.start();
    }
}

void PwGraph::onDeviceRoute(uint32_t deviceId, int routeIndex, int routeDevice)
{
    m_routes[deviceId].insert(routeDevice, routeIndex);
}

void PwGraph::onMetadata(const char *key, const char *value)
{
    if (!key) { // everything cleared
        m_defaults.clear();
        markLevelsChanged();
        return;
    }
    const QString k = QString::fromUtf8(key);
    if (!k.startsWith(QLatin1String("default.audio."))) {
        return;
    }
    // The value is JSON: { "name": "<node.name>" }.
    QString name;
    if (value) {
        spa_json it[2];
        spa_json_init(&it[0], value, strlen(value));
        char k2[64], v[512];
        if (spa_json_enter_object(&it[0], &it[1]) > 0) {
            while (spa_json_get_string(&it[1], k2, sizeof k2) > 0) {
                if (strcmp(k2, "name") == 0) {
                    if (spa_json_get_string(&it[1], v, sizeof v) > 0) {
                        name = QString::fromUtf8(v);
                    }
                    break;
                }
                const char *skip;
                if (spa_json_next(&it[1], &skip) <= 0) {
                    break;
                }
            }
        }
    }
    if (m_defaults.value(k) != name) {
        m_defaults.insert(k, name);
        markLevelsChanged();
    }
}

namespace
{
// A Props object with either channelVolumes (all channels at one level) or mute.
spa_pod *buildProps(spa_pod_builder *b, bool isMute, float volume, bool mute, int channels)
{
    spa_pod_frame f;
    spa_pod_builder_push_object(b, &f, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
    if (isMute) {
        spa_pod_builder_prop(b, SPA_PROP_mute, 0);
        spa_pod_builder_bool(b, mute);
    } else {
        float v[64];
        const int n = std::clamp(channels, 1, 64);
        const float linear = volume * volume * volume; // the cubic scale mixers show
        for (int i = 0; i < n; ++i) {
            v[i] = linear;
        }
        spa_pod_builder_prop(b, SPA_PROP_channelVolumes, 0);
        spa_pod_builder_array(b, sizeof(float), SPA_TYPE_Float, n, v);
    }
    return static_cast<spa_pod *>(spa_pod_builder_pop(b, &f));
}
} // namespace

bool PwGraph::setRouteProps(uint32_t nodeId, bool isMute, float volume, bool mute)
{
    const PwNode node = m_nodes.value(nodeId);
    bool okDev = false, okRoute = false;
    const uint32_t deviceId = node.props.value(QStringLiteral("device.id")).toUInt(&okDev);
    const int routeDevice = node.props.value(QStringLiteral("card.profile.device")).toInt(&okRoute);
    if (!okDev || !okRoute) {
        return false;
    }
    auto *dev = d->deviceProxies.value(deviceId);
    const auto routes = m_routes.constFind(deviceId);
    if (!dev || routes == m_routes.cend() || !routes->contains(routeDevice)) {
        return false;
    }
    uint8_t buf[2048];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
    spa_pod_frame f;
    spa_pod_builder_push_object(&b, &f, SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_Route);
    spa_pod_builder_add(&b, SPA_PARAM_ROUTE_index, SPA_POD_Int(routes->value(routeDevice)), SPA_PARAM_ROUTE_device, SPA_POD_Int(routeDevice), 0);
    spa_pod_builder_prop(&b, SPA_PARAM_ROUTE_props, 0);
    buildProps(&b, isMute, volume, mute, node.channels);
    spa_pod_builder_prop(&b, SPA_PARAM_ROUTE_save, 0);
    spa_pod_builder_bool(&b, true);
    auto *param = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f));
    pw_device_set_param(reinterpret_cast<pw_device *>(dev->proxy), SPA_PARAM_Route, 0, param);
    return true;
}

void PwGraph::setVolume(uint32_t nodeId, float volume)
{
    volume = std::max(0.0f, volume);
    if (setRouteProps(nodeId, false, volume, false)) {
        return;
    }
    auto *n = d->nodeProxies.value(nodeId);
    if (!n) {
        return;
    }
    uint8_t buf[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
    pw_node_set_param(reinterpret_cast<pw_node *>(n->proxy), SPA_PARAM_Props, 0, buildProps(&b, false, volume, false, m_nodes.value(nodeId).channels));
}

void PwGraph::setMute(uint32_t nodeId, bool mute)
{
    if (setRouteProps(nodeId, true, 0, mute)) {
        return;
    }
    auto *n = d->nodeProxies.value(nodeId);
    if (!n) {
        return;
    }
    uint8_t buf[256];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
    pw_node_set_param(reinterpret_cast<pw_node *>(n->proxy), SPA_PARAM_Props, 0, buildProps(&b, true, 0, mute, 0));
}

void PwGraph::setDefault(bool sink, const QString &nodeName)
{
    if (!d->metadata) {
        return;
    }
    const QByteArray json = QJsonDocument(QJsonObject{{QStringLiteral("name"), nodeName}}).toJson(QJsonDocument::Compact);
    pw_metadata_set_property(reinterpret_cast<pw_metadata *>(d->metadata->proxy), PW_ID_CORE,
                             sink ? "default.configured.audio.sink" : "default.configured.audio.source", "Spa:String:JSON", json.constData());
}

void PwGraph::onClientInfo(uint32_t id, const Props &props)
{
    auto it = m_clients.find(id);
    if (it == m_clients.end()) {
        return;
    }
    it->props.insert(props);
    markChanged();
}

void PwGraph::createLink(const PwPort &out, const PwPort &in)
{
    if (!m_core) {
        return;
    }
    const quint64 key = pairKey(out.id, in.id);
    if (isPending(out.id, in.id)) {
        return;
    }
    pw_properties *props = pw_properties_new(nullptr, nullptr);
    pw_properties_setf(props, PW_KEY_LINK_OUTPUT_NODE, "%u", out.nodeId);
    pw_properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", out.id);
    pw_properties_setf(props, PW_KEY_LINK_INPUT_NODE, "%u", in.nodeId);
    pw_properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", in.id);
    pw_properties_set(props, PW_KEY_OBJECT_LINGER, "true");

    auto *proxy = static_cast<pw_proxy *>(
        pw_core_create_object(m_core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
    pw_properties_free(props);
    if (!proxy) {
        return;
    }
    auto *r = new LinkRequest;
    r->graph = this;
    r->key = key;
    r->proxy = proxy;
    pw_proxy_add_listener(proxy, &r->proxyListener, &kLinkProxyEvents, r);
    d->linkRequests.append(r);
    m_pending.insert(key, QDateTime::currentMSecsSinceEpoch());
}

void PwGraph::onLinkProxyDone(quint64 pendingKey, pw_proxy *proxy, bool failed)
{
    // The link lingers server-side; our proxy is no longer needed.
    // Destroy it outside of the PipeWire callback.
    QTimer::singleShot(0, this, [this, pendingKey, proxy, failed] {
        for (int i = 0; i < d->linkRequests.size(); ++i) {
            LinkRequest *r = d->linkRequests[i];
            if (r->proxy == proxy) {
                spa_hook_remove(&r->proxyListener);
                pw_proxy_destroy(r->proxy);
                delete r;
                d->linkRequests.removeAt(i);
                break;
            }
        }
        // On success the pending marker is cleared when the link global arrives.
        if (failed && m_pending.remove(pendingKey)) {
            markChanged();
        }
    });
}

void PwGraph::destroyLink(uint32_t linkId)
{
    if (m_registry && m_links.contains(linkId)) {
        pw_registry_destroy(m_registry, linkId);
    }
}

bool PwGraph::isPending(uint32_t outPort, uint32_t inPort) const
{
    const auto it = m_pending.constFind(pairKey(outPort, inPort));
    // A request that never resolved stops blocking retries after a few seconds.
    return it != m_pending.cend() && QDateTime::currentMSecsSinceEpoch() - it.value() < 3000;
}
