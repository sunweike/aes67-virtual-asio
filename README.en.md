<div align="center">

<img src="docs/logo.png" width="96" alt="AES67 Virtual Soundcard Studio Logo">

# AES67 Virtual Soundcard Studio

**One Ethernet cable to your Dolby Atmos cinema or studio — across Windows, macOS, and Linux**

Zero DVS License · Zero Dante Controller · 1–64 Channels · 32-bit Digital Preamp · 1ms Lookahead Anti-Clip

[![Latest Release](https://img.shields.io/github/v/release/sunweike/aes67-virtual-asio?label=Release&color=4f7cff)](../../releases)
[![Downloads](https://img.shields.io/github/downloads/sunweike/aes67-virtual-asio/total?label=Downloads&color=2ea44f)](../../releases)
[![Stars](https://img.shields.io/github/stars/sunweike/aes67-virtual-asio?label=Stars&color=f5b400)](../../stargazers)
[![License](https://img.shields.io/badge/License-MIT%20(Free)-26a269)](LICENSE)
<br>
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20%7C%20macOS%20%7C%20Linux%20(x64%20%26%20ARM64)-6f42c1)](#platforms)
[![Build](https://img.shields.io/github/actions/workflow/status/sunweike/aes67-virtual-asio/build.yml?label=CI%20Build)](../../actions)
[![Protocols](https://img.shields.io/badge/Audio--over--IP-Dante%20(AES67)%20%7C%20RAVENNA%20%7C%20Q--SYS%20%7C%20PTPv2-0d96f6)](#highlights)

[简体中文](README.md) · **English**

[Download](#download) · [Highlights](#highlights) · [Platforms](#platforms) · [API Docs](docs/VISION_MPV_API.md) · [Changelog](CHANGELOG.md)

<img src="docs/hero.png" width="100%" alt="AES67 Virtual Soundcard Studio Workstation, Built-in Dante Router, and Setup Wizard">

</div>

**AES67 Virtual Soundcard Studio** is a free, open-source, zero-dependency multi-channel virtual soundcard and built-in hardware router workstation (< 2 MB native binary). It replaces paid **Audinate DVS (Dante Virtual Soundcard)** licenses and **Dante Controller** across **Windows (`x64` / `x86` / `ARM64`), macOS (`Apple Silicon` + `Intel` Universal2), and Linux (`x86_64` / `ARM64`)**, streaming bit-accurate 24-bit `RTP L24` audio locked to hardware `PTPv2` clocks from stereo `2.0` up to `7.1.4` / `9.1.6` Dolby Atmos and `64-channel` studio rigs.

## Highlights

| | |
| --- | --- |
| **No DVS Required** | Streams standard AES67 (`RTP L24` + `PTPv2` + `SAP/SDP`) directly to any AES67-enabled Dante hardware decoder/amplifier, RAVENNA, Q-SYS, Merging, Genelec UNIO, Neumann, or PipeWire receiver. |
| **Built-in Hardware Router** | Automatically discovers Dante/AES67 decoders via mDNS & UDP `4440` ARC, edits 1–64ch subscriptions and speaker labels, sets hardware RX buffer latency (`1.0 / 2.0 / 5.0 / 10.0 ms`), enables hardware AES67 mode on factory-fresh devices, and exports `.SDP` files. |
| **Smart Atmos Speaker Match** | Recognizes speaker names stored inside your hardware decoder and automatically maps channels to standard Windows / SMPTE `waveext` (`7.1.4` / `9.1.6`) order in one click. |
| **32-bit Digital Preamp & 1ms Lookahead Anti-Clip** | Preserves **`+30.1 dBFS` (`±32.0f`)** float32 headroom from VST3 / Dirac Live room correction, attenuates smoothly in 32-bit float with pure power-amp safety ceiling locks, and rescues hot peaks over `1.0 ms` lookahead with 100% bit-transparency below `-0.10 dBFS`. |
| **Microsecond Hard-RT & 6-Layer Anti-Pop** | `MMCSS Pro Audio` + isolated core QPC pacing on Windows (`P50 = 0.0 µs`), Mach `THREAD_TIME_CONSTRAINT_POLICY` on macOS, `SCHED_FIFO` on Linux, plus raised-cosine fade-in/drain, `-96 dBFS` VST3 tail silence gate, live `8708` FPGA telemetry, and cold-boot route auto-relock. |

## Platforms

| Platform | Package | Architecture & Driver |
| --- | --- | --- |
| **Windows 10 / 11 x64** | `Setup-v3.8.0-win-x64.exe` / `.zip` | Native Dark-Studio GUI + **both 64-bit & 32-bit WOW64 `AES67 Virtual ASIO` COM drivers** |
| **Windows 11 ARM64** | `Setup-v3.8.0-win-arm64.exe` / `.zip` | Native Snapdragon X / ARM64 GUI + `aes67_asio_arm64.dll` |
| **macOS 12–15+** | `v3.8.0-macos-universal.pkg` / `.tar.gz` | Universal2 (`arm64` + `x86_64`) user-space CoreAudio HAL `AES67VirtualSoundcard.driver` + `.app` |
| **Linux x86_64 (`amd64`)** | `3.8.0_linux_amd64.deb` / `.tar.gz` | Hard-RT `SCHED_FIFO` daemon + PipeWire / PulseAudio multi-channel virtual sink + Web UI (`:18670`) |
| **Linux ARM64 (`aarch64`)** | `3.8.0_linux_arm64.deb` / `.tar.gz` | Native Raspberry Pi 5 / ARM64 hard-RT daemon + PipeWire virtual sink + Web UI (`:18670`) |

## Download

Grab the latest native installer for your platform on the **[GitHub Releases](https://github.com/sunweike/aes67-virtual-asio/releases/latest)** page.

## License

Released under the [MIT License](LICENSE). Clean-room open-source implementation of public AES67 / RFC 3550 / IEEE 1588-2008 standards.
