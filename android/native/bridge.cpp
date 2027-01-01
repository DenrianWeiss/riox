#include <jni.h>
#include <dlfcn.h>
#include <android/log.h>
#include "pairing.hpp"
#include "side.hpp"
#include "stream.hpp"
#include "notifications/sync.hpp"
#include <zstd.h>
#include <sstream>
#include <thread>
#include <atomic>
using namespace riox;
using S = std::string;
using namespace std::chrono_literals;
namespace {
JavaVM *vm;
jclass bridge;
jmethodID dispatchMethod;
S home;
std::mutex accessLock;
std::set<S> grants;
std::atomic<bool> syncAudio{}, syncClip{};
struct Env {
  JNIEnv *e = nullptr;
  bool attached = false;
  Env() {
    if (vm->GetEnv((void **)&e, JNI_VERSION_1_6) != JNI_OK) {
      attached = true;
      vm->AttachCurrentThread(&e, nullptr);
    }
  }
  ~Env() {
    if (attached)
      vm->DetachCurrentThread();
  }
};
jbyteArray array(JNIEnv *e, const S &s) {
  auto a = e->NewByteArray(s.size());
  if (a && !s.empty())
    e->SetByteArrayRegion(a, 0, s.size(), (jbyte *)s.data());
  return a;
}
S bytes(JNIEnv *e, jbyteArray a) {
  if (!a)
    return {};
  S out(e->GetArrayLength(a), 0);
  e->GetByteArrayRegion(a, 0, out.size(), (jbyte *)out.data());
  return out;
}
S call(const S &op, const S &data = {}) {
  Env env;
  auto e = env.e;
  e->PushLocalFrame(8);
  auto name = array(e, op), arg = array(e, data);
  auto result =
      (jbyteArray)e->CallStaticObjectMethod(bridge, dispatchMethod, name, arg);
  if (e->ExceptionCheck()) {
    e->ExceptionClear();
    result = nullptr;
  }
  auto r = bytes(e, result);
  e->PopLocalFrame(nullptr);
  return r;
}
using Channel = std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)>;
bool allowed(const S &id) {
  std::lock_guard l(accessLock);
  return grants.count(id) != 0;
}
void launcher(srvx_channel *c, const S &id) {
  void *data = nullptr;
  size_t len = 0;
  if (srvx_channel_read(c, &data, &len))
    return;
  std::unique_ptr<void, decltype(&srvx_free)> ptr(data, srvx_free);
  if (!len || len > 4096 || !allowed(id))
    return;
  S req((char *)data, len);
  auto send = [&](const S &s) {
    if (srvx_channel_write(c, s.data(), s.size()))
      throw std::runtime_error("closed");
  };
  if (req == "LIST" || req == "ICONS128Z") {
    auto catalog = call("apps");
    std::istringstream in(catalog);
    S row;
    int icons = 0;
    while (allowed(id) && std::getline(in, row)) {
      auto pos = row.find('\t');
      if (pos == S::npos)
        continue;
      if (req == "LIST") {
        send(row);
        continue;
      }
      auto key = row.substr(0, pos);
      auto raw = call("icon", key);
      if (raw.size() != artworkBytes)
        continue;
      S packed(ZSTD_compressBound(raw.size()), 0);
      auto n = ZSTD_compress(packed.data(), packed.size(), raw.data(),
                             raw.size(), 1);
      if (!ZSTD_isError(n) && n + key.size() + 1 <= SRVX_MAX_DATA) {
        packed.resize(n);
        send(key + "\t" + packed);
      }
      if (++icons == 512)
        break;
    }
  } else if (req.rfind("START\t", 0) == 0) {
    auto status = call("open:" + id, req.substr(6));
    if (status != "OK") {
      send(status == "RESOURCE" ? "RESOURCE_LIMIT" : "ERROR");
      return;
    }
  } else {
    send("DENIED");
    return;
  }
  send("OK");
}
void frames(srvx_channel *c, const S &id) {
  auto sync = std::make_shared<Sync>();
  side::Channels pipes;
  struct End {
    S id;
    ~End() { call("lost:" + id); }
  } end{id};
  Env scope;
  while (allowed(id)) {
    auto input = stream::receive(c, 16384);
    auto result = call("frame:" + id, S(input.begin(), input.end()));
    if (result.empty() || !allowed(id))
      break;
    Bytes raw(result.begin(), result.end());
    Reader r{raw};
    auto count = r.get();
    if (count > 64)
      break;
    std::map<uint32_t, S> apps;
    while (count--) {
      auto pid = r.get();
      apps[pid] = r.text();
    }
    sync->audio = syncAudio.load();
    sync->clipboard = syncClip.load();
    sync->allowSystemAudio = false;
    sync->enabled = !apps.empty() && (sync->clipboard || sync->audio);
    pipes.update(true, id, sync, sync->enabled, apps);
    if (r.left() < 4)
      break;
    stream::check(srvx_stream_write_all(c, raw.data() + r.pos, r.left()));
  }
}
void run(bool windows) {
  auto type = windows ? "riox.window.v2" : "riox.launcher.v1";
  for (;;) {
    std::this_thread::sleep_for(400ms);
    try {
      std::set<S> peers;
      {
        std::lock_guard l(accessLock);
        peers = grants;
      }
      if (peers.empty())
        continue;
      pairing::Client client(openMediaClient(), srvx_client_close);
      uint32_t number = 0;
      if (srvx_service_register(client.get(), type, "desktop", 1, &number))
        continue;
      for (auto &peer : peers)
        srvx_service_allow(client.get(), type, number, peer.c_str(), 1);
      for (;;) {
        {
          std::lock_guard l(accessLock);
          if (peers != grants)
            break;
        }
        srvx_channel *raw = nullptr;
        if (srvx_channel_accept(client.get(), type, number, 500, &raw)) {
          if (S(srvx_error_code()) == "TIMEOUT")
            continue;
          break;
        }
        Channel ch(raw, srvx_channel_close);
        S peer = srvx_channel_peer(raw);
        if (!allowed(peer))
          continue;
        try {
          if (windows)
            frames(raw, peer);
          else
            launcher(raw, peer);
        } catch (...) {
        }
      }
    } catch (...) {
    }
  }
}
} // namespace
namespace riox::side {
bool nativeRead(Clip &c) {
  auto data = call("clipRead:" + c.destination);
  if (!data.empty() && data.front() == '!')
    data.erase(0, 1);
  else
    c.destination.clear();
  if (data.size() < 2)
    return false;
  if (data[0] == 'f') {
    std::istringstream list(data.substr(1));
    S path;
    while (std::getline(list, path))
      if (!path.empty())
        c.paths.emplace_back(path);
  } else
    c.formats[data[0] == 'p' ? "image/png" : "text/plain"] =
        Bytes(data.begin() + 1, data.end());
  return !c.paths.empty() || !c.formats.empty();
}
bool nativeWrite(const Clip &c) {
  S s;
  if (!c.paths.empty()) {
    s = "f";
    for (auto &p : c.paths)
      s += p.string() + "\n";
  } else
    for (auto k : {"image/png", "text/plain"})
      if (c.formats.count(k)) {
        auto &v = c.formats.at(k);
        s = k[0] == 'i' ? "p" : "t";
        s.append(v.begin(), v.end());
        break;
      }
  return !s.empty() && call("clipWrite", s) == "OK";
}
bool confirm(const S &, const S &message, bool) {
  return call("confirm", message) == "OK";
}
struct AndroidCapture : Capture {
  uint32_t uid;
  std::atomic<bool> alive{true};
  std::thread worker;
  explicit AndroidCapture(uint32_t u)
      : uid(u), worker([this] {
          Env scope;
          while (alive) {
            auto b = call("pcm:" + std::to_string(uid));
            if (b.empty())
              std::this_thread::sleep_for(15ms);
            else
              push((const int16_t *)b.data(), b.size() / 2);
          }
        }) {}
  ~AndroidCapture() {
    alive = false;
    worker.join();
    call("silence:" + std::to_string(uid));
  }
};
std::unique_ptr<Capture> capture(uint32_t uid, bool mute) {
  if (!uid || call("audio:" + std::to_string(uid), mute ? "1" : "0") != "OK")
    return {};
  return std::make_unique<AndroidCapture>(uid);
}
std::unique_ptr<Player> player() { return {}; }
} // namespace riox::side
namespace notices {
fs::path folder() { return fs::path(home) / "alerts"; }
S protect(const S &v, bool encrypt) {
  return call(encrypt ? "seal" : "unseal", v);
}
void display(const S &tag, const S &device, const Note &n) {
  call("show:" + tag, device + "\n" + n.app + "\n" + n.title + "\n" + n.body);
}
void withdraw(const S &tag) { call("withdraw", tag); }
void activate(const S &id, const Note &n) { call("activate:" + id, n.app); }
void dismissLocal(const Note &n) {
  for (auto &[key, v] : engine().local)
    if (v == n) {
      call("dismiss", key);
      break;
    }
}
} // namespace notices
static S command(const S &op, const S &arg) {
  using namespace notices;
  static pairing::Dialog dialog;
  auto &e = engine();
  if (op == "start") {
    auto cut = arg.find('\n');
    home = arg.substr(0, cut);
    auto handle = dlopen("libsrvxnode.so", RTLD_NOW);
    auto start = handle ? (int (*)(const char *, const char *,
                                   const char *))dlsym(handle, "StartRioxNode")
                        : nullptr;
    if (!start)
      return "网络库未加载";
    setenv("TMPDIR", home.c_str(), 1);
    setenv("SRVX_ENDPOINT", (home + "/node.sock").c_str(), 1);
    auto sep = arg.rfind('\n');
    int status = start(home.c_str(), arg.substr(cut + 1, sep - cut - 1).c_str(),
                       arg.substr(sep + 1).c_str());
    if (status)
      return "网络初始化失败 " + std::to_string(status);
    e.openLocal = [](const S &peer, const S &key) {
      if (allowed(peer))
        call("openNotice:" + peer, key);
    };
    e.setup();
    e.start();
    std::thread(run, true).detach();
    std::thread(run, false).detach();
    return "OK";
  }
  if (op == "grants") {
    std::lock_guard l(accessLock);
    grants = lines(arg);
    return "OK";
  }
  if (op == "prefs") {
    syncAudio = arg[0] == '1';
    syncClip = arg[1] == '1';
    auto p = e.prefs;
    p.send = arg[2] == '1';
    p.receive = arg[3] == '1';
    p.clear = arg[4] == '1';
    p.days = std::stoi(arg.substr(5));
    e.configure(p);
    return "OK";
  }
  if (op == "devices") {
    std::set<S> online;
    auto d = devices(&online);
    e.membership(d);
    S out;
    for (auto &[id, name] : d)
      out += id + "\t" + (online.count(id) ? "1" : "0") + "\t" + name + "\n";
    return out;
  }
  if (op == "pair") {
    dialog = pairing::Dialog{};
    dialog.begin();
  } else if (op == "cancel") {
    dialog = pairing::Dialog{};
    return "";
  } else if (op == "ip") {
    dialog.manualPage();
    dialog.address = arg;
    dialog.proceed(0);
  } else if (op == "choose")
    dialog.proceed(std::stoi(arg));
  else if (op == "poll")
    dialog.tick();
  else if (op == "history") {
    S out;
    for (auto &v : e.history(arg))
      out += v.key + "\t" + v.label() + "\n";
    return out;
  } else if (op == "erase") {
    e.erase(lines(arg), arg == "*");
    return "";
  } else if (op == "closed") {
    e.closed(arg);
    return "";
  } else if (op == "notes") {
    notices::Snapshot notes;
    notices::Reader r{arg};
    while (!r.end()) {
      auto id = r.field();
      notes[id] = {"", r.field(512), r.field(2048), r.field()};
    }
    e.collect(std::move(notes));
    return "";
  } else
    return "";
  if (dialog.page == pairing::Dialog::Done && !e.prefs.paired.count(dialog.id))
    e.pair(dialog.id);
  S out = std::to_string(dialog.page) + "\n" + dialog.id + "\n" + dialog.code +
          "\n" + dialog.name + "\n" + dialog.title + "\n" + dialog.local + "\n";
  if (dialog.page == pairing::Dialog::Done)
    out += std::to_string(dialog.access) + "\n";
  for (auto &item : dialog.choices)
    out += item + "\n";
  if (dialog.page == pairing::Dialog::Failed)
    out += dialog.body;
  return out;
}
extern "C" JNIEXPORT jbyteArray JNICALL Java_org_cirnobox_riox_Bridge_native(
    JNIEnv *e, jclass cls, jbyteArray name, jbyteArray value) {
  try {
    if (!vm) {
      e->GetJavaVM(&vm);
      bridge = (jclass)e->NewGlobalRef(cls);
      dispatchMethod = e->GetStaticMethodID(cls, "handle", "([B[B)[B");
    }
    return array(e, command(bytes(e, name), bytes(e, value)));
  } catch (...) {
    return array(e, "连接失败");
  }
}
