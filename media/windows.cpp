#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "fusion.hpp"
#include "windows_icon.hpp"
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <appmodel.h>
#include <d3d11.h>
#include <roapi.h>
#include <winstring.h>
#ifdef __MINGW32__
// MinGW defines boolean and BYTE identically, duplicating an unused
// specialization.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <wrl/client.h>
#include <algorithm>
#include <iostream>
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice *,
                                                               IInspectable **);
namespace riox {
Bytes packagedArtwork(const std::string &id);
using Microsoft::WRL::ComPtr;
namespace cap = ABI::Windows::Graphics::Capture;
namespace dx = ABI::Windows::Graphics::DirectX;
using Size = ABI::Windows::Graphics::SizeInt32;
// This COM implementation is external. Internal linkage permits invalid
// devirtualization.
struct Access : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void **) = 0;
};
namespace {
static const GUID accessID = {0xa9b3d012,
                              0x3df2,
                              0x4ee3,
                              {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}};
template <class T> bool factory(const wchar_t *name, ComPtr<T> &out) {
  HSTRING s = nullptr;
  if (FAILED(WindowsCreateString(name, UINT32(wcslen(name)), &s)))
    return false;
  HRESULT hr = RoGetActivationFactory(s, IID_PPV_ARGS(out.GetAddressOf()));
  WindowsDeleteString(s);
  return SUCCEEDED(hr);
}
template <class T> void release(ComPtr<T> &p) {
  ComPtr<ABI::Windows::Foundation::IClosable> closer;
  if (p && SUCCEEDED(p.As(&closer)))
    closer->Close();
  p.Reset();
}
struct Stream {
  ComPtr<cap::IDirect3D11CaptureFramePool> pool;
  ComPtr<cap::IGraphicsCaptureSession> session;
  ComPtr<ID3D11Texture2D> staging;
  Image last;
  Size size{};
  ~Stream() {
    release(session);
    release(pool);
  }
};
std::string utf8(const wchar_t *wide) {
  int n =
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
  if (!n)
    return {};
  std::string text(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), n, nullptr, nullptr);
  text.pop_back();
  return text;
}
HWND handle(Id id) { return reinterpret_cast<HWND>(uintptr_t(uint32_t(id))); }
// A hosted UWP window belongs to ApplicationFrameHost. Its CoreWindow
// supplies the packaged identity, but capture/input still target the frame.
struct HostedApp {
  DWORD host, audioPid = 0;
  std::string id, process;
};
BOOL CALLBACK findCoreWindow(HWND child, LPARAM data) {
  auto &app = *reinterpret_cast<HostedApp *>(data);
  wchar_t cls[128]{};
  if (!GetClassNameW(child, cls, 128) || wcscmp(cls, L"Windows.UI.Core.CoreWindow"))
    return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(child, &pid);
  if (!pid || pid == app.host) return TRUE;
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return TRUE;
  wchar_t id[256]{}, path[32768]{};
  UINT32 len = 256;
  DWORD size = 32768;
  bool valid = GetApplicationUserModelId(process, &len, id) == ERROR_SUCCESS &&
               wcschr(id, L'!') && QueryFullProcessImageNameW(process, 0, path, &size);
  CloseHandle(process);
  if (!valid) return TRUE;
  app.audioPid = pid;
  app.id = utf8(id);
  auto base = wcsrchr(path, L'\\');
  app.process = utf8(base ? base + 1 : path);
  return FALSE;
}
Window inspect(HWND hwnd) {
  if (!IsWindowVisible(hwnd) || IsIconic(hwnd) ||
      GetAncestor(hwnd, GA_ROOT) != hwnd || hwnd == GetShellWindow() ||
      (GetWindowLongPtr(hwnd, GWL_EXSTYLE) &
       (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)))
    return {};
  DWORD pid = 0, affinity = 0, cloaked = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (!pid || pid == GetCurrentProcessId() ||
      (GetWindowDisplayAffinity(hwnd, &affinity) && affinity))
    return {};
  DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
  if (cloaked)
    return {};
  wchar_t title[2049] = {}, path[32768] = {}, cls[256] = {};
  if (!GetWindowTextW(hwnd, title, 2049) || !GetClassNameW(hwnd, cls, 256))
    return {};
  if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Progman") ||
      !wcscmp(cls, L"WorkerW") || !wcsncmp(cls, L"CirnoboxRiox", 12))
    return {};
  RECT r;
  if (!GetClientRect(hwnd, &r) || r.right <= 0 || r.bottom <= 0)
    return {};
  auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process)
    return {};
  DWORD length = 32768;
  bool ok = QueryFullProcessImageNameW(process, 0, path, &length);
  CloseHandle(process);
  if (!ok)
    return {};
  auto base = wcsrchr(path, L'\\');
  base = base ? base + 1 : path;
  if (!_wcsicmp(base, L"Riox.exe") || !_wcsicmp(base, L"LockApp.exe") ||
      !_wcsicmp(base, L"LogonUI.exe") ||
      !_wcsicmp(base, L"ShellExperienceHost.exe"))
    return {};
  if (!_wcsicmp(base, L"ApplicationFrameHost.exe")) {
    HostedApp app{pid, 0, {}, {}};
    EnumChildWindows(hwnd, findCoreWindow, reinterpret_cast<LPARAM>(&app));
    // A suspended or transitioning frame cannot be attributed safely.
    if (app.id.empty()) return {};
    return {uint64_t(app.audioPid) << 32 | uint32_t(uintptr_t(hwnd)), app.id,
            utf8(title), unsigned(r.right), unsigned(r.bottom), app.process,
            utf8(path)};
  }
  return {uint64_t(pid) << 32 | uint32_t(uintptr_t(hwnd)),
          utf8(path),
          utf8(title),
          unsigned(r.right),
          unsigned(r.bottom),
          utf8(base)};
}
bool same(const Window &w) {
  auto t = inspect(handle(w.id));
  return t.id == w.id && t.width == w.width && t.height == w.height &&
         t.title == w.title && t.app == w.app;
}
class WinDesktop : public Desktop {
  ComPtr<ID3D11Device> gpu;
  ComPtr<ID3D11DeviceContext> ctx;
  ComPtr<dx::Direct3D11::IDirect3DDevice> device;
  ComPtr<IGraphicsCaptureItemInterop> create;
  ComPtr<cap::IDirect3D11CaptureFramePoolStatics2> pools;
  std::map<Id, Stream> sessions;
  std::set<int> keys, buttons;
  bool ro = false;
  void prepare() {
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED)))
      return;
    ro = true;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &gpu, nullptr, &ctx)))
      return;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IInspectable> unknown;
    if (FAILED(gpu.As(&dxgi)) ||
        FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &unknown)) ||
        FAILED(unknown.As(&device)))
      return;
    factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", create);
    factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", pools);
  }
  Image captureGPU(const Window &w, Stream &s) {
    HWND hwnd = handle(w.id);
    if (!s.session) {
      ComPtr<cap::IGraphicsCaptureItem> item;
      if (FAILED(create->CreateForWindow(hwnd,
                                         IID_PPV_ARGS(item.GetAddressOf()))) ||
          FAILED((item->get_Size(&s.size))) ||
          !Image::bounds(s.size.Width, s.size.Height) ||
          FAILED((pools->CreateFreeThreaded(
              device.Get(), dx::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2,
              s.size, &s.pool))) ||
          FAILED((s.pool->CreateCaptureSession(item.Get(), &s.session))) ||
          FAILED((s.session->StartCapture())))
        return {};
    }
    ComPtr<cap::IDirect3D11CaptureFrame> frame;
    for (int n = 0; n < (s.last.valid() ? 1 : 40); n++) {
      if (FAILED((s.pool->TryGetNextFrame(&frame))))
        return {};
      if (frame)
        break;
      if (!s.last.valid())
        Sleep(5);
    }
    if (!frame)
      return s.last;
    Size size;
    ComPtr<dx::Direct3D11::IDirect3DSurface> surface;
    ComPtr<Access> access;
    ComPtr<ID3D11Texture2D> src;
    if (FAILED((frame->get_ContentSize(&size))) || size.Width != s.size.Width ||
        size.Height != s.size.Height ||
        FAILED((frame->get_Surface(&surface))) ||
        FAILED((surface->QueryInterface(accessID,
                                        (void **)access.GetAddressOf()))) ||
        FAILED((access->GetInterface(IID_PPV_ARGS(src.GetAddressOf())))))
      return {};
    RECT bounds;
    POINT pt{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds,
                                     sizeof bounds)) ||
        !ClientToScreen(hwnd, &pt))
      return {};
    int x = pt.x - bounds.left, y = pt.y - bounds.top;
    if (x < 0 || y < 0 || x + int(w.width) > size.Width ||
        y + int(w.height) > size.Height)
      return {};
    if (!src)
      return {};
    D3D11_TEXTURE2D_DESC desc{};
    src->GetDesc(&desc);
    if (!s.staging) {
      desc.Usage = D3D11_USAGE_STAGING;
      desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      desc.MiscFlags = desc.BindFlags = 0;
      if (FAILED((gpu->CreateTexture2D(&desc, nullptr, &s.staging))))
        return {};
    }
    ctx->CopyResource(s.staging.Get(), src.Get());
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED((ctx->Map(s.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))))
      return {};
    Image out{w.width, w.height, Bytes(w.width * w.height * 4)};
    for (unsigned row = 0; row < w.height; row++)
      memcpy(&out.bgra[row * w.width * 4],
             (uint8_t *)mapped.pData + (row + y) * mapped.RowPitch + x * 4,
             w.width * 4);
    ctx->Unmap(s.staging.Get(), 0);
    s.last = out;
    return out;
  }
  static Image printClient(const Window &w) {
    HWND hwnd = handle(w.id);
    auto dc = GetDC(hwnd);
    if (!dc)
      return {};
    HDC mem = CreateCompatibleDC(dc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w.width;
    info.bmiHeader.biHeight = -int(w.height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void *bits = nullptr;
    auto bitmap =
        CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    Image image;
    if (mem && bitmap && bits) {
      auto prev = SelectObject(mem, bitmap);
      if (PrintWindow(hwnd, mem, PW_CLIENTONLY | 2)) {
        GdiFlush();
        auto p = (uint8_t *)bits;
        image = {w.width, w.height, Bytes(p, p + w.width * w.height * 4)};
      }
      SelectObject(mem, prev);
    }
    if (bitmap)
      DeleteObject(bitmap);
    if (mem)
      DeleteDC(mem);
    ReleaseDC(hwnd, dc);
    return image;
  }
  static void key(int v, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = v;
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) |
                    ((v >= 33 && v <= 46) ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &in, sizeof in);
  }
  static void button(int v, bool down) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = v == 1 ? (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP)
                    : v == 2
                        ? (down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP)
                        : (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
    SendInput(1, &in, sizeof in);
  }

public:
  WinDesktop() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    prepare();
  }
  ~WinDesktop() {
    reset();
    sessions.clear();
    pools.Reset();
    create.Reset();
    device.Reset();
    if (ro)
      RoUninitialize();
  }
  Bytes icon(const Window &w) override {
    HWND hwnd = handle(w.id);
    if (!w.hostPath.empty()) {
      auto pixels = packagedArtwork(w.app);
      if (!pixels.empty()) return pixels;
    }
    DWORD_PTR raw = 0;
    SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0,
                        SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &raw);
    if (!raw)
      raw = GetClassLongPtrW(hwnd, GCLP_HICON);
    if (!raw)
      raw = GetClassLongPtrW(hwnd, GCLP_HICONSM);
    HICON ico = (HICON)raw;
    if (!ico && w.hostPath.empty()) {
      wchar_t path[32768] = {};
      if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, w.app.c_str(), -1,
                               path, 32768) ||
          ExtractIconExW(path, 0, &ico, nullptr, 1) != 1)
        return {};
    }
    auto out = windowIconPixels(ico);
    if (!raw)
      DestroyIcon(ico);
    return out;
  }
  void discard(Id id) override { sessions.erase(id); }
  void reset() override {
    for (int v : keys)
      key(v, false);
    for (int b : buttons)
      button(b, false);
    keys.clear();
    buttons.clear();
  }
  std::vector<Window> list() override {
    std::vector<Window> windows;
    auto desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (desktop) {
      wchar_t name[128];
      DWORD size;
      if (GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof name,
                                    &size) &&
          !_wcsicmp(name, L"Default"))
        EnumWindows(
            [](HWND h, LPARAM data) -> BOOL {
              auto w = inspect(h);
              if (w.id)
                ((std::vector<Window> *)data)->push_back(w);
              return TRUE;
            },
            (LPARAM)&windows);
      CloseDesktop(desktop);
    }
    for (auto it = sessions.begin(); it != sessions.end();)
      if (std::none_of(windows.begin(), windows.end(),
                       [&](auto &w) { return w.id == it->first; }))
        it = sessions.erase(it);
      else
        ++it;
    return windows;
  }
  Image capture(const Window &w) override {
    if (!same(w))
      return {};
    Image result;
    if (device && pools && create && !getenv("RIOX_PRINTWINDOW")) {
      auto &s = sessions[w.id];
      if (s.last.valid() && (s.last.w != w.width || s.last.h != w.height)) {
        sessions.erase(w.id);
        return {};
      }
      result = captureGPU(w, s);
    }
    if (!result.valid()) {
      sessions.erase(w.id);
      static bool logged = false;
      if (!logged) {
        std::cerr << "Using PrintWindow" << std::endl;
        logged = true;
      }
      result = printClient(w);
    }
    return same(w) ? result : Image{};
  }
  bool input(const Window &w, const Input &e) override {
    if (!same(w))
      return false;
    auto hwnd = handle(w.id);
    if (e.action == Close)
      return PostMessageW(hwnd, WM_CLOSE, 0, 0);
    if (e.action == Resize) {
      RECT r;
      if (!GetWindowRect(hwnd, &r))
        return false;
      return SetWindowPos(hwnd, nullptr, 0, 0, e.x + r.right - r.left - w.width,
                          e.y + r.bottom - r.top - w.height,
                          SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER |
                              SWP_ASYNCWINDOWPOS);
    }
    if (GetForegroundWindow() != hwnd) {
      if (e.action != Down)
        return false;
      if (SetForegroundWindow(hwnd)) {
        for (unsigned i = 0; i < 15 && GetForegroundWindow() != hwnd; i++)
          Sleep(10);
      }
      if (GetForegroundWindow() != hwnd) {
        if (getenv("RIOX_DEBUG"))
          std::cerr << "Windows refused foreground activation" << std::endl;
        return false;
      }
    }
    if (e.action == Commit) {
      INPUT seq[4]{};
      UINT n = 0;
      for (auto ch : utf16(e.value))
        for (auto flag : {0u, unsigned(KEYEVENTF_KEYUP)}) {
          auto &k = seq[n++];
          k.type = INPUT_KEYBOARD;
          k.ki.wScan = ch;
          k.ki.dwFlags = KEYEVENTF_UNICODE | flag;
        }
      return n && SendInput(n, seq, sizeof(INPUT)) == n;
    }
    if (e.action == KeyDown || e.action == KeyUp) {
      bool pressed = e.action == KeyDown;
      if (pressed)
        keys.insert(e.value);
      else if (!keys.erase(e.value))
        return false;
      key(e.value, pressed);
      return true;
    }
    POINT pt{pixel(e.x, w.width), pixel(e.y, w.height)};
    if (!ClientToScreen(hwnd, &pt))
      return false;
    if (e.action == Down) {
      for (unsigned i = 0;
           i < 20 && GetAncestor(WindowFromPoint(pt), GA_ROOT) != hwnd; i++)
        Sleep(20);
      if (GetForegroundWindow() != hwnd || !same(w))
        return false;
    }
    if (GetAncestor(WindowFromPoint(pt), GA_ROOT) != hwnd) {
      if (getenv("RIOX_DEBUG")) {
        char cls[256]{};
        GetClassNameA(GetAncestor(WindowFromPoint(pt), GA_ROOT), cls, sizeof cls);
        std::cerr << "Target occluded by " << cls << " at " << pt.x << "," << pt.y << " screen "
                  << GetSystemMetrics(SM_CXSCREEN) << "x"
                  << GetSystemMetrics(SM_CYSCREEN) << std::endl;
      }
      return false;
    }
    INPUT motion{};
    motion.type = INPUT_MOUSE;
    motion.mi.dwFlags =
        MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE | MOUSEEVENTF_VIRTUALDESK;
    motion.mi.dx = norm(pt.x - GetSystemMetrics(SM_XVIRTUALSCREEN) + 0.5,
                        GetSystemMetrics(SM_CXVIRTUALSCREEN));
    motion.mi.dy = norm(pt.y - GetSystemMetrics(SM_YVIRTUALSCREEN) + 0.5,
                        GetSystemMetrics(SM_CYVIRTUALSCREEN));
    if (!SendInput(1, &motion, sizeof motion)) {
      if (getenv("RIOX_DEBUG"))
        std::cerr << "Mouse motion refused " << GetLastError() << std::endl;
      return false;
    }
    POINT actual{};
    if (!GetCursorPos(&actual) ||
        GetAncestor(WindowFromPoint(actual), GA_ROOT) != hwnd || !same(w)) {
      if (getenv("RIOX_DEBUG"))
        std::cerr << "Pointer left window" << std::endl;
      return false;
    }
    if (e.action == Scroll) {
      INPUT in{};
      in.type = INPUT_MOUSE;
      in.mi.dwFlags = MOUSEEVENTF_WHEEL;
      in.mi.mouseData = e.value;
      SendInput(1, &in, sizeof in);
    }
    if (e.action == Down || e.action == Up) {
      bool press = e.action == Down;
      if (press)
        buttons.insert(e.value);
      else if (!buttons.erase(e.value))
        return false;
      button(e.value, press);
    }
    return true;
  }
};
} // namespace
std::unique_ptr<Desktop> desktop(const Options &) {
  return std::make_unique<WinDesktop>();
}
} // namespace riox
