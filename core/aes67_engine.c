#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <avrt.h>
#include <mmsystem.h>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#define AES67_CPU_PAUSE() _mm_pause()
#else
#define AES67_CPU_PAUSE() YieldProcessor()
#endif

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aes67_engine.h"
#include "aes67_ptp.h"
#include "aes67_sap.h"
#include "aes67_dante_arc.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

/* Raised-cosine anti-pop ramp length (10 ms) & fast underrun decay (3 ms) */
#define DECLICK_MS        10
#define UNDERRUN_DECAY_MS 3
#define PI_D              3.14159265358979323846

/* Lock-free 0.5 us resolution jitter histogram (0 .. 2047.5 us = 4096 bins) */
#define JITTER_HIST_BINS  4096

struct Aes67Engine {
    HANDLE          hShm;
    Aes67Shm       *shm;
    HANDLE          hTickEvent;

    Aes67Config     cfg;
    Aes67NicInfo    nic;
    Aes67PtpClock  *ptp;

    SOCKET          s_tx;
    SOCKET          s_sap;
    uintptr_t       s_hb;
    HANDLE          tx_thread;
    HANDLE          ctrl_thread;
    volatile LONG   stop_flag;
    int             running;

    int             num_flows;
    Aes67SapFlow    flows[AES67VSC_MAX_FLOWS];
    struct sockaddr_in flow_dsts[AES67VSC_MAX_FLOWS];
    uint32_t        flow_ssrcs[AES67VSC_MAX_FLOWS];

    /* Lock-free telemetry bridge between hard-RT TX thread and housekeeping thread */
    volatile LONG   jitter_hist[JITTER_HIST_BINS];
    volatile LONG   jitter_max_tenths_us;
    volatile LONG64 rt_tx_packets;
    volatile LONG   rt_ring_fill;
};

static inline int64_t qpc_now(void) {
    LARGE_INTEGER li;
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

static inline void wr16be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xff);
}
static inline void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xff);
    p[2] = (uint8_t)((v >> 8) & 0xff);
    p[3] = (uint8_t)(v & 0xff);
}

static inline uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static inline float tpdf_lsb(uint32_t *rng) {
    float r1 = (float)(xorshift32(rng) >> 8) * (1.0f / 16777216.0f);
    float r2 = (float)(xorshift32(rng) >> 8) * (1.0f / 16777216.0f);
    return r1 - r2;
}

/* Raised-cosine C1-continuous half-wave gain (0 -> 1 with zero slope at both ends) */
static inline float smooth_ramp(int pos, int len) {
    if (pos <= 0) return 0.0f;
    if (pos >= len) return 1.0f;
    double x = (double)pos / (double)len;
    return (float)(0.5 - 0.5 * cos(PI_D * x));
}

/* Sanitize NaN/Inf/denormal on Float32 ringbuffer ingest while preserving +30.1 dBFS (±32.0f) headroom
 * for downstream Digital Preamp & 1.0ms Lookahead Anti-Clip Limiter! */
static inline float sanitize_ingest_sample(float v, int64_t *nan_cnt) {
    if (!isfinite(v)) {
        (*nan_cnt)++;
        return 0.0f;
    }
    if (v > 32.0f)  return 32.0f;
    if (v < -32.0f) return -32.0f;
    if (fabsf(v) < 1e-18f) return 0.0f;
    return v;
}

/* Final output safety clamp before 24-bit L24 quantization */
static inline float sanitize_sample(float v, int64_t *nan_cnt) {
    if (!isfinite(v)) {
        (*nan_cnt)++;
        return 0.0f;
    }
    if (v > 0.9999998f)  return 0.9999998f;
    if (v < -0.9999998f) return -0.9999998f;
    if (fabsf(v) < 1e-18f) return 0.0f;
    return v;
}

/* Fast hardware round-to-nearest int32 (SSE2 on x86/x64, ARMv8 FCVTNS/lrintf on ARM64) */
static inline int32_t fast_round_s24(float scaled) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    int32_t s24 = _mm_cvtss_si32(_mm_set_ss(scaled));
#else
    int32_t s24 = (int32_t)lrintf(scaled);
#endif
    if (s24 > 8388607)  s24 = 8388607;
    if (s24 < -8388607) s24 = -8388607;
    return s24;
}

static SOCKET make_tx_socket(const char *local_ip, int ttl, int dscp, int mcast_loop) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    struct in_addr ifa;
    if (inet_pton(AF_INET, local_ip, &ifa) != 1) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa));
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof(ttl));
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, (const char *)&mcast_loop, sizeof(mcast_loop));
    if (dscp > 0) {
        int tos = (dscp << 2);
        setsockopt(s, IPPROTO_IP, IP_TOS, (const char *)&tos, sizeof(tos));
    }
    int sndbuf = 1048576;
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char *)&sndbuf, sizeof(sndbuf));
    return s;
}

static inline int64_t samples_to_ptp_ns(int64_t samples, int sample_rate) {
    int64_t sec = samples / (int64_t)sample_rate;
    int64_t rem = samples % (int64_t)sample_rate;
    if (rem < 0) {
        rem += sample_rate;
        sec -= 1;
    }
    return sec * 1000000000LL + (rem * 1000000000LL) / (int64_t)sample_rate;
}

typedef struct Aes67PowerThrottle {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
} Aes67PowerThrottle;

typedef BOOL (WINAPI *PFN_SetProcInfo)(HANDLE, int, PVOID, DWORD);
typedef BOOL (WINAPI *PFN_SetThrInfo)(HANDLE, int, PVOID, DWORD);
typedef BOOL (WINAPI *PFN_GetCpuSets)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
typedef LONG (NTAPI  *PFN_NtSetTimerResolution)(ULONG DesiredResolution, BOOLEAN SetResolution, PULONG CurrentResolution);

/* Request Windows 0.5 ms (5000 x 100ns) finest kernel clock tick resolution via ntdll!NtSetTimerResolution.
 * Returns actual kernel timer resolution in 100ns units (5000 = 0.5ms, 10000 = 1.0ms). */
static ULONG request_subms_timer_resolution(BOOLEAN enable) {
    ULONG actual_100ns = 10000;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        PFN_NtSetTimerResolution pNtSet =
            (PFN_NtSetTimerResolution)(void *)GetProcAddress(ntdll, "NtSetTimerResolution");
        if (pNtSet) {
            ULONG cur = 0;
            if (pNtSet(5000, enable, &cur) == 0 && cur > 0) {
                actual_100ns = cur;
            }
        }
    }
    return actual_100ns;
}

/* Explicitly opt out of Windows 11 EcoQoS frequency throttling (0x1) & background timer coalescing (0x4)
 * so minimized tray operation during fullscreen Dolby Vision / Direct3D11 movie playback keeps <2us pacing! */
static void disable_background_throttling(int also_current_thread) {
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;

    PFN_SetProcInfo pSetProc = (PFN_SetProcInfo)(void *)GetProcAddress(k32, "SetProcessInformation");
    if (pSetProc) {
        Aes67PowerThrottle pt = { 1, 0x1u | 0x4u, 0u }; /* EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION */
        if (!pSetProc(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &pt, sizeof(pt))) {
            pt.ControlMask = 0x1u;
            pSetProc(GetCurrentProcess(), 4, &pt, sizeof(pt));
        }
    }
    if (also_current_thread) {
        PFN_SetThrInfo pSetThr = (PFN_SetThrInfo)(void *)GetProcAddress(k32, "SetThreadInformation");
        if (pSetThr) {
            Aes67PowerThrottle tt = { 1, 0x1u | 0x4u, 0u };
            if (!pSetThr(GetCurrentThread(), 0 /* ThreadPowerThrottling */, &tt, sizeof(tt))) {
                tt.ControlMask = 0x1u;
                pSetThr(GetCurrentThread(), 0, &tt, sizeof(tt));
            }
        }
    }
}

/* Hybrid-aware CPU core isolation:
 * Queries Windows CPU Set topology to prefer the highest-numbered Performance P-Core (highest EfficiencyClass)
 * and its primary SMT thread (avoiding both Core 0 ISR/DPC traffic and 12th-15th Gen E-Cores!). */
static int pin_to_isolated_core(void) {
    DWORD_PTR proc_mask = 0, sys_mask = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask))
        return -1;

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    PFN_GetCpuSets pGetSets = k32 ? (PFN_GetCpuSets)(void *)GetProcAddress(k32, "GetSystemCpuSetInformation") : NULL;
    if (pGetSets) {
        ULONG req_len = 0;
        pGetSets(NULL, 0, &req_len, GetCurrentProcess(), 0);
        if (req_len > 0 && req_len < 65536) {
            uint8_t *buf = (uint8_t *)calloc(1, req_len);
            if (buf && pGetSets((PSYSTEM_CPU_SET_INFORMATION)buf, req_len, &req_len, GetCurrentProcess(), 0)) {
                int best_lp = -1;
                int best_eff = -1;
                int best_core_idx = -1;
                int best_is_primary = 0;
                uint8_t seen_core[256] = {0};

                ULONG off = 0;
                while (off + sizeof(SYSTEM_CPU_SET_INFORMATION) <= req_len) {
                    SYSTEM_CPU_SET_INFORMATION *info = (SYSTEM_CPU_SET_INFORMATION *)(buf + off);
                    if (info->Size == 0) break;
                    if (info->Type == CpuSetInformation && info->CpuSet.Group == 0) {
                        int lp = (int)info->CpuSet.LogicalProcessorIndex;
                        int cidx = (int)info->CpuSet.CoreIndex;
                        int eff = (int)info->CpuSet.EfficiencyClass;
                        int parked = (int)info->CpuSet.Parked;
                        int is_prim = (seen_core[cidx & 0xFF] == 0) ? 1 : 0;
                        seen_core[cidx & 0xFF] = 1;

                        if (lp >= 1 && lp < 64 && !parked && (proc_mask & ((DWORD_PTR)1ULL << lp))) {
                            int better = 0;
                            if (eff > best_eff) better = 1;
                            else if (eff == best_eff && cidx > best_core_idx) better = 1;
                            else if (eff == best_eff && cidx == best_core_idx && is_prim && !best_is_primary) better = 1;
                            if (better) {
                                best_lp = lp;
                                best_eff = eff;
                                best_core_idx = cidx;
                                best_is_primary = is_prim;
                            }
                        }
                    }
                    off += info->Size;
                }
                free(buf);
                if (best_lp >= 1) {
                    if (SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1ULL << best_lp) != 0)
                        return best_lp;
                }
            } else {
                free(buf);
            }
        }
    }

    int best_core = -1;
    for (int bit = 63; bit >= 1; bit--) {
        if ((proc_mask & ((DWORD_PTR)1ULL << bit)) != 0) {
            best_core = bit;
            break;
        }
    }
    if (best_core >= 1) {
        if (SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)1ULL << best_core) != 0)
            return best_core;
    }
    return -1;
}

