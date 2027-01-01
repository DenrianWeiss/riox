#pragma once
#include "linux_settings.hpp"
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>
namespace ui {
struct SharePlan {
  QStringList desktop, apps;
  QString error;
  QSet<QString> peers;
  explicit SharePlan(const Config &c, bool portal = wayland()) {
    if (!c.value("share").toBool())
      return;
    bool independent = c["virtual"].toBool();
    bool virtualX = !portal;
#ifdef RIOX_VIRTUAL
    if (c.value("virtualBackend").toInt() == 1) virtualX = true;
    if (c.value("virtualBackend").toInt() == 2) virtualX = false;
#else
    virtualX = true;
#endif
    if (independent)
      portal = false;
    desktop << (independent ? "virtual" : "share");
    QStringList launchPeers;
    for (auto k : c.keys())
      if (k.startsWith("trust/")) {
        auto key = k.mid(6);
        if (key.isEmpty() || key == "*")
          continue;
        peers.insert(key);
        const int access = c[k].toInt();
        bool control = !portal && access >= 1 && access <= 3;
        desktop << (control ? "--trust" : "--trust-view-only") << key;
        if (control &&
            (access == 2 || (access == 1 && c.value("launch").toBool())))
          launchPeers << key;
      }
    const bool launch = !launchPeers.isEmpty();
    if (launch) {
      apps << "serve";
      for (auto key : launchPeers)
        apps << "--trust" << key;
    }
    if (desktop.size() == 1)
      error = "请先添加允许访问的设备。";
    else if (!portal && c.value("launch").toBool() && !launch &&
             !desktop.contains("--trust"))
      error = "远程启动需要至少一台有控制权的设备。";
    for (auto k : QStringList{"deny", "deny-title", "deny-process"})
      for (auto line : lines(c[k].toString())) {
        desktop << "--" + k << line;
        if (launch && k == "deny")
          apps << "--deny" << line;
      }
    if (portal) {
      int mode = c.value("waylandMode").toInt();
      if (mode == 1) desktop << "--remember-windows";
      if (mode == 2) {
        auto apps = c.value("waylandApps").toStringList();
        if (apps.isEmpty() || apps.contains("*") || apps.size() > 512)
          error = "请选择 1 至 512 个允许共享的应用。";
        for (const auto &app : apps) desktop << "--auto-app" << app;
      }
      if (mode == 3) desktop << "--auto-app" << "*";
      if (mode >= 2 && desktop.contains("--deny-process"))
        error = "自动共享不能核对进程名，请改用应用黑名单。";
      if (mode < 2 && (desktop.contains("--deny") || desktop.contains("--deny-title") ||
                       desktop.contains("--deny-process")))
        error = "系统选窗无法核对黑名单，请使用扩展自动共享或独立虚拟会话。";
    }
    auto limit = c.value("sync.limit").toInt();
    if (limit)
      desktop << "--file-confirm-mib" << (limit == 1 ? "100" : "500");
    if (independent) {
      desktop << "--backend" << (virtualX ? "x11" : "wayland");
      if (!virtualX && c.value("privacy").toBool() && wayland()) {
        auto label = c.value("privacyLabel").toString().simplified().left(80);
        desktop << "--privacy-label" << (label.isEmpty() ? QStringLiteral("Riox 隐私屏") : label);
      }
      desktop << "--size"
              << displaySizes.value(c["resolution"].toInt(),
                                    displaySizes.first());
      if (c["fullOutput"].toBool()) {
        if (desktop.contains("--deny") || desktop.contains("--deny-title") ||
            desktop.contains("--deny-process") || c["selected"].toBool()) {
          error = "已启用黑名单或仅发布指定应用，不能开放完整虚拟屏。";
          return;
        }
        desktop << "--full-output";
      }
      if (launch) {
        desktop << "--allow-launch";
        for (auto key : launchPeers)
          desktop << "--launch-peer" << key;
      }
      apps.clear();
    }
    if (!launch)
      return;
    auto &launcher = independent ? desktop : apps;
    if (c["selected"].toBool()) {
      launcher << (independent ? "--launch-only" : "--only");
      for (auto line : lines(c["publish"].toString()))
        launcher << (independent ? "--launch-publish" : "--publish") << line;
    }
    auto root = c["root"].toString();
    if (!root.isEmpty())
      launcher << "--app-dir" << root;
  }
};
class Sharing : public QObject {
  QProcess windows, apps;
  bool stopping = false;
  QStringList current;

public:
  QSet<QString> active;
  std::function<void(QString)> failure;
  Sharing() {
    for (auto p : {&windows, &apps}) {
      connect(p, &QProcess::finished, this, [this, p] {
        if (stopping)
          return;
        auto message =
            QString::fromUtf8(p->readAllStandardError()).trimmed().right(400);
        stop();
        failure("共享服务已停止  " + message);
      });
    }
  }
  ~Sharing() { stop(); }
  void stop() {
    stopping = true;
    for (auto p : {&apps, &windows})
      if (p->state() != QProcess::NotRunning) {
        p->terminate();
        if (!p->waitForFinished(800)) {
          p->kill();
          p->waitForFinished(1000);
        }
      }
    current.clear();
    active.clear();
    stopping = false;
  }
  bool endsVirtual(const SharePlan &plan) const {
    return current.value(0) == "virtual" && current != plan.desktop + plan.apps;
  }
  bool start(const SharePlan &plan) {
    auto cmd = plan.desktop + plan.apps;
    if (current == cmd)
      return true;
    stop();
    auto exe = QCoreApplication::applicationDirPath() + "/rioxd";
    auto run = [&](QProcess &child, QStringList args) {
      if (args.isEmpty())
        return true;
      auto parentPid = getpid();
      int signal = args.first() == "virtual" ? SIGTERM : SIGKILL;
      child.setChildProcessModifier([parentPid, signal] {
        if (prctl(PR_SET_PDEATHSIG, signal) < 0 || getppid() != parentPid)
          _exit(1);
      });
      child.start(exe, args);
      return child.waitForStarted(1500);
    };
    if (!run(windows, plan.desktop) || !run(apps, plan.apps)) {
      stop();
      return false;
    }
    active = plan.peers;
    current = cmd;
    return true;
  }
};
} // namespace ui
