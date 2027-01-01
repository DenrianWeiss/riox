#include "side.hpp"
#include <iostream>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
// Never open the interactive clipboard, even when running the probe manually.
static bool clipboardTest() {
  using namespace riox::side;
  auto station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
  if (!station || !SetProcessWindowStation(station))
    return false;
  auto desktop =
      CreateDesktopW(L"RioxTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
  if (!desktop || !SetThreadDesktop(desktop) ||
      GetProcessWindowStation() != station)
    return false;
  Clip c;
  std::string text = "Riox 中文", html = "<b>Riox</b>";
  c.formats["text/plain"] = {text.begin(), text.end()};
  c.formats["text/html"] = {html.begin(), html.end()};
  if (!nativeWrite(c) || !OpenClipboard(nullptr))
    return false;
  auto h = GetClipboardData(CF_UNICODETEXT);
  if (!h)
    return false;
  auto ptr = (wchar_t *)GlobalLock(h);
  bool same = ptr && std::wstring(ptr) == L"Riox 中文";
  GlobalUnlock(h);
  auto rich = GetClipboardData(RegisterClipboardFormatW(L"HTML Format"));
  if (!rich)
    return false;
  auto value = (char *)GlobalLock(rich);
  same = same && value && strstr(value, html.c_str());
  GlobalUnlock(rich);
  CloseClipboard();
  c.paths.push_back(fs::current_path() / L"example.txt");
  if (!same || !nativeWrite(c) || !OpenClipboard(nullptr))
    return false;
  auto files = (HDROP)GetClipboardData(CF_HDROP);
  bool ok = files && DragQueryFileW(files, 0xffffffff, nullptr, 0) == 1;
  CloseClipboard();
  return ok;
}
#endif
using namespace riox::side;
int main() {
#ifdef _WIN32
  if (!clipboardTest())
    return 8;
  std::cout << "private Windows clipboard Unicode HTML HDROP OK" << std::endl;
#endif
  Samples a;
  for (int i = 0; i < 1920; i++)
    a[i] = int16_t(10000 * sin(.03125 * (i / 2)));
  SoundCodec c;
  for (int m = 1; m <= 3; m++) {
    auto b = c.encode(a, m);
    auto v = c.decode(b, m);
    if (m <= 2 && a != v)
      return m;
    if (m == 3 && v == Samples{})
      return 3;
    std::cout << m << " 20 ms " << b.size() << " bytes OK\n";
  }
  for (int m : {1, 2, 4}) {
    try {
      c.decode({0, 1}, m);
      return 4;
    } catch (...) {
    }
  }
  Capture q;
  q.push(a.data(), a.size());
  Samples b;
  if (!q.read(b) || a != b || q.read(b))
    return 5;
  riox::Writer w;
  Formats formats{{"text/plain", {'a'}}, {"image/png", {0, 2, 3}}};
  encodeFormats(w, formats);
  riox::Reader r{w.data};
  if (decodeFormats(r) != formats)
    return 6;
  r.end();
  try {
    encodeFormats(w, {{"text/uri-list", {'x'}}});
    return 7;
  } catch (...) {
  }
}