/* Background Housekeeping Thread:
 * Handles ALL SAP announcements, percentile aggregation from the lock-free
 * histogram, and decoder online/reconnect SAP bursts — keeping the 1ms real-time
 * audio TX thread 100% free of formatting, sorting, or SAP syscalls! */
static DWORD WINAPI ctrl_thread_proc(LPVOID arg) {
    Aes67Engine *e = (Aes67Engine *)arg;
    Aes67Shm *shm = e->shm;

    LARGE_INTEGER freq_li;
    QueryPerformanceFrequency(&freq_li);
    int64_t qpc_freq = freq_li.QuadPart;

    int64_t  last_sap_qpc = 0;
    int64_t  last_hb_qpc = 0;
    int64_t  last_wd_qpc = 0;
    int64_t  last_link_qpc = 0;
    int      was_link_up = e->nic.is_up;
    int      sap_burst = 6;
    uint32_t last_gm_gen = 0;
    int      was_locked = 0;
    uint32_t local_hist[JITTER_HIST_BINS];

    while (!InterlockedCompareExchange(&e->stop_flag, 0, 0)) {
        Sleep(100);
        if (InterlockedCompareExchange(&e->stop_flag, 0, 0)) break;

        /* Handle GUI stats reset request */
        if (InterlockedExchange((volatile LONG *)&shm->reset_stats_req, 0) != 0) {
            InterlockedExchange64(&shm->stat_underruns, 0);
            InterlockedExchange64(&shm->stat_overruns, 0);
            InterlockedExchange64(&shm->stat_nan_guarded, 0);
            InterlockedExchange64(&shm->stat_anticlip_hits, 0);
            shm->anticlip_max_gr_db = 0.0f;
            InterlockedExchange64(&shm->hw_fpga_late_pkts, 0);
            InterlockedExchange64(&shm->hw_rx_err_pkts, 0);
            for (int b = 0; b < JITTER_HIST_BINS; b++)
                InterlockedExchange(&e->jitter_hist[b], 0);
            InterlockedExchange(&e->jitter_max_tenths_us, 0);
            shm->tx_jitter_p50_us = 0.0;
            shm->tx_jitter_p99_us = 0.0;
            shm->tx_jitter_p999_us = 0.0;
            shm->tx_jitter_max_us = 0.0;
            shm->hw_fpga_max_lat_us = 0.0;
        }

        Aes67PtpSnapshot ptp_snap;
        aes67_ptp_snapshot(e->ptp, &ptp_snap);
        int64_t now_qpc = qpc_now();

        /* Detect physical NIC link-up (e.g. direct-wired decoder powered ON after PC boot)
         * and immediately refresh IGMP multicast memberships + schedule fast route auto-relock */
        if (last_link_qpc == 0 || ((double)(now_qpc - last_link_qpc) / (double)qpc_freq) >= 1.0) {
            last_link_qpc = now_qpc;
            int link_up = aes67_nic_is_link_up(e->nic.if_index);
            if (link_up && !was_link_up) {
                aes67_ptp_rejoin_multicast(e->ptp);
                aes67_hb_rejoin_multicast(e->s_hb, e->nic.ipv4);
                struct in_addr ifa;
                if (inet_pton(AF_INET, e->nic.ipv4, &ifa) == 1) {
                    if (e->s_tx != INVALID_SOCKET)
                        setsockopt(e->s_tx, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa));
                    if (e->s_sap != INVALID_SOCKET)
                        setsockopt(e->s_sap, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa));
                }
                sap_burst = 8;
                last_wd_qpc = now_qpc - (int64_t)(qpc_freq * 5);
            }
            was_link_up = link_up;
        }

        /* Poll 1Hz decoder FPGA hardware health heartbeat (224.0.0.233:8708) */
        Aes67HwHeartbeat hb;
        if (aes67_hb_poll_socket(e->s_hb, e->nic.ipv4, ptp_snap.gm_ip_str, &hb)) {
            last_hb_qpc = now_qpc;
            shm->hw_hb_online = 1;
            shm->hw_fpga_max_lat_us = hb.fpga_max_lat_us;
            shm->hw_rx_mbps = hb.rx_mbps;
            shm->hw_clock_ppm = hb.clock_ppm;
            memcpy((void *)shm->hw_mac, hb.mac, 6);
            if (hb.fpga_late_delta > 0)
                InterlockedExchangeAdd64(&shm->hw_fpga_late_pkts, (LONG64)hb.fpga_late_delta);
            if (hb.rx_err_delta > 0)
                InterlockedExchangeAdd64(&shm->hw_rx_err_pkts, (LONG64)hb.rx_err_delta);
        } else if (last_hb_qpc != 0 && ((double)(now_qpc - last_hb_qpc) / (double)qpc_freq) > 3.5) {
            shm->hw_hb_online = 0;
        }

        /* Trigger immediate SAP burst & schedule fast watchdog check when decoder comes online */
        if ((ptp_snap.locked && !was_locked) || ptp_snap.gm_generation != last_gm_gen) {
            sap_burst = 5;
            last_wd_qpc = now_qpc - (int64_t)(qpc_freq * 5); /* trigger watchdog check after ~1.2s settle */
        }
        was_locked = ptp_snap.locked;

        double since_sap = (last_sap_qpc == 0) ? 999.0
                         : (double)(now_qpc - last_sap_qpc) / (double)qpc_freq;
        double sap_interval = (sap_burst > 0) ? 1.0 : 5.0;
        if (since_sap >= sap_interval) {
            for (int f = 0; f < e->num_flows; f++) {
                aes67_sap_send((uintptr_t)e->s_sap, e->nic.ipv4, &e->flows[f],
                               ptp_snap.gm_id_str, ptp_snap.domain, 0);
            }
            last_sap_qpc = now_qpc;
            last_gm_gen = ptp_snap.gm_generation;
            if (sap_burst > 0) sap_burst--;
        }

        /* Cold-boot / power-cycle Auto-Relock Watchdog (every ~6s when decoder is online) */
        double since_wd = (last_wd_qpc == 0) ? 999.0
                        : (double)(now_qpc - last_wd_qpc) / (double)qpc_freq;
        if (shm->hw_watchdog_enabled && (ptp_snap.locked || shm->hw_hb_online) && since_wd >= 6.0) {
            last_wd_qpc = now_qpc;
            if (aes67_arc_watchdog_heal(e->nic.ipv4, ptp_snap.gm_ip_str,
                                        e->flows, e->num_flows, e->cfg.channels_per_flow) > 0) {
                shm->hw_watchdog_relocks++;
            }
        }

        /* Aggregate telemetry & percentiles from lock-free histogram */
        shm->ptp_locked = ptp_snap.locked;
        shm->ts_source = ptp_snap.hw_ts_active;
        shm->ptp_offset_us = ptp_snap.offset_us;
        shm->ptp_drift_ppm = ptp_snap.freq_adj * 1e6;
        shm->ptp_path_delay_us = ptp_snap.path_delay_us;
        shm->ptp_sync_count = ptp_snap.sync_count;
        shm->ptp_delay_resp_count = ptp_snap.delay_resp_count;
        snprintf(shm->ptp_gm_id, sizeof(shm->ptp_gm_id), "%s", ptp_snap.gm_id_str);
        snprintf(shm->ptp_gm_ip, sizeof(shm->ptp_gm_ip), "%s", ptp_snap.gm_ip_str);

        shm->tx_packets_sent = InterlockedCompareExchange64(&e->rt_tx_packets, 0, 0);
        shm->ring_fill_frames = (int32_t)InterlockedCompareExchange(&e->rt_ring_fill, 0, 0);

        uint64_t total_samples = 0;
        for (int b = 0; b < JITTER_HIST_BINS; b++) {
            /* Decay sliding window gently every ~2s so percentiles reflect current performance */
            LONG v = InterlockedCompareExchange(&e->jitter_hist[b], 0, 0);
            local_hist[b] = (uint32_t)(v > 0 ? v : 0);
            total_samples += local_hist[b];
        }
        if (total_samples >= 20) {
            uint64_t t50  = (total_samples * 500) / 1000;
            uint64_t t99  = (total_samples * 990) / 1000;
            uint64_t t999 = (total_samples * 999) / 1000;
            uint64_t acc = 0;
            int got50 = 0, got99 = 0, got999 = 0;
            for (int b = 0; b < JITTER_HIST_BINS; b++) {
                acc += local_hist[b];
                if (!got50  && acc >= t50)  { shm->tx_jitter_p50_us  = b * 0.5; got50 = 1; }
                if (!got99  && acc >= t99)  { shm->tx_jitter_p99_us  = b * 0.5; got99 = 1; }
                if (!got999 && acc >= t999) { shm->tx_jitter_p999_us = b * 0.5; got999 = 1; break; }
            }
            /* Halve histogram counts when window > 4000 ticks so P50/P99 stays responsive */
            if (total_samples > 4000) {
                for (int b = 0; b < JITTER_HIST_BINS; b++) {
                    LONG cur = InterlockedCompareExchange(&e->jitter_hist[b], 0, 0);
                    if (cur > 0) InterlockedExchange(&e->jitter_hist[b], cur / 2);
                }
            }
        }
        LONG max_tenths = InterlockedCompareExchange(&e->jitter_max_tenths_us, 0, 0);
        shm->tx_jitter_max_us = (double)max_tenths * 0.1;
    }

    /* Cleanly withdraw SAP announcements on engine stop */
    Aes67PtpSnapshot ptp_snap;
    aes67_ptp_snapshot(e->ptp, &ptp_snap);
    for (int k = 0; k < 3; k++) {
        for (int f = 0; f < e->num_flows; f++) {
            aes67_sap_send((uintptr_t)e->s_sap, e->nic.ipv4, &e->flows[f],
                           ptp_snap.gm_id_str, ptp_snap.domain, 1);
        }
        Sleep(10);
    }
    return 0;
}

