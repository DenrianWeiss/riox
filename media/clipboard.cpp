#include "side.hpp"
#include <algorithm>
#include <fstream>
#include <random>
#ifndef _WIN32
#include <sys/stat.h>
#endif
namespace riox::side {
const std::set<std::string> allowed = {
    "text/plain", "text/html",  "text/rtf",
    "image/png",  "image/jpeg", "image/gif",
    "image/webp", "image/tiff", "text/tab-separated-values"};
void encodeFormats(Writer &w, const Formats &f) {
  w.put(f.size());
  for (auto &[k, b] : f) {
    demand(allowed.count(k) && b.size() <= 64 * MiB);
    w.text(k);
    w.put(b.size());
    w.data.insert(w.data.end(), b.begin(), b.end());
  }
}
Formats decodeFormats(Reader &r) {
  Formats f;
  auto count = r.get();
  demand(count <= allowed.size());
  while (count--) {
    auto k = r.text();
    auto n = r.get();
    demand(allowed.count(k) && !f.count(k) && n <= r.left() && n <= 64 * MiB);
    auto p = r.data.begin() + r.pos;
    f[k] = Bytes(p, p + n);
    r.pos += n;
  }
  return f;
}
struct Item {
  std::string name;
  fs::path path;
  uint64_t size = 0;
  bool dir = false;
  fs::file_time_type modified{};
};
struct Transfer {
  uint64_t id = 0, total = 0, offset = 0;
  Bytes blob;
  std::vector<Item> items;
  fs::path temp;
  uint64_t version = 0;
  bool done = false;
  ~Transfer() {
    if (!temp.empty() && !done) {
      std::error_code ec;
      fs::remove_all(temp, ec);
    }
  }
};
static std::string safe(const std::string &name) {
  demand(!name.empty() && name.size() < 3500 && name.back() != '/' &&
         name.front() != '/' && name.find("//") == std::string::npos);
  for (auto c : name)
    demand(uint8_t(c) >= 32 &&
           std::string("\\:*?\"<>|").find(c) == std::string::npos);
  for (auto part : fs::u8path(name)) {
    auto p = part.u8string();
    demand(!p.empty() && p.size() <= 255 && p.back() != '.' && p.back() != ' ');
    p = p.substr(0, p.find('.'));
    for (auto &c : p)
      c = char(std::toupper((unsigned char)c));
    demand(p != "CON" && p != "PRN" && p != "AUX" && p != "NUL" &&
           !(p.size() == 4 &&
             (p.substr(0, 3) == "COM" || p.substr(0, 3) == "LPT")));
  }
  return name;
}
static uint64_t uniqueId() {
  static std::mutex m;
  std::lock_guard g(m);
  static std::mt19937_64 rng(std::random_device{}());
  return rng() | 1;
}
static std::shared_ptr<Transfer> pack(const Clip &c) {
  auto t = std::make_shared<Transfer>();
  t->id = uniqueId();
  if (c.paths.empty()) {
    Writer w;
    encodeFormats(w, c.formats);
    demand(w.data.size() <= 64 * MiB);
    t->total = w.data.size();
    t->blob = std::move(w.data);
  } else {
    std::set<std::string> seen;
    auto add = [&](const fs::path &p, const fs::path &root) {
      auto status = fs::symlink_status(p);
      demand(fs::is_directory(status) || fs::is_regular_file(status));
      auto name = safe(p.lexically_relative(root).generic_u8string());
      demand(seen.insert(name).second && t->items.size() < 10000);
      Item item{name, fs::canonical(p), 0, fs::is_directory(status)};
      if (!item.dir) {
        item.size = fs::file_size(p);
        item.modified = fs::last_write_time(p);
      }
      demand(item.size <= (1ull << 46) - t->total);
      t->total += item.size;
      t->items.push_back(item);
    };
    for (auto &p : c.paths) {
      demand(p.is_absolute() && p.has_filename() && p != p.root_path());
      add(p, p.parent_path());
      if (fs::is_directory(p))
        for (auto &it : fs::recursive_directory_iterator(p))
          add(it.path(), p.parent_path());
    }
  }
  return t;
}
static void manifest(Writer &w, const Transfer &t) {
  w.id(t.id);
  w.id(t.total);
  w.put(t.items.size());
  for (auto &i : t.items) {
    w.text(i.name);
    w.put(i.dir);
    w.id(i.size);
    demand(w.data.size() <= 4 * MiB);
  }
  if (t.items.empty() && t.total <= 65536)
    w.data.insert(w.data.end(), t.blob.begin(), t.blob.end());
}
static std::shared_ptr<Transfer> parse(Reader &r) {
  auto t = std::make_shared<Transfer>();
  t->id = r.id();
  t->total = r.id();
  auto n = r.get();
  demand(t->id && n <= 10000 && t->total <= (1ull << 46));
  if (!n) {
    demand(t->total >= 4 && t->total <= 64 * MiB);
    if (t->total <= 65536) {
      demand(r.left() == t->total);
      t->blob.assign(r.data.begin() + r.pos, r.data.end());
      r.pos += t->total;
    }
  } else {
    uint64_t sum = 0;
    std::set<std::string> dirs{""}, names;
    while (n--) {
      Item i;
      i.name = safe(r.text());
      i.dir = r.get() != 0;
      i.size = r.id();
      demand(names.insert(i.name).second &&
             dirs.count(fs::u8path(i.name).parent_path().generic_u8string()) &&
             i.size <= t->total - sum);
      if (i.dir) {
        demand(!i.size);
        dirs.insert(i.name);
      }
      sum += i.size;
      t->items.push_back(i);
    }
    demand(sum == t->total);
  }
  r.end();
  return t;
}
static fs::path privateDir() {
  auto p = fs::temp_directory_path() / ("Riox-" + std::to_string(uniqueId()));
#ifdef _WIN32
  demand(fs::create_directory(p));
#else
  demand(!mkdir(p.c_str(), 0700));
#endif
  return p;
}
static void prepare(Transfer &t) {
  if (t.items.empty() || !t.temp.empty())
    return;
  auto p = fs::canonical(privateDir());
  t.temp = p;
  demand(fs::space(p).available >= t.total);
  for (auto &i : t.items) {
    i.path = p / fs::u8path(i.name);
    demand(!fs::exists(i.path));
    if (i.dir)
      demand(fs::create_directory(i.path));
    else
      demand(bool(std::ofstream(i.path, std::ios::binary)));
  }
}
static void part(Transfer &t, Bytes &bytes, bool writing, size_t n,
                 uint64_t offset) {
  demand(n <= t.total - offset);
  if (t.items.empty()) {
    if (writing)
      t.blob.insert(t.blob.end(), bytes.begin(), bytes.end());
    else
      bytes.assign(t.blob.begin() + offset, t.blob.begin() + offset + n);
  } else {
    uint64_t skip = offset;
    size_t pos = 0;
    for (auto &i : t.items) {
      if (skip >= i.size) {
        skip -= i.size;
        continue;
      }
      size_t k = std::min<uint64_t>(n - pos, i.size - skip);
      demand(fs::is_regular_file(fs::symlink_status(i.path)));
      if (writing) {
        std::ofstream out(i.path, std::ios::binary | std::ios::app);
        demand(fs::file_size(i.path) == skip &&
               bool(out.write((char *)bytes.data() + pos, k).flush()));
      } else {
        demand(fs::canonical(i.path) == i.path &&
               fs::file_size(i.path) == i.size &&
               fs::last_write_time(i.path) == i.modified);
        std::ifstream in(i.path, std::ios::binary);
        bytes.resize(pos + k);
        demand(bool(in.seekg(skip).read((char *)bytes.data() + pos, k)));
      }
      pos += k;
      skip = 0;
      if (pos == n)
        break;
    }
    demand(pos == n);
  }
  if (writing)
    t.offset += n;
}
static ClipboardBackend adapter{nativeRead, nativeWrite};
void useClipboard(ClipboardBackend impl) {
  demand(bool(impl.read) && bool(impl.write));
  adapter = std::move(impl);
}
struct Board {
  std::mutex lock;
  std::shared_ptr<Transfer> current;
  std::string origin, destination;
  std::deque<std::shared_ptr<Transfer>> history;
  std::deque<uint64_t> recent;
  uint64_t version = 0;
  void record(std::shared_ptr<Transfer> t, const std::string &source) {
    origin = source;
    destination.clear();
    current = t;
    ++version;
    if (!t)
      return;
    recent.push_back(t->id);
    if (recent.size() > 256)
      recent.pop_front();
    if (!t->items.empty())
      return;
    history.push_front(t);
    uint64_t total = 0;
    size_t n = 0;
    for (auto &entry : history) {
      total += entry->total;
      if (total > Sync::historyMiB * MiB || n >= Sync::historyCount)
        break;
      ++n;
    }
    history.resize(n);
  }
  void poll(const std::string &peer = {}) {
    Clip c;
    c.destination = peer;
    if (!adapter.read(c))
      return;
    try {
      record(c.formats.empty() && c.paths.empty() ? nullptr : pack(c), "");
      destination = c.destination;
    } catch (...) {
      record(nullptr, "");
    }
  }
  void apply(std::shared_ptr<Transfer> t, const std::string &source) {
    Clip c;
    if (t->items.empty()) {
      Reader r{t->blob};
      c.formats = decodeFormats(r);
      r.end();
      demand(!c.formats.empty());
    } else
      for (auto &i : t->items) {
        if (i.name.find('/') == std::string::npos)
          c.paths.push_back(i.path);
        if (!i.dir)
          i.modified = fs::last_write_time(i.path);
      }
    demand(adapter.write(c));
    t->done = true;
    record(t, source);
  }
};
static Board &board() {
  static auto b = new Board;
  return *b;
}
void clipboardLoop(Pipe &p) {
  auto &s = p.s;
  auto &cfg = *s.settings;
  auto &b = board();
  uint64_t sent = 0;
  bool connected = false;
  bool first = true;
  cfg.offered = 0;
  cfg.applied = 0;
  cfg.ack = 0;
  while (s.ok()) {
    auto tick = Clock::now();
    bool asked = false;
    auto send = [&] {
      Writer w;
      bool enabled = s.clip() && (!s.host || connected);
      asked = enabled;
      // 2 keeps only the announced transfer alive while the user switches to
      // their local file manager. Do not advertise subsequent clipboard
      // changes.
      w.put(enabled ? 1u : !s.host && s.transfer() ? 2u : 0u);
      w.put(cfg.remoteFetch.exchange(false));
      w.id(cfg.applied);
      if (enabled) {
        std::lock_guard guard(b.lock);
#ifdef __ANDROID__
        // Do not consume a pending offer during the initial baseline poll.
        b.poll(first ? "" : s.peer);
#else
        b.poll();
#endif
        if (first) {
          first = false;
          if (s.host)
            sent = b.version;
        }
        if (sent != b.version) {
          sent = b.version;
          std::lock_guard g(s.files);
          s.incoming.reset();
          cfg.fetch = false;
          cfg.pending = 0;
          s.outgoing = b.origin == s.peer || (!b.destination.empty() && b.destination != s.peer)
                           ? nullptr : b.current;
          cfg.offered = s.outgoing ? s.outgoing->id : 0;
          if (s.outgoing)
            manifest(w, *s.outgoing);
          else
            w.id(0);
        }
      }
      p.send(w);
    };
    auto receive = [&] {
      auto bytes = p.recv(5 * MiB);
      Reader r{bytes};
      auto mode = r.get();
      connected = mode == 1;
      s.draining = mode == 2;
      if (s.host)
        s.remoteClip = connected;
      if (r.get() && s.host && s.clip())
        cfg.fetch = true;
      cfg.ack = r.id();
      // A reply to the last focused poll may arrive just after focus leaves.
      // Never start another poll, or accept a reply after sync was disabled.
      if (!(s.clip() || (!s.host && asked && s.ok() && cfg.clipboard)) ||
          !connected || !r.left())
        return;
      if (r.left() == 8 && r.id() == 0) {
        std::lock_guard guard(s.files);
        s.incoming.reset();
        cfg.pending = 0;
        return;
      }
      auto t = parse(r);
      std::lock_guard g(b.lock);
      if (std::find(b.recent.begin(), b.recent.end(), t->id) != b.recent.end())
        return;
      std::lock_guard guard(s.files);
      s.incoming.reset();
      cfg.pending = 0;
      s.outgoing.reset();
      cfg.offered = 0;
      cfg.progress = -1;
      if (!t->blob.empty()) {
        b.apply(t, s.peer);
        cfg.applied = t->id;
        sent = b.version;
      } else {
        t->version = b.version;
        s.incoming = t;
        cfg.pending = t->total + 1;
        cfg.cancel = false;
        if (!s.host)
          cfg.fetch = true;
        cfg.message("待接收 " + std::to_string(t->total) + " 字节");
      }
    };
    if (s.host) {
      receive();
      send();
    } else {
      send();
      receive();
      ++cfg.exchange;
    }
    std::this_thread::sleep_until(tick + (s.clip() ? 60ms : 150ms));
  }
}
void transferLoop(Pipe &p) {
  auto &s = p.s;
  auto &cfg = *s.settings;
  std::shared_ptr<Transfer> requested, sending;
  {
    std::lock_guard guard(s.files);
    if (s.incoming && cfg.progress >= 0 && cfg.progress < 100)
      cfg.fetch = true;
  }
  uint64_t approved = 0, readOffset = 0;
  while (s.ok()) {
    auto send = [&] {
      Writer w;
      if (cfg.cancel.exchange(false)) {
        std::lock_guard guard(s.files);
        s.incoming.reset();
        requested.reset();
        cfg.progress = -1;
        cfg.fetch = false;
        cfg.pending = 0;
      }
      if (!s.transfer()) {
        if (requested)
          cfg.fetch = true;
        requested.reset();
        sending.reset();
      }
      {
        std::lock_guard g(s.files);
        if (requested != s.incoming)
          requested.reset();
        if (s.transfer() && s.incoming && cfg.fetch.exchange(false))
          requested = s.incoming;
      }
      if (requested) {
        if (requested->offset == 0)
          cfg.progress = 0;

        w.id(requested->id);
        w.id(requested->offset);
      } else
        w.id(0);
      if (sending && s.transfer()) {
        auto &t = *sending;
        if (!t.items.empty() && t.total >= cfg.threshold && approved != t.id) {
          if (confirm("Riox 文件传输", "允许向设备 " + s.peer + " 发送 " +
                                           std::to_string(t.total / MiB) +
                                           " MiB 的剪贴板内容？"))
            approved = t.id;
          else {
            w.id(t.id);
            w.id(UINT64_MAX);
            sending.reset();
            p.send(w);
            return;
          }
        }
        if (!s.transfer()) {
          w.id(0);
          sending.reset();
          return p.send(w);
        }
        w.id(t.id);
        w.id(readOffset);
        Bytes data;
        {
          std::lock_guard g(s.files);
          demand(s.outgoing == sending);
        }
        part(t, data, false, std::min<uint64_t>(MiB, t.total - readOffset),
             readOffset);
        w.data.insert(w.data.end(), data.begin(), data.end());
        sending.reset();
      } else
        w.id(0);
      p.send(w);
    };
    auto receive = [&] {
      auto bytes = p.recv(2 * MiB);
      Reader r{bytes};
      auto req = r.id();
      if (req) {
        auto off = r.id();
        std::lock_guard g(s.files);
        if (s.transfer() && s.outgoing && req == s.outgoing->id &&
            off <= s.outgoing->total) {
          sending = s.outgoing;
          readOffset = off;
        }
      }
      auto id = r.id();
      if (!id || !s.transfer() || !requested || id != requested->id)
        return;
      auto off = r.id();
      auto &t = *requested;
      if (off == UINT64_MAX) {
        requested.reset();
        cfg.progress = -1;
        cfg.pending = 0;
        {
          std::lock_guard g(s.files);
          s.incoming.reset();
        }
        cfg.message("发送方已拒绝");
        return;
      }
      if (off != t.offset)
        return;
      demand(r.left() == std::min<uint64_t>(MiB, t.total - off));
      Bytes data(bytes.begin() + r.pos, bytes.end());
      // The first data block is proof that the sender accepted any large-file
      // prompt.
      prepare(t);
      part(t, data, true, data.size(), off);
      if (t.offset < t.total)
        cfg.progress = int(t.offset * 100 / t.total);
      if (t.offset == t.total) {
        std::lock_guard g(board().lock);
        std::lock_guard guard(s.files);
        if (requested == s.incoming && s.transfer()) {
          auto &local = board();
          local.poll();
          if (local.version != t.version || cfg.cancel || !s.transfer()) {
            cfg.pending = 0;
            cfg.progress = -1;
            s.incoming.reset();
            requested.reset();
            return;
          }
          local.apply(requested, s.peer);
          cfg.applied = t.id;
          cfg.pending = 0;
          cfg.progress = 100;
          s.incoming.reset();
          cfg.message("已复制到剪贴板");
        }
        requested.reset();
      }
    };
    if (s.host) {
      receive();
      send();
    } else {
      send();
      receive();
    }
    if (!requested && !sending)
      std::this_thread::sleep_for(90ms);
  }
}
} // namespace riox::side
namespace riox {
std::vector<std::string> Sync::history() {
  auto &b = side::board();
  std::lock_guard g(b.lock);
  std::vector<std::string> items;
  for (auto &t : b.history) {
    Reader r{t->blob};
    auto f = side::decodeFormats(r);
    std::string label = f.begin()->first;
    if (f.count("text/plain")) {
      auto &v = f["text/plain"];
      label =
          std::string(v.begin(), v.begin() + std::min<size_t>(v.size(), 60));
      if (v.size() > 60) {
        size_t end = 60;
        while (end && (v[end] & 192) == 128)
          --end;
        label.resize(end);
      }
      for (auto &ch : label)
        if ((unsigned char)ch < 32)
          ch = ' ';
    }
    items.push_back(label);
  }
  return items;
}
void Sync::restore(unsigned i) {
  auto &b = side::board();
  std::lock_guard g(b.lock);
  if (i < b.history.size())
    try {
      auto copy = std::make_shared<side::Transfer>(*b.history[i]);
      copy->id = side::uniqueId();
      b.apply(copy, "");
    } catch (...) {
    }
}
} // namespace riox
