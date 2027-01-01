// Included in portal.cpp to share its bounded PipeWire frame reader.
class AutomaticDesktop final : public Desktop {
  struct Slot {
    AutoWindow info;
    std::unique_ptr<AutoCapture> capture;
    std::unique_ptr<Stream> stream;
    gint64 started = 0;
  };
  Options options;
  std::unique_ptr<AutoSource> source;
  std::map<Id, Slot> slots;
  std::set<std::string> approved;
  std::set<Id> stopped;

  bool eligible(const Window &w) const {
    const auto key = wayland::desktopId(w.app);
    if (key.empty() || (!approved.count("*") && !approved.count(key + ".desktop")))
      return false;
    if (options.policy.denied.count(key) || options.policy.denied.count(key + ".desktop"))
      return false;

    if (!options.titles.empty() && w.title.empty()) return false;
    return options.allowed(w);
  }
public:
  explicit AutomaticDesktop(const Options &o) : options(o) {
    if (!o.processes.empty())
      throw std::invalid_argument("自动共享无法核对进程名，请改用应用黑名单");
    for (const auto &app : o.autoApps) {
      if (app == "*") approved.insert(app);
      else {
        auto key = wayland::desktopId(app);
        if (key.empty() || app.find('/') != app.npos)
          throw std::invalid_argument("请填写有效的桌面应用标识");
        approved.insert(key + ".desktop");
      }
    }
    if (approved.empty() || (approved.size() > 1 && approved.count("*")))
      throw std::invalid_argument("请指定自动共享范围");
    gst_init(nullptr, nullptr);
    auto env = g_getenv("XDG_CURRENT_DESKTOP");
    auto desktop = env ? std::string(env) : std::string();
    if (desktop.find("GNOME") != desktop.npos) source = gnomeCapture();
#ifdef RIOX_KDE_CAPTURE
    else if (desktop.find("KDE") != desktop.npos) source = kdeCapture();
#endif
    else throw std::runtime_error("此桌面不支持扩展自动共享，请使用系统选窗");
  }
  bool canControl() const override { return false; }
  void reset() override {}
  bool input(const Window &, const Input &) override { return false; }
  void viewerDisconnected() override { slots.clear(); }
  std::vector<Window> list() override {
    while (g_main_context_iteration(nullptr, false)) {}
    auto current = source->list(approved);
    std::set<Id> seen;
    std::vector<Window> result;
    for (auto &info : current) {
      const auto &w = info.window;
      if (!eligible(w) || seen.size() >= 64 || !seen.insert(w.id).second ||
          stopped.count(w.id)) continue;
      auto &slot = slots[w.id];
      if (slot.capture && (slot.info.handle != info.handle || slot.info.window.app != w.app)) {
        slots.erase(w.id);
        continue;
      }
      if (!slot.capture) {
        slot.capture = source->open(info);
        slot.started = g_get_monotonic_time();
      }
      slot.info = info;
      if (!slot.capture) { slots.erase(w.id); continue; }
      slot.capture->pump();
      if (slot.capture->closed() ||
          (!slot.stream && g_get_monotonic_time() - slot.started > 5000000)) {
        // Never reopen a stream that the user stopped in the compositor.
        stopped.insert(w.id);
        slots.erase(w.id);
        continue;
      }
      auto node = slot.capture->node();
      if (!node) continue;
      if (!slot.stream) {
        slot.stream = std::make_unique<Stream>();
        if (auto serial = slot.capture->serial()) slot.stream->identity.serial = std::to_string(serial);
        slot.stream->start(node);
      }
      if (!slot.stream->current.valid()) slot.stream->update(0);
      if (slot.stream->current.valid()) {
        auto window = w;
        window.width = slot.stream->current.w;
        window.height = slot.stream->current.h;
        result.push_back(std::move(window));
      }
    }
    for (auto it = slots.begin(); it != slots.end();)
      if (!seen.count(it->first)) it = slots.erase(it);
      else ++it;
    return result;
  }
  Image capture(const Window &w) override {
    auto it = slots.find(w.id);
    if (it == slots.end() || !it->second.stream) return {};
    auto &slot = it->second;
    slot.capture->pump();
    if (slot.capture->closed()) return {};
    slot.stream->update(0);
    const auto &image = slot.stream->current;
    return image.w == w.width && image.h == w.height ? image : Image{};
  }
  Bytes icon(const Window &w) override { return desktopIcon(w.app); }
};