/* Pure Hard-Real-Time Audio TX Thread */
static DWORD WINAPI tx_thread_proc(LPVOID arg) {
    Aes67Engine *e = (Aes67Engine *)arg;
    Aes67Shm *shm = e->shm;

    disable_background_throttling(1);
    timeBeginPeriod(1);
    (void)request_subms_timer_resolution(TRUE);

    const int sr = e->cfg.sample_rate;
    const int ptime_us = e->cfg.ptime_us;
    const int pkt_frames = (sr * ptime_us) / 1000000;
    const int num_ch = e->cfg.num_channels;
    const int stride = (num_ch + 3) & ~3; /* Cache-hot 16-byte SIMD row stride (e.g. 12 floats vs 64!) */
    const int ch_per_flow = e->cfg.channels_per_flow;
    const int fade_len = (sr * DECLICK_MS) / 1000;          /* 480 frames @ 48kHz (10 ms) */
    const int underrun_decay_len = (sr * UNDERRUN_DECAY_MS) / 1000; /* 144 frames (3 ms) */
    const int timing_mode = e->cfg.timing_mode;
    const int use_dither = e->cfg.dither_enabled;
    const int64_t tx_offset_ns = (int64_t)e->cfg.tx_offset_us * 1000LL;
    const int pkts_per_sec = 1000000 / ptime_us;

    /* Avoid Windows mmcss.sys 80%-CPU runaway quota penalty (which forcibly demotes 100%-spinning
     * MMCSS threads from Priority 26 down to Priority 2 every 10ms, causing ~1.9ms jitter spikes!):
     * - Ultra-Precision (<=1ms ptime): bypasses BOTH mmcss.sys quota policing AND CPU0 kernel timer
     *   DPC wakeup jitter (GPU VSync DPCs) by running pure QPC pacing on an isolated P-Core at
     *   unthrottled NT THREAD_PRIORITY_TIME_CRITICAL (permanent Priority 15, P99 < 2 us!).
     * - Balanced / Eco: uses 0.5ms NtSetTimerResolution + self-calibrating WaitableTimer (>55% idle),
     *   keeping MMCSS permanently at Hard-RT Priority 26 with ultra-low CPU! */
    const int pure_spin_only = (timing_mode == AES67_TIMING_ULTRA_PRECISION) && (ptime_us <= 1000);
    DWORD task_idx = 0;
    HANDLE avrt = NULL;
    if (!pure_spin_only) {
        avrt = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_idx);
        if (avrt)
            AvSetMmThreadPriority(avrt, AVRT_PRIORITY_CRITICAL);
        else
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    } else {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    }

    int pinned_core = -1;
    if (e->cfg.pin_tx_core) {
        pinned_core = pin_to_isolated_core();
    }
    shm->tx_core_id = pinned_core;

    HANDLE hTimer = CreateWaitableTimerExW(NULL, NULL,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!hTimer)
        hTimer = CreateWaitableTimerW(NULL, TRUE, NULL);

    LARGE_INTEGER freq_li;
    QueryPerformanceFrequency(&freq_li);
    int64_t qpc_freq = freq_li.QuadPart;
    double qpc_to_ns = 1e9 / (double)qpc_freq;

    float   *pcm = (float *)calloc((size_t)pkt_frames * (size_t)stride, sizeof(float));
    float   *la_buf = (float *)calloc((size_t)pkt_frames * (size_t)stride, sizeof(float));
    float   *req_gain = (float *)calloc((size_t)pkt_frames * 2 + 4, sizeof(float));
    uint8_t *rtp_pkt = (uint8_t *)calloc(12 + (size_t)pkt_frames * (size_t)ch_per_flow * 3 + 64, 1);
    if (!pcm || !la_buf || !req_gain || !rtp_pkt) {
        free(pcm); free(la_buf); free(req_gain); free(rtp_pkt);
        if (hTimer) CloseHandle(hTimer);
        if (avrt) AvRevertMmThreadCharacteristics(avrt);
        request_subms_timer_resolution(FALSE);
        timeEndPeriod(1);
        return 1;
    }

    /* Anti-pop state machine */
    float last_sample[AES67VSC_MAX_CHANNELS] = {0};
    float tail_start[AES67VSC_MAX_CHANNELS] = {0};
    int   tail_pos = -1;
    int   tail_cur_len = fade_len;
    int   fade_in_pos = -1;
    int   stop_drain_pos = -1; /* Drains real waveform from ringbuffer on ASIOStop! */
    int   was_playing = 0;
    int   underrun_recovery = 0;

    double tone_phase = 0.0;
    float  tone_env = 0.0f;
    int    active_tone_ch = -1;
    float  pink_b0 = 0, pink_b1 = 0, pink_b2 = 0, pink_b3 = 0, pink_b4 = 0, pink_b5 = 0, pink_b6 = 0;
    uint32_t rng = 0x2468ACE1u ^ (uint32_t)GetTickCount();

    float peak_acc[AES67VSC_MAX_CHANNELS] = {0};
    int   meter_pkts = 0;
    const int meter_window_pkts = (pkts_per_sec / 25) > 0 ? (pkts_per_sec / 25) : 1;

    /* Per-channel -96 dBFS VST3 idle digital silence gate state */
    float gate_gain[AES67VSC_MAX_CHANNELS];
    int   gate_hold_cnt[AES67VSC_MAX_CHANNELS] = {0};
    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) gate_gain[c] = 1.0f;
    const int   gate_hold_frames = (sr * 150) / 1000; /* 150ms below -96 dBFS before closing */
    const float gate_open_step   = 1.0f / (float)((sr / 2000) > 4 ? (sr / 2000) : 4); /* 0.5ms instant smooth open */
    const float gate_close_step  = 1.0f / (float)((sr * 15) / 1000);                  /* 15ms smooth close to 0 */

    /* 32-bit float Studio Digital Preamp per-sample smooth gain state (~12ms zipper-free time constant) */
    float cur_preamp_gain = 0.0f;
    {
        float init_v = shm->master_vol_db;
        float init_m = shm->max_vol_db;
        if (init_v > init_m) init_v = init_m;
        if (shm->master_dim) init_v -= 20.0f;
        if (!shm->master_mute && init_v > -79.9f)
            cur_preamp_gain = powf(10.0f, init_v / 20.0f);
    }
    const float preamp_slew_coeff = 1.0f - expf(-1.0f / ((float)sr * 0.004f)); /* ~12ms 95% settle */

    /* 1.0ms Lookahead Multi-Channel Linked Mastering Anti-Clip Limiter state (-0.10 dBFS true ceiling) */
    const float lim_ceiling     = 0.9885531f; /* -0.10 dBFS */
    const int   lim_hold_frames = (sr * 18) / 1000; /* 18ms bass-safe hold prevents LFE wave distortion */
    const float lim_rel_coeff   = 1.0f - expf(-1.0f / ((float)sr * 0.045f)); /* ~135ms smooth recovery */
    float       lim_gain        = 1.0f;
    int         lim_hold        = 0;
    int         lim_in_event    = 0;
    int         was_anticlip    = shm->anticlip_enabled;

    /* Wait up to 350ms for initial PTPv2 lock */
    for (int i = 0; i < 35 && !InterlockedCompareExchange(&e->stop_flag, 0, 0); i++) {
        Aes67PtpSnapshot snap;
        aes67_ptp_snapshot(e->ptp, &snap);
        if (snap.locked && snap.has_gm) break;
        Sleep(10);
    }

    Aes67PtpSnapshot ptp_snap;
    aes67_ptp_snapshot(e->ptp, &ptp_snap);
    int64_t now_ptp_ns = aes67_ptp_eval_ns(&ptp_snap, qpc_now());
    int64_t cur_samples = aes67_ptp_ns_to_samples(now_ptp_ns, sr);
    int64_t next_sample_idx = ((cur_samples / pkt_frames) + 2) * pkt_frames;

    uint16_t rtp_seq = 0;
    int64_t  frames_since_tick = 0;
    int      was_ptp_locked = ptp_snap.locked;
    int      jitter_warmup_pkts = 60; /* skip initial 60ms cold-start / PTP epoch snap transients */
    int64_t  ultra_spin_guard_ns = 660000LL; /* self-calibrating sub-ms wakeup guard (580..860 us) */
    int64_t  bal_spin_guard_ns   = 450000LL; /* self-calibrating balanced guard (360..680 us) */

    while (!InterlockedCompareExchange(&e->stop_flag, 0, 0)) {
        /* 1. Wait-free PTPv2 clock snapshot */
        aes67_ptp_snapshot(e->ptp, &ptp_snap);
        if (ptp_snap.locked && !was_ptp_locked) {
            /* Decoder just powered ON and locked PTPv2: allow 350ms epoch/PLL handoff settle, then clear transient */
            jitter_warmup_pkts = 350;
        }
        was_ptp_locked = ptp_snap.locked;

        /* 2. Exact PTP packet deadline */
        int64_t target_ptp_ns = samples_to_ptp_ns(next_sample_idx, sr) + tx_offset_ns;
        int64_t now_qpc = qpc_now();
        now_ptp_ns = aes67_ptp_eval_ns(&ptp_snap, now_qpc);
        int64_t wait_ns = target_ptp_ns - now_ptp_ns;

        if (wait_ns < -25000000LL || wait_ns > 50000000LL) {
            cur_samples = aes67_ptp_ns_to_samples(now_ptp_ns, sr);
            next_sample_idx = ((cur_samples / pkt_frames) + 2) * pkt_frames;
            target_ptp_ns = samples_to_ptp_ns(next_sample_idx, sr) + tx_offset_ns;
            wait_ns = target_ptp_ns - now_ptp_ns;
            /* Seamless C1 crossfade on time step! */
            if (was_playing) {
                memcpy(tail_start, last_sample, (size_t)num_ch * sizeof(float));
                tail_cur_len = underrun_decay_len;
                tail_pos = 0;
                fade_in_pos = 0;
            }
        }

        if (timing_mode == AES67_TIMING_ECO) {
            if (wait_ns > 320000LL && hTimer) {
                LARGE_INTEGER due;
                due.QuadPart = -((wait_ns - 150000LL) / 100LL);
                if (due.QuadPart < -100) {
                    SetWaitableTimer(hTimer, &due, 0, NULL, NULL, FALSE);
                    WaitForSingleObject(hTimer, 5);
                }
            }
        } else if (timing_mode == AES67_TIMING_BALANCED) {
            if (wait_ns > bal_spin_guard_ns + 90000LL && hTimer) {
                int64_t req_ns = wait_ns - bal_spin_guard_ns;
                LARGE_INTEGER due;
                due.QuadPart = -(req_ns / 100LL);
                if (due.QuadPart < -100) {
                    int64_t t0_qpc = qpc_now();
                    SetWaitableTimer(hTimer, &due, 0, NULL, NULL, FALSE);
                    WaitForSingleObject(hTimer, 5);
                    int64_t slept_ns = llround((double)(qpc_now() - t0_qpc) * qpc_to_ns);
                    int64_t over_ns = slept_ns - req_ns;
                    if (over_ns > 0 && over_ns + 120000LL > bal_spin_guard_ns) {
                        bal_spin_guard_ns = over_ns + 120000LL;
                        if (bal_spin_guard_ns > 680000LL) bal_spin_guard_ns = 680000LL;
                    } else if (bal_spin_guard_ns > 360000LL) {
                        bal_spin_guard_ns -= 150LL;
                    }
                }
            }
        } else {
            /* Ultra-Precision (<2us P50 / <10us P99, ZERO mmcss.sys Priority-2 demotion!):
             * With 0.5ms kernel timer active, sleep early in high-res WaitableTimer (>55% kernel idle,
             * keeping MMCSS permanently at Hard-RT Priority 26 and saving ~60% CPU!), then QPC-spin final guard. */
            if (!pure_spin_only && hTimer && wait_ns > ultra_spin_guard_ns + 80000LL) {
                int64_t req_ns = wait_ns - ultra_spin_guard_ns;
                LARGE_INTEGER due;
                due.QuadPart = -(req_ns / 100LL);
                if (due.QuadPart < -100) {
                    int64_t t0_qpc = qpc_now();
                    SetWaitableTimer(hTimer, &due, 0, NULL, NULL, FALSE);
                    WaitForSingleObject(hTimer, 4);
                    int64_t slept_ns = llround((double)(qpc_now() - t0_qpc) * qpc_to_ns);
                    int64_t over_ns = slept_ns - req_ns;
                    if (over_ns > 0 && over_ns + 190000LL > ultra_spin_guard_ns) {
                        ultra_spin_guard_ns = over_ns + 190000LL;
                        if (ultra_spin_guard_ns > 860000LL) ultra_spin_guard_ns = 860000LL;
                    } else if (ultra_spin_guard_ns > 600000LL) {
                        ultra_spin_guard_ns -= 100LL;
                    }
                }
            } else if (wait_ns > 1500000LL && hTimer) {
                LARGE_INTEGER due;
                due.QuadPart = -((wait_ns - 800000LL) / 100LL);
                SetWaitableTimer(hTimer, &due, 0, NULL, NULL, FALSE);
                WaitForSingleObject(hTimer, 5);
            }
        }

        while (!InterlockedCompareExchange(&e->stop_flag, 0, 0)) {
            now_qpc = qpc_now();
            now_ptp_ns = aes67_ptp_eval_ns(&ptp_snap, now_qpc);
            if (now_ptp_ns >= target_ptp_ns) break;
            AES67_CPU_PAUSE();
        }
        if (InterlockedCompareExchange(&e->stop_flag, 0, 0)) break;

        /* O(1) lock-free jitter histogram update (after cold-start / PTP handoff warmup) */
        if (jitter_warmup_pkts > 0) {
            jitter_warmup_pkts--;
            if (jitter_warmup_pkts == 0) {
                for (int b = 0; b < JITTER_HIST_BINS; b++)
                    InterlockedExchange(&e->jitter_hist[b], 0);
                InterlockedExchange(&e->jitter_max_tenths_us, 0);
            }
        } else {
            int64_t late_ns = now_ptp_ns - target_ptp_ns;
            if (late_ns < 0) late_ns = 0;
            int bin = (int)(late_ns / 500LL); /* 0.5 us per bin */
            if (bin >= JITTER_HIST_BINS) bin = JITTER_HIST_BINS - 1;
            InterlockedIncrement(&e->jitter_hist[bin]);
            LONG tenths = (LONG)(late_ns / 100LL);
            LONG prev_max = e->jitter_max_tenths_us;
            while (tenths > prev_max) {
                LONG old = InterlockedCompareExchange(&e->jitter_max_tenths_us, tenths, prev_max);
                if (old == prev_max) break;
                prev_max = old;
            }
        }

        /* 3. Lock-free SPSC ringbuffer read + Zero-Pop waveform crossfade/drain */
        int streaming = shm->client_streaming;
        if (streaming) {
            int64_t hb = shm->client_heartbeat_ms;
            int64_t now_ms = (int64_t)GetTickCount64();
            if (hb > 0 && (now_ms - hb) > 1500) {
                shm->client_streaming = 0;
                shm->client_active = 0;
                shm->client_pid = 0;
                shm->client_name[0] = '\0';
                streaming = 0;
            }
        }

        int got_audio = 0;
        int ring_fill = 0;
        int bsz = shm->client_buffer_size;
        if (bsz < 48 || bsz > 2048) bsz = e->cfg.buffer_size;
        int64_t nan_found = 0;

        int64_t wf = InterlockedCompareExchange64(&shm->write_frame, 0, 0);
        MemoryBarrier();
        int64_t rf = InterlockedCompareExchange64(&shm->read_frame, 0, 0);
        int64_t avail = wf - rf;

        if (streaming) {
            stop_drain_pos = -1;

            if (avail > (int64_t)(AES67VSC_RING_FRAMES - 512)) {
                rf = wf - (int64_t)bsz * 2;
                InterlockedExchange64(&shm->read_frame, rf);
                InterlockedIncrement64(&shm->stat_overruns);
                avail = wf - rf;
                /* True crossfade across overrun pointer jump! */
                if (was_playing) {
                    memcpy(tail_start, last_sample, (size_t)num_ch * sizeof(float));
                    tail_cur_len = underrun_decay_len;
                    tail_pos = 0;
                    fade_in_pos = 0;
                }
            }

            int min_needed = underrun_recovery ? bsz : pkt_frames;
            if (avail >= min_needed) {
                underrun_recovery = 0;
                for (int i = 0; i < pkt_frames; i++) {
                    int idx = (int)((rf + i) & AES67VSC_RING_MASK);
                    const float *src = &shm->ring[idx * AES67VSC_MAX_CHANNELS];
                    float *dst_row = &pcm[i * stride];
                    for (int c = 0; c < num_ch; c++) {
                        dst_row[c] = sanitize_ingest_sample(src[c], &nan_found);
                    }
                    for (int c = num_ch; c < stride; c++) dst_row[c] = 0.0f;
                }
                MemoryBarrier();
                InterlockedExchange64(&shm->read_frame, rf + pkt_frames);
                ring_fill = (int)(avail - pkt_frames);
                got_audio = 1;
            } else {
                if (!underrun_recovery) {
                    InterlockedIncrement64(&shm->stat_underruns);
                    underrun_recovery = 1;
                }
                ring_fill = (int)(avail > 0 ? avail : 0);
            }
        } else {
            underrun_recovery = 0;
            /* If we were just playing and client called ASIOStop, drain remaining
             * ringbuffer waveform across a 10ms raised-cosine fade-out so stop is 100% clickless! */
            if (was_playing && stop_drain_pos < 0) {
                stop_drain_pos = 0;
                was_playing = 0;
            }
            if (stop_drain_pos >= 0 && stop_drain_pos < fade_len && avail >= pkt_frames) {
                for (int i = 0; i < pkt_frames; i++) {
                    int idx = (int)((rf + i) & AES67VSC_RING_MASK);
                    const float *src = &shm->ring[idx * AES67VSC_MAX_CHANNELS];
                    float *dst_row = &pcm[i * stride];
                    float g = (stop_drain_pos < fade_len)
                            ? (1.0f - smooth_ramp(stop_drain_pos + 1, fade_len))
                            : 0.0f;
                    if (stop_drain_pos < fade_len) stop_drain_pos++;
                    for (int c = 0; c < num_ch; c++) {
                        dst_row[c] = sanitize_ingest_sample(src[c], &nan_found) * g;
                    }
                    for (int c = num_ch; c < stride; c++) dst_row[c] = 0.0f;
                }
                MemoryBarrier();
                InterlockedExchange64(&shm->read_frame, rf + pkt_frames);
                if (stop_drain_pos >= fade_len) stop_drain_pos = -1;
                got_audio = 2; /* already envelope-shaped */
            } else {
                stop_drain_pos = -1;
            }
        }

        if (nan_found > 0)
            InterlockedExchangeAdd64(&shm->stat_nan_guarded, nan_found);

        /* Apply raised-cosine fade-in / crossfade / underrun tail */
        if (got_audio == 1) {
            if (!was_playing) {
                fade_in_pos = 0;
                was_playing = 1;
            }
            if (fade_in_pos >= 0) {
                for (int i = 0; i < pkt_frames && fade_in_pos < fade_len; i++, fade_in_pos++) {
                    float g = smooth_ramp(fade_in_pos + 1, fade_len);
                    float *row = &pcm[i * stride];
                    for (int c = 0; c < num_ch; c++) row[c] *= g;
                }
                if (fade_in_pos >= fade_len) fade_in_pos = -1;
            }
            if (tail_pos >= 0) {
                for (int i = 0; i < pkt_frames && tail_pos < tail_cur_len; i++, tail_pos++) {
                    float g = 1.0f - smooth_ramp(tail_pos + 1, tail_cur_len);
                    float *row = &pcm[i * stride];
                    for (int c = 0; c < num_ch; c++) row[c] += tail_start[c] * g;
                }
                if (tail_pos >= tail_cur_len) tail_pos = -1;
            }
        } else if (got_audio == 0) {
            memset(pcm, 0, (size_t)pkt_frames * (size_t)stride * sizeof(float));
            if (was_playing) {
                memcpy(tail_start, last_sample, (size_t)num_ch * sizeof(float));
                tail_cur_len = underrun_decay_len;
                tail_pos = 0;
                was_playing = 0;
            }
            if (tail_pos >= 0) {
                for (int i = 0; i < pkt_frames && tail_pos < tail_cur_len; i++, tail_pos++) {
                    float g = 1.0f - smooth_ramp(tail_pos + 1, tail_cur_len);
                    float *row = &pcm[i * stride];
                    for (int c = 0; c < num_ch; c++) row[c] = tail_start[c] * g;
                }
                if (tail_pos >= tail_cur_len) tail_pos = -1;
            }
        }

        memcpy(last_sample, &pcm[(pkt_frames - 1) * stride],
               (size_t)num_ch * sizeof(float));

        /* 3.8. 32-bit Float Studio Digital Preamp + Pure Power-Amp Safety Ceiling (before 24-bit TPDF dither!) */
        {
            float v_db = shm->master_vol_db;
            float m_db = shm->max_vol_db;
            if (!isfinite(m_db) || m_db > 0.0f) m_db = 0.0f;
            if (m_db < -36.0f) m_db = -36.0f;
            if (!isfinite(v_db) || v_db < -80.0f) v_db = -80.0f;
            if (v_db > m_db) v_db = m_db; /* Hard power-amp safety ceiling enforcement! */
            if (shm->master_dim) v_db -= 20.0f;

            float target_gain = 0.0f;
            if (!shm->master_mute && v_db > -79.9f) {
                target_gain = (v_db >= -0.005f) ? 1.0f : powf(10.0f, v_db / 20.0f);
            }

            if (fabsf(target_gain - cur_preamp_gain) > 1e-6f) {
                for (int i = 0; i < pkt_frames; i++) {
                    cur_preamp_gain += (target_gain - cur_preamp_gain) * preamp_slew_coeff;
                    float g = cur_preamp_gain;
                    float *row = &pcm[i * stride];
                    for (int c = 0; c < num_ch; c++) row[c] *= g;
                }
            } else {
                cur_preamp_gain = target_gain;
                if (cur_preamp_gain <= 1e-7f) {
                    memset(pcm, 0, (size_t)pkt_frames * (size_t)stride * sizeof(float));
                } else if (cur_preamp_gain < 0.9999f) {
                    float g = cur_preamp_gain;
                    const int total_f = pkt_frames * stride;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                    __m128 vg = _mm_set1_ps(g);
                    for (int k = 0; k < total_f; k += 4) {
                        _mm_storeu_ps(&pcm[k], _mm_mul_ps(_mm_loadu_ps(&pcm[k]), vg));
                    }
#else
                    for (int k = 0; k < total_f; k++) pcm[k] *= g;
#endif
                }
            }
        }

        /* 3.9. 1.0 ms Lookahead Multi-Channel Linked Mastering Anti-Clip Limiter:
         * 100% bit-transparent (gain == 1.0f) below -0.10 dBFS; when VST3/Dirac/mpv hot Float32 peaks
         * exceed -0.10 dBFS (up to +30 dBFS!), pre-ramps all channels together over 1.0ms so spatial
         * imaging never shifts and zero flat-top clipping or click distortion ever reaches the DAC! */
        if (shm->anticlip_enabled) {
            if (!was_anticlip) {
                memset(la_buf, 0, (size_t)pkt_frames * (size_t)stride * sizeof(float));
                lim_gain = 1.0f;
                lim_hold = 0;
                lim_in_event = 0;
                was_anticlip = 1;
            }

            float min_req = 1.0f;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
            const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
#endif
            for (int i = 0; i < pkt_frames; i++) {
                const float *r0 = &la_buf[i * stride];
                const float *r1 = &pcm[i * stride];
                float pk0 = 0.0f, pk1 = 0.0f;
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                __m128 vpk0 = _mm_setzero_ps();
                __m128 vpk1 = _mm_setzero_ps();
                for (int c = 0; c < stride; c += 4) {
                    vpk0 = _mm_max_ps(vpk0, _mm_and_ps(_mm_loadu_ps(&r0[c]), abs_mask));
                    vpk1 = _mm_max_ps(vpk1, _mm_and_ps(_mm_loadu_ps(&r1[c]), abs_mask));
                }
                vpk0 = _mm_max_ps(vpk0, _mm_shuffle_ps(vpk0, vpk0, _MM_SHUFFLE(2, 3, 0, 1)));
                vpk0 = _mm_max_ps(vpk0, _mm_shuffle_ps(vpk0, vpk0, _MM_SHUFFLE(1, 0, 3, 2)));
                pk0 = _mm_cvtss_f32(vpk0);
                vpk1 = _mm_max_ps(vpk1, _mm_shuffle_ps(vpk1, vpk1, _MM_SHUFFLE(2, 3, 0, 1)));
                vpk1 = _mm_max_ps(vpk1, _mm_shuffle_ps(vpk1, vpk1, _MM_SHUFFLE(1, 0, 3, 2)));
                pk1 = _mm_cvtss_f32(vpk1);
#else
                for (int c = 0; c < num_ch; c++) {
                    float a0 = fabsf(r0[c]);
                    if (a0 > pk0) pk0 = a0;
                    float a1 = fabsf(r1[c]);
                    if (a1 > pk1) pk1 = a1;
                }
#endif
                float rg0 = (pk0 > lim_ceiling) ? (lim_ceiling / pk0) : 1.0f;
                req_gain[i] = rg0;
                if (rg0 < min_req) min_req = rg0;

                float rg1 = (pk1 > lim_ceiling) ? (lim_ceiling / pk1) : 1.0f;
                req_gain[pkt_frames + i] = rg1;
                if (rg1 < min_req) min_req = rg1;
            }

            if (min_req >= 1.0f && lim_gain >= 0.999999f) {
                /* Zero-cost O(1) pointer swap: 100% bit-exact pass-through! */
                float *tmp_ptr = la_buf;
                la_buf = pcm;
                pcm = tmp_ptr;
                lim_gain = 1.0f;
                lim_in_event = 0;
                shm->anticlip_cur_gr_db = 0.0f;
            } else {
                float min_g_pkt = 1.0f;
                for (int i = 0; i < pkt_frames; i++) {
                    if (req_gain[i] < lim_gain) lim_gain = req_gain[i];

                    float steepest_drop = 0.0f;
                    for (int j = 1; j <= pkt_frames; j++) {
                        float future_rg = req_gain[i + j];
                        if (future_rg < lim_gain) {
                            float slope = (future_rg - lim_gain) / (float)j;
                            if (slope < steepest_drop) steepest_drop = slope;
                        }
                    }

                    if (steepest_drop < 0.0f) {
                        lim_gain += steepest_drop;
                        if (lim_gain < req_gain[i]) lim_gain = req_gain[i];
                        lim_hold = lim_hold_frames;
                        if (!lim_in_event) {
                            lim_in_event = 1;
                            InterlockedIncrement64(&shm->stat_anticlip_hits);
                        }
                    } else if (req_gain[i] < 1.0f) {
                        lim_hold = lim_hold_frames;
                        if (!lim_in_event) {
                            lim_in_event = 1;
                            InterlockedIncrement64(&shm->stat_anticlip_hits);
                        }
                    } else if (lim_hold > 0) {
                        lim_hold--;
                    } else {
                        lim_gain += (1.0f - lim_gain) * lim_rel_coeff;
                        if (lim_gain >= 0.999999f) {
                            lim_gain = 1.0f;
                            lim_in_event = 0;
                        } else if (lim_gain > 0.995f) {
                            lim_in_event = 0;
                        }
                    }

                    if (lim_gain < min_g_pkt) min_g_pkt = lim_gain;
                    float *out_row = &la_buf[i * stride];
                    for (int c = 0; c < num_ch; c++) out_row[c] *= lim_gain;
                }

                float *tmp_ptr = la_buf;
                la_buf = pcm;
                pcm = tmp_ptr;

                float gr_db = (min_g_pkt < 0.9995f) ? (20.0f * log10f(min_g_pkt > 1e-4f ? min_g_pkt : 1e-4f)) : 0.0f;
                shm->anticlip_cur_gr_db = gr_db;
                if (gr_db < shm->anticlip_max_gr_db)
                    shm->anticlip_max_gr_db = gr_db;
            }
        } else {
            was_anticlip = 0;
            lim_gain = 1.0f;
            lim_hold = 0;
            lim_in_event = 0;
            shm->anticlip_cur_gr_db = 0.0f;
            int64_t dummy_nan = 0;
            for (int i = 0; i < pkt_frames; i++) {
                float *row = &pcm[i * stride];
                for (int c = 0; c < num_ch; c++) row[c] = sanitize_sample(row[c], &dummy_nan);
            }
        }

        /* 4. Mix optional safe speaker test signal (hard-clamped <= -20 dBFS, 15ms cosine envelope, muted on Master Mute) */
        int req_tone_ch = shm->master_mute ? -1 : shm->test_tone_channel;
        if (req_tone_ch >= num_ch) req_tone_ch = -1;
        if (req_tone_ch != active_tone_ch && tone_env <= 0.0005f) {
            active_tone_ch = req_tone_ch;
            tone_phase = 0.0;
        }
        if (active_tone_ch >= 0) {
            float gain_db = shm->test_tone_gain_db;
            if (!isfinite(gain_db) || gain_db > -20.0f) gain_db = -20.0f;
            if (gain_db < -80.0f) gain_db = -80.0f;
            float amp = powf(10.0f, gain_db / 20.0f);
            int mode = shm->test_tone_mode;
            double fhz = (mode == AES67_TONE_SINE_1000) ? 1000.0 : 440.0;
            double dphi = 2.0 * PI_D * fhz / (double)sr;
            float target_env = (req_tone_ch == active_tone_ch) ? 1.0f : 0.0f;
            float env_step = 1.0f / (float)((sr * 18) / 1000); /* 18ms smooth ramp */

            for (int i = 0; i < pkt_frames; i++) {
                if (tone_env < target_env) {
                    tone_env += env_step;
                    if (tone_env > target_env) tone_env = target_env;
                } else if (tone_env > target_env) {
                    tone_env -= env_step;
                    if (tone_env < target_env) tone_env = target_env;
                }
                float sig = 0.0f;
                if (mode == AES67_TONE_PINK) {
                    float white = ((float)(xorshift32(&rng) >> 8) * (2.0f / 16777216.0f)) - 1.0f;
                    pink_b0 = 0.99886f * pink_b0 + white * 0.0555179f;
                    pink_b1 = 0.99332f * pink_b1 + white * 0.0750759f;
                    pink_b2 = 0.96900f * pink_b2 + white * 0.1538520f;
                    pink_b3 = 0.86650f * pink_b3 + white * 0.3104856f;
                    pink_b4 = 0.55000f * pink_b4 + white * 0.5329522f;
                    pink_b5 = -0.7616f * pink_b5 - white * 0.0168980f;
                    sig = (pink_b0 + pink_b1 + pink_b2 + pink_b3 + pink_b4 + pink_b5 + pink_b6 + white * 0.5362f) * 0.11f;
                    pink_b6 = white * 0.115926f;
                } else {
                    sig = (float)sin(tone_phase);
                    tone_phase += dphi;
                    if (tone_phase >= 2.0 * PI_D) tone_phase -= 2.0 * PI_D;
                }
                float smooth_g = 0.5f - 0.5f * cosf((float)PI_D * tone_env);
                float *cell = &pcm[i * stride + active_tone_ch];
                int64_t dummy = 0;
                *cell = sanitize_sample(*cell + sig * amp * smooth_g, &dummy);
            }
            if (target_env == 0.0f && tone_env <= 0.0005f) {
                tone_env = 0.0f;
                active_tone_ch = req_tone_ch;
            }
        }

        /* 4.5. Optional -96 dBFS Ultra-Low Digital Silence Gate (kills idle VST3 filter/dither hiss) */
        if (shm->silence_gate_enabled && active_tone_ch < 0) {
            for (int i = 0; i < pkt_frames; i++) {
                float *row = &pcm[i * stride];
                for (int c = 0; c < num_ch; c++) {
                    float av = fabsf(row[c]);
                    if (av >= 2.0e-5f) { /* > -94 dBFS: open gate immediately */
                        gate_hold_cnt[c] = 0;
                        if (gate_gain[c] < 1.0f) {
                            gate_gain[c] += gate_open_step;
                            if (gate_gain[c] > 1.0f) gate_gain[c] = 1.0f;
                        }
                    } else if (av < 1.585e-5f) { /* < -96 dBFS */
                        if (gate_hold_cnt[c] < gate_hold_frames) {
                            gate_hold_cnt[c]++;
                        } else if (gate_gain[c] > 0.0f) {
                            gate_gain[c] -= gate_close_step;
                            if (gate_gain[c] < 0.0f) gate_gain[c] = 0.0f;
                        }
                    }
                    row[c] *= gate_gain[c];
                }
            }
        } else {
            for (int c = 0; c < num_ch; c++) {
                gate_gain[c] = 1.0f;
                gate_hold_cnt[c] = 0;
            }
        }

        /* 5. Update per-channel peak meters (25 Hz, SSE2 4-wide vectorized) */
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        {
            const __m128 m_abs = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
            for (int i = 0; i < pkt_frames; i++) {
                const float *row = &pcm[i * stride];
                for (int c = 0; c < stride; c += 4) {
                    __m128 vp = _mm_loadu_ps(&peak_acc[c]);
                    __m128 vr = _mm_and_ps(_mm_loadu_ps(&row[c]), m_abs);
                    _mm_storeu_ps(&peak_acc[c], _mm_max_ps(vp, vr));
                }
            }
        }
#else
        for (int i = 0; i < pkt_frames; i++) {
            const float *row = &pcm[i * stride];
            for (int c = 0; c < num_ch; c++) {
                float a = fabsf(row[c]);
                if (a > peak_acc[c]) peak_acc[c] = a;
            }
        }
#endif
        meter_pkts++;
        if (meter_pkts >= meter_window_pkts) {
            int gated_cnt = 0;
            for (int c = 0; c < num_ch; c++) {
                float db = (peak_acc[c] > 1e-6f) ? (20.0f * log10f(peak_acc[c])) : -120.0f;
                if (db > 0.0f) db = 0.0f;
                shm->peak_db[c] = db;
                peak_acc[c] = 0.0f;
                if (shm->silence_gate_enabled && gate_gain[c] <= 0.001f) gated_cnt++;
            }
            for (int c = num_ch; c < AES67VSC_MAX_CHANNELS; c++) {
                shm->peak_db[c] = -120.0f;
                peak_acc[c] = 0.0f;
            }
            shm->gate_active_channels = gated_cnt;
            meter_pkts = 0;
        }

        /* 6. Fast SSE2 L24 Big-Endian RTP packetization & transmission */
        uint32_t rtp_ts = (uint32_t)((uint64_t)next_sample_idx & 0xFFFFFFFFULL);
        for (int f = 0; f < e->num_flows; f++) {
            int f_ch = e->flows[f].channels;
            int base_ch = f * ch_per_flow;

            rtp_pkt[0] = 0x80;
            rtp_pkt[1] = 97;
            wr16be(rtp_pkt + 2, rtp_seq);
            wr32be(rtp_pkt + 4, rtp_ts);
            wr32be(rtp_pkt + 8, e->flow_ssrcs[f]);

            uint8_t *dst = rtp_pkt + 12;
            if (use_dither) {
                for (int i = 0; i < pkt_frames; i++) {
                    const float *row = &pcm[i * stride];
                    for (int k = 0; k < f_ch; k++) {
                        int ch_idx = base_ch + k;
                        float v = (ch_idx < num_ch) ? row[ch_idx] : 0.0f;
                        if (v == 0.0f) {
                            dst[0] = 0; dst[1] = 0; dst[2] = 0;
                        } else {
                            int32_t s24 = fast_round_s24(v * 8388606.0f + tpdf_lsb(&rng));
                            dst[0] = (uint8_t)((s24 >> 16) & 0xFF);
                            dst[1] = (uint8_t)((s24 >> 8)  & 0xFF);
                            dst[2] = (uint8_t)(s24 & 0xFF);
                        }
                        dst += 3;
                    }
                }
            } else {
                for (int i = 0; i < pkt_frames; i++) {
                    const float *row = &pcm[i * stride];
                    for (int k = 0; k < f_ch; k++) {
                        int ch_idx = base_ch + k;
                        float v = (ch_idx < num_ch) ? row[ch_idx] : 0.0f;
                        if (v == 0.0f) {
                            dst[0] = 0; dst[1] = 0; dst[2] = 0;
                        } else {
                            int32_t s24 = fast_round_s24(v * 8388606.0f);
                            dst[0] = (uint8_t)((s24 >> 16) & 0xFF);
                            dst[1] = (uint8_t)((s24 >> 8)  & 0xFF);
                            dst[2] = (uint8_t)(s24 & 0xFF);
                        }
                        dst += 3;
                    }
                }
            }

            int pkt_len = 12 + pkt_frames * f_ch * 3;
            sendto(e->s_tx, (const char *)rtp_pkt, pkt_len, 0,
                   (struct sockaddr *)&e->flow_dsts[f], sizeof(e->flow_dsts[f]));
        }

        InterlockedExchangeAdd64(&e->rt_tx_packets, e->num_flows);
        InterlockedExchange(&e->rt_ring_fill, (LONG)ring_fill);
        rtp_seq++;
        next_sample_idx += pkt_frames;

        /* 7. Drive ASIO callback strictly at PTPv2 hardware crystal clock rate */
        if (streaming) {
            frames_since_tick += pkt_frames;
            if (frames_since_tick >= bsz) {
                frames_since_tick -= bsz;
                InterlockedExchangeAdd64(&shm->sample_position, bsz);
                InterlockedExchange64(&shm->last_tick_qpc_ns, llround((double)now_qpc * qpc_to_ns));
                InterlockedIncrement64(&shm->tick_seq);
                if (e->hTickEvent) SetEvent(e->hTickEvent);
            }
        } else {
            frames_since_tick = 0;
        }
    }

    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) shm->peak_db[c] = -120.0f;
    free(pcm);
    free(la_buf);
    free(req_gain);
    free(rtp_pkt);
    if (hTimer) CloseHandle(hTimer);
    if (avrt) AvRevertMmThreadCharacteristics(avrt);
    request_subms_timer_resolution(FALSE);
    timeEndPeriod(1);
    return 0;
}

