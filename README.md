# FlydigiBattery

**飞智黑武士 5S Pro 的 Windows 托盘电量图标** —— 一枚会随电量变化的圆角徽章：数字镂空在底块里，满电显示 ✓，低电量自动描边变橙，手柄休眠时安静地变成灰色 ×。

[![Windows 11](https://img.shields.io/badge/Windows%2011-x64-0078D6?logo=windows&logoColor=white)](#要求)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)](source/)
[![Release](https://img.shields.io/github/v/release/chenrenyi/FlydigiBattery?color=2ea44f)](../../releases/latest)

![实机任务栏效果](docs/images/taskbar.png)

> 实机任务栏（浅色主题，150% 缩放）：上方为放大 3×，下方为实际大小。沿用原有 2.4G 接收器，**不需要打开飞智空间站**。

## 亮点

- **托盘就是电量表**：24 px 槽位里画一枚 90% 大小的圆角方形徽章，数字按字形真实外框居中镂空，四边留白对称。
- **满电不挤三个数字**：100% 时徽章里直接显示对勾 ✓，悬停提示仍写着 100%。
- **低电有层次**：≤40%（默认阈值，可调 10–50%）琥珀描边 + 橙字；≤10% 红底白字。浅色任务栏自动换成更深的琥珀橙，不再发虚。
- **休眠很安静**：不玩游戏、手柄自动休眠是常态，只显示灰色描边 + ×，不探测休眠设备；只有手柄仍连接却读不到时才亮琥珀色 ?。
- **零窗口**：没有主窗口、不抢焦点。悬停看电量与采样时间，单击立即刷新，右键可调阈值 / 通知 / 开机启动 / 退出。
- **不碰驱动和配置**：后台只发送只读电量查询，不改连接模式、不替换驱动、不写手柄配置。

## 图标状态

![图标状态](docs/images/icon-states.png)

| 状态 | 图标 | 说明 |
|---|---|---|
| 60%（正常） | 实心徽章 + 镂空数字 | 深色任务栏＝浅底；浅色任务栏＝深色底 |
| 100% 已充满 | 徽章 + 镂空 ✓ | 悬停仍显示 100% |
| ≤40% 低电量 | 琥珀描边 + 橙字 | 阈值可在右键菜单改为 10 / 20 / 30 / 40 / 50% |
| ≤10% 电量很低 | 红底白字 | 可选同时发系统通知（默认关闭） |
| 未连接 / 已休眠 | 灰色描边 + × | 常态低调，不探测休眠设备 |
| 已连接却读不到 | 琥珀描边 + ? | 4 秒无应答，或读数超过 90 秒未刷新 |
| 后台服务未运行 | 灰色描边 + – | 重新运行 `Install.cmd` 即可 |

**16 px（100% 缩放）** 下徽章会退化为居中的纯数字 / 对勾 / 符号（见上图第三行）；100% 时只画一个 ✓。

休眠时：

![休眠状态](docs/images/sleep.png)

## 安装

**要求**：Windows 11 x64（本机在 Build 26300 验证；Windows 10 与 ARM64 未测试）。手柄：飞智黑武士 5S Pro（`37D7:2815`），使用原装 2.4G 接收器。

### 方式一：下载压缩包（推荐）

1. 到 [Releases](../../releases/latest) 下载 `FlydigiBattery.zip`（或直接取仓库内的 [`dist/FlydigiBattery.zip`](dist/FlydigiBattery.zip)）；
2. 解压到任意文件夹；
3. 双击 `Install.cmd`，在 Windows 管理员确认框点「是」；
4. 托盘出现徽章即安装完成，开机启动已同时开启。

### 方式二：从本仓库直接安装

```bash
git clone https://github.com/chenrenyi/FlydigiBattery.git
```

进入目录，双击 `Install.cmd` 即可（exe 已随仓库提供，且与 `Install.ps1` 中的 SHA-256 一致）。

### 安装做了什么

- 复制程序到 `C:\Program Files\FlydigiBattery`；
- 注册并启动后台服务 `FlydigiBatteryService`（LocalSystem，仅负责读取电量）；
- 给当前用户添加托盘开机启动项；阈值、通知开关保存在 `HKCU\Software\FlydigiBattery`。

托盘程序全程以普通用户权限运行，不需要常驻管理员权限。

> exe 未做代码签名，首次运行可能被 SmartScreen 提示「已保护你的电脑」——点「更多信息」→「仍要运行」即可。

### 卸载

双击 `Uninstall.cmd` 并在管理员确认框点「是」：停止并删除服务、移除程序文件与开机启动项（`HKCU\Software\FlydigiBattery` 里的少量设置会保留）。

## 使用

- **鼠标悬停**：手柄型号、电量百分比、状态、最后采样时间。
- **左键单击**：立即刷新一次。
- **右键菜单**：立即刷新 / 查看状态 / 低电量提醒阈值 / 同时显示通知提醒 / 开机启动托盘图标 / 退出托盘图标。
- 后台约每 30 秒自动采样一次；退出托盘图标后后台服务继续运行。
- 命令行：`FlydigiBattery.exe --preview` 查看图标样式预览（演示值，不读真实电量）；`--status status.json` 导出当前状态；`--refresh` 请求立即刷新。

## 工作原理

```text
飞智手柄 ──2.4G── 接收器 ── Windows.Gaming.Input ──► FlydigiBatteryService (SYSTEM)
                                                        只读查询，每 ~30 秒
                                                              │ 共享内存快照
                                                              │ Global\FlydigiBattery.State.v1
                                                              ▼
                                                  FlydigiBattery.exe (普通用户)
                                                  GDI+ 自绘托盘图标
```

- 后台服务通过 `Windows.Gaming.Input.Custom` 的控制器组合初始化（非公开 ABI）建立 GIP 会话，发送 32 字节的只读电量查询并解析回复。
- 服务使用共享内存发布最新快照；托盘程序只读该快照并自绘图标，不接触设备。

## 自行编译

- 需要 **Visual Studio 2022 生成工具**（MSVC v143）与 **Windows SDK 10.0.26100**（含 C++/WinRT 头文件）。
- 在 x64 Native Tools 命令提示符进入 `source\` 运行 `build.cmd`，会在上级目录生成 `FlydigiBattery.exe` 和 `FlydigiBatteryService.exe`。
- 重新编译会改变文件哈希：安装前请把 `Install.ps1` 里 `$expectedHashes` 的两个 SHA-256 换成新值（`Install.ps1 -ValidateOnly` 可只校验、不安装）。

## 常见问题

**休眠时为什么是灰色 ×？**
手柄自动休眠或未连接是常态，托盘保持低调的灰色描边 + ×，且不会反复探测休眠设备；悬停可看上次电量与时间。点亮手柄后约 30 秒内会恢复成徽章数字。

**什么时候会出现琥珀色 ? ？**
手柄仍处于连接状态，但查询 4 秒内没有应答，或者电量超过 90 秒没有刷新。可单击图标或右键「立即刷新」重试。

**图标显示灰色 – ？**
后台服务没有运行，或托盘刚启动尚未收到第一份快照。重新运行 `Install.cmd` 即可。

**支持蓝牙或其他飞智手柄吗？**
目前仅适配黑武士 5S Pro（`37D7:2815`）的原装 2.4G 接收器；其它型号与蓝牙连接未做适配。

**会改动驱动或手柄配置吗？**
不会。后台只发送已验证的只读查询；不改连接模式、不替换驱动、不写手柄配置。

## 已验证与限制

- 实机：Windows 11 x64（Build 26300）＋ 黑武士 5S Pro ＋原装 2.4G 接收器。已与飞智空间站核对 40% / 50% 读数；100%（对勾）与手柄自动休眠（灰色 ×）在实机托盘确认。
- 真实的 10% 极低电量读数、充放电状态切换与长时间休眠重连建议自行观察；暂不把原始充电状态码解释为「充电中」或「已充满」。
- 底层依赖 Windows Gaming Input 的非公开 ABI，Windows 或手柄固件更新后可能需要适配。
- 安装、卸载与自启动需要管理员确认（UAC）；如需静默部署请自行审阅 `Install.ps1`。

## 目录结构

```text
├─ FlydigiBattery.exe / FlydigiBatteryService.exe   # 托盘程序 / 后台采集服务
├─ Install.cmd / Install.ps1 / Launcher.ps1 / Uninstall.cmd
├─ source/          # 完整源码：tray.cpp、service.cpp、common.h、build.cmd
├─ dist/            # 便于下载的整包 FlydigiBattery.zip
└─ docs/images/     # README 用截图
```

---

*图标由 GDI+ 逐像素自绘，无第三方依赖；README 中的任务栏截图取自实机，头像区域已做马赛克处理。*
