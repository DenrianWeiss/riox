#include "../apps/network.hpp"
#include <iostream>

int main(int argc, char **argv) try {
  if (argc != 2)
    return 2;
  std::set<std::string> online;
  riox::networkDevices(argv[1], &online);
  std::cout << "ready\n";
#ifdef _WIN32
} catch (const riox::NetworkExited &e) {
  std::cerr << "network exit " << e.code << '\n';
  return 1;
#endif
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