Aes67Engine *aes67_engine_create(void) {
    Aes67Engine *e = (Aes67Engine *)calloc(1, sizeof(Aes67Engine));
    if (!e) return NULL;
    e->s_tx = INVALID_SOCKET;
    e->s_sap = INVALID_SOCKET;

    /* Allow seamless shared-memory & tick-event IPC even if one side (DAW/Studio) runs elevated as Admin */
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    SECURITY_ATTRIBUTES *psa = NULL;
    if (InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
        SetSecurityDescriptorDacl(&sd, TRUE, NULL, FALSE)) {
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = &sd;
        sa.bInheritHandle = FALSE;
        psa = &sa;
    }

    e->hShm = CreateFileMappingW(INVALID_HANDLE_VALUE, psa, PAGE_READWRITE,
                                 0, (DWORD)sizeof(Aes67Shm), AES67VSC_SHM_NAME);
    DWORD map_err = GetLastError();
    if (!e->hShm) {
        free(e);
        return NULL;
    }
    e->shm = (Aes67Shm *)MapViewOfFile(e->hShm, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Aes67Shm));
    if (!e->shm) {
        CloseHandle(e->hShm);
        free(e);
        return NULL;
    }

    /* Seamless Hot-Restart Preservation:
     * If an ASIO client (e.g. VisionMPV watching a movie) is ALREADY connected & streaming
     * into this shared memory mapping, preserve its live SPSC ringbuffer & heartbeat state
     * so restarting/upgrading Studio resumes audio automatically with zero player freeze! */
    int preserve_live_client = 0;
    int32_t sv_pid = 0, sv_act = 0, sv_str = 0, sv_ch = 0, sv_bsz = 0;
    int64_t sv_wf = 0, sv_rf = 0, sv_tseq = 0, sv_spos = 0, sv_tns = 0;
    char    sv_cname[64] = {0};

    if (map_err == ERROR_ALREADY_EXISTS &&
        e->shm->magic == AES67VSC_SHM_MAGIC &&
        e->shm->version == AES67VSC_SHM_VERSION &&
        e->shm->client_active &&
        ((int64_t)GetTickCount64() - e->shm->client_heartbeat_ms) < 5000) {
        preserve_live_client = 1;
        sv_pid  = e->shm->client_pid;
        sv_act  = e->shm->client_active;
        sv_str  = e->shm->client_streaming;
        sv_ch   = e->shm->client_channels;
        sv_bsz  = e->shm->client_buffer_size;
        sv_wf   = e->shm->write_frame;
        sv_rf   = e->shm->read_frame;
        sv_tseq = e->shm->tick_seq;
        sv_spos = e->shm->sample_position;
        sv_tns  = e->shm->last_tick_qpc_ns;
        memcpy(sv_cname, (const void *)e->shm->client_name, sizeof(sv_cname));
    }

    if (preserve_live_client) {
        memset(e->shm, 0, offsetof(Aes67Shm, ring));
    } else {
        memset(e->shm, 0, sizeof(Aes67Shm));
    }
    e->shm->magic = AES67VSC_SHM_MAGIC;
    e->shm->version = AES67VSC_SHM_VERSION;
    e->shm->engine_pid = (int32_t)GetCurrentProcessId();
    e->shm->test_tone_channel = -1;
    e->shm->test_tone_mode = AES67_TONE_SINE_440;
    e->shm->test_tone_gain_db = -42.0f;
    e->shm->master_vol_db = 0.0f;
    e->shm->max_vol_db = 0.0f;
    e->shm->master_mute = 0;
    e->shm->master_dim = 0;
    e->shm->anticlip_enabled = 1;
    e->shm->anticlip_cur_gr_db = 0.0f;
    e->shm->anticlip_max_gr_db = 0.0f;
    e->shm->stat_anticlip_hits = 0;
    e->shm->tx_core_id = -1;
    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++)
        e->shm->peak_db[c] = -120.0f;

    if (preserve_live_client) {
        e->shm->client_pid          = sv_pid;
        e->shm->client_active       = sv_act;
        e->shm->client_streaming    = sv_str;
        e->shm->client_channels     = sv_ch;
        e->shm->client_buffer_size  = sv_bsz;
        e->shm->client_heartbeat_ms = (int64_t)GetTickCount64();
        e->shm->write_frame         = sv_wf;
        e->shm->read_frame          = sv_rf;
        e->shm->tick_seq            = sv_tseq;
        e->shm->sample_position     = sv_spos;
        e->shm->last_tick_qpc_ns    = sv_tns;
        memcpy(e->shm->client_name, sv_cname, sizeof(sv_cname));
    }

    e->hTickEvent = CreateEventW(psa, FALSE, FALSE, AES67VSC_TICK_EVENT_NAME);
    return e;
}

