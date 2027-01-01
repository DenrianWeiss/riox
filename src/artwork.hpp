#pragma once
#include "core.hpp"
#include <chrono>
#include <list>
#include <mutex>
#include <memory>

namespace riox {
// Process-local only. Require a freshly authorized catalog before each use.
class ArtworkCache {
  using Clock = std::chrono::steady_clock;
  struct Entry {
    std::string peer;
    Items apps;
    std::shared_ptr<const Items> images;
    Clock::time_point expires;
  };
  std::mutex mutex;
  std::list<Entry> entries;
public:
  std::shared_ptr<const Items> get(const std::string &peer, const Items &apps,
                                   const Catalog &fetch,
                                   Clock::time_point now = Clock::now()) {
    {
      std::lock_guard guard(mutex);
      for (auto i = entries.begin(); i != entries.end();) {
        if (i->expires <= now || (i->peer == peer && i->apps != apps))
          i = entries.erase(i);
        else if (i->peer == peer) {
          entries.splice(entries.begin(), entries, i);
          return entries.front().images;
        } else
          ++i;
      }
    }
    auto images = std::make_shared<Items>(fetch());
    for (auto i = images->begin(); i != images->end();)
      if (!apps.count(i->first))
        i = images->erase(i);
      else
        ++i;
    if (!images->empty()) {
      std::lock_guard guard(mutex);
      entries.remove_if([&](auto &e) { return e.peer == peer; });
      entries.push_front({peer, apps, images, now + std::chrono::minutes(5)});
      // At most two sets of 512 128x128 BGRA tiles, 64 MiB of pixel data.
      if (entries.size() > 2)
        entries.pop_back();
    }
    return images;
  }
};
}
