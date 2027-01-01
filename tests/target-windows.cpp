#include <windows.h>
#include <imm.h>
LRESULT CALLBACK target(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_LBUTTONDOWN) {
    SetWindowTextW(h, L"RioxTest click");
    InvalidateRect(h, nullptr, TRUE);
  }
  if (m == WM_KEYDOWN && (w == 'A' || w == VK_F8)) {
    SetWindowTextW(h, L"RioxTest key");
    InvalidateRect(h, nullptr, TRUE);
  }
  if (m == WM_CHAR) {
    static wchar_t text[4];
    static int i = 0;
    const wchar_t expected[] = L"中文🙂";
    if (w == expected[i]) {
      text[i++] = w;
      if (i == 4) {
        SetWindowTextW(h, L"RioxTest unicode");
        i = 0;
      }
    } else
      i = 0;
  }
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    auto dc = BeginPaint(h, &ps);
    RECT rect;
    GetClientRect(h, &rect);
    auto brush = CreateSolidBrush(RGB(32, 160, 124));
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
    wchar_t s[100];
    int n = GetWindowTextW(h, s, 100);
    TextOutW(dc, 30, 40, s, n);
    EndPaint(h, &ps);
    return 0;
  }
  if (m == WM_DESTROY)
    PostQuitMessage(0);
  return DefWindowProcW(h, m, w, l);
}
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
  SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  WNDCLASSW cls{};
  cls.hInstance = inst;
  cls.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  cls.lpfnWndProc = target;
  cls.lpszClassName = L"RioxTestPad";
  RegisterClassW(&cls);
  auto h = CreateWindowW(cls.lpszClassName, L"RioxTest",
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE, 120, 120, 640, 481,
                         nullptr, nullptr, inst, nullptr);

  SetForegroundWindow(h);
  SetFocus(h);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