void aes67_engine_destroy(Aes67Engine *e) {
    if (!e) return;
    aes67_engine_stop(e);
    if (e->shm) {
        e->shm->engine_running = 0;
        e->shm->engine_pid = 0;
        UnmapViewOfFile(e->shm);
    }
    if (e->hShm) CloseHandle(e->hShm);
    if (e->hTickEvent) CloseHandle(e->hTickEvent);
    free(e);
}

int aes67_engine_start(Aes67Engine *e, const Aes67Config *cfg) {
    if (!e || !cfg) return -1;
    aes67_engine_stop(e);

    e->cfg = *cfg;
    aes67_config_sanitize(&e->cfg);

    e->shm->test_tone_channel = -1;

    if (aes67_resolve_nic(&e->cfg, &e->nic) != 0) {
        snprintf(e->shm->last_error, sizeof(e->shm->last_error),
                 "No active IPv4 Ethernet adapter found");
        return -1;
    }

    int ch_pf = e->cfg.channels_per_flow;
    e->num_flows = (e->cfg.num_channels + ch_pf - 1) / ch_pf;
    if (e->num_flows > AES67VSC_MAX_FLOWS) e->num_flows = AES67VSC_MAX_FLOWS;

    int pkt_frames = (e->cfg.sample_rate * e->cfg.ptime_us) / 1000000;
    double total_wire_bytes_per_tick = 0.0;

    for (int f = 0; f < e->num_flows; f++) {
        int start_ch = f * ch_pf + 1;
        int remain = e->cfg.num_channels - f * ch_pf;
        int f_ch = (remain < ch_pf) ? remain : ch_pf;
        int end_ch = start_ch + f_ch - 1;

        Aes67SapFlow *fl = &e->flows[f];
        memset(fl, 0, sizeof(*fl));
        snprintf(fl->stream_name, sizeof(fl->stream_name), "%s-Ch%d-%d",
                 e->cfg.stream_name, start_ch, end_ch);
        aes67_flow_mcast_ip(e->cfg.mcast_base, f, fl->mcast_ip, (int)sizeof(fl->mcast_ip));
        fl->rtp_port = (uint16_t)e->cfg.rtp_port;
        fl->sample_rate = e->cfg.sample_rate;
        fl->channels = f_ch;
        fl->ptime_us = e->cfg.ptime_us;

        char key[128];
        snprintf(key, sizeof(key), "%s|%s|%u|%d|%d",
                 fl->stream_name, fl->mcast_ip, (unsigned)fl->rtp_port, f, fl->channels);
        uint32_t h = aes67_fnv1a(key);
        fl->msg_id_hash = (uint16_t)((h & 0xFFFFu) ? (h & 0xFFFFu) : 0x5601u);
        fl->session_id = (h & 0x7FFFFFFFu) | 0x10000000u;
        e->flow_ssrcs[f] = h ^ (0x564D5000u + (uint32_t)f);

        memset(&e->flow_dsts[f], 0, sizeof(e->flow_dsts[f]));
        e->flow_dsts[f].sin_family = AF_INET;
        e->flow_dsts[f].sin_port = htons(fl->rtp_port);
        inet_pton(AF_INET, fl->mcast_ip, &e->flow_dsts[f].sin_addr);

        snprintf(e->shm->stream_names[f], sizeof(e->shm->stream_names[f]), "%s", fl->stream_name);
        snprintf(e->shm->flow_ips[f], sizeof(e->shm->flow_ips[f]), "%s", fl->mcast_ip);

        total_wire_bytes_per_tick += (double)(18 + 20 + 8 + 12 + pkt_frames * f_ch * 3);
    }

    e->s_tx  = make_tx_socket(e->nic.ipv4, 32, e->cfg.dscp, 0);
    e->s_sap = make_tx_socket(e->nic.ipv4, 32, 0, 1);
    e->s_hb  = aes67_hb_open_socket(e->nic.ipv4);
    if (e->s_tx == INVALID_SOCKET || e->s_sap == INVALID_SOCKET) {
        if (e->s_tx != INVALID_SOCKET) { closesocket(e->s_tx); e->s_tx = INVALID_SOCKET; }
        if (e->s_sap != INVALID_SOCKET) { closesocket(e->s_sap); e->s_sap = INVALID_SOCKET; }
        snprintf(e->shm->last_error, sizeof(e->shm->last_error),
                 "Failed to create UDP multicast TX socket on %s", e->nic.ipv4);
        return -1;
    }

    e->ptp = aes67_ptp_create(e->nic.ipv4, e->nic.mac, e->cfg.ptp_domain);
    if (!e->ptp) {
        closesocket(e->s_tx);  e->s_tx = INVALID_SOCKET;
        closesocket(e->s_sap); e->s_sap = INVALID_SOCKET;
        snprintf(e->shm->last_error, sizeof(e->shm->last_error),
                 "Failed to bind PTPv2 UDP 319/320 on %s (check firewall or DVS)", e->nic.ipv4);
        return -1;
    }

    for (int b = 0; b < JITTER_HIST_BINS; b++) e->jitter_hist[b] = 0;
    e->jitter_max_tenths_us = 0;
    e->rt_tx_packets = 0;
    e->rt_ring_fill = 0;

    e->shm->sample_rate = e->cfg.sample_rate;
    e->shm->num_channels = e->cfg.num_channels;
    e->shm->channels_per_flow = e->cfg.channels_per_flow;
    e->shm->ptime_us = e->cfg.ptime_us;
    e->shm->preferred_buf_size = e->cfg.buffer_size;
    e->shm->rx_latency_us = e->cfg.rx_latency_us;
    e->shm->ptp_domain = e->cfg.ptp_domain;
    e->shm->rtp_port = e->cfg.rtp_port;
    e->shm->dscp = e->cfg.dscp;
    e->shm->timing_mode = e->cfg.timing_mode;
    e->shm->asio_sample_fmt = e->cfg.asio_sample_fmt;
    e->shm->dither_enabled = e->cfg.dither_enabled;
    e->shm->silence_gate_enabled = e->cfg.silence_gate_enabled;
    e->shm->hw_watchdog_enabled = e->cfg.hw_watchdog_enabled;
    e->shm->pin_tx_core = e->cfg.pin_tx_core;
    e->shm->tx_offset_us = e->cfg.tx_offset_us;
    e->shm->master_vol_db = e->cfg.master_vol_db;
    e->shm->max_vol_db = e->cfg.max_vol_db;
    e->shm->master_mute = e->cfg.master_mute;
    e->shm->anticlip_enabled = e->cfg.anticlip_enabled;
    e->shm->anticlip_cur_gr_db = 0.0f;
    e->shm->anticlip_max_gr_db = 0.0f;
    e->shm->stat_anticlip_hits = 0;
    e->shm->num_flows = e->num_flows;
    e->shm->packet_payload_bytes = 12 + pkt_frames * e->flows[0].channels * 3;
    e->shm->wire_bitrate_mbps = (total_wire_bytes_per_tick * 8.0 * (1000000.0 / (double)e->cfg.ptime_us)) / 1e6;
    e->shm->stat_underruns = 0;
    e->shm->stat_overruns = 0;
    e->shm->stat_nan_guarded = 0;
    e->shm->tx_packets_sent = 0;
    e->shm->tx_jitter_p50_us = 0.0;
    e->shm->tx_jitter_p99_us = 0.0;
    e->shm->tx_jitter_p999_us = 0.0;
    e->shm->tx_jitter_max_us = 0.0;
    e->shm->last_error[0] = '\0';
    snprintf(e->shm->nic_name, sizeof(e->shm->nic_name), "%s", e->nic.friendly_name);
    snprintf(e->shm->nic_ip, sizeof(e->shm->nic_ip), "%s", e->nic.ipv4);

    InterlockedExchange(&e->stop_flag, 0);
    e->ctrl_thread = CreateThread(NULL, 0, ctrl_thread_proc, e, 0, NULL);
    e->tx_thread   = CreateThread(NULL, 0, tx_thread_proc, e, 0, NULL);
    if (!e->tx_thread || !e->ctrl_thread) {
        InterlockedExchange(&e->stop_flag, 1);
        if (e->tx_thread)   { WaitForSingleObject(e->tx_thread, 1000); CloseHandle(e->tx_thread); e->tx_thread = NULL; }
        if (e->ctrl_thread) { WaitForSingleObject(e->ctrl_thread, 1000); CloseHandle(e->ctrl_thread); e->ctrl_thread = NULL; }
        aes67_ptp_destroy(e->ptp); e->ptp = NULL;
        closesocket(e->s_tx);  e->s_tx = INVALID_SOCKET;
        closesocket(e->s_sap); e->s_sap = INVALID_SOCKET;
        return -1;
    }

    e->running = 1;
    e->shm->engine_running = 1;
    return 0;
}

