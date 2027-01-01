#include "fusion.hpp"
#include <chrono>
#include <thread>
#include <iostream>
using namespace riox;
using namespace std::chrono_literals;
int main(int argc, char **argv) try {
  if (argc < 2)
    return 2;
  auto link = Link::connect(argv[1]);
  if (argc > 2 && std::string(argv[2]) == "xblocked") {
    std::string error;
    bool requested = false;
    int empty = 0;
    auto until = std::chrono::steady_clock::now() + 8s;
    while (std::chrono::steady_clock::now() < until) {
      auto snap = link->read(error);
      for (auto &[id, s] : snap) {
        if (s.window.title == "LoopSentinel" || s.window.title == "X11 虚拟屏")
          throw std::runtime_error("unfiltered X11 output");
        if (s.window.title == "RioxTest" && s.pixels && link->outputAvailable) {
          link->wantOutput = true;
          requested = true;
        }
      }
      if (requested && snap.empty() && error.empty() && link->outputAvailable && ++empty == 10) {
        link->disconnect();
        std::cout << "X11 full output suspended while mirror visible" << std::endl;
        return 0;
      }
      std::this_thread::sleep_for(50ms);
    }
    throw std::runtime_error("X11 exclusion test timed out " + error);
  }
  bool xfull = argc > 2 && std::string(argv[2]) == "xfull";
  if (xfull || (argc > 2 && std::string(argv[2]) == "full")) {
    auto until = std::chrono::steady_clock::now() + 14s;
    std::string error;
    int stage = 0;
    Id target = 0;
    while (std::chrono::steady_clock::now() < until) {
      auto snapshot = link->read(error);
      for (auto &[id, s] : snapshot)
        if (s.window.title == "LoopSentinel")
          throw std::runtime_error("fused window re-published");
      if (!stage && link->outputAvailable && snapshot.size() >= (xfull ? 1 : 2)) {
        for (auto &[id, s] : snapshot)
          if (s.window.title == "RioxTest" && s.pixels)
            target = id;
        if (target) {
          link->wantOutput = true;
          stage = 1;
        }
      } else if (stage == 1 && snapshot.size() == 1) {
        auto &s = snapshot.begin()->second;
        if (s.pixels && s.window.width == 1600 && s.window.height == 900 &&
            s.window.title == (xfull ? "X11 虚拟屏" : "Riox Virtual Display")) {
          auto x = norm(xfull ? 800 : 200, 1600), y = norm(xfull ? 450 : 180, 900);
          auto off = (xfull ? 450 * 1600 + 800 : 180 * 1600 + 200) * 4;
          if (!s.pixels->bgra[off] && !s.pixels->bgra[off + 1] &&
              !s.pixels->bgra[off + 2])
            throw std::runtime_error("blank virtual screen");
          // Only the oversized synthetic mirror covers this point.
          auto blocked = (600 * 1600 + 900) * 4;
          if (!xfull && (s.pixels->bgra[blocked] || s.pixels->bgra[blocked + 1] ||
              s.pixels->bgra[blocked + 2]))
            throw std::runtime_error("mirror leaked into full virtual output");
          link->send({s.window.id, Down, x, y, 1, s.version});
          link->send({s.window.id, Up, x, y, 1, s.version});
          std::this_thread::sleep_for(450ms);
          link->send({s.window.id, Detach});
          stage = 2;
        }
      } else if (stage == 2 && snapshot.count(target) &&
                 snapshot.at(target).window.title == "RioxTest click") {
        std::cout << "fusion -> 1600x900 virtual display + click -> fusion OK"
                  << std::endl;
        link->disconnect();
        return 0;
      }
      std::this_thread::sleep_for(40ms);
    }
    throw std::runtime_error("output timeout at stage " +
                             std::to_string(stage) + ": " + error);
  }
  auto wait = [&](auto match) {
    auto until = std::chrono::steady_clock::now() + 12s;
    std::string error;
    while (std::chrono::steady_clock::now() < until) {
      auto snap = link->read(error);
      for (auto &[id, s] : snap)
        if (s.window.title == "RioxHidden" || s.window.title == "LoopSentinel")
          throw std::runtime_error("blacklist leaked");
      for (auto &[id, s] : snap)
        if (s.pixels && s.window.title.find("RioxTest") == 0 && match(s))
          return s;
      std::this_thread::sleep_for(30ms);
    }
    throw std::runtime_error("timed out waiting for test window: " + error);
  };
  auto s = wait([](const Surface &) { return true; });
  auto id = s.window.id;
  std::cout << "frame " << s.window.width << "x" << s.window.height
            << " codec=" << s.codec << " control=" << s.control << std::endl;
  auto action = [&](Action a, int x = 0, int y = 0, int v = 0) {
    link->send({id, a, x, y, v, s.version});
  };
  if (argc > 2 && std::string(argv[2]) == "audio") {
    auto cfg = link->sync;
    cfg->clipboard = false;
    cfg->muteSource = false;
    cfg->volume = 0;
    cfg->enabled = true;
    for (int mode = 1; mode <= 3; mode++) {
      cfg->codec = mode;
      cfg->peak = 0;
      for (int i = 0; i < 200 && (cfg->scope != 1 || cfg->playing != mode ||
                                  cfg->peak < 500);
           i++)
        std::this_thread::sleep_for(40ms);
      if (cfg->scope != 1 || cfg->playing != mode || cfg->peak < 500)
        throw std::runtime_error("audio transfer failed");
      std::cout << "application audio " << mode << " OK peak=" << cfg->peak
                << std::endl;
    }
    link->disconnect();
    std::this_thread::sleep_for(200ms);
    return 0;
  }
  if (argc > 2 && std::string(argv[2]) == "observe") {
    link->disconnect();
    return 0;
  }
  if (argc > 2 && std::string(argv[2]) == "readonly") {
    if (s.control)
      throw std::runtime_error("unexpected control");
    action(Down, 30000, 30000, 1);
    action(Up, 30000, 30000, 1);
    for (int c : std::u32string(U"中文🙂"))
      action(Commit, 0, 0, c);
    action(Resize, 540, 320);
    action(Close);
    std::this_thread::sleep_for(500ms);
    std::string error;
    auto snap = link->read(error);
    if (!snap.count(id) || snap.at(id).version != s.version ||
        snap.at(id).window.title != "RioxTest")
      throw std::runtime_error("view-only changed source");
    action(Detach);
    std::this_thread::sleep_for(500ms);
    if (link->read(error).count(id) || !error.empty())
      throw std::runtime_error("detach failed");
    link->disconnect();
    std::cout << "readonly + detach OK" << std::endl;
    return 0;
  }
  if (!s.control)
    throw std::runtime_error("control disabled");
  action(Down, 30000, 30000, 1);
  action(Up, 30000, 30000, 1);
  s = wait([](auto &s) { return s.window.title == "RioxTest click"; });
  std::cout << "click confirmed" << std::endl;
  action(KeyDown, 0, 0, 119);
  action(KeyUp, 0, 0, 119);
  s = wait([](auto &s) { return s.window.title == "RioxTest key"; });
  std::cout << "key confirmed" << std::endl;
  if (!s.icon || s.icon->size() != iconBytes || !s.text)
    throw std::runtime_error("missing app icon or text input");
  std::cout << "app icon OK" << std::endl;
  for (int c : std::u32string(U"中文🙂"))
    action(Commit, 0, 0, c);
  s = wait([](auto &s) { return s.window.title == "RioxTest unicode"; });
  std::cout << "Unicode commit OK" << std::endl;
  auto old = s.version;
  action(Resize, 540, 320);
  s = wait([&](auto &s) {
    return s.version != old && s.window.width == 540 && s.window.height == 320;
  });
  std::cout << "pointer + key + resize OK" << std::endl;
  link->send({id, Close, 0, 0, 0, old});
  std::this_thread::sleep_for(300ms);
  std::string err;
  if (!link->read(err).count(id))
    throw std::runtime_error("accepted stale close");
  action(Close);
  for (int i = 0; i < 100; i++) {
    std::this_thread::sleep_for(50ms);
    auto snap = link->read(err);
    if (!snap.count(id) && err.empty()) {
      std::cout << "close OK" << std::endl;
      link->disconnect();
      return 0;
    }
  }
  throw std::runtime_error("close failed");
} catch (const std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
