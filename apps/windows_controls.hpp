#pragma once
using Act = std::function<void()>;
struct Hit {
  RECT box;
  Act action;
  bool twice;
};
std::map<HWND, std::vector<Hit>> targets;
int popup(HWND h, const std::vector<W> &choices) {
  HMENU m = CreatePopupMenu();
  int i = 0;
  for (auto &v : choices)
    AppendMenuW(m, MF_STRING, ++i, v.c_str());
  POINT pt{};
  GetCursorPos(&pt);
  SetForegroundWindow(h);
  int item = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0,
                            h, nullptr);
  DestroyMenu(m);
  return item - 1;
}
float scale(HWND h) { return GetDpiForWindow(h) / 96.f; }
constexpr int ink = 0x192333, muted = 0x586374, blue = 0x0068b5,
              white = 0xffffff, edge = 0xdfe3eb;
Gdiplus::Color color(int c) { return Gdiplus::Color(0xff000000u | c); }
struct UI {
  HWND h;
  Gdiplus::Graphics g;
  int w, height;
  UI(HWND h, HDC dc, int ww, int hh, bool clear = true)
      : h(h), g(dc), w(ww / scale(h)), height(hh / scale(h)) {
    if (clear) targets[h].clear();
    g.ScaleTransform(scale(h), scale(h));
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    if (clear) g.Clear(color(0xf6f7fa));
  }
  void box(int x, int y, int width, int ht, int c, int radius = 6,
           int stroke = -1) {
    using namespace Gdiplus;
    SolidBrush brush(color(c));
    if (!radius) {
      g.FillRectangle(&brush, x, y, width, ht);
      return;
    }
    int d = std::min({width, ht, radius * 2});
    if (d <= 0)
      return;
    GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + width - d, y, d, d, 270, 90);
    path.AddArc(x + width - d, y + ht - d, d, d, 0, 90);
    path.AddArc(x, y + ht - d, d, d, 90, 90);
    path.CloseFigure();
    g.FillPath(&brush, &path);
    if (stroke >= 0) {
      Pen pen(color(stroke));
      g.DrawPath(&pen, &path);
    }
  }
  void label(int x, int y, int width, W text, int px = 15, int c = ink,
             bool strong = false, bool center = false, bool glyph = false) {
    using namespace Gdiplus;
    if (width <= 0)
      return;
    Font font(glyph ? L"Segoe MDL2 Assets" : L"Microsoft YaHei UI", float(px),
              strong ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    if (center)
      fmt.SetAlignment(StringAlignmentCenter);
    SolidBrush brush(color(c));
    g.DrawString(text.c_str(), int(text.size()), &font,
                 RectF(x, y - 20, width, 40), &fmt, &brush);
  }
  void symbol(int x, int y, wchar_t c, int size = 18, int col = ink) {
    label(x - 15, y, 30, W(1, c), size, col, false, true, true);
  }
  void hit(int x, int y, int width, int ht, Act a, bool twice = false) {
    targets[h].push_back({{x, y, x + width, y + ht}, std::move(a), twice});
  }
  void button(int x, int y, int width, W v, Act a, bool accent = false) {
    box(x, y, width, 34, accent ? blue : white, 5, accent ? blue : 0xd0d8e4);
    label(x, y + 17, width, v, 14, accent ? white : ink, false, true);
    hit(x, y, width, 34, std::move(a));
  }
  void badge(int x, int y, int n, const Id &key) {
    auto path = imagePath(key);
    std::error_code ec;
    bool custom = !path.empty() && fs::exists(path, ec);
    box(x, y, n, n,
        custom              ? white
        : online.count(key) ? blue
                            : 0x788798,
        n / 4);
    if (custom) {
      Gdiplus::Bitmap image(path.c_str());
      g.DrawImage(&image, x + 1, y + 1, n - 2, n - 2);
    } else
      symbol(x + n / 2, y + n / 2, 0xe7f4, n * 6 / 10, white);
  }
  void sidebar(int sw) {
    Gdiplus::LinearGradientBrush bg(Gdiplus::Point(0, 0),
                                    Gdiplus::Point(sw, height), color(0xe6f2ff),
                                    color(0xefebfb));
    g.FillRectangle(&bg, 0, 0, sw, height);
  }
  void preview(WinView &v, int x, int y, int width, int ht) {
    using namespace Gdiplus;
    auto pixels = v.s.pixels;
    if (!pixels) {
      label(x, y + ht / 2, width, L"画面暂停", 14, muted, false, true);
      return;
    }
    if (!v.preview || GetTickCount64() >= v.nextPreview) {
      Bitmap src(pixels->w, pixels->h, pixels->w * 4, PixelFormat32bppRGB,
                 const_cast<BYTE *>(pixels->bgra.data()));
      auto ratio = std::min(540.f / pixels->w, 360.f / pixels->h);
      v.preview = std::make_unique<Bitmap>(std::max(1, int(ratio * pixels->w)),
                                           std::max(1, int(ratio * pixels->h)),
                                           PixelFormat32bppRGB);
      Graphics dest(v.preview.get());
      dest.DrawImage(&src, 0, 0, int(v.preview->GetWidth()),
                     int(v.preview->GetHeight()));
      v.nextPreview = GetTickCount64() + 10000;
    }
    float k = std::min(float(width) / v.preview->GetWidth(),
                       float(ht) / v.preview->GetHeight());
    int a = k * v.preview->GetWidth(), b = k * v.preview->GetHeight();
    g.DrawImage(v.preview.get(), x + (width - a) / 2, y + (ht - b) / 2, a, b);
  }
};
void moveEdit(HWND edit, int x, int y, int w) {
  float f = scale(GetParent(edit));
  RECT rc;
  GetWindowRect(edit, &rc);
  MapWindowPoints(nullptr, GetParent(edit), (POINT *)&rc, 2);
  if (rc.left != int(x * f) || rc.top != int(y * f) ||
      rc.right - rc.left != int(w * f))
    MoveWindow(edit, x * f, y * f, w * f, 25 * f, TRUE);
}
void pageTo(int n) {
  page = n;
  settingsOffset = 0;
  ShowWindow(search, n < 0 && !browsing ? SW_SHOW : SW_HIDE);
  SetWindowTextW(root, n < 0 ? L"Riox" : L"Riox 设置");
  repaint();
}
void showManager() {
  ShowWindow(root, IsIconic(root) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(root);
  repaint();
}
void showQuick() {
  SetWindowTextW(quickSearch, L"");
  quickOffset = 0;
  ShowWindow(launcher, SW_SHOW);
  SetForegroundWindow(launcher);
  SetFocus(quickSearch);
  repaint();
}
void hotkey() {
  UnregisterHotKey(root, 1);
  int key = pref(L"hotkey");
  if (key && !RegisterHotKey(root, 1,
                             MOD_NOREPEAT | MOD_ALT |
                                 (key == 1 ? MOD_CONTROL : MOD_SHIFT),
                             VK_SPACE))
    status = L"快捷键被占用，请在通用设置中更改";
}
