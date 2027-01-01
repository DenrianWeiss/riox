#include "views.hpp"
struct PreviewView final : riox::View {
  int updates = 0;
  bool hidden = false;
  void update(bool, bool) override { ++updates; hidden = false; }
  void hideRemote() override { hidden = true; }
};
#include <chrono>
#include <iostream>
#include <thread>
using namespace riox;
using namespace std::chrono_literals;
struct TestDesktop : Desktop {
  uint8_t tick = 0;
  std::vector<Window> list() override {
    return {{1, "editor", "RioxTest", 160, 90}};
  }
  Image capture(const Window &) override {
    return {160, 90, Bytes(160 * 90 * 4, ++tick)};
  }
  bool input(const Window &, const Input &) override { return false; }
  void reset() override {}
};
int main(int argc, char **argv) {
  if (argc != 3)
    return 2;
  if (std::string(argv[1]) == "source") {
    TestDesktop d;
    Options o;
    o.viewers.insert(argv[2]);
    o.policy.trusted = o.viewers;
    o.preference = Lossless;
    publish(d, o);
    return 1;
  }
  if (std::string(argv[1]) == "reconnect") {
    Group group(argv[2], "Preview");
    bool waiting = false, lost = false;
    for (int i = 0; i < 600; ++i) {
      group.tick([] { return std::make_unique<PreviewView>(); });
      if (waiting && !group.lastError.empty() && group.views.empty() && !lost) {
        lost = true;
        std::cout << "offline" << std::endl;
      }
      if (group.views.count(1) && group.views.at(1)->s.pixels) {
        auto &view = static_cast<PreviewView &>(*group.views.at(1));
        if (!waiting) {
          view.emitEvent(Detach);
          waiting = true;
          std::cout << "ready" << std::endl;
        } else if (lost) {
          if (!group.hasSeparated() || view.updates) return 13;
          group.restoreAll();
          if (group.hasSeparated() || view.updates != 1) return 14;
          std::cout << "Reconnected and restored separated window" << std::endl;
          return 0;
        }
      }
      std::this_thread::sleep_for(25ms);
    }
    return 15;
  }
  auto link = Link::connect(argv[2]);
  std::string error;
  auto read = [&] { return link->read(error)[1]; };
  for (int n = 0; n < 200 && !read().pixels; n++)
    std::this_thread::sleep_for(25ms);
  if (!read().pixels || read().control)
    return 3;
  PreviewView view;
  view.link = link;
  view.accept(read());
  view.emitEvent(Detach);
  if (!view.hidden || !view.separated) return 10;
  std::this_thread::sleep_for(300ms);
  auto frame = read().pixels;
  if (!frame)
    return 4;
  std::this_thread::sleep_for(9s);
  if (frame != read().pixels)
    return 5;
  std::this_thread::sleep_for(1300ms);
  if (!read().pixels || frame == read().pixels)
    return 6;
  frame = read().pixels;
  view.accept(read());
  if (view.updates != 1 || !view.hidden || !view.s.pixels) return 11;
  view.restore();
  if (view.hidden || view.separated || view.updates != 2) return 12;
  std::this_thread::sleep_for(400ms);
  if (frame == read().pixels || !read().pixels)
    return 7;
  link->send({1, Pause});
  std::this_thread::sleep_for(300ms);
  if (read().pixels)
    return 8;
  link->send({1, Resume});
  std::this_thread::sleep_for(400ms);
  if (!read().pixels)
    return 9;
  link->disconnect();
  std::cout
      << "10s preview, interactive recovery, pause/resume and read-only OK\n";
}
