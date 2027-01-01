#pragma once
using PairDialog = riox::pairing::Dialog;
void drawPair(HWND h, PairDialog &p) {
  const bool home = p.page == PairDialog::Home;
  // Position dialog controls in the same logical pixels as the painted text.
  float f = scale(h);
  int height = home                           ? 392
               : p.page == PairDialog::Verify ? 365
               : p.page == PairDialog::Manual ? 312
                                              : 285;
  RECT r{}, client{};
  GetWindowRect(h, &r);
  GetClientRect(h, &client);
  int width = int(488 * f) + r.right - r.left - client.right,
      ht = int(height * f) + r.bottom - r.top - client.bottom;
  if (width != r.right - r.left || ht != r.bottom - r.top)
    SetWindowPos(h, nullptr, (r.left + r.right - width) / 2,
                 (r.top + r.bottom - ht) / 2, width, ht,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  auto place = [&](int id, int x, int y, int w, int ht) {
    MoveWindow(GetDlgItem(h, id), int(x * f), int(y * f), int(w * f),
               int(ht * f), TRUE);
  };
  place(315, 22, 84, 444, 168);
  place(314, 22, 123, 444, 35);
  place(313, 22, 242, 444, 168);
  place(316, 22, 278, 142, 34);
  place(317, 173, 278, 142, 34);
  place(318, 324, 278, 142, 34);
  place(IDOK, 208, height - 49, 131, 34);
  place(IDCANCEL, 348, height - 49, 118, 34);
  auto list = GetDlgItem(h, 315);
  auto old = SendMessageW(list, LB_GETCURSEL, 0, 0);
  wchar_t previous[512]{};
  if (old != LB_ERR && SendMessageW(list, LB_GETTEXTLEN, old, 0) < 511)
    SendMessageW(list, LB_GETTEXT, old, (LPARAM)previous);
  SendMessageW(list, WM_SETREDRAW, FALSE, 0);
  SendMessageW(list, LB_RESETCONTENT, 0, 0);
  if (home) {
    for (auto &t : p.targets)
      SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)wide(t.label()).c_str());
    auto idx = SendMessageW(list, LB_FINDSTRINGEXACT, -1, (LPARAM)previous);
    SendMessageW(list, LB_SETCURSEL, idx == LB_ERR ? 0 : idx, 0);
  }
  SendMessageW(list, WM_SETREDRAW, TRUE, 0);
  ShowWindow(list, home && !p.targets.empty() ? SW_SHOW : SW_HIDE);
  InvalidateRect(list, nullptr, TRUE);
  auto combo = GetDlgItem(h, 313);
  SendMessageW(combo, CB_RESETCONTENT, 0, 0);
  if (p.page == PairDialog::Verify) {
    for (auto &s : p.choices)
      SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)wide(s).c_str());
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
  }
  ShowWindow(combo, p.page == PairDialog::Verify ? SW_SHOW : SW_HIDE);
  bool manual = p.page == PairDialog::Manual;
  auto edit = GetDlgItem(h, 314);
  ShowWindow(edit, manual ? SW_SHOW : SW_HIDE);
  if (manual) {
    SetWindowTextW(edit, wide(p.address).c_str());
    SendMessageW(edit, EM_SETLIMITTEXT, 128, 0);
    SendMessageW(edit, EM_SETSEL, 0, -1);
    SetFocus(edit);
  }
  for (int i : {316, 317, 318})
    ShowWindow(GetDlgItem(h, i), home ? SW_SHOW : SW_HIDE);
  SetDlgItemTextW(h, IDOK, wide(p.action).c_str());
  ShowWindow(GetDlgItem(h, IDOK), p.action.empty() ? SW_HIDE : SW_SHOW);
  EnableWindow(GetDlgItem(h, IDOK), !home || !p.targets.empty());
  // An incoming request must not capture Enter from an unrelated window.
  SendMessageW(h, DM_SETDEFID, p.page == PairDialog::Verify ? IDCANCEL : IDOK, 0);
  InvalidateRect(h, nullptr, FALSE);
}
void paintPair(HWND h, PairDialog &p) {
  PAINTSTRUCT ps;
  auto dc = BeginPaint(h, &ps);
  RECT r;
  GetClientRect(h, &r);
  {
    UI u(h, dc, r.right, r.bottom);
    int w = u.w, mid = w / 2;
    u.g.Clear(color(white));
    u.box(0, u.height - 63, w, 63, 0xf5f5f5, 0);
    u.box(0, u.height - 64, w, 1, edge, 0);
    bool home = p.page == PairDialog::Home,
         verify = p.page == PairDialog::Verify;
    u.label(23, 31, w - 46,
            home     ? L"添加设备"
            : verify ? L"确认配对"
                     : wide(p.title),
            22, ink, true);
    u.label(23, 63, w - 46,
            home     ? wide(p.title)
            : verify ? wide(p.name)
                     : wide(p.body),
            14, muted);
    if (home)
      u.label(23, 261, w - 46, L"本机  " + wide(p.local), 12, muted);
    if (home && p.targets.empty()) {
      u.box(21, 90, w - 42, 159, 0xf6f8fb, 8, edge);
      u.symbol(mid, 133, 0xe968, 30, blue);
      u.label(28, 175, w - 56, wide(p.body), 14, muted, false, true);
    } else if (verify) {
      u.box(22, 85, w - 44, 64, 0xe8f4ff, 9);
      u.label(22, 117, w - 44,
              wide(p.code.substr(0, 3) + "  " + p.code.substr(3)), 32, blue,
              true, true);
      u.label(23, 174, w - 46, L"请核对两端数字。全部授权会立即共享窗口并允许控制。", 14);
      u.label(23, 198, w - 46,
              L"对方可浏览全盘、启动应用，同步剪贴板、文件和声音。", 13, muted);
      u.label(23, 219, w - 46, L"同时收发完整通知，包括验证码。", 13,
              muted);
    } else if (p.page == PairDialog::Manual) {
      u.label(23, 103, w - 46, wide(p.body), 13, ink, true);
      u.label(23, 187, w - 46, L"本机地址", 13, muted);
      u.label(23, 210, w - 46, wide(p.local), 14, ink);
    } else if (!home) {
      u.symbol(mid, 165, p.page == PairDialog::Failed ? 0xe7ba : 0xe774, 40,
               blue);
    }
  }
  EndPaint(h, &ps);
}
void drawPairControl(HWND h, PairDialog &p, DRAWITEMSTRUCT &d) {
  int saved = SaveDC(d.hDC);
  auto r = d.rcItem;
  SetViewportOrgEx(d.hDC, r.left, r.top, nullptr);
  {
    UI u(d.hwndItem, d.hDC, r.right - r.left, r.bottom - r.top, false);
    bool selected = d.itemState & ODS_SELECTED;
    if (d.CtlID == 315) {
      // List owner-draw DC covers all rows, so only paint this item.
      if (d.itemID < p.targets.size()) {
        auto &t = p.targets[d.itemID];
        u.box(0, 1, u.w - 2, u.height - 3, selected ? 0xe8f3ff : 0xf6f7fa, 7);
        if (selected)
          u.box(0, 11, 3, u.height - 22, blue, 2);
        u.symbol(28, u.height / 2, 0xe7f4, 20, blue);
        u.label(52, 18, u.w - 94, wide(t.name), 15, ink, true);
        u.label(52, 39, u.w - 94, wide(t.address), 13, muted);
        if (selected)
          u.symbol(u.w - 24, u.height / 2, 0xe73e, 16, blue);
      }
    } else {
      const bool accent = d.CtlID == IDOK, off = d.itemState & ODS_DISABLED;
      int fill = off        ? 0xe1e4ea
                 : accent   ? (selected ? 0x005490 : blue)
                 : selected ? 0xe6edf6
                            : white;
      u.box(1, 1, u.w - 2, u.height - 2, fill, 5, accent ? fill : 0xd5dae1);
      u.label(1, u.height / 2, u.w - 2, windowText(d.hwndItem), 14,
              off      ? muted
              : accent ? white
                       : ink,
              false, true);
    }
  }
  if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
    RECT focus{3, 3, r.right - r.left - 3, r.bottom - r.top - 3};
    DrawFocusRect(d.hDC, &focus);
  }
  RestoreDC(d.hDC, saved);
}
INT_PTR CALLBACK pairProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
  if (msg == WM_MEASUREITEM) {
    reinterpret_cast<MEASUREITEMSTRUCT *>(l)->itemHeight = int(scale(h) * 56);
    return TRUE;
  }
  if (msg == WM_INITDIALOG) {
    SetWindowLongPtrW(h, DWLP_USER, l);
    SetWindowTextW(h, L"Riox");
    SetDlgItemTextW(h, 316, L"输入 IP");
    SetDlgItemTextW(h, 317, L"保存邀请");
    SetDlgItemTextW(h, 318, L"打开邀请");
    SetDlgItemTextW(h, IDCANCEL, L"取消");
    drawPair(h, *reinterpret_cast<PairDialog *>(l));
    SetTimer(h, 1, 350, nullptr);
    return TRUE;
  }
  auto p = reinterpret_cast<PairDialog *>(GetWindowLongPtrW(h, DWLP_USER));
  if (!p)
    return FALSE;
  if (msg == WM_DESTROY) {
    targets.erase(h);
    return FALSE;
  }
  if (msg == WM_DRAWITEM) {
    drawPairControl(h, *p, *reinterpret_cast<DRAWITEMSTRUCT *>(l));
    return TRUE;
  }
  if (msg == WM_ERASEBKGND)
    return TRUE;
  if (msg == WM_PAINT) {
    paintPair(h, *p);
    return TRUE;
  }
  if (msg == WM_TIMER) {
    if (IsWindowEnabled(h) && p->tick()) {
      if (p->page == PairDialog::Done)
        EndDialog(h, IDOK);
      else
        drawPair(h, *p);
    }
    return TRUE;
  }
  if (msg != WM_COMMAND)
    return FALSE;
  if (LOWORD(w) == IDCANCEL) {
    EndDialog(h, IDCANCEL);
    return TRUE;
  }
  int index = -1;
  switch (LOWORD(w)) {
  case 316:
    index = PairDialog::byIP;
    break;
  case 317:
    index = PairDialog::saveFile;
    break;
  case 318:
    index = PairDialog::openFile;
    break;
  case 315:
    if (HIWORD(w) != LBN_DBLCLK)
      return FALSE;
    [[fallthrough]];
  case IDOK:
    index = p->page == PairDialog::Home
                ? SendDlgItemMessageW(h, 315, LB_GETCURSEL, 0, 0)
                : SendDlgItemMessageW(h, 313, CB_GETCURSEL, 0, 0);
    break;
  default:
    return FALSE;
  }
  wchar_t path[32768]{};
  if (p->page == PairDialog::Manual)
    p->address = utf8(windowText(GetDlgItem(h, 314)));
  if (p->page == PairDialog::Home &&
      (index == PairDialog::saveFile || index == PairDialog::openFile)) {
    OPENFILENAMEW f{};
    f.lStructSize = sizeof f;
    f.hwndOwner = h;
    f.lpstrFilter = L"Riox 邀请文件\0*.rioxinvite\0\0";
    f.lpstrDefExt = L"rioxinvite";
    f.lpstrFile = path;
    f.nMaxFile = 32768;
    f.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
              (index == PairDialog::saveFile ? OFN_OVERWRITEPROMPT
                                             : OFN_FILEMUSTEXIST);
    if (!(index == PairDialog::saveFile ? GetSaveFileNameW(&f)
                                        : GetOpenFileNameW(&f)))
      return TRUE;
  }
  p->proceed(index, path);
  drawPair(h, *p);
  return TRUE;
}
void pairDevice() {
  auto session = riox::pairing::listener.take();
  if (!session) return;
  auto &p = *session;
  if (p.page == PairDialog::Verify) {
    ShowWindow(root, SW_RESTORE);
    SetForegroundWindow(root);
  }
  if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(310), root,
                      pairProc, (LPARAM)&p) != IDOK ||
      p.page != PairDialog::Done)
    return;
  notices::engine().pair(p.id, p.all);
  if (p.all) {
    notices::registerReceiver();
    notices::permit();
  }
  names[p.id] = p.name;
  writeSetting(utfKey(p.id, L"access"),
               std::to_wstring(p.access == 2 ? 4 : p.access));
  if (p.access) {
    auto active = sharingPeers;
    stopSharing();
    active.insert(p.id);
    startShare(&active);
  }
  if (busy) refreshAfterPair = true;
  else request(Refresh);
  status = L"已配对  " + wide(p.name);
  repaint();
}
