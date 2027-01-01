#ifndef AES67_CONFIG_H
#define AES67_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AES67_MAX_NICS 32

typedef struct Aes67NicInfo {
    char     friendly_name[64];   /* UTF-8 */
    char     description[128];    /* UTF-8 */
    char     adapter_guid[64];    /* "{GUID}" NetCfgInstanceId on Windows */
    char     ipv4[32];
    uint8_t  mac[6];
    uint32_t if_index;
    uint64_t link_speed_bps;
    int      is_ethernet;
    int      is_link_local;       /* 169.254.x.x */
    int      is_up;               /* 1=IfOperStatusUp, 0=cable/decoder powered off */
    int      is_static_ip;        /* 1=Manual static IPv4 */
} Aes67NicInfo;

typedef struct Aes67Config {
    char    nic_ip[32];           /* empty or "auto" = auto-pick */
    char    nic_name[64];         /* friendly name for display/match */
    char    stream_name[48];      /* prefix e.g. "AES67VSC" */
    char    mcast_base[32];       /* default "239.69.10.1" */
    int     rtp_port;             /* default 5004 */
    int     sample_rate;          /* 48000 / 96000 */
    int     num_channels;         /* 1..64 custom (default 16) */
    int     channels_per_flow;    /* 1..16 custom (default 8 for Dante AES67) */
    int     ptime_us;             /* 1000 / 250 / 125 (default 1000 = 1ms) */
    int     buffer_size;          /* 48..2048 (default 240 = 5.0 ms) */
    int     rx_latency_us;        /* 1000..50000 (default 5000 = 5.0 ms) */
    int     ptp_domain;           /* 0..127 (default 0) */
    int     dscp;                 /* 0..63 (default 34 AF41) */
    int     timing_mode;          /* 0=Balanced, 1=UltraPrecision, 2=Eco */
    int     asio_sample_fmt;      /* 0=Float32LSB, 1=Int32LSB, 2=Int24LSB */
    int     dither_enabled;       /* 1=24-bit TPDF dither, 0=pure round */
    int     silence_gate_enabled; /* 1=-96 dBFS VST3 idle noise gate */
    int     hw_watchdog_enabled;  /* 1=auto-relock decoder routes on power-cycle */
    int     pin_tx_core;          /* 1=pin TX thread to isolated high CPU core */
    int     tx_offset_us;         /* -500..+500 us */
    int     auto_start_engine;    /* 1=start engine on launch */
    int     start_minimized;      /* 0=show window, 1=tray only */

    /* Studio Digital Preamp, Lookahead Anti-Clip & Local VisionMPV Control API */
    float   master_vol_db;        /* -80.0 .. 0.0 dB (default 0.0 dB) */
    float   max_vol_db;           /* -36.0 .. 0.0 dB pure power-amp safety ceiling (default 0.0 dB) */
    int     master_mute;          /* 0 / 1 */
    int     anticlip_enabled;     /* 1=1ms lookahead channel-linked anti-clipping limiter (default 1) */
    int     media_keys_enabled;   /* 1=intercept global Vol+/Vol-/Mute keys for preamp */
    int     api_enabled;          /* 1=enable local 127.0.0.1 HTTP JSON API for VisionMPV */
    int     api_port;             /* default 18670 */
} Aes67Config;

/* Convert between perceptual 0..100% slider and studio dB (-80.0 .. 0.0 dB, 50% = -12.04 dB) */
float aes67_vol_pct_to_db(float pct);
float aes67_vol_db_to_pct(float db);

void aes67_config_defaults(Aes67Config *cfg);
void aes67_config_sanitize(Aes67Config *cfg);
int  aes67_config_load(Aes67Config *cfg);
int  aes67_config_save(const Aes67Config *cfg);

int  aes67_enum_nics(Aes67NicInfo *out, int max_count);
int  aes67_resolve_nic(const Aes67Config *cfg, Aes67NicInfo *out);
int  aes67_nic_is_link_up(uint32_t if_index);
int  aes67_flow_mcast_ip(const char *mcast_base, int flow_index, char *out, int out_sz);

#ifdef __cplusplus
}
#endif

#endif /* AES67_CONFIG_H */
