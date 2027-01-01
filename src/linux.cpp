#include "fusion.hpp"
#include <gio/gdesktopappinfo.h>
#include <filesystem>
#include <algorithm>
#include <chrono>
namespace riox {
Items localApps() {
  Items apps;
  GList *list = g_app_info_get_all();
  for (auto it = list; it; it = it->next) {
    auto app = G_APP_INFO(it->data);
    const char *id = g_app_info_get_id(app);
    auto exe = g_app_info_get_executable(app);
    if (!id || !G_IS_DESKTOP_APP_INFO(app) || !g_app_info_should_show(app) ||
        maintenanceApp(id, g_app_info_get_display_name(app)))
      continue;
    if (!g_desktop_app_info_get_boolean(G_DESKTOP_APP_INFO(app), "DBusActivatable")) {
      auto program = exe ? g_find_program_in_path(exe) : nullptr;
      if (!program) continue;
      g_free(program);
    }
    if (id && !internalApp(id) && (!exe || !internalApp(exe)))
      apps.emplace(id, g_app_info_get_display_name(app));
  }
  g_list_free_full(list, g_object_unref);
  return apps;
}
static Items catalogIcons(const Items &catalog, const Policy &policy) {
  std::vector<std::string> ids;
  std::string request;
  for (const auto &[id, name] : catalog) {
    if (!policy.publishes(id))
      continue;
    auto info = g_desktop_app_info_new(id.c_str());
    if (!info) continue;
    auto key = g_desktop_app_info_get_string(info, "Icon");
    if (key && *key && strlen(key) <= 4096) {
      ids.push_back(id);
      request.append(key).push_back('\0');
    }
    g_free(key);
    g_object_unref(info);
    if (ids.size() == 512) break;
  }
  if (ids.empty()) return {};
  auto helper = std::filesystem::read_symlink("/proc/self/exe").parent_path() / "riox-icons";
  auto child = g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDIN_PIPE |
      G_SUBPROCESS_FLAGS_STDOUT_PIPE), nullptr, helper.c_str(), nullptr);
  if (!child) return {};
  auto input = g_bytes_new_static(request.data(), request.size());
  GBytes *out = nullptr;
  bool ok = g_subprocess_communicate(child, input, nullptr, &out, nullptr, nullptr) &&
            g_subprocess_get_successful(child);
  g_bytes_unref(input);
  g_object_unref(child);
  Items result;
  if (ok && out && g_bytes_get_size(out) == ids.size() * artworkBytes) {
    auto bytes = static_cast<const char *>(g_bytes_get_data(out, nullptr));
    for (const auto &id : ids) {
      if (std::any_of(bytes, bytes + artworkBytes, [](char c) { return c != 0; }))
        result.emplace(id, std::string(bytes, artworkBytes));
      bytes += artworkBytes;
    }
  }
  if (out) g_bytes_unref(out);
  return result;
}
Items localIcons(const Policy &policy) {
  return catalogIcons(localApps(), policy);
}
// A Wayland client may provide only an app_id. Resolve it via installed
// desktop entries, never interpret the window's class as an icon path.
Bytes desktopIcon(const std::string &app) {
  if (app.empty() || app.size() > 512) return {};
  struct Entry { std::chrono::steady_clock::time_point expires; Bytes bytes; };
  static thread_local std::map<std::string, Entry> cache;
  const auto now = std::chrono::steady_clock::now();
  auto found = cache.find(app);
  if (found != cache.end() && found->second.expires > now) return found->second.bytes;
  if (cache.size() >= 64) cache.clear();
  auto &entry = cache[app];
  entry = {now + std::chrono::minutes(5), {}};
  const auto catalog = localApps();
  const auto filename = app + ".desktop";
  std::string candidate;
  if (catalog.count(filename)) candidate = filename;
  else if (catalog.count(app)) candidate = app;
  else {
    // Avoid selecting a random icon for a class shared by several programs.
    for (const auto &[id, name] : catalog) {
      auto info = g_desktop_app_info_new(id.c_str());
      if (!info) continue;
      auto cls = g_desktop_app_info_get_startup_wm_class(info);
      const bool match = (cls && !g_ascii_strcasecmp(cls, app.c_str())) ||
                         !g_ascii_strcasecmp(id.c_str(), filename.c_str());
      g_object_unref(info);
      if (!match) continue;
      if (!candidate.empty()) {
        candidate.clear();
        break;
      }
      candidate = id;
    }
  }
  if (!candidate.empty()) {
    Policy filter;
    filter.onlySelected = true;
    filter.selected.insert(candidate);
    auto icons = catalogIcons(catalog, filter);
    auto it = icons.find(candidate);
    if (it != icons.end()) entry.bytes.assign(it->second.begin(), it->second.end());
  }
  return entry.bytes;
}
void startLocal(const std::string &id) {
  auto info = g_desktop_app_info_new(id.c_str());
  if (!info)
    throw std::runtime_error("application disappeared");
  auto app = G_APP_INFO(info);
  bool ok = g_app_info_should_show(app) &&
            g_app_info_launch(app, nullptr, nullptr, nullptr);
  g_object_unref(info);
  if (!ok)
    throw std::runtime_error("application launch failed");
}
} // namespace riox

#include "appdirs.hpp"
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
namespace riox {
std::string appIdentity(const fs::path &p) {
  return access(p.c_str(), X_OK) == 0 ? p.filename().string() : std::string{};
}
void openProgram(const fs::path &p) {
  std::string file = p.string();
  char *argv[] = {file.data(), nullptr};
  pid_t child;
  if (posix_spawn(&child, file.c_str(), nullptr, nullptr, argv, environ))
    throw std::runtime_error("cannot start executable");
  std::thread([child] {
    int status;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
  }).detach();
}
} // namespace riox
