#define NOMINMAX
#include "windows_icon.hpp"
#include <iostream>
using namespace riox;
int main() {
  Bytes rim(iconBytes, 255);
  for (int y = 0; y < iconSide; ++y)
    for (int x = 0; x < iconSide; ++x)
      if (!x || !y || x == iconSide - 1 || y == iconSide - 1 ||
          (x == 20 && y == 20))
        memset(&rim[4 * (y * iconSide + x)], 0, 3);
  trimIconFrame(rim);
  if (rim[3] != 0 || rim[4 * (20 * iconSide + 20) + 3] != 255)
    return 1;
  Bytes dark(iconBytes, 0);
  for (int i = 3; i < iconBytes; i += 4)
    dark[i] = 255;
  auto orig = dark;
  trimIconFrame(dark);
  if (orig != dark)
    return 2;
  BITMAPINFO info{};
  info.bmiHeader = {
      sizeof(BITMAPINFOHEADER), iconSide, -iconSide, 1, 32, BI_RGB};
  void *data = nullptr;
  auto color =
      CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &data, nullptr, 0);
  if (!data)
    return 3;
  auto pixels = static_cast<uint32_t *>(data);
  for (int y = 0; y < iconSide; ++y)
    for (int x = 0; x < iconSide; ++x)
      pixels[y * iconSide + x] = x < 12 ? 0 : x < 24 ? 0x80ff0000 : 0xff000000;
  ICONINFO ii{};
  ii.fIcon = TRUE;
  ii.hbmColor = color;
  ii.hbmMask = CreateBitmap(iconSide, iconSide, 1, 1, nullptr);
  auto icon = CreateIconIndirect(&ii);
  DeleteObject(color);
  DeleteObject(ii.hbmMask);
  if (!icon)
    return 4;
  auto rgba = windowIconPixels(icon);
  if (rgba.size() == iconBytes)
    std::cout << "transparent alpha " << int(rgba[3]) << " black alpha "
              << int(rgba[4 * 36 + 3]) << " half red alpha "
              << int(rgba[4 * 18 + 3]) << " red " << int(rgba[4 * 18 + 2])
              << std::endl;
  DestroyIcon(icon);
  if (rgba.size() != iconBytes || rgba[3] || rgba[4 * 36 + 3] != 255 ||
      abs(int(rgba[4 * 18 + 3]) - 128) > 1 || rgba[4 * 18 + 2] != 128)
    return 5;
  // A monochrome AND mask must preserve pure black in an opaque region.
  Bytes mask(iconSide * iconSide / 8, 0), xorBits(mask);
  for (int y = 0; y < iconSide; y++)
    mask[y * iconSide / 8] = 255;
  auto mono = CreateIcon(GetModuleHandleW(nullptr), iconSide, iconSide, 1, 1,
                         mask.data(), xorBits.data());
  if (!mono)
    return 6;
  auto result = windowIconPixels(mono);
  DestroyIcon(mono);
  if (result.size() != iconBytes || result[3] || result[4 * 16 + 3] != 255)
    return 7;
  std::cout << "Icon alpha, black rim, opaque black and legacy mask OK\n";
}
