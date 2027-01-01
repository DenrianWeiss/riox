#define NOMINMAX
#define UNICODE
#include <windows.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
#include "windows_icon.hpp"
namespace fs = std::filesystem;
using W = std::wstring;
W wide(const std::string &s) { return {s.begin(), s.end()}; }
fs::path icons() { return "badges"; }
#include "../apps/windows_view.hpp"

int main() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  Gdiplus::GdiplusStartup(&token, &input, nullptr);
  SetCurrentProcessExplicitAppUserModelID(L"Cirnobox.Riox.Manager");
  {
    WinView views[3];
    std::wstring keys[3];
    for (int i = 0; i < 3; ++i) {
      auto &v = views[i];
      v.name = "Riox taskbar check";
      v.link = std::make_shared<riox::Link>();
      v.link->peer = std::string(64, i == 2 ? 'b' : 'a');
      riox::Surface s;
      s.window = {unsigned(i+1), "Editor", "RioxTest" + std::to_string(i), 360, 180, "Editor"};
      s.version = 1;
      auto bytes = std::make_shared<riox::Bytes>(riox::iconBytes, 255);
      for (int j = 0; j < riox::iconBytes; j += 4)
        (*bytes)[j] = (*bytes)[j+1] = 0;
      v.accept(s);
      if (v.hasSourceIcon || !v.appIcon()) return 6;
      auto fallback = riox::windowIconPixels(v.appIcon());
      auto generic = riox::windowIconPixels(LoadIconW(nullptr, IDI_APPLICATION));
      if (fallback.size()!=riox::iconBytes || generic.size()!=fallback.size()) return 7;
      // HICON round-trips quantize partially transparent edge pixels.
      int diff=0, opaque=0;
      for (int j=0;j<riox::iconBytes/2;j++) {
        auto d=std::abs(int(fallback[j])-generic[j]);
        if (generic[j/4*4+3]==0 && fallback[j/4*4+3]>0) return 9;
        diff+=d;
        if (j%4==3 && fallback[j]==255) ++opaque;
      }
      if (!opaque || diff > riox::iconBytes/2) return 10;
      s.icon = std::make_shared<riox::Bytes>(riox::iconBytes, 0);
      v.accept(s);
      if (v.hasSourceIcon || !v.appIcon()) return 8;
      s.icon = bytes;
      v.accept(s);
      HWND window = FindWindowW(L"CirnoboxRioxView", wide(v.title()).c_str());
      if (!window || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) ||
          !(GetWindowLongPtrW(window,GWL_EXSTYLE) & WS_EX_APPWINDOW))
        return 1;
      auto icon = (HICON)SendMessageW(window,WM_GETICON,ICON_BIG,0);
      auto pixels = riox::windowIconPixels(icon);
      if (pixels.size()!=riox::iconBytes || pixels[2]!=255 ||
          pixels[(100*riox::iconSide+100)*4+2]==255) return 2;
      IPropertyStore *props = nullptr;
      PROPVARIANT val{};
      if (FAILED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&props))) ||
          FAILED(props->GetValue(PKEY_AppUserModel_ID,&val)) || val.vt != VT_LPWSTR)
        return 3;
      keys[i] = val.pwszVal;
      PropVariantClear(&val);
      auto resource = [&](const PROPERTYKEY &key) {
        PROPVARIANT v{};
        props->GetValue(key, &v);
        W value = v.vt == VT_LPWSTR ? v.pwszVal : L"";
        PropVariantClear(&v);
        return value;
      };
      auto path = resource(PKEY_AppUserModel_RelaunchIconResource);
      if (path.size() < 6 || path.substr(path.size()-6) != L".ico,0" ||
          resource(PKEY_AppUserModel_RelaunchCommand).find(remoteTasks::key(v)) == W::npos ||
          resource(PKEY_AppUserModel_RelaunchDisplayNameResource).empty()) return 11;
      path.resize(path.size()-2);
      HICON groupIcon = nullptr;
      if (!ExtractIconExW(path.c_str(),0,&groupIcon,nullptr,1) || !groupIcon) return 12;
      auto groupPixels = riox::windowIconPixels(groupIcon);
      DestroyIcon(groupIcon);
      if (groupPixels.size()!=riox::iconBytes || groupPixels[2]!=255 || groupPixels[1]!=0)
        return 13;
      props->Release();
      ShowWindow(window,SW_MINIMIZE);
      v.focus();
      if (IsIconic(window)) return 4;
    }
    if (keys[0]!=keys[1] || keys[1]==keys[2]) return 5;
    if (getenv("RIOX_INSPECT_TASKBAR")) {
      auto until = GetTickCount64()+16000;
      while (GetTickCount64()<until) {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
          TranslateMessage(&msg);
          DispatchMessageW(&msg);
        }
        Sleep(20);
      }
    }
    std::cout << "Windows: 3 visible top-level windows, badge, grouping, restore OK\n";
  }
  Gdiplus::GdiplusShutdown(token);
  CoUninitialize();
}
