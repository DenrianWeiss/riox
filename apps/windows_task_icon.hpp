#pragma once
#include <fstream>
#include <map>
#include <string_view>
#include <shlobj.h>

// Explorer resolves the group separately from WM_GETICON. Only local,
// composited pixels and a generated filename are used for its icon resource.
namespace remoteTasks {
inline fs::path iconFile(HICON icon) {
  constexpr int n = riox::iconSide;
  auto pixels = riox::windowIconPixels(icon);
  if (pixels.size() != riox::iconBytes)
    return {};
  PWSTR folder = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder)))
    return {};
  auto dir = fs::path(folder) / L"Riox" / L"TaskIcons";
  CoTaskMemFree(folder);
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec)
    return {};
  auto hash = std::hash<std::string_view>{}(
      {reinterpret_cast<const char *>(pixels.data()), pixels.size()});
  auto path = dir / (L"v1-" + std::to_wstring(hash) + L".ico");
  constexpr int stride = (n + 31) / 32 * 4;
  constexpr DWORD imageSize =
      sizeof(BITMAPINFOHEADER) + riox::iconBytes + n * stride;
  if (fs::file_size(path, ec) == 22 + imageSize && !ec)
    return path;
  auto temp = path;
  temp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
  std::ofstream out(temp, std::ios::binary);
  if (!out)
    return {};
  auto put = [&](const auto &v) {
    out.write(reinterpret_cast<const char *>(&v), sizeof v);
  };
  // One 32-bit DIB with a bottom-up XOR bitmap and 1-bit AND mask.
  WORD header[] = {0, 1, 1, WORD(n | (n << 8)), 0, 1, 32};
  put(header);
  put(imageSize);
  put(DWORD(22));
  BITMAPINFOHEADER info{};
  info.biSize = sizeof info;
  info.biWidth = n;
  info.biHeight = n * 2;
  info.biPlanes = 1;
  info.biBitCount = 32;
  put(info);
  BYTE mask[n * stride]{};
  for (int y = n - 1; y >= 0; --y) {
    auto row = pixels.data() + y * n * 4;
    for (int x = 0; x < n; ++x) {
      auto p = row + x * 4;
      if (!p[3])
        mask[(n - 1 - y) * stride + x / 8] |= BYTE(128 >> (x % 8));
      else
        for (int c = 0; c < 3; ++c)
          p[c] = BYTE(std::min(255, (p[c] * 255 + p[3] / 2) / p[3]));
    }
    out.write(reinterpret_cast<char *>(row), n * 4);
  }
  put(mask);
  out.close();
  if (!out ||
      !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(temp.c_str());
    return {};
  }
  return path;
}

// Explorer keeps the group's first artwork across WM_SETICON calls.
// Keep the command key stable, but version the Shell group with its artwork.
inline W shellKey(const W &id, const W &image) {
  return image.empty() ? id
                       : id + L"." + fs::path(image).stem().wstring().substr(3);
}
inline void setGroup(HWND h, const W &id, const W &image, const W &name) {
  ComPtr<IPropertyStore> props;
  if (FAILED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&props))))
    return;
  auto set = [&](const PROPERTYKEY &key, const W &text) {
    PROPVARIANT v{};
    if (!text.empty()) {
      v.vt = VT_LPWSTR;
      v.pwszVal = const_cast<wchar_t *>(text.c_str());
    }
    return props->SetValue(key, v);
  };
  wchar_t exe[32768]{};
  auto n = GetModuleFileNameW(nullptr, exe, 32768);
  W cmd = id.empty() || !n || n >= 32768
              ? W{}
              : L"\"" + W(exe) + L"\" --focus-remote " + id;
  // Set relaunch properties before the explicit AppUserModelID.
  set(PKEY_AppUserModel_RelaunchCommand, cmd);
  set(PKEY_AppUserModel_RelaunchDisplayNameResource, name);
  set(PKEY_AppUserModel_RelaunchIconResource,
      image.empty() ? W{} : image + L",0");
  auto shellId = shellKey(id, image);
  if (FAILED(set(PKEY_AppUserModel_ID, shellId)))
    OutputDebugStringW(L"Riox: cannot group the remote taskbar window\n");
}

struct Artwork {
  W path, name, applied;
  bool original = false;
};
inline std::map<W, std::map<HWND, Artwork>> members;
inline void syncGroup(const W &id) {
  auto it = members.find(id);
  if (it == members.end())
    return;
  auto &group = it->second;
  if (group.empty()) {
    members.erase(it);
    return;
  }
  auto best = group.begin();
  for (auto i = group.begin(); i != group.end(); ++i)
    if (!i->second.path.empty() &&
        (best->second.path.empty() ||
         (!best->second.original && i->second.original)))
      best = i;
  auto &image = best->second.path;
  bool changed = false;
  for (auto &[window, art] : group) {
    if (!art.applied.empty() && art.applied == image)
      continue;
    setGroup(window, id, image, art.name);
    art.applied = image;
    changed = true;
  }
  if (changed)
    publish(shellKey(id, image), id);
}
inline void remove(HWND window, const W &id) {
  if (id.empty())
    return;
  members[id].erase(window);
  setGroup(window, {}, {}, {});
  syncGroup(id);
}
} // namespace remoteTasks
