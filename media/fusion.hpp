#pragma once
#include "core.hpp"
#include "sync.hpp"
#include <cstdint>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <atomic>
#include <utility>
namespace riox {
using Bytes = std::vector<uint8_t>;
using Id = uint64_t;
#ifdef __linux__
inline bool waylandDisplay() {
  auto display = std::getenv("WAYLAND_DISPLAY");
  return display && *display;
}
Bytes desktopIcon(const std::string &app);
#endif
enum Codec : uint32_t { Auto = 0, Lossless = 1, H264 = 2, Wave = 4 };
struct Image {
  uint32_t w = 0, h = 0;
  Bytes bgra;
  bool valid() const {
    return bounds(w, h) && bgra.size() == size_t(w) * h * 4;
  }
  static bool bounds(uint32_t w, uint32_t h) {
    return w && h && w <= 8192 && h <= 8192 && uint64_t(w) * h <= 16777216;
  }
};
struct Window {
  Id id = 0;
  std::string app, title;
  uint32_t width = 0, height = 0;
  std::string process;
#ifdef _WIN32
  std::string hostPath{}; // local-only, preserve existing host exclusions
#endif
};
enum Action : uint32_t {
  Move = 1,
  Down,
  Up,
  Scroll,
  KeyDown,
  KeyUp,
  Release,
  Resize,
  Close,
  Pause,
  Resume,
  Detach,
  Commit,
  PreviewInterval // seconds, zero restores interactive capture
};
struct Input {
  Id id;
  Action action;
  int32_t x = 0, y = 0, value = 0;
  uint32_t version = 0;
};
// Premultiplied BGRA, top row first. Never decode files from the peer.
constexpr int iconSide = artworkSide, iconBytes = iconSide * iconSide * 4;
using Icon = std::shared_ptr<const Bytes>;
inline bool printable(int32_t c) {
  return c >= 32 && c <= 0x10ffff && !(c >= 0x7f && c < 0xa0) &&
         !(c >= 0xd800 && c <= 0xdfff);
}
inline std::u16string utf16(int c) {
  if (!printable(c))
    return {};
  if (c <= 65535)
    return {char16_t(c)};
  c -= 65536;
  return {char16_t(0xd800 + (c >> 10)), char16_t(0xdc00 + (c & 1023))};
}
struct Desktop {
  virtual ~Desktop() = default;
  virtual std::vector<Window> list() = 0;
  virtual Image capture(const Window &) = 0;
  virtual bool input(const Window &, const Input &) = 0;
  virtual Bytes icon(const Window &) { return {}; }
  virtual void reset() = 0;
  virtual void discard(Id) {}
  virtual void viewerDisconnected() {}
  virtual bool offersOutput() const { return false; }
  virtual void selectOutput(bool) {}
  // 0 poll, 1 release, 2 request. Only opt-in, isolated desktops implement this.
  virtual unsigned privacy(unsigned, const std::string &) { return 0; }
  virtual bool canControl() const { return true; }
};
struct Options {
  Policy policy;
  std::set<std::string> titles, processes, excluded, viewers;
  uint64_t fileLimit = 1024ull << 20;
  std::string privacyLabel;
  bool readOnly = false, allowSystemAudio=true;
#ifdef __linux__
  bool rememberWindows = false;
  std::set<std::string> autoApps;
#endif
  Codec preference = Auto;
  bool allowed(const Window &) const;
};
std::unique_ptr<Desktop> desktop(const Options &);
void publish(Desktop &, const Options &);
struct Surface {
  Window window;
  uint32_t version = 0;
  Codec codec = Lossless;
  std::shared_ptr<const Image> pixels;
  Icon icon;
  bool control = false, text = false;
};
using Snapshot = std::map<Id, Surface>;
class Link : public std::enable_shared_from_this<Link> {
  std::mutex lock;
  Snapshot latest;
  std::vector<Input> events;
  std::string error;
  std::atomic<bool> stop{false};
  bool ctrl = false, skipV = false;
  Input paste{};
  uint64_t pasteCycle = 0, pasteId = 0, pasteStart = 0;
  void advancePaste();
  void loop();

public:
  std::atomic<unsigned> codecMask{Lossless | H264 | Wave}, intervalMs{20};
  std::atomic<unsigned> privacyReply{0}, privacyRequest{0};
  std::atomic<int64_t> privacySeen{0};
  static int64_t privacyClock() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
  }
  unsigned privacyStatus() const {
    auto state = privacyReply.load();
    return state == 2 && privacyClock() - privacySeen.load() > 2000 ? 3 : state;
  }
  std::atomic<bool> outputAvailable{false}, wantOutput{false};
  std::atomic<bool> receiveOnly{false}, retry{true};
  std::shared_ptr<Sync> sync = std::make_shared<Sync>();
  std::string peer;
  static std::shared_ptr<Link> connect(std::string);
  Snapshot read(std::string &);
  void send(Input);
  void disconnect() {
    stop = true;
    sync->enabled = false;
  }
};
inline int norm(double x, double size) {
  return size > 0 ? int(std::max(0., std::min(65535., x * 65536 / size))) : 0;
}
inline int pixel(int x, int size) { return int(int64_t(x) * size / 65536); }
} // namespace riox
