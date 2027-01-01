#pragma once
#include "codecs.hpp"
#include "srvx.h"
#include <chrono>
#include <filesystem>
#include <array>
#include <thread>
#include <deque>
namespace riox::side {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr uint64_t MiB = 1 << 20;
using Formats = std::map<std::string, Bytes>;
struct Clip {
  Formats formats;
  std::vector<fs::path> paths;
  uint64_t serial = 0;
  std::string destination; // Explicit share-sheet offers are scoped to one peer.
};
// Set once before starting sessions when embedding in an isolated desktop.
struct ClipboardBackend {
  std::function<bool(Clip &)> read;
  std::function<bool(const Clip &)> write;
};
void useClipboard(ClipboardBackend);
bool nativeRead(Clip &);
bool nativeWrite(const Clip &);
bool confirm(const std::string &title, const std::string &message,
             bool remember = false);
void encodeFormats(Writer &, const Formats &);
Formats decodeFormats(Reader &);
struct Transfer;
struct Session {
  std::shared_ptr<Sync> settings;
  std::string peer;
  bool host;
  std::atomic<bool> live{true}, active{false};
  std::atomic<bool> remoteClip{false}, draining{false};
  std::mutex files;
  std::shared_ptr<Transfer> incoming, outgoing;
  bool ok() const { return live && active && settings->enabled; }
  bool clip() const {
    return ok() && settings->clipboard &&
           (host ? remoteClip.load() : (Sync::global || settings->focused));
  }
  bool transfer() const {
    return clip() || (ok() && settings->clipboard &&
                      (host ? draining.load() : settings->pending.load() != 0));
  }
};
struct Pipe {
  srvx_channel *c;
  Session &s;
  void send(const Writer &);
  Bytes recv(size_t max = MiB);
};
struct Channels {
  std::shared_ptr<Session> state;
  ~Channels() { stop(); }
  void stop();
  void update(bool host, const std::string &, std::shared_ptr<Sync>, bool,
              const std::map<uint32_t, std::string> &);
};
void clipboardLoop(Pipe &);
void transferLoop(Pipe &);
void audioLoop(Pipe &);
inline void demand(bool b) {
  if (!b)
    throw std::runtime_error("invalid Riox sync data");
}
inline uint64_t micros() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             Clock::now().time_since_epoch())
      .count();
}
using Samples = std::array<int16_t, 1920>;
struct Capture {
  std::mutex mutex;
  std::deque<int16_t> samples;
  void push(const int16_t *, size_t);
  bool read(Samples &);
  virtual ~Capture() = default;
};
struct Player {
  virtual void write(const Samples &) = 0;
  virtual ~Player() = default;
};
std::unique_ptr<Player> player();
std::unique_ptr<Capture> capture(uint32_t pid, bool mute);
struct SoundCodec {
  void *enc = nullptr, *dec = nullptr;
  ~SoundCodec();
  Bytes encode(const Samples &, int);
  Samples decode(const Bytes &, int);
};
} // namespace riox::side
