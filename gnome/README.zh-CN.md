# Riox 的 GNOME Shell 窗口共享扩展

版本 4 支持[独立虚拟会话隐私屏](../design/Privacy.zh-CN.md)。需在共享设置单独授权，默认关闭。使用本机键鼠可查看退出提示，连按三次 Esc 可立即解除。此功能不改变系统桌面仅查看的授权范围。

版本 2 增加[通知访问](../docs/Notifications.zh-CN.md)。仅在需要提供窗口或发送本机通知的 GNOME Wayland 电脑上安装。在 Riox 中分别启用两项功能。开启通知发送后，本机管理应用可读取通知列表、清除对应通知。锁屏时拒绝访问。扩展默认关闭。启用后，在 Riox 中指定可信设备和允许共享的应用，主动开启共享。之后接收设备连接时可直接获取获准的窗口，打开同一应用的新窗口也会加入共享。自动模式仅查看，不授予输入控制或远程启动权限。

如果只想分享某一次打开的文档，请使用系统选窗。自动共享的授权范围是整个应用，包含它以后打开的其他普通窗口。

## 安装、暂停与移除

1. 确认当前是 GNOME Wayland 桌面，在终端运行 `gnome-shell --version` 查看版本。
2. 用当前桌面用户安装发行包随附的扩展。可将下方的 ZIP 路径改为解压后的实际路径。

   ```sh
   gnome-extensions install ./share/riox/gnome/riox@cirnobox.org.shell-extension.zip
   ```

3. 在 GNOME「扩展」中手动启用「Riox 窗口共享」。如果尚未显示，请先保存工作并注销后重新登录。也可在确认要启用后执行 `gnome-extensions enable riox@cirnobox.org`。
4. 给接收设备授予查看权限，选择应用范围并开启共享。顶栏的 Riox 图标显示待命或当前授权范围。接收设备断开后，状态会在数秒内恢复待命。
5. 在 Riox 停止共享，或在顶栏菜单选择「停止自动共享并禁用扩展」。卸载前应先停止共享，再执行以下命令。

   ```sh
   gnome-extensions disable riox@cirnobox.org
   gnome-extensions uninstall riox@cirnobox.org
   ```

命令行示例仅共享 GNOME 计算器和文本编辑器。请将 `DEVICE_ID` 替换为已配对接收设备的 ID。

```sh
bin/rioxd share --trust-view-only DEVICE_ID \
    --auto-app org.gnome.Calculator.desktop \
    --auto-app org.gnome.TextEditor.desktop
```

每个应用使用一个 `--auto-app`。只有明确同意共享所有符合规则的应用时才使用单独的 `--auto-app '*'`。不能将它和指定应用混用。系统选窗与自动共享是不同的授权模式，不能同时指定 `--remember-windows`。

## 兼容范围

| GNOME Shell | 加载方式和检查结果 |
| --- | --- |
| 44 及更早 | 不支持旧式扩展加载器。请选择系统选窗。 |
| [45](https://gjs.guide/extensions/upgrading/gnome-shell-45.html)、[46](https://gjs.guide/extensions/upgrading/gnome-shell-46.html) | 使用 45 引入的 ES 模块与 Extension 类。已声明兼容，未逐版本实机验证。 |
| [47](https://gjs.guide/extensions/upgrading/gnome-shell-47.html)、[48](https://gjs.guide/extensions/upgrading/gnome-shell-48.html) | 采用标准 PanelMenu 按钮与图标，未使用已变化的颜色或布局接口。未逐版本实机验证。 |
| [49](https://github.com/GNOME/gnome-shell/blob/49.0/js/misc/introspect.js) | 按 Shell 的应用和窗口枚举方式核对了窗口 ID、标题、可见性接口。未实机验证。 |
| [50](https://github.com/GNOME/gnome-shell/blob/50.0/js/misc/introspect.js) | 在 GNOME Shell 50.1 隔离会话中验证了自动共享、动态新增窗口、过滤未选应用和停用扩展后撤销窗口。 |
| 51 及更高 | 未声明兼容，需核对新版本后再启用。 |

系统必须允许当前用户访问 GNOME Shell、Mutter 和 PipeWire。[Mutter ScreenCast](https://github.com/GNOME/mutter/blob/main/data/dbus-interfaces/org.gnome.Mutter.ScreenCast.xml) 是 GNOME 私有接口，发行版可限制访问。锁屏、登录界面、Shell 扩展被禁用、系统拒绝接口或无法验证调用方时，自动模式拒绝提供窗口，不会切换到整屏共享。可在解锁后重新连接，或手动切换到系统选窗。

## 作用范围

扩展只通过当前用户会话总线提供窗口信息，无网络监听端口。窗口查询的调用方须持有 `org.cirnobox.Riox.Desktop1`，其总线唯一名称、进程 ID 及 `/proc/PID/exe` 的文件名必须符合预期。文件名检查可避免其他普通程序误调用，不构成对同一用户下恶意程序的身份认证。可信设备权限和远端连接由 Riox 管理。

扩展在 `org.gnome.Shell` 的 `/org/cirnobox/Riox/Gnome1` 上提供 `org.cirnobox.Riox.Gnome1.ListWindows(as) → a(tssss)`。每行包括 Mutter 窗口 ID、桌面应用 ID、标题、WM_CLASS 和可选的图标主题键。只处理具有有效应用标识的普通可见窗口，排除已最小化、隐藏、跳过任务栏的窗口以及对话框、桌面外壳和 Riox 自身。WM_CLASS 仅提供窗口类别，不能代替进程可执行文件名。实际窗口捕获由本机 Riox 向 Mutter 逐窗申请。

通知接口另行核验 org.cirnobox.Riox.Notifications1 的总线所有者及 Riox 可执行文件名。通知内容更新后旧的清除标识失效。

## 从源码打包和验证

在项目根目录执行以下命令，扩展安装文件的根目录应只有三个运行时文件。测试脚本和本文档均不放入安装文件。

```sh
node gnome/test-extension.mjs
gnome-extensions pack --extra-source=windows.js gnome/riox@cirnobox.org
```

Node 测试覆盖调用方检查、空范围拒绝、通配符与指定应用互斥、窗口过滤、64 位窗口 ID、锁屏及衍生会话、异步撤销与状态清理。它使用模拟的 GNOME 接口，不能代替实机连接测试。实机检查时可先只授权计算器，同时打开文本编辑器，确认接收端看不到文本编辑器。随后测试新增窗口、停止共享、锁屏和禁用扩展，确认接收端移除窗口。
