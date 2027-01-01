#pragma once
#include "srvx.h"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace riox::stream {
using Buffer = std::vector<uint8_t>;
inline void check(int result) {
  if (result)
    throw std::runtime_error(std::string(srvx_error_code()) + " " +
                             srvx_error_message());
}
inline void send(srvx_channel *c, const Buffer &bytes) {
  auto n = bytes.size();
  if (n > UINT32_MAX)
    throw std::length_error("Riox packet too large");
  uint8_t header[] = {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8),
                      uint8_t(n)};
  // Keep input, audio and polling messages within one IPC write.
  if (n <= 4096) {
    uint8_t packet[4096 + sizeof header];
    std::copy_n(header, sizeof header, packet);
    std::copy(bytes.begin(), bytes.end(), packet + sizeof header);
    check(srvx_channel_write(c, packet, n + sizeof header));
    return;
  }
  check(srvx_channel_write(c, header, sizeof header));
  if (n >= 16384)
    check(srvx_stream_write_shared(c, bytes.data(), n));
  else
    check(srvx_stream_write_all(c, bytes.data(), n));
}
inline Buffer receive(srvx_channel *c, size_t limit) {
  uint8_t header[4];
  check(srvx_stream_read_exact(c, header, sizeof header));
  size_t n = 0;
  for (auto byte : header)
    n = (n << 8) | byte;
  if (n > limit)
    throw std::length_error("Riox packet too large");
  Buffer data(n);
  if (n)
    check(srvx_stream_read_exact(c, data.data(), n));
  return data;
}
} // namespace riox::stream
