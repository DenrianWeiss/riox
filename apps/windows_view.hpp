#pragma once
#include "views.hpp"
#include <windowsx.h>
#include <imm.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include "windows_tasks.hpp"
#include "windows_task_icon.hpp"
namespace {
class WinView final : public riox::View {
  HWND h = nullptr, button = nullptr;
  HICON icon = nullptr;
  fs::path badgePath;
  W taskId;
  bool composing = false, resizeRemote = true, badges = true, ime = true,
       slow = false;
  wchar_t pendingHigh = 0;
  POINT caret{10, 40};
  void positionIME() {
    auto ctx = ImmGetContext(h);
    if (!ctx)
      return;
    COMPOSITIONFORM form{};
    form.dwStyle = CFS_POINT;
    form.ptCurrentPos = caret;
    ImmSetCompositionWindow(ctx, &form);
    CANDIDATEFORM cand{};
    cand.dwStyle = CFS_CANDIDATEPOS;
    cand.ptCurrentPos = caret;
    ImmSetCandidateWindow(ctx, &cand);
    ImmReleaseContext(h, ctx);
  }
  void commitString(const std::wstring &str) {
    for (size_t i = 0; i < str.size(); i++) {
      int c = str[i];
      if (c >= 0xd800 && c <= 0xdbff && i + 1 < str.size() &&
          str[i + 1] >= 0xdc00 && str[i + 1] <= 0xdfff) {
        c = 65536 + ((c - 0xd800) << 10) + (str[++i] - 0xdc00);
      }
      commit(c);
    }
  }
  bool adjusting = false, paused = false;
  static constexpr int bar = 32;
  static LRESULT CALLBACK route(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto self =
        reinterpret_cast<WinView *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
      self = static_cast<WinView *>(
          reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
      self->h = hwnd;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(self));
    }
    return self ? self->dispatch(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
  }
  LRESULT dispatch(UINT msg, WPARAM w, LPARAM l) {
    RECT r{};
    GetClientRect(h, &r);
    switch (msg) {
    case WM_CLOSE:
      emitEvent(s.control ? riox::Close : riox::Detach);
      return 0;
    case WM_COMMAND:
      if (LOWORD(w) == 1) {
        emitEvent(riox::Detach);

      }
      return 0;
    case WM_IME_STARTCOMPOSITION:
      composing = true;
      positionIME();
      break;
    case WM_IME_ENDCOMPOSITION:
      composing = false;
      break;
    case WM_IME_COMPOSITION:
      if ((l & GCS_RESULTSTR) && s.text) {
        auto ctx = ImmGetContext(h);
        if (ctx) {
          long n = ImmGetCompositionStringW(ctx, GCS_RESULTSTR, nullptr, 0);
          if (n > 0 && n <= 2048 && !(n % 2)) {
            std::wstring result(n / 2, 0);
            if (ImmGetCompositionStringW(ctx, GCS_RESULTSTR, result.data(),
                                         n) == n)
              commitString(result);
          }
          ImmReleaseContext(h, ctx);
        }
        return 0;
      }
      break;
    case WM_CHAR:
      // Some TSF providers send Unicode characters directly rather than IMM
      // results.
      if (s.text && w >= 128 && !composing) {
        if (w >= 0xd800 && w <= 0xdbff) {
          pendingHigh = w;
          return 0;
        }
        if (pendingHigh) {
          commitString({pendingHigh, wchar_t(w)});
          pendingHigh = 0;
        } else
          commit(int(w));
      }
      return 0;
    case WM_UNICHAR:
      if (w == UNICODE_NOCHAR)
        return TRUE;
      commit(int(w));
      return 0;
    case WM_SETFOCUS:
      if (link)
        focused();
      break;
    case WM_KILLFOCUS:
      if (link)
        link->sync->focus(false);
      pendingHigh = 0;
      composing = false;
      emitEvent(riox::Release);
      break;
    case WM_SIZE:
      if (button)
        MoveWindow(button, r.right - 77, 2, 72, bar - 4, TRUE);
      if ((w == SIZE_MINIMIZED) != paused) {
        paused = w == SIZE_MINIMIZED;
        emitEvent(paused ? riox::Pause : riox::Resume);
      }
      if (!adjusting && !paused && IsWindowVisible(h))
        SetTimer(h, 1, 180, nullptr);
      return 0;
    case WM_TIMER:
      KillTimer(h, 1);
      if (resizeRemote && !paused && r.bottom > bar)
        emitEvent(riox::Resize, r.right, r.bottom - bar);
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      auto dc = BeginPaint(h, &ps);
      RECT header = {0, 0, r.right, bar};
      FillRect(dc, &header, GetSysColorBrush(COLOR_BTNFACE));
      SetBkMode(dc, TRANSPARENT);
      auto label = wide(name);
      TextOutW(dc, 10, 6, label.data(), int(label.size()));
      if (s.pixels) {
        auto &image = *s.pixels;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = image.w;
        info.bmiHeader.biHeight = -int(image.h);
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biPlanes = 1;
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchDIBits(dc, 0, bar, r.right, r.bottom - bar, 0, 0, image.w,
                      image.h, image.bgra.data(), &info, DIB_RGB_COLORS,
                      SRCCOPY);
      } else {
        r.top = bar;
        FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
      if (msg == WM_SYSKEYDOWN && w == VK_F4) {
        SendMessageW(h, WM_CLOSE, 0, 0);
        return 0;
      }
      if (w == VK_PROCESSKEY || w == VK_PACKET || composing)
        return 0;
      if (w <= 255)
        emitEvent(msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN ? riox::KeyDown
                                                            : riox::KeyUp,
                  0, 0, int(w));
      return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: {
      POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      if (msg == WM_MOUSEWHEEL)
        ScreenToClient(h, &pt);
      bool down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN ||
                  msg == WM_MBUTTONDOWN;
      bool up =
          msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP;
      if (pt.y < bar && !up)
        return 0;
      if (down) {
        caret = pt;
        positionIME();
        SetCapture(h);
      } else if (up)
        ReleaseCapture();
      int v = msg == WM_MOUSEWHEEL ? GET_WHEEL_DELTA_WPARAM(w)
              : msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP ? 1
              : msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ? 2
                                                             : 3;
      emitEvent(down                   ? riox::Down
                : up                   ? riox::Up
                : msg == WM_MOUSEWHEEL ? riox::Scroll
                                       : riox::Move,
                riox::norm(pt.x, r.right),
                riox::norm(pt.y - bar, r.bottom - bar), v);
      return 0;
    }
    }
    return DefWindowProcW(h, msg, w, l);
  }

public:
  bool shownSeparated = false;
  ULONGLONG nextPreview = 0;
  std::unique_ptr<Gdiplus::Bitmap> preview;
  void focus() {
    restore();
    if (IsIconic(h))
      ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
  }
  HICON appIcon() const { return icon; }
  void configure(bool input, bool resize, bool marks) {
    resizeRemote = resize;
    if (input != ime) {
      ime = input;
      ImmAssociateContextEx(h, nullptr, input ? IACE_DEFAULT : 0);
      composing = false;
      pendingHigh = 0;
    }
    if (badges != marks) {
      badges = marks;
      refreshIcon();
    }
  }
  void hideRemote() override {
    slow = false;
    ShowWindow(h, SW_HIDE);
    remoteTasks::remove(h, taskId);
    taskId.clear();
  }
  void visibility() {
    if (separated) return;
    RECT bounds{};
    GetWindowRect(h, &bounds);
    HRGN region = CreateRectRgnIndirect(&bounds);
    for (HWND top = GetWindow(h, GW_HWNDPREV); top;
         top = GetWindow(top, GW_HWNDPREV)) {
      if (!IsWindowVisible(top) || IsIconic(top) ||
          (GetWindowLongPtr(top, GWL_EXSTYLE) &
           (WS_EX_LAYERED | WS_EX_TRANSPARENT)))
        continue;
      DWORD cloaked = 0;
      DwmGetWindowAttribute(top, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
      if (cloaked)
        continue;
      RECT box{};
      if (!GetWindowRect(top, &box))
        continue;
      HRGN covered = CreateRectRgnIndirect(&box);
      auto result = CombineRgn(region, region, covered, RGN_DIFF);
      DeleteObject(covered);
      if (result == NULLREGION)
        break;
    }
    bool hidden = !paused && GetRgnBox(region, &bounds) == NULLREGION;
    DeleteObject(region);
    if (hidden != slow) {
      slow = hidden;
      emitEvent(riox::PreviewInterval, 0, 0, hidden ? 10 : 0);
    }
  }
  WinView() {
    WNDCLASSW cls{};
    cls.lpfnWndProc = route;
    cls.lpszClassName = L"CirnoboxRioxView";
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&cls);
    CreateWindowExW(WS_EX_APPWINDOW, cls.lpszClassName, L"Riox",
                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                  CW_USEDEFAULT, 500, 400, nullptr, nullptr, cls.hInstance,
                  this);
    button = CreateWindowW(L"BUTTON", L"分离", WS_CHILD | WS_VISIBLE, 0, 0, 70,
                           28, h, (HMENU)1, cls.hInstance, nullptr);
  }
  ~WinView() {
    suppressed = true;
    if (h) {
      remoteTasks::remove(h, taskId);
      DestroyWindow(h);
    }
    if (icon)
      DestroyIcon(icon);
  }
  void setBadge(fs::path path) {
    badgePath = path;
    refreshIcon();
  }
  void refreshIcon() override {
    auto path = badgePath;
    std::error_code ec;
    if (!fs::exists(path, ec))
      path = icons() / L"device-desktop.png";
    Gdiplus::Bitmap image(path.c_str());
    HICON next = nullptr;
    Gdiplus::Bitmap composite(riox::iconSide, riox::iconSide, PixelFormat32bppPARGB);
    static const auto generic = riox::windowIconPixels(LoadIconW(nullptr, IDI_APPLICATION));
    auto pixels = hasSourceIcon ? *s.icon : generic;
    if (pixels.size() != riox::iconBytes) return;
    if (hasSourceIcon) riox::trimIconFrame(pixels);
    {
      Gdiplus::Bitmap app(riox::iconSide, riox::iconSide, riox::iconSide * 4, PixelFormat32bppPARGB, pixels.data());
      Gdiplus::Graphics g(&composite);
      g.Clear(Gdiplus::Color(0, 0, 0, 0));
      g.DrawImage(&app, 0, 0, riox::iconSide, riox::iconSide);
      g.ScaleTransform(riox::iconSide / 48.f, riox::iconSide / 48.f);
      if (badges) {
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush fill(Gdiplus::Color(255, 19, 121, 121));
        Gdiplus::Pen outline(Gdiplus::Color(255, 255, 255, 255));
        g.FillEllipse(&fill, 25, 25, 22, 22);
        g.DrawEllipse(&outline, 25, 25, 22, 22);
        g.DrawImage(&image, 28, 28, 16, 16);
      }
    }
    if (composite.GetHICON(&next) == Gdiplus::Ok) {
      SendMessage(h, WM_SETICON, ICON_SMALL, (LPARAM)next);
      SendMessage(h, WM_SETICON, ICON_BIG, (LPARAM)next);
      if (icon)
        DestroyIcon(icon);
      icon = next;
      if (link && s.window.id && !separated) bindTask();
    }
  }
  void bindTask() {
    auto id = remoteTasks::key(*this);
    if (id != taskId) {
      remoteTasks::remove(h, taskId);
      taskId = id;
    }
    auto &art = remoteTasks::members[id][h];
    art.path = icon ? remoteTasks::iconFile(icon).wstring() : W{};
    art.original = hasSourceIcon;
    art.name = L"Riox — " + wide(s.window.app);
    remoteTasks::syncGroup(id);
  }
  void update(bool, bool changed) override {
    if (changed || !s.pixels) {
      preview.reset();
      nextPreview = 0;
    }
    auto text = wide(title());
    if (GetWindowTextLengthW(h) != int(text.size()) || changed)
      SetWindowTextW(h, text.c_str());
    else {
      wchar_t prior[5000] = {};
      GetWindowTextW(h, prior, 5000);
      if (text != prior)
        SetWindowTextW(h, text.c_str());
    }
    if (changed && !IsZoomed(h)) {
      adjusting = true;
      KillTimer(h, 1);
      RECT r = {0, 0, LONG(s.window.width), LONG(s.window.height) + bar};
      AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
      SetWindowPos(
          h, nullptr, 0, 0,
          std::min<LONG>(r.right - r.left, GetSystemMetrics(SM_CXSCREEN)),
          std::min<LONG>(r.bottom - r.top, GetSystemMetrics(SM_CYSCREEN)),
          SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
      adjusting = false;
    }
    if (!IsWindowVisible(h)) {
      if (taskId.empty()) bindTask();
      ShowWindow(h, SW_SHOWNOACTIVATE);
    }
    InvalidateRect(h, nullptr, FALSE);
  }
};
} // namespace
