#pragma once
#include "srvx.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace riox {
srvx_client *openMediaClient();
namespace pairing {
using Text = std::string;
using Value = std::unique_ptr<srvx_value, decltype(&srvx_value_free)>;
using Client = std::unique_ptr<srvx_client, decltype(&srvx_client_close)>;
inline Text field(const srvx_value *v, const char *key) {
  auto s = srvx_value_string(srvx_value_get(v, key));
  return s ? s : "";
}
inline Value call(srvx_client *c, const char *method,
                  std::initializer_list<srvx_arg> args = {}) {
  srvx_value *out = nullptr;
  if (srvx_call(c, method, args.begin(), args.size(), &out)) {
    Text code = srvx_error_code();
    throw std::runtime_error(
        code == "INVALID_ADDRESS"
            ? "请输入单个有效的 IP 地址，端口范围为 1 到 65535。"
        : code == "ALREADY_JOINED" ? "两台电脑已在不同设备组，无法直接合并。"
        : code == "EXPIRED"        ? "配对已超时，请重新邀请。"
        : code == "BUSY" ? "已有配对正在进行，请先关闭另一个配对窗口。"
        : code == "INVITE_INVALID" ? "邀请文件无效，请重新导出。"
        : code == "UNKNOWN_METHOD"
            ? "正在运行旧版网络组件。请重启电脑后打开新版 Riox。"
            : "无法发起配对，请检查本机网络连接及两端版本。");
  }
  return Value(out, srvx_value_free);
}
struct Target {
  Text name, address, id;
  Text label() const { return name + "    " + address; }
};
inline std::vector<Target> discover() {
  Client client(openMediaClient(), srvx_client_close);
  auto result = call(client.get(), "pair.nearby");
  std::vector<Target> items;
  for (size_t i = 0; i < srvx_value_count(result.get()); ++i) {
    auto x = srvx_value_at(result.get(), i);
    items.push_back({field(x, "name"), field(x, "address"), field(x, "id")});
  }
  std::sort(items.begin(), items.end(),
            [](auto &a, auto &b) { return a.id < b.id; });
  return items;
}

// Each frontend owns this object for the lifetime of its modal dialog.
// Closing the control socket also cancels a still pending invitation.
struct Dialog {
  enum Page { Home, Manual, Wait, Verify, Done, Failed } page = Home;
  static constexpr int byIP = -2, saveFile = -3, openFile = -4;
  Text title = "附近设备", body = "正在查找…", action = "配对", id, name, code,
       address, local;
  static constexpr const char *placeholder =
      "192.168.1.20 或 192.168.1.20:47839";
  std::vector<Text> choices;
  bool listening = false;
  void manualPage() {
    page = Manual;
    title = "输入 IP 地址";
    body = "优先使用附近设备的端口，未发现时尝试 47839。";
    action = "连接";
    choices.clear();
  }
  void begin() try {
    if (!client)
      client.reset(openMediaClient());
    auto v =
        call(client.get(), "pair.listen", {{"mode", SRVX_STRING, "auto", 0}});
    local = field(v.get(), "addresses");
    listening = true;
  } catch (const std::exception &e) {
    fail(e.what());
  }
  void reset() {
    bool view = limited;
    client.reset();
    *this = Dialog{};
    limited = view;
    begin();
  }
  bool all = false;
  int access = 0;
  bool limited = false;
  Client client{nullptr, srvx_client_close};
  std::vector<Target> targets;
  std::future<std::vector<Target>> search;
  std::chrono::steady_clock::time_point next{};
  void fail(Text error) {
    client.reset();
    listening = false;
    page = Failed;
    title = "配对未完成";
    body = std::move(error);
    action = "重试";
    choices.clear();
  }
  void proceed(int index, const std::filesystem::path &path = {}) try {
    if (page == Failed) {
      reset();
      return;
    }
    if (page == Home && index == byIP) {
      manualPage();
      return;
    }
    if (!client)
      client.reset(openMediaClient());
    if (page == Manual) {
      call(client.get(), "pair.connect",
           {{"manual", SRVX_STRING, address.c_str(), 0}});
      title = "正在连接";
      body = address;
    } else if (page == Home && index == saveFile) {
      if (path.empty())
        return;
      auto reply =
          call(client.get(), "pair.listen", {{"mode", SRVX_STRING, "file", 0}});
      std::ofstream output(path, std::ios::binary);
      output << field(reply.get(), "file");
      output.close();
      if (!output)
        return fail("文件未保存，请选择其他位置。");
      title = "等待对方打开邀请";
      body = "请保持窗口打开。邀请 10 分钟内有效。";
    } else if (page == Home && index == openFile) {
      if (path.empty())
        return;
      std::ifstream input(path, std::ios::binary);
      char data[4097];
      input.read(data, sizeof data);
      if (!input.eof() || !input.gcount())
        return fail("无法读取邀请文件。");
      Text file(data, input.gcount());
      if (file.find(char(0)) != Text::npos)
        return fail("邀请文件格式错误。");
      call(client.get(), "pair.connect",
           {{"file", SRVX_STRING, file.c_str(), 0}});
      title = "正在连接邀请方";
      body = "请稍候…";
    } else if (page == Home) {
      if (index < 0 || size_t(index) >= targets.size())
        return;
      auto &target = targets[index];
      call(client.get(), "pair.connect",
           {{"address", SRVX_STRING, target.address.c_str(), 0},
            {"id", SRVX_STRING, target.id.c_str(), 0}});
      title = "正在连接";
      body = target.name;
    } else if (page == Verify) {
      if (index < 0 || size_t(index) >= choices.size())
        return;
      call(client.get(), "pair.confirm",
           {{"code", SRVX_STRING, code.c_str(), 0}});
      all = index == 0;
      access = limited ? (index < 2 ? 1 : 0) : 3 - index;
      title = "等待双方确认";
      body = "请在对方电脑上确认 " + code + "。";
    } else
      return;
    page = Wait;
    choices.clear();
    action.clear();
  } catch (const std::exception &e) {
    if (page == Manual) {
      body = e.what();
      return;
    }
    fail(e.what());
  }
  bool tick(bool browse = true) try {
    using namespace std::chrono_literals;
    if (page != Wait && page != Verify && !listening)
      return false;
    if (page == Done)
      return false;
    auto v = call(client.get(), "pair.status");
    auto state = field(v.get(), "state");
    if (state == "waiting" && page == Home && browse) {
      auto now = std::chrono::steady_clock::now();
      if (!search.valid() && now >= next)
        search = std::async(std::launch::async, discover);
      if (!search.valid() || search.wait_for(0ms) != std::future_status::ready)
        return false;
      auto found = search.get();
      next = now + 2s;
      std::vector<Text> labels;
      for (auto &t : found)
        labels.push_back(t.label());
      Text hint = found.empty() ? "未发现设备，请确认对方已打开 Riox。"
                                : "选择一台电脑，在两端核对数字。";
      bool changed = labels != choices || hint != body;
      targets = std::move(found);
      choices = std::move(labels);
      body = hint;
      return changed;
    }
    if (state == "select") {
      if (page != Wait) return false;
      auto list = srvx_value_get(v.get(), "choices");
      targets.clear();
      choices.clear();
      for (size_t i=0; i<srvx_value_count(list); ++i) {
        auto item = srvx_value_at(list, i);
        targets.push_back({field(item,"name"),field(item,"address"),field(item,"id")});
        choices.push_back(targets.back().label());
      }
      page = Home;
      title = "选择设备或工作空间";
      body = "此 IP 有多个实例，请核对名称和端口。";
      action = "配对";
      return true;
    }
    if (state == "failed") {
      if (!address.empty() && code.empty()) {
        client.reset();
        listening = false;
        manualPage();
        auto reason = field(v.get(), "reason");
        auto endpoint = field(v.get(), "endpoint");
        body = reason == "MEMBER" ? "此地址是本机或已配对设备，请查看设备列表。"
             : reason == "GROUPED" ? "双方已有独立设备组，无法直接合并。"
             : reason == "TIMEOUT" ? "连接超时，请核对目标网卡地址和防火墙。"
             : reason == "REFUSED" ? "端口拒绝连接，请核对对方显示的 IP 和端口。"
             : reason == "NO_ROUTE" ? "无法到达该地址，请检查网卡和网络路由。"
             : reason == "HANDSHAKE" ? "无法验证对方，请核对地址、端口和版本。"
             : "未收到配对响应，请确认对方已打开 Riox 且未在配对。";
        if (!endpoint.empty()) {
          title = "未能连接 " + endpoint;
          if (reason == "TIMEOUT" || reason == "NO_ROUTE" || reason == "REFUSED")
            body += " 也可从附近设备选择在线地址。";
        }
        return true;
      }
      fail("连接已断开或对方已取消，请重试。");
      return true;
    }
    if (state == "done") {
      if (id.empty() || id != field(v.get(), "id") || code.empty())
        fail("设备身份发生变化，请重新核对。");
      else {
        page = Done;
        client.reset();
      }
      return true;
    }
    if (state != "verify" || page == Verify)
      return false;
    page = Verify;
    id = field(v.get(), "id");
    name = field(v.get(), "name");
    code = field(v.get(), "code");
    title = "核对数字    " + code;
    verificationChoices();
    action = "数字一致";
    return true;
  } catch (const std::exception &e) {
    fail(e.what());
    return true;
  }
  void verificationChoices() {
    body = name + "\n";
    if (limited) {
      body += "Wayland 桌面仅可查看。全部授权还会同步通知，包括验证码。";
      choices = {"全部可用权限", "仅查看", "仅配对，不共享"};
    } else {
      body += "全部授权后立即共享窗口，允许控制、浏览全盘和启动应用，"
              "同步剪贴板、文件、声音和通知（含验证码）。";
      choices = {"全部授权", "查看与控制", "仅查看", "仅配对，不共享"};
    }
  }
};

// The listener and modal must share the same IPC connection. srvxd cancels
// a pending request when its owner closes, and renews discovery on status.
class Listener {
  using Ptr = std::shared_ptr<Dialog>;
  Ptr idle;
  std::weak_ptr<Dialog> modal;
  std::future<Ptr> pending;
  std::chrono::steady_clock::time_point next{};
  void collect() {
    if (pending.valid()) idle = pending.get();
  }
public:
  bool incoming() {
    using namespace std::chrono_literals;
    if (!modal.expired() ||
        (pending.valid() && pending.wait_for(0ms) != std::future_status::ready))
      return false;
    collect();
    if (idle && idle->page == Dialog::Verify) return true;
    auto now = std::chrono::steady_clock::now();
    if (now < next) return false;
    next = now + 1s;
    pending = std::async(std::launch::async, [p = std::move(idle)]() mutable {
      if (!p) {
        p = std::make_shared<Dialog>();
        p->begin();
      }
      if (p->listening) p->tick(false);
      return p->page == Dialog::Failed ? Ptr{} : p;
    });
    return false;
  }
  Ptr take(bool limited = false) {
    if (!modal.expired()) return {};
    collect();
    if (!idle) {
      idle = std::make_shared<Dialog>();
      idle->begin();
    }
    idle->limited = limited;
    if (idle->page == Dialog::Verify) idle->verificationChoices();
    modal = idle;
    return std::move(idle);
  }
};
inline Listener listener;
} // namespace pairing
} // namespace riox
