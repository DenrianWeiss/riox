#define NOMINMAX
#include "audio_routes.hpp"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <endpointvolume.h>
#include <mmsystem.h>
#include <gdiplus.h>
#include <algorithm>
namespace riox::side {
static std::wstring wide(const std::string &s) {
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                              int(s.size()), nullptr, 0);
  std::wstring w(n, 0);
  if (n)
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()),
                        w.data(), n);
  return w;
}
static DWORD seq;
struct BoardGuard {
  ~BoardGuard() { CloseClipboard(); }
};
static std::map<std::string, UINT> formats() {
  return {{"text/plain", CF_UNICODETEXT},
          {"text/html", RegisterClipboardFormatW(L"HTML Format")},
          {"text/rtf", RegisterClipboardFormatW(L"Rich Text Format")},
          {"image/png", RegisterClipboardFormatW(L"PNG")},
          {"image/jpeg", RegisterClipboardFormatW(L"JFIF")},
          {"image/gif", RegisterClipboardFormatW(L"GIF")}};
}
static Bytes bitmap(bool png, const Bytes &b) {
  static ULONG_PTR token = []() {
    ULONG_PTR t = 0;
    Gdiplus::GdiplusStartupInput i;
    Gdiplus::GdiplusStartup(&t, &i, nullptr);
    return t;
  }();
  if (!token || b.empty())
    return {};
  IStream *source = nullptr, *dest = nullptr;
  Bytes out;
  ULONG n = 0;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &source)))
    return {};
  if (!png) {
    if (b.size() < sizeof(BITMAPINFOHEADER)) {
      source->Release();
      return {};
    }
    BITMAPINFOHEADER h;
    memcpy(&h, b.data(), sizeof(h));
    if (h.biSize < 40 || h.biSize > b.size() || h.biBitCount < 16 ||
        h.biBitCount > 32 || h.biClrUsed > 256 ||
        !Image::bounds(h.biWidth,
                       h.biHeight < 0 ? -int64_t(h.biHeight) : h.biHeight)) {
      source->Release();
      return {};
    }
    BITMAPFILEHEADER f{
        0x4d42, DWORD(sizeof(f) + b.size()), 0, 0,
        DWORD(sizeof(f) + h.biSize + 4 * h.biClrUsed +
              (h.biSize == 40 && h.biCompression == BI_BITFIELDS ? 12 : 0))};
    source->Write(&f, sizeof(f), &n);
  }
  source->Write(b.data(), DWORD(b.size()), &n);
  source->Seek({}, STREAM_SEEK_SET, nullptr);
  {
    Gdiplus::Bitmap image(source);
    if (Image::bounds(image.GetWidth(), image.GetHeight()) &&
        SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &dest))) {
      CLSID cls = {png ? 0x557cf400u : 0x557cf406u,
                   0x1a04,
                   0x11d3,
                   {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
      if (image.Save(dest, &cls, nullptr) == Gdiplus::Ok) {
        STATSTG st{};
        dest->Stat(&st, STATFLAG_NONAME);
        auto skip = png ? 14 : 0;
        if (st.cbSize.QuadPart > skip && st.cbSize.QuadPart < 64 * MiB) {
          LARGE_INTEGER pos{};
          pos.QuadPart = skip;
          dest->Seek(pos, STREAM_SEEK_SET, nullptr);
          out.resize(st.cbSize.QuadPart - skip);
          dest->Read(out.data(), DWORD(out.size()), &n);
          out.resize(n);
        }
      }
      dest->Release();
    }
  }
  source->Release();
  return out;
}
static Bytes block(UINT type) {
  auto h = GetClipboardData(type);
  auto n = GlobalSize(h);
  if (!n || n > 64 * MiB)
    return {};
  auto ptr = (uint8_t *)GlobalLock(h);
  if (!ptr)
    return {};
  Bytes b(ptr, ptr + n);
  GlobalUnlock(h);
  return b;
}
bool nativeRead(Clip &c) {
  auto count = GetClipboardSequenceNumber();
  if (count == seq || !OpenClipboard(nullptr))
    return false;
  BoardGuard guard;
  seq = count;
  if (IsClipboardFormatAvailable(RegisterClipboardFormatW(
          L"ExcludeClipboardContentFromMonitorProcessing")) ||
      IsClipboardFormatAvailable(RegisterClipboardFormatW(L"RioxOrigin")))
    return true;
  if (auto files = (HDROP)GetClipboardData(CF_HDROP)) {
    auto n = DragQueryFileW(files, 0xffffffff, nullptr, 0);
    if (n > 10000)
      return true;
    for (UINT i = 0; i < n; i++) {
      std::wstring path(32768, 0);
      path.resize(DragQueryFileW(files, i, path.data(), 32768));
      if (!path.empty())
        c.paths.emplace_back(path);
    }
    return true;
  }
  for (auto &[k, id] : formats()) {
    auto b = block(id);
    if (b.empty())
      continue;
    if (id == CF_UNICODETEXT) {
      auto w = (const wchar_t *)b.data();
      int n = int(wcsnlen(w, b.size() / 2));
      int len =
          WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
      Bytes utf(len);
      WideCharToMultiByte(CP_UTF8, 0, w, n, (char *)utf.data(), len, nullptr,
                          nullptr);
      b = std::move(utf);
    } else if (k == "text/html") {
      std::string s(b.begin(), b.end());
      auto a = s.find("<!--StartFragment-->"), z = s.find("<!--EndFragment-->");
      if (a != s.npos && z != s.npos && a + 20 <= z)
        b = Bytes(s.begin() + a + 20, s.begin() + z);
      else {
        auto start = s.find('<');
        if (start == s.npos)
          continue;
        b.erase(b.begin(), b.begin() + start);
      }
    }
    if (k.find("text/") == 0)
      while (!b.empty() && !b.back())
        b.pop_back();
    if (!b.empty())
      c.formats[k] = std::move(b);
  }
  if (!c.formats.count("image/png") && IsClipboardFormatAvailable(CF_DIB)) {
    auto b = bitmap(false, block(CF_DIB));
    if (!b.empty())
      c.formats["image/png"] = std::move(b);
  }
  return true;
}
static bool place(UINT id, const Bytes &b) {
  if (!id || b.empty())
    return false;
  auto h = GlobalAlloc(GMEM_MOVEABLE, b.size());
  if (!h)
    return false;
  auto p = GlobalLock(h);
  if (!p) {
    GlobalFree(h);
    return false;
  }
  memcpy(p, b.data(), b.size());
  GlobalUnlock(h);
  if (SetClipboardData(id, h))
    return true;
  GlobalFree(h);
  return false;
}
bool nativeWrite(const Clip &c) {
  thread_local auto owner =
      CreateWindowExW(0, L"STATIC", L"Riox", 0, 0, 0, 0, 0, HWND_MESSAGE,
                      nullptr, nullptr, nullptr);
  if (!owner || !OpenClipboard(owner))
    return false;
  BoardGuard guard;
  if (!EmptyClipboard())
    return false;
  bool ok = false;
  if (!c.paths.empty()) {
    DROPFILES files{};
    files.pFiles = sizeof(files);
    files.fWide = TRUE;
    Bytes b(sizeof(files));
    memcpy(b.data(), &files, sizeof(files));
    for (auto &p : c.paths) {
      auto s = p.wstring();
      auto u = (const uint8_t *)s.c_str();
      b.insert(b.end(), u, u + (s.size() + 1) * 2);
    }
    b.resize(b.size() + 2);
    ok = place(CF_HDROP, b);
  } else
    for (auto &[k, id] : formats()) {
      if (!c.formats.count(k))
        continue;
      auto b = c.formats.at(k);
      if (id == CF_UNICODETEXT) {
        auto text = wide(std::string(b.begin(), b.end()));
        auto p = (uint8_t *)text.c_str();
        b.assign(p, p + 2 * (text.size() + 1));
      } else if (k == "text/html") {
        std::string pre = "<html><body><!--StartFragment-->",
                    post = "<!--EndFragment--></body></html>";
        char header[256];
        auto make = [&](int a) {
          int i = a + int(pre.size()), j = i + int(b.size());
          return snprintf(
              header, sizeof(header),
              "Version:1.0\r\nStartHTML:%010d\r\nEndHTML:%"
              "010d\r\nStartFragment:%010d\r\nEndFragment:%010d\r\n",
              a, j + int(post.size()), i, j);
        };
        make(make(0));
        auto html = header + pre + std::string(b.begin(), b.end()) + post;
        b.assign(html.begin(), html.end());
        b.push_back(0);
      } else if (k == "text/rtf")
        b.push_back(0);
      ok = place(id, b) || ok;
      if (k == "image/png")
        place(CF_DIB, bitmap(true, b));
    }
  place(RegisterClipboardFormatW(L"RioxOrigin"), {1});
  seq = GetClipboardSequenceNumber();
  return ok;
}
bool confirm(const std::string &t, const std::string &m, bool remember) {
  auto key = wide(m);
  DWORD yes = 0, size = 4;
  auto path = L"Software\\Cirnobox\\Riox\\AudioConsent";
  if (remember &&
      !RegGetValueW(HKEY_CURRENT_USER, path, key.c_str(), RRF_RT_REG_DWORD,
                    nullptr, &yes, &size) &&
      yes)
    return true;
  if (MessageBoxW(nullptr, key.c_str(), wide(t).c_str(),
                  MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
    return false;
  if (remember && MessageBoxW(nullptr, L"记住此设备的整机声音授权？", L"Riox",
                              MB_YESNO | MB_DEFBUTTON2) == IDYES) {
    yes = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, path, key.c_str(), REG_DWORD, &yes,
                    sizeof(yes));
  }
  return true;
}
static WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
struct Speaker : Player {
  HWAVEOUT out = nullptr;
  WAVEHDR headers[6]{};
  Samples storage[6];
  Speaker() { waveOutOpen(&out, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL); }
  void write(const Samples &v) override {
    if (!out)
      return;
    for (int i = 0; i < 6; i++) {
      auto &h = headers[i];
      if (h.dwFlags & WHDR_INQUEUE)
        continue;
      if (!(h.dwFlags & WHDR_PREPARED)) {
        h.lpData = (char *)storage[i].data();
        h.dwBufferLength = sizeof(v);
        waveOutPrepareHeader(out, &h, sizeof(h));
      }
      storage[i] = v;
      waveOutWrite(out, &h, sizeof(h));
      break;
    }
  }
  ~Speaker() {
    if (out) {
      waveOutReset(out);
      for (auto &h : headers)
        waveOutUnprepareHeader(out, &h, sizeof(h));
      waveOutClose(out);
    }
  }
};
std::unique_ptr<Player> player() { return std::make_unique<Speaker>(); }
Outputs activeOutputs(const AudioApps &apps) {
  using Microsoft::WRL::ComPtr;
  struct Apartment {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() {
      if (SUCCEEDED(hr))
        CoUninitialize();
    }
  } apartment;
  Outputs result;
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDeviceCollection> endpoints;
  UINT count = 0;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                              IID_PPV_ARGS(&devices))) ||
      FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE,
                                         &endpoints)) ||
      FAILED(endpoints->GetCount(&count)))
    return {};
  std::map<DWORD, DWORD> parents;
  auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry))
      do {
        parents[entry.th32ProcessID] = entry.th32ParentProcessID;
      } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
  }
  for (UINT i = 0; i < count; ++i) {
    ComPtr<IMMDevice> device;
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    int n = 0;
    if (FAILED(endpoints->Item(i, &device)) ||
        FAILED(device->Activate(
            __uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
            reinterpret_cast<void **>(manager.GetAddressOf()))) ||
        FAILED(manager->GetSessionEnumerator(&sessions)) ||
        FAILED(sessions->GetCount(&n)))
      continue;
    for (int j = 0; j < n; ++j) {
      ComPtr<IAudioSessionControl> session;
      ComPtr<IAudioSessionControl2> details;
      AudioSessionState state{};
      DWORD pid = 0;
      if (FAILED(sessions->GetSession(j, &session)) ||
          FAILED(session->GetState(&state)) ||
          state != AudioSessionStateActive || FAILED(session.As(&details)) ||
          details->IsSystemSoundsSession() == S_OK ||
          FAILED(details->GetProcessId(&pid)) || pid == GetCurrentProcessId())
        continue;
      auto owner =
          audioOwner(pid, apps, [&](uint32_t p) { return parents[p]; });
      // WASAPI includes children already. Open only one tap for this tree.
      if (owner)
        result[{owner, 0}] = owner;
    }
  }
  return result;
}

