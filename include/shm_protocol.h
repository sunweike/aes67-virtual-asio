#ifndef AES67VSC_SHM_PROTOCOL_H
#define AES67VSC_SHM_PROTOCOL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AES67VSC_SHM_NAME          L"Local\\AES67VSC_SHM_V6"
#define AES67VSC_TICK_EVENT_NAME   L"Local\\AES67VSC_TICK_V6"
#define AES67VSC_SHOW_MSG_NAME     L"AES67VSC_SHOW_WINDOW_MSG"

#define AES67VSC_SHM_MAGIC         0x4145533Bu /* 'AES;' */
#define AES67VSC_SHM_VERSION       6u

#define AES67VSC_MAX_CHANNELS      64
#define AES67VSC_MAX_FLOWS         16
#define AES67VSC_RING_FRAMES       8192        /* Power of 2 (~170 ms @ 48 kHz) */
#define AES67VSC_RING_MASK         (AES67VSC_RING_FRAMES - 1)

/* Timing modes */
enum {
    AES67_TIMING_BALANCED        = 0, /* High-res timer + short QPC spin (~1% CPU, <15us P99) */
    AES67_TIMING_ULTRA_PRECISION = 1, /* Pinned core + adaptive QPC spin (<2us P99) */
    AES67_TIMING_ECO             = 2  /* Timer-driven low-CPU (<0.3% CPU) */
};

/* ASIO sample format modes */
enum {
    AES67_ASIO_FMT_FLOAT32 = 0, /* ASIOSTFloat32LSB (default, zero-copy for mpv/Dirac/REAPER) */
    AES67_ASIO_FMT_INT32   = 1, /* ASIOSTInt32LSB */
    AES67_ASIO_FMT_INT24   = 2  /* ASIOSTInt24LSB */
};

/* Built-in test signal modes */
enum {
    AES67_TONE_SINE_440  = 0,
    AES67_TONE_SINE_1000 = 1,
    AES67_TONE_PINK      = 2
};