void aes67_engine_stop(Aes67Engine *e) {
    if (!e) return;
    if (e->shm) e->shm->engine_running = 0;
    InterlockedExchange(&e->stop_flag, 1);
    if (e->tx_thread) {
        WaitForSingleObject(e->tx_thread, 2000);
        CloseHandle(e->tx_thread);
        e->tx_thread = NULL;
    }
    if (e->ctrl_thread) {
        WaitForSingleObject(e->ctrl_thread, 2000);
        CloseHandle(e->ctrl_thread);
        e->ctrl_thread = NULL;
    }
    if (e->ptp) {
        aes67_ptp_destroy(e->ptp);
        e->ptp = NULL;
    }
    if (e->s_tx != INVALID_SOCKET) {
        closesocket(e->s_tx);
        e->s_tx = INVALID_SOCKET;
    }
    if (e->s_sap != INVALID_SOCKET) {
        closesocket(e->s_sap);
        e->s_sap = INVALID_SOCKET;
    }
    if (e->s_hb != 0 && e->s_hb != (uintptr_t)INVALID_SOCKET) {
        aes67_hb_close_socket(e->s_hb);
        e->s_hb = 0;
    }
    e->running = 0;
}

int aes67_engine_is_running(const Aes67Engine *e) {
    return (e && e->running) ? 1 : 0;
}

