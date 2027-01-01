#include "core.hpp"
#include "fusion.hpp"
#include "artwork.hpp"
#include <zstd.h>
#include "srvx.h"
#include "register.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <fstream>
#include <filesystem>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace riox {
namespace {
const char *service = "riox.launcher.v1";
using Client = std::unique_ptr<srvx_client, decltype(&srvx_client_close)>;
using Channel = std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)>;
void check(int status) {
  if (status)
    throw std::runtime_error(std::string(srvx_error_code()) + " " +
                             srvx_error_message());
}
bool valid(const std::string &s) {
  return !s.empty() && s.size() <= 2048 &&
         std::none_of(s.begin(), s.end(),
                      [](unsigned char c) { return c < 32 || c == 127; });
}
// Read the primary endpoint only from the current user's private runtime
// directory. A manually selected workspace always takes precedence.
std::string primaryEndpoint() {
  std::filesystem::path root;
#ifdef _WIN32
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    return {};
  root = std::filesystem::path(local) / L"srvx" / L"run";
  CoTaskMemFree(local);
#else
  root = "/tmp/srvxd-" + std::to_string(geteuid());
  struct stat st{};
  if (lstat(root.c_str(), &st) || !S_ISDIR(st.st_mode) ||
      st.st_uid != geteuid() || (st.st_mode & 077))
    return {};
#endif
  std::ifstream f(root / "primary.endpoint", std::ios::binary);
  char path[4096];
  f.read(path, sizeof path);
  if (!f.eof() || !f.gcount())
    return {};
  std::string endpoint(path, f.gcount());
  if (endpoint.find('\0') != std::string::npos)
    return {};
#ifndef _WIN32
  if (endpoint[0] != '/')
    return {};
#endif
  return endpoint;
}
Client connectLocal() {
  srvx_client *raw = nullptr;
  const char *endpoint = std::getenv("SRVX_ENDPOINT");
#ifndef _WIN32
  std::string path;
  if (!endpoint || !*endpoint) {
    auto base = [](const char *name) {
      auto value = std::getenv(name);
      return value && *value == '/' ? std::string(value) : std::string();
    };
    path = base("XDG_RUNTIME_DIR");
    if (path.empty()) {
      path = base("XDG_DATA_HOME");
      if (path.empty()) {
        path = base("HOME");
        if (path.empty())
          throw LocalUnavailable();
        path += "/.local/share";
      }
      path += "/srvx";
    }
    path += "/srvx.sock";
    endpoint = path.c_str();
  }
#endif
  if (srvx_client_open(endpoint && *endpoint ? endpoint : nullptr, "riox",
                       &raw)) {
    auto overridePath = std::getenv("SRVX_ENDPOINT");
    if (overridePath && *overridePath)
      throw LocalUnavailable();
    auto primary = primaryEndpoint();
    if (primary.empty() || (endpoint && primary == endpoint) ||
        srvx_client_open(primary.c_str(), "riox", &raw))
      throw LocalUnavailable();
  }
  return Client(raw, srvx_client_close);
}
std::string receive(srvx_channel *ch) {
  void *raw = nullptr;
  size_t n = 0;
  check(srvx_channel_read(ch, &raw, &n));
  std::unique_ptr<void, decltype(&srvx_free)> buf(raw, srvx_free);
  return std::string(static_cast<char *>(raw), n);
}
void send(srvx_channel *ch, const std::string &s) {
  check(srvx_channel_write(ch, s.data(), s.size()));
}
Items request(const std::string &peer, const std::string &op) {
  auto c = connectLocal();
  srvx_channel *raw = nullptr;
  // Retry only opening the channel. Never replay a launch request.
  for (int i = 0;; ++i) {
    int rc = srvx_channel_open(c.get(), peer.c_str(), service, 1, "stream", &raw);
    if (!rc)
      break;
    if (std::string(srvx_error_code()) != "DUPLICATE_IDENTITY")
      check(rc);
    if (i == 9 || op != "LIST")
      throw std::runtime_error("设备身份冲突，请检查是否有多台设备使用同一身份");
    std::this_thread::sleep_for(std::chrono::seconds(1));
  }
  Channel channel(raw, srvx_channel_close);
  send(raw, op);
  const bool icons = op == "ICONS128Z";
  Items items;
  for (;;) {
    auto row = receive(raw);
    if (row == "OK")
      return items;
    if (row == "RESOURCE_LIMIT")
      throw std::runtime_error("远端无法分配视频编码器，请关闭其他窗口或减小画面尺寸");
    auto split = row.find('\t');
    if (items.size() >= (icons ? 512 : 4096) || split == row.npos ||
        !valid(row.substr(0, split)) ||
        (!icons && !valid(row.substr(split + 1))))
      throw std::runtime_error("unavailable or invalid application");
    auto value = row.substr(split + 1);
    if (icons) {
      if (value.size() > ZSTD_compressBound(artworkBytes))
        throw std::runtime_error("oversized icon");
      std::string tile(artworkBytes, '\0');
      if (ZSTD_decompress(tile.data(), tile.size(), value.data(), value.size()) != tile.size())
        throw std::runtime_error("invalid icon");
      value.swap(tile);
    }
    if (!items.emplace(row.substr(0, split), std::move(value)).second && icons)
      throw std::runtime_error("duplicate icon");
  }
}
} // namespace

