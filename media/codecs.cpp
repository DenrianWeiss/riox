#include "codecs.hpp"
#include <zstd.h>
#include <algorithm>
namespace riox {
#ifndef RIOX_WAVE
std::unique_ptr<Video> makeWave() { return {}; }
#endif
uint32_t supported() {
  static const uint32_t flags =
      Lossless | (makeH264() ? H264 : 0) | (makeWave() ? Wave : 0);
  return flags;
}
// Only send changed 64x64 tiles. One bit per tile precedes their packed BGRA
// rows.
constexpr uint32_t tile = 64;
static size_t maskSize(unsigned w, unsigned h) {
  return (((w + 63) / 64) * ((h + 63) / 64) + 7) / 8;
}
Bytes Encoder::encode(Image image, Codec pref, uint32_t caps) {
  if (!image.valid())
    throw std::runtime_error("invalid capture");
  unsigned w = image.w, h = image.h;
  bool full = prev.w != w || prev.h != h;
  if (full) {
    video.reset();
    motion = still = 0;
  }
  size_t i = 0, changed = 0;
  Bytes mask(maskSize(w, h), 0);
  for (unsigned y = 0; y < h; y += tile)
    for (unsigned x = 0; x < w; x += tile, i++) {
      bool dirty = full;
      for (unsigned j = y; !dirty && j < std::min(y + tile, h); j++) {
        size_t off = (j * w + x) * 4;
        dirty = memcmp(&prev.bgra[off], &image.bgra[off],
                       std::min(tile, w - x) * 4) != 0;
      }
      if (dirty) {
        mask[i / 8] |= 1u << (i % 8);
        changed++;
      }
    }
  if (!changed) {
    motion = 0;
    if (current == Lossless || ++still < 5)
      return {};
    full = true; // restore text after motion
  } else
    still = 0;
  if (changed * 4 > i)
    motion = std::min(motion + 1, 12u);
  else if (motion)
    motion--;
  caps &= ~disabled;
  Codec want = Lossless;
  if (changed && w >= 128 && h >= 128) {
    if (pref == Wave && (caps & Wave))
      want = Wave;
    else if ((caps & H264) &&
             (pref == H264 || pref == Wave || (pref == Auto && motion >= 3)) &&
             !(w % 2 || h % 2))
      want = H264;
  }
  if (current != want || full)
    video.reset();
  if (want != Lossless) {
    try {
      if (!video)
        video = want == Wave ? makeWave() : makeH264();
      if (video) {
        auto bytes = video->encode(image);
        if (!bytes.empty()) {
          prev = std::move(image);
          current = want;
          return bytes;
        }
      }
    } catch (const std::exception &) {
    }
    disabled |= want;
    video.reset();
  }
  full |= current != Lossless;
  current = Lossless;
  Bytes raw = std::move(mask);
  raw.reserve(raw.size() + image.bgra.size());
  i = 0;
  for (unsigned y = 0; y < h; y += tile)
    for (unsigned x = 0; x < w; x += tile, i++) {
      if (full)
        raw[i / 8] |= 1u << (i % 8);
      if (!(raw[i / 8] & (1u << (i % 8))))
        continue;
      for (unsigned j = y; j < std::min(y + tile, h); j++) {
        auto it = image.bgra.begin() + (j * w + x) * 4;
        raw.insert(raw.end(), it, it + std::min(tile, w - x) * 4);
      }
    }
  Bytes data(ZSTD_compressBound(raw.size()));
  auto n = ZSTD_compress(data.data(), data.size(), raw.data(), raw.size(), 1);
  if (ZSTD_isError(n))
    throw std::runtime_error("Zstd encode failed");
  data.resize(n);
  prev = std::move(image);
  return data;
}

std::shared_ptr<const Image> Decoder::decode(const Bytes &data, Codec codec,
                                             uint32_t w, uint32_t h) {
  if (!Image::bounds(w, h))
    throw std::runtime_error("invalid geometry");
  bool full = !prev || w != prev->w || h != prev->h || current != codec;
  if (full)
    video.reset();
  current = codec;
  if (codec != Lossless) {
    if (!video)
      video = codec == Wave ? makeWave() : codec == H264 ? makeH264() : nullptr;
    if (!video)
      throw std::runtime_error("unavailable codec");
    auto image = video->decode(data, w, h);
    if (!image.valid() || image.w != w || image.h != h)
      throw std::runtime_error("invalid video");
    return prev = std::make_shared<Image>(std::move(image));
  }
  auto size = ZSTD_getFrameContentSize(data.data(), data.size());
  size_t mask = maskSize(w, h);
  if (size < mask || size > mask + size_t(w) * h * 4)
    throw std::runtime_error("invalid tile length");
  Bytes raw(size);
  if (ZSTD_decompress(raw.data(), size, data.data(), data.size()) != size)
    throw std::runtime_error("invalid tiles");
  auto image = full ? std::make_shared<Image>(Image{w, h, Bytes(w * h * 4)})
                    : std::make_shared<Image>(*prev);
  size_t i = 0, pos = mask;
  for (unsigned y = 0; y < h; y += tile)
    for (unsigned x = 0; x < w; x += tile, i++) {
      if (!(raw[i / 8] & (1u << (i % 8)))) {
        if (full)
          throw std::runtime_error("missing base");
        continue;
      }
      for (unsigned j = y; j < std::min(y + tile, h); j++) {
        auto n = std::min(tile, w - x) * 4;
        if (n > size - pos)
          throw std::runtime_error("short tile");
        memcpy(&image->bgra[(j * w + x) * 4], &raw[pos], n);
        pos += n;
      }
    }
  if (pos != size)
    throw std::runtime_error("invalid tile tail");
  return prev = image;
}
} // namespace riox
