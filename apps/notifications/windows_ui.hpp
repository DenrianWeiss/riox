#include "windows_wizard.hpp"
INT_PTR CALLBACK noticeAppDialog(HWND h, UINT m, WPARAM w, LPARAM) {
  if (m != WM_INITDIALOG && m != WM_COMMAND)
    return FALSE;
  auto &e = notices::engine();
  auto list = GetDlgItem(h, 464);
  auto nameAt = [&](int i) {
    std::vector<wchar_t> text(65537);
    ListView_GetItemText(list, i, 0, text.data(), 65537);
    return W(text.data());
  };
  auto insert = [&](W name, bool checked) {
    LVITEMW item{};
    item.mask = LVIF_TEXT;
    item.iItem = ListView_GetItemCount(list);
    item.pszText = name.data();
    int i = ListView_InsertItem(list, &item);
    if (i >= 0) {
      ListView_SetCheckState(list, i, checked);
    }
    return i;
  };
  if (m == WM_INITDIALOG) {
    SetWindowTextW(h, L"应用设置");
    SetDlgItemTextW(h, 461,
                    L"勾选不发送通知的本机应用。列表显示本次运行中收到通知的应"
                    L"用和已排除的应用。");
    SendDlgItemMessageW(h, 462, EM_SETCUEBANNER, TRUE,
                        (LPARAM)L"输入系统通知中显示的应用名称");
    SetDlgItemTextW(h, 463, L"添加");
    SetDlgItemTextW(h, IDOK, L"保存");
    SetDlgItemTextW(h, IDCANCEL, L"取消");
    ListView_SetExtendedListViewStyle(list,
                                      LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    RECT r{};
    GetClientRect(list, &r);
    LVCOLUMNW col{};
    col.mask = LVCF_WIDTH;
    col.cx = r.right - GetSystemMetrics(SM_CXVSCROLL);
    ListView_InsertColumn(list, 0, &col);
    for (auto &name : e.appChoices())
      insert(wide(name), e.prefs.blocked.count(name));
    return TRUE;
  }
  switch (LOWORD(w)) {
  case 463: {
    auto name = wide(notices::appName(utf8(windowText(GetDlgItem(h, 462)))));
    if (name.empty()) {
      MessageBeep(MB_OK);
      return TRUE;
    }
    int i = 0;
    while (i < ListView_GetItemCount(list) && nameAt(i) != name)
      ++i;
    if (i == ListView_GetItemCount(list))
      i = insert(name, true);
    else {
      ListView_SetCheckState(list, i, TRUE);
    }
    if (i >= 0)
      ListView_EnsureVisible(list, i, FALSE);
    SetDlgItemTextW(h, 462, L"");
    return TRUE;
  }
  case IDOK: {
    notices::IDs excluded;
    for (int i = 0; i < ListView_GetItemCount(list); ++i)
      if (ListView_GetCheckState(list, i))
        excluded.insert(utf8(nameAt(i)));
    if (!e.saveBlocked(excluded)) {
      SetDlgItemTextW(h, 461, L"排除名单过长，请减少勾选的应用。");
      return TRUE;
    }
    break;
  }
  case IDCANCEL:
    break;
  default:
    return FALSE;
  }
  EndDialog(h, LOWORD(w));
  return TRUE;
}
void noticeApps() {
  INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
  InitCommonControlsEx(&controls);
  DialogBoxW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(460), root,
             noticeAppDialog);
}
void noticeWizard() {
  auto &e = notices::engine();
  NoticeSteps steps{e.prefs, !pref(L"view"), bool(pref(L"auto")) || (!e.prefs.setup && readSetting(L"auto").empty())};
  if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(450), root,
                      noticeStepProc, reinterpret_cast<LPARAM>(&steps)) == IDOK) {
    writeSetting(L"view", steps.control ? L"0" : L"1");
    writeSetting(L"auto", steps.automatic ? L"1" : L"0");
    for (auto &[id,g] : groups) configure(id);
    auto c = e.prefs;
    c.receive = steps.config.receive;
    c.send = steps.config.send;
    e.configure(c);
    if (c.receive) notices::registerReceiver();
    if (c.send) notices::permit();
  } else if (!e.prefs.setup) {
    auto c = e.prefs;
    c.receive = c.send = false;
    e.configure(c);
  }
}
INT_PTR CALLBACK noticeList(HWND h, UINT m, WPARAM w, LPARAM p) {
  if (m == WM_INITDIALOG) {
    SetWindowLongPtrW(h, DWLP_USER, p);
    SetWindowTextW(h, L"通知历史");
    SendDlgItemMessageW(h, 431, EM_SETCUEBANNER, TRUE,
                        (LPARAM)L"搜索应用、设备、日期或正文");
    SetDlgItemTextW(h, 433,
                    notices::engine().storageError
                        ? L"无法访问加密历史，请检查本机存储权限。"
                        : L"仅删除本机历史，系统通知保持不变。");
    SetDlgItemTextW(h, 434, L"删除所选");
    SetDlgItemTextW(h, 435, L"清空历史");
    SetDlgItemTextW(h, IDCANCEL, L"完成");
  } else if (m != WM_COMMAND)
    return FALSE;
  auto &rows = *(notices::History *)GetWindowLongPtrW(h, DWLP_USER);
  auto list = GetDlgItem(h, 432);
  auto &engine = notices::engine();
  if (LOWORD(w) == IDCANCEL) {
    EndDialog(h, 0);
    return TRUE;
  }
  if (LOWORD(w) == 434 || LOWORD(w) == 435) {
    bool all = LOWORD(w) == 435;
    if (all && MessageBoxW(h, L"清空本机全部通知历史？", L"通知历史",
                           MB_YESNO | MB_DEFBUTTON2) != IDYES)
      return TRUE;
    notices::IDs selected;
    for (int i = 0; i < SendMessageW(list, LB_GETCOUNT, 0, 0); i++)
      if (SendMessageW(list, LB_GETSEL, i, 0) > 0)
        selected.insert(rows.at(SendMessageW(list, LB_GETITEMDATA, i, 0)).key);
    engine.erase(selected, all);
    rows = engine.history();
  } else if (m != WM_INITDIALOG && HIWORD(w) != EN_CHANGE)
    return FALSE;
  auto q = windowText(GetDlgItem(h, 431));
  SendMessageW(list, LB_RESETCONTENT, 0, 0);
  int width = 0;
  for (size_t i = 0; i < rows.size(); i++) {
    W label = wide(rows[i].label());
    if (!q.empty() &&
        FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,
                        FIND_FROMSTART | NORM_IGNORECASE, label.c_str(), -1,
                        q.c_str(), -1, nullptr, nullptr, nullptr, 0) < 0)
      continue;
    auto pos = SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)label.c_str());
    SendMessageW(list, LB_SETITEMDATA, pos, i);
    width = std::max(width, int(label.size() * 18));
  }
  SendMessageW(list, LB_SETHORIZONTALEXTENT, width, 0);
  return TRUE;
}
void noticeHistory() {
  auto rows = notices::engine().history();
  DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(430), root,
                  noticeList, (LPARAM)&rows);
}
