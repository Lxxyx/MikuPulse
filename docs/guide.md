# Dalan Studio · 大岚小屏

Windows 11 x64 上的爱国者大岚机箱 USB 长屏控制器。将 1920 × 462 的壁纸与电脑状态发送到机箱屏，可关闭编辑窗口，只保留轻量的 C++ 进程刷新画面。也可只显示壁纸。

这是独立的社区项目，与硬件厂商及各图标品牌无隶属关系。仅面向匹配的 Aigo USB Device（HID 1D6B:0103，报告长度 1025 字节）。不控制风扇、灯光、水泵或其他型号的屏幕，不刷写固件。

## 直接使用

1. 在 [GitHub Releases](https://github.com/Lxxyx/DalanPanel/releases/latest) 下载 `DalanStudio-版本号-win-x64.exe`。单文件包含 .NET 运行时、显示程序、内置壁纸、地区旗帜和各项服务的图标。无需另装 SDK。版本未做商业代码签名，可用同页 SHA-256 校验文件核对下载。
2. 退出原厂 AIGO 托盘程序并关闭其自启，避免两个程序同时发送画面。运行下载的 EXE，在左侧单击预设查看示例效果。预览不连接屏幕。
3. 选择「应用到小屏」保存并启动实屏显示。双击左侧已保存的预设可快速应用。「保存预设」只更新草稿库，不会打断当前显示。
4. 根据需要开启「登录时自动启动」。只启动后台显示程序，关闭编辑窗口不影响显示。设备重接或休眠后失去画面时，可点击底部的重新连接按钮。

## 预设与布局

| 内置预设 | 版式 | 画面 |
| --- | --- | --- |
| 初音 | 四项横排 | 黑底蓝发，原图完整等比靠右，薄荷绿强调色 |
| 初音 · Q 版 | 四项横排 | 专为长屏绘制的 Q 版初音，青色双马尾横贯黑色背景 |

「换内置图」可在两张初音壁纸之间切换，保留当前版式和显示区块。两套预设都可以改为双列或纯壁纸。

- 选择或拖入 PNG、JPEG、BMP。导入后在本地保留像素副本，移动原文件不影响使用。可调节缩放、位置、文字区背景透明度、数据左右位置及强调色。默认图按完整画面适配，导入图默认等比铺满。
- CPU、GPU、显存、内存、出口地区、时钟、服务延迟和网速流量均可单独开关。显存斜线两侧分别为已用和剩余容量。CPU 频率为 Windows 性能计数器估算，GPU 及显存依赖首张 NVIDIA 显卡的 NVML。无法读取时显示占位符。
- 「另存为」复制当前调整，铅笔图标重命名，垃圾桶删除未使用的预设。撤销回到上次保存状态。浅色、深色和跟随系统独立于小屏配色。小屏优先使用更纱黑体 SC，未安装时使用系统字体。

## 刷新与 FPS

每个预设可以单独选择 1、3、5 秒刷新频率。时钟默认只显示小时与分钟，秒数可选。5 项及以上的站点分为两行，在横排布局中根据站点数缩短流量曲线。

FPS 默认关闭。启用后，Windows 会请求授权以运行独立的 Fps.exe 辅助进程。它通过 ETW 统计前台进程的 DXGI Present 提交速率，取最活跃交换链的近一秒样本。它不代表实际显示帧率，也不覆盖全部图形 API。未授权、静止画面或程序不支持时显示 --。启用期间需持续采集，关闭选项并应用或结束显示引擎后停止。不会写入跟踪文件。

## 数据与网络

后台每 1、3 或 5 秒绘制一次 JPEG，约每五秒保活。USB 屏需要后台进程持续运行。未提供断电后由硬件独立保存图片的功能。

- 实时速率和累计流量读取 Windows 在线物理网卡，包含局域网传输。向下为下载，向上为上传。单位按 1024 进位，累计数可能随重启、网卡切换或重置改变。
- 默认每分钟通过 HTTPS 查询 Cloudflare 的 `/cdn-cgi/trace`，只保留出口地区代码，不显示或记录出口 IP。日本显示「出口 JP」，其他地区显示本地旗帜和地区名，缺少资源时使用代码。
- 默认选择 Google、YouTube、GitHub 和 ChatGPT。还可选 Claude、Gemini、Cloudflare、Microsoft、X、Telegram、Discord，最多同时显示 8 项。数值为请求至收到响应头的毫秒数，包含连接时间。AI 服务绿点只表示未登录页面检测成功，不保证对话可用。403、429 或标题不符时显示待验证。
- 站点会看到正常网络请求的来源地址。关闭「出口地区」「服务延迟」并应用后不再发起对应探测。纯壁纸不会发起这些探测。没有遥测、云端同步或上传自定义壁纸的功能。
- 文件保存在 `%LOCALAPPDATA%\DalanPanel`。备份时保留 `presets.json`、`active.txt`、`appearance.txt` 和 `Wallpapers`。程序日志和预览可能含有设备运行数据或个人图片，请勿直接提交到公开仓库。
- 停用时关闭登录自启，退出编辑窗口，再从任务管理器结束该目录下的 Panel.exe。确认无需保留预设后再移除本地文件。登录项位于当前用户 Run 键，名称为 DalanPanel。

## 构建和发布

在 Windows 11 x64 安装 Visual Studio 2022 或更新版本的 C++ 桌面开发工具、Windows SDK、.NET 8 SDK、PowerShell 7 和 Node.js 22（含 npm）。

```powershell
pwsh -File ./scripts/build.ps1 -Version 1.0.0
```

脚本编译 C++ 引擎，从 SVG 生成 256 像素圆底图标，并打包独立 WPF 应用。离线验证三种版式后，在 `release/` 生成 EXE 和 SHA-256 文件。首次构建需要联网还原依赖。

仓库只跟踪源码、源素材、文档与构建配置。推送 `v主版本.次版本.修订号` 标签触发自动发布。也可在 Actions 的 Windows 11 build and release 页面手动输入版本号，仅构建或勾选 publish 发布。分支开发者可在自己的 fork 内启用 Actions 并发布至自己的 Releases。

- `src/Panel` 负责硬件指标、网络探测、画面绘制和 USB HID 传输。
- `src/Studio` 负责预设、壁纸、界面主题与应用设置。
- `assets` 存放内置图片和原始图标。原图与 Q 版分别使用 `Default.png` 和 `Chibi.png`，应用图标由 `scripts/app-icon.ps1` 在构建时生成。

## 致谢与授权

代码使用 [MIT 许可证](../LICENSE)。角色、插画、图标与商标保留各自权利。默认壁纸和应用图标为 AI 辅助创作的初音未来同人插画，非官方素材。代码许可不授予角色、品牌或插画的额外使用权。

各项服务图标来自 [SVG Logos](https://github.com/gilbarbara/logos/tree/875d71c5a8e4aa90a33f8b3ea15b8945de9cc183/logos)，仅作服务识别。旗帜来自 [Flagpedia / FlagCDN](https://flagpedia.net/download/images)。地区短名借助 Intl.DisplayNames 整理。

协议实现参考 [LibrePanel 社区讨论](https://github.com/syntensa/libre-panel/issues/68) 和 [LanScreen 协议说明](https://github.com/Savathun/LanScreen/blob/main/docs/PROTOCOL.md)。
