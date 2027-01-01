#define UNICODE
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include "../apps/notifications/sync.hpp"
#include "../apps/notifications/windows_wizard.hpp"

int main() {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  NoticeSteps steps{};
  HWND dialog=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(450),
                                  nullptr,noticeStepProc,reinterpret_cast<LPARAM>(&steps));
  if (!dialog || !IsDlgButtonChecked(dialog,453) || steps.alerts) return 1;
  RECT size{};
  GetWindowRect(dialog,&size);
  printf("wizard height %ld, desktop height %d\n",size.bottom-size.top,GetSystemMetrics(SM_CYSCREEN));
  if (size.bottom-size.top>GetSystemMetrics(SM_CYSCREEN)) return 2;
  CheckDlgButton(dialog,453,BST_UNCHECKED);
  SendMessageW(dialog,WM_COMMAND,IDOK,0);
  if (!steps.alerts || steps.control || !IsDlgButtonChecked(dialog,453) ||
      IsDlgButtonChecked(dialog,454) || GetDlgItem(dialog,418)) return 3;
  CheckDlgButton(dialog,454,BST_CHECKED);
  SendMessageW(dialog,WM_COMMAND,456,0);
  if (steps.alerts || IsDlgButtonChecked(dialog,453)) return 4;
  SendMessageW(dialog,WM_COMMAND,IDOK,0);
  if (!steps.alerts || !IsDlgButtonChecked(dialog,454)) return 5;
  DestroyWindow(dialog);
  puts("Windows defaults, compact size and navigation passed");
}
