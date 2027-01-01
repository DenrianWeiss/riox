#pragma once
// Persistent preferences and application history are local to the Windows
// account.
W utfKey(const Id &id, const W &key) {
  return id.empty() ? key : wide(id) + L"." + key;
}
Id utf8(const W &w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), w.size(), nullptr, 0,
                              nullptr, nullptr);
  Id s(n, 0);
  if (n)
    WideCharToMultiByte(CP_UTF8, 0, w.data(), w.size(), s.data(), n, nullptr,
                        nullptr);
  return s;
}
W windowText(HWND h) {
  W v(GetWindowTextLengthW(h) + 1, 0);
  v.resize(GetWindowTextW(h, v.data(), v.size()));
  return v;
}
constexpr auto prefs = L"Software\\Cirnobox\\Riox";
W readSetting(W key, W fallback = L"", LPCWSTR path = prefs) {
  DWORD n = 0;
  if (RegGetValueW(HKEY_CURRENT_USER, path, key.c_str(), RRF_RT_REG_SZ, nullptr,
                   nullptr, &n) ||
      n > 1048576)
    return fallback;
  W v(n / 2, 0);
  if (RegGetValueW(HKEY_CURRENT_USER, path, key.c_str(), RRF_RT_REG_SZ, nullptr,
                   v.data(), &n))
    return fallback;
  if (!v.empty())
    v.pop_back();
  return v;
}
void writeSetting(W key, W value, LPCWSTR path = prefs) {
  LSTATUS rc =
      value.empty()
          ? RegDeleteKeyValueW(HKEY_CURRENT_USER, path, key.c_str())
          : RegSetKeyValueW(HKEY_CURRENT_USER, path, key.c_str(), REG_SZ,
                            value.c_str(), (value.size() + 1) * 2);
  if (rc && rc != ERROR_FILE_NOT_FOUND)
    MessageBoxW(root, L"保存设置失败。", L"Riox", MB_ICONERROR);
}
int pref(W key, Id id = {}) {
  static const std::map<W, int> defaults = {
      {L"ime", 1},     {L"badges", 1}, {L"resize", 1}, {L"retry", 1},
      {L"confirm", 1}, {L"fps", 50},   {L"hotkey", 1}};
  W val = readSetting(utfKey(id, key));
  if (val.empty() && !id.empty())
    return pref(key);
  return val.empty() ? (defaults.count(key) ? defaults.at(key) : 0)
                     : _wtoi(val.c_str());
}
std::vector<Id> lines(const W &key) {
  std::wistringstream in(readSetting(key));
  W v;
  std::vector<Id> out;
  while (std::getline(in, v)) {
    if (!v.empty() && v.back() == 13)
      v.pop_back();
    if (!v.empty())
      out.push_back(utf8(v));
  }
  return out;
}
void remember(Id key, Id app, bool pin) {
  auto setting = utfKey(key, pin ? L"pins" : L"recent");
  auto v = lines(setting);
  auto found = std::find(v.begin(), v.end(), app);
  bool remove = pin && found != v.end();
  if (found != v.end())
    v.erase(found);
  if (!remove)
    v.insert(v.begin(), app);
  if (!pin && v.size() > 32)
    v.resize(32);
  W data;
  for (auto &a : v)
    data += wide(a) + L"\n";
  writeSetting(setting, data);
}
void repaint() {
  for (HWND h : {root, launcher})
    if (h && IsWindowVisible(h))
      InvalidateRect(h, nullptr, FALSE);
}
int gridOffset = 0, deviceOffset = 0, windowOffset = 0, quickOffset = 0,
    settingsOffset = 0;
