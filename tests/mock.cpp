#include "core.hpp"
#include <iostream>
int main(int argc, char **argv) try {
  if (argc != 2)
    return 2;
  riox::Policy p;
  p.trusted.insert(argv[1]);
  p.denied.insert("private");
  riox::serve(
      p,
      [] { return riox::Items{{"editor", "编辑器"}, {"private", "secret"}}; },
      [](auto id) { std::cout << "opened " << id << std::endl; });
  return 0;
} catch (const std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
