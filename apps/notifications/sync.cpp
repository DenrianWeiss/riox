#include "sync.hpp"
#include "srvx.h"
#include "register.hpp"
namespace riox {
srvx_client *openMediaClient();
}
namespace notices {
namespace {
fs::path historyFolder() {
#ifdef __APPLE__
  // Keep ciphertext for the new Keychain item separate from prior releases.
  return folder() / "history-ecies";
#else
  return folder() / "history";
#endif
}
S readFile(const fs::path &file) {
  std::ifstream in(file, std::ios::binary | std::ios::ate);
  if (!in || in.tellg() < 1 || in.tellg() > 1024 * 1024)
    return {};
  S data(size_t(in.tellg()), 0);
  in.seekg(0);
  if (!in.read(data.data(), data.size()))
    return {};
  return data;
}
bool save(const fs::path &file, const S &data) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  if (ec || data.empty())
    return false;
  auto temp = file;
  temp += ".tmp";
  std::ofstream out(temp, std::ios::binary | std::ios::trunc);
  out.write(data.data(), data.size());
  out.close();
  if (!out)
    return false;
#ifdef _WIN32
  fs::remove(file, ec);
#endif
  fs::rename(temp, file, ec);
  return !ec;
}
using Guard = std::lock_guard<std::mutex>;
const char service[] = "riox.notifications.v1";
} // namespace
void Engine::setup() {
  try {
    auto data = readFile(folder() / "config");
    if (data.empty())
      return;
    Reader r{data};
    Config c;
    c.send = r.field() == "1";
    c.receive = r.field() == "1";
    c.clear = r.field() == "1";
    c.days = std::stoi(r.field());
    if (c.days < 0 || c.days > 365)
      return;
    c.paired = lines(r.field(65536));
    c.muted = lines(r.field(65536));
    c.blocked = lines(r.field(65536));
    if (!r.end()) c.noSend = lines(r.field(65536));
    c.setup = true;
    prefs = c;
    clean();
  } catch (...) {
  }
}
void Engine::configure(Config c) {
  c.setup = true;
  auto flag = [](bool b) { return pack(b ? S("1") : S("0")); };
  auto data = flag(c.send) + flag(c.receive) + flag(c.clear) +
              pack(std::to_string(c.days)) + pack(join(c.paired)) +
              pack(join(c.muted)) + pack(join(c.blocked)) + pack(join(c.noSend));
  if (!save(folder() / "config", data))
    storageError = true;
  Guard lock(mutex);
  prefs = c;
  for (auto &[id, notes] : remote)
    if (!c.listens(id)) {
      for (auto &[key, n] : notes)
        withdraw(id + "/" + key);
      notes.clear();
      revisions.erase(id);
      pending.erase(id);
    }
  if (!c.clear)
    pending.clear();
  for (auto it = local.begin(); it != local.end();)
    if (!c.send || exclude(c, it->second))
      it = local.erase(it);
    else
      ++it;
  version = randomID();
  offered.clear();
  clean();
}
// Only direct pairings authorize notifications. A later membership list
// may revoke those grants but never adds a grant for an indirect member.
void Engine::membership(const riox::Items &members) {
  auto c = prefs;
  for (auto &id : prefs.paired)
    if (!members.count(id)) {
      c.paired.erase(id);
      c.muted.erase(id);
      c.noSend.erase(id);
    }
  if (c.paired != prefs.paired)
    configure(c);
}
void Engine::pair(const S &id, bool full) {
  auto c = prefs;
  if (id.empty() || c.paired.count(id)) return;
  // Enabling a master switch for one new peer must not grant older peers.
  if (full) {
    if (!c.send) c.noSend.insert(c.paired.begin(), c.paired.end());
    if (!c.receive) c.muted.insert(c.paired.begin(), c.paired.end());
    c.send = c.receive = true;
    c.muted.erase(id);
    c.noSend.erase(id);
  } else {
    c.noSend.insert(id);
    c.muted.insert(id);
  }
  c.paired.insert(id);
  configure(c);
}
void Engine::archive(const S &src, const S &name, const Note &n) {
  if (!prefs.days)
    return;
  Guard lock(files);
  auto key = std::to_string(time(nullptr)) + "-" + randomID();
  auto bytes = protect(pack(key) + pack(src) + pack(name) + pack(n), true);
  if (!save(historyFolder() / key, bytes))
    storageError = true;
}
void Engine::clean() {
  Guard lock(files);
  std::error_code ec;
  auto now = time(nullptr);
  for (auto &f : fs::directory_iterator(historyFolder(), ec)) {
    auto k = f.path().filename().string();
    if (k.size() == 43 && k[10] == '-' && token(k.substr(11)) &&
        (!prefs.days || std::atoll(k.c_str()) <= now - prefs.days * 86400LL))
      fs::remove(f.path(), ec);
  }
}
History Engine::history(const S &q) {
  clean();
  Guard lock(files);
  History entries;
  std::error_code ec;
  for (auto &f : fs::directory_iterator(historyFolder(), ec)) {
    S key = f.path().filename().string();
    if (key.size() != 43 || !token(key.substr(11)) || f.is_symlink(ec))
      continue;
    try {
      auto data = protect(readFile(f.path()), false);
      if (data.empty()) {
        storageError = true;
        continue;
      }
      Reader r{data};
      if (r.field() != key)
        continue;
      Entry e{key, r.field(), r.field(), r.note(),
              (time_t)std::atoll(key.c_str())};
      auto label = e.label();
      if (std::search(label.begin(), label.end(), q.begin(), q.end(),
                      [](unsigned char a, unsigned char b) {
                        return std::tolower(a) == std::tolower(b);
                      }) != label.end() ||
          q.empty())
        entries.push_back(e);
    } catch (...) {
      storageError = true;
    }
  }
  std::sort(entries.begin(), entries.end(),
            [](auto &a, auto &b) { return a.key > b.key; });
  return entries;
}
void Engine::erase(const IDs &keys, bool all) {
  Guard lock(files);
  std::error_code ec;
  for (auto &f : fs::directory_iterator(historyFolder(), ec))
    if (all || keys.count(f.path().filename().string()))
      fs::remove(f.path(), ec);
}
void Engine::collect(Snapshot snapshot) {
  Guard lock(mutex);
  Snapshot next;
  if (prefs.send)
    for (auto &[key, n] : snapshot) {
      if (exclude(prefs, n) || key.empty() || next.size() >= 128)
        continue;
      // Session-only suggestions. Never open encrypted history for settings.
      if (seenApps.size() < 512 && appName(n.app) == n.app)
        seenApps.insert(n.app);
      auto old = local.find(key);
      if (old != local.end())
        n.id = old->second.id;
      if (old != local.end() && old->second == n) {
        next.emplace(key, n);
        continue;
      }
      n.id = randomID();
      next.emplace(key, n);
      archive("", "本机", n);
    }
  if (next != local) {
    local = std::move(next);
    version = randomID();
  }
}
void Engine::closed(const S &tag) {
  Guard lock(mutex);
  auto split = tag.find('/');
  auto id = tag.substr(0, split), key = tag.substr(split + 1);
  if (prefs.clear && online.count(id) && prefs.listens(id) &&
      remote[id].count(key))
    pending[id].insert(key);
}
void Engine::clicked(const S &tag) {
  Guard lock(mutex);
  auto split = tag.find('/');
  auto id = tag.substr(0, split), key = tag.substr(split + 1);
  if (prefs.listens(id) && remote[id].count(key)) {
    if (online.count(id))
      pending[id].insert("!" + key);
    activate(id, remote[id].at(key));
  }
}
S Engine::request(const S &id) {
  Guard lock(mutex);
  if (!prefs.listens(id))
    return {};
  S data = pack(revisions[id]);
  for (auto &key : pending[id])
    data += pack(key);
  pending.erase(id);
  return data;
}
S Engine::answer(const S &id, const S &data) {
  Guard lock(mutex);
  if (!prefs.paired.count(id) || !peers.count(id) || data.size() > 8192)
    return {};
  Reader r{data};
  auto known = r.field(32);
  IDs clear, open;
  while (!r.end()) {
    auto k = r.field(33);
    if (k.size() == 33 && k[0] == '!' && token(k.substr(1))) {
      open.insert(k.substr(1));
      continue;
    }
    if (!token(k))
      return {};
    clear.insert(k);
  }
  if (!prefs.send || prefs.noSend.count(id))
    return known == version ? S("=") : pack(version);
  if (openLocal && open.size() == 1) {
    const auto &key = *open.begin();
    if (!clear.count(key) && offered[id].count(key))
      for (const auto &[source, note] : local)
        if (note.id == key)
          openLocal(id, source);
  }
  for (auto &key : clear)
    if (offered[id].erase(key))
      for (auto &[k, n] : local)
        if (n.id == key)
          dismissLocal(n);
  if (known == version)
    return "=";
  S reply = pack(version);
  offered[id].clear();
  for (auto &[k, n] : local) {
    auto row = pack(n);
    if (reply.size() + row.size() > 512 * 1024)
      break;
    offered[id].insert(n.id);
    reply += row;
  }
  return reply;
}
void Engine::update(const S &id, const S &data) {
  if (data == "=" || data.size() > 512 * 1024)
    return;
  Reader r{data};
  S v = r.field(32);
  if (!token(v))
    return;
  Snapshot next;
  while (!r.end()) {
    auto n = r.note();
    if (!token(n.id) || n.app.empty() || next.size() >= 128 ||
        !next.emplace(n.id, n).second)
      return;
  }
  Guard lock(mutex);
  if (!prefs.listens(id) || !peers.count(id))
    return;
  auto &before = remote[id];
  for (auto &[key, n] : before)
    if (!next.count(key))
      withdraw(id + "/" + key);
  for (auto &[key, n] : next)
    if (!before.count(key)) {
      archive(id, peers[id], n);
      display(id + "/" + key, peers[id], n);
    }
  before = std::move(next);
  revisions[id] = v;
}
namespace {
using Client = std::unique_ptr<srvx_client, decltype(&srvx_client_close)>;
using Pipe = std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)>;
// Snapshots may span multiple srvxc frames. Bound the aggregate before
// allocation.
bool writeSnapshot(srvx_channel *ch, const S &data) {
  const auto len = data.size();
  if (!len || len > 512 * 1024)
    return false;
  unsigned char header[] = {static_cast<unsigned char>(len >> 16),
                            static_cast<unsigned char>(len >> 8),
                            static_cast<unsigned char>(len)};
  return !srvx_stream_write_all(ch, header, 3) &&
         !srvx_stream_write_all(ch, data.data(), len);
}
S readSnapshot(srvx_channel *ch) {
  unsigned char header[3];
  if (srvx_stream_read_exact(ch, header, 3))
    return {};
  size_t len = (header[0] << 16) | (header[1] << 8) | header[2];
  if (!len || len > 512 * 1024)
    return {};
  S buf(len, 0);
  if (srvx_stream_read_exact(ch, buf.data(), len))
    return {};
  return buf;
}
S readPacket(srvx_channel *ch) {
  void *p = nullptr;
  size_t size = 0;
  if (srvx_channel_read(ch, &p, &size))
    return {};
  std::unique_ptr<void, decltype(&srvx_free)> data(p, srvx_free);
  if (!size || size > 512 * 1024)
    return {};
  return S((char *)p, size);
}
} // namespace
void Engine::start() {
  using namespace std::chrono_literals;
  std::thread([this] {
    for (;;) {
      try {
        IDs allowed;
        {
          Guard lock(mutex);
          allowed = prefs.paired;
        }
        if (!allowed.empty()) {
          Client c(riox::openMediaClient(), srvx_client_close);
          uint32_t number = 0;
          if (!riox::registerDesktop(c.get(), service, &number) &&
              number == 1) {
            for (auto &id : allowed)
              srvx_service_allow(c.get(), service, number, id.c_str(), 1);
            for (;;) {
              {
                Guard lock(mutex);
                if (allowed != prefs.paired)
                  break;
              }
              srvx_channel *raw = nullptr;
              if (srvx_channel_accept(c.get(), service, number, 750, &raw)) {
                if (S(srvx_error_code()) == "TIMEOUT")
                  continue;
                break;
              }
              Pipe ch(raw, srvx_channel_close);
              S id = srvx_channel_peer(raw);
              if (!allowed.count(id))
                continue;
              try {
                auto reply = answer(id, readPacket(raw));
                writeSnapshot(raw, reply);
              } catch (...) {
              }
            }
          }
        }
      } catch (...) {
      }
      std::this_thread::sleep_for(1s);
    }
  }).detach();
  std::thread([this] {
    for (;;) {
      std::this_thread::sleep_for(2s);
      static int ticks = 0;
      if (++ticks >= 1800) {
        ticks = 0;
        Guard lock(mutex);
        clean();
      }
      {
        Guard lock(mutex);
        if (prefs.paired.empty())
          continue;
      }
      try {
        IDs online;
        auto names = riox::devices(&online);
        {
          Guard lock(mutex);
          peers = names;
          this->online = online;
          for (auto it = pending.begin(); it != pending.end();)
            if (!online.count(it->first))
              it = pending.erase(it);
            else
              ++it;
        }
        for (auto &id : online) {
          auto req = request(id);
          if (req.empty())
            continue;
          Client client(riox::openMediaClient(), srvx_client_close);
          srvx_channel *raw = nullptr;
          if (srvx_channel_open(client.get(), id.c_str(), service, 1, "stream",
                                &raw))
            continue;
          Pipe channel(raw, srvx_channel_close);
          if (!srvx_channel_write(raw, req.data(), req.size()))
            update(id, readSnapshot(raw));
        }
      } catch (...) {
        Guard lock(mutex);
        pending.clear();
        this->online.clear();
      }
    }
  }).detach();
}
} // namespace notices
