#pragma once
#include "srvx.h"
#include <netfw.h>
#include <wrl/client.h>
namespace riox {
srvx_client *openMediaClient();
}
namespace firewall {
using Microsoft::WRL::ComPtr;
using namespace std;
struct Text {
  BSTR b;
  explicit Text(const wchar_t *value = nullptr) : b(SysAllocString(value)) {}
  ~Text() { SysFreeString(b); }
  Text(const Text &) = delete;
  operator BSTR() const { return b; }
};
struct State {
  wstring program, message = L"正在检查 Windows 防火墙…";
  wstring title = L"正在检查 Windows 防火墙…";
  bool canAdd = false;
  bool openSettings = false;
  bool openNetwork = false;
  bool retryConnection = false;
  bool found = false;
  int missing = 3;
};
static wstring programPath(State &s) {
  srvx_client *raw = nullptr;
  try {
    raw = riox::openMediaClient();
  } catch (...) {
    s.retryConnection = true;
    return {};
  }
  unique_ptr<srvx_client, decltype(&srvx_client_close)> c(raw,
                                                          srvx_client_close);
  auto pid = srvx_client_server_pid(raw);
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process)
    return {};
  wchar_t path[32768];
  DWORD n = 32768;
  bool ok = QueryFullProcessImageNameW(process, 0, path, &n);
  CloseHandle(process);
  if (!ok || path[1] != L':' ||
      GetDriveTypeW(wstring(path, 3).c_str()) != DRIVE_FIXED)
    return {};
  auto name = filesystem::path(path).filename().wstring();
  if (_wcsicmp(name.c_str(), L"RioxNetwork.exe") &&
      _wcsicmp(name.c_str(), L"srvxd.exe") &&
      _wcsicmp(name.c_str(), L"srvxd-arm64.exe"))
    return {};
  return path;
}
static void check(HRESULT hr) {
  if (FAILED(hr))
    throw runtime_error("firewall API");
}
struct Policy {
  ComPtr<INetFwPolicy2> policy;
  ComPtr<INetFwRules> rules;
  Policy() {
    check(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr,
                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy)));
    check(policy->get_Rules(&rules));
  }
  State inspect() {
    State s;
    long profiles = 0;
    VARIANT_BOOL enabled = 0, blocked = 0;
    check(policy->get_CurrentProfileTypes(&profiles));
    check(policy->get_FirewallEnabled(NET_FW_PROFILE2_PRIVATE, &enabled));
    check(
        policy->get_BlockAllInboundTraffic(NET_FW_PROFILE2_PRIVATE, &blocked));
    if (!(profiles & NET_FW_PROFILE2_PRIVATE)) {
      s.title = L"当前网络不是专用网络";
      s.message = L"仅在可信网络中将网络类型改为“专用”。";
      s.openNetwork = true;
    } else if (!enabled) {
      s.title = L"专用网络防火墙已关闭";
      s.message = L"请在 Windows 安全中心启用防火墙后重新检查。";
      s.openSettings = true;
    } else if (blocked) {
      s.title = L"Windows 已阻止所有传入连接";
      s.message = L"即使添加 Riox 规则，其他设备也无法通过专用网络连接本机。";
      s.openSettings = true;
    } else if ((s.program = programPath(s)).empty()) {
      s.title = L"未能检查 Riox 的防火墙规则";
      s.message =
          s.retryConnection
              ? L"本机连接恢复后会自动检查。"
              : L"无法确认程序位置。请从本机磁盘上的完整安装目录启动 Riox。";
    } else {
      ComPtr<IUnknown> unk;
      check(rules->get__NewEnum(&unk));
      ComPtr<IEnumVARIANT> it;
      check(unk.As(&it));
      for (;;) {
        VARIANT v{};
        HRESULT hr = it->Next(1, &v, nullptr);
        check(hr);
        if (hr == S_FALSE)
          break;
        ComPtr<INetFwRule> rule;
        if (v.vt == VT_DISPATCH && v.pdispVal)
          v.pdispVal->QueryInterface(IID_PPV_ARGS(&rule));
        VariantClear(&v);
        if (!rule)
          continue;
        Text path;
        long mask = 0, protocol = 0;
        NET_FW_RULE_DIRECTION direction{};
        NET_FW_ACTION action{};
        VARIANT_BOOL on = 0;
        if (FAILED(rule->get_ApplicationName(&path.b)) || !path.b ||
            _wcsicmp(path.b, s.program.c_str()) ||
            FAILED(rule->get_Enabled(&on)) || !on ||
            FAILED(rule->get_Profiles(&mask)) ||
            !(mask & NET_FW_PROFILE2_PRIVATE) ||
            FAILED(rule->get_Direction(&direction)) ||
            direction != NET_FW_RULE_DIR_IN ||
            FAILED(rule->get_Action(&action)) ||
            FAILED(rule->get_Protocol(&protocol)))
          continue;
        int bits = protocol == 6     ? 1
                   : protocol == 17  ? 2
                   : protocol == 256 ? 3
                                     : 0;
        if (!bits)
          continue;
        if (action == NET_FW_ACTION_BLOCK) {
          s.title = L"发现阻止 Riox 连接的规则";
          s.message = L"请在 Windows 防火墙中检查 Riox 的专用网络入站规则。";
          s.openSettings = true;
          return s;
        }
        s.missing &= ~bits;
      }
      NET_FW_MODIFY_STATE state{};
      check(policy->get_LocalPolicyModifyState(&state));
      if (!s.missing) {
        s.found = true;
        s.title = L"已允许局域网连接";
        s.message = L"此电脑的专用网络已设置 TCP 和 UDP 入站规则。";
      } else if (state != NET_FW_MODIFY_STATE_OK) {
        s.title = L"系统策略限制了防火墙设置";
        s.message = L"请联系管理员，允许 Riox 在专用网络上接收连接。";
        s.openSettings = true;
      } else {
        s.canAdd = true;
        s.title = L"防火墙未放行 Riox";
        s.message = L"允许同一子网的设备连接本机。";
      }
    }
    return s;
  }
  void add(const State &s) {
    vector<wstring> added;
    try {
      for (int bit : {1, 2})
        if (s.missing & bit) {
          ComPtr<INetFwRule> r;
          check(CoCreateInstance(__uuidof(NetFwRule), nullptr,
                                 CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&r)));
          GUID id{};
          check(CoCreateGuid(&id));
          wchar_t guid[40];
          StringFromGUID2(id, guid, 40);
          wstring name =
              wstring(L"Riox Network ") + (bit == 1 ? L"TCP " : L"UDP ") + guid;
          check(r->put_Name(Text(name.c_str())));
          check(r->put_ApplicationName(Text(s.program.c_str())));
          check(r->put_Protocol(bit == 1 ? 6 : 17));
          check(r->put_Direction(NET_FW_RULE_DIR_IN));
          check(r->put_Profiles(NET_FW_PROFILE2_PRIVATE));
          check(r->put_RemoteAddresses(Text(L"LocalSubnet")));
          check(r->put_Action(NET_FW_ACTION_ALLOW));
          check(r->put_Enabled(VARIANT_TRUE));
          check(rules->Add(r.Get()));
          added.push_back(name);
        }
    } catch (...) {
      for (auto &n : added)
        rules->Remove(Text(n.c_str()));
      throw;
    }
  }
};
static State inspect() {
  State s;
  auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  try {
    s = Policy().inspect();
  } catch (...) {
    s.title = L"未能读取 Windows 防火墙设置";
    s.message = L"请打开 Windows 安全中心查看专用网络的防火墙状态。";
    s.openSettings = true;
  }
  if (SUCCEEDED(hr))
    CoUninitialize();
  return s;
}
// Reconnect independently after UAC. No arbitrary path or rule is accepted.
static int configure() {
  try {
    Policy p;
    auto s = p.inspect();
    if (!s.canAdd) {
      MessageBoxW(nullptr, s.message.c_str(), L"Riox", MB_ICONINFORMATION);
      return 1;
    }
    auto message =
        L"允许 Riox 接收局域网连接？\n\n程序位置  " +
        filesystem::path(s.program).parent_path().wstring() +
        L"\n\n仅限专用网络的本地子网，允许 " +
        (s.missing == 3   ? L"TCP 和 UDP"
         : s.missing == 1 ? L"TCP"
                          : L"UDP") +
        L"。";
    if (MessageBoxW(nullptr, message.c_str(), L"Riox 防火墙配置",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
      return 2;
    p.add(s);
    return 0;
  } catch (...) {
    MessageBoxW(nullptr, L"配置失败，请检查管理员权限和系统策略。", L"Riox",
                MB_ICONERROR);
    return 1;
  }
}
} // namespace firewall
