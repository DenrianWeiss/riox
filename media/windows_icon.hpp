#pragma once
#include "fusion.hpp"
#include <windows.h>
#include <algorithm>
#include <cstring>
namespace riox {
// Some shell providers supply an opaque, uniformly black frame around an
// otherwise opaque icon. Only trim complete narrow rings, never flood-fill
// connected black pixels (terminal interiors and glyphs are often black).
inline void trimIconFrame(Bytes &pixels, int side = iconSide) {
  if (pixels.size() != size_t(side * side * 4))
    return;
  auto edge = [&](int d, auto visit) {
    const int last = side - 1 - d;
    for (int i = d; i <= last; ++i)
      for (int pos : {d * side + i, last * side + i, i * side + d,
                      i * side + last})
        visit(pixels.data() + pos * 4);
  };
  for (int d = 0; d <= 3; ++d) {
    int bright = 0;
    bool black = true;
    edge(d, [&](const uint8_t *p) {
      if (p[3] != 255 || p[0] || p[1] || p[2])
        black = false;
      if (p[3] == 255 && std::max({p[0], p[1], p[2]}) > 48)
        ++bright;
    });
    if (black)
      continue;
    if (d && bright >= 3 * (side - 2 * d))
      for (int j = 0; j < d; ++j)
        edge(j, [](uint8_t *p) { p[3] = 0; });
    break;
  }
}

// Recover premultiplied coverage for both alpha and AND-mask icons from
// two composites. The alpha byte written by DrawIconEx is unreliable on
// legacy icons, even when some pixels have a nonzero alpha byte.
inline Bytes windowIconPixels(HICON icon, int side = iconSide) {
  const int bytes = side * side * 4;
  if (!icon)
    return {};
  BITMAPINFO info{};
  auto &hdr = info.bmiHeader;
  hdr.biSize = sizeof hdr;
  hdr.biWidth = side;
  hdr.biHeight = -side;
  hdr.biPlanes = 1;
  hdr.biBitCount = 32;
  HDC dc = CreateCompatibleDC(nullptr);
  if (!dc)
    return {};
  void *bits = nullptr;
  HBITMAP bitmap =
      CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  Bytes out;
  if (bitmap && bits) {
    auto old = SelectObject(dc, bitmap);
    auto render = [&](int matte) {
      memset(bits, matte, bytes);
      BOOL ok =
          DrawIconEx(dc, 0, 0, icon, side, side, 0, nullptr, DI_NORMAL);
      GdiFlush();
      return ok;
    };
    auto *data = static_cast<uint8_t *>(bits);
    if (old && render(0)) {
      out.assign(data, data + bytes);
      if (render(255)) {
        for (int i = 0; i < bytes; i += 4) {
          int delta = 0;
          for (int k = 0; k < 3; k++)
            delta += int(data[i + k]) - int(out[i + k]);
          out[i + 3] =
              std::clamp(255 - (delta + 1) / 3,
                         int(std::max({out[i], out[i + 1], out[i + 2]})), 255);
        }
        trimIconFrame(out, side);
      } else
        out.clear();
    }
    if (old)
      SelectObject(dc, old);
  }
  if (bitmap)
    DeleteObject(bitmap);
  DeleteDC(dc);
  return out;
}
} // namespace riox
