#pragma once
#include <string>
#include <windows.h>
namespace connection {
enum class Issue {
  Starting,
  Ready,
  Missing,
  Denied,
  WrongBuild,
  Launch,
  Exited,
  Timeout,
  Workspace,
  List
};
struct Status {
  Issue issue = Issue::Starting;
  unsigned long code = 0;
  bool ready() const { return issue == Issue::Ready; }
  bool connected() const { return ready() || issue == Issue::List; }
  std::wstring title() const {
    switch (issue) {
    case Issue::Starting:
      return L"正在启动 Riox 并读取设备列表…";
    case Issue::Ready:
      return L"设备列表已更新";
    case Issue::Missing:
      return L"找不到 Riox 网络组件";
    case Issue::Denied:
      return L"Windows 拒绝启动 Riox 网络组件";
    case Issue::WrongBuild:
      return L"Windows 无法运行此版本的网络组件";
    case Issue::Launch:
      return L"Riox 网络组件启动失败";
    case Issue::Exited:
      switch (code) {
      case 20:
        return L"已有网络实例运行，但无法连接";
      case 21:
        return L"无法安全读写本机设备数据";
      case 22:
        return L"本机网络配置无法加载";
      case 23:
        return L"无法打开本机网络监听端口";
      default:
        return L"Riox 网络组件在启动时退出";
      }
    case Issue::Timeout:
      return L"网络组件已启动，仍未建立本机连接";
    case Issue::Workspace:
      return L"无法连接指定的工作空间";
    case Issue::List:
      return L"无法读取设备列表";
    }
    return {};
  }
  std::wstring detail(size_t total, size_t online) const {
    switch (issue) {
    case Issue::Starting:
      return L"正在连接本机网络组件。";
    case Issue::Ready:
      if (!total)
        return L"尚未配对。请在主窗口点击“添加设备”。";
      return L"共 " + std::to_wstring(total) + L" 台设备，" +
             std::to_wstring(online) + L" 台在线。";
    case Issue::Missing:
      return L"请完整解压安装包，再打开其中的 Riox。";
    case Issue::Denied:
      return L"请检查程序运行权限和 Windows 安全中心的保护历史记录。";
    case Issue::WrongBuild:
      return L"请下载与这台电脑匹配的 x64 或 ARM64 安装包。";
    case Issue::Launch:
      return L"请重新启动 Riox。Windows 错误代码 " + std::to_wstring(code);
    case Issue::Exited:
      switch (code) {
      case 20:
        return L"请关闭其他工作空间中的网络实例，然后重试连接。";
      case 21:
        return L"请检查当前账户对本地应用数据的读写权限及目录是否仅限本人访问"
               L"。";
      case 22:
        return L"请检查本机网络配置文件的格式和选项，然后重试。";
      case 23:
        return L"请检查监听地址是否可用、端口是否被占用，然后重试。";
      default:
        return L"退出代码 " + std::to_wstring(code) +
               L"。请完整解压到本机磁盘后重试。";
      }
    case Issue::Timeout:
      return L"等待已超过 10 秒。Riox 会自动重试，请检查本机应用通信是否受限。";
    case Issue::Workspace:
      return L"请确认该工作空间已启动，再重试连接。";
    case Issue::List:
      return L"请刷新设备列表。如果仍然失败，请从托盘退出并重新打开 Riox。";
    }
    return {};
  }
};
inline Status launchError(unsigned long code) {
  switch (code) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND:
    return {Issue::Missing, code};
  case ERROR_ACCESS_DENIED:
  case ERROR_ACCESS_DISABLED_BY_POLICY:
  case ERROR_ELEVATION_REQUIRED:
    return {Issue::Denied, code};
  case ERROR_BAD_EXE_FORMAT:
  case ERROR_EXE_MACHINE_TYPE_MISMATCH:
    return {Issue::WrongBuild, code};
  default:
    return {Issue::Launch, code};
  }
}
} // namespace connection
