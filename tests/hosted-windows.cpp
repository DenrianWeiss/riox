// Run with Windows Calculator open on an unlocked desktop.
#include "fusion.hpp"
#include <iostream>
int main() {
  riox::Options opts;
  auto desk = riox::desktop(opts);
  for (auto &w : desk->list()) {
    if (w.app.find("WindowsCalculator_") == std::string::npos) continue;
    if (w.hostPath.empty() || w.process == "ApplicationFrameHost.exe") return 1;
    if (!opts.allowed(w)) return 2;
    opts.policy.denied.insert(w.hostPath);
    if (opts.allowed(w)) return 3;
    opts.policy.denied = {w.app};
    if (opts.allowed(w)) return 4;
    auto pixels = desk->icon(w);
    if (pixels.size() != riox::iconBytes) return 5;
    int colored = 0;
    for (size_t i = 0; i < pixels.size(); i += 4)
      if (pixels[i+3] && pixels[i] != pixels[i+2]) ++colored;
    std::cout << w.app << " " << w.process << " colored pixels: " << colored << "\n";
    return colored ? 0 : 6;
  }
  return 77;
}
