# 视界 MPV (Vision MPV) ↔ AES67 虚拟声卡 Studio 本地联动 API 文档

为保证 **视界 MPV (`mpv_swk` / `vision-desktop`)** 在使用 `asio/AES67 Virtual ASIO` 直通输出时仍能实现 **100% 互通的硬件前级级音量控制、防炸箱上限保护与实时锁流状态展示**，`AES67 虚拟声卡 Studio` 内置了零依赖、超低延迟（`< 0.2 ms`）的 **双通道本地控制服务**：

1. **本地回环 HTTP/1.1 JSON REST 服务**（默认 `http://127.0.0.1:18670/api/v1`，带 CORS 头，永不触发 Windows 防火墙弹窗、不受代理或外网断网影响）；
2. **端口自动发现文件**（`%APPDATA%\AES67VirtualSoundcard\api_endpoint.json`）与 **共享内存直通结构**（`Local\AES67VSC_SHM_V5`）。

> **防失联保障**：当视界 MPV 打开 `asio/AES67 Virtual ASIO` 时，若后台尚未运行 `AES67VirtualSoundcard.exe`，ASIO 驱动会自动静默拉起 `AES67VirtualSoundcard.exe --minimized` 并在 5ms 内就绪 `127.0.0.1:18670` API 服务，彻底杜绝不联通问题。

---

## 一、 自动发现文件 (`api_endpoint.json`)

路径：`%APPDATA%\AES67VirtualSoundcard\api_endpoint.json`

```json
{
  "service": "aes67-virtual-asio",
  "version": "3.9.2",
  "active": true,
  "host": "127.0.0.1",
  "port": 18670,
  "base_url": "http://127.0.0.1:18670/api/v1",
  "pid": 10560,
  "shm_name": "Local\\AES67VSC_SHM_V5"
}
```
*(通常直接请求固定默认端口 `http://127.0.0.1:18670/api/v1/...` 即可；若 18670 被其他软件占用，服务会自动顺延至 `18671..18679` 并写入该文件。)*

---

## 二、 HTTP JSON 接口一览（均同时支持 `GET` URL 参数与 `POST` JSON 请求体）

### 1. 健康探活 `GET /api/v1/ping`
返回：
```json
{"ok":true,"service":"aes67-virtual-asio","version":"3.9.2","asio_driver":"AES67 Virtual ASIO","api_port":18670,"pid":10560}
```

### 2. 查询/设置数字前级总音量 `GET | POST /api/v1/volume`
内部采用 **32-bit Float 浮点衰减 + 12ms 逐采样无拉链音平滑过渡 + 24-bit TPDF Dither**，动态余量 144 dB。
百分比 `pct (0..100)` 与分贝 `db (-80..0)` 满足专业监听推子二次对数曲线（`50% = -12.04 dB`，`75% = -5.0 dB`，`100% = 0.0 dB`，`0% = -80 dB` 纯零静音），并受 `max_volume_db`（纯后级防炸箱上限锁）硬限幅保护。

- **仅查询当前音量**：
  `GET http://127.0.0.1:18670/api/v1/volume`
- **按百分比设置音量（0 ~ 100，适合绑定播放器主音量条）**：
  `POST http://127.0.0.1:18670/api/v1/volume`  Body: `{"pct": 75.0}`
  *(或 `GET http://127.0.0.1:18670/api/v1/volume?pct=75`)*
- **按分贝精确设置音量（-80.0 ~ 0.0 dB）**：
  `POST http://127.0.0.1:18670/api/v1/volume`  Body: `{"db": -12.0}`
- **滚轮 / 快捷键相对步进调音（`step_db` 或 `step_pct`）**：
  `GET http://127.0.0.1:18670/api/v1/volume?step_db=-1.5` 或 `?step_pct=5`
- **修改纯后级防炸箱上限锁（`max_db`，范围 `-36.0 ~ 0.0`）**：
  `POST http://127.0.0.1:18670/api/v1/volume`  Body: `{"max_db": -12.0}`

返回 JSON：
```json
{
  "ok": true,
  "volume_db": -12.04,
  "volume_pct": 50.0,
  "max_volume_db": 0.00,
  "max_volume_pct": 100.0,
  "effective_db": -12.04,
  "muted": false,
  "dimmed": false,
  "anticlip_enabled": true,
  "anticlip_hits": 0,
  "anticlip_max_gr_db": 0.00
}
```

