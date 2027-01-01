#pragma once
#include "fusion.hpp"
#include <functional>
#include <algorithm>
namespace riox {
struct View {
  std::shared_ptr<Link> link;
  Surface s;
  std::string name;
  bool suppressed = false, separated = false;
  uint64_t lastFocus = 0;
  void focused() {
    static uint64_t serial = 0;
    lastFocus = ++serial;
    if (link) link->sync->focus(true);
  }
  virtual void hideRemote() {}
  void previewOnlyMode() {
    link->send({s.window.id, PreviewInterval, 0, 0, 10, s.version});
  }
  void restore() {
    if (!separated || !link) return;
    separated = false;
    link->send({s.window.id, PreviewInterval, 0, 0, 0, s.version});
    update(true, true);
  }
  virtual ~View() = default;
  virtual void update(bool newFrame, bool resized) = 0;
  void emitEvent(Action action, int x = 0, int y = 0, int value = 0) {
    if (suppressed || !link || separated)
      return;
    if ((action < Pause || action == Commit) && !s.control)
      return;
    if (action == Detach && !link->wantOutput) {
      // Keep the surface in the existing stream, but relinquish input.
      separated = true;
      link->send({s.window.id, Release});
      link->send({s.window.id, Resume});
      previewOnlyMode();
      hideRemote();
      return;
    }
    link->send({s.window.id, action, x, y, value, s.version});
  }
  virtual void refreshIcon() {}
  void commit(int c) {
    if (s.text && printable(c))
      emitEvent(Commit, 0, 0, c);
  }
  bool hasSourceIcon = false;
  void accept(const Surface &incoming) {
    bool resized = s.version != incoming.version;
    bool changed = s.pixels != incoming.pixels;
    bool refresh = changed || resized ||
                   s.window.title != incoming.window.title ||
                   s.control != incoming.control;
    bool newIcon = s.icon != incoming.icon || s.window.app != incoming.window.app ||
                   s.window.id != incoming.window.id;
    if (newIcon) {
      hasSourceIcon = false;
      if (incoming.icon && incoming.icon->size() == iconBytes)
        for (size_t i = 3; i < iconBytes; i += 4)
          if ((*incoming.icon)[i]) { hasSourceIcon = true; break; }
    }
    s = incoming;
    if (newIcon)
      refreshIcon();
    if (separated && resized) previewOnlyMode();
    if (!separated && refresh)
      update(changed, resized);
  }
  std::string title() const {
    return (s.window.title.empty() ? s.window.app : s.window.title) + "  —  " +
           name + (s.control ? "" : "  [只读]");
  }
};
struct Group {
  std::shared_ptr<Link> link;
  std::map<Id, std::unique_ptr<View>> views;
  std::string label, lastError;
  // Only keep identity across an interrupted stream. Never retain pixels or
  // show an entry after the source has removed it from a valid snapshot.
  std::map<Id, std::string> awaiting;
  explicit Group(std::string peer, std::string label, std::shared_ptr<Link> existing = {})
      : link(existing ? std::move(existing) : Link::connect(peer)), label(std::move(label)) {}
  ~Group() { link->disconnect(); }
  bool hasSeparated() const {
    for (auto &entry : views)
      if (entry.second->separated) return true;
    return false;
  }
  // Native launchers group windows by device and application. Once the
  // launcher has focus the current window is the last active one in the group.
  template<class Matches> bool detachTask(Matches matches, bool all) {
    View *current = nullptr;
    for (auto &[id, view] : views) {
      if (view->separated || !matches(*view)) continue;
      if (!current || view->lastFocus > current->lastFocus) current = view.get();
      if (all) view->emitEvent(Detach);
    }
    if (current && !all) current->emitEvent(Detach);
    return current != nullptr;
  }
  void restoreAll() {
    for (auto &entry : views) entry.second->restore();
  }
  void tick(const std::function<std::unique_ptr<View>()> &create) {
    link->sync->enabled = true;
    auto snap = link->read(lastError);
    if (!lastError.empty()) {
      for (auto &[id, view] : views)
        if (view->separated) awaiting[id] = view->s.window.app;
    }
    for (auto it = views.begin(); it != views.end();) {
      if (!snap.count(it->first)) {
        it->second->suppressed = true;
        it = views.erase(it);
      } else
        ++it;
    }
    for (auto &[id, s] : snap) {
      auto &v = views[id];
      if (!v) {
        v = create();
        v->link = link;
        v->name = label;
        auto prior = awaiting.find(id);
        v->separated = prior != awaiting.end() && prior->second == s.window.app;
      }
      v->accept(s);
    }
    if (lastError.empty()) awaiting.clear();
  }
};
} // namespace riox
