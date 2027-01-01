#pragma once
HANDLE shareJob = nullptr;
std::vector<HANDLE> children;
std::set<Id> sharingPeers;
void stopSharing() {
  sharingPeers.clear();
  // Give the audio thread a chance to restore the device before closing the
  // job.
  for (auto child : children) {
    auto id = std::to_wstring(GetProcessId(child));
    auto stop = OpenEventW(EVENT_MODIFY_STATE, FALSE,
                           (L"Local\\RioxStopAudio" + id).c_str());
    if (!stop)
      continue;
    auto restored =
        OpenEventW(SYNCHRONIZE, FALSE, (L"Local\\RioxRestored" + id).c_str());
    SetEvent(stop);
    CloseHandle(stop);
    if (restored) {
      WaitForSingleObject(restored, 500);
      CloseHandle(restored);
    }
  }
  if (shareJob)
    CloseHandle(shareJob);
  shareJob = nullptr;
  for (auto h : children)
    CloseHandle(h);
  children.clear();
}
W quote(const W &value) {
  W out = L"\"";
  int slash = 0;
  for (auto c : value) {
    if (c == '\\') {
      slash++;
      continue;
    }
    if (c == '"')
      out.append(slash + 1, '\\');
    out.append(slash, '\\');
    slash = 0;
    out += c;
  }
  return out + W(slash * 2, '\\') + L"\"";
}
bool startTask(const std::vector<W> &args) {
  auto program = helpers() / L"rioxd.exe";
  W cmd = quote(program.wstring());
  for (auto &a : args)
    cmd += L" " + quote(a);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(program.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr,
                      &si, &pi))
    return false;
  bool ok = AssignProcessToJobObject(shareJob, pi.hProcess) &&
            ResumeThread(pi.hThread) != DWORD(-1);
  if (!ok)
    TerminateProcess(pi.hProcess, 1);
  CloseHandle(pi.hThread);
  children.push_back(pi.hProcess);
  return ok;
}
void startShare(const std::set<Id> *scope) {
  if (shareJob) {
    writeSetting(L"activeSharePeers", L"");
    stopSharing();
    return;
  }
  std::set<Id> active;
  std::vector<W> share{L"share"}, serve{L"serve"};
  for (auto &[id, name] : names) {
    if (scope && !scope->count(id))
      continue;
    int access = pref(L"access", id);
    if (access >= 1 && access <= 4)
      active.insert(id);
    if (access == 1)
      share.insert(share.end(), {L"--trust-view-only", wide(id)});
    if (access >= 2 && access <= 4) {
      share.insert(share.end(), {L"--trust", wide(id)});
      if (access == 3 || (access == 2 && pref(L"allowLaunch")))
        serve.insert(serve.end(), {L"--trust", wide(id)});
    }
  }
  if (share.size() == 1) {
    MessageBoxW(root, L"请先为至少一台设备授权。", L"Riox", MB_OK);
    return;
  }
  int limit = pref(L"sync.limit");
  if (limit)
    share.insert(share.end(),
                 {L"--file-confirm-mib", limit == 1 ? L"100" : L"500"});
  bool launch = serve.size() > 1;
  if (launch && !scope &&
      MessageBoxW(
          root,
          lines(L"--app-dir").empty()
              ? L"拥有控制权的设备将能浏览本机所有可访问的本地磁盘目录，并启动"
                L"允许的程序。确认开启？"
              : L"拥有控制权的设备将能浏览授权目录并启动允许的程序。确认开启？",
          L"远程启动", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
    return;
  if (pref(L"only")) {
    share.push_back(L"--only");
    serve.push_back(L"--only");
  }
  for (W k : {L"--publish", L"--deny", L"--deny-title", L"--deny-process",
              L"--deny-window", L"--app-dir"}) {
    if (k == L"--publish" && !pref(L"only"))
      continue;
    for (auto &v : lines(k)) {
      if (k != L"--app-dir")
        share.insert(share.end(), {k, wide(v)});
      if (k == L"--app-dir" || k == L"--publish" || k == L"--deny")
        serve.insert(serve.end(), {k, wide(v)});
    }
  }
  shareJob = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION j{};
  j.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!shareJob ||
      !SetInformationJobObject(shareJob, JobObjectExtendedLimitInformation, &j,
                               sizeof j) ||
      !startTask(share) || (launch && !startTask(serve))) {
    stopSharing();
    MessageBoxW(root, L"无法启动共享，请检查 rioxd.exe。", L"Riox",
                MB_ICONERROR);
  } else {
    sharingPeers = std::move(active);
    W saved;
    for (const auto &id : sharingPeers)
      saved += wide(id) + L"\n";
    writeSetting(L"activeSharePeers", saved);
  }
}
void restoreSharing() {
  static bool checked = false;
  if (checked || shareJob)
    return;
  checked = true;
  std::set<Id> peers;
  for (const auto &id : lines(L"activeSharePeers"))
    if (names.count(id) && pref(L"access", id) >= 1 && pref(L"access", id) <= 4)
      peers.insert(id);
  if (!peers.empty())
    startShare(&peers);
  else
    writeSetting(L"activeSharePeers", L"");
}
void editRules() {
  if (shareJob)
    return;
  std::vector<W> keys = {L"--app-dir",    L"--publish",      L"--deny",
                         L"--deny-title", L"--deny-process", L"--deny-window"};
  std::vector<W> labels = {L"授权应用目录",     L"指定应用",   L"禁止应用",
                           L"禁止窗口标题包含", L"禁止进程名", L"禁止窗口 ID"};
  int i = popup(root, labels);
  if (i < 0)
    return;
  auto key = keys[i];
  auto old = lines(key);
  std::vector<W> items = {L"添加…"};
  for (auto &v : old)
    items.push_back(L"移除  " + wide(v));
  int choice = popup(root, items);
  if (choice < 0)
    return;
  if (choice)
    old.erase(old.begin() + choice - 1);
  else {
    W text;
    if (i == 0) {
      BROWSEINFOW bi{};
      bi.hwndOwner = root;
      bi.lpszTitle = L"仅选择可信的程序目录，子目录中的 EXE 也将允许启动";
      bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
      auto pidl = SHBrowseForFolderW(&bi);
      if (!pidl)
        return;
      wchar_t path[MAX_PATH]{};
      bool ok = SHGetPathFromIDListW(pidl, path);
      CoTaskMemFree(pidl);
      if (!ok)
        return;
      text = path;
      if (fs::path(text) == fs::path(text).root_path() ||
          MessageBoxW(root,
                      (L"允许有启动权限的设备浏览和运行此目录及子目录中的程序？"
                       L"请勿选择下载目录或其他可被不可信用户写入的位置。\n" +
                       text)
                          .c_str(),
                      L"授权应用目录", MB_YESNO | MB_DEFBUTTON2) != IDYES)
        return;
    } else {
      text = prompt(labels[i],
                    i <= 2 ? L"应用 ID 或窗口可执行文件完整路径" : labels[i]);
      if (text.empty())
        return;
    }
    old.push_back(utf8(text));
  }
  W data;
  for (auto &v : old)
    data += wide(v) + L"\n";
  writeSetting(key, data);
}

void share() { startShare(nullptr); }
