#pragma once
// Wire keyboard codes follow the Windows virtual-key numbering for the shared
// keys.
namespace riox {
inline int macVirtual(int code) {
  static constexpr int keys[] = {
      65, 83,  68,  70, 72, 71, 90, 88,  67,  86,  0,   66,  81,  87, 69,  82,
      89, 84,  49,  50, 51, 52, 54, 53,  187, 57,  55,  189, 56,  48, 221, 79,
      85, 219, 73,  80, 13, 76, 74, 222, 75,  186, 220, 188, 191, 78, 77,  190,
      9,  32,  192, 8,  0,  27, 91, 91,  16,  20,  18,  17,  16,  18, 17};
  if (code >= 0 && code < int(sizeof(keys) / sizeof(int)))
    return keys[code];
  switch (code) {
  case 123:
    return 37;
  case 124:
    return 39;
  case 125:
    return 40;
  case 126:
    return 38;
  case 117:
    return 46;
  case 115:
    return 36;
  case 119:
    return 35;
  case 116:
    return 33;
  case 121:
    return 34;
  }
  int fn[] = {122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111};
  for (int i = 0; i < 12; i++)
    if (code == fn[i])
      return 112 + i;
  return 0;
}
inline int macPhysical(int vk) {
  for (int i = 0; i <= 126; i++)
    if (macVirtual(i) == vk)
      return i;
  return -1;
}
} // namespace riox
