#pragma once
#include "portal_identity.hpp"
#include <pipewire/pipewire.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <unistd.h>

namespace riox::wayland {
// The portal's restricted remote is the only connection used here. An
// unrelated PipeWire client or a compositor PID cannot identify an app.
class PortalNodes {
  struct Node {
    StreamIdentity &identity;
    pw_node *proxy = nullptr;
    spa_hook hook{};
    pw_node_events events{};
    explicit Node(StreamIdentity &value) : identity(value) {
      events.version = PW_VERSION_NODE_EVENTS;
      events.info = [](void *data, const pw_node_info *info) {
        if (info->props) static_cast<Node *>(data)->read(info->props);
      };
    }
    void read(const spa_dict *props) {
      identity.streamName(spa_dict_lookup(props, PW_KEY_MEDIA_NAME));
      identity.streamName(spa_dict_lookup(props, PW_KEY_NODE_NAME));
    }
  };
  std::map<uint32_t, Node> nodes;
  pw_core *core = nullptr;
  pw_registry *registry = nullptr;
  int seq = -1;
  bool finished = false;

  void bind(uint32_t id, const char *type, uint32_t version, const spa_dict *props) {
    auto it = nodes.find(id);
    if (it == nodes.end() || !props || strcmp(type, PW_TYPE_INTERFACE_Node)) return;
    auto &n = it->second;
    if (n.proxy || !n.identity.matches(spa_dict_lookup(props, PW_KEY_OBJECT_SERIAL)))
      return;
    n.read(props);
    // media.name may be omitted from the registry's global properties.
    n.proxy = static_cast<pw_node *>(pw_registry_bind(
        registry, id, type, std::min(version, uint32_t(PW_VERSION_NODE)), 0));
    if (!n.proxy) return;
    pw_node_add_listener(n.proxy, &n.hook, &n.events, &n);
    seq = pw_core_sync(core, PW_ID_CORE, seq);
  }
  void query(pw_loop *loop) {
    registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
    if (!registry) return;
    spa_hook coreHook{}, registryHook{};
    pw_core_events coreEvents{};
    coreEvents.version = PW_VERSION_CORE_EVENTS;
    coreEvents.done = [](void *data, uint32_t id, int seq) {
      auto &self = *static_cast<PortalNodes *>(data);
      if (id == PW_ID_CORE && seq == self.seq) self.finished = true;
    };
    pw_registry_events events{};
    events.version = PW_VERSION_REGISTRY_EVENTS;
    events.global = [](void *data, uint32_t id, uint32_t, const char *type,
                       uint32_t version, const spa_dict *props) {
      static_cast<PortalNodes *>(data)->bind(id, type, version, props);
    };
    pw_core_add_listener(core, &coreHook, &coreEvents, this);
    pw_registry_add_listener(registry, &registryHook, &events, this);
    seq = pw_core_sync(core, PW_ID_CORE, 0);
    auto deadline = g_get_monotonic_time() + 250000;
    pw_loop_enter(loop);
    while (!finished && seq >= 0) {
      auto left = deadline - g_get_monotonic_time();
      if (left <= 0 || pw_loop_iterate(loop, int((left + 999) / 1000)) < 0)
        break;
    }
    pw_loop_leave(loop);
    for (auto &[id, n] : nodes)
      if (n.proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(n.proxy));
    pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
    spa_hook_remove(&coreHook);
  }

public:
  void add(uint32_t node, StreamIdentity &identity) {
    nodes.try_emplace(node, identity);
  }
  // Consume a separate descriptor. Never take ownership of GStreamer's fd.
  void read(int fd) {
    if (fd < 0) return;
    pw_init(nullptr, nullptr);
    auto loop = pw_loop_new(nullptr);
    auto context = loop ? pw_context_new(loop, nullptr, 0) : nullptr;
    if (context) {
      core = pw_context_connect_fd(context, fd, nullptr, 0);
      if (core) {
        query(loop);
        pw_core_disconnect(core);
      }
      pw_context_destroy(context);
    } else {
      close(fd);
    }
    if (loop) pw_loop_destroy(loop);
  }
};
} // namespace riox::wayland
