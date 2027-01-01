// Run using stream.sh with a pair of isolated local srvxd instances.
#include "stream.hpp"
#include <chrono>
#include <iostream>
#include <cstdlib>
using namespace riox::stream;
using namespace std::chrono;
using namespace std::chrono_literals;
int main(int argc, char **argv) try {
  if (argc != 4)
    return 2;
  bool host = std::string(argv[1]) == "host";
  srvx_client *client = nullptr;
  check(srvx_client_open(argv[2], "riox", &client));
  srvx_channel *c = nullptr;
  const char *service = "riox.benchmark.v2";
  if (host) {
    uint32_t num = 1;
    check(srvx_service_register(client, service, "bench", 1, &num));
    check(srvx_service_allow(client, service, num, argv[3], 1));
    std::cout << "ready" << std::endl;
    check(srvx_channel_accept(client, service, num, 5000, &c));
  } else
    check(srvx_channel_open(client, argv[3], service, 1, "stream", &c));
  if (std::string(srvx_channel_peer(c)) != argv[3])
    return 3;
  std::cerr << srvx_channel_transport(c);
  auto read = [&] { return receive(c, 2 * 1024 * 1024); };
  std::cerr << " tx=" << srvx_stream_supports_ring(c)
            << " rx=" << srvx_stream_supports_receive_ring(c);
  std::cerr << std::endl;
  Buffer ack(16, 42);
  for (size_t n : {0, 4096, 4097, 16383, 16384, 65537, 262144, 1048592}) {
    Buffer frame(n);
    for (size_t i = 0; i < n; i++)
      frame[i] = uint8_t(i * 37 + i / 65536);
    int count = n < 65536 ? 180 : n < 262144 ? 256 : n < 1048576 ? 128 : 48;
    for (int round = 0; round < 4; round++) {
      auto t = steady_clock::now();
      for (int i = 0; i < count; i++) {
        if (n)
          frame.back() = uint8_t(i);
        if (host) {
          if (read() != ack)
            return 4;
          send(c, frame);
        } else {
          send(c, ack);
          if (read() != frame)
            return 5;
        }
      }
      double us =
          duration<double, std::micro>(steady_clock::now() - t).count() / count;
      if (!host && round)
        std::cout << n << " " << us << " " << n / us << std::endl;
    }
  }
  if (host) {
    if (read() != ack)
      return 6;
  } else {
    send(c, ack);
    // Keep the client alive until the publisher consumes the final receipt.
    void *p = nullptr;
    size_t n = 0;
    if (!srvx_channel_read(c, &p, &n)) {
      srvx_free(p);
      return 7;
    }
  }
  srvx_channel_close(c);
  srvx_client_close(client);
} catch (std::exception &e) {
  std::cerr << e.what() << std::endl;
  return 1;
}