static std::string lowerASCII(std::string value) {
  for (char &c : value)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';
  return value;
}
bool internalApp(const std::string &id) {
  auto base = lowerASCII(id.substr(id.find_last_of("/\\") + 1));
  for (auto ext : {".exe", ".desktop", ".app"}) {
    const std::string suffix(ext);
    if (base.size() >= suffix.size() &&
        base.compare(base.size() - suffix.size(), suffix.size(), suffix) == 0)
      base.resize(base.size() - suffix.size());
  }
  // A fused window may advertise its own desktop ID / AppUserModelID
  // even when the compositor does not expose the Riox executable.
  if (base.rfind("org.cirnobox.riox.remote.", 0) == 0 ||
      base.rfind("cirnobox.riox.", 0) == 0)
    return true;
  return base == "riox" || base == "rioxd" || base == "riox-clipboard" ||
         base == "riox-icons" || base == "rioxdock" || base == "rioxnetwork" || base == "srvx" || base == "srvxd" ||
         base == "srvxctl" || base == "srvxd-arm64" ||
         base == "org.cirnobox.riox" || base == "org.cirnobox.srvx" ||
         base == "org.cirnobox.srvxd";
}
bool maintenanceApp(const std::string &id, const std::string &name) {
  auto key = lowerASCII(id.substr(id.find_last_of("/\\") + 1));
  auto title = lowerASCII(name);
  for (const std::string prefix : {"uninstall ", "uninstaller for ", "卸载 ", "解除安装 "})
    if (title.rfind(prefix, 0) == 0)
      return true;
  for (const std::string suffix : {" uninstaller", " setup wizard", " install assistant",
                                   " update helper", " update assistant", "安装助手",
                                   "更新助手", "卸载程序", "安装向导"})
    if (title.size() >= suffix.size() &&
        title.compare(title.size() - suffix.size(), suffix.size(), suffix) == 0)
      return true;
  static const std::set<std::string> hidden = {
    "uninstall", "uninstaller", "setup", "installer", "update helper",
    "卸载", "安装程序", "卸载工具", "uninstall.exe", "unins000.exe",
    "setup.exe", "installer.exe", "updatehelper.exe", "com.apple.installer"};
  return hidden.count(key) || hidden.count(title);
}

bool systemTool(const std::string &id, const std::string &name) {
  static const std::set<std::string> tools = {
    "regedit", "regedit.exe", "microsoft.windows.regedit", "registry editor",
    "local security policy", "windows defender firewall with advanced security",
    "windows firewall with advanced security", "disk management", "computer management",
    "device manager", "disk cleanup", "optimize drives", "services", "task scheduler",
    "event viewer", "print management", "system configuration", "system information",
    "performance monitor", "resource monitor", "windows tools", "disk utility",
    "activity monitor", "com.apple.diskutility", "com.apple.activitymonitor",
    "com.apple.systemprofiler", "org.gnome.diskutility.desktop", "org.gnome.systemmonitor.desktop",
    "org.kde.partitionmanager.desktop", "org.kde.plasma-systemmonitor.desktop",
    "gparted.desktop", "gnome-disks.desktop", "secpol.msc", "diskmgmt.msc", "wf.msc",
    "本地安全策略", "注册表编辑器", "磁盘管理", "防火墙管理", "计算机管理",
    "高级安全 windows defender 防火墙", "高级安全 windows 防火墙", "磁盘清理",
    "设备管理器", "事件查看器", "打印管理", "服务", "系统配置", "任务计划程序",
    "性能监视器", "资源监视器", "windows 工具", "系统信息", "磁盘工具", "活动监视器"};
  return tools.count(lowerASCII(id.substr(id.find_last_of("/\\") + 1))) ||
         tools.count(lowerASCII(name));
}

bool mappedApp(const std::string &id, const std::string &name) {
  auto key = lowerASCII(id);
  if (key.rfind("com.parallels.winapp.", 0) == 0 ||
      key.rfind("com.parallels.application.", 0) == 0)
    return true;
  if (key.rfind("microsoft.autogenerated.", 0) != 0)
    return false;
  for (const std::string suffix : {" (mac)", " (mac os x)", " (macos)"})
    if (name.size() >= suffix.size() &&
        lowerASCII(name.substr(name.size() - suffix.size())) == suffix)
      return true;
  return false;
}

bool Policy::publishes(const std::string &id) const {
  return valid(id) && !internalApp(id) && !denied.count(id) &&
         (!onlySelected || selected.count(id));
}

