#pragma once
#include <objectarray.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace remoteTasks {
using Microsoft::WRL::ComPtr;
constexpr ULONG_PTR one = 0x525801, all = 0x525802, focus = 0x525803;
inline std::wstring key(const riox::View &v) {
  return wide("Cirnobox.Riox." + v.link->peer + "." +
              std::to_string(std::hash<std::string>{}(v.s.window.app)));
}

// Only a scoped application identifier reaches Explorer. Titles, addresses
// and remote paths are deliberately excluded from persisted shortcuts.
inline void publish(const std::wstring &shellId, const std::wstring &id) {
  wchar_t exe[32768]{};
  DWORD n = GetModuleFileNameW(nullptr, exe, 32768);
  if (!n || n >= 32768)
    return;
  ComPtr<ICustomDestinationList> list;
  ComPtr<IObjectCollection> tasks;
  ComPtr<IObjectArray> removed;
  UINT slots = 0;
  if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list))) ||
      FAILED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tasks))) ||
      FAILED(list->SetAppID(shellId.c_str())) ||
      FAILED(list->BeginList(&slots, IID_PPV_ARGS(&removed))))
    return;
  for (bool group : {false, true}) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPropertyStore> props;
    std::wstring args =
        (group ? L"--detach-all-remote " : L"--detach-remote ") + id;
    PROPVARIANT title{};
    title.vt = VT_LPWSTR;
    title.pwszVal =
        const_cast<LPWSTR>(group ? L"分离此应用的所有窗口" : L"分离当前窗口");
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link))) ||
        FAILED(link->SetPath(exe)) ||
        FAILED(link->SetArguments(args.c_str())) || FAILED(link.As(&props)) ||
        FAILED(props->SetValue(PKEY_Title, title)) || FAILED(props->Commit()) ||
        FAILED(tasks->AddObject(link.Get()))) {
      list->AbortList();
      return;
    }
  }
  if (FAILED(list->AddUserTasks(tasks.Get())) || FAILED(list->CommitList()))
    list->AbortList();
}

inline int dispatch(std::wstring args) {
  auto pos = args.find(L' ');
  if (pos == args.npos)
    return 1;
  auto op = args.substr(0, pos);
  auto id = args.substr(pos + 1);
  if ((op != L"--detach-remote" && op != L"--detach-all-remote" &&
       op != L"--focus-remote") ||
      id.rfind(L"Cirnobox.Riox.", 0) || id.size() > 128)
    return 1;
  COPYDATASTRUCT msg{op == L"--detach-remote"  ? one
                     : op == L"--focus-remote" ? focus
                                               : all,
                     DWORD(id.size() * sizeof(wchar_t)), id.data()};
  HWND wnd = nullptr;
  while ((wnd = FindWindowExW(nullptr, wnd, L"CirnoboxRiox", nullptr))) {
    DWORD_PTR result = 0;
    if (SendMessageTimeoutW(wnd, WM_COPYDATA, 0, (LPARAM)&msg, SMTO_ABORTIFHUNG,
                            1200, &result) &&
        result)
      return 0;
  }
  return 1;
}
} // namespace remoteTasks
