#pragma once
#include "fusion.hpp"
#include <iostream>
#ifdef __linux__
#include "appdirs.hpp"
#include <thread>
#include <chrono>
#include <charconv>
#endif
namespace riox {
#ifdef __linux__
std::unique_ptr<Desktop> virtualX11(int, int, bool);
std::unique_ptr<Desktop> virtualDesktop(std::string, int, int, bool);
inline int dimension(std::string text) {
  int n = 0;
  auto end = text.data() + text.size();
  auto r = std::from_chars(text.data(), end, n);
  if (r.ec != std::errc{} || r.ptr != end || n < 64 || n > 8192)
    throw std::invalid_argument("invalid output dimension");
  return n;
}
#endif
inline void runPublisher(int argc, char **argv) {
  Options o;
#ifdef __linux__
  bool independent = std::string(argv[1]) == "virtual", full = false,
       launch = false;
  std::string socket = "riox-0", backend = "auto";
  bool explicitSocket = false;
  int width = 1920, height = 1080;
  Roots roots;
  bool launchOnly = false;
  std::set<std::string> launchIDs, launchPeers;
#endif
  for (int i = 2; i < argc; ++i) {
    std::string option = argv[i];
#ifdef __linux__
    if (option == "--remember-windows" || option == "--auto-app") {
      if (std::string(argv[1]) != "share" || !waylandDisplay())
        throw std::invalid_argument("自动选窗仅可用于 Wayland 系统桌面共享");
      if (option == "--remember-windows") o.rememberWindows = true;
      else {
        if (++i >= argc || !*argv[i]) throw std::invalid_argument("缺少自动共享的应用标识");
        o.autoApps.insert(argv[i]);
      }
      if (!o.autoApps.empty() && (o.rememberWindows ||
          (o.autoApps.size() > 1 && o.autoApps.count("*"))))
        throw std::invalid_argument("请只选择一种窗口授权范围");
      continue;
    }
#endif
    if (option == "--view-only") {
      o.readOnly = true;
      continue;
    }
    if (option == "--only") {
      o.policy.onlySelected = true;
      continue;
    }
#ifdef __linux__
    if (independent && option == "--full-output") {
      full = true;
      continue;
    }
    if (independent && option == "--launch-only") {
      launchOnly = true;
      continue;
    }
    if (independent && option == "--allow-launch") {
      launch = true;
      continue;
    }
#endif
    if (++i >= argc)
      throw std::invalid_argument("missing option value");
    std::string value = argv[i];
    if (option == "--file-confirm-mib") {
      if (value.empty() ||
          value.find_first_not_of("0123456789") != std::string::npos ||
          std::stoul(value) < 1 || std::stoul(value) > 16384)
        throw std::invalid_argument("file confirmation threshold 1..16384 MiB");
      o.fileLimit = std::stoull(value) << 20;
      continue;
    }
#ifdef __linux__
    if (independent && option == "--privacy-label") {
      o.privacyLabel = value;
      continue;
    }
    if (independent && option == "--launch-peer") {
      launchPeers.insert(value);
      continue;
    }
    if (independent && option == "--launch-publish") {
      launchOnly = true;
      launchIDs.insert(value);
      continue;
    }
    if (independent && option == "--backend") {
      if (value != "auto" && value != "x11" && value != "wayland")
        throw std::invalid_argument("expected auto, x11 or wayland");
      backend = value;
      continue;
    }
    if (independent && option == "--socket") {
      explicitSocket = true;
      socket = value;
      continue;
    }
    if (independent && option == "--app-dir") {
      roots.emplace_back(value);
      continue;
    }
    if (independent && option == "--size") {
      auto pos = value.find('x');
      if (pos == std::string::npos)
        throw std::invalid_argument("expected WIDTHxHEIGHT");
      width = dimension(value.substr(0, pos));
      height = dimension(value.substr(pos + 1));
      if (!Image::bounds(width, height))
        throw std::invalid_argument("output too large");
      continue;
    }
#endif
    if (option == "--trust")
      o.policy.trusted.insert(value);
    else if (option == "--trust-view-only") {
      o.policy.trusted.insert(value);
      o.viewers.insert(value);
    } else if (option == "--deny")
      o.policy.denied.insert(value);
    else if (option == "--publish") {
      o.policy.onlySelected = true;
      o.policy.selected.insert(value);
    } else if (option == "--deny-title")
      o.titles.insert(value);
    else if (option == "--deny-process")
      o.processes.insert(value);
    else if (option == "--deny-window")
      o.excluded.insert(value);
    else if (option == "--codec") {
      if (value == "zstd")
        o.preference = Lossless;
      else if (value == "h264")
        o.preference = H264;
      else if (value == "pyrowave")
        o.preference = Wave;
      else if (value != "auto")
        throw std::invalid_argument("unknown codec");
    } else
      throw std::invalid_argument("unknown option: " + option);
  }
  if (std::string(argv[1]) != "windows" &&
      (o.policy.trusted.empty() || o.policy.trusted.count("*")))
    throw std::invalid_argument("explicit trusted peer ID required");
#ifdef __linux__
  if (independent) {
    if (full &&
        (launchOnly || o.policy.onlySelected || !o.policy.denied.empty() ||
         !o.excluded.empty() || !o.processes.empty() || !o.titles.empty()))
      throw std::invalid_argument("full output cannot enforce window filters");
    if (!launch && !roots.empty())
      throw std::invalid_argument("--app-dir needs --allow-launch");
    Policy apps = o.policy;
    if (launchOnly) {
      if (!launch || o.policy.onlySelected)
        throw std::invalid_argument("invalid launch policy");
      apps.onlySelected = true;
      apps.selected = launchIDs;
    }
    for (auto &id : o.viewers)
      apps.trusted.erase(id);
    if (!launchPeers.empty())
      for (auto &id : o.policy.trusted)
        if (!launchPeers.count(id)) apps.trusted.erase(id);
    if (launch && (o.readOnly || apps.trusted.empty()))
      throw std::invalid_argument("launch needs a controlling peer");
    if (launch)
      programBrowser(apps, roots);
    bool x11 = backend == "x11";
    if (backend == "auto") {
#ifdef RIOX_VIRTUAL
      x11 = !explicitSocket && !waylandDisplay();
#else
      x11 = !explicitSocket;
#endif
    }
    if (x11 && (explicitSocket || !o.privacyLabel.empty()))
      throw std::invalid_argument("X11 独立会话不支持 Wayland 套接字或 GNOME 隐私屏");
    std::unique_ptr<Desktop> d;
    if (x11)
      d = virtualX11(width, height, full);
    else {
#ifdef RIOX_VIRTUAL
      d = virtualDesktop(socket, width, height, full);
#else
      throw std::runtime_error("此构建未启用 Wayland 虚拟会话");
#endif
    }
    o.readOnly |= !d->canControl();
    if (launch)
      std::thread([apps, roots] {
        for (;;)
          try {
            serveApps(apps, roots);
          } catch (const std::exception &e) {
            std::cerr << "Virtual launcher: " << e.what() << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(2));
          }
      }).detach();
    for (;;)
      try {
        publish(*d, o);
      } catch (const std::exception &e) {
        d->reset();
        std::cerr << "Virtual publisher: " << e.what() << std::endl;
        std::this_thread::sleep_for(std::chrono::seconds(2));
      }
  }
#endif
#ifdef __linux__
  if (waylandDisplay())
    o.readOnly = true;
#endif
  auto d = desktop(o);
  o.readOnly |= !d->canControl();
  if (std::string(argv[1]) == "windows") {
    for (const auto &w : d->list())
      if (o.allowed(w))
        std::cout << w.id << '\t' << w.app << '\t' << w.process << '\t'
                  << w.title << '\n';
  } else
    publish(*d, o);
}
} // namespace riox
