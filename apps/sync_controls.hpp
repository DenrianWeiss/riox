#pragma once
#include "sync.hpp"
#include <algorithm>
#include <functional>
namespace riox {
struct SyncControls {
  using Item = std::pair<std::string, std::function<void()>>;
  using Store = std::function<void(std::string, int)>;
  std::vector<Item> items;
  static void load(Sync &s, std::function<int(std::string, int)> get) {
    s.volume = std::clamp(get("volume", 100), 0, 100);
    s.codec = std::clamp(get("codec", get("defaultCodec", 0)), 0, 3);
    s.audio = get("audio", !get("silent", 0));
    s.clipboard = get("clipboard", 1);
    s.muteSource = get("mute", !get("local", 0));
    Sync::global = get("global", 0);
    bool more = get("history", 0);
    Sync::historyCount = more ? 50 : 20;
    Sync::historyMiB = more ? 256 : 64;
    int n = get("limit", 0);
    s.threshold = uint64_t(n == 1 ? 100 : n == 2 ? 500 : 1024) << 20;
  }
  SyncControls(std::shared_ptr<Sync> s, bool sound, Store save) {
    auto add = [&](std::string name, std::function<void()> fn) {
      items.emplace_back(name, fn);
    };
    if (!sound) {
      add(s->clipboard ? "暂停剪贴板同步" : "启用剪贴板同步", [=] {
        s->clipboard = !s->clipboard;
        save("clipboard", s->clipboard);
      });
      add(Sync::global ? "同步范围  所有设备  ✓" : "同步范围  当前窗口  ✓",
          [=] {
            Sync::global = !Sync::global;
            save("global", Sync::global);
          });
      if (s->pending && s->progress < 100)
        add("取消传输  " + std::to_string(std::max(0, s->progress.load())) +
                "%",
            [=] { s->cancel = true; });
      int i = 0;
      for (auto label : Sync::history()) {
        add(std::to_string(i + 1) + "  " + label, [i] { Sync::restore(i); });
        ++i;
      }
    } else {
      std::string scope = s->scope == 2   ? "整机声音"
                          : s->scope == 1 ? "应用声音"
                                          : "暂无音轨";
      add(s->audio ? "关闭声音  " + scope : "开启应用声音", [=] {
        s->audio = !s->audio;
        save("audio", s->audio);
      });
      add(s->muteSource ? "恢复源设备播放" : "在源设备静音", [=] {
        s->muteSource = !s->muteSource;
        save("mute", s->muteSource);
      });
      for (int n : {0, 25, 50, 75, 100})
        add(std::string(s->volume == n ? "✓  " : "") + "音量  " +
                std::to_string(n) + "%",
            [=] {
              s->volume = n;
              save("volume", n);
            });
      const char *codecs[] = {"自动", "PCM", "FLAC", "Opus"};
      for (int k = 0; k <= 3; k++)
        add(std::string(s->codec == k ? "✓  " : "") + codecs[k] +
                (!k && s->playing ? "  " + std::string(codecs[s->playing])
                                  : ""),
            [=] {
              s->codec = k;
              save("codec", k);
            });
      std::lock_guard g(s->mutex);
      if (s->scope == 1)
        for (auto &entry : s->apps) {
          auto pid = entry.first;
          int level = s->gains.count(pid) ? s->gains[pid] : 100;
          add(entry.second + "  " + std::to_string(level) + "%", [=] {
            std::lock_guard l(s->mutex);
            s->gains[pid] = level == 0 ? 100 : level - 25;
          });
        }
    }
  }
  static std::string key(std::string id, std::string k) {
    return "sync." +
           ((k == "global" || k == "history" || k == "defaultCodec" ||
             k == "limit" || k == "local" || k == "silent")
                ? ""
                : id + ".") +
           k;
  }
};
} // namespace riox