#pragma pack(push, 8)
typedef struct Aes67Shm {
    uint32_t magic;
    uint32_t version;
    volatile int32_t engine_pid;
    volatile int32_t engine_running;

    /* ---- Engine configuration published to ASIO driver ---- */
    volatile int32_t sample_rate;          /* 48000 / 96000 */
    volatile int32_t num_channels;         /* 1..64 custom */
    volatile int32_t channels_per_flow;    /* 1..16 custom (8 for Dante AES67) */
    volatile int32_t ptime_us;             /* 1000 / 250 / 125 */
    volatile int32_t preferred_buf_size;   /* 48..2048 (default 240 = 5ms) */
    volatile int32_t rx_latency_us;        /* default 5000 (5.0 ms) */
    volatile int32_t ptp_domain;           /* default 0 */
    volatile int32_t rtp_port;             /* default 5004 */
    volatile int32_t dscp;                 /* default 34 (AF41) */
    volatile int32_t timing_mode;          /* AES67_TIMING_* */
    volatile int32_t asio_sample_fmt;      /* AES67_ASIO_FMT_* */
    volatile int32_t dither_enabled;       /* 1 = 24-bit TPDF dither */
    volatile int32_t silence_gate_enabled; /* 1 = -96 dBFS ultra-low VST3 tail auto-zero gate */
    volatile int32_t hw_watchdog_enabled;  /* 1 = auto re-lock decoder AES67 routes on cold boot */
    volatile int32_t pin_tx_core;          /* 1 = pin TX thread to isolated high CPU core */
    volatile int32_t tx_offset_us;         /* optional TX pacing lead/lag offset */

    /* ---- Connected ASIO client state ---- */
    volatile int32_t client_pid;
    volatile int32_t client_active;
    volatile int32_t client_streaming;
    volatile int32_t client_channels;
    volatile int32_t client_buffer_size;
    volatile int64_t client_heartbeat_ms;
    char             client_name[64];

    /* ---- Cache-line separated lock-free SPSC ringbuffer cursors ---- */
    uint8_t          _pad0[64];
    volatile int64_t write_frame;          /* written solely by ASIO host (release store) */
    uint8_t          _pad1[56];
    volatile int64_t read_frame;           /* advanced solely by Engine TX thread (release store) */
    volatile int64_t tick_seq;
    volatile int64_t sample_position;
    volatile int64_t last_tick_qpc_ns;
    volatile float   tx_send_us;           /* Smoothed kernel sendto/WSASendMsg execution time (us) */
    volatile int32_t tx_ts_source;         /* 0=Post-sendto QPC, 1=NDIS Kernel TX, 2=1588 Silicon PHY TX */
    volatile int32_t ui_visible;           /* 1=Studio or Diagnostic UI visible, 0=hidden in tray */
    volatile int32_t idle_eco_active;      /* 1=Smart Tray Idle Eco-Hold active (<0.8% CPU, routes hot-locked) */
    uint8_t          _pad2[16];

    /* ---- Built-in safe speaker test tone control (GUI -> Engine) ---- */
    volatile int32_t test_tone_channel;    /* -1 = off, 0..63 = single ch */
    volatile int32_t test_tone_mode;       /* AES67_TONE_* */
    volatile float   test_tone_gain_db;    /* clamped <= -20.0 dBFS */
    volatile int32_t reset_stats_req;      /* GUI sets 1 -> Engine resets stats */

    /* ---- 32-bit Float Studio Digital Preamp, Lookahead Anti-Clip & Pure Power-Amp Limiter ---- */
    volatile float    master_vol_db;        /* -80.0 .. 0.0 dB (-80 = silent, 0 = unity) */
    volatile float    max_vol_db;           /* -36.0 .. 0.0 dB safety ceiling lock for pure power amps */
    volatile int32_t  master_mute;          /* 1 = muted (smooth 12ms cosine ramp to 0) */
    volatile int32_t  master_dim;           /* 1 = -20 dB instant dim */
    volatile int32_t  anticlip_enabled;     /* 1 = 1.0ms lookahead channel-linked true anti-clip limiter */
    volatile float    anticlip_cur_gr_db;   /* Current real-time gain reduction in dB (0.0 .. -30.0) */
    volatile float    anticlip_max_gr_db;   /* Peak gain reduction applied since reset (0.0 .. -30.0) */
    volatile int64_t  stat_anticlip_hits;   /* Count of over-0dBFS clipping events smoothly rescued */
    volatile int32_t  api_port;             /* Active local HTTP API port (default 18670 on 127.0.0.1) */
    volatile uint32_t preamp_DirtySeq;      /* Incremented whenever API updates preamp so GUI syncs & persists */

    /* ---- Live telemetry (Engine -> GUI) ---- */
    volatile int32_t ptp_locked;
    volatile int32_t ts_source;            /* 0=UserQPC, 1=NDIS/SO_TIMESTAMP */
    volatile int32_t tx_core_id;           /* CPU core index TX thread is pinned to, or -1 */
    volatile double  ptp_offset_us;
    volatile double  ptp_drift_ppm;
    volatile double  ptp_path_delay_us;
    volatile int64_t ptp_sync_count;
    volatile int64_t ptp_delay_resp_count;

    volatile int64_t tx_packets_sent;
    volatile int64_t stat_underruns;
    volatile int64_t stat_overruns;
    volatile int64_t stat_nan_guarded;     /* Count of NaN/Inf samples intercepted */
    volatile double  tx_jitter_p50_us;
    volatile double  tx_jitter_p99_us;
    volatile double  tx_jitter_p999_us;
    volatile double  tx_jitter_max_us;
    volatile double  wire_bitrate_mbps;
    volatile int32_t packet_payload_bytes;
    volatile int32_t ring_fill_frames;

    volatile int32_t num_flows;
    char nic_name[64];
    char nic_ip[32];
    char ptp_gm_id[32];
    char ptp_gm_ip[32];
    char stream_names[AES67VSC_MAX_FLOWS][64];
    char flow_ips[AES67VSC_MAX_FLOWS][32];
    char last_error[192];

    /* ---- Hardware Decoder FPGA Telemetry (from 224.0.0.233:8708 ConMon Heartbeat) ---- */
    volatile int32_t hw_hb_online;         /* 1 if receiving 1Hz hardware heartbeat from decoder */
    volatile double  hw_fpga_max_lat_us;   /* Max packet arrival jitter/latency measured by decoder FPGA */
    volatile int64_t hw_fpga_late_pkts;    /* Cumulative late/dropped audio packets inside decoder FPGA */
    volatile int64_t hw_rx_err_pkts;       /* Cumulative physical NIC RX errors on decoder */
    volatile double  hw_rx_mbps;           /* Actual RX bitrate measured by decoder NIC */
    volatile double  hw_clock_ppm;         /* Decoder internal clock frequency offset (ppm) */
    volatile int32_t hw_watchdog_relocks;  /* Count of automatic cold-boot route recovery events */
    volatile int32_t gate_active_channels; /* Number of channels currently blanked by -96dBFS gate */
    uint8_t          hw_mac[6];
    uint8_t          _pad_hw[2];

    /* Live per-channel peak levels in dBFS (-120.0 .. 0.0) */
    volatile float peak_db[AES67VSC_MAX_CHANNELS];

    /* Interleaved float32 PCM ringbuffer: 8192 * 64 * 4 = 2 MB */
    float ring[AES67VSC_RING_FRAMES * AES67VSC_MAX_CHANNELS];
} Aes67Shm;
#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* AES67VSC_SHM_PROTOCOL_H */