Id scope;
connection::Status localNetwork;
firewall::State fw;
WPARAM firewallGeneration = 0;
bool checking = false, busy = false;
void checkFirewall(HANDLE wait = nullptr) {
  if (checking && !wait)
    return;
  checking = true;
  auto token = ++firewallGeneration;
  auto h = root;
  std::thread([=] {
    if (wait) {
      WaitForSingleObject(wait, INFINITE);
      CloseHandle(wait);
    }
    auto state = new firewall::State(firewall::inspect());
    if (!PostMessageW(h, FirewallEvent, token, (LPARAM)state))
      delete state;
  }).detach();
}
fs::path executable() {
  wchar_t path[32768]{};
  GetModuleFileNameW(nullptr, path, 32768);
  return path;
}
void allowPrivate() {
  if (!fw.canAdd || checking)
    return;
  if (MessageBoxW(root,
                  L"允许附近设备连接 Riox？\n\n仅限专用网络。Windows 将请求管理员确认。",
                  L"Riox 局域网访问", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
    return;
  SHELLEXECUTEINFOW op{};
  op.cbSize = sizeof op;
  op.hwnd = root;
  op.lpVerb = L"runas";
  auto file = executable();
  op.lpFile = file.c_str();
  op.lpParameters = L"--configure-firewall";
  op.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  op.nShow = SW_NORMAL;
  if (ShellExecuteExW(&op)) {
    checkFirewall(op.hProcess);
    repaint();
  } else if (GetLastError() != ERROR_CANCELLED) {
    MessageBoxW(root, L"无法请求管理员权限。请联系管理员添加防火墙规则。",
                L"Riox", MB_ICONERROR);
  }
}
void configure(const Id &key) {
  if (!groups.count(key))
    return;
  auto &g = *groups.at(key);
  int q = pref(L"quality", key);
  g.link->codecMask = q == 1   ? riox::Lossless
                      : q == 2 ? riox::Lossless | riox::H264
                               : riox::Lossless | riox::H264 | riox::Wave;
  int fps = std::clamp(pref(L"fps", key), 10, 50);
  g.link->intervalMs = (999 + fps) / fps;
  g.link->retry = pref(L"retry", key);
  bool only = pref(L"view", key);
  if (only && !g.link->receiveOnly)
    for (auto &it : g.views)
      it.second->emitEvent(riox::Release);
  g.link->receiveOnly = only;
  riox::SyncControls::load(*g.link->sync, [key](std::string k, int v) {
    return _wtoi(
        readSetting(wide(riox::SyncControls::key(key, k)), std::to_wstring(v))
            .c_str());
  });
  for (auto &it : g.views)
    static_cast<WinView *>(it.second.get())
        ->configure(pref(L"ime", key), pref(L"resize", key),
                    pref(L"badges", key));
}
void fuse(Id key) {
  if (!names.count(key))
    return;
  if (groups.erase(key))
    closed.insert(key);
  else {
    closed.erase(key);
    groups[key] = std::make_unique<riox::Group>(key, names[key]);
    configure(key);
  }
  windowOffset = 0;
  repaint();
}
constexpr int Browse = 201, RunFile = 202;
std::vector<std::pair<Id, W>> trail;
riox::Items entries;
bool browsing = false;
int browseGeneration = 0;
riox::IconSet remoteArtwork;
struct Reply {
  int action, ticket;
  Id key, app;
  riox::Items list;
  std::set<Id> online;
  W error;
  riox::IconSet artwork;
  connection::Status network{connection::Issue::Ready};
};
bool refreshAfterPair = false;
void request(int action, Id app = {}) {
  if (action == Refresh) {
    if (busy)
      return;
    busy = true;
  }
  if (action == Devices) {
    catalog.clear();
    remoteArtwork.reset();
    ++generation;
    status = selected.empty() ? L"点击“添加设备”与另一台电脑配对"
                              : L"正在获取应用…";
    if (selected.empty()) {
      repaint();
      return;
    }
  }
  if (action == Open)
    status = L"正在请求远端启动…";
  if (action == Browse) {
    entries.clear();
    gridOffset = 0;
    status = L"正在浏览远端目录…";
  }
  if (action == RunFile)
    status = L"正在启动程序…";
  auto h = root;
  auto result =
      new Reply{action, action >= Browse ? ++browseGeneration : generation,
                selected, app};
  std::thread([=] {
    try {
      if (action == Refresh) {
        using connection::Issue;
        try {
          result->list =
              riox::networkDevices(helpers(), &result->online);
        } catch (const riox::NetworkExited &e) {
          result->network = {Issue::Exited, e.code};
        } catch (const riox::LocalUnavailable &) {
          auto workspace = getenv("SRVX_ENDPOINT");
          result->network.issue =
              workspace && *workspace ? Issue::Workspace : Issue::Timeout;
        } catch (const std::system_error &e) {
          result->network = connection::launchError(e.code().value());
        } catch (const std::exception &) {
          result->network.issue = Issue::List;
        }
      } else if (action == Devices) {
        result->list = riox::remoteApps(result->key);
        if (!result->list.empty()) {
          auto data = std::make_unique<Reply>(Reply{Devices, result->ticket, result->key});
          auto apps = result->list;
          if (!PostMessageW(h, Complete, 0, (LPARAM)result)) {
            delete result;
            return;
          }
          try {
            data->artwork = riox::cachedIcons(data->key, apps);
            if (PostMessageW(h, Complete, 0, (LPARAM)data.get()))
              data.release();
          } catch (...) {}
          return;
        }
      }
      else if (action == Browse)
        result->list = riox::browse(result->key, app);
      else if (action == RunFile)
        riox::openEntry(result->key, app);
      else
        riox::launch(result->key, app);
    } catch (const std::exception &e) {
      result->error = wide(e.what());
    }
    if (!PostMessageW(h, Complete, 0, (LPARAM)result))
      delete result;
  }).detach();
  repaint();
}
void choose(Id id) {
  selected = id;
  editing = false;
  browsing = false;
  trail.clear();
  ++browseGeneration;
  ShowWindow(search, page < 0 ? SW_SHOW : SW_HIDE);
  windowOffset = gridOffset = quickOffset = 0;
  SetWindowTextW(search, L"");
  SetWindowTextW(quickSearch, L"");
  tab = std::clamp(pref(L"tab"), 0, 2);
  if (tab == 0 && lines(utfKey(id, L"pins")).empty())
    tab = 1;
  request(Devices);
}
void stopSharing();
void restoreSharing();
void done(Reply &r) {
  if (r.action >= Browse) {
    if (r.ticket != browseGeneration || r.key != selected || !browsing)
      return;
    if (!r.error.empty())
      status = L"无法访问，请检查目标机版本、目录和启动权限";
    else if (r.action == Browse) {
      entries = std::move(r.list);
      status = std::to_wstring(entries.size()) + L" 个项目";
    } else
      status = L"已请求启动";
    repaint();
    return;
  }
  if (r.action == Refresh) {
    busy = false;
    if (refreshAfterPair) {
      refreshAfterPair = false;
      request(Refresh);
      return;
    }
    bool recovered = !localNetwork.connected();
    bool wasReady = localNetwork.ready();
    localNetwork = r.network;
    if (recovered && checking) {
      ++firewallGeneration;
      checking = false;
    }
    if (recovered || !localNetwork.connected() || fw.program.empty())
      checkFirewall();
    if (!localNetwork.ready()) {
      status = localNetwork.title();
      repaint();
      return;
    }
    if (!wasReady)
      status = localNetwork.detail(r.list.size(), r.online.size());
    bool reload = names != r.list || online != r.online;
    for (auto &[id, label] : names)
      if (!r.list.count(id)) {
        groups.erase(id);
        if (pref(L"access", id)) {
          writeSetting(L"activeSharePeers", L"");
          stopSharing();
        }
      }
    names = r.list;
    notices::engine().membership(names);
    online = r.online;
    restoreSharing();
    if (!names.count(scope))
      scope.clear();
    for (auto &id : online)
      if (!groups.count(id) && !closed.count(id) && pref(L"auto", id))
        fuse(id);
    if (!names.count(selected))
      choose(names.empty()    ? Id{}
             : online.empty() ? names.begin()->first
                              : *online.begin());
    else if (reload)
      request(Devices);
  } else {
    if (r.ticket != generation || selected != r.key)
      return;
    if (r.artwork)
      remoteArtwork = std::move(r.artwork);
    else if (!r.error.empty())
      status = r.action == Open ? L"启动失败，请检查应用和共享权限"
                                : L"无法获取应用列表，请检查远端启动权限";
    else if (r.action == Open) {
      remember(r.key, r.app, false);
      status = L"已请求远端启动";
      ShowWindow(launcher, SW_HIDE);
    } else {
      catalog = std::move(r.list);
      status = L"双击应用即可在 " + wide(names[selected]) + L" 上打开";
    }
  }
  repaint();
}
std::vector<Id> filtered(HWND edit, int mode) {
  auto query = windowText(edit);
  std::vector<Id> v;
  if (query.empty() && (mode == 0 || mode == 2)) {
    for (auto &id : lines(utfKey(selected, mode == 0 ? L"pins" : L"recent")))
      if (catalog.count(id))
        v.push_back(id);
  } else {
    for (auto &[id, name] : catalog) {
      if (query.empty() && riox::systemTool(id, name) != (mode == 3))
        continue;
      auto label = wide(name + " " + id);
      if (query.empty() ||
          FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,
                          FIND_FROMSTART | NORM_IGNORECASE, label.c_str(), -1,
                          query.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0)
        v.push_back(id);
    }
    std::sort(v.begin(), v.end(),
              [](auto &a, auto &b) { return catalog.at(a) < catalog.at(b); });
  }
  return v;
}
