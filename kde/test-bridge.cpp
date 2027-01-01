#include "../media/kde_identity.hpp"
#include <iostream>
int main(int argc, char **argv) {
  if (argc < 2) return 2;
  riox::KdeIdentityBridge bridge;
  bridge.start();
  // Give an installed script time to locate this test service.
  auto until = g_get_monotonic_time() + 4200000;
  while (g_get_monotonic_time() < until)
    if (!g_main_context_iteration(nullptr, false)) g_usleep(1000);
  bool matched = false;
  for (int i = 1; i < argc; ++i) {
    auto app = bridge.resolve(argv[i]);
    std::cout << argv[i] << " => " << app << '\n';
    matched |= !app.empty();
  }
  return matched ? 0 : 1;
}
