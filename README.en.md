<div align="center">

<img src="docs/logo.png" width="96" alt="AES67 Virtual Soundcard Studio Logo">

# AES67 Virtual Soundcard Studio

**One Ethernet cable to your Dolby Atmos cinema or studio — across Windows, macOS, and Linux**

Zero DVS License · Zero Dante Controller · 1–64 Channels · 32-bit Digital Preamp · 20-Point Audio, Power & Dual-End 1588 Inspector

[![Latest Release](https://img.shields.io/github/v/release/sunweike/aes67-virtual-asio?label=Release&color=4f7cff)](../../releases)
[![Downloads](https://img.shields.io/github/downloads/sunweike/aes67-virtual-asio/total?label=Downloads&color=2ea44f)](../../releases)
[![Stars](https://img.shields.io/github/stars/sunweike/aes67-virtual-asio?label=Stars&color=f5b400)](../../stargazers)
[![License](https://img.shields.io/badge/License-MIT%20(Free)-26a269)](LICENSE)
<br>
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20%7C%20macOS%20%7C%20Linux%20(x64%20%26%20ARM64)-6f42c1)](#platforms)
[![Build](https://img.shields.io/github/actions/workflow/status/sunweike/aes67-virtual-asio/build.yml?label=CI%20Build)](../../actions)
[![Protocols](https://img.shields.io/badge/Audio--over--IP-Dante%20(AES67)%20%7C%20RAVENNA%20%7C%20Q--SYS%20%7C%20IEEE%201588-0d96f6)](#highlights)

[简体中文](README.md) · **English**

[Download](#download) · [Highlights](#highlights) · [Screenshots](#screenshots) · [Platforms](#platforms) · [API Docs](docs/VISION_MPV_API.md) · [Changelog](CHANGELOG.md)

<img src="docs/studio_simple.png" width="100%" alt="AES67 Virtual Soundcard Studio v3.9.2 Simple Mode">

</div>

**AES67 Virtual Soundcard Studio** is a free, open-source, zero-dependency multi-channel virtual soundcard, built-in hardware router, and system audio optimizer workstation (< 2 MB native binary). It replaces paid **Audinate DVS (Dante Virtual Soundcard)** licenses and **Dante Controller** across **Windows (`x64` / `x86` / `ARM64`), macOS (`Apple Silicon` + `Intel` Universal2), and Linux (`x86_64` / `ARM64`)**, streaming bit-accurate 24-bit `RTP L24` audio via a Pre-Stage & Instant-Fire engine with dual-socket `IEEE 1588 / PTPv2` silicon RX+TX timestamps (`P50 = 0.38 µs / P99 = 8.38 µs` physical wire jitter) from stereo `2.0` up to `7.1.4` / `9.1.6` Dolby Atmos and `64-channel` studio rigs.

## Highlights

| | |
| --- | --- |
| **No DVS Required** | Streams standard AES67 (`RTP L24` + `PTPv2 / IEEE 1588` silicon timestamping + `SAP/SDP`) directly to any AES67-enabled Dante hardware decoder/amplifier, RAVENNA, Q-SYS, Merging, Genelec UNIO, Neumann, or PipeWire receiver. |
| **Simple & Pro UI + Smart Idle Eco** | Clean everyday **Simple Mode** with 1-click **Pro Mode** expansion, zero-copy 4K High-DPI `DIBSection` rendering, **0.00% GUI CPU** fullscreen movie occlusion awareness, and automatic **Smart Tray Eco-Gearshift (`~0.7%` standby CPU, `<1ms` instant wakeup to isolated P-Core spin)**. |
| **20-Point Audio, Power & 1588 Inspector** | Built-in 4-category, 20-point inspector & 1-click optimizer for Ultimate Performance CPU lock, Core Parking `100%`, USB Selective Suspend, PCIe ASPM, MMCSS `Pro Audio`, 0.5ms kernel timer, NIC Flow Control / EEE / Interrupt Moderation / Bidirectional IEEE 1588 RX+TX silicon timestamps, plus 1Hz crystal `ppm` power-ripple & 1:1 wire bitrate conservation checks. |
| **Built-in Hardware Router** | Automatically discovers Dante/AES67 decoders via mDNS & UDP `4440` ARC, edits 1–64ch subscriptions and speaker labels, sets hardware RX buffer latency (`1.0 / 2.0 / 5.0 / 10.0 ms`), enables hardware AES67 mode on factory-fresh devices, and exports `.SDP` files. |
| **32-bit Digital Preamp & 1ms Lookahead Anti-Clip** | Preserves **`+30.1 dBFS` (`±32.0f`)** float32 headroom from VST3 / Dirac Live room correction, attenuates smoothly in 32-bit float with pure power-amp safety ceiling locks, and rescues hot peaks over `1.0 ms` lookahead with 100% bit-transparency below `-0.10 dBFS`. |

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/studio_simple.png" alt="Simple Mode"></td>
<td width="50%"><img src="docs/studio_pro.png" alt="Pro Mode"></td>
</tr>
<tr>
<td align="center"><b>Default Simple Mode</b></td>
<td align="center"><b>Expanded Pro Workstation Mode</b></td>
</tr>
<tr>
<td width="50%"><img src="docs/studio_health_power.png" alt="20-Point System & Power Optimizer"></td>
<td width="50%"><img src="docs/studio_health_clock.png" alt="Live Clock Power-Ripple & Dual-End 1588 Jitter"></td>
</tr>
<tr>
<td align="center"><b>20-Point System, Power & NIC 1-Click Optimizer</b></td>
<td align="center"><b>Dual-End 1588 Silicon Jitter & 1Hz Crystal Power-Ripple (ppm)</b></td>
</tr>
</table>

## Platforms

| Platform | Package | Architecture & Driver |
| --- | --- | --- |
| **Windows 10 / 11 x64** | `Setup-v3.9.2-win-x64.exe` / `.zip` | Native Dark-Studio GUI + 20-Point Optimizer + **both 64-bit & 32-bit WOW64 `AES67 Virtual ASIO` COM drivers** |
| **Windows 11 ARM64** | `Setup-v3.9.2-win-arm64.exe` / `.zip` | Native Snapdragon X / ARM64 GUI + `aes67_asio_arm64.dll` |
| **macOS 12–15+** | `v3.9.2-macos-universal.pkg` / `.tar.gz` | Universal2 (`arm64` + `x86_64`) user-space CoreAudio HAL `AES67VirtualSoundcard.driver` + `.app` |
| **Linux x86_64 (`amd64`)** | `3.9.2_linux_amd64.deb` / `.tar.gz` | Hard-RT `SCHED_FIFO` daemon + PipeWire / PulseAudio multi-channel virtual sink + Web UI (`:18670`) |
| **Linux ARM64 (`aarch64`)** | `3.9.2_linux_arm64.deb` / `.tar.gz` | Native Raspberry Pi 5 / ARM64 hard-RT daemon + PipeWire virtual sink + Web UI (`:18670`) |

## Download

Grab the latest native installer for your platform on the **[GitHub Releases](https://github.com/sunweike/aes67-virtual-asio/releases/latest)** page.

## License

Released under the [MIT License](LICENSE). Clean-room open-source implementation of public AES67 / RFC 3550 / IEEE 1588-2008 standards.
