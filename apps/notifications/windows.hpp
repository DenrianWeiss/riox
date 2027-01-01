#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <appmodel.h>
#include <roapi.h>
#include <winstring.h>
// MinGW aliases WinRT boolean and byte. Avoid duplicate specializations.
#ifdef __MINGW32__
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.ui.notifications.h>
#include <windows.data.xml.dom.h>
#include <wrl/client.h>
#include <atomic>
#include "sync.hpp"
namespace notices {
using Microsoft::WRL::ComPtr;
using namespace ABI::Windows::UI::Notifications;
using namespace ABI::Windows::Data::Xml::Dom;
using Ws = std::wstring;
inline HWND manager;
constexpr UINT Open = WM_APP + 440, Toast = Open + 1;
fs::path folder() {
  wchar_t path[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
    return {};
  return fs::path(path) / L"cirnobox/Riox/notifications";
}
S protect(const S &data, bool encrypt) {
  if (data.empty())
    return {};
  DATA_BLOB blob{DWORD(data.size()), (BYTE *)data.data()}, out{};
  if (!(encrypt ? CryptProtectData(&blob, L"Riox", nullptr, nullptr, nullptr,
                                   CRYPTPROTECT_UI_FORBIDDEN, &out)
                : CryptUnprotectData(&blob, nullptr, nullptr, nullptr, nullptr,
                                     CRYPTPROTECT_UI_FORBIDDEN, &out)))
    return {};
  S result((char *)out.pbData, out.cbData);
  LocalFree(out.pbData);
  return result;
}
struct String {
  HSTRING h = nullptr;
  String() = default;
  explicit String(const Ws &w) {
    WindowsCreateString(w.data(), (UINT32)w.size(), &h);
  }
  ~String() { WindowsDeleteString(h); }
  S text() const {
    auto s = WindowsGetStringRawBuffer(h, nullptr);
    int len = WindowsGetStringLen(h);
    S result(
        WideCharToMultiByte(CP_UTF8, 0, s, len, nullptr, 0, nullptr, nullptr),
        0);
    WideCharToMultiByte(CP_UTF8, 0, s, len, result.data(), result.size(),
                        nullptr, nullptr);
    return result;
  }
};
inline Ws wideText(const S &s) {
  Ws w(MultiByteToWideChar(CP_UTF8, 0, s.data(), s.size(), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), s.size(), w.data(), w.size());
  return w;
}
inline Ws xml(const S &s) {
  Ws out;
  for (auto ch : wideText(s)) {
    if (ch == '&')
      out += L"&amp;";
    else if (ch == '<')
      out += L"&lt;";
    else if (ch == '>')
      out += L"&gt;";
    else if (ch >= 32 || ch == 10)
      out += ch;
  }
  return out;
}
template <class Arg, class Actual>
struct Event final
    : ABI::Windows::Foundation::ITypedEventHandler<ToastNotification *, Arg *> {
  using Handler =
      ABI::Windows::Foundation::ITypedEventHandler<ToastNotification *, Arg *>;
  std::atomic<ULONG> refs{1};
  S tag;
  explicit Event(S t) : tag(t) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
    if (id == IID_IUnknown || id == __uuidof(Handler) ||
        id == IID_IAgileObject) {
      *out = static_cast<Handler *>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override {
    auto n = --refs;
    if (!n)
      delete this;
    return n;
  }
  HRESULT STDMETHODCALLTYPE Invoke(IToastNotification *, Actual *arg) override {
    if constexpr (std::is_same_v<Actual, IInspectable>)
      engine().clicked(tag);
    else {
      ToastDismissalReason cause;
      if (arg && SUCCEEDED(arg->get_Reason(&cause)) &&
          cause == ToastDismissalReason_UserCanceled)
        engine().closed(tag);
    }
    return S_OK;
  }
};
struct Alert {
  S key, device;
  Note n;
};
inline bool packaged() {
  UINT32 count = 0;
  return GetCurrentPackageFullName(&count, nullptr) ==
         ERROR_INSUFFICIENT_BUFFER;
}
inline void registerReceiver() {
  if (packaged())
    return;
  HKEY k;
  if (RegCreateKeyExW(
          HKEY_CURRENT_USER,
          LR"(Software\Classes\AppUserModelId\Cirnobox.Riox.Manager)", 0,
          nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
    const wchar_t name[] = L"Riox";
    RegSetValueExW(k, L"DisplayName", 0, REG_SZ, (const BYTE *)name,
                   sizeof name);
    RegCloseKey(k);
  }
}
inline void show(const Alert &a) {
  static ComPtr<IToastNotifier> notifier;
  static std::map<S, ComPtr<IToastNotification>> visible;
  if (a.device.empty()) {
    auto it = visible.find(a.key);
    if (it != visible.end()) {
      notifier->Hide(it->second.Get());
      visible.erase(it);
    }
    return;
  }
  if (!notifier) {
    ComPtr<IToastNotificationManagerStatics> factory;
    if (FAILED(RoGetActivationFactory(
            String(L"Windows.UI.Notifications.ToastNotificationManager").h,
            IID_PPV_ARGS(&factory))))
      return;
    if (FAILED(factory->CreateToastNotifier(&notifier)) &&
        FAILED(factory->CreateToastNotifierWithId(
            String(L"Cirnobox.Riox.Manager").h, &notifier)))
      return;
  }
  Ws body = L"<toast><visual><binding template=\"ToastGeneric\"><text>" +
            xml(a.n.app) + L" — " + xml(a.device) + L"</text><text>" +
            xml(a.n.title) + L"</text><text>" + xml(a.n.body) +
            L"</text></binding></visual></toast>";
  ComPtr<IInspectable> instance;
  ComPtr<IXmlDocumentIO> io;
  ComPtr<IXmlDocument> doc;
  ComPtr<IToastNotificationFactory> factory;
  ComPtr<IToastNotification> toast;
  if (FAILED(RoActivateInstance(String(L"Windows.Data.Xml.Dom.XmlDocument").h,
                                &instance)) ||
      FAILED(instance.As(&io)) || FAILED(instance.As(&doc)) ||
      FAILED(io->LoadXml(String(body).h)) ||
      FAILED(RoGetActivationFactory(
          String(L"Windows.UI.Notifications.ToastNotification").h,
          IID_PPV_ARGS(&factory))) ||
      FAILED(factory->CreateToastNotification(doc.Get(), &toast)))
    return;
  EventRegistrationToken t{};
  auto gone =
      new Event<ToastDismissedEventArgs, IToastDismissedEventArgs>(a.key);
  auto click = new Event<IInspectable, IInspectable>(a.key);
  toast->add_Dismissed(gone, &t);
  gone->Release();
  toast->add_Activated(click, &t);
  click->Release();
  if (SUCCEEDED(notifier->Show(toast.Get())))
    visible[a.key] = toast;
}
void display(const S &tag, const S &device, const Note &n) {
  auto a = new Alert{tag, device, n};
  if (!PostMessageW(manager, Toast, 0, (LPARAM)a))
    delete a;
}
void withdraw(const S &tag) { display(tag, "", {}); }
void activate(const S &id, const Note &) {
  auto p = new S(id);
  if (!PostMessageW(manager, Open, 0, (LPARAM)p))
    delete p;
}
// WinRT listener interfaces absent in MinGW. Slots follow Windows.winmd.
#define RX_METHOD(name, ...)                                                   \
  virtual HRESULT STDMETHODCALLTYPE name(__VA_ARGS__) = 0
struct Text : IInspectable {
  RX_METHOD(value, HSTRING *);
};
template <class T> struct Vector : IInspectable {
  RX_METHOD(at, UINT, T **);
  RX_METHOD(size, UINT *);
};
struct Binding : IInspectable {
  RX_METHOD(a);
  RX_METHOD(b);
  RX_METHOD(c);
  RX_METHOD(d);
  RX_METHOD(e);
  RX_METHOD(texts, Vector<Text> **);
};
struct Visual : IInspectable {
  RX_METHOD(a);
  RX_METHOD(b);
  RX_METHOD(c);
  RX_METHOD(binding, HSTRING, Binding **);
};
struct Content : IInspectable {
  RX_METHOD(a);
  RX_METHOD(b);
  RX_METHOD(visual, Visual **);
};
struct Info : IInspectable {
  RX_METHOD(id, HSTRING *);
  RX_METHOD(aumid, HSTRING *);
  RX_METHOD(display, Text **);
};
struct UserNote : IInspectable {
  RX_METHOD(content, Content **);
  RX_METHOD(info, Info **);
  RX_METHOD(id, UINT *);
  RX_METHOD(when, INT64 *);
};
template <class T> struct Async : IInspectable {
  RX_METHOD(a);
  RX_METHOD(b);
  RX_METHOD(result, T *);
};
struct Listener : IInspectable {
  RX_METHOD(request, Async<int> **);
  RX_METHOD(status, int *);
  RX_METHOD(a);
  RX_METHOD(b);
  RX_METHOD(query, int, Async<Vector<UserNote> *> **);
  RX_METHOD(get, UINT, UserNote **);
  RX_METHOD(c);
  RX_METHOD(remove, UINT);
};
struct Factory : IInspectable {
  RX_METHOD(current, Listener **);
};
#undef RX_METHOD
inline ComPtr<Listener> listener() {
  constexpr GUID iid = {0xff6123cf,
                        0x4386,
                        0x4aa3,
                        {0xb7, 0x3d, 0xb8, 0x04, 0xe5, 0xb6, 0x3b, 0x23}};
  ComPtr<Factory> f;
  ComPtr<Listener> l;
  if (SUCCEEDED(RoGetActivationFactory(
          String(
              L"Windows.UI.Notifications.Management.UserNotificationListener")
              .h,
          iid, (void **)f.GetAddressOf())))
    f->current(&l);
  return l;
}
inline bool decode(UserNote *u, S &key, Note &n) {
  UINT id;
  INT64 when;
  ComPtr<Info> info;
  ComPtr<Text> name;
  ComPtr<Content> content;
  ComPtr<Visual> visual;
  ComPtr<Binding> b;
  ComPtr<Vector<Text>> list;
  String label, appId;
  UINT count = 0;
  if (!u || FAILED(u->id(&id)) || FAILED(u->when(&when)) ||
      FAILED(u->info(&info)) || !info || FAILED(info->display(&name)) ||
      !name || FAILED(name->value(&label.h)) || FAILED(u->content(&content)) ||
      !content || FAILED(content->visual(&visual)) || !visual ||
      FAILED(visual->binding(String(L"ToastGeneric").h, &b)) || !b ||
      FAILED(b->texts(&list)) || !list || FAILED(list->size(&count)))
    return false;
  info->aumid(&appId.h);
  if (appId.text() == "Cirnobox.Riox.Manager" ||
      riox::internalApp(label.text()))
    return false;
  n.app = label.text();
  key = std::to_string(id) + "/" + std::to_string(when);
  for (UINT i = 0; i < count && i < 32; i++) {
    ComPtr<Text> line;
    String s;
    if (SUCCEEDED(list->at(i, &line)) && line && SUCCEEDED(line->value(&s.h))) {
      if (i == 0)
        n.title = s.text();
      else
        n.body += (n.body.empty() ? "" : "\n") + s.text();
    }
  }
  return !n.title.empty() || !n.body.empty();
}
inline ComPtr<Async<int>> consent;
inline ComPtr<Async<Vector<UserNote> *>> operation;
inline void permit() {
#ifdef RIOX_IDENTITY_MSIX
  if (!packaged()) {
    if (MessageBoxW(
            manager,
            L"Windows 需要注册 Riox "
            L"的应用身份，才能请求读取通知。注册后请完全退出并重新打开 Riox。",
            L"允许注册 Riox？", MB_YESNO | MB_ICONQUESTION) != IDYES)
      return;
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    auto directory = fs::path(path).parent_path();
    GetSystemDirectoryW(path, MAX_PATH);
    auto exe =
        fs::path(path) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
    // Pass the installation directory as the working directory, never as script
    // text.
    Ws cmd =
        LR"cmd(powershell.exe -NoProfile -NonInteractive -Command "$ErrorActionPreference='Stop'; Add-AppxPackage -Path (Join-Path $PWD.Path 'bin\Riox.msix') -ExternalLocation $PWD.Path")cmd";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    DWORD result = 1;
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, directory.c_str(), &si,
                       &pi)) {
      CloseHandle(pi.hThread);
      WaitForSingleObject(pi.hProcess, 15000);
      GetExitCodeProcess(pi.hProcess, &result);
      CloseHandle(pi.hProcess);
    }
    MessageBoxW(manager,
                result ? L"请检查 Windows 应用安装权限和发行包签名。"
                       : L"请从托盘退出并重新打开 Riox 以完成通知授权。",
                result ? L"注册未完成" : L"已注册 Riox", MB_OK);
    return;
  }
#endif
  auto l = listener();
  if (!l || FAILED(l->request(&consent)))
    MessageBoxW(manager,
                L"系统未允许读取通知。请使用已注册应用身份的版本，并在 Windows "
                L"设置中允许 Riox 访问通知。接收功能仍可使用。",
                L"无法发送本机通知", MB_OK | MB_ICONINFORMATION);
}
inline void poll() {
  if (!engine().prefs.send) {
    operation.Reset();
    return;
  }
  if (consent) {
    int access = 0;
    auto hr = consent->result(&access);
    if (hr == HRESULT(0x8000000E))
      return;
    consent.Reset();
    if (FAILED(hr) || access != 1)
      MessageBoxW(manager,
                  L"请在 Windows 设置中允许 Riox 读取通知，然后重新开启发送。",
                  L"通知访问未获授权", MB_OK);
  }
  auto l = listener();
  int status = 0;
  if (!l || FAILED(l->status(&status)) || status != 1) {
    engine().collect({});
    return;
  }
  if (!operation) {
    l->query(1, &operation);
    return;
  }
  ComPtr<Vector<UserNote>> items;
  auto result = operation->result(&items);
  if (result == HRESULT(0x8000000E))
    return;
  operation.Reset();
  if (!items)
    return;
  UINT count = 0;
  items->size(&count);
  Snapshot rows;
  for (UINT i = 0; i < count && i < 512; i++) {
    ComPtr<UserNote> entry;
    S key;
    Note n;
    if (SUCCEEDED(items->at(i, &entry)) && decode(entry.Get(), key, n))
      rows[key] = n;
  }
  engine().collect(std::move(rows));
}
void dismissLocal(const Note &n) {
  auto p = new Note(n);
  if (!PostMessageW(manager, Toast, 1, (LPARAM)p))
    delete p;
}
inline void removeOriginal(const Note &n) {
  auto l = listener();
  if (!l)
    return;
  std::lock_guard<std::mutex> guard(engine().mutex);
  for (auto &[key, item] : engine().local)
    if (item == n) {
      UINT id = std::stoul(key);
      ComPtr<UserNote> current;
      Note now;
      S k;
      if (SUCCEEDED(l->get(id, &current)) && decode(current.Get(), k, now) &&
          key == k && n.app == now.app && n.title == now.title &&
          n.body == now.body)
        l->remove(id);
      break;
    }
}
} // namespace notices
