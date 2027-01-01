#include "side.hpp"
#include "gnome_privacy.hpp"
#include <poll.h>
namespace riox::side {
extern std::function<bool(Formats &)> readSeat;
extern std::function<bool(const Formats &)> writeSeat;
} // namespace riox::side
#include "virtual.h"
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <future>
#include <thread>
#include <iostream>
#include <cerrno>
#include <csignal>
#include <cstdlib>

extern "C" bool rx_internal_window(const char *app, const char *process) {
  return (app && riox::internalApp(app)) || (process && riox::internalApp(process));
}

namespace riox {
namespace {
// SIGTERM may arrive on a transport thread. Only the compositor thread
// tears down the display and its socket, never the signal handler.
volatile std::sig_atomic_t stopFd = -1;
void requestStop(int) {
  int saved = errno;
  uint64_t one = 1;
  if (stopFd >= 0) {
    ssize_t result = write(stopFd, &one, sizeof(one));
    (void)result;
  }
  errno = saved;
}
Window convert(rx_window w) {
  return {w.id,     w.app, w.title, uint32_t(w.width), uint32_t(w.height),
          w.process};
}
// publish() can block on the transport indefinitely. Keep dispatching client
// requests and frame callbacks even when no viewer is connected.
class VirtualDesktop final : public Desktop {
  // Prefer the user's existing PulseAudio / PipeWire server. A headless
  // account can provide a private output without exposing physical devices.
  void ensureAudio(const std::string &socket) {
    std::string runtime = getenv("XDG_RUNTIME_DIR");
    if (getenv("PULSE_SERVER") ||
        !access((runtime + "/pulse/native").c_str(), F_OK) ||
        access("/usr/bin/pulseaudio", X_OK))
      return;
    auto path = runtime + "/" + socket + ".pulse";
    if (path.size() > 100 || !access(path.c_str(), F_OK))
      return;
    auto arg = "module-native-protocol-unix socket=" + path;
    auto parent = getpid();
    auto child = fork();
    if (child == 0) {
      if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() != parent)
        _exit(1);
      execl("/usr/bin/pulseaudio", "pulseaudio", "-n", "--daemonize=no",
            "--exit-idle-time=-1", "--use-pid-file=no", "-L", arg.c_str(), "-L",
            "module-null-sink sink_name=riox rate=48000", (char *)nullptr);
      _exit(127);
    }
    if (child < 0)
      return;
    for (int i = 0; i < 60; ++i) {
      if (waitpid(child, nullptr, WNOHANG) == child)
        return;
      if (!access(path.c_str(), F_OK)) {
        setenv("PULSE_SERVER", ("unix:" + path).c_str(), 1);
        return;
      }
      usleep(20000);
    }
    kill(child, SIGTERM);
    waitpid(child, nullptr, 0);
  }
  GnomePrivacy curtain;
  unsigned privacy(unsigned cmd, const std::string &label) override {
    return curtain.update(cmd, label);
  }
  bool offer = false;
  wl_display *display = nullptr;
  rx_server *server = nullptr;
  wl_event_source *wake = nullptr;
  int fd = -1;
  int stop = -1;
  wl_event_source *shutdown = nullptr;
  bool exiting = false;
  static int terminate(int, uint32_t, void *data) {
    auto self = static_cast<VirtualDesktop *>(data);
    std::lock_guard guard(self->lock);
    self->exiting = true;
    wl_display_terminate(self->display);
    return 0;
  }
  std::thread loop;
  std::mutex lock, serialize;
  std::function<void()> pending;
  static int dispatch(int fd, uint32_t, void *data) {
    auto self = static_cast<VirtualDesktop *>(data);
    eventfd_t n;
    while (eventfd_read(fd, &n) < 0)
      if (errno != EINTR)
        return 0;
    std::function<void()> task;
    {
      std::lock_guard guard(self->lock);
      task = std::move(self->pending);
    }
    task();
    return 0;
  }
  // The transport has one consumer. Only copied pixels and metadata leave
  // the compositor thread, never wl_resource pointers.
  template <class F> auto invoke(F f) {
    std::lock_guard serial(serialize);
    auto task =
        std::make_shared<std::packaged_task<decltype(f())()>>(std::move(f));
    auto result = task->get_future();
    {
      std::lock_guard guard(lock);
      // The publisher may notice srvxd disconnecting during shutdown.
      // No more wake writes or server calls once teardown has started.
      if (exiting) {
        if constexpr (std::is_void_v<decltype(f())>)
          return;
        else
          return decltype(f()){};
      }
      pending = [task] { (*task)(); };
      while (eventfd_write(fd, 1) < 0)
        if (errno != EINTR)
          throw std::runtime_error("compositor wake failed");
    }
    return result.get();
  }
  bool current(const Window &w) {
    rx_window raw;
    if (!rx_lookup(server, w.id, &raw))
      return false;
    auto live = convert(raw);
    return w.width == live.width && w.height == live.height &&
           w.title == live.title && w.app == live.app &&
           w.process == live.process;
  }

public:
  void start(std::string socket, int width, int height, bool full) {
    auto runtime = getenv("XDG_RUNTIME_DIR");
    struct stat st{};
    if (!runtime || *runtime != '/' || stat(runtime, &st) ||
        !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 0077))
      throw std::runtime_error(
          "set XDG_RUNTIME_DIR to a private user-owned directory (0700)");
    if (socket.empty() || socket.size() > 64 || socket == "." ||
        socket == ".." ||
        socket.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRS"
                                 "TUVWXYZ0123456789-_.") != std::string::npos)
      throw std::runtime_error("invalid Wayland socket name");
    struct stat existing{};
    if (!lstat((std::string(runtime) + "/" + socket).c_str(), &existing) ||
        errno != ENOENT)
      throw std::runtime_error("Wayland socket already exists");
    display = wl_display_create();
    if (!display || wl_display_add_socket(display, socket.c_str()) < 0)
      throw std::runtime_error("cannot bind Wayland socket");
    offer = full;
    server = rx_create(display, width, height);
    if (!server)
      throw std::runtime_error("cannot initialize virtual compositor");
    fd = eventfd(0, EFD_CLOEXEC);
    if (fd < 0 ||
        !(wake = wl_event_loop_add_fd(wl_display_get_event_loop(display), fd,
                                      WL_EVENT_READABLE, dispatch, this)))
      throw std::runtime_error("cannot initialize virtual event loop");
    stop = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (stop < 0 || !(shutdown = wl_event_loop_add_fd(
                          wl_display_get_event_loop(display), stop,
                          WL_EVENT_READABLE, terminate, this)))
      throw std::runtime_error("cannot install display shutdown hook");
    stopFd = stop;
    struct sigaction action{};
    sigemptyset(&action.sa_mask);
    action.sa_handler = requestStop;
    action.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);
    // Do not let desktop-entry activation redirect launches into the
    // host D-Bus session. A private bus can be supplied explicitly.
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
      setenv("RIOX_HEADLESS", "1", 1);
      ensureAudio(socket);
    }
    for (auto key : {"WAYLAND_DISPLAY", "DISPLAY", "QT_QPA_PLATFORM",
                     "DBUS_SESSION_BUS_ADDRESS"})
      setenv((std::string("RIOX_ORIGINAL_") + key).c_str(),
             getenv(key) ? getenv(key) : "", 1);
    side::writeSeat = [this](const side::Formats &formats) {
      return invoke([&] {
        auto data = new side::Formats(formats);
        if (data->count("text/plain"))
          (*data)["text/plain;charset=utf-8"] = data->at("text/plain");
        std::vector<const char *> names;
        for (auto &it : *data)
          names.push_back(it.first.c_str());
        rx_paste(
            server, names.data(), names.size(), data,
            [](void *owner, const char *name, int fd) {
              auto &f = *(side::Formats *)owner;
              auto i = f.find(name);
              if (i == f.end()) {
                close(fd);
                return;
              }
              std::thread([fd, b = i->second] {
                sigset_t set;
                sigemptyset(&set);
                sigaddset(&set, SIGPIPE);
                pthread_sigmask(SIG_BLOCK, &set, nullptr);
                size_t pos = 0;
                while (pos < b.size()) {
                  pollfd event{fd, POLLOUT, 0};
                  if (poll(&event, 1, 2000) <= 0)
                    break;
                  auto n = write(fd, b.data() + pos,
                                 std::min<size_t>(4096, b.size() - pos));
                  if (n <= 0)
                    break;
                  pos += n;
                }
                close(fd);
              }).detach();
            },
            [](void *owner) { delete (side::Formats *)owner; });
        return true;
      });
    };
    side::readSeat = [this](side::Formats &f) {
      const char *types[] = {
          "text/uri-list", "text/plain", "text/plain;charset=utf-8",
          "text/html",     "text/rtf",   "image/png",
          "image/jpeg",    "image/gif",  "image/webp",
          "image/tiff"};
      int fds[std::size(types)];
      std::fill_n(fds, std::size(types), -1);
      if (!invoke(
              [&] { return rx_copy(server, types, std::size(types), fds); }))
        return false;
      for (size_t i = 0; i < std::size(types); i++) {
        int fd = fds[i];
        if (fd < 0)
          continue;
        Bytes b;
        uint8_t chunk[16384];
        while (b.size() < 64 * side::MiB) {
          pollfd event{fd, POLLIN, 0};
          if (poll(&event, 1, 1000) <= 0) {
            b.clear();
            break;
          }
          auto n = read(fd, chunk, sizeof(chunk));
          if (n <= 0)
            break;
          b.insert(b.end(), chunk, chunk + n);
        }
        close(fd);
        if (!b.empty() && b.size() < 64 * side::MiB)
          f[i == 2 ? "text/plain" : types[i]] = std::move(b);
      }
      return true;
    };
    if (const char *bus = getenv("RIOX_VIRTUAL_BUS_ADDRESS"); bus && *bus)
      setenv("DBUS_SESSION_BUS_ADDRESS", bus, 1);
    else
      setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", 1);
    unsetenv("DISPLAY");
    unsetenv("WAYLAND_SOCKET");
    setenv("WAYLAND_DISPLAY", socket.c_str(), 1);
    setenv("XDG_SESSION_TYPE", "wayland", 1);
    setenv("QT_QPA_PLATFORM", "wayland", 1);
    setenv("GDK_BACKEND", "wayland", 1);
    loop = std::thread([this] {
      wl_display_run(display);
      if (exiting) {
        cleanup();
        std::_Exit(0);
      }
    });
    std::cout << "Virtual output " << width << "x" << height
              << " WAYLAND_DISPLAY=" << socket
              << (full ? " (window fusion + optional full output)"
                       : " (window fusion)")
              << std::endl;
  }
  ~VirtualDesktop() override {
    if (loop.joinable()) {
      invoke([this] { wl_display_terminate(display); });
      loop.join();
    }
    cleanup();
  }
  void cleanup() {
    stopFd = -1;
    if (shutdown)
      wl_event_source_remove(shutdown);
    if (stop >= 0)
      close(stop);
    if (display)
      wl_display_destroy_clients(display);
    if (wake)
      wl_event_source_remove(wake);
    if (fd >= 0)
      close(fd);
    if (server)
      rx_destroy(server);
    if (display)
      wl_display_destroy(display);
  }
  bool offersOutput() const override { return offer; }
  void selectOutput(bool full) override {
    invoke([&] { rx_select_output(server, offer && full); });
  }
  std::vector<Window> list() override {
    return invoke([this] {
      std::vector<Window> result;
      rx_windows(
          server,
          [](void *out, rx_window w) {
            static_cast<std::vector<Window> *>(out)->push_back(convert(w));
          },
          &result);
      return result;
    });
  }
  Image capture(const Window &w) override {
    if (!Image::bounds(w.width, w.height))
      return {};
    Image image{w.width, w.height, Bytes(size_t(w.width) * w.height * 4)};
    if (!invoke([&] {
          return current(w) &&
                 rx_render(server, w.id, image.bgra.data(), false);
        }))
      return {};
    return image;
  }
  Bytes icon(const Window &w) override {
    Bytes result(iconBytes);
    if (!invoke([&] {
          return current(w) && rx_render(server, w.id, result.data(), true);
        }))
      return desktopIcon(w.app);
    return result;
  }
  bool input(const Window &w, const Input &ev) override {
    return invoke([&] {
      if (!current(w))
        return false;
      switch (ev.action) {
      case Move:
      case Down:
      case Up:
      case Scroll:
        return rx_pointer(server, w.id, pixel(ev.x, w.width),
                          pixel(ev.y, w.height),
                          ev.action == Down ? ev.value
                          : ev.action == Up ? -ev.value
                                            : 0,
                          ev.action == Scroll ? ev.value : 0);
      case KeyDown:
      case KeyUp:
        return rx_key(server, w.id, ev.value, ev.action == KeyDown, 0);
      case Commit:
        return printable(ev.value) && rx_key(server, w.id, 0, false, ev.value);
      case Close:
        return rx_close(server, w.id);
      case Resize:
        return rx_resize(server, w.id, ev.x, ev.y);
      default:
        return false;
      }
    });
  }
  void reset() override {
    invoke([this] { rx_release(server); });
  }
};
} // namespace
extern "C" Desktop *riox_virtual_v1(const char *socket, int width, int height, bool full) {
  auto d = std::make_unique<VirtualDesktop>();
  d->start(socket, width, height, full);
  return d.release();
}
} // namespace riox
