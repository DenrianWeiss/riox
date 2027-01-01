#include "fusion.hpp"
#include "pairing.hpp"
#include <iostream>
#include <thread>
using namespace std::chrono_literals;
int main(int argc, char **argv) try {
  using namespace riox;
  // Only use an isolated test network containing a single paired emulator.
  if (argc < 2)
    return 2;
  auto d = devices();
  if (d.size() != 1)
    return 5;
  auto id = d.begin()->first;
  std::string name = argv[1];
  auto apps = remoteApps(id);
  std::cout << "apps " << apps.size() << " icons " << remoteIcons(id).size()
            << std::endl;
  if (name == "list") {
    for (auto &[k, v] : apps)
      std::cout << k << " ";
    return 0;
  }
  if (name != "resume")
    launch(id, name);
  auto link = Link::connect(id);
  std::string why;
  int frames = 0;
  std::set<Id> seen;
  for (int i = 0; i < 220; i++) {
    for (auto &[wid, s] : link->read(why))
      if (s.pixels) {
        if (!seen.count(wid)) {
          auto bg = s.pixels->bgra;
          int contrast = 0;
          for (int j = 4; j < bg.size(); j += 4)
            contrast += bg[j] != bg[j - 4];
          if (!contrast) continue;
          seen.insert(wid);
          if (!s.icon || s.icon->size() != 65536)
            return 10;
          std::cout << s.window.app << " size=" << s.window.width << "x"
                    << s.window.height
                    << " icon=" << (s.icon ? s.icon->size() : 0)
                    << " edges=" << contrast << std::endl;
        }
        if (++frames == 16 && argc > 2 && name == "com.android.deskclock" &&
            s.window.app == name) {
          link->send({wid, Down, 33500, 60000, 1});
          link->send({wid, Up, 33500, 60000, 1});
        }
        if (frames == 50 && argc > 2 && name == "com.android.deskclock" &&
            s.window.app == name)
          link->send({wid, Resize, 832, 1248, 0});
      }
    std::this_thread::sleep_for(50ms);
  }
  std::cout << frames << " " << why << std::endl;
  return frames && !seen.empty() ? 0 : 9;
} catch (std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