Aes67Shm *aes67_engine_shm(Aes67Engine *e) {
    return e ? e->shm : NULL;
}

void aes67_engine_set_test_tone(Aes67Engine *e, int channel, int mode, float gain_db) {
    if (!e || !e->shm) return;
    if (gain_db > -20.0f) gain_db = -20.0f;
    if (gain_db < -80.0f) gain_db = -80.0f;
    e->shm->test_tone_mode = mode;
    e->shm->test_tone_gain_db = gain_db;
    e->shm->test_tone_channel = channel;
}

void aes67_engine_set_preamp(Aes67Engine *e, float vol_db, float max_db, int mute, int dim) {
    if (!e || !e->shm) return;
    if (!isfinite(max_db) || max_db > 0.0f) max_db = 0.0f;
    if (max_db < -36.0f) max_db = -36.0f;
    if (!isfinite(vol_db) || vol_db < -80.0f) vol_db = -80.0f;
    if (vol_db > max_db) vol_db = max_db;
    e->shm->max_vol_db = max_db;
    e->shm->master_vol_db = vol_db;
    e->shm->master_mute = mute ? 1 : 0;
    e->shm->master_dim = dim ? 1 : 0;
}

void aes67_engine_reset_stats(Aes67Engine *e) {
    if (!e || !e->shm) return;
    InterlockedExchange((volatile LONG *)&e->shm->reset_stats_req, 1);
}