Result dispatch(const Policy &p, const std::string &peer,
                const std::string &req, const Catalog &catalog,
                const Start &start) {
  if (!p.trusted.count(peer))
    return {"DENIED"};
  if (req == "LIST") {
    Result rows;
    for (const auto &[id, name] : catalog()) {
      if (p.publishes(id) && valid(name) && !mappedApp(id, name) && !maintenanceApp(id, name))
        rows.push_back(id + "\t" + name);
      if (rows.size() == 4096)
        break;
    }
    rows.push_back("OK");
    return rows;
  }
  if (req.compare(0, 6, "START\t") != 0)
    return {"DENIED"};
  auto id = req.substr(6);
  if (!p.publishes(id))
    return {"DENIED"};
  auto current = catalog();
  auto it = current.find(id);
  if (it == current.end() || !valid(it->second) || mappedApp(id, it->second) ||
      maintenanceApp(id, it->second))
    return {"DENIED"};
  start(id);
  return {"OK"};
}

Items devices() { return devices(nullptr); }
Items devices(std::set<std::string> *online) {
  auto c = connectLocal();
  srvx_value *raw = nullptr;
  check(srvx_call(c.get(), "device.list", nullptr, 0, &raw));
  std::unique_ptr<srvx_value, decltype(&srvx_value_free)> result(
      raw, srvx_value_free);
  Items list;
  for (size_t i = 0; i < srvx_value_count(raw); i++) {
    auto item = srvx_value_at(raw, i);
    auto id = srvx_value_string(srvx_value_get(item, "id"));
    auto name = srvx_value_string(srvx_value_get(item, "name"));
    if (id && name && !srvx_value_bool(srvx_value_get(item, "self"))) {
      list.emplace(id, name);
      if (online && srvx_value_bool(srvx_value_get(item, "online")))
        online->insert(id);
    }
  }
  return list;
}
Items remoteIcons(const std::string &peer) { return request(peer, "ICONS128Z"); }
IconSet cachedIcons(const std::string &peer, const Items &apps) {
  static ArtworkCache cache;
  return cache.get(peer, apps, [&] { return remoteIcons(peer); });
}
Items remoteApps(const std::string &peer) {
  auto apps = request(peer, "LIST");
  for (auto it = apps.begin(); it != apps.end();)
    if (internalApp(it->first) || mappedApp(it->first, it->second) ||
        maintenanceApp(it->first, it->second))
      it = apps.erase(it);
    else
      ++it;
  return apps;
}
void launch(const std::string &peer, const std::string &id) {
  if (!valid(id))
    throw std::invalid_argument("invalid application ID");
  request(peer, "START\t" + id);
}

Items browse(const std::string &peer, const std::string &token) {
  if (!token.empty() && (!valid(token) || token.front() != 'd'))
    throw std::invalid_argument("invalid folder");
  return request(peer, "BROWSE\t" + token);
}
void openEntry(const std::string &peer, const std::string &token) {
  if (!valid(token) || token.front() != 'a')
    throw std::invalid_argument("invalid application");
  request(peer, "OPEN\t" + token);
}
void serve(const Policy &policy, const Catalog &catalog, const Start &start,
           const Browser &browser, const Artwork &artwork) {
  if (policy.trusted.empty() || policy.trusted.count("*"))
    throw std::invalid_argument("explicit trusted device required");
  auto c = connectLocal();
  uint32_t number = 0;
  check(registerDesktop(c.get(), service, &number));
  for (const auto &id : policy.trusted)
    check(srvx_service_allow(c.get(), service, number, id.c_str(), 1));
  std::cout << "ready" << std::endl;
  for (;;) {
    srvx_channel *raw = nullptr;
    if (srvx_channel_accept(c.get(), service, number, 1000, &raw)) {
      if (std::string(srvx_error_code()) == "TIMEOUT")
        continue;
      check(-1);
    }
    Channel channel(raw, srvx_channel_close);
    try {
      auto req = receive(raw);
      std::string peer = srvx_channel_peer(raw);
      Result rows;
      bool run = req.rfind("OPEN\t", 0) == 0;
      if (req == "ICONS128Z" && artwork && policy.trusted.count(peer)) {
        for (const auto &[id, pixels] : artwork(policy)) {
          if (!policy.publishes(id) || pixels.size() != artworkBytes)
            continue;
          std::string packed(ZSTD_compressBound(artworkBytes), '\0');
          auto size = ZSTD_compress(packed.data(), packed.size(), pixels.data(), pixels.size(), 1);
          if (ZSTD_isError(size))
            continue;
          packed.resize(size);
          rows.push_back(id + "\t" + packed);
          if (rows.size() == 512)
            break;
        }
        rows.push_back("OK");
      } else if (browser && policy.trusted.count(peer) &&
          (run || req.rfind("BROWSE\t", 0) == 0)) {
        for (auto &[key, value] : browser(peer, req.substr(run ? 5 : 7), run))
          rows.push_back(key + "\t" + value);
        rows.push_back("OK");
      } else
        rows = dispatch(policy, peer, req, catalog, start);
      for (auto &row : rows)
        send(raw, row);
    } catch (const std::exception &err) {
      std::cerr << err.what() << std::endl;
      srvx_channel_write(raw, "ERROR", 5);
    }
  }
}
} // namespace riox

namespace riox {
srvx_client *openMediaClient() { return connectLocal().release(); }
} // namespace riox
