#include "stream.hpp"
#include "side.hpp"
#include "srvx.h"
#include "register.hpp"
#include <algorithm>
#include <thread>
#include <chrono>
#include <iostream>
namespace riox {
srvx_client *openMediaClient();
namespace {
using Client = std::unique_ptr<srvx_client, decltype(&srvx_client_close)>;
using Channel = std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)>;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr char service[] = "riox.window.v2";
constexpr uint32_t magic = 0x52495832, limit = 68 * 1024 * 1024;
void require(bool ok) {
  if (!ok)
    throw std::runtime_error("invalid window message");
}
void check(int result) {
  if (result)
    throw std::runtime_error(std::string(srvx_error_code()) + " " +
                             srvx_error_message());
}
void writePacket(srvx_channel *c, const Bytes &data) {
  require(data.size() <= limit);
  stream::send(c, data);
}
Bytes packet(srvx_channel *c) { return stream::receive(c, limit); }

constexpr uint32_t largeIcons = 1u << 20;
constexpr int legacySide = 48;
Bytes resizeIcon(const uint8_t *pixels, int from, int to) {
  Bytes out(to * to * 4);
  for (int y = 0; y < to; ++y)
    for (int x = 0; x < to; ++x)
      std::copy_n(pixels + 4 * ((y * from / to) * from + x * from / to),
                  4, out.data() + 4 * (y * to + x));
  return out;
}
constexpr uint32_t syncCap = 1u << 19;
constexpr uint32_t extras = 1u << 16;
// A viewer must explicitly request the virtual output. Legacy viewers only
// receive individual windows. These bits never select a physical monitor.
constexpr uint32_t outputCap = 1u << 17, outputRequest = 1u << 18;
constexpr uint32_t privacyCap = 1u << 21, privacyShift = 22;
struct Source {
  Clock::time_point captured{};
  int previewSeconds = 0;
  bool sentIcon = false;
  Window window;
  Encoder codec;
  uint32_t version = 0;
  bool paused = false, detached = false;
};
struct Host {
  Desktop &desk;
  const Options &options;
  side::Channels channels;
  std::shared_ptr<Sync> prefs = std::make_shared<Sync>();
  std::map<Id, Source> sources;
  uint32_t sequence = 0;
  bool output = false;
  Id active = 0;
  unsigned cursor = 0;
  uint32_t caps = supported();
  void reset() {
    desk.reset();
    active = 0;
  }
  unsigned privacyState = 0;
  ~Host() {
    if (!options.privacyLabel.empty()) desk.privacy(1, {});
    reset();
    if (output)
      desk.selectOutput(false);
    for (auto &[id, s] : sources)
      desk.discard(id);
    desk.viewerDisconnected();
  }
  void refresh() {
    std::set<Id> seen;
    uint64_t total = 0;
    for (auto &w : desk.list()) {
      if (!options.allowed(w) || !Image::bounds(w.width, w.height) ||
          seen.size() >= 64)
        continue;
      if (total + uint64_t(w.width) * w.height > 48000000)
        continue;
      total += uint64_t(w.width) * w.height;
      seen.insert(w.id);
      auto &s = sources[w.id];
      if (w.app != s.window.app || w.process != s.window.process)
        s.sentIcon = false;
      if (w.app != s.window.app || w.process != s.window.process ||
          s.window.width != w.width || s.window.height != w.height) {
        if (active == w.id)
          reset();
        desk.discard(w.id);
        s.codec = {};
        s.version = ++sequence;
      }
      s.window = std::move(w);
    }
    for (auto it = sources.begin(); it != sources.end();) {
      if (!seen.count(it->first)) {
        if (active == it->first)
          reset();
        desk.discard(it->first);
        it = sources.erase(it);
      } else
        ++it;
    }
  }
  void apply(Input ev) {
    auto found = sources.find(ev.id);
    if (found == sources.end())
      return;
    auto &s = found->second;
    if (ev.action == PreviewInterval) {
      if (s.version == ev.version && ev.value >= 0 && ev.value <= 10)
        s.previewSeconds = ev.value;
      return;
    }
    if (ev.action == Release) {
      if (active == ev.id)
        reset();
      return;
    }
    if (ev.action == Pause || ev.action == Detach || ev.action == Resume) {
      if (active == ev.id)
        reset();
      desk.discard(ev.id);
      s.paused = ev.action == Pause;
      s.detached = ev.action == Detach;
      s.codec = {};
      return;
    }
    if (options.readOnly || s.version != ev.version || s.paused || s.detached ||
        !s.codec.prev.valid())
      return;
    if (ev.action == Commit ? !printable(ev.value)
                            : (ev.action < Move || ev.action > Close))
      return;
    if (ev.action <= Scroll &&
        (ev.x < 0 || ev.y < 0 || ev.x > 65535 || ev.y > 65535))
      return;
    if (ev.action == Resize &&
        (!Image::bounds(ev.x, ev.y) || ev.x < 64 || ev.y < 48))
      return;
    if ((ev.action == KeyDown || ev.action == KeyUp) &&
        (ev.value < 1 || ev.value > 255))
      return;
    if ((ev.action == Down || ev.action == Up) &&
        (ev.value < 1 || ev.value > 3))
      return;
    if (ev.action == Scroll && (ev.value > 1200 || ev.value < -1200))
      return;
    if (active && active != ev.id)
      reset();
    active = ev.id;
    if (!desk.input(s.window, ev) || ev.action == Close || ev.action == Resize)
      reset();
  }
  void round(srvx_channel *c) {
    auto bytes = packet(c);
    Reader r{bytes};
    require(r.get() == magic);
    auto peerCaps = r.get();
    require(peerCaps & Lossless);
    if (privacyState != 3 && !options.readOnly && !options.privacyLabel.empty() && (peerCaps & privacyCap)) {
      auto cmd = (peerCaps >> privacyShift) & 3u;
      privacyState = desk.privacy(cmd == 1 || (cmd == 2 && privacyState == 1) ? cmd : 0,
                                  options.privacyLabel);
    } else if (privacyState == 2) {
      desk.privacy(1, {});
      privacyState = 3;
    }
    bool requested = desk.offersOutput() && (peerCaps & outputCap) &&
                     (peerCaps & outputRequest);
    if (requested != output) {
      reset();
      sources.clear();
      output = requested;
      desk.selectOutput(output);
    }
    auto count = r.get();
    require(count <= 512);
    refresh();
    for (unsigned i = 0; i < count; i++) {
      auto id = r.id();
      auto action = Action(r.get());
      Input ev{
          id,     action, int32_t(r.get()), int32_t(r.get()), int32_t(r.get()),
          r.get()};
      apply(ev);
    }
    r.end();
    auto now = Clock::now();
    std::vector<Source *> visible;
    for (auto &[id, s] : sources)
      if (!s.detached && !s.paused &&
          (!s.previewSeconds || !s.codec.prev.valid() ||
           now - s.captured >= std::chrono::seconds(s.previewSeconds)))
        visible.push_back(&s);
    Bytes frame;
    Source *target = nullptr;
    if (!visible.empty()) {
      target = visible[cursor++ % visible.size()];
      auto &s = *target;
      s.captured = now;
      auto image = desk.capture(s.window);
      // Input can change a terminal/browser title between enumeration and
      // capture. Revalidate the new title against policy before retrying.
      if (!image.valid() && count) {
        for (auto &w : desk.list()) {
          if (w.id == s.window.id && w.app == s.window.app &&
              w.process == s.window.process && w.width == s.window.width &&
              w.height == s.window.height && w.title != s.window.title &&
              options.allowed(w)) {
            s.window = std::move(w);
            image = desk.capture(s.window);
            break;
          }
        }
      }
      if (image.valid() && image.w == s.window.width &&
          image.h == s.window.height) {
        frame = s.codec.encode(std::move(image), options.preference,
                               caps & peerCaps);
      } else {
        if (active == s.window.id)
          reset();
        s.codec = {};
      }
    }
    std::map<uint32_t, std::string> apps;
    for (auto &[id, s] : sources)
      if (!s.detached && !s.previewSeconds && s.codec.prev.valid())
        apps[id >> 32] = s.window.process;
    bool syncOn = (peerCaps & syncCap) && !options.readOnly && !apps.empty();
    prefs->allowSystemAudio = options.allowSystemAudio;
    prefs->threshold = options.fileLimit;
    prefs->enabled = syncOn;
    channels.update(true, srvx_channel_peer(c), prefs, syncOn, apps);
    Writer response;
    response.put(magic);
    response.put(((peerCaps & privacyCap ? privacyState : 0u) << privacyShift) | (syncOn ? syncCap : 0u) | (options.readOnly ? 0u : 1u) |
                 (peerCaps & (extras | largeIcons)) |
                 (desk.offersOutput() ? peerCaps & outputCap : 0u) |
                 (output ? outputRequest : 0u));
    if (syncOn)
      response.id(std::chrono::duration_cast<std::chrono::microseconds>(
                      now.time_since_epoch())
                      .count());
    response.put(sources.size());
    for (auto &[id, s] : sources) {
      response.id(id);
      response.put(s.version);
      response.text(s.window.app.find_first_of("/\\") == std::string::npos
                        ? s.window.app
                        : s.window.process);
      response.text(s.window.title);
      response.put(s.window.width);
      response.put(s.window.height);
      response.put(s.detached ? 3
                   : !s.codec.prev.valid()
                       ? 0
                       : (&s == target && !frame.empty() ? 2 : 1));
      response.put(s.codec.current);
      if (peerCaps & extras) {
        Bytes icon;
        if (!s.sentIcon && !s.detached && !s.paused) {
          icon = desk.icon(s.window);
          s.sentIcon = true;
        }
        bool present = icon.size() == iconBytes;
        if (present && !(peerCaps & largeIcons))
          icon = resizeIcon(icon.data(), iconSide, legacySide);
        response.put(present);
        if (present)
          response.data.insert(response.data.end(), icon.begin(), icon.end());
      }
    }
    writePacket(c, response.data);
    if (!frame.empty())
      writePacket(c, frame);
  }
};
} // namespace

