# AES67 虚拟声卡 Studio v3.8 (全平台公开发布版 · Windows / macOS / Linux · 免装 DVS / 免装 Dante Controller)

一款完全独立、免费开源、零第三方运行时依赖的 **跨平台 AES67 虚拟多声道声卡与硬件解码器控制工作站**。可直接替代收费的 Audinate DVS（Dante Virtual Soundcard）与 Dante Controller，原生支持 **Windows (x64 + 32 位 WOW64 ASIO / ARM64)**、**macOS (Apple Silicon M1–M4 + Intel Universal2 CoreAudio HAL)** 与 **Linux (x86_64 / ARM64 PipeWire & PulseAudio)**，开箱兼容 **立体声 2.0、5.1 / 7.1 环绕声、5.1.4 / 7.1.4 / 9.1.6 全景声影院、乃至 24 / 32 / 64 通道专业录音棚系统**，以及所有支持 **Dante (AES67 模式) / RAVENNA / Q-SYS / Merging / Genelec UNIO / Neumann / Linux PipeWire** 的网络音频硬件。

![AES67 虚拟声卡 Studio 主界面](docs/studio_v35_main.png)

![内置解码器路由与硬件配置中心](docs/studio_v35_router.png)

## 全平台安装包下载矩阵 ([GitHub Releases](https://github.com/sunweike/aes67-virtual-asio/releases))

| 操作系统与芯片架构 | 原生虚拟声卡驱动架构 | 官方安装包 / 便携包 |
| :--- | :--- | :--- |
| **Windows 10/11 x64** (Intel / AMD) | **64 位 + 32 位双架构 ASIO COM 驱动** (`aes67_asio_x64.dll` + `aes67_asio_x86.dll`) | `AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-x64.exe` (单文件一键安装向导)<br>`AES67-Virtual-Soundcard-Studio-Portable-v3.8.0-win-x64.zip` (绿色便携包) |
| **Windows 11 ARM64** (Snapdragon X) | **原生 ARM64 ASIO COM 驱动** (`aes67_asio_arm64.dll`) | `AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-arm64.exe`<br>`AES67-Virtual-Soundcard-Studio-Portable-v3.8.0-win-arm64.zip` |
| **macOS 12–15+** (Apple Silicon `arm64` + Intel `x86_64`) | **原生用户态 CoreAudio HAL 驱动** (`AES67VirtualSoundcard.driver` Universal2) + `.app` 工作站 | `AES67-Virtual-Soundcard-Studio-v3.8.0-macos-universal.pkg` (双击一键安装)<br>`AES67-Virtual-Soundcard-Studio-v3.8.0-macos-universal.tar.gz` |
| **Linux x86_64 (`amd64`)** (Ubuntu / Debian / Arch / Fedora) | **POSIX `SCHED_FIFO` 硬实时引擎** + **PipeWire / PulseAudio 虚拟多声道声卡** | `aes67-virtual-soundcard_3.8.0_linux_amd64.deb`<br>`AES67-Virtual-Soundcard-Studio-v3.8.0-linux-x86_64.tar.gz` |
| **Linux ARM64 (`aarch64`)** (Raspberry Pi 5 / ARM 服务器 / 嵌入式播放器) | **POSIX `SCHED_FIFO` 硬实时引擎** + **PipeWire / PulseAudio 虚拟多声道声卡** | `aes67-virtual-soundcard_3.8.0_linux_arm64.deb`<br>`AES67-Virtual-Soundcard-Studio-v3.8.0-linux-arm64.tar.gz` |

---

## 核心技术亮点

### 1. 全声道自适应（不限规格，1–64 通道任意定义）
- **全场景快捷预设 + 自由手输**：内置 `2.0 / 5.1 / 7.1 / 5.1.4(10) / 7.1.4(12) / 9.1.6(16) / 24ch / 32ch / 64ch` 快捷切换，同时支持手动输入 `1–64` 任意通道数与 `1–16` 每流通道数（自动 MTU 防分片保护 `<= 1440B`）。
- **双模式智能声道标签**：若解码器硬件内设置了自定义通道名（如 `低音炮`、`地面前左`），主界面电平桥会自动反向映射真实物理音箱名；否则自动匹配 ITU/SMPTE 标准声道角色提示（`2.0` 至 `9.1.6` 全覆盖）。

