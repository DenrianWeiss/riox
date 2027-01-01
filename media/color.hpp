#pragma once
#include "codecs.hpp"
#include <algorithm>
namespace riox {
inline uint8_t clip(int v) { return uint8_t(std::clamp(v, 0, 255)); }
struct Planes {
  Bytes data;
  unsigned width, height, step;
  uint8_t *p[3];
  Planes(unsigned w, unsigned h, unsigned step)
      : data(w * h + 2 * (w / step) * (h / step)), width(w), height(h),
        step(step),
        p{data.data(), p[0] + w * h, p[1] + (w / step) * (h / step)} {}
  void convert(const Image &img) {
    for (unsigned y = 0; y < height; y += step)
      for (unsigned x = 0; x < width; x += step) {
        int u = 0, v = 0;
        for (unsigned j = 0; j < step; j++)
          for (unsigned k = 0; k < step; k++) {
            unsigned i = (y + j) * width + x + k;
            const uint8_t *s = img.bgra.data() + 4 * i;
            int r = s[2], g = s[1], b = s[0];
            p[0][i] = clip(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
            u += -38 * r - 74 * g + 112 * b;
            v += 112 * r - 94 * g - 18 * b;
          }
        auto off = (y / step) * (width / step) + x / step;
        p[1][off] = clip(128 + ((u / int(step * step) + 128) >> 8));
        p[2][off] = clip(128 + ((v / int(step * step) + 128) >> 8));
      }
  }
  static Image rgb(unsigned w, unsigned h, unsigned step, uint8_t *const *src,
                   unsigned ys, unsigned cs) {
    Image im{w, h, Bytes(w * h * 4)};
    for (unsigned y = 0; y < h; ++y)
      for (unsigned x = 0; x < w; ++x) {
        int l = 298 * (int(src[0][y * ys + x]) - 16) + 128;
        unsigned off = (y / step) * cs + x / step;
        int u = int(src[1][off]) - 128, v = int(src[2][off]) - 128;
        auto d = im.bgra.data() + (y * w + x) * 4;
        d[0] = clip((l + 516 * u) >> 8);
        d[1] = clip((l - 100 * u - 208 * v) >> 8);
        d[2] = clip((l + 409 * v) >> 8);
        d[3] = 255;
      }
    return im;
  }
};
} // namespace riox
