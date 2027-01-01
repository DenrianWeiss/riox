#pragma once
#include "core.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace notices {
using S = std::string;
using IDs = std::set<S>;
namespace fs = std::filesystem;
struct Note {
  S id, app, title, body;
  bool operator==(const Note &b) const {
    return id == b.id && app == b.app && title == b.title && body == b.body;
  }
};
using Snapshot = std::map<S, Note>;
struct Config {
  bool setup = false, send = false, receive = true, clear = true;
  int days = 7;
  IDs paired, muted, blocked, noSend;
  bool listens(const S &id) const {
    return receive && paired.count(id) && !muted.count(id);
  }
};
inline S randomID() {
  std::random_device rng;
  S id;
  for (int i = 0; i < 4; i++) {
    unsigned x = rng();
    for (int j = 0; j < 8; j++, x >>= 4)
      id += "0123456789abcdef"[x & 15];
  }
  return id;
}
inline bool token(const S &s) {
  return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == S::npos;
}
inline S pack(const S &s) { return std::to_string(s.size()) + ":" + s; }
inline S pack(const Note &n) {
  return pack(n.id) + pack(n.app) + pack(n.title) + pack(n.body);
}
struct Reader {
  const S &buf;
  size_t pos = 0;
  S field(size_t max = 8192) {
    size_t size = 0, start = pos;
    while (pos < buf.size() && buf[pos] >= '0' && buf[pos] <= '9') {
      size = size * 10 + buf[pos++] - '0';
      if (size > max || pos - start > 8)
        throw std::invalid_argument("invalid length");
    }
    if (start == pos || pos >= buf.size() || buf[pos++] != ':' ||
        size > buf.size() - pos)
      throw std::invalid_argument("invalid record");
    auto f = buf.substr(pos, size);
    pos += size;
    if (f.find('\0') != S::npos)
      throw std::invalid_argument("invalid text");
    return f;
  }
  Note note() { return {field(128), field(512), field(2048), field()}; }
  bool end() const { return pos == buf.size(); }
};
inline S join(const IDs &ids) {
  S out;
  for (auto &i : ids)
    out += i + "\n";
  return out;
}
inline IDs lines(const S &s) {
  std::istringstream in(s);
  IDs out;
  S k;
  while (std::getline(in, k)) {
    if (!k.empty() && k.back() == '\r')
      k.pop_back();
    if (!k.empty())
      out.insert(k);
  }
  return out;
}
struct Entry {
  S key, source, device;
  Note item;
  time_t at;
  S label() const {
    char date[40] = {};
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &at);
#else
    localtime_r(&at, &local);
#endif
    std::strftime(date, sizeof date, "%Y-%m-%d %H:%M", &local);
    return S(date) + "   " + device + "   " + item.app + "   " + item.title +
           "   " + item.body;
  }
};
using History = std::vector<Entry>;
// The platform protector must authenticate the record and fail closed.
S protect(const S &, bool encrypt);
fs::path folder();
void display(const S &tag, const S &device, const Note &n);
void withdraw(const S &tag);
void dismissLocal(const Note &n);
void activate(const S &peer, const Note &n);
inline S appName(const S &input) {
  auto start = input.find_first_not_of(" \t");
  if (start == S::npos || input.find_first_of("\r\n") != S::npos)
    return {};
  auto name = input.substr(start, input.find_last_not_of(" \t") - start + 1);
  return name.size() <= 512 ? name : S{};
}
struct Engine {
  Config prefs;
  riox::Items peers;
  std::mutex mutex;
  Snapshot local;
  IDs seenApps;
  IDs appChoices() {
    std::lock_guard<std::mutex> lock(mutex);
    auto choices = seenApps;
    choices.insert(prefs.blocked.begin(), prefs.blocked.end());
    return choices;
  }
  bool saveBlocked(const IDs &apps) {
    if (join(apps).size() > 65536)
      return false;
    auto c = prefs;
    c.blocked = apps;
    configure(c);
    return true;
  }
  std::map<S, Snapshot> remote;
  std::map<S, S> revisions;
  std::map<S, IDs> pending, offered;
  // Only a source with a native, permission-checked opener handles clicks.
  std::function<void(const S &, const S &)> openLocal;
  S version = randomID();
  std::atomic<bool> storageError{false};
  std::mutex files;
  IDs online;
  void membership(const riox::Items &);
  void configure(Config);
  void pair(const S &, bool full);
  void collect(Snapshot);
  void archive(const S &, const S &, const Note &);
  History history(const S &query = "");
  void erase(const IDs &keys, bool all = false);
  void clean();
  void setup();
  void closed(const S &);
  void clicked(const S &);
  S request(const S &);
  S answer(const S &, const S &);
  void update(const S &, const S &);
  void start();
};
inline Engine &engine() {
  static auto e = new Engine;
  return *e;
}
inline bool exclude(const Config &c, const Note &n) {
  return n.app.empty() || n.app.size() > 512 || n.title.size() > 2048 ||
         n.body.size() > 8192 || c.blocked.count(n.app) ||
         riox::internalApp(n.app) || riox::mappedApp(n.app, n.app);
}
} // namespace notices
