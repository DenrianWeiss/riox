// Run in a disposable, plugin-enabled Wayland session as a binary named rioxd.
#include "fusion.hpp"
#include <iostream>
#include <thread>
#include <chrono>
namespace riox { std::unique_ptr<Desktop> portal(const Options &); }
int main(int argc, char **argv) try {
  riox::Options options;
  for (int i=1; i<argc; ++i) options.autoApps.insert(argv[i]);
  if (options.autoApps.empty()) return 2;
  auto source = riox::portal(options);
  std::set<riox::Id> seen;
  auto until = std::chrono::steady_clock::now()+std::chrono::seconds(9);
  while (std::chrono::steady_clock::now() < until) {
    auto list = source->list();
    for (auto &w : list) {
      if (!options.autoApps.count("*") && !options.autoApps.count(w.app)) return 3;
      if (seen.count(w.id)) continue;
      auto image=source->capture(w);
      if (!image.valid()) continue;
      auto icon=source->icon(w);
      std::cout<<w.app<<" "<<w.width<<"x"<<w.height<<" icon="<<icon.size()<<std::endl;
      seen.insert(w.id);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
  }
  std::cout<<"received="<<seen.size()<<std::endl;
  source->viewerDisconnected();
  return seen.empty();
} catch(const std::exception &e){std::cerr<<e.what()<<std::endl;return 4;}