### 2. 免装 Dante Controller：跨平台内置多解码器直连路由 & 全品牌兼容
- **多解码器自动发现与切换**：通过 mDNS (`_netaudio-arc._udp`) + PTP 主时钟自动发现局域网内多台 Dante / 兼容解码器（支持 `ARC 0x2729 / 0x27FF / 0x2809` 全系固件，最多 64 路分页读写），`169.254.x.x` 独立网卡直连与 `192.168.x.x / 10.x.x.x` 交换机组网通吃。
- **按音箱名智能绑定（`★ 按音箱名智能绑定 (MPV / Atmos)`）**：自动语义识别解码器硬件内的中英文音箱命名（如 `低音炮/LFE`、`侧环绕左/SL`、`后环绕左/BL`、`后天空右/TBR` 等），一键按 SMPTE `waveext`（视界 MPV / Dirac Live / Dolby Atmos 标准声道序）精准对齐路由。
- **硬件接收缓冲延迟直写（`1.0 / 2.0 / 5.0 / 10.0 ms`）**、**新设备一键开启硬件 AES67 模式（`ConMon 0x1006`）** 与 **标准 `.SDP` 描述文件一键导出**。

### 3. 硬实时超低抖动、端到端 FPGA 遥测 & 六重防爆音/控噪保护
- **全平台硬实时调度**：Windows `MMCSS Pro Audio + QPC` / macOS `THREAD_TIME_CONSTRAINT_POLICY` / Linux `SCHED_FIFO + clock_nanosleep`，实测发端抖动 `P50 = 0.0 µs / P99 = 0.0 µs`；实时解析解码器 `224.0.0.233:8708` FPGA 硬件健康心跳包并在冷启动上电时自动静默重锁路由。
- **六重防爆音与数字控噪**：NaN/Inf 硬件熔断、10ms 余弦平滑淡入/真实波形排空淡出、溢出交叉淡化、欠载迟滞恢复、`-96 dBFS` 150ms VST3 尾音自动归零静音门、测试信号 `-20 dBFS` 硬限幅。

### 4. 32-bit 无损数字前级、`1.0 ms` 前瞻联动防削波 & 视界 MPV 本地联动 API
- **`+30.1 dBFS` 超大浮点余量 + `1.0 ms` 前瞻多声道联动防削波（Lookahead Channel-Linked Anti-Clip Limiter）**：`<= -0.10 dBFS` 时 `O(1)` 指针零拷贝 `100%` 比特直通零音染；过载瞬间提前 `1.0 ms` 将全部 1–64 声道等比例平滑压回 `-0.10 dBFS`（`18 ms` 低频保持 + `135 ms` 柔和释放），全景声声像 100% 不漂移。
- **全平台统一本地 HTTP JSON 联动 API (`http://127.0.0.1:18670/api/v1`)**：跨平台支持音量推子、Mute、Dim `-20 dB`、纯后级防炸箱安全上限（`0..-36 dB`）与实时锁流状态查询（详见 [docs/VISION_MPV_API.md](docs/VISION_MPV_API.md)）。

---

## 各平台快速安装指南

### Windows (x64 / x86 / ARM64)
1. 下载并双击 **`AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-x64.exe`**（ARM64 电脑下载 `win-arm64.exe`），点击 **「立即一键安装」**（自动安装程序、同时注册 64 位与 32 位 `AES67 Virtual ASIO` 驱动、创建桌面快捷方式并开启开机静默自启）。
2. 在 **视界 MPV** / REAPER / Foobar2000 等软件中选择 **`ASIO：AES67 Virtual ASIO`** 即可无损多声道直出！

### macOS (Apple Silicon M1/M2/M3/M4 & Intel Universal)
1. 下载并安装 **`AES67-Virtual-Soundcard-Studio-v3.8.0-macos-universal.pkg`**（自动安装 `/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver` CoreAudio 虚拟声卡并刷新 `coreaudiod`）。
2. 在「启动台 / 应用程序」中打开 **`AES67 Virtual Soundcard Studio.app`**（自动打开 `http://127.0.0.1:18670/` 暗黑工作站控制台），并在 macOS「系统设置 → 声音」或播放器中选择 **`AES67 Virtual Soundcard Studio`**。

### Linux (Ubuntu / Debian / PipeWire `amd64` & `arm64`)
1. 安装 `.deb` 包：
   ```bash
   sudo dpkg -i aes67-virtual-soundcard_3.8.0_linux_amd64.deb
   systemctl --user enable --now aes67-studio.service
   aes67-pipewire-bridge 16 48000 &
   ```
2. 浏览器访问 `http://127.0.0.1:18670/` 打开暗黑工作站控制台（网卡切换、32-bit 数字前级、内置 Dante 路由），并在系统声音/mpv 中选择 **`AES67_Virtual_Soundcard_Studio`**。

---

## 源码编译构建

- **Windows (`x64` / `arm64`)**：`powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Arch x64`
- **macOS (`Universal2`)**：`./macos/build_macos_pkg.sh 3.8.0`
- **Linux (`amd64` / `arm64`)**：`./linux/build_linux_packages.sh amd64 3.8.0`
