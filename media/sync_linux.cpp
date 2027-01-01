#include "audio_routes.hpp"
#include <fstream>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>
#include <gio/gio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <spawn.h>
#include <unistd.h>
#include <poll.h>
#include <algorithm>
extern char **environ;
namespace riox::side {
std::function<bool(Formats &)> readSeat;
std::function<bool(const Formats &)> writeSeat;
static std::string helper() {
  return (fs::read_symlink("/proc/self/exe").parent_path() / "riox-clipboard")
      .string();
}
bool confirm(const std::string &t, const std::string &m, bool remember) {
  if (getenv("RIOX_HEADLESS"))
    return false;
  auto path = helper();
  char *args[] = {path.data(), (char *)(remember ? "remember" : "ask"),
                  (char *)t.c_str(), (char *)m.c_str(), nullptr};
  pid_t pid;
  int status = 0;
  return !posix_spawn(&pid, path.c_str(), nullptr, nullptr, args, environ) &&
         waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
         WEXITSTATUS(status) == 0;
}
static bool io(int fd, void *data, size_t n, bool sendData) {
  auto p = (char *)data;
  while (n) {
    pollfd event{fd, short(sendData ? POLLOUT : POLLIN), 0};
    if (poll(&event, 1, 1500) <= 0)
      return false;
    auto count = sendData ? send(fd, p, n, MSG_NOSIGNAL | MSG_DONTWAIT)
                          : recv(fd, p, n, MSG_DONTWAIT);
    if (count <= 0)
      return false;
    n -= count;
    p += count;
  }
  return true;
}
static bool desktop(Formats &formats, bool write) {
  static int fd = -1;
  static pid_t child = -1;
  static auto retry = Clock::time_point{};
  if (getenv("RIOX_HEADLESS"))
    return false;
  if (fd < 0) {
    if (Clock::now() < retry)
      return false;
    retry = Clock::now() + 3s;
    auto path = helper();
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair))
      return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
    char *args[] = {path.data(), nullptr};
    int err =
        posix_spawn(&child, path.c_str(), &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pair[1]);
    if (err) {
      close(pair[0]);
      return false;
    }
    fd = pair[0];
  }
  Writer w;
  if (write) {
    w.put(formats.size());
    for (auto &[k, b] : formats) {
      w.text(k);
      w.put(b.size());
      w.data.insert(w.data.end(), b.begin(), b.end());
    }
  }
  uint32_t n = w.data.size();
  Bytes b;
  if (!io(fd, &n, 4, true) || !io(fd, w.data.data(), n, true) ||
      !io(fd, &n, 4, false) || n > 64 * MiB ||
      (b.resize(n), !io(fd, b.data(), n, false))) {
    close(fd);
    fd = -1;
    std::thread([pid = child] { waitpid(pid, nullptr, 0); }).detach();
    return false;
  }
  if (!n)
    return false;
  if (write)
    return true;
  Reader r{b};
  auto count = r.get();
  while (count--) {
    auto key = r.text();
    auto len = r.get();
    demand(len <= r.left());
    formats[key] = Bytes(b.begin() + r.pos, b.begin() + r.pos + len);
    r.pos += len;
  }
  return true;
}
static Formats convert(const Clip &c) {
  if (c.paths.empty())
    return c.formats;
  std::string uris;
  for (auto &p : c.paths) {
    auto s = g_filename_to_uri(p.c_str(), nullptr, nullptr);
    if (s) {
      uris += s;
      uris += "\r\n";
      g_free(s);
    }
  }
  return {{"text/uri-list", Bytes(uris.begin(), uris.end())}};
}
bool nativeRead(Clip &c) {
  Formats f;
  if (readSeat && readSeat(f)) {
    if (!f.empty())
      desktop(f, true);
  } else if (desktop(f, false)) {
    if (writeSeat && !f.empty())
      writeSeat(f);
  } else
    return false;
  if (f.count("text/uri-list")) {
    auto &v = f["text/uri-list"];
    v.push_back(0);
    auto uris = g_uri_list_extract_uris((char *)v.data());
    for (auto u = uris; u && *u; u++) {
      char *host = nullptr;
      auto path = g_filename_from_uri(*u, &host, nullptr);
      if (!host && path)
        c.paths.emplace_back(path);
      g_free(path);
      g_free(host);
    }
    g_strfreev(uris);
  } else
    c.formats = std::move(f);
  return true;
}
bool nativeWrite(const Clip &c) {
  auto f = convert(c);
  bool seat = writeSeat && writeSeat(f);
  return desktop(f, true) || seat;
}
static pa_sample_spec spec{PA_SAMPLE_S16LE, 48000, 2};
struct Speaker : Player {
  pa_simple *out = nullptr;
  Speaker() {
    pa_buffer_attr attr{uint32_t(-1), 11520, uint32_t(-1), uint32_t(-1),
                        uint32_t(-1)};
    out = pa_simple_new(nullptr, "Riox", PA_STREAM_PLAYBACK, nullptr,
                        "Remote audio", &spec, nullptr, &attr, nullptr);
  }
  ~Speaker() {
    if (out)
      pa_simple_free(out);
  }
  void write(const Samples &v) override {
    if (out && pa_simple_write(out, v.data(), sizeof(v), nullptr))
      throw std::runtime_error("audio output");
  }
};
std::unique_ptr<Player> player() { return std::make_unique<Speaker>(); }
struct Loop : Capture {
  pa_mainloop *loop = pa_mainloop_new();
  pa_context *ctx = nullptr;
  pa_stream *stream = nullptr;
  uint32_t pid = 0, index = PA_INVALID_INDEX, sink = PA_INVALID_INDEX,
           module = PA_INVALID_INDEX;
  std::string monitor;
  bool isolated = false;
  std::atomic<bool> stop{false};
  std::thread thread;
  template <class F> bool until(F f) {
    auto end = Clock::now() + 1s;
    while (!f()) {
      if (pa_mainloop_iterate(loop, 0, nullptr) < 0 || Clock::now() > end ||
          !PA_CONTEXT_IS_GOOD(pa_context_get_state(ctx)))
        return false;
      std::this_thread::sleep_for(1ms);
    }
    return true;
  }
  bool wait(pa_operation *op) {
    if (!op)
      return false;
    bool ok = until(
        [&] { return pa_operation_get_state(op) != PA_OPERATION_RUNNING; });
    if (!ok)
      pa_operation_cancel(op);
    pa_operation_unref(op);
    return ok;
  }
  bool connectAudio() {
    if (!loop)
      return false;
    ctx = pa_context_new(pa_mainloop_get_api(loop), "Riox audio");
    if (!ctx ||
        pa_context_connect(ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0 ||
        !until([&] { return pa_context_get_state(ctx) == PA_CONTEXT_READY; }))
      return false;
    return true;
  }
  bool start(uint32_t id, bool mute, uint32_t wanted = PA_INVALID_INDEX) {
    pid = id;
    if (!connectAudio())
      return false;
    if (pid) {
      index = wanted;
      wait(pa_context_get_sink_input_info_list(
          ctx,
          [](pa_context *, const pa_sink_input_info *i, int, void *u) {
            auto self = (Loop *)u;
            if (!i)
              return;
            auto s =
                pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_PROCESS_ID);
            if (!i->corked &&
                (self->index == PA_INVALID_INDEX || i->index == self->index) &&
                s && strtoul(s, nullptr, 10) == self->pid) {
              self->index = i->index;
              self->sink = i->sink;
            }
          },
          this));
      if (sink == PA_INVALID_INDEX)
        return false;
      if (mute) {
        auto name = "riox_" + std::to_string(getpid()) + "_" +
                    std::to_string(pid) + "_" + std::to_string(index);
        auto args = "sink_name=" + name + " rate=48000 channels=2";
        wait(pa_context_load_module(
            ctx, "module-null-sink", args.c_str(),
            [](pa_context *, uint32_t mod, void *u) {
              ((Loop *)u)->module = mod;
            },
            this));
        if (module != PA_INVALID_INDEX) {
          bool moved = false;
          wait(pa_context_move_sink_input_by_name(
              ctx, index, name.c_str(),
              [](pa_context *, int ok, void *u) { *(bool *)u = ok; }, &moved));
          isolated = moved;
          if (moved)
            monitor = name + ".monitor";
        }
      }
      if (monitor.empty())
        wait(pa_context_get_sink_info_by_index(
            ctx, sink,
            [](pa_context *, const pa_sink_info *i, int, void *u) {
              if (i && i->monitor_source_name)
                ((Loop *)u)->monitor = i->monitor_source_name;
            },
            this));
    } else
      monitor = "@DEFAULT_MONITOR@";
    if (monitor.empty())
      return false;
    stream = pa_stream_new(ctx, "Riox window", &spec, nullptr);
    if (!stream)
      return false;
    if (pid && !isolated && pa_stream_set_monitor_stream(stream, index) < 0)
      return false;
    pa_stream_set_read_callback(
        stream,
        [](pa_stream *stream, size_t, void *u) {
          const void *p;
          size_t n;
          if (pa_stream_peek(stream, &p, &n) < 0 || !n)
            return;
          if (p)
            ((Loop *)u)->push((const int16_t *)p, n / 2);
          pa_stream_drop(stream);
        },
        this);
    pa_buffer_attr attr{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1),
                        3840};
    if (pa_stream_connect_record(stream, monitor.c_str(), &attr,
                                 PA_STREAM_ADJUST_LATENCY) < 0 ||
        !until([&] { return pa_stream_get_state(stream) == PA_STREAM_READY; }))
      return false;
    thread = std::thread([this] {
      while (!stop) {
        if (pa_mainloop_iterate(loop, 0, nullptr) < 0)
          break;
        std::this_thread::sleep_for(3ms);
      }
    });
    return true;
  }
  ~Loop() {
    stop = true;
    if (thread.joinable())
      thread.join();
    if (stream) {
      pa_stream_disconnect(stream);
      pa_stream_unref(stream);
    }
    if (ctx) {
      if (module != PA_INVALID_INDEX) {
        if (isolated)
          wait(pa_context_move_sink_input_by_index(ctx, index, sink, nullptr,
                                                   nullptr));
        wait(pa_context_unload_module(ctx, module, nullptr, nullptr));
      }
      pa_context_disconnect(ctx);
      pa_context_unref(ctx);
    }
    if (loop)
      pa_mainloop_free(loop);
  }
};
Outputs activeOutputs(const AudioApps &apps) {
  Loop query;
  if (!query.connectAudio())
    return {};
  struct Query {
    const AudioApps &apps;
    Outputs result;
  } q{apps, {}};
  if (!query.wait(pa_context_get_sink_input_info_list(
          query.ctx,
          [](pa_context *, const pa_sink_input_info *i, int, void *data) {
            if (!i || i->corked || i->mute)
              return;
            auto &q = *static_cast<Query *>(data);
            auto s =
                pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_PROCESS_ID);
            if (!s)
              return;
            auto pid = strtoul(s, nullptr, 10);
            if (pid <= 1 || pid > INT32_MAX || pid == uint32_t(getpid()))
              return;
            auto owner = audioOwner(pid, q.apps, [](uint32_t p) -> uint32_t {
              std::ifstream f("/proc/" + std::to_string(p) + "/stat");
              std::string line;
              if (!std::getline(f, line))
                return 0;
              auto pos = line.rfind(')');
              if (pos == std::string::npos || pos + 4 >= line.size())
                return 0;
              return strtoul(line.c_str() + pos + 4, nullptr, 10);
            });
            if (owner)
              q.result[{uint32_t(pid), i->index}] = owner;
          },
          &q)))
    return {};
  return q.result;
}
std::unique_ptr<Capture> openAudio(AudioSource key, bool mute) {
  auto loop = std::make_unique<Loop>();
  if (loop->start(key.first, mute, key.second))
    return loop;
  return {};
}
std::unique_ptr<Capture> capture(uint32_t pid, bool mute) {
  auto p = std::make_unique<Loop>();
  if (p->start(pid, mute))
    return p;
  return {};
}
} // namespace riox::side
