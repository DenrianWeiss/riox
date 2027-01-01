#pragma once
// Fetch artwork from locally enumerated AppsFolder items. Never resolve a
// network-provided string as a Shell path.
struct AppArtwork {
  std::map<Id, riox::Bytes> icons;
};
AppArtwork artwork;
constexpr UINT IconsReady = WM_APP + 6;
void loadArtwork() {
  auto window = root;
  std::thread([window] {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
      return;
    {
      using Microsoft::WRL::ComPtr;
      ComPtr<IShellItem> folder;
      ComPtr<IEnumShellItems> items;
      auto result = std::make_unique<AppArtwork>();
      auto publish = [&] {
        if (!result->icons.empty() &&
            PostMessageW(window, IconsReady, 0, (LPARAM)result.get()))
          result.release();
        result = std::make_unique<AppArtwork>();
      };
      if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT,
                                         nullptr, IID_PPV_ARGS(&folder))) &&
          SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems,
                                          IID_PPV_ARGS(&items)))) {
        ComPtr<IShellItem> item;
        int count = 0;
        while (count < 512 &&
               items->Next(1, item.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
          PWSTR name = nullptr;
          if (FAILED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &name)))
            continue;
          auto id = utf8(name);
          CoTaskMemFree(name);
          PIDLIST_ABSOLUTE pidl = nullptr;
          if (FAILED(SHGetIDListFromObject(item.Get(), &pidl)))
            continue;
          SHFILEINFOW info{};
          SHGetFileInfoW((LPCWSTR)pidl, 0, &info, sizeof info,
                         SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON);
          CoTaskMemFree(pidl);
          if (info.hIcon) {
            auto pixels = riox::windowIconPixels(info.hIcon);
            DestroyIcon(info.hIcon);
            if (!pixels.empty())
              result->icons.emplace(id, std::move(pixels));
            if (++count % 8 == 0)
              publish();
          }
        }
      }
      publish();
    }
    CoUninitialize();
  }).detach();
}
// Let User32 apply the icon mask and alpha against the painted surface.
bool paintIcon(UI &u, HICON icon, int x, int y, int size) {
  float f = scale(u.h);
  auto dc = u.g.GetHDC();
  if (!dc)
    return false;
  bool ok = DrawIconEx(dc, x * f, y * f, icon, size * f, size * f, 0, nullptr,
                       DI_NORMAL);
  u.g.ReleaseHDC(dc);
  return ok;
}
bool drawIcon(UI &u, const Id &id, int x, int y) {
  if (remoteArtwork && remoteArtwork->count(id)) {
    const auto &tile = remoteArtwork->at(id);
    constexpr int side = riox::artworkSide;
    Gdiplus::Bitmap image(side, side, side * 4, PixelFormat32bppPARGB,
        reinterpret_cast<BYTE *>(const_cast<char *>(tile.data())));
    auto saved = u.g.Save();
    u.g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    u.g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    auto rc = u.g.DrawImage(&image, x, y, 46, 46);
    u.g.Restore(saved);
    return rc == Gdiplus::Ok;
  }
  auto it = artwork.icons.find(id);
  if (it == artwork.icons.end())
    return false;
  Gdiplus::Bitmap bitmap(riox::iconSide, riox::iconSide, riox::iconSide * 4,
                         PixelFormat32bppPARGB, it->second.data());
  auto state = u.g.Save();
  u.g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
  u.g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
  auto result = u.g.DrawImage(&bitmap, x, y, 46, 46);
  u.g.Restore(state);
  return result == Gdiplus::Ok;
}