### 3. 静音控制 `GET | POST /api/v1/mute`
- 切换静音：`POST http://127.0.0.1:18670/api/v1/mute`（或 `GET /api/v1/mute?toggle=1`）
- 指定状态：`GET /api/v1/mute?mute=1`（静音） / `GET /api/v1/mute?mute=0`（取消静音）

### 4. 一键闪避（Dim `-20 dB`）`GET | POST /api/v1/dim`
- 切换 `-20 dB` 闪避：`POST http://127.0.0.1:18670/api/v1/dim`（或 `GET /api/v1/dim?toggle=1`）

### 5. 全链路状态与电平遥测 `GET /api/v1/status`
供视界 MPV OSD / 设置中心实时显示 PTP 时钟锁、解码器 FPGA 抖动、ASIO 缓冲水位及各声道峰值电平：
```json
{
  "ok": true,
  "service": "aes67-virtual-asio",
  "version": "3.9.2",
  "api_port": 18670,
  "engine_running": true,
  "idle_eco_active": false,
  "sample_rate": 48000,
  "channels": 12,
  "volume_db": -6.00,
  "volume_pct": 70.8,
  "max_volume_db": 0.00,
  "max_volume_pct": 100.0,
  "effective_db": -6.00,
  "muted": false,
  "dimmed": false,
  "nic_name": "dante",
  "nic_ip": "169.254.8.1",
  "ptp_locked": true,
  "ptp_gm_ip": "169.254.8.22",
  "ptp_offset_us": 0.38,
  "ptp_ts_source": "hardware_1588",
  "tx_ts_source": "hardware_1588_tx",
  "tx_jitter_p50_us": 0.43,
  "tx_jitter_p99_us": 8.38,
  "hw_decoder_online": true,
  "hw_fpga_jitter_us": 20.80,
  "hw_late_packets": 0,
  "asio_driver": "AES67 Virtual ASIO",
  "asio_client": "mpv.exe",
  "asio_streaming": true,
  "ring_fill_ms": 13.50,
  "underruns": 0,
  "overruns": 0,
  "peaks_db": [-32.4, -33.1, -28.0, -40.2, -38.5, -39.0, -35.1, -35.4, -44.0, -44.2, -46.1, -45.8]
}
```

---

## 三、 视界 MPV 调用示例

### 1. `vision-desktop` 前端 / WebUI (TypeScript / JS)
```ts
// 当检测到当前音频设备为 "asio/AES67 Virtual ASIO" 时，将播放器主音量设为 100% (bit-perfect 进 Dirac VST3)，
// 改由 AES67 Studio 32-bit 数字前级统一控制后级音量（避免在 Dirac 房间校正前衰减损失信噪比！）
export async function setAes67VolumePct(pct: number) {
  const res = await fetch(`http://127.0.0.1:18670/api/v1/volume?pct=${pct.toFixed(1)}`);
  return res.json();
}
```

### 2. `mpv` Lua 脚本快捷键绑定示例
```lua
local utils = require 'mp.utils'

local function aes67_call(path)
    mp.command_native_async({
        name = "subprocess",
        playback_only = false,
        capture_stdout = true,
        args = {"curl", "-s", "--connect-timeout", "0.2", "http://127.0.0.1:18670/api/v1/" .. path}
    }, function(ok, res)
        if ok and res and res.stdout and #res.stdout > 0 then
            local data = utils.parse_json(res.stdout)
            if data and data.ok then
                if data.muted then
                    mp.osd_message("AES67 前级: 已静音 (MUTE)", 1.5)
                else
                    mp.osd_message(string.format("AES67 前级音量: %.1f dB (%d%%)", data.volume_db, math.floor(data.volume_pct + 0.5)), 1.5)
                end
            end
        end
    end)
end

-- 可按需绑定快捷键直接调声卡 32-bit 数字前级（Dirac VST3 后级无损调音）
mp.add_key_binding(nil, "aes67-vol-up",   function() aes67_call("volume?step_db=1.5") end)
mp.add_key_binding(nil, "aes67-vol-down", function() aes67_call("volume?step_db=-1.5") end)
mp.add_key_binding(nil, "aes67-vol-mute", function() aes67_call("mute?toggle=1") end)
```
