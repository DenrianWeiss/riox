#pragma once
#include <X11/Xlib.h>
#include <glib.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <cstdlib>
#include <fstream>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <unistd.h>

namespace riox {
// Start before the application-launch and transport threads. The original
// process supervises the server, WM and publisher for the whole session.
class XSession {
  std::string dir;
  pid_t server = -1, wm = -1, worker = -1;
  sigset_t signals{}, previous{};
  pid_t child() {
    auto owner = getpid();
    auto pid = fork();
    if (pid < 0)
      throw std::runtime_error("无法创建 X11 会话进程");
    if (!pid) {
      if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != owner)
        _exit(1);
      sigprocmask(SIG_SETMASK, &previous, nullptr);
    }
    return pid;
  }
  static void stop(pid_t pid) {
    if (pid <= 0)
      return;
    kill(pid, SIGTERM);
    for (int i = 0; i < 20; ++i) {
      auto result = waitpid(pid, nullptr, WNOHANG);
      if (result == pid || (result < 0 && errno == ECHILD))
        return;
      usleep(5000);
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
    }
  }
  void cleanup() {
    stop(worker);
    stop(wm);
    stop(server);
    if (!dir.empty()) {
      unlink((dir + "/auth").c_str());
      unlink((dir + "/rc.xml").c_str());
      rmdir(dir.c_str());
    }
  }

public:
  ~XSession() { cleanup(); }
  void start(int width, int height) {
    g_autofree char *xvfb = g_find_program_in_path("Xvfb");
    g_autofree char *openbox = g_find_program_in_path("openbox");
    if (!xvfb || !openbox)
      throw std::runtime_error(
          "X11 独立会话需要 Xvfb 和 Openbox，请安装 xvfb 和 openbox");
    char pattern[] = "/tmp/riox-x11-XXXXXX";
    if (!mkdtemp(pattern))
      throw std::runtime_error("无法创建私有 X11 目录");
    dir = pattern;
    auto auth = dir + "/auth", config = dir + "/rc.xml";
    // FamilyWild and an empty display number allow Xvfb to allocate a free
    // display atomically via -displayfd. The cookie never appears in argv.
    unsigned char cookie[16];
    if (getrandom(cookie, sizeof cookie, 0) != sizeof cookie)
      throw std::runtime_error("无法创建 X11 会话凭据");
    constexpr char header[] = "\xff\xff\0\0\0\0\0\x12MIT-MAGIC-COOKIE-1\0\x10";
    std::ofstream file(auth, std::ios::binary);
    file.write(header, sizeof(header) - 1);
    file.write(reinterpret_cast<char *>(cookie), sizeof cookie);
    file.close();
    if (!file)
      throw std::runtime_error("无法写入 X11 会话凭据");
    std::ofstream rc(config);
    rc << R"(<openbox_config xmlns="http://openbox.org/3.4/rc"><desktops><number>1</number></desktops><keyboard/><mouse/></openbox_config>)";
    rc.close();
    if (!rc)
      throw std::runtime_error("无法写入窗口管理器配置");
    sigemptyset(&signals);
    for (int s : {SIGTERM, SIGINT, SIGHUP, SIGCHLD})
      sigaddset(&signals, s);
    if (sigprocmask(SIG_BLOCK, &signals, &previous))
      throw std::runtime_error("无法监视 X11 会话");
    int fds[2];
    if (pipe(fds))
      throw std::runtime_error("无法启动虚拟显示器");
    auto size = std::to_string(width) + "x" + std::to_string(height) + "x24";
    auto fd = std::to_string(fds[1]);
    server = child();
    if (!server) {
      close(fds[0]);
      execl(xvfb, "Xvfb", "-displayfd", fd.c_str(), "-screen", "0",
            size.c_str(), "-nolisten", "tcp", "-noreset", "-auth", auth.c_str(),
            static_cast<char *>(nullptr));
      _exit(127);
    }
    close(fds[1]);
    pollfd p{fds[0], POLLIN, 0};
    char buf[32]{};
    // Xorg may write the display number and its newline separately.
    using namespace std::chrono;
    auto deadline = steady_clock::now() + seconds(5);
    size_t n = 0;
    while (n < sizeof buf - 1 && (!n || buf[n - 1] != '\n')) {
      auto remaining =
          duration_cast<milliseconds>(deadline - steady_clock::now()).count();
      if (remaining <= 0)
        break;
      int result = poll(&p, 1, int(remaining));
      if (result < 0 && errno == EINTR)
        continue;
      if (result <= 0)
        break;
      auto count = read(fds[0], buf + n, sizeof buf - 1 - n);
      if (count < 0 && errno == EINTR)
        continue;
      if (count <= 0)
        break;
      n += size_t(count);
    }
    close(fds[0]);
    if (n < 2 || buf[n - 1] != '\n' ||
        strspn(buf, "0123456789") != size_t(n - 1))
      throw std::runtime_error(
          "Xvfb 未能启动独立显示器，请检查可用资源及 X11 日志");
    buf[n - 1] = 0;
    auto display = ":" + std::string(buf);
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY"))
      setenv("RIOX_HEADLESS", "1", 1);
    for (auto key :
         {"DISPLAY", "XAUTHORITY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM",
          "GDK_BACKEND", "XDG_SESSION_TYPE", "DBUS_SESSION_BUS_ADDRESS"})
      setenv((std::string("RIOX_ORIGINAL_") + key).c_str(),
             getenv(key) ? getenv(key) : "", 1);
    unsetenv("WAYLAND_DISPLAY");
    unsetenv("WAYLAND_SOCKET");
    unsetenv("SESSION_MANAGER");
    setenv("DISPLAY", display.c_str(), 1);
    setenv("XAUTHORITY", auth.c_str(), 1);
    setenv("XDG_SESSION_TYPE", "x11", 1);
    setenv("QT_QPA_PLATFORM", "xcb", 1);
    setenv("GDK_BACKEND", "x11", 1);
    auto bus = getenv("RIOX_VIRTUAL_BUS_ADDRESS");
    setenv("DBUS_SESSION_BUS_ADDRESS", bus && *bus ? bus : "disabled:", 1);
    wm = child();
    if (!wm) {
      execl(openbox, "openbox", "--sm-disable", "--config-file", config.c_str(),
            static_cast<char *>(nullptr));
      _exit(127);
    }
    auto d = XOpenDisplay(display.c_str());
    if (!d)
      throw std::runtime_error("无法连接独立 X11 显示器");
    auto selection = XInternAtom(d, "WM_S0", False);
    bool ready = false;
    for (int i = 0; i < 150; ++i) {
      if (XGetSelectionOwner(d, selection) != None) {
        ready = true;
        break;
      }
      usleep(20000);
    }
    XCloseDisplay(d);
    if (!ready)
      throw std::runtime_error("无法启动窗口管理器，请安装 Openbox");
    std::cerr << "Virtual X11 DISPLAY=" << display << " XAUTHORITY=" << auth
              << std::endl;
    worker = child();
    if (!worker) {
      server = wm = -1;
      dir.clear();
      return;
    }
    int sig = 0;
    while (sigwait(&signals, &sig) != 0) {
    }
    cleanup();
    _exit(sig == SIGCHLD ? 1 : 0);
  }
};
} // namespace riox
