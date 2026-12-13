# MikuPulse

适用于 Windows 11 x64 与爱国者大岚 1920 × 462 USB 屏（HID `1D6B:0103`）。独立社区项目，仅控制屏幕。

## 使用

1. 退出 AIGO 和旧版设置窗口，运行 [Release](https://github.com/Lxxyx/MikuPulse/releases/latest) 中的 EXE。程序未签名，可用同页 SHA-256 文件校验。
2. 选择预设或拖入图片，调整横排、双列或纯壁纸布局。「保存预设」只保存修改，「应用到小屏」立即生效。
3. 需要自动显示时开启「登录时自动启动」。关闭窗口后小屏继续刷新。
4. 悬停托盘图标查看连接状态和预设，双击打开设置。右键可切换已保存的预设、重新连接、管理登录自启或退出后台。设备断开后每 5 秒重试一次。

「平滑动画」默认开启，按预设保存。数字滚动、进度条和流量曲线的过渡最长约 0.6 秒，不改变 1、3、5 秒的采样间隔。关闭后每次直接显示新值。纯壁纸不播放过渡。

## 数据与隐私

- 显存显示已用和剩余容量。GPU 指标依赖 NVIDIA NVML。流量包含局域网，累计值可能随网卡重置或重启变化。
- 出口地区通过 Cloudflare 查询，服务延迟来自所选网站的 HTTPS 请求。对方可见来源 IP。绿点仅表示页面检测成功。
- 关闭对应区块并应用即可停止探测。纯壁纸不发起探测，个人图片只保存在本机。
- 数据保存在 `%LOCALAPPDATA%\MikuPulse`，升级用户沿用 `%LOCALAPPDATA%\DalanPanel`。备份时保留 `presets.json`、`active.txt`、`appearance.txt` 和 `Wallpapers`。

## 构建

安装 Visual Studio 2022 或更新版本的 C++ 桌面工具、Windows SDK、.NET 8 SDK、PowerShell 7 和 Node.js 22 后运行

```powershell
pwsh -File ./scripts/build.ps1 -Version 1.2.0
```

产物在 `release/`。推送 `v1.2.0` 格式的新标签即可触发 GitHub Actions 发布。

## 致谢与授权

代码使用 [MIT 许可证](../LICENSE)。角色、插画、图标与商标保留各自权利。默认壁纸和应用图标为 AI 辅助创作的初音未来同人插画，非官方素材。代码许可不授予角色、品牌或插画的额外使用权。

各项服务图标来自 [SVG Logos](https://github.com/gilbarbara/logos/tree/875d71c5a8e4aa90a33f8b3ea15b8945de9cc183/logos)，仅作服务识别。旗帜来自 [Flagpedia / FlagCDN](https://flagpedia.net/download/images)。地区短名借助 Intl.DisplayNames 整理。

协议实现参考 [LibrePanel 社区讨论](https://github.com/syntensa/libre-panel/issues/68) 和 [LanScreen 协议说明](https://github.com/Savathun/LanScreen/blob/main/docs/PROTOCOL.md)。
