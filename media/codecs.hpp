#pragma once
#include "fusion.hpp"
#include <cstring>
namespace riox {
struct Writer {
  Bytes data;
  void put(uint32_t v) {
    for (int i = 24; i >= 0; i -= 8)
      data.push_back(uint8_t(v >> i));
  }
  void id(Id v) {
    put(v >> 32);
    put(v);
  }
  void text(const std::string &v) {
    put(v.size());
    data.insert(data.end(), v.begin(), v.end());
  }
};
struct Reader {
  const Bytes &data;
  size_t pos = 0;
  size_t left() const { return data.size() - pos; }
  uint32_t get() {
    if (left() < 4)
      throw std::runtime_error("short packet");
    uint32_t n = 0;
    for (int i = 0; i < 4; i++)
      n = n * 256 + data[pos++];
    return n;
  }
  Id id() {
    Id a = get();
    return (a << 32) | get();
  }
  std::string text() {
    auto n = get();
    if (n > 4096 || n > left())
      throw std::runtime_error("bad text");
    std::string s(data.begin() + pos, data.begin() + pos + n);
    pos += n;
    return s;
  }
  void end() {
    if (left())
      throw std::runtime_error("trailing data");
  }
};
class Video {
public:
  virtual const char *backend() const { return "software"; }
  virtual ~Video() = default;
  virtual Bytes encode(const Image &) = 0;
  virtual Image decode(const Bytes &, uint32_t, uint32_t) = 0;
};
std::unique_ptr<Video> makeH264();
std::unique_ptr<Video> makeWave();
uint32_t supported();
struct Encoder {
  Image prev;
  std::unique_ptr<Video> video;
  Codec current = Lossless;
  unsigned motion = 0, still = 0, disabled = 0;
  Bytes encode(Image, Codec, uint32_t);
};
struct Decoder {
  std::shared_ptr<Image> prev;
  std::unique_ptr<Video> video;
  Codec current = Lossless;
  std::shared_ptr<const Image> decode(const Bytes &, Codec, uint32_t, uint32_t);
};
} // namespace riox