bool Options::allowed(const Window &w) const {
#ifdef _WIN32
  if (!w.hostPath.empty() &&
      (policy.denied.count(w.hostPath) ||
       processes.count(w.hostPath.substr(w.hostPath.rfind('\\') + 1))))
    return false;
#endif
  if (!w.id || !policy.publishes(w.app) || internalApp(w.process) ||
      mappedApp(w.app, w.title) || w.title.size() > 4096 ||
      w.title.find('\0') != std::string::npos || processes.count(w.process) ||
      excluded.count(std::to_string(w.id)))
    return false;
  for (auto &t : titles)
    if (w.title.find(t) != std::string::npos)
      return false;
  return true;
}

void publish(Desktop &desk, const Options &opts) {
  if (opts.policy.trusted.empty() || opts.policy.trusted.count("*"))
    throw std::runtime_error("specify trusted peer ID");
  Client client(openMediaClient(), srvx_client_close);
  uint32_t num = 0;
  check(registerDesktop(client.get(), service, &num));
  for (auto &peer : opts.policy.trusted)
    check(srvx_service_allow(client.get(), service, num, peer.c_str(), 1));
  std::cout << "Sharing application windows ("
            << (opts.readOnly ? "view only" : "control enabled") << ")"
            << std::endl;
  for (;;) {
    srvx_channel *raw = nullptr;
    if (srvx_channel_accept(client.get(), service, num, 1000, &raw)) {
      if (std::string(srvx_error_code()) == "TIMEOUT")
        continue;
      check(-1);
    }
    Channel ch(raw, srvx_channel_close);
    if (!opts.policy.trusted.count(srvx_channel_peer(raw)))
      continue;
    std::cerr << "Viewer connected: " << srvx_channel_peer(raw) << std::endl;
    try {
      auto sessionOptions = opts;
      sessionOptions.readOnly |=
          opts.viewers.count(srvx_channel_peer(raw)) != 0;
      Host host{desk, sessionOptions};
      for (;;)
        host.round(raw);
    } catch (const std::exception &e) {
      std::cerr << "Viewer disconnected: " << e.what() << std::endl;
    }
  }
}

