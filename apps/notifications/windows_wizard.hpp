#pragma once
struct NoticeSteps {
  notices::Config config;
  bool control = true, automatic = false;
  bool alerts = false;
};
void showStep(HWND h, const NoticeSteps &state) {
  const bool second = state.alerts;
  SetWindowTextW(h, L"Riox 设置向导");
  SetDlgItemTextW(h, 451,
                  second ? L"第 2 步，共 2 步    同步通知"
                         : L"第 1 步，共 2 步    窗口访问与操作");
  SetDlgItemTextW(h, 452, second ? L"开启发送后，直接配对的设备会收到完整通知，包括验证码。"
    : L"选择如何使用远端窗口。实际权限由共享方决定，不会开启本机共享。");
  SetDlgItemTextW(h,453,second ? L"接收其他设备的通知" : L"允许使用键盘和鼠标操作远端窗口");
  CheckDlgButton(h,453,second ? state.config.receive : state.control);
  SetDlgItemTextW(h,454,second ? L"发送本机通知" : L"设备上线时自动融合窗口");
  CheckDlgButton(h,454,second ? state.config.send : state.automatic);
  SetDlgItemTextW(h,455,L"打开系统通知设置");
  SetDlgItemTextW(h, 456, L"上一步");
  for (int id : {455, 456})
    ShowWindow(GetDlgItem(h, id), second ? SW_SHOW : SW_HIDE);
  SetDlgItemTextW(h, IDCANCEL, state.config.setup ? L"取消" : L"稍后设置");
  SetDlgItemTextW(h, IDOK, second ? L"完成" : L"下一步");
  SendMessageW(h, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(h, IDOK), TRUE);
}
INT_PTR CALLBACK noticeStepProc(HWND h, UINT m, WPARAM w, LPARAM p) {
  if (m == WM_INITDIALOG) {
    SetWindowLongPtrW(h, DWLP_USER, p);
    showStep(h, *reinterpret_cast<NoticeSteps *>(p));
    return FALSE;
  }
  if (m != WM_COMMAND)
    return FALSE;
  auto &state =
      *reinterpret_cast<NoticeSteps *>(GetWindowLongPtrW(h, DWLP_USER));
  switch (LOWORD(w)) {
  case 455:
    ShellExecuteW(h, L"open",
                  L"ms-settings:notifications",
                  nullptr, nullptr, SW_SHOWNORMAL);
    return TRUE;
  case IDCANCEL:
    EndDialog(h, IDCANCEL);
    return TRUE;
  case 456:
  case IDOK:
    if (state.alerts) {
      state.config.receive = IsDlgButtonChecked(h, 453);
      state.config.send = IsDlgButtonChecked(h, 454);
      if (LOWORD(w) == IDOK) {
        EndDialog(h, IDOK);
        return TRUE;
      }
    } else {
      state.control = IsDlgButtonChecked(h,453);
      state.automatic = IsDlgButtonChecked(h,454);
    }
    state.alerts = !state.alerts;
    showStep(h, state);
    return TRUE;
  }
  return FALSE;
}
