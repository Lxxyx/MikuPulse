# MikuPulse

适用于 Windows 11 x64 与爱国者大岚 1920 × 462 USB 屏（HID `1D6B:0103`）。独立社区项目，仅控制屏幕。

## 使用

1. 退出 AIGO 和旧版设置窗口，运行 [Release](https://github.com/Lxxyx/MikuPulse/releases/latest) 中的 EXE。程序未签名，可用同页 SHA-256 文件校验。
2. 选择预设或拖入图片，调整横排、双列或纯壁纸布局。「保存预设」只保存修改，「应用到长屏」立即生效。
3. 需要自动显示时开启「登录时自动启动」。关闭窗口后小屏继续刷新。
4. 悬停托盘图标查看连接状态和预设，双击打开设置。右键可切换已保存的预设、重新连接、管理登录自启或退出后台。设备断开后每 5 秒重试一次。

「平滑动画」默认开启，按预设保存。数字滚动、进度条和流量曲线的过渡最长约 0.6 秒，不改变 1、3、5 秒的采样间隔。关闭后每次直接显示新值。纯壁纸不播放过渡。

## 水冷圆屏

在「水冷圆屏」设置 Cooler Master ATMOS II LCD（USB 2516:0222，480 × 480）。先退出 MasterCTRL 和 CMAgent。圆屏与机箱屏共用托盘和登录自启，分别保存画面。

- **实时显示**支持壁纸、显卡温度与功耗、处理器与显卡频率、时钟日期。选择「自由组合」后选择 1、2 或 4 项，点击各位置更换指标，顺序从左到右、从上到下。实时数字需要后台运行。
- **选择指标**时按处理器、显卡、显存、内存、网络和系统分组。旧六项设置保留前四项。
- **处理器传感器**通过 [LibreHardwareMonitorLib 0.9.6](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/tree/v0.9.6)（MPL-2.0）读取封装温度、封装功耗和最热核心温度。需自行安装 [PawnIO](https://pawnio.eu/)。仅选择这些指标并应用后，或带这些指标登录自启时，请求 Windows 授权。取消或不支持时显示「—」，重新应用即可重试。切换到其他指标或退出后台时采集进程自动退出。
- **板载播放**不需要后台。选择壁纸并调整构图，再点「管理板载媒体」。统一写入会替换全部位置，无法撤销。视频通过 PATH 中的 FFmpeg 居中裁切转码为 480 × 480 H.264，转换后最多 40 MB。优先写入空位置，满时确认后替换最后一个位置。冷头轮播已存内容。
- 退出实时显示后恢复板载画面。「待机时保持显示」只控制设备设置，关机后仍需主板保持 USB 供电。程序不改 BIOS、风扇或水泵。
- 备份圆屏配置时一并保存 atmos.txt、atmos.jpg 和自定义图片 atmos.png。板载媒体保存在冷头中，程序无法导出原文件。

## 数据与隐私

- 显存显示已用和剩余容量。GPU 指标依赖 NVIDIA NVML。流量包含局域网，累计值可能随网卡重置或重启变化。
- 出口地区通过 Cloudflare 查询，服务延迟来自所选网站的 HTTPS 请求。对方可见来源 IP。绿点仅表示页面检测成功。
- 关闭对应区块并应用即可停止探测。纯壁纸不发起探测，个人图片只保存在本机。
- 数据保存在 `%LOCALAPPDATA%\MikuPulse`，升级用户沿用 `%LOCALAPPDATA%\DalanPanel`。备份时保留 `presets.json`、`active.txt`、`appearance.txt` 和 `Wallpapers`。

## 构建

安装 Visual Studio 2022 或更新版本的 C++ 桌面工具、Windows SDK、.NET 8 SDK、PowerShell 7 和 Node.js 22 后运行

```powershell
pwsh -File ./scripts/build.ps1 -Version 1.5.1
```

产物在 `release/`。推送 `v1.5.1` 格式的新标签即可触发 GitHub Actions 发布。

## 致谢与授权

代码使用 [MIT 许可证](../LICENSE)。角色、插画、图标与商标保留各自权利。默认壁纸和应用图标为 AI 辅助创作的初音未来同人插画，非官方素材。代码许可不授予角色、品牌或插画的额外使用权。

各项服务图标来自 [SVG Logos](https://github.com/gilbarbara/logos/tree/875d71c5a8e4aa90a33f8b3ea15b8945de9cc183/logos)，仅作服务识别。旗帜来自 [Flagpedia / FlagCDN](https://flagpedia.net/download/images)。地区短名借助 Intl.DisplayNames 整理。

协议实现参考 [LibrePanel 社区讨论](https://github.com/syntensa/libre-panel/issues/68) 和 [LanScreen 协议说明](https://github.com/Savathun/LanScreen/blob/main/docs/PROTOCOL.md)。

冷头协议参考 [KastanEr / atmos-lcd](https://github.com/KastanEr/atmos-lcd/blob/main/PROTOCOL.md)。
