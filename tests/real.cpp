// End-to-end probe for an isolated browser profile or xterm. Only the window
// bearing the current run's label can be enumerated, captured or controlled.
#include "side.hpp"
#include "views.hpp"
#include <fstream>
#include <iostream>
#include <algorithm>
#if defined(__APPLE__)
#import <AppKit/AppKit.h>
static NSString *str(const std::string &s) { return @(s.c_str()); }
static NSImage *badge(NSString *) { return nil; }
#include "../apps/mac_view.hpp"
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#else
#include "../apps/linux_view.hpp"
#endif
using namespace riox;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
static const std::string marker = "RioxLab-";
static const std::string payload = std::string(2250000, 'R') + "end";
struct Isolated : Desktop {
  std::unique_ptr<Desktop> d;
  std::string name;
  Id only = 0;
  std::vector<Window> list() override {
    for (auto &w : d->list())
      if (w.title.find(name) != std::string::npos && (!only || only == w.id)) {
        if (!only)
          std::cout << "source " << w.process << " " << w.title << std::endl;
        only = w.id;
        return {w};
      }
    return {};
  }
  void reset() override { d->reset(); }
  bool input(const Window &w, const Input &i) override {
    return d->input(w, i);
  }
  Image capture(const Window &w) override { return d->capture(w); }
  void discard(Id i) override { d->discard(i); }
};
static int serveWindow(const std::string &peer, const std::string &name,
                       const fs::path &dir) {
  Options opts;
  opts.policy.trusted.insert(peer);
  opts.preference = H264;
  opts.allowSystemAudio = false;
  if (getenv("RIOX_TEST_DENY"))
    opts.fileLimit = side::MiB;
  Isolated target;
  target.name = name;
  target.d = desktop(opts);
  opts.readOnly = !target.d->canControl();
  fs::create_directories(dir / name);
  auto path = fs::canonical(dir / name);
  std::ofstream(path / "sample.bin", std::ios::binary) << payload;
  // Inject one source-side copy without opening the user's clipboard.
  side::useClipboard({[path, n = 0](side::Clip &clip) mutable {
                        if (++n != 6)
                          return false;
                        std::cerr << "COPY" << std::endl;
                        clip.paths = {path};
                        return true;
                      },
                      [](auto &) { return false; }});
  std::cout << "real server ready control=" << !opts.readOnly << std::endl;
  publish(target, opts);
  return 0;
}
#ifdef _WIN32
struct WView : View {
  HWND hwnd = CreateWindowExW(
      0, L"STATIC", L"Riox test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 720,
      480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  ~WView() { DestroyWindow(hwnd); }
  void update(bool, bool) override {
    if (!s.pixels)
      return;
    auto &v = *s.pixels;
    BITMAPINFO bi{};
    bi.bmiHeader = {
        sizeof(BITMAPINFOHEADER), LONG(v.w), -LONG(v.h), 1, 32, BI_RGB};
    auto dc = GetDC(hwnd);
    auto n = StretchDIBits(dc, 0, 0, 700, 430, 0, 0, v.w, v.h, v.bgra.data(),
                           &bi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
    if (!n || n == GDI_ERROR)
      throw std::runtime_error("paint");
  }
};
#endif
static fs::path pasted() {
#ifdef __APPLE__
  auto p = [NSPasteboard pasteboardWithName:@(getenv("RIOX_TEST_PASTEBOARD"))];
  NSURL *url = [[p readObjectsForClasses:@[ NSURL.class ]
                                 options:@{
                                   NSPasteboardURLReadingFileURLsOnlyKey : @YES
                                 }] firstObject];
  return url ? fs::path(url.fileSystemRepresentation) : fs::path();
#elif defined(_WIN32)
  if (!OpenClipboard(nullptr))
    return {};
  wchar_t path[32768] = {};
  auto h = (HDROP)GetClipboardData(CF_HDROP);
  if (h)
    DragQueryFileW(h, 0, path, 32768);
  CloseClipboard();
  return path;
#else
  auto data = QApplication::clipboard()->mimeData();
  if (data && data->hasUrls() && !data->urls().empty())
    return data->urls().front().toLocalFile().toStdString();
  return {};
#endif
}
static int receive(const std::string &peer, const std::string &name,
                   const fs::path &dir) {
#ifdef __APPLE__
  setenv("RIOX_TEST_PASTEBOARD", ("org.cirnobox.test." + name).c_str(), 1);
  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
  [NSApp finishLaunching];
  auto create = []() { return std::make_unique<MacView>(); };
#elif defined(_WIN32)
  auto station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
  if (!station || !SetProcessWindowStation(station))
    return 10;
  auto desktop =
      CreateDesktopW(L"Test", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
  if (!desktop || !SetThreadDesktop(desktop) ||
      GetProcessWindowStation() != station)
    return 11;
  auto create = []() { return std::make_unique<WView>(); };
#else
  if (!getenv("RIOX_TEST_XVFB"))
    return 12;
  int argc = 1;
  char title[] = "Riox";
  char *args[] = {title, nullptr};
  QApplication qt(argc, args);
  auto create = []() { return std::make_unique<QtView>(QIcon()); };
#endif
  Group group(peer, "Riox test");
  auto cfg = group.link->sync;
  cfg->volume = 0;
  cfg->muteSource = false;
  cfg->focus(true);
  bool rendered = false, reacted = false, file = false, first = true;
  auto deadline = side::Clock::now() + 28s;
  auto next = side::Clock::now();
  int attempts = 0;
  Bytes baseline;
  while (side::Clock::now() < deadline) {
#ifdef __APPLE__
    @autoreleasepool {
      [NSRunLoop.currentRunLoop
          runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    }
#elif defined(_WIN32)
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
#else
    qt.processEvents();
#endif
    group.tick(create);
    for (auto &[id, v] : group.views) {
      if (!v->s.pixels)
        continue;
      auto &im = *v->s.pixels;
      auto &w = v->s.window;
      if (w.title.find(name) == std::string::npos)
        return 4;
      if (!rendered) {
        auto mm = std::minmax_element(im.bgra.begin(), im.bgra.end());
        if (*mm.second - *mm.first < 35)
          continue;
        baseline = im.bgra;
        rendered = true;
        next = side::Clock::now() + 400ms;
        std::cout << "RENDER " << w.app << " " << w.title << " " << im.w << "x"
                  << im.h << " control=" << v->s.control << std::endl;
      }
      if (w.title.find("accepted") != std::string::npos &&
          baseline != im.bgra && !reacted) {
        reacted = true;
        std::cout << "INPUT OK " << w.title << std::endl;
      }
      if (!reacted && side::Clock::now() > next && attempts++ < 4) {
        auto p = (im.h / 2 * im.w + im.w / 2) * 4;
        std::cout << "INPUT " << w.title << " BGR " << int(im.bgra[p]) << " "
                  << int(im.bgra[p + 1]) << " " << int(im.bgra[p + 2])
                  << std::endl;
        v->emitEvent(Down, 31000, 34000, 1);
        v->emitEvent(Up, 31000, 34000, 1);
        v->emitEvent(KeyDown, 0, 0, 75);
        v->emitEvent(KeyUp, 0, 0, 75);
        next = side::Clock::now() + 2s;
      }
    }
    if (getenv("RIOX_TEST_DENY") && reacted) {
      std::lock_guard guard(cfg->mutex);
      if (cfg->status == "发送方已拒绝" && !cfg->pending && !cfg->applied &&
          pasted().empty()) {
        std::cout << "DENIED OK" << std::endl;
        return 0;
      }
    }
    if (cfg->progress == 100 && !file) {
      auto source = pasted();
      if (source.filename() == name) {
        auto dest = dir / "pasted" / name;
        fs::create_directories(dest.parent_path());
        fs::copy(source, dest, fs::copy_options::recursive);
        std::ifstream in(dest / "sample.bin", std::ios::binary);
        file = std::string(std::istreambuf_iterator<char>(in), {}) == payload;
        if (!file)
          return 5;
        std::cout << "PASTE OK 2250003 bytes" << std::endl;
      }
    }
    if (rendered && reacted && file) {
      if (first) {
        first = false;
        deadline = std::min(deadline, side::Clock::now() + 6s);
      }
      if (cfg->peak > 0)
        break;
    }
    std::this_thread::sleep_for(25ms);
  }
  std::cout << "SUMMARY render=" << rendered << " input=" << reacted
            << " file=" << file << " audio=" << cfg->scope
            << " peak=" << cfg->peak << " " << " sync=" << cfg->available
            << " focus=" << cfg->focused << " pending=" << cfg->pending
            << " progress=" << cfg->progress << " applied=" << cfg->applied
            << " " << group.lastError << std::endl;
  group.link->disconnect();
  std::this_thread::sleep_for(200ms);
  return rendered && reacted && file ? 0 : 6;
}
int main(int argc, char **argv) try {
  if (argc != 5 || std::string(argv[3]).find(marker) != 0 ||
      std::string(argv[3]).find_first_not_of("RioxLab-0123456789abcdef") !=
          std::string::npos)
    return 2;
  return std::string(argv[1]) == "host" ? serveWindow(argv[2], argv[3], argv[4])
                                        : receive(argv[2], argv[3], argv[4]);
} catch (std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