void aes67_engine_get_decoder_ip(Aes67Engine *e, char *out, int out_sz) {
    if (!out || out_sz <= 0) return;
    out[0] = '\0';
    if (!e || !e->ptp) return;
    Aes67PtpSnapshot snap;
    aes67_ptp_snapshot(e->ptp, &snap);
    if (snap.gm_ip_str[0])
        snprintf(out, (size_t)out_sz, "%s", snap.gm_ip_str);
}

int aes67_engine_get_flows(const Aes67Engine *e, Aes67SapFlow *out_flows, int max_flows,
                           char *out_local_ip, int ip_sz, int *out_ch_per_flow) {
    if (out_local_ip && ip_sz > 0) out_local_ip[0] = '\0';
    if (out_ch_per_flow) *out_ch_per_flow = 8;
    if (!e || !e->running) return 0;
    if (out_local_ip && ip_sz > 0)
        snprintf(out_local_ip, (size_t)ip_sz, "%s", e->nic.ipv4);
    if (out_ch_per_flow)
        *out_ch_per_flow = e->cfg.channels_per_flow;
    int n = e->num_flows;
    if (out_flows && max_flows > 0) {
        int cpy = (n < max_flows) ? n : max_flows;
        memcpy(out_flows, e->flows, (size_t)cpy * sizeof(Aes67SapFlow));
    }
    return n;
}