struct Handler : IActivateAudioInterfaceCompletionHandler {
  std::atomic<ULONG> refs{1};
  HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  IAudioClient *audio = nullptr;
  ~Handler() {
    CloseHandle(ready);
    if (audio)
      audio->Release();
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **p) override {
    if (id == IID_IUnknown ||
        id == __uuidof(IActivateAudioInterfaceCompletionHandler) ||
        id == __uuidof(IAgileObject)) {
      *p = this;
      AddRef();
      return S_OK;
    }
    *p = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override {
    auto n = --refs;
    if (!n)
      delete this;
    return n;
  }
  HRESULT STDMETHODCALLTYPE
  ActivateCompleted(IActivateAudioInterfaceAsyncOperation *op) override {
    HRESULT hr;
    IUnknown *u = nullptr;
    if (SUCCEEDED(op->GetActivateResult(&hr, &u)) && SUCCEEDED(hr) && u) {
      u->QueryInterface(IID_PPV_ARGS(&audio));
      u->Release();
    }
    SetEvent(ready);
    return S_OK;
  }
};
struct Loop : Capture {
  IAudioClient *a = nullptr;
  IAudioCaptureClient *c = nullptr;
  IAudioEndpointVolume *volume = nullptr;
  std::thread thread;
  std::atomic<bool> quit{false};
  bool restore = false;
  HANDLE stopping = nullptr;
  HANDLE restored = nullptr;
  void releaseMute() {
    if (restore && volume) {
      volume->SetMute(FALSE, nullptr);
      restore = false;
    }
  }
  bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  bool start(DWORD pid, bool mute) {
    IMMDeviceEnumerator *e = nullptr;
    IMMDevice *dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                   CLSCTX_ALL, IID_PPV_ARGS(&e)))) {
      e->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
      e->Release();
    }
    if (dev) {
      if (!pid)
        dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void **)&a);
      if (mute)
        dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                      (void **)&volume);
      dev->Release();
    }
    if (pid) {
      struct Params {
        DWORD type, process, mode;
      } params{1, pid, 0};
      PROPVARIANT var{};
      var.vt = VT_BLOB;
      var.blob = {sizeof(params), (BYTE *)&params};
      Handler *h = new Handler;
      IActivateAudioInterfaceAsyncOperation *op = nullptr;
      if (SUCCEEDED(ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback",
                                                __uuidof(IAudioClient), &var, h,
                                                &op))) {
        if (WaitForSingleObject(h->ready, 3000) == WAIT_OBJECT_0) {
          a = h->audio;
          h->audio = nullptr;
        }
        op->Release();
      }
      h->Release();
    }
    if (!a ||
        FAILED(a->Initialize(AUDCLNT_SHAREMODE_SHARED,
                             AUDCLNT_STREAMFLAGS_LOOPBACK |
                                 AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                 AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                             1000000, 0, &fmt, nullptr)) ||
        FAILED(a->GetService(IID_PPV_ARGS(&c))) || FAILED(a->Start()))
      return false;
    if (volume) {
      auto id = std::to_wstring(GetCurrentProcessId());
      stopping = CreateEventW(nullptr, TRUE, FALSE,
                              (L"Local\\RioxStopAudio" + id).c_str());
      restored = CreateEventW(nullptr, TRUE, FALSE,
                              (L"Local\\RioxRestored" + id).c_str());
      BOOL prior = TRUE;
      if (stopping && restored &&
          WaitForSingleObject(stopping, 0) == WAIT_TIMEOUT &&
          SUCCEEDED(volume->GetMute(&prior)) && !prior) {
        ResetEvent(restored);
        restore = SUCCEEDED(volume->SetMute(TRUE, nullptr));
      }
    }
    thread = std::thread([this] {
      CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      while (!quit) {
        if (stopping && WaitForSingleObject(stopping, 0) == WAIT_OBJECT_0)
          break;
        UINT32 n = 0;
        DWORD flags;
        BYTE *p = nullptr;
        auto hr = c->GetBuffer(&p, &n, &flags, nullptr, nullptr);
        if (hr == S_OK) {
          if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
            std::vector<int16_t> zero(n * 2);
            push(zero.data(), zero.size());
          } else
            push((int16_t *)p, n * 2);
          c->ReleaseBuffer(n);
        } else
          std::this_thread::sleep_for(5ms);
      }
      if (restore) {
        releaseMute();
        SetEvent(restored);
      }
      CoUninitialize();
    });
    return true;
  }
  ~Loop() {
    quit = true;
    if (thread.joinable())
      thread.join();
    if (volume) {
      releaseMute();
      if (stopping)
        CloseHandle(stopping);
      if (restored)
        CloseHandle(restored);
      volume->Release();
    }
    if (c)
      c->Release();
    if (a) {
      a->Stop();
      a->Release();
    }
    if (com)
      CoUninitialize();
  }
};
std::unique_ptr<Capture> capture(uint32_t pid, bool mute) {
  auto loop = std::make_unique<Loop>();
  if (loop->start(pid, mute))
    return loop;
  return {};
}
} // namespace riox::side
