#include "core.hpp"
#include <windows.h>
#include "windows_icon.hpp"

#include <memory>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
namespace riox {
namespace {
struct Apartment {
  Apartment() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
      throw std::runtime_error("COM unavailable");
  }
  ~Apartment() { CoUninitialize(); }
};
std::string text(IShellItem *item, SIGDN kind) {
  PWSTR wide = nullptr;
  if (FAILED(item->GetDisplayName(kind, &wide)))
    return {};
  int n =
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
  std::string result(n, 0);
  if (n)
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, result.data(), n, nullptr,
                        nullptr);
  CoTaskMemFree(wide);
  if (n)
    result.pop_back();
  return result;
}
Bytes artworkFor(IShellItem *item) {
  // Ask the Shell for the app icon, never a document thumbnail.
  IShellItemImageFactory *factory = nullptr;
  if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&factory)))) {
    HBITMAP bitmap = nullptr;
    auto hr = factory->GetImage({artworkSide, artworkSide},
        static_cast<SIIGBF>(SIIGBF_ICONONLY | SIIGBF_SCALEUP), &bitmap);
    factory->Release();
    if (SUCCEEDED(hr) && bitmap) {
      BITMAP bm{};
      BITMAPINFO info{};
      auto &h = info.bmiHeader;
      h.biSize = sizeof h;
      h.biWidth = artworkSide;
      h.biHeight = -artworkSide;
      h.biPlanes = 1;
      h.biBitCount = 32;
      Bytes pixels(artworkBytes);
      auto dc = CreateCompatibleDC(nullptr);
      bool ok = dc && GetObjectW(bitmap, sizeof bm, &bm) &&
          bm.bmWidth == artworkSide && bm.bmHeight == artworkSide &&
          GetDIBits(dc, bitmap, 0, artworkSide, pixels.data(), &info,
                    DIB_RGB_COLORS) == artworkSide;
      if (dc) DeleteDC(dc);
      DeleteObject(bitmap);
      if (ok)
        for (size_t i = 3; i < pixels.size(); i += 4)
          if (pixels[i]) {
            trimIconFrame(pixels, artworkSide);
            return pixels;
          }
    }
  }
  PIDLIST_ABSOLUTE pidl = nullptr;
  if (FAILED(SHGetIDListFromObject(item, &pidl)))
    return {};
  SHFILEINFOW info{};
  SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &info, sizeof info,
                 SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON);
  CoTaskMemFree(pidl);
  auto pixels = windowIconPixels(info.hIcon, artworkSide);
  if (info.hIcon) DestroyIcon(info.hIcon);
  return pixels;
}
bool brokenShortcut(IShellItem *item) {
  IShellLinkW *link = nullptr;
  if (FAILED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&link))))
    return false;
  wchar_t path[MAX_PATH]{};
  auto hr = link->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH);
  link->Release();
  // Packaged apps, environment strings and offline volumes are not broken links.
  if (hr != S_OK || path[1] != ':' || path[2] != L'\\' || wcschr(path, L'%') ||
      wcslen(path) >= MAX_PATH - 1)
    return false;
  wchar_t drive[] = {path[0], L':', L'\\', 0};
  if (GetDriveTypeW(drive) != DRIVE_FIXED ||
      GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
    return false;
  auto error = GetLastError();
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}
Items scan(const std::string &target, const Policy *icons = nullptr) {
  Apartment com;
  IShellItem *folder = nullptr;
  if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr,
                                  IID_PPV_ARGS(&folder))))
    throw std::runtime_error("AppsFolder unavailable");
  IEnumShellItems *items = nullptr;
  HRESULT hr =
      folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items));
  folder->Release();
  if (FAILED(hr))
    throw std::runtime_error("cannot enumerate applications");
  Items apps;
  bool launched = false;
  IShellItem *item = nullptr;
  while (items->Next(1, &item, nullptr) == S_OK) {
    auto id = text(item, SIGDN_PARENTRELATIVEPARSING);
    auto name = text(item, SIGDN_NORMALDISPLAY);
    SFGAOF flags = 0;
    const bool hidden = SUCCEEDED(item->GetAttributes(SFGAO_HIDDEN, &flags)) &&
                        (flags & SFGAO_HIDDEN);
    if (hidden || maintenanceApp(id, name) || brokenShortcut(item) || id.empty() || name.empty() || internalApp(id) || internalApp(name) || mappedApp(id, name) ||
        internalApp(text(item, SIGDN_FILESYSPATH))) {
      item->Release();
      continue;
    }
    if (icons) {
      if (!name.empty() && icons->publishes(id)) {
        auto pixels = artworkFor(item);
        if (pixels.size() == artworkBytes)
          apps.emplace(id, std::string(reinterpret_cast<const char *>(pixels.data()),
                                       pixels.size()));
      }
      item->Release();
      if (apps.size() == 512)
        break;
      continue;
    }
    if (!id.empty() && !name.empty() && apps.emplace(id, name).second &&
        id == target) {
      PIDLIST_ABSOLUTE pidl = nullptr;
      if (SUCCEEDED(SHGetIDListFromObject(item, &pidl))) {
        SHELLEXECUTEINFOW op{};
        op.cbSize = sizeof(op);
        op.fMask = SEE_MASK_IDLIST | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        op.lpIDList = pidl;
        op.nShow = SW_SHOWNORMAL;
        launched = ShellExecuteExW(&op);
        CoTaskMemFree(pidl);
      }
    }
    item->Release();
  }
  items->Release();
  if (!target.empty() && !launched)
    throw std::runtime_error("application launch failed");
  return apps;
}
} // namespace
// Use only package IDs obtained locally from the hosted process.
Bytes packagedArtwork(const std::string &id) {
  if (id.empty() || id.find('!') == std::string::npos ||
      id.find_first_of("\\/:") != std::string::npos)
    return {};
  wchar_t name[256]{};
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, name, 256))
    return {};
  std::wstring path = L"shell:AppsFolder\\";
  path += name;
  IShellItem *item = nullptr;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
    return {};
  auto result = artworkFor(item);
  item->Release();
  return result;
}
Items localIcons(const Policy &policy) { return scan({}, &policy); }
Items localApps() { return scan({}); }
void startLocal(const std::string &id) { scan(id); }
} // namespace riox

#include "appdirs.hpp"
namespace riox {
std::string appIdentity(const fs::path &p) { return p.u8string(); }
void openProgram(const fs::path &p) {
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(p.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                      p.parent_path().c_str(), &si, &pi))
    throw std::runtime_error("cannot open program");
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
}
} // namespace riox
