#ifndef AES67_DANTE_ARC_H
#define AES67_DANTE_ARC_H

#include <stdint.h>
#include "aes67_sap.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AES67_ARC_MAX_RX       64
#define AES67_ARC_MAX_DEVICES  8
#define AES67_ARC_DEFAULT_PORT 4440

typedef struct Aes67ArcChannel {
    uint16_t rx_id;             /* 1-based receiver channel index (1..64) */
    char     rx_name[64];       /* UTF-8 speaker label stored in decoder flash */
    char     tx_channel[64];    /* Native Dante TX channel if native-routed */
    char     tx_device[64];     /* Native Dante TX device if native-routed */
    uint16_t rx_status;         /* 0x0101 = receiving active audio packets */
    uint16_t sub_status;        /* 0x0009=Dante unicast, 0x000A=Dante mcast, 0x000E=AES67 RTP */

    int      is_external_aes67; /* 1 if bound to an external AES67 RTP multicast flow */
    char     ext_mcast_ip[32];  /* Multicast group IP from 0x3200 flow table */
    uint16_t ext_port;          /* UDP port from 0x3200 flow table */
    int      ext_slot;          /* 1-based slot index inside that AES67 flow */
    int      mapped_local_ch;   /* 1..64 if matched to our local AES67VirtualSoundcard flow, else 0 */
} Aes67ArcChannel;

typedef struct Aes67ArcDevice {
    int      online;
    char     ip[32];
    uint16_t arc_port;
    uint16_t proto_id;            /* Negotiated ARC version, e.g. 0x2729 */
    char     friendly_name[64];   /* e.g. SoundProAudio-0816 */
    char     model_name[64];      /* e.g. Audiocom-a203-0816 */
    uint32_t hw_rx_latency_ns;    /* Current configured hardware RX latency in ns (from 0x1100) */
    uint32_t hw_min_latency_ns;   /* Minimum supported hardware latency in ns (from 0x8204) */
    char     aes67_prefix[32];    /* Configured AES67 multicast prefix (from 0x8060) */
    int      rx_count;
    Aes67ArcChannel rx[AES67_ARC_MAX_RX];
} Aes67ArcDevice;

/* Live 1Hz FPGA telemetry parsed from 224.0.0.233:8708 ConMon Heartbeat */
typedef struct Aes67HwHeartbeat {
    char     src_ip[32];
    uint8_t  mac[6];
    double   clock_ppm;
    double   rx_mbps;
    uint32_t rx_err_delta;
    double   fpga_max_lat_us;
    uint32_t fpga_late_delta;
    int      ch_count;
    int8_t   ch_db[AES67_ARC_MAX_RX]; /* -127 = silence (0xFE), <=0 dBFS */
} Aes67HwHeartbeat;

/* Discover ARC-capable Dante/AES67 receivers on the selected NIC via mDNS + PTP GM IP + saved target. */
int aes67_arc_discover(const char *local_ip,
                       const char *hint_gm_ip,
                       Aes67ArcDevice *out_devs,
                       int max_devs);

/* Query full receiver info, hardware latency properties, 1..64 RX channel names, and AES67 RTP flows. */
int aes67_arc_query_device(const char *local_ip,
                           const char *target_ip,
                           uint16_t arc_port,
                           const Aes67SapFlow *local_flows,
                           int num_local_flows,
                           int ch_per_flow,
                           Aes67ArcDevice *out_dev);

/* Directly set decoder hardware receive buffer latency (e.g. 1000, 2000, 5000, 10000 us) via ARC 0x1101 + 0x1F01. */
int aes67_arc_set_hardware_latency(const char *local_ip,
                                   const Aes67ArcDevice *dev,
                                   uint32_t latency_us,
                                   char *err_buf,
                                   int err_sz);

/* Enable/disable hardware AES67 mode on out-of-the-box Dante devices via ConMon port 8700 (0x1006) + optional reboot. */
int aes67_conmon_enable_aes67(const char *local_ip,
                              const char *target_ip,
                              const uint8_t mac[6],
                              int enable,
                              int reboot_now);

/* Export standard RFC 4566 / AES67 .sdp files for non-Dante receivers (RAVENNA / Q-SYS / Merging / PipeWire).
 * Returns number of exported .sdp files, and writes output directory path to out_dir_used. */
int aes67_export_sdp_files(const char *local_ip,
                           const Aes67SapFlow *flows,
                           int num_flows,
                           const char *gm_id_str,
                           int ptp_domain,
                           char *out_dir_used,
                           int dir_sz);

/* Apply local AES67 Virtual Soundcard routing map to decoder hardware and save auto-relock watchdog profile. */
int aes67_arc_apply_local_routing(const char *local_ip,
                                  const Aes67ArcDevice *dev,
                                  const Aes67SapFlow *local_flows,
                                  int num_local_flows,
                                  int ch_per_flow,
                                  const int *rx_to_local_ch,
                                  char *err_buf,
                                  int err_sz);

/* Rename a single RX channel label (UTF-8, stored persistently in decoder hardware). */
int aes67_arc_rename_rx_channel(const char *local_ip,
                                const Aes67ArcDevice *dev,
                                uint16_t rx_id,
                                const char *new_utf8_name);

/* Backup / Restore routing table */
int aes67_arc_save_backup(const Aes67ArcDevice *dev, const char *custom_path);
int aes67_arc_has_backup(const char *custom_path, char *summary_out, int summary_sz);
int aes67_arc_restore_backup(const char *local_ip,
                             const Aes67ArcDevice *dev,
                             const Aes67SapFlow *local_flows,
                             int num_local_flows,
                             int ch_per_flow,
                             const char *custom_path,
                             char *err_buf,
                             int err_sz);

void aes67_arc_build_inherited_map(const Aes67ArcDevice *dev,
                                   int max_local_channels,
                                   int *out_rx_to_local_ch);

/* Build smart Windows/SMPTE waveext channel map (MPV / Dirac / Dolby Atmos standard order)
 * by semantically recognizing Chinese & English speaker names stored in decoder RX channels. */
int  aes67_arc_build_semantic_map(const Aes67ArcDevice *dev,
                                  int max_local_channels,
                                  int *out_rx_to_local_ch);

/* Open non-blocking UDP listener on 224.0.0.233:8708 for 1Hz decoder FPGA health heartbeats. */
uintptr_t aes67_hb_open_socket(const char *local_ip);
void      aes67_hb_close_socket(uintptr_t sock);
void      aes67_hb_rejoin_multicast(uintptr_t sock, const char *local_ip);
int       aes67_hb_poll_socket(uintptr_t sock, const char *local_ip,
                               const char *prefer_ip, Aes67HwHeartbeat *out_hb);

/* Cold-boot auto-relock watchdog: checks if previously bound decoder rebooted with unlocked AES67 flows
 * and silently re-activates 0x3201 subscriptions. Returns 1 if relocked, 0 otherwise. */
int aes67_arc_watchdog_heal(const char *local_ip,
                            const char *hint_ip,
                            const Aes67SapFlow *local_flows,
                            int num_local_flows,
                            int ch_per_flow);

#ifdef __cplusplus
}
#endif

#endif /* AES67_DANTE_ARC_H */
