#include "stream.hpp"
#include "side.hpp"
#include <iostream>
namespace riox {
srvx_client *openMediaClient();
std::atomic<bool> Sync::global{false};
std::atomic<unsigned> Sync::historyCount{20}, Sync::historyMiB{64};
void Sync::focus(bool b) { focused = b; }
namespace side {
void Pipe::send(const Writer &w) {
  demand(w.data.size() <= 8 * MiB && s.ok());
  stream::send(c, w.data);
}
Bytes Pipe::recv(size_t max) {
  demand(s.ok());
  auto data = stream::receive(c, max);
  demand(s.ok());
  return data;
}
static void worker(std::shared_ptr<Session> s, const char *type,
                   void (*run)(Pipe &)) {
  while (s->live) {
    if (!s->ok()) {
      std::this_thread::sleep_for(100ms);
      continue;
    }
    try {
      std::unique_ptr<srvx_client, decltype(&srvx_client_close)> client(
          openMediaClient(), srvx_client_close);
      uint32_t num = 1;
      if (s->host) {
        demand(!srvx_service_register(client.get(), type, "desktop", 1, &num));
        demand(
            !srvx_service_allow(client.get(), type, num, s->peer.c_str(), 1));
      }
      while (s->ok()) {
        srvx_channel *raw = nullptr;
        if (s->host) {
          if (srvx_channel_accept(client.get(), type, num, 350, &raw)) {
            if (std::string(srvx_error_code()) == "TIMEOUT")
              continue;
            throw std::runtime_error("accept");
          }
        } else
          demand(!srvx_channel_open(client.get(), s->peer.c_str(), type, 1,
                                    "stream", &raw));
        std::unique_ptr<srvx_channel, decltype(&srvx_channel_close)> ch(
            raw, srvx_channel_close);
        if (s->ok() && s->peer == srvx_channel_peer(raw)) {
          Pipe pipe{raw, *s};
          run(pipe);
        }
      }
    } catch (const std::exception &e) {
      if (s->live) {
        if (run == audioLoop) {
          s->settings->playing = 0;
          s->settings->scope = 0;
        }
        if (run == clipboardLoop)
          s->remoteClip = false;
        if (getenv("RIOX_TEST_SYNC"))
          std::cerr << type << " " << e.what() << " " << srvx_error_code()
                    << std::endl;
        std::this_thread::sleep_for(450ms);
      }
    }
  }
}
void Channels::stop() {
  if (state) {
    state->live = false;
    auto &prefs = *state->settings;
    prefs.available = false;
    prefs.scope = 0;
    prefs.playing = 0;
    prefs.pending = 0;
    prefs.progress = -1;
    prefs.fetch = false;
    prefs.remoteFetch = false;
    prefs.offered = 0;
    prefs.ack = 0;
    prefs.videoOffset = 0;
    state.reset();
  }
}
void Channels::update(bool host, const std::string &peer,
                      std::shared_ptr<Sync> prefs, bool on,
                      const std::map<uint32_t, std::string> &apps) {
  if (!on) {
    stop();
    return;
  }
  {
    std::lock_guard g(prefs->mutex);
    prefs->apps = apps;
  }
  if (!state) {
    state = std::make_shared<Session>();
    state->host = host;
    state->peer = peer;
    state->settings = prefs;
    state->active = true;
    prefs->available = true;
    std::thread(worker, state, "riox.clipboard.v2", clipboardLoop).detach();
    std::thread(worker, state, "riox.file.v2", transferLoop).detach();
    std::thread(worker, state, "riox.audio.v2", audioLoop).detach();
  }
}
} // namespace side
} // namespace riox
