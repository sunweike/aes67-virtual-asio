# 更新日志 (Changelog)

## v3.8.0 — 全平台原生发行里程碑 (Windows x64/x86/ARM64 · macOS Universal2 · Linux amd64/arm64)

### 🚀 跨平台与多架构重大升级
- **Windows x64 双位数 ASIO 全兼容 (`x64` + `32-bit WOW64`)**：
  - 单文件安装向导 `AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-x64.exe` 现已同时内置并自动注册 **64 位 `aes67_asio_x64.dll`** 与 **32 位 `aes67_asio_x86.dll`**；
  - 精确适配 32 位 Steinberg ASIO `__thiscall` / `__stdcall` 二进制 ABI 与 8 字节跨架构共享内存对齐（`#pragma pack(push, 8)`），使 32 位老牌音频宿主（如 32 位 Foobar2000、MusicBee、旧版 DAW）也能零延迟直通 64 位硬实时引擎。
- **Windows 11 ARM64 原生支持 (`win-arm64`)**：
  - 新增骁龙 Snapdragon X / Windows on ARM 原生编译版（`AES67VirtualSoundcard.exe` + `aes67_asio_arm64.dll` + 单文件安装器），无转译开销，ARMv8 硬件浮点舍入。
- **macOS Universal2 原生虚拟声卡安装器 (`.pkg`，Apple Silicon `arm64` + Intel `x86_64` 双架构合一)**：
  - 全新开发纯用户态 **Apple CoreAudio HAL `AudioServerPlugin` 虚拟多声道声卡驱动**（`/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver`），无需关闭 SIP、无需内核扩展签名，支持 macOS 12–15+ 全系机型 `1–64` 通道 `48kHz / 96kHz` 32-bit Float 无损直通；
  - 搭载 Mach `THREAD_TIME_CONSTRAINT_POLICY` 硬实时 AES67/PTPv2 守护引擎、`AES67 Virtual Soundcard Studio.app` 应用程序启动器与内置暗黑工作站控制台。
- **Linux `x86_64 (amd64)` 与 `ARM64 (aarch64)` 原生安装包 (`.deb` + `.tar.gz`)**：
  - 支持 Ubuntu / Debian / Arch / Fedora PC 主机以及树莓派 5（Raspberry Pi 5）等 ARM64 设备；
  - 搭载 POSIX `SCHED_FIFO` + `clock_nanosleep(TIMER_ABSTIME)` 硬实时发包引擎、`PipeWire / PulseAudio` 虚拟多声道声卡桥接器（`aes67-pipewire-bridge` + `aes67-pcm-feeder`）及 `systemd --user` 自启服务。
- **全平台共享完整 Dante ARC 硬件路由与统一联动 API (`127.0.0.1:18670`)**：
  - Windows、macOS、Linux 三端 100% 共享内置 `UDP 4440` Dante ARC 多解码器发现、`★ 按音箱名智能绑定 (MPV / Atmos)`、`1/2/5/10 ms` 硬件缓冲直写、`.SDP` 导出、`8708` FPGA 心跳遥测、断电重连自愈看门狗、32-bit 浮点数字前级与 `1.0 ms` 前瞻联动防削波。

---

## v3.7.1 — 官方单文件 `.exe` 一键安装版
- 新增零外部依赖暗黑 Studio 风格单文件安装向导（内置 LZNT1 高压缩载荷），一键自动完成解压、64 位 ASIO 驱动注册、桌面/开始菜单高清图标快捷方式创建、开机静默自启配置及系统标准「已安装的应用」干净卸载项（支持 `/S` 静默安装）。

## v3.7.0 — `+30 dBFS` 超大浮点余量 & `1.0 ms` 前瞻多声道联动防削波
- ASIO 共享内存全程保留 `+30.1 dBFS`（`±32.0f`）未削波 32-bit Float 动态余量，彻底包容视界 MPV `130%` 增益或 Dirac Live 房间声学校正大动态补谷峰值；
- 内置母带级 `1.0 ms` 前瞻全声道联动防削波限制器（`<= -0.10 dBFS` 时 `O(1)` 指针零拷贝 100% 比特直通零音染；过载前 `1.0 ms` 全声道等比例平滑压限，声像零漂移、零削顶破音）。

## v3.6.0 — 32-bit 无损数字前级、纯后级防炸箱锁、自由缩放窗口 & 视界 MPV 本地 API
- 内置 32-bit Float 无损数字前级总音量（`-80..0 dB`，`12 ms` 平滑斜坡无拉链音）、Mute、Dim `-20 dB`、纯后级安全上限锁（`0 / -6 / -12 / -18 / -24 dB`）与全局多媒体音量键接管；
- 内置 `http://127.0.0.1:18670/api/v1` 本地无弹窗 HTTP JSON 控制与遥测 API；
- 主窗口与内置路由中心全面支持最大化、八向自由拖拽缩放与 4K 高分屏 DPI 自适应。

## v3.5.2 — UI 逐像素精修 & 离线待机自愈优化
- 修复高 DPI 下顶部标题区与操作按钮间距裁剪、直连网卡未通电时速率显示异常，清除所有跨平台字体冷门 Emoji 方块字符，优化冷启动时钟切主瞬态统计过滤。

## v3.5.1 — 视界 MPV + Dirac Live 7.1.4 实机验证版
- 新增 `★ 按音箱名智能绑定 (MPV)`，自动语义识别解码器硬件内的中英文音箱命名并对齐 Windows / SMPTE `waveext` 标准声道序；
- 支持先开电脑后开解码器的直连网卡预绑定与 Link-Up IGMP 组播自动重加群。

## v3.5.0 — 首个 Windows x64 公开发布版
- 支持 1–64 通道自适应硬实时 AES67 (`RTP L24` + `PTPv2` + `SAP/SDP`) 虚拟 ASIO 声卡、六重防爆音与 `-96 dBFS` 静音门、内置免 Dante Controller 硬件解码器路由中心与 `8708` FPGA 遥测。
