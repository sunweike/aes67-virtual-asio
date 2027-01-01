<div align="center">

<img src="docs/logo.png" width="96" alt="AES67 虚拟声卡 Studio 图标">

# AES67 虚拟声卡 Studio

**一根网线直连全景声影院与录音棚的全平台虚拟声卡**

免装 DVS · 免装 Dante Controller · 1–64 通道全景声 · 32-bit 无损数字前级 · 1ms 前瞻防削波

[![最新版本](https://img.shields.io/github/v/release/sunweike/aes67-virtual-asio?label=%E6%9C%80%E6%96%B0%E7%89%88%E6%9C%AC&color=4f7cff)](../../releases)
[![下载量](https://img.shields.io/github/downloads/sunweike/aes67-virtual-asio/total?label=%E4%B8%8B%E8%BD%BD%E9%87%8F&color=2ea44f)](../../releases)
[![Stars](https://img.shields.io/github/stars/sunweike/aes67-virtual-asio?label=Stars&color=f5b400)](../../stargazers)
[![免费开源](https://img.shields.io/badge/%E8%B4%B9%E7%94%A8-%E5%85%8D%E8%B4%B9%E5%BC%80%E6%BA%90%20(MIT)-26a269)](LICENSE)
<br>
[![平台](https://img.shields.io/badge/%E5%B9%B3%E5%8F%B0-Windows%20%7C%20macOS%20%7C%20Linux%20(x64%20%26%20ARM64)-6f42c1)](#全平台)
[![云端构建](https://img.shields.io/github/actions/workflow/status/sunweike/aes67-virtual-asio/build.yml?label=%E4%BA%91%E7%AB%AF%E6%9E%84%E5%BB%BA)](../../actions)
[![硬件兼容](https://img.shields.io/badge/%E5%8D%8F%E8%AE%AE-Dante%20(AES67)%20%7C%20RAVENNA%20%7C%20Q--SYS%20%7C%20PTPv2-0d96f6)](#亮点)
[![视界 MPV](https://img.shields.io/badge/%E8%A7%86%E7%95%8C%20MPV-%E5%8E%9F%E7%94%9F%E9%9F%B3%E9%87%8F%E8%81%94%E5%8A%A8-10b981)](https://github.com/sunweike/VisionMPV)

**简体中文** · [English](README.en.md)

[下载](#下载) · [亮点](#亮点) · [全平台](#全平台) · [界面预览](#界面预览) · [功能一览](#功能一览) · [视界 MPV 联动接口](docs/VISION_MPV_API.md) · [更新日志](CHANGELOG.md)

<img src="docs/hero.png" width="100%" alt="AES67 虚拟声卡 Studio 主控工作站、内置 Dante 路由中心与一键安装向导">

</div>

以前电脑用网线连接 Dante / AES67 多声道解码器或纯后级功放，既要花钱买 Audinate DVS 授权，又要另装笨重的 Dante Controller 配路由，切片、暂停还容易出爆音。**AES67 虚拟声卡 Studio** 把虚拟声卡驱动、微秒级硬实时网络发包、解码器硬件路由矩阵和 32 位无损数字前级浓缩进一个不到 2 MB 的纯原生工作站里——**免费开源、零运行库依赖**，装上就能直接出声。

电脑和嵌入式设备都能装：**Windows（x64 / 32 位 ASIO / ARM64）、macOS（Apple 芯片 / Intel 通用）、Linux（x86_64 / ARM64 树莓派）**。从桌面 2.0 监听、客厅 5.1 / 7.1.4 / 9.1.6 全景声家庭影院，到 32 / 64 通道大型录音棚系统，一套软件全部打通，并已内置与 **[视界 MPV](https://github.com/sunweike/VisionMPV)** 的本机前级音量直连控制。

> 当前发布版本：**v3.8.0**（Windows、macOS、Linux 五大架构同步更新，见 [下载](#下载)）。

## 亮点

| | |
| --- | --- |
| **告别 DVS 授权** | 原生虚拟声卡直出标准 AES67 24-bit 无损音频流（`RTP L24` + `PTPv2` 硬件锁相 + `SAP/SDP`），开箱兼容开启 AES67 的全系 Dante 解码器、功放及 RAVENNA / Q-SYS / Merging / Genelec UNIO / Neumann 网络音频硬件。 |
| **免装 Dante Controller** | 内置硬件路由与设备配置中心，自动发现局域网内多台解码器，直接在软件里改通道路由、改音箱名字、把解码器硬件缓冲设为 `1.0 / 2.0 / 5.0 / 10.0 ms` 写进闪存，甚至能给刚拆封的新解码器一键开启硬件 AES67 模式。 |
| **全景声音箱智能对轨** | 独创 **「★ 按音箱名智能绑定 (MPV)」**：自动认出解码器里写着的中英文音箱名（如 `低音炮`、`侧环绕左`、`后天空右`），一键对齐视界 MPV / Dirac Live / 杜比全景声标准声道序，从 REAPER 等软件迁过来不用重新拔插卡农线。 |
| **1–64 通道自由定义** | 内置 `2.0`、`5.1`、`7.1`、`5.1.4`、`7.1.4`、`9.1.6`、`24ch`、`32ch`、`64ch` 一键预设，也可手输 `1–64` 任意声道数；电平桥自动同步显示解码器里的真实物理音箱名，点任意柱条就能单只音箱发声寻箱。 |
| **32-bit 数字前级与防炸箱** | 解码器直连纯后级功放也能安心调音量：在 24-bit 量化抖动前完成 32 位浮点 `12 ms` 逐采样无损调音，支持一键静音、闪避 `-20 dB`、**纯后级安全上限锁（`0 ~ -24 dB`）** 与遥控器全局音量键接管。 |
| **1ms 前瞻无损防削波** | 共享内存全程保留 **`+30.1 dBFS` 超大浮点动态余量**（哪怕播放器开到 `130%` 或 Dirac Live 房间校正低频拉高 `+10 dB` 也不削顶）；`<= -0.10 dBFS` 时 100% 比特直通零音染，过载前 `1.0 ms` 全声道等比例平滑压回安全线，大动态爆炸场面不破音、声像不漂移。 |
| **六重防爆音与黑场静音门** | 启停 `10 ms` 余弦淡入与真实波形排空淡出、缓冲溢出交叉淡化、NaN 浮点熔断；暂停或黑场无声满 `150 ms` 自动平滑归零为纯数字 `0x000000`，彻底滤除 VST3 插件的微弱底噪尾音。 |
| **断电自愈与 FPGA 遥测** | 支持独立网卡直连解码器时「先开电脑、后开功放解码器」——通电瞬间自动重加组播并静默重锁硬件路由；主面板实时显示解码器 FPGA 内部收包抖动与硬件丢包计数。 |

## 全平台

| 平台 | 状态 | 安装包 | 说明 |
| --- | --- | --- | --- |
| Windows 10 / 11 x64 | 正式版 | [单文件安装版 `.exe` / 便携 `.zip`](#下载) | 功能最全：原生暗黑工作站界面，同时内置并自动注册 **64 位 + 32 位双架构 ASIO 驱动**，视界 MPV、Dirac、REAPER、32 位 Foobar2000 通吃 |
| Windows 11 ARM64 | 正式版 | [单文件安装版 `.exe` / 便携 `.zip`](#下载) | 骁龙 Snapdragon X 等 ARM 电脑原生编译，无转译损耗 |
| macOS 12–15+（Apple 芯片 & Intel） | 正式版 | [Universal2 通用安装包 `.pkg`](#下载) | 纯用户态 CoreAudio HAL 虚拟多声道声卡驱动（无需关 SIP），含 `.app` 启动器与内置暗黑 Web 工作站 |
| Linux x86_64（`amd64`） | 正式版 | [Ubuntu/Debian `.deb` / 通用 `.tar.gz`](#下载) | `SCHED_FIFO` 硬实时守护引擎 + PipeWire / PulseAudio 虚拟多声道声卡桥接 |
| Linux ARM64（`aarch64`） | 正式版 | [树莓派/ARM `.deb` / 通用 `.tar.gz`](#下载) | 适合树莓派 5（Raspberry Pi 5）或低功耗 ARM 主机做 24 小时常驻网络音频桥 |

## 界面预览

<table>
<tr>
<td width="54%"><img src="docs/studio_v35_main.png" alt="主控工作站：网卡绑定、PTPv2 锁相遥测、32-bit 数字前级与 12 声道全景声电平桥"></td>
<td width="46%"><img src="docs/studio_v35_router.png" alt="内置解码器路由与硬件配置中心：免安装 Dante Controller"></td>
</tr>
<tr>
<td align="center"><b>主控工作站 · 32-bit 数字前级 · 实时音箱电平桥</b></td>
<td align="center"><b>免装 Dante Controller · 内置硬件路由与延迟直写</b></td>
</tr>
</table>

## 功能一览

<details open>
<summary><b>硬实时网络音频引擎与时钟同步</b></summary>

- **微秒级发包精度**：Windows 采用 `MMCSS Pro Audio` + 高精度定时器 + 独立高编号 CPU 核隔离自旋（实测发端 `P50 = 0.0 µs / P99 < 1 µs`）；macOS 采用 Mach `THREAD_TIME_CONSTRAINT_POLICY`；Linux 采用 `SCHED_FIFO` + `clock_nanosleep`。
- **二阶临界阻尼 PTPv2 从时钟**：7 点中值去毛刺滤波 + PI 锁相环自动跟随解码器硬件主时钟，无主时钟时平滑自由运行，主时钟上线无缝切锁不爆音。
- **自动 MTU 防分片**：支持 `48 kHz / 96 kHz`、`1 ms / 250 µs / 125 µs` 发包周期，多声道自动拆分为每流最多 8 通道（单包 `<= 1440 B`），千兆直连或普通家用交换机均稳定零丢包。

</details>

<details>
<summary><b>内置解码器硬件路由与跨生态互通</b></summary>

- **原生 Dante ARC / ConMon 控制协议**：无需在电脑后台常驻庞大的官方路由套件，直接读写 1–64 路硬件接收路由、通道命名、硬件接收缓冲（`1.0 / 2.0 / 5.0 / 10.0 ms`）以及出厂新设备 AES67 开关。
- **一键无损迁移与回退**：首次接管解码器时自动备份原有 DVS 路由表，随时可一键还原。
- **标准 `.SDP` 一键导出**：使用 RAVENNA、Q-SYS、Merging、PipeWire 等非 Dante 接收端时，点一下「导出 .SDP」即可生成标准 RFC 4566 会话描述文件导入接收设备。

</details>

<details>
<summary><b>视界 MPV 与外部播放器本地联动 API</b></summary>

- 软件启动后自动在本地回环地址 `http://127.0.0.1:18670/api/v1` 开启零防火墙弹窗的 HTTP JSON 接口（并在 `%APPDATA%\AES67VirtualSoundcard\api_endpoint.json` 写入自动发现文件）。
- **[视界 MPV](https://github.com/sunweike/VisionMPV)** 等播放器可直接通过该接口联动控制 32-bit 数字前级音量、静音、闪避，并读取 PTP 锁相、解码器 FPGA 抖动与防削波状态。完整接口说明见 [视界 MPV 联动接口文档](docs/VISION_MPV_API.md)。

</details>

## 下载

前往 **[GitHub Releases 发布页](https://github.com/sunweike/aes67-virtual-asio/releases/latest)** 下载对应系统的最新版本：

- **Windows（推荐单文件安装版）**：下载 **`AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-x64.exe`**（ARM 电脑下载 `win-arm64.exe`），双击点 **「立即一键安装」**——自动完成程序安装、64/32 位 ASIO 驱动注册、桌面快捷方式创建与开机静默自启。喜欢绿色免安装的用户也可下载 `Portable-v3.8.0-win-x64.zip`。
- **macOS（Apple 芯片与 Intel 通用）**：下载并双击安装 **`AES67-Virtual-Soundcard-Studio-v3.8.0-macos-universal.pkg`**，安装器会自动部署 CoreAudio 虚拟声卡驱动并刷新系统音频服务；随后在「应用程序」中打开 `AES67 Virtual Soundcard Studio.app` 即可打开控制台。
- **Linux（Ubuntu / Debian / 树莓派）**：下载对应架构的 `.deb` 包执行 `sudo dpkg -i aes67-virtual-soundcard_3.8.0_linux_amd64.deb`（ARM64 下载 `arm64.deb`，其他发行版下载 `.tar.gz`），启用 `systemctl --user enable --now aes67-studio` 后浏览器打开 `http://127.0.0.1:18670/`。

### 三步出声

1. 打开 **AES67 虚拟声卡 Studio**，选择连接解码器的那张网卡，点一下对应的声道预设（例如影院选 **`7.1.4(12)`**，立体声选 **`2.0`**）。
2. 点右上角 **「内置路由」** → 点 **「★ 按音箱名智能绑定 (MPV)」**（或 `1:1 顺序`）→ 点右下角 **「保存路由到解码器」**，右侧全部亮起绿色 `• AES67锁` 即代表硬件已锁流。
3. 打开 **[视界 MPV](https://github.com/sunweike/VisionMPV)**、REAPER 或 Foobar2000，把音频输出设备选为 **`ASIO：AES67 Virtual ASIO`**（macOS / Linux 在系统声音中选 **`AES67 Virtual Soundcard Studio`**）即可开始播放。

### 核对文件

每个安装包的 SHA-256 校验值均随附在发布页的 `SHA256SUMS.txt` 中，下载后可在终端核对：

```powershell
Get-FileHash .\AES67-Virtual-Soundcard-Studio-Setup-v3.8.0-win-x64.exe -Algorithm SHA256
```

```bash
shasum -a 256 ~/Downloads/AES67-Virtual-Soundcard-Studio-v3.8.0-macos-universal.pkg
```

## 源码编译

全平台均采用纯 C11 / C++17 原生编写，无第三方运行库依赖：

```powershell
# Windows (MSYS2 UCRT64 / MINGW32 / CLANG64)
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Arch x64
```

```bash
# macOS Universal2 (.driver + .app + .pkg)
./macos/build_macos_pkg.sh 3.8.0

# Linux amd64 / arm64 (.deb + .tar.gz)
./linux/build_linux_packages.sh amd64 3.8.0
```

## Star History

<a href="https://star-history.com/#sunweike/aes67-virtual-asio&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=sunweike/aes67-virtual-asio&type=Date&theme=dark">
    <img src="https://api.star-history.com/svg?repos=sunweike/aes67-virtual-asio&type=Date" alt="AES67 虚拟声卡 Studio 的 Star 趋势" width="100%">
  </picture>
</a>

## 开源许可与声明

本项目基于 [MIT License](LICENSE) 免费开源发布。

AES67 为 Audio Engineering Society 制定的开放网络音频传输标准（AES67-2018）；ASIO 是 Steinberg Media Technologies GmbH 的商标；Dante 是 Audinate Pty Ltd 的商标；Dolby Atmos 是 Dolby Laboratories 的商标。本项目为基于公开协议规范的独立洁净室（Clean-Room）开源兼容实现，与上述公司无隶属或官方合作关系。
