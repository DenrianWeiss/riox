#include "audio_routes.hpp"
#include <iostream>
using namespace riox::side;
int main() {
  AudioRoutes routes;
  AudioApps apps{{25, "browser"}};
  Outputs live;
  std::map<uint32_t, Samples> frames;
  int prompts = 0, total = 0, system = 0;
  bool recovery = false, consent = true;
  auto tick = [&](int ms, bool allow = true) {
    return routes.tick(
        apps, false, allow, Clock::time_point{} + std::chrono::milliseconds(ms),
        [&](const AudioApps &) { return live; },
        [&](AudioSource key, bool) -> std::unique_ptr<Capture> {
          ++total;
          if (!key.first)
            ++system;
          else if (!recovery)
            return {};
          auto src = std::make_unique<Capture>();
          Samples data;
          data.fill(key.first ? 20 : 1);
          src->push(data.data(), data.size());
          return src;
        },
        [&] {
          ++prompts;
          return consent;
        },
        frames);
  };
  auto parent = [](uint32_t id) { return id > 24 && id < 30 ? id - 1 : 0; };
  if (audioOwner(28, apps, parent) != 25 || audioOwner(32, apps, parent) ||
      audioOwner(0, apps, parent))
    return 1;
  if (tick(0) || tick(10000) || prompts || total)
    return 2;
  live[{28, 1}] = 25;
  for (int i = 11000; i < 15000; i += 500)
    if (tick(i) || prompts)
      return 3;
  if (tick(15000) || prompts != 1 || system)
    return 4;
  if (tick(15100) != 2 || frames.at(0)[0] != 1 || system != 1)
    return 5;
  recovery = true;
  live[{29, 2}] = 25;
  if (tick(16100) != 1 || frames.count(0) || frames.at(25)[0] != 40)
    return 6;
  live.clear();
  if (tick(17100) || tick(24000) || system != 1 || prompts != 1)
    return 7;
  live[{28, 3}] = 25;
  recovery = false;
  if (tick(25000) || tick(30000, false) || system != 1)
    return 8;
  apps.clear();
  if (tick(31000) || system != 1)
    return 9;
  routes = AudioRoutes{};
  apps[25] = "browser";
  consent = false;
  if (tick(32000) || tick(37000) || tick(45000) || prompts != 2 || system != 1)
    return 10;
  routes = AudioRoutes{};
  consent = true;
  if (tick(46000) || tick(51000) || prompts != 3)
    return 11;
  live.clear(); // playback ended while the consent dialog was visible
  if (tick(51001) || system != 1)
    return 12;
  std::cout
      << "Idle, child, consent, denial, system fallback and recovery OK\n";
}
