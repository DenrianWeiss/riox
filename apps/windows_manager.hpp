#pragma once
void browserMode(bool on) {
  browsing = on;
  trail.clear();
  gridOffset = 0;
  editing = false;
  ++browseGeneration;
  ShowWindow(search, !on && page < 0 ? SW_SHOW : SW_HIDE);
  if (on && !selected.empty())
    request(Browse);
  else if (!on)
    status = selected.empty() ? L"请选择设备" : L"双击应用即可在远端打开";
  repaint();
}
void browser(UI &u, int left, int y, int width) {
  u.button(left, y, 94, L"返回应用", [] { browserMode(false); });
  if (!trail.empty())
    u.button(left + 102, y, 85, L"上一级", [] {
      trail.pop_back();
      request(Browse, trail.empty() ? Id{} : trail.back().first);
    });
  W path = L"目标机";
  for (auto &part : trail)
    path += L" / " + part.second;
  u.label(left + 200, y + 17, width - 205, path, 14);
  std::vector<std::pair<Id, Id>> sorted(entries.begin(), entries.end());
  std::sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) {
    return a.first[0] != b.first[0] ? a.first[0] == 'd' : a.second < b.second;
  });
  int rows = std::max(1, (u.height - y - 94) / 37);
  gridOffset =
      std::clamp(gridOffset, 0, std::max(0, int(entries.size()) - rows));
  int i = -gridOffset;
  for (auto &[id, name] : sorted) {
    bool dir = id[0] == 'd';
    if (i >= rows)
      break;
    if (i >= 0) {
      int top = y + 45 + i * 37;
      u.box(left, top, width, 34, white, 4);
      u.symbol(left + 20, top + 17, dir ? 0xe8b7 : 0xe8a7, 17, blue);
      u.label(left + 43, top + 17, width - 135, wide(name), 14);
      u.label(left + width - 68, top + 17, 60, dir ? L"打开" : L"启动", 14,
              blue);
      u.hit(left, top, width, 34, [name = name, id = id] {
        if (id[0] == 'd') {
          trail.emplace_back(id, wide(name));
          request(Browse, id);
        } else
          request(RunFile, id);
      });
    }
    i++;
  }
}
void applications(UI &u, int left, int y, int width, bool quick) {
  HWND edit = quick ? quickSearch : search;

  int top = quick ? 124 : y + 52;
  if (quick) {
    u.button(left, 16, 174,
             selected.empty() ? L"选择设备" : wide(names.at(selected)), [] {
               std::vector<Id> ids;
               std::vector<W> labels;
               for (auto &[k, v] : names) {
                 ids.push_back(k);
                 labels.push_back(wide(v));
               }
               int i = popup(launcher, labels);
               if (i >= 0) {
                 browserMode(false);
                 choose(ids[i]);
               }
             });
    y = 71;
  }
  int sw = quick ? width - 194 : std::min(285, width - 362);
  int sx = left + width - sw, sy = quick ? 16 : y;
  u.box(sx, sy, sw, 35, white, 5, edge);
  u.symbol(sx + 18, sy + 17, 0xe721, 16, muted);
  moveEdit(edit, sx + 35, sy + 5, sw - 45);
  for (int i = 0; i < 4; i++) {
    int xx = left + i * 88;
    u.label(xx, y + 17, 90,
            std::vector<W>{L"已固定", L"应用", L"最近使用", L"系统工具"}[i], 16,
            tab == i ? ink : muted, tab == i);
    if (tab == i)
      u.box(xx + 7, y + 35, 34, 3, blue, 1);
    u.hit(xx, y, 88, 38, [i] {
      tab = i;
      gridOffset = quickOffset = 0;
      editing = false;
      SetWindowTextW(search, L"");
      SetWindowTextW(quickSearch, L"");
    });
  }
  auto ids = filtered(edit, tab);
  int cols = std::max(1, width / 112), step = width / cols;
  int rows = std::max(1, (u.height - top - 41) / 99);
  auto &offset = quick ? quickOffset : gridOffset;
  offset = std::clamp(offset, 0,
                      std::max(0, (int(ids.size()) + cols - 1) / cols - rows));
  auto pins = lines(utfKey(selected, L"pins"));
  if (ids.empty())
    u.label(left, top + 40, width,
            tab == 0 ? L"尚未固定应用，请在应用中编辑固定项"
                     : L"暂无匹配的应用",
            14, muted, false, true);
  for (int i = 0; i < cols * rows && i + offset * cols < int(ids.size()); i++) {
    auto id = ids[i + offset * cols];
    auto name = wide(catalog.at(id));
    int x = left + (i % cols) * step, c = x + step / 2,
        yy = top + i / cols * 99;
    bool pinned = std::find(pins.begin(), pins.end(), id) != pins.end();
    if (!drawIcon(u, id, c - 23, yy + 8)) {
      paintIcon(u, LoadIconW(nullptr, IDI_APPLICATION), c - 23, yy + 8, 46);
    }
    if (pref(L"badges", selected))
      u.badge(c + 8, yy + 38, 19, selected);
    if (editing && !quick)
      u.symbol(c - 34, yy + 16, pinned ? 0xe735 : 0xe734, 17,
               pinned ? blue : muted);
    if (name.size() > 12) {
      auto split = name.find_last_of(L" -_", 12);
      if (split == W::npos || split < 5)
        split = 12;
      u.label(x + 1, yy + 68, step - 2, name.substr(0, split), 13, ink, false,
              true);
      u.label(x + 1, yy + 86, step - 2, name.substr(split), 13, ink, false,
              true);
    } else
      u.label(x + 1, yy + 75, step - 2, name, 14, ink, false, true);
    u.hit(
        x, yy, step, 97,
        [id, quick] {
          if (editing && !quick)
            remember(selected, id, true);
          else
            request(Open, id);
        },
        !quick && !editing);
  }
  u.label(left, u.height - 25, width - (quick ? 122 : 224),
          editing && !quick       ? L"单击应用添加或取消固定"
          : quick && !ids.empty() ? L"单击启动远程应用"
                                  : status,
          13, muted);
  if (!quick) {
    u.label(left + width - 90, u.height - 25, 91,
            editing ? L"完成" : L"编辑固定项", 14, blue);
    u.hit(left + width - 94, u.height - 45, 95, 42, [] {
      editing = !editing;
      if (editing)
        tab = 1;
      gridOffset = 0;
    });
  }
  int bx = left + width - (quick ? 103 : 206);
  u.label(bx, u.height - 25, 103, L"浏览目录", 14, blue);
  u.hit(bx, u.height - 45, 96, 42, [] {
    ShowWindow(launcher, SW_HIDE);
    showManager();
    pageTo(-1);
    browserMode(true);
  });
}
int appTop = 0;
void manager(UI &u) {
  int sw = std::min(266, u.w / 4), x = sw + 32, right = u.w - 32,
      width = right - x;
  u.sidebar(sw);
  wchar_t hostname[256]{};
  DWORD n = 256;
  GetComputerNameW(hostname, &n);
  u.symbol(30, 40, 0xe7f4);
  u.label(54, 38, sw - 64, hostname, 18, ink, true);
  u.label(54, 63, sw - 64, L"本机", 13, muted);
  u.button(sw-115,48,101,L"添加设备",pairDevice);
  int y = 100 - deviceOffset;
  auto clip = u.g.Save();
  u.g.SetClip(Gdiplus::Rect(0, 88, sw, u.height - 211));
  for (bool active : {true, false}) {
    bool first = true;
    for (auto &[key, name] : names)
      if (bool(groups.count(key)) == active) {
        if (first) {
          u.label(21, y + 12, sw - 44, active ? L"融合中" : L"其他设备", 14,
                  muted, true);
          y += 38;
          first = false;
        }
        if (key == selected) {
          u.box(11, y, sw - 22, 62, 0xd6e4f4);
          u.box(11, y + 15, 3, 32, blue, 1);
        }
        u.badge(24, y + 13, 36, key);
        u.label(72, y + 20, sw - 113, wide(name), 15, ink, true);
        u.label(72, y + 43, sw - 80,
                (online.count(key) ? L"在线  " : L"离线  ") +
                    wide(key.substr(0, 8)),
                13, muted);
        if (active)
          u.label(sw - 49, y + 31, 34,
                  std::to_wstring(groups.at(key)->views.size()), 14, blue, true,
                  true);
        u.hit(11, y, sw - 22, 62, [key = key] {
          browserMode(false);
          choose(key);
        });
        y += 68;
      }
    if (!first)
      y += 24;
  }
  if (names.empty())
    u.label(24, 134, sw - 36, L"暂无设备", 15, muted);
  u.g.Restore(clip);
  int lim = std::max(0, y + deviceOffset - u.height + 115);
  if (deviceOffset > lim) {
    deviceOffset = lim;
    repaint();
  }
  u.box(19, u.height - 115, sw - 38, 1, edge, 0);
  u.symbol(34, u.height - 84, 0xe72d);
  u.label(60, u.height - 84, 100, L"共享本机");
  u.label(sw - 70, u.height - 84, 68, shareJob ? L"已开启" : L"已关闭", 13,
          muted);
  u.hit(0, u.height - 112, sw, 56, [] { pageTo(4); });
  u.symbol(34, u.height - 32, 0xe713);
  u.label(60, u.height - 32, 100, L"设置");
  bool failed = !localNetwork.ready() &&
                localNetwork.issue != connection::Issue::Starting;
  if (failed || fw.canAdd || fw.openNetwork)
    u.label(sw - 110, u.height - 32, 105, failed ? L"连接异常" : fw.openNetwork ? L"查看网络" : L"检查防火墙",
            13, blue);
  u.hit(0, u.height - 55, sw, 55,
        [failed] { pageTo(failed || fw.canAdd || fw.openNetwork ? 1 : 0); });
  auto g = groups.count(selected) ? groups.at(selected).get() : nullptr;
  u.label(x, 48, width - 271,
          names.count(selected) ? wide(names.at(selected)) : L"远程设备", 26,
          ink, true);
  W state = failed                  ? localNetwork.title()
            : selected.empty()      ? names.empty() ? L"点击左侧“添加设备”与另一台电脑配对" : L"请选择要连接的设备"
            : !g                    ? L"未融合"
            : !g->lastError.empty() ? L"连接中断，正在重试。检查网络和防火墙"
            : g->views.empty()      ? L"等待共享窗口"
            : g->views.begin()->second->s.control ? L"已融合，可控制"
                                                  : L"已融合，仅查看";
  u.label(x, 84, width - 35, state, 14, muted);
  u.hit(x, 68, width - 45, 33, [] { pageTo(1); });
  u.symbol(right-244,47,0xe7f4);
  u.hit(right-263,28,38,38,noticeHistory);
  u.symbol(right - 200, 47, 0xe72c);
  u.hit(right - 219, 27, 38, 40, [] {
    request(Refresh);
    if (!selected.empty())
      request(Devices);
    if (!fw.program.empty())
      checkFirewall();
  });
  if (!selected.empty()) {
    u.symbol(right - 155, 47, 0xe946);
    u.hit(right - 175, 27, 40, 40, [] {
      auto id = selected;
      int i = popup(root, {L"更换设备标志…", L"设备偏好设置", wide(id)});
      if (i == 0 && id == selected) {
        pickBadge();
        configure(id);
      }
      if (i == 1 && names.count(id)) {
        scope = id;
        pageTo(1);
      }
    });
    u.button(
        right - 122, 30, 122, g ? L"断开融合" : L"融合", [] { fuse(selected); },
        !g);
  }
  if (!browsing)
    u.label(x, 142, width - 115,
            L"已打开的窗口  " + std::to_wstring(g ? g->views.size() : 0), 19,
            ink, true);
  if (!browsing && g && g->hasSeparated())
    u.button(x + 166, 125, 94, L"全部恢复", [key = selected] {
      if (groups.count(key)) groups[key]->restoreAll();
      repaint();
    });
  if (browsing) {
    appTop = 126;
    browser(u, x, appTop, width);
    u.label(x, u.height - 24, width, status, 13, muted);
    return;
  }
  if (g)
    for (int i = 0; i < 2; i++) {
      int pos = right - ((g->link->outputAvailable || g->link->privacyStatus()) ? 300 : 175) + 42 * i;
      u.symbol(pos + 18, 142, i ? 0xe767 : 0xe77f, 17);
      u.hit(pos, 125, 36, 34, [cfg = g->link->sync, i, key = selected] {
        riox::SyncControls panel(cfg, i, [key](std::string k, int v) {
          writeSetting(wide(riox::SyncControls::key(key, k)),
                       std::to_wstring(v));
        });
        std::vector<W> labels;
        for (auto &entry : panel.items)
          labels.push_back(wide(entry.first));
        auto n = popup(root, labels);
        if (n >= 0)
          panel.items[n].second();
        repaint();
      });
    }
  if (g && (g->link->outputAvailable || g->link->privacyStatus())) {
    u.button(
        right - 210, 125, 112,
        g->link->privacyStatus() ? (g->link->privacyStatus() == 2 ? L"隐私屏已开" : g->link->privacyStatus() == 3 ? L"隐私屏已停" : L"显示选项") : g->link->wantOutput ? L"窗口融合" : L"完整虚拟屏",
        [link = g->link] {
          if (auto state = link->privacyStatus()) {
            std::vector<W> items{state == 2 ? L"关闭对方隐私屏" : state == 1 ? L"遮住对方屏幕并暂停对方键鼠" : L"隐私屏已退出或不可用"};
            if (link->outputAvailable) items.push_back(link->wantOutput ? L"窗口融合" : L"完整虚拟屏");
            auto n = popup(root, items);
            if (n == 0 && state <= 2) link->privacyRequest = state == 2 ? 1 : 2;
            if (n != 1) return;
          }
          link->wantOutput = !link->wantOutput;
          windowOffset = 0;
          repaint();
        },
        false);
  }
  bool list = pref(L"list");
  u.box(right - 86, 125, 86, 34, white, 6, edge);
  u.box(right - 83 + 41 * list, 128, 39, 28, 0xdcecff, 4);
  for (int i = 0; i < 2; i++) {
    u.symbol(right - 64 + 41 * i, 142, i ? 0xea37 : 0xe80a, 17,
             i == list ? blue : ink);
    u.hit(right - 86 + 43 * i, 125, 43, 34, [i] {
      writeSetting(L"list", std::to_wstring(i));
      windowOffset = 0;
    });
  }
  appTop = std::min(475, u.height - 206);
  int top = 180, ht = appTop - top - 42;
  if (!g || g->views.empty()) {
    u.symbol(x + width / 2, top + ht / 2 - 23, 0xe8a7, 32, muted);
    u.label(x, top + ht / 2 + 24, width,
            g ? L"等待远端打开窗口" : L"选择设备并点击“融合”以查看窗口", 15,
            muted, false, true);
  } else {
    int cols = list ? 1 : std::max(1, width / 260),
        rows = list ? std::max(1, ht / 53) : 1;
    int cw = (width + 16) / cols - 16, ch = ht / rows;
    windowOffset = std::clamp(
        windowOffset, 0,
        std::max(0, (int(g->views.size()) + cols - 1) / cols - rows));
    int j = -windowOffset * cols;
    for (auto &[wid, view] : g->views) {
      int i = j++;
      if (i < 0 || i >= rows * cols)
        continue;
      int left = x + (cw + 16) * (i % cols), yy = top + i / cols * ch;
      auto &v = *static_cast<WinView *>(view.get());
      u.box(left, yy, cw, ch - 4, white, 8, edge);
      if (!list)
        u.preview(v, left + 3, yy + 3, cw - 6, ch - 68);
      int cy = yy + ch - (list ? ch / 2 : 34);
      if (v.appIcon()) {
        paintIcon(u, v.appIcon(), left + 12, cy - 16, 32);
      }
      u.label(left + 54, cy - 10, cw - 98, wide(v.s.window.title), 14, ink,
              true);
      u.label(left + 54, cy + 12, cw - 98, v.separated ? L"已分离" : wide(v.s.window.app), 12, muted);
      if (v.separated) u.label(left + cw - 43, cy, 43, L"恢复", 13, blue, true, true);
      else u.symbol(left + cw - 24, cy, 0xe8a7, 16, muted);
      u.hit(left, yy, cw, ch - 4, [key = selected, wid = wid] {
        if (groups.count(key) && groups[key]->views.count(wid))
          static_cast<WinView *>(groups[key]->views[wid].get())->focus();
      });
      u.hit(left + cw - 43, cy - 22, 43, 44, [key = selected, wid = wid] {
        if (groups.count(key) && groups[key]->views.count(wid))
        {
          auto &v = groups[key]->views[wid];
          if (v->separated) static_cast<WinView *>(v.get())->focus();
          else v->emitEvent(riox::Detach);
          repaint();
        }
      });
    }
  }
  u.box(x, appTop - 19, width, 1, edge, 0);
  applications(u, x, appTop, width, false);
}
