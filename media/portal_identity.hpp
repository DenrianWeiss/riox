#pragma once
#include "core.hpp"
#include <glib.h>
#include <cstdint>
#include <string>

namespace riox::wayland {
// Only accept desktop IDs, never treat metadata as a path to open or launch.
// KWin sometimes supplies a complete desktop filename as its stream name.
inline std::string desktopId(std::string value) {
  constexpr char suffix[] = ".desktop";
  const bool file = value.size() >= sizeof(suffix) - 1 &&
                    value.compare(value.size() - sizeof(suffix) + 1,
                                  sizeof(suffix) - 1, suffix) == 0;
  if (file) {
    value.resize(value.size() - sizeof(suffix) + 1);
    if (!value.empty() && value.front() == '/')
      value.erase(0, value.find_last_of('/') + 1);
  }
  if (value.empty() || value.size() > 255 || (!g_ascii_isalnum(value.front()) && value.front() != '_') ||
      value.find("..") != std::string::npos)
    return {};
  for (unsigned char c : value)
    if (!g_ascii_isalnum(c) && c != '.' && c != '-' && c != '_' && c != '+' && c != '@')
      return {};
  return value;
}

struct StreamIdentity {
  std::string serial;
  std::string application;
  std::string kwin;
  bool conflict = false;
  // Do not let a second hint turn an excluded window into an anonymous one.
  bool internal = false;

  void fromPortal(GVariant *props) {
    guint64 number = 0;
    if (g_variant_lookup(props, "pipewire-serial", "t", &number) && number)
      serial = std::to_string(number);
    // Optional backend hints on the selected stream only. Neither id nor
    // mapping_id denotes an app. The caller's portal app_id is unrelated.
    for (auto key : {"app_id", "app-id", "desktop_file_id", "desktop-file-id"}) {
      const char *value = nullptr;
      if (!g_variant_lookup(props, key, "&s", &value)) continue;
      auto candidate = desktopId(value);
      if (candidate.empty()) continue;
      internal |= internalApp(candidate);
      if (!application.empty() && application != candidate) conflict = true;
      application = candidate;
    }
  }
  bool matches(const char *objectSerial) const {
    return serial.empty() || (objectSerial && serial == objectSerial);
  }
  void streamName(const char *name) {
    constexpr char prefix[] = "kwin-screencast-";
    if (!name || !g_str_has_prefix(name, prefix)) return;
    auto candidate = desktopId(name + sizeof(prefix) - 1);
    if (candidate.empty()) return;
    internal |= internalApp(candidate);
    if (!kwin.empty() && kwin != candidate) conflict = true;
    kwin = candidate;
  }
  std::string app() const {
    if (conflict || (!application.empty() && !kwin.empty() && application != kwin))
      return {};
    return application.empty() ? kwin : application;
  }
  // A stream is unique only within its session. Never group unrelated
  // anonymous windows by their compositor, dimensions, title or PID.
  static std::string anonymous(uint32_t node) {
    return "Wayland " + std::to_string(node);
  }
};
} // namespace riox::wayland
