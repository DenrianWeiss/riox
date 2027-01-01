#include "../apps/pairing.hpp"
#include "core.hpp"
#include <cstdlib>
#include <iostream>
#include <thread>

using Pair = riox::pairing::Dialog;
static void wait(Pair &p, Pair::Page expected) {
  for (int i = 0; i < 200 && p.page != expected; ++i) {
    p.tick();
    if (p.page == Pair::Failed)
      throw std::runtime_error(p.body);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
  if (p.page != expected)
    throw std::runtime_error("pairing timed out");
}
int main(int argc, char **argv) try {
  if (argc == 3) {
    for (int i : {1, 2}) {
      setenv("SRVX_ENDPOINT", argv[i], 1);
      auto devices = riox::devices();
      if (devices.size() != 1 || devices.begin()->second != (i == 1 ? "b" : "a"))
        return 5;
    }
    std::cout << "paired peers retained after network restart\n";
    return 0;
  }
  if (argc != 4)
    return 2;
  if (std::string(argv[3]) == "background") {
    setenv("SRVX_ENDPOINT", argv[2], 1);
    Pair b;
    b.begin();
    setenv("SRVX_ENDPOINT", argv[1], 1);
    using namespace std::chrono_literals;
    using namespace riox::pairing;
    // Read the ephemeral address, then let the background listener own it.
    auto endpoint = listener.take();
    auto address = endpoint->local;
    endpoint.reset();
    listener.incoming();
    std::this_thread::sleep_for(400ms);
    b.manualPage();
    b.address = address;
    b.proceed(0);
    for (int i=0; i<120 && !listener.incoming(); ++i)
      std::this_thread::sleep_for(50ms);
    auto a = listener.take();
    if (!a || a->page != Pair::Verify || listener.take()) return 7;
    wait(b, Pair::Verify);
    if (a->code != b.code || a->code.size()!=6 || a->all) return 8;
    a->proceed(0);
    b.proceed(3);
    wait(*a, Pair::Done);
    wait(b, Pair::Done);
    if (!a->all || a->access!=3 || b.all || b.access) return 9;
    std::cout << "background pairing and independent grants passed\n";
    return 0;
  }
  Pair a, b;
  setenv("SRVX_ENDPOINT", argv[1], 1);
  a.proceed(Pair::saveFile, argv[3]);
  if (a.page != Pair::Wait)
    throw std::runtime_error(a.body);
  setenv("SRVX_ENDPOINT", argv[2], 1);
  b.proceed(Pair::openFile, argv[3]);
  wait(a, Pair::Verify);
  wait(b, Pair::Verify);
  if (a.code != b.code || a.code.size() != 6 || a.id == b.id)
    return 3;
  a.proceed(0);
  b.proceed(2);
  wait(a, Pair::Done);
  wait(b, Pair::Done);
  if (a.access != 3 || b.access != 1)
    return 4;
  std::cout << "paired, independent permission choices verified\n";
} catch (const std::exception &e) {
  std::cerr << e.what() << '\n';
  return 1;
}
