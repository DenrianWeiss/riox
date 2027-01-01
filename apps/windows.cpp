#ifndef UNICODE
#define UNICODE
#endif
#define NOMINMAX
#include "network.hpp"
#include "pairing.hpp"
#include "sync_controls.hpp"
#include <algorithm>
#include <functional>
#include <sstream>
#include <optional>
#include <vector>
#include <windows.h>

#include <commdlg.h>
#include <filesystem>
#include <gdiplus.h>
#include <memory>
#include <shlobj.h>
#include <thread>

#include <dwmapi.h>
#include <commctrl.h>
#include "notifications/windows.hpp"
#include "windows_firewall.hpp"
#include "windows_connection.hpp"
namespace {
namespace fs = std::filesystem;

using W = std::wstring;
using Id = std::string;
enum {
  Devices = 101,
  Refresh,
  Mark,
  Search,
  Apps,
  Open,
  Fuse,
  NetworkHelp,
  Exit,
  Show,
  Settings,
  Quick,
  Share
};
enum { Complete = WM_APP + 1, TrayEvent, FirewallEvent };
HWND root, search, launcher, quickSearch;
W status;
Id selected;
Id peer() { return selected; }
riox::Items names, catalog;
std::set<Id> online, closed;
int generation = 0, page = -1, tab = 1;
bool editing = false;
std::wstring wide(const std::string &utf8) {
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                              (int)utf8.size(), nullptr, 0);
  std::wstring text(n, 0);
  if (n)
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                        (int)utf8.size(), text.data(), n);
  return text;
}
} // namespace
namespace {
fs::path icons();
}
#include "windows_icon.hpp"
#include "windows_view.hpp"
namespace {
std::map<std::string, std::unique_ptr<riox::Group>> groups;
fs::path imagePath(std::string id = peer()) {
  if (id.size() != 64 ||
      id.find_first_not_of("0123456789abcdef") != std::string::npos)
    return {};
  PWSTR local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    return {};
  auto path = fs::path(local) / L"riox" / L"badges" / (id + ".png");
  CoTaskMemFree(local);
  return path;
}
fs::path helpers() {
  wchar_t path[32768] = {};
  GetModuleFileNameW(nullptr, path, 32768);
  auto rootDir = fs::path(path).parent_path();
  // CMake build trees keep all three executables together.
  std::error_code ec;
  return fs::is_directory(rootDir / L"bin", ec) ? rootDir / L"bin" : rootDir;
}
fs::path icons() {
  return helpers() / L"badges";
}
void pickBadge() {
  auto path = imagePath();
  if (path.empty())
    return;
  const wchar_t *names[] = {L"device-desktop", L"device-laptop",
                            L"device-mobile",  L"device-tablet",
                            L"server",         L"cpu",
                            L"cloud",          L"router",
                            L"device-tv",      L"device-gamepad-2",
                            L"home",           L"building"};
  HMENU menu = CreatePopupMenu();
  for (size_t i = 0; i < std::size(names); i++)
    AppendMenu(menu, MF_STRING, i + 1, names[i]);
  AppendMenu(menu, MF_STRING, 20, L"选择图片…");
  AppendMenu(menu, MF_STRING, 21, L"恢复默认");
  RECT pos;
  POINT at{};
  GetCursorPos(&at);
  pos.left = at.x;
  pos.bottom = at.y;
  int choice = TrackPopupMenu(menu, TPM_RETURNCMD, pos.left, pos.bottom, 0,
                              root, nullptr);
  DestroyMenu(menu);
  if (!choice)
    return;
  std::error_code ec;
  if (choice == 21)
    fs::remove(path, ec);
  else {
    fs::path src;
    if (choice == 20) {
      wchar_t file[32768] = {};
      OPENFILENAMEW chooser{};
      chooser.lStructSize = sizeof chooser;
      chooser.hwndOwner = root;
      chooser.lpstrFilter = L"PNG / JPEG\0*.png;*.jpg;*.jpeg\0";
      chooser.lpstrFile = file;
      chooser.nMaxFile = 32768;
      chooser.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
      if (!GetOpenFileNameW(&chooser))
        return;
      src = file;
    } else
      src = icons() / (std::wstring(names[choice - 1]) + L".png");
    fs::create_directories(path.parent_path(), ec);
    Gdiplus::Bitmap image(src.c_str());
    Gdiplus::Bitmap scaled(96, 96, PixelFormat32bppARGB);
    const CLSID png = {0x557cf406,
                       0x1a04,
                       0x11d3,
                       {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    if (ec || image.GetLastStatus() != Gdiplus::Ok ||
        Gdiplus::Graphics(&scaled).DrawImage(&image, 0, 0, 96, 96) !=
            Gdiplus::Ok ||
        scaled.Save(path.c_str(), &png, nullptr) != Gdiplus::Ok) {
      status = L"无法保存标志";
      return;
    }
  }
  if (groups.count(peer()))
    for (auto &[id, v] : groups[peer()]->views)
      static_cast<WinView *>(v.get())->setBadge(imagePath());
  InvalidateRect(root, nullptr, FALSE);
}
#include "windows_state.hpp"
#include "windows_controls.hpp"
#include "windows_icons.hpp"
struct Question {
  W title, hint, answer;
};
INT_PTR CALLBACK inputProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_INITDIALOG) {
    auto q = (Question *)l;
    SetWindowLongPtrW(h, DWLP_USER, l);
    SetWindowTextW(h, q->title.c_str());
    SetDlgItemTextW(h, 202, q->hint.c_str());
    SetDlgItemTextW(h, IDOK, L"确定");
    SetDlgItemTextW(h, IDCANCEL, L"取消");
    return TRUE;
  }
  if (m == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
    if (LOWORD(w) == IDOK)
      ((Question *)GetWindowLongPtrW(h, DWLP_USER))->answer =
          windowText(GetDlgItem(h, 203));
    EndDialog(h, 0);
    return TRUE;
  }
  return FALSE;
}
W prompt(W title, W hint) {
  Question q{title, hint};
  DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), root,
                  inputProc, (LPARAM)&q);
  return q.answer;
}
#include "windows_share.hpp"
#include "notifications/windows_ui.hpp"
#include "windows_pair.hpp"
#include "windows_settings.hpp"
#include "windows_manager.hpp"
NOTIFYICONDATAW tray{};
bool trayReady = false;
UINT taskbarCreated;
void addTray() {
  tray.cbSize = sizeof tray;
  tray.hWnd = root;
  tray.uID = 1;
  tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  tray.uCallbackMessage = TrayEvent;
  tray.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
  wcscpy(tray.szTip, L"Riox");
  trayReady = Shell_NotifyIconW(NIM_ADD, &tray);
}
void quit() {
  bool live = false;
  for (auto &[id, g] : groups)
    live |= !g->views.empty();
  if (pref(L"confirm") && live &&
      MessageBoxW(root,
                  L"退出将断开所有融合窗口，远端应用会继续运行。是否退出？",
                  L"退出 Riox", MB_YESNO | MB_DEFBUTTON2) != IDYES)
    return;
  DestroyWindow(root);
}
void tick() {
  static ULONGLONG next = 0;
  auto now = GetTickCount64();
  bool poll = now >= next;
  if (poll)
    next = now + 300;
  bool update = false;
  std::vector<Id> ended;
  for (auto &[key, g] : groups) {
    auto size = g->views.size();
    auto error = g->lastError;
    g->tick([key = key] {
      auto view = std::make_unique<WinView>();
      view->setBadge(imagePath(key));
      view->configure(pref(L"ime", key), pref(L"resize", key),
                      pref(L"badges", key));
      return view;
    });
    if (!g->link->retry && !g->lastError.empty())
      ended.push_back(key);
    if (poll)
      for (auto &[id, v] : g->views) {
        auto view = static_cast<WinView *>(v.get());
        if (view->shownSeparated != view->separated) {
          view->shownSeparated = view->separated;
          update = true;
        }
        view->visibility();
        if (view->s.pixels && key == selected && page < 0 && !browsing &&
            !pref(L"list") && IsWindowVisible(root) && !IsIconic(root) &&
            view->nextPreview != 1 && view->nextPreview <= now) {
          view->nextPreview = 1;
          update = true;
        }
      }
    update |= size != g->views.size() || error != g->lastError;
  }
  for (auto &id : ended)
    fuse(id);
  if (poll)
    for (auto h : children)
      if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
        stopSharing();
        repaint();
        MessageBoxW(root,
                    L"共享服务已停止，请检查网络连接、发布权限和服务占用。",
                    L"Riox", MB_ICONWARNING);
        break;
      }
  if (update && page < 0)
    repaint();
}
void paint(HWND h) {
  PAINTSTRUCT ps;
  auto dc = BeginPaint(h, &ps);
  RECT rc{};
  GetClientRect(h, &rc);
  if (rc.right && rc.bottom) {
    auto mem = CreateCompatibleDC(dc);
    auto bitmap = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    auto old = SelectObject(mem, bitmap);
    {
      UI u(h, mem, rc.right, rc.bottom);
      if (h == launcher)
        applications(u, 24, 0, u.w - 48, true);
      else if (page < 0)
        manager(u);
      else
        settings(u);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bitmap);
    DeleteDC(mem);
  }
  EndPaint(h, &ps);
}
HWND searchBox(HWND h) {
  auto edit = CreateWindowExW(
      0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP, 0,
      0, 10, 10, h, (HMENU)Search, GetModuleHandleW(nullptr), nullptr);
  auto font = CreateFontW(-int(15 * scale(h)), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          L"Microsoft YaHei UI");
  SendMessageW(edit, WM_SETFONT, (WPARAM)font, TRUE);
  SendMessageW(edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索应用");
  return edit;
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_COPYDATA && h == root) {
    auto msg = reinterpret_cast<const COPYDATASTRUCT *>(l);
    if (!msg || !msg->lpData || !msg->cbData || msg->cbData > 256 ||
        msg->cbData % sizeof(wchar_t) ||
        (msg->dwData != remoteTasks::one && msg->dwData != remoteTasks::all && msg->dwData != remoteTasks::focus)) return FALSE;
    W key(static_cast<const wchar_t *>(msg->lpData), msg->cbData / sizeof(wchar_t));
    if (msg->dwData == remoteTasks::focus) {
      for (auto &[id, group] : groups)
        for (auto &[wid, view] : group->views)
          if (remoteTasks::key(*view) == key) {
            static_cast<WinView *>(view.get())->focus();
            return TRUE;
          }
      ShowWindow(root, SW_RESTORE);
      SetForegroundWindow(root);
      return TRUE;
    }
    for (auto &[id, group] : groups)
      if (group->detachTask([&](const riox::View &v) {
            return remoteTasks::key(v) == key;
          }, msg->dwData == remoteTasks::all)) {
        repaint();
        return TRUE;
      }
    return FALSE;
  }
  if (m == taskbarCreated && h == root) {
    addTray();
    return 0;
  }
  switch (m) {
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT:
    paint(h);
    return 0;
  case WM_SIZE:
    InvalidateRect(h, nullptr, FALSE);
    return 0;
  case WM_GETMINMAXINFO:
    if (h == root)
      ((MINMAXINFO *)l)->ptMinTrackSize = {LONG(900 * scale(h)),
                                           LONG(640 * scale(h))};
    return 0;
  case WM_DPICHANGED: {
    auto r = (RECT *)l;
    SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left,
                 r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
    return 0;
  }
  case WM_HOTKEY:
    showQuick();
    return 0;
  case WM_CLOSE:
    if (h == launcher || (!pref(L"close") && trayReady))
      ShowWindow(h, SW_HIDE);
    else
      quit();
    return 0;
  case WM_ACTIVATE:
    if (h == launcher && LOWORD(w) == WA_INACTIVE)
      ShowWindow(h, SW_HIDE);
    break;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONDBLCLK: {
    POINT pt{LONG(GET_X_LPARAM(l) / scale(h)),
             LONG(GET_Y_LPARAM(l) / scale(h))};
    auto &hits = targets[h];
    for (auto i = hits.rbegin(); i != hits.rend(); ++i)
      if (PtInRect(&i->box, pt)) {
        auto action = i->action;
        if (action && i->twice == (m == WM_LBUTTONDBLCLK)) {
          action();
          repaint();
        }
        break;
      }
    return 0;
  }
  case WM_SETCURSOR:
    if (LOWORD(l) == HTCLIENT) {
      POINT at{};
      GetCursorPos(&at);
      ScreenToClient(h, &at);
      at.x /= scale(h);
      at.y /= scale(h);
      for (auto &hit : targets[h])
        if (hit.action && PtInRect(&hit.box, at)) {
          SetCursor(LoadCursor(nullptr, IDC_HAND));
          return TRUE;
        }
    }
    break;
  case WM_MOUSEWHEEL: {
    POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    ScreenToClient(h, &pt);
    auto d = GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1;
    if (h == launcher)
      quickOffset += d;
    else if (page >= 0)
      settingsOffset = std::max(0, settingsOffset + 71 * d);
    else if (pt.x / scale(h) < 245)
      deviceOffset = std::max(0, deviceOffset + 68 * d);
    else if (pt.y / scale(h) < appTop)
      windowOffset += d;
    else
      gridOffset += d;
    repaint();
    return 0;
  }
  case WM_COMMAND:
    if (LOWORD(w) == Search && HIWORD(w) == EN_CHANGE) {
      gridOffset = quickOffset = 0;
      repaint();
    }
    if (LOWORD(w) == Fuse)
      fuse(selected);
    if (LOWORD(w) == Exit)
      quit();
    if (LOWORD(w) == Quick)
      showQuick();
    return 0;
  case TrayEvent:
    if (l == WM_LBUTTONUP)
      showManager();
    if (l == WM_RBUTTONUP) {
      switch (popup(root, {L"打开管理窗口", L"启动远程应用…", L"共享本机…",
                           L"设置", L"退出 Riox"})) {
      case 0:
        showManager();
        break;
      case 1:
        showQuick();
        break;
      case 2:
        pageTo(4);
        showManager();
        break;
      case 3:
        pageTo(0);
        showManager();
        break;
      case 4:
        quit();
        break;
      }
    }
    return 0;
  case IconsReady: {
    std::unique_ptr<AppArtwork> batch((AppArtwork *)l);
    artwork.icons.merge(batch->icons);
    repaint();
    return 0;
  }
  case FirewallEvent: {
    std::unique_ptr<firewall::State> state((firewall::State *)l);
    if (w != firewallGeneration)
      return 0;
    fw = std::move(*state);
    checking = false;
    if (getenv("RIOX_DEBUG")) {
      fprintf(stderr, "Firewall check: %s (%s)\n", utf8(fw.message).c_str(),
              fw.program.empty() ? "no program path checked" : "matched local daemon");
    }
    repaint();
    return 0;
  }
  case Complete: {
    std::unique_ptr<Reply> reply((Reply *)l);
    done(*reply);
    return 0;
  }
  case notices::Open:{
    std::unique_ptr<Id> key((Id*)l);
    if(names.count(*key)){ShowWindow(root,SW_RESTORE);SetForegroundWindow(root);choose(*key);if(!groups.count(*key))fuse(*key);}return 0;}
  case notices::Toast:{
    if(w){std::unique_ptr<notices::Note> n((notices::Note*)l);notices::removeOriginal(*n);}
    else{std::unique_ptr<notices::Alert> a((notices::Alert*)l);notices::show(*a);}
    return 0;}
  case WM_TIMER:
    if(w==101){
      notices::poll();
      if (IsWindowEnabled(root) && riox::pairing::listener.incoming()) pairDevice();
      return 0;
    }
    if (w == 99)
      tick();
    else
      request(Refresh);
    return 0;
  case WM_DESTROY:
    if (h == root) {
      Shell_NotifyIconW(NIM_DELETE, &tray);
      UnregisterHotKey(h, 1);
      stopSharing();
      PostQuitMessage(0);
    }
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  if (W(args).rfind(L"--detach", 0) == 0)
    return remoteTasks::dispatch(args);
  if (W(args).rfind(L"--focus-remote ", 0) == 0 && !remoteTasks::dispatch(args)) return 0;
  RoInitialize(RO_INIT_SINGLETHREADED);
  if (W(args) == L"--configure-firewall") {
    int result = firewall::configure();
    RoUninitialize();
    return result;
  }
  SetCurrentProcessExplicitAppUserModelID(L"Cirnobox.Riox.Manager");
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok)
    return 1;
  taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  WNDCLASSW cls{};
  cls.style = CS_DBLCLKS;
  cls.lpfnWndProc = proc;
  cls.hInstance = instance;
  cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
  cls.lpszClassName = L"CirnoboxRiox";
  cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassW(&cls);
  float f = GetDpiForSystem() / 96.f;
  int w = std::min(int(1180 * f), GetSystemMetrics(SM_CXSCREEN) - 24),
      ht = std::min(int(752 * f), GetSystemMetrics(SM_CYSCREEN) - 68);
  root = CreateWindowW(
      cls.lpszClassName, L"Riox", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
      CW_USEDEFAULT, CW_USEDEFAULT, w, ht, nullptr, nullptr, instance, nullptr);
  cls.lpszClassName = L"CirnoboxRioxLauncher";
  RegisterClassW(&cls);
  launcher =
      CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName,
                      L"Riox", WS_POPUP | WS_CLIPCHILDREN | WS_BORDER,
                      (GetSystemMetrics(SM_CXSCREEN) - int(640 * f)) / 2,
                      (GetSystemMetrics(SM_CYSCREEN) - int(496 * f)) / 2,
                      640 * f, 496 * f, nullptr, nullptr, instance, nullptr);
  if (!root || !launcher)
    return 1;
  search = searchBox(root);
  quickSearch = searchBox(launcher);
  hotkey();
  addTray();
  loadArtwork();
  request(Refresh);
  checkFirewall();
  SetTimer(root, 99, 16, nullptr);
  SetTimer(root, 100, 12000, nullptr);
  ShowWindow(root, show);
  notices::manager=root;
  notices::engine().setup();
  if(notices::engine().prefs.receive)notices::registerReceiver();
  if(notices::engine().prefs.send && notices::packaged())notices::permit();
  if(!notices::engine().prefs.setup)noticeWizard();
  notices::engine().start();
  SetTimer(root,101,1200,nullptr);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    bool quick = msg.hwnd == quickSearch || msg.hwnd == launcher;
    if (msg.message == WM_KEYDOWN &&
        (quick || msg.hwnd == root || msg.hwnd == search)) {
      if (msg.wParam == VK_ESCAPE) {
        if (quick)
          ShowWindow(launcher, SW_HIDE);
        else if (page >= 0)
          pageTo(-1);
        else if (browsing)
          browserMode(false);
        continue;
      }
      if (msg.wParam == 'F' && GetKeyState(VK_CONTROL) < 0) {
        if (!quick) {
          pageTo(-1);
          browserMode(false);
        }
        SetFocus(quick ? quickSearch : search);
        continue;
      }
      if (msg.wParam == VK_RETURN &&
          (msg.hwnd == search || msg.hwnd == quickSearch)) {
        auto v = filtered(msg.hwnd, tab);
        if (!v.empty())
          request(Open, v[0]);
        continue;
      }
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  groups.clear();
  DestroyWindow(launcher);
  Gdiplus::GdiplusShutdown(token);
  RoUninitialize();
  return 0;
}
