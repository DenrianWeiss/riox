#pragma once
void settings(UI &u) {
  int sw = 244, x = sw + 35, right = u.w - 34, width = right - x;
  u.sidebar(sw);
  u.label(25, 50, 190, L"设置", 28, ink, true);
  std::vector<W> tabs = {L"通用", L"连接",       L"窗口与输入",
                         L"画面", L"共享与隐私", L"剪贴板与音频", L"通知"};
  wchar_t icons[] = {0xe713, 0xe774, 0xe8a7, 0xe7f4, 0xe72e, 0xe767, 0xe7f4};
  for (int i = 0; i < 7; i++) {
    int y = 100 + i * 54;
    if (i == page) {
      u.box(12, y, sw - 24, 46, 0xd6e4f4);
      u.box(12, y + 10, 3, 26, blue, 1);
    }
    u.symbol(39, y + 23, icons[i]);
    u.label(65, y + 23, 165, tabs[i], 16, ink, i == page);
    u.hit(12, y, sw - 24, 46, [i] { pageTo(i); });
  }
  u.symbol(36, u.height - 44, 0xe72b);
  u.label(62, u.height - 44, 168, L"返回设备");
  u.hit(12, u.height - 66, sw - 24, 48, [] { pageTo(-1); });
  u.label(x, 50, width, tabs.at(page), 28, ink, true);
  bool scoped = page > 0 && page < 4 && !names.empty();
  Id id = scoped ? scope : Id{};
  int top = scoped ? 135 : 86;
  if (scoped) {
    u.label(x, 103, 70, L"应用于");
    u.button(x + 76, 86, 215,
             scope.empty() ? L"所有设备" : wide(names.at(scope)), [] {
               std::vector<W> labels{L"所有设备"};
               std::vector<Id> keys{""};
               for (auto &[key, n] : names) {
                 keys.push_back(key);
                 labels.push_back(wide(n + " (" + key.substr(0, 8) + ")"));
               }
               int k = popup(root, labels);
               if (k >= 0)
                 scope = keys[k];
             });
    if (!scope.empty())
      u.button(x + 310, 86, 172, L"恢复默认", [] {
        for (W k : page == 1 ? std::vector<W>{L"auto", L"retry"}
                   : page == 2
                       ? std::vector<W>{L"ime", L"resize", L"badges", L"view"}
                       : std::vector<W>{L"quality", L"fps"})
          writeSetting(utfKey(scope, k), L"");
        configure(scope);
      });
  }
  auto first = targets[u.h].size();
  auto clip = u.g.Save();
  u.g.SetClip(Gdiplus::Rect(sw, top, u.w - sw, u.height - top));
  int y = top - settingsOffset;
  auto section = [&](W title) {
    u.label(x, y + 24, width, title, 17, ink, true);
    y += 48;
  };
  auto row = [&](wchar_t glyph, W name, W desc = L"") {
    int mid = y + 33;
    u.box(x, y, width, 66, white, 6, edge);
    u.symbol(x + 30, mid, glyph, 20);
    u.label(x + 60, mid - (desc.empty() ? 0 : 11), width - 270, name);
    if (!desc.empty())
      u.label(x + 60, mid + 12, width - 273, desc, 13, muted);
    y += 71;
    return mid;
  };
  auto set = [=](W key, int value) {
    writeSetting(utfKey(id, key), std::to_wstring(value));
    for (auto &[k, g] : groups)
      configure(k);
    if (key == L"hotkey")
      hotkey();
    if (key == L"tab")
      tab = value;
  };
  auto toggle = [&](wchar_t glyph, W title, W key, W desc = L"") {
    int mid = row(glyph, title, desc);
    bool on = pref(key, id);
    bool locked = page == 4 && shareJob;
    u.label(right - 106, mid, 28, on ? L"开" : L"关", 14, muted);
    u.box(right - 77, mid - 11, 46, 22, on ? blue : 0xfafafa, 11,
          on ? blue : muted);
    u.box(right - (on ? 49 : 73), mid - 7, 14, 14, on ? white : muted, 7);
    if (!locked && mid >= top)
      u.hit(right - 115, mid - 25, 110, 50, [=] { set(key, !on); });
  };
  auto select = [&](wchar_t glyph, W title, W key, std::vector<W> choices,
                    W desc = L"") {
    int mid = row(glyph, title, desc), value = pref(key, id);
    if (key == L"fps")
      value = value == 50 ? 2 : value == 30 ? 1 : 0;
    if (value < 0 || value >= int(choices.size()))
      value = 0;
    auto action = [=] {
      if (page == 4 && shareJob)
        return;
      int i = popup(root, choices);
      if (i >= 0)
        set(key, key == L"fps" ? (i == 0 ? 15 : i == 1 ? 30 : 50) : i);
    };
    u.button(right - 218, mid - 17, 194, choices[value],
             mid >= top ? action : Act{});
    u.symbol(right - 42, mid, 0xe70d, 12);
  };
  if (page == 0) {
    section(L"启动与退出");
    int mid = row(0xe7e8, L"登录 Windows 时启动 Riox");
    auto run = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    bool login = !readSetting(L"Riox", L"", run).empty();
    u.button(right - 130, mid - 17, 105, login ? L"已启用" : L"已关闭", [=] {
      writeSetting(L"Riox", login ? L"" : quote(executable().wstring()), run);
    });
    select(0xe8a7, L"关闭管理窗口后", L"close",
           {L"最小化到系统托盘", L"退出 Riox"}, L"收到托盘时保留融合窗口。");
    toggle(0xe946, L"退出时确认", L"confirm",
           L"仍有融合窗口时，退出前先询问。");
    section(L"浏览与启动");
    select(0xe80a, L"默认窗口视图", L"list", {L"缩略图", L"列表"});
    select(0xe718, L"默认应用视图", L"tab",
           {L"已固定", L"全部应用", L"最近使用"});
    select(0xe765, L"打开应用启动器", L"hotkey",
           {L"关闭", L"Ctrl + Alt + 空格", L"Shift + Alt + 空格"});
    mid = row(0xe7f4,L"应用通知",L"选择不发送通知的本机应用");
    u.button(right-165,mid-17,142,L"应用设置…",noticeApps);
  } else if (page == 1) {
    constexpr int amber = 0xa35a00, green = 0x087746;
    auto card = [&](wchar_t icon, int tone, W title, W detail, W button,
                    Act click, bool primary = false) {
      const bool slim = width < 590;
      int height = slim ? 111 : 84;
      u.box(x, y, width, height, white, 9, edge);
      u.box(x + 18, y + 19, 44, 44,
            tone == amber   ? 0xfff4dc
            : tone == green ? 0xe1f5ec
                            : 0xe7f2ff,
            11);
      u.symbol(x + 40, y + 41, icon, 22, tone);
      u.label(x + 78, y + 28, width - 230, title, 16, ink, true);
      u.label(x + 78, y + (slim ? 74 : 55), width - (slim ? 96 : 230), detail,
              13, muted);
      if (click)
        u.button(right - 142, y + 24, 122, button, click, primary);
      y += height + 8;
    };
    if (scope.empty()) {
      bool ready = localNetwork.ready();
      card(0xe7f4, ready ? blue : amber,
           ready ? L"配对设备" : localNetwork.title(),
           ready ? (names.empty()
                        ? W(L"查找附近的电脑")
                        : std::to_wstring(names.size()) + L" 台已配对，" +
                              std::to_wstring(online.size()) + L" 台在线")
                 : localNetwork.detail(0, 0),
           ready ? L"添加设备" : L"重试",
           ready  ? Act{pairDevice}
           : busy ? Act{}
                  : Act{[] { request(Refresh); }},
           true);
      if (checking && fw.title == firewall::State{}.title)
        card(0xe83d, blue, L"正在检查防火墙", L"请稍候", L"", {});
      else if (!fw.found) {
        Act fix = [] {
          checkFirewall();
          repaint();
        };
        W action = L"重新检查";
        if (fw.canAdd) {
          action = L"允许连接";
          fix = allowPrivate;
        } else if (fw.openSettings || fw.openNetwork) {
          bool net = fw.openNetwork;
          action = net ? L"网络设置" : L"防火墙设置";
          fix = [net] {
            if ((INT_PTR)ShellExecuteW(root, L"open",
                                       net ? L"ms-settings:network-status"
                                           : L"windowsdefender://network",
                                       nullptr, nullptr, SW_SHOW) <= 32)
              MessageBoxW(root, L"请从 Windows 设置中打开网络和 Internet。",
                          L"Riox", MB_ICONINFORMATION);
          };
        } else if (fw.retryConnection) {
          action = L"重试";
          fix = [] { request(Refresh); };
        }
        card(0xe83d, amber, fw.title, fw.message, action, fix);
      } else {
        u.symbol(x + 18, y + 16, 0xe73e, 15, green);
        u.label(x + 38, y + 16, width - 50, L"防火墙已允许专用网络连接", 13,
                muted);
        y += 30;
      }
    }
    section(L"自动连接");
    toggle(0xe774, L"上线时自动融合", L"auto");
    toggle(0xe72c, L"断开后自动重连", L"retry");
  } else if (page == 2) {
    section(L"融合窗口");
    toggle(0xe8a7, L"同步窗口大小", L"resize");
    toggle(0xe80a, L"在任务栏图标上显示设备角标", L"badges",
           L"在设备信息中可更换设备标志。");
    section(L"远程输入");
    toggle(0xe72e, L"仅查看", L"view", L"停用向远端发送的键盘和鼠标操作。");
    toggle(0xe765, L"使用本机输入法", L"ime");
  } else if (page == 6) {
    auto c = notices::engine().prefs;
    auto flag = [&](W title,W detail,bool enabled,Act click) {
      int mid = row(0xe7f4,title,detail);
      u.label(right-106,mid,28,enabled?L"开":L"关",14,muted);
      u.box(right-77,mid-11,46,22,enabled?blue:0xfafafa,11,enabled?blue:muted);
      u.box(right-(enabled?49:73),mid-7,14,14,white,7);
      u.hit(right-115,mid-25,110,50,click);
    };
    section(L"通知同步");
    flag(L"接收其他设备的通知",L"",c.receive,[]{
      auto n=notices::engine().prefs; n.receive=!n.receive; notices::engine().configure(n);
      if(n.receive) notices::registerReceiver();
    });
    flag(L"发送本机通知",L"直接配对的设备会收到完整内容，包括验证码。",c.send,[]{
      auto n=notices::engine().prefs; n.send=!n.send; notices::engine().configure(n);
      if(n.send) notices::permit();
    });
    flag(L"同步清除",L"手动清除通知时，一并清除来源设备上的原通知。",c.clear,[]{
      auto n=notices::engine().prefs; n.clear=!n.clear; notices::engine().configure(n);
    });
    int mid=row(0xe81c,L"历史保留时间");
    u.button(right-218,mid-17,194,c.days?std::to_wstring(c.days)+L" 天":W(L"不保存"),[]{
      int i=popup(root,{L"不保存",L"1 天",L"7 天",L"30 天"});
      if(i>=0){ auto n=notices::engine().prefs; const int days[]={0,1,7,30}; n.days=days[i]; notices::engine().configure(n); }
    });
    section(L"接收以下设备的通知");
    if(c.paired.empty()) row(0xe8a7,L"暂无已配对的设备");
    for(auto &k:c.paired) flag(names.count(k)?wide(names.at(k)):wide(k),L"",!c.muted.count(k),[k]{
      auto n=notices::engine().prefs;
      if(!n.muted.erase(k)) n.muted.insert(k);
      notices::engine().configure(n);
    });
    if (!c.paired.empty()) section(L"向以下设备发送通知（含验证码）");
    for (auto &k : c.paired)
      flag(names.count(k) ? wide(names.at(k)) : wide(k), L"", !c.noSend.count(k), [k] {
        auto n = notices::engine().prefs;
        if (!n.noSend.erase(k)) n.noSend.insert(k);
        notices::engine().configure(n);
      });
    mid=row(0xe713,L"设置向导");
    u.button(right-165,mid-17,142,L"重新设置…",noticeWizard);
  } else if (page == 5) {
    section(L"剪贴板");
    select(0xe77f, L"同步范围", L"sync.global",
           {L"当前焦点窗口", L"所有控制设备"});
    select(0xe8fd, L"内存历史", L"sync.history",
           {L"20 条，64 MiB", L"50 条，256 MiB"});
    select(0xe8b7, L"发送前确认", L"sync.limit",
           {L"1 GiB", L"100 MiB", L"500 MiB"}, L"跨设备剪切保留源文件");
    section(L"音频默认值");
    select(0xe767, L"音频编码", L"sync.defaultCodec",
           {L"自动", L"PCM", L"FLAC", L"Opus"});
    toggle(0xe74f, L"默认关闭声音同步", L"sync.silent");
    toggle(0xe767, L"保留源设备播放", L"sync.local",
           L"单独静音不可用时将静音整台设备");
  } else if (page == 3) {
    section(L"融合窗口");
    select(0xe7f4, L"允许接收的编码", L"quality",
           {L"自动", L"仅无损分块", L"H.264 与无损分块"});
    select(0xe72c, L"每台设备的帧率上限", L"fps",
           {L"15 帧/秒", L"30 帧/秒", L"50 帧/秒"});
    section(L"窗口预览");
    row(0xe80a, L"缩略图每 10 秒更新一次", L"可见窗口实时显示，最小化时暂停。");
  } else {
    int mid = row(0xe72d, L"共享本机",
                  shareJob ? L"重启后自动恢复共享。修改权限前请先关闭共享。"
                           : L"共享已关闭，其他设备无法浏览本机窗口。");
    u.button(right - 166, mid - 17, 141, shareJob ? L"关闭共享" : L"开启共享",
             share, !shareJob);
    section(L"设备访问权限");
    if (names.empty())
      u.label(x, y + 20, width, L"暂无可授权的设备，请先添加设备", 14, muted),
          y += 50;
    for (auto &[key, n] : names) {
      mid = row(0xe7f4, wide(n), wide(key.substr(0, 18)));
      std::vector<W> choices{L"不允许", L"仅查看", L"控制，按全局设置启动",
                             L"全部授权", L"查看与控制"};
      int a = std::clamp(pref(L"access", key), 0, 4);
      u.button(right - 172, mid - 17, 148, choices[a], [key = key, choices] {
        if (shareJob)
          return;
        int j = popup(root, choices);
        if (j >= 0)
          writeSetting(utfKey(key, L"access"), std::to_wstring(j));
      });
    }
    section(L"共享范围");
    select(0xe80a, L"发布应用", L"only",
           {L"所有可见的桌面应用", L"仅发布指定应用"});
    mid = row(0xe8b7, L"应用目录与黑名单",
              L"指定应用与启动器 ID、窗口路径可分别添加。");
    u.button(right - 165, mid - 17, 142, L"编辑规则…", editRules);
    toggle(0xe8a7, L"允许远程启动已发布的应用", L"allowLaunch",
           L"仅影响选择按全局设置启动的设备。");
  }
  u.g.Restore(clip);
  for (size_t i = first; i < targets[u.h].size(); ++i)
    targets[u.h][i].box.top = std::max<LONG>(top, targets[u.h][i].box.top);
  auto limit = std::max(0, y + settingsOffset + 42 - u.height);
  if (settingsOffset > limit) {
    settingsOffset = limit;
    repaint();
  }
  if (limit > 0)
    u.box(u.w - 7, top + (u.height - top - 64) * settingsOffset / limit, 4, 62,
          0xa3acba, 2);
}
