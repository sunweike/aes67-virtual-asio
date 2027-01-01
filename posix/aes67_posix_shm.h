#ifndef AES67_POSIX_SHM_H
#define AES67_POSIX_SHM_H

#include <stdint.h>

#define AES67_POSIX_SHM_PATH   "/tmp/aes67vsc_shm_v6"
#define AES67_POSIX_MAGIC      0x4145533Bu /* 'AES;' */
#define AES67_POSIX_VERSION    6u

#define AES67_MAX_CH           64
#define AES67_MAX_FLOWS        16
#define AES67_RING_FRAMES      8192
#define AES67_RING_MASK        (AES67_RING_FRAMES - 1)

#pragma pack(push, 8)
typedef struct Aes67PosixShm {
    uint32_t magic;
    uint32_t version;
    volatile int32_t engine_pid;
    volatile int32_t engine_running;

    /* Shared Audio Format & Config */
    volatile int32_t sample_rate;          /* 48000 / 96000 */
    volatile int32_t num_channels;         /* 1 .. 64 */
    volatile int32_t channels_per_flow;    /* 1 .. 16 (8 for Dante AES67) */
    volatile int32_t ptime_us;             /* 1000 / 250 */
    volatile int32_t preferred_buf_size;   /* default 240 */
    volatile int32_t rx_latency_us;        /* default 5000 */
    volatile int32_t ptp_domain;           /* default 0 */
    volatile int32_t rtp_port;             /* default 5004 */
    volatile int32_t dscp;                 /* default 34 (AF41) */
    volatile int32_t dither_enabled;       /* 1 = 24-bit TPDF dither */
    volatile int32_t silence_gate_enabled; /* 1 = -96 dBFS VST3 tail auto-zero */
    volatile int32_t hw_watchdog_enabled;  /* 1 = cold-boot auto-relock */

    /* Connected Audio Client (CoreAudio HAL / PipeWire Bridge) */
    volatile int32_t client_pid;
    volatile int32_t client_active;
    volatile int32_t client_streaming;
    volatile int32_t client_channels;
    volatile int32_t client_buffer_size;
    volatile int64_t client_heartbeat_ms;
    char             client_name[64];

    /* Lock-free SPSC Ringbuffer Cursors (cache-line separated) */
    uint8_t          _pad0[64];
    volatile int64_t write_frame;
    uint8_t          _pad1[56];
    volatile int64_t read_frame;
    volatile int64_t sample_position;
    uint8_t          _pad2[48];

    /* Safe Test Tone & Stats Reset */
    volatile int32_t test_tone_channel;    /* -1 = off, 0..63 = active channel */
    volatile float   test_tone_gain_db;    /* clamped <= -20.0 dBFS */
    volatile int32_t reset_stats_req;

    /* 32-bit Float Digital Preamp & 1.0ms Lookahead Anti-Clip Limiter */
    volatile float    master_vol_db;       /* -80.0 .. 0.0 dB */
    volatile float    max_vol_db;          /* -36.0 .. 0.0 dB safety ceiling */
    volatile int32_t  master_mute;
    volatile int32_t  master_dim;
    volatile int32_t  anticlip_enabled;
    volatile float    anticlip_cur_gr_db;
    volatile float    anticlip_max_gr_db;
    volatile int64_t  stat_anticlip_hits;
    volatile int32_t  api_port;

    /* Live PTPv2, RTP TX & Decoder FPGA Telemetry */
    volatile int32_t ptp_locked;
    volatile double  ptp_offset_us;
    volatile double  ptp_drift_ppm;
    volatile int64_t ptp_sync_count;

    volatile int64_t tx_packets_sent;
    volatile int64_t stat_underruns;
    volatile int64_t stat_overruns;
    volatile int64_t stat_nan_guarded;
    volatile double  tx_jitter_p50_us;
    volatile double  tx_jitter_p99_us;
    volatile double  tx_jitter_max_us;
    volatile double  wire_bitrate_mbps;
    volatile int32_t ring_fill_frames;
    volatile int32_t num_flows;

    char nic_name[64];
    char nic_ip[32];
    char ptp_gm_id[32];
    char ptp_gm_ip[32];
    char stream_names[AES67_MAX_FLOWS][64];
    char flow_ips[AES67_MAX_FLOWS][32];

    volatile int32_t hw_hb_online;
    volatile double  hw_fpga_max_lat_us;
    volatile int64_t hw_fpga_late_pkts;
    volatile double  hw_rx_mbps;
    volatile double  hw_clock_ppm;
    volatile int32_t hw_watchdog_relocks;
    uint8_t          hw_mac[6];
    uint8_t          _pad_hw[2];

    volatile float peak_db[AES67_MAX_CH];

    /* Interleaved Float32 ringbuffer (+30.1 dBFS / ±32.0f headroom): 2 MB */
    float ring[AES67_RING_FRAMES * AES67_MAX_CH];
} Aes67PosixShm;
#pragma pack(pop)

#endif /* AES67_POSIX_SHM_H */