std::shared_ptr<Link> Link::connect(std::string peer) {
  auto p = std::make_shared<Link>();
  p->peer = std::move(peer);
  std::thread([p] { p->loop(); }).detach();
  return p;
}
Snapshot Link::read(std::string &why) {
  std::lock_guard<std::mutex> l(lock);
  why = error;
  return latest;
}
void Link::send(Input ev) {
  std::lock_guard<std::mutex> l(lock);
  auto it = latest.find(ev.id);
  if (it == latest.end())
    return;
  if (receiveOnly && ev.action != Release &&
      (ev.action < Pause || ev.action == Commit))
    return;
  if (wantOutput && (ev.action == Close || ev.action == Detach)) {
    wantOutput = false;
    return;
  }
  if (!ev.version)
    ev.version = it->second.version;
  if (ev.action == Release || ev.action == Detach || ev.action == Pause) {
    ctrl = skipV = false;
    paste = {};
  }
  if (ev.action == Down || ev.action == KeyDown)
    sync->focus(true);
  if ((ev.action == KeyDown || ev.action == KeyUp) &&
      (ev.value == 17 || ev.value == 91))
    ctrl = ev.action == KeyDown;
  if (ev.action == KeyUp && ev.value == 86 && skipV) {
    skipV = false;
    return;
  }
  if (ev.action == KeyDown && ev.value == 86 && ctrl && sync->available &&
      sync->clipboard) {
    if (!skipV) {
      paste = ev;
      pasteStart = side::micros();
      pasteCycle = sync->exchange + 2;
      pasteId = 0;
      skipV = true;
    }
    return;
  }
  if (!events.empty() && ev.action == Move && events.back().action == Move &&
      events.back().id == ev.id)
    events.back() = ev;
  else if (events.size() < 512)
    events.push_back(ev);
  else {
    events.clear();
    for (auto &[id, s] : latest)
      events.push_back({id, Release});
  }
}
// Wait for a post-keypress clipboard poll. A paste immediately after a
// local copy must not paste the previous offer. Never replay into a changed
// view.
void Link::advancePaste() {
  if (!paste.id)
    return;
  if (!sync->available || !sync->focused || !sync->clipboard || receiveOnly ||
      !latest.count(paste.id) || latest.at(paste.id).version != paste.version ||
      side::micros() - pasteStart > 300000000ull ||
      (pasteId && pasteId != sync->offered)) {
    paste = {};
    return;
  }
  if (sync->exchange < pasteCycle)
    return;
  if (sync->offered && sync->ack != sync->offered) {
    if (!pasteId) {
      pasteId = sync->offered;
      sync->remoteFetch = true;
    }
    return;
  }
  if (events.size() > 500)
    return;
  auto key = [&](Action a, int code) {
    events.push_back({paste.id, a, 0, 0, code, paste.version});
  };
  if (!ctrl)
    key(KeyDown, 17);
  key(KeyDown, 86);
  key(KeyUp, 86);
  if (!ctrl)
    key(KeyUp, 17);
  paste = {};
}
void Link::loop() {
  uint32_t caps = supported();
  while (!stop) {
    try {
      Client client(openMediaClient(), srvx_client_close);
      srvx_channel *raw = nullptr;
      check(srvx_channel_open(client.get(), peer.c_str(), service, 1, "stream",
                              &raw));
      Channel ch(raw, srvx_channel_close);
      side::Channels channels;
      std::map<Id, Icon> icons;
      std::map<Id, Decoder> dec;
      while (!stop) {
        auto tick = Clock::now();
        Writer req;
        req.put(magic);
        auto privacy = privacyRequest.exchange(0);
        req.put((receiveOnly ? 0u : privacyCap | (privacy << privacyShift)) |
                (caps & codecMask.load()) | extras | largeIcons | outputCap |
                (sync->enabled && !receiveOnly ? syncCap : 0u) |
                (wantOutput && outputAvailable ? outputRequest : 0u));
        {
          std::lock_guard<std::mutex> l(lock);
          advancePaste();
          // Bound the work per request, especially for X11 keymap updates.
          size_t count = 0, commits = 0;
          while (count < events.size() && commits < 8) {
            if (events[count].action == Commit)
              commits++;
            count++;
          }
          req.put(count);
          for (size_t i = 0; i < count; ++i) {
            auto &ev = events[i];
            req.id(ev.id);
            req.put(ev.action);
            req.put(ev.x);
            req.put(ev.y);
            req.put(ev.value);
            req.put(ev.version);
          }
          events.erase(events.begin(), events.begin() + count);
        }
        writePacket(raw, req.data);
        auto bytes = packet(raw);
        Reader r{bytes};
        require(r.get() == magic);
        auto flags = r.get();
        privacySeen = privacyClock();
        privacyReply = (flags >> privacyShift) & 7u;
        outputAvailable = (flags & outputCap) != 0;
        if (!outputAvailable)
          wantOutput = false;
        bool control = flags & 1;
        auto videoStamp = (flags & syncCap) ? r.id() : 0;
        unsigned count = r.get();
        require(count <= 64);
        Snapshot next;
        uint64_t total = 0;
        bool received = false;
        while (count--) {
          auto id = r.id();
          auto version = r.get();
          auto app = r.text();
          auto title = r.text();
          auto w = r.get(), h = r.get();
          auto state = r.get();
          Codec codec = Codec(r.get());
          require(state <= 3 && id && !next.count(id) && Image::bounds(w, h));
          if (flags & extras) {
            auto present = r.get();
            require(present <= 1);
            if (present) {
              size_t n = (flags & largeIcons) ? iconBytes : legacySide * legacySide * 4;
              require(r.left() >= n);
              auto first = bytes.data() + r.pos;
              icons[id] = (flags & largeIcons)
                  ? std::make_shared<Bytes>(first, first + n)
                  : std::make_shared<Bytes>(resizeIcon(first, legacySide, iconSide));
              r.pos += n;
            }
          }
          if (state == 3)
            continue;
          total += uint64_t(w) * h;
          require(total <= 48000000);
          auto &s = next[id];
          s.window = {id, app, title, w, h};
          s.version = version;
          s.control = control && !receiveOnly.load();
          s.text = s.control && (flags & extras);
          s.icon = icons[id];
          s.codec = codec;
          auto &decoder = dec[id];
          if (!state)
            decoder = {};
          if (state == 2) {
            require(!received &&
                    (codec == Lossless || codec == H264 || codec == Wave) &&
                    (caps & codec));
            received = true;
            auto payload = packet(raw);
            try {
              decoder.decode(payload, codec, w, h);
            } catch (...) {
              if (codec != Lossless)
                caps &= ~uint32_t(codec);
              throw;
            }
          }
          s.pixels = decoder.prev;
        }
        r.end();
        std::map<uint32_t, std::string> apps;
        for (auto &[id, s] : next)
          if (s.control && s.pixels)
            apps[id >> 32] = s.window.app;
        if (received && videoStamp)
          sync->videoOffset = int64_t(side::micros()) - int64_t(videoStamp);
        channels.update(false, peer, sync,
                        (flags & syncCap) && !receiveOnly && control &&
                            sync->enabled && !apps.empty(),
                        apps);
        for (auto it = icons.begin(); it != icons.end();)
          if (!next.count(it->first))
            it = icons.erase(it);
          else
            ++it;
        for (auto it = dec.begin(); it != dec.end();)
          if (!next.count(it->first))
            it = dec.erase(it);
          else
            ++it;
        {
          std::lock_guard<std::mutex> l(lock);
          latest = std::move(next);
          error.clear();
        }
        std::this_thread::sleep_until(
            tick + std::chrono::milliseconds(intervalMs.load()));
      }
    } catch (const std::exception &e) {
      {
        std::lock_guard<std::mutex> l(lock);
        error = e.what();
        if (error.rfind("DUPLICATE_IDENTITY", 0) == 0)
          error = "设备身份冲突，请稍后重试。若持续出现，请检查重复使用的身份";
        ctrl = skipV = false;
        paste = {};
        privacyReply = privacyRequest = 0;
        outputAvailable = false;
        latest.clear();
        events.clear();
      }
      if (!retry)
        break;
      for (int i = 0; i < 20 && !stop; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
}
} // namespace riox
