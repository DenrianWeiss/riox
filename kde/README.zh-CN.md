# KDE Plasma 6 的 Riox 窗口共享

在共享窗口的 **KDE Wayland 源端** 安装。接收端无需安装。默认不安装、不启用自动共享。独立虚拟会话不使用此插件。

## 选择授权范围

- **系统选窗**由系统对话框授权。若系统允许记住窗口，下次可恢复同一选择。应用关闭、标题变化或授权失效时，KDE 可能再次要求选窗。KWin 脚本可帮助识别应用和图标，不需要授予下文的原生桌面接口。
- **按应用自动共享**适用于希望某个应用新开的窗口也能立即连接的情形。它需要启用脚本、桌面允许 Riox 使用原生窗口接口，并在 Riox 中明确开启共享、选定接收设备和允许的应用。授权应用今后新开的文档窗口也会共享。建议只选需要的应用。
- **全部应用**会覆盖符合规则的现有和新开应用窗口。只有用户明确选择此范围才会启用。两种自动模式均只读，不采集整块屏幕，不发送远程输入。锁屏、关闭脚本或丢失授权时停止提供窗口，无法确认授权时不传输。

## 安装与启用

在 KDE 系统设置中搜索「KWin 脚本」，选择「导入 KWin 脚本」，打开解压目录的 `share/riox/kwin/riox-window-identity.kwinscript`。必要时重新打开设置页，勾选「Riox 窗口共享」并应用。旧版名称为「Riox 共享窗口识别」，自动模式需要插件 1.1 或更新版本。

也可从解压目录以桌面用户身份运行安装命令，再去系统设置勾选。

```sh
kpackagetool6 --type=KWin/Script --install ./share/riox/kwin/riox-window-identity.kwinscript
```

### 自动模式的系统权限

KWin 的原生接口受桌面版本、会话类型和打包方式限制。部分 Plasma 6 版本只向注册了相应接口的本机桌面组件开放。仅当你希望此电脑自动共享，且信任当前安装目录与其程序时，才为实际使用的 `bin/rioxd` 注册桌面组件。注册会赋予这一可执行文件读取当前用户窗口信息及请求窗口画面的能力，应确保程序和父目录不能被其他用户替换。

从确定长期使用的解压目录执行以下命令。脚本只在当前用户的应用目录创建一个隐藏入口，遇到同名文件会退出。请勿以 root 身份执行。

```sh
python3 - <<'PY'
import os
from pathlib import Path
helper = Path("bin/rioxd").resolve(strict=True)
if not helper.is_file() or not os.access(helper, os.X_OK):
    raise SystemExit("未找到可执行的窗口共享程序")
if any(c.isspace() or c in '\"\\$%`<>~|&;*?#()' or c == "'" for c in str(helper)):
    raise SystemExit("请使用不含空格或特殊字符的安装目录")
name = "org.cirnobox.Riox.KWin.desktop"
source = Path("share/riox/kwin", name + ".in").read_text()
apps = Path(os.getenv("XDG_DATA_HOME") or Path.home()/".local/share") / "applications"
apps.mkdir(parents=True, exist_ok=True)
with (apps / name).open("x", encoding="utf-8") as out:
    out.write(source.replace("@RIOXD@", str(helper)))
PY
kbuildsycoca6 --noincremental
```

重新启动共享。如果系统仍未提供所需接口，请使用系统选窗。不要关闭 KWin 的权限检查。更换安装路径时先移除旧条目，再按新路径注册。

## 运行和撤销

在 Riox 的共享设置中选择系统桌面和自动共享的应用，核对接收设备并开启共享。命令行也可明确指定已配对设备和桌面应用标识。例如下面的命令只允许该设备查看 Kate 与 Konsole。

```sh
bin/rioxd share --trust-view-only DEVICE_ID --auto-app org.kde.kate.desktop --auto-app org.kde.konsole.desktop
```

只有明确要授权全部应用时才用单独的 `--auto-app '*'`。它不能与具体应用或 `--remember-windows` 混用。系统选窗记忆使用 `--remember-windows`。

撤销时先在 Riox 中停止共享，并在「KWin 脚本」中取消勾选、应用。若先前为自动模式注册过桌面条目，可删除自己创建的文件并刷新缓存。卸载脚本前先停用。

```sh
rm -i -- "${XDG_DATA_HOME:-$HOME/.local/share}/applications/org.cirnobox.Riox.KWin.desktop"
kbuildsycoca6 --noincremental
kpackagetool6 --type=KWin/Script --remove riox-window-identity
```

## 实现边界

KWin 允许的原生桌面组件会在本机读取顶层窗口身份，按已授权的应用筛选，再由启用的脚本核对窗口 UUID、桌面应用标识和窗口状态。脚本不经 D-Bus 返回窗口列表、标题、进程号或屏幕内容。仅为核对通过的窗口申请单窗口视频流。程序不请求整屏、区域或远程输入。脚本不监听网络，不以标题相似度匹配应用。应用标识由本机桌面报告，不提供对同一用户会话内恶意应用的隔离。

系统选窗模式只检查已授权流的身份提示。KWin 可能在流名中携带桌面应用标识。脚本可将唯一匹配的类名转换成桌面应用标识，匹配不唯一时不给出推测结果。无可用身份的窗口保持独立分组，使用通用图标。

## 开发验证

在 Riox 源码目录运行脚本测试和应用身份探针。探针需要 C++17 编译器和 GIO 开发库。

```sh
node kde/test-script.js
c++ -std=c++17 kde/test-bridge.cpp $(pkg-config --cflags --libs gio-2.0) -o /tmp/riox-kwin-check
/tmp/riox-kwin-check org.kde.kate kate riox-missing-app
```

在已启用脚本的 Plasma Wayland 会话中启动探针，随即打开或聚焦 Kate。探针等待约四秒，精确标识应返回 `org.kde.kate`，未知标识应为空。类名是否可用取决于实际窗口属性。

`kde/test-autocapture.cpp` 是自动模式的隔离集成测试。只可在专用的测试合成器与私有 `dbus-run-session` 中运行。它模拟锁屏服务以验证撤权，并在已有锁屏服务时拒绝运行，不应部署到用户桌面。用 `sh kde/build-check.sh build/kwin-check` 构建探针。在隔离环境中为测试二进制注册上文的桌面接口，启用 KWin 脚本并打开目标应用，再运行 `RIOX_ISOLATED_KWIN_TEST=1 build/kwin-check/test-kde-auto org.kde.kate.desktop`。

参考 [KWin 脚本打包与安装](https://develop.kde.org/docs/plasma/kwin/)、[KDE 系统选窗恢复逻辑](https://github.com/KDE/xdg-desktop-portal-kde/blob/master/src/screencast.cpp)、[KWin 6.6 桌面接口检查](https://github.com/KDE/kwin/blob/Plasma/6.6/src/wayland_server.cpp)、[KDE 窗口管理协议](https://github.com/KDE/plasma-wayland-protocols/blob/master/src/protocols/plasma-window-management.xml)与 [KDE 截屏协议](https://github.com/KDE/plasma-wayland-protocols/blob/master/src/protocols/zkde-screencast-unstable-v1.xml)。
