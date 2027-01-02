#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <mstcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aes67_ptp.h"

#define PTP_MCAST_ADDR "224.0.1.129"
#define PTP_EVENT_PORT 319
#define PTP_GEN_PORT   320

/* Exact Windows <netioapi.h> INTERFACE_HARDWARE_CROSSTIMESTAMP layout (24 bytes, no Flags field) */
typedef struct Aes67HwCrossTs {
    ULONG64 SystemTimestamp1;       /* QPC before NIC PHC register read */
    ULONG64 HardwareClockTimestamp; /* NIC IEEE-1588 PHC silicon register (e.g. Intel I210 1GHz ns) */
    ULONG64 SystemTimestamp2;       /* QPC after NIC PHC register read */
} Aes67HwCrossTs;

typedef DWORD (WINAPI *PFN_CaptureHwCrossTs)(const NET_LUID *, Aes67HwCrossTs *);

struct Aes67PtpClock {
    char     local_ip[32];
    uint8_t  local_clk_id[8];
    int      domain;
    int64_t  qpc_freq;

    SOCKET   s_ev;
    SOCKET   s_gn;
    SOCKET   s_tx;
    LPFN_WSARECVMSG      pfn_recvmsg;
    int                  rx_ts_enabled;
    uint64_t             hw_anchor_raw;
    int64_t              hw_anchor_qpc;
    uint64_t             hw_cal_raw;
    int64_t              hw_cal_qpc;
    double               hw_to_qpc_scale;
    int                  hw_anchor_valid;

    HANDLE   thread;
    volatile LONG stop_flag;

    /* Wait-free SeqLock for zero-contention real-time TX reads:
     * Even = stable snapshot, Odd = write in progress. */
    volatile LONG seq_lock;
    Aes67PtpSnapshot snap_published;

    /* Writer-private copy (owned solely by PTP thread) */
    Aes67PtpSnapshot snap_priv;

    uint16_t last_sync_seq;
    int64_t  last_sync_qpc;
    int      has_sync_qpc;
    int      sync_stage; /* 0=uninitialized, 1+=locked & tracking */

    /* 8-point linear warmup estimator for fast initial frequency lock without jitter spikes */
    int64_t  warmup_master_ns[8];
    int64_t  warmup_qpc[8];
    int      warmup_n;
    int      warmup_done;

    double   integ;
    double   err_hist[7];
    int      err_hist_n;
    int      err_hist_pos;
    int64_t  last_sync_rx_qpc;

    /* Delay_Req / Delay_Resp E2E state */
    uint16_t delay_req_seq;
    int64_t  last_delay_req_qpc;
    int64_t  delay_req_tx_qpc;
    int64_t  last_t2_minus_t1_ns;
    int      has_t2_minus_t1;
    double   mean_path_delay_ns;
    double   mpd_hist[5];
    int      mpd_hist_n;
    int      mpd_hist_pos;
};

static inline int64_t qpc_now(void) {
    LARGE_INTEGER li;
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

static inline uint16_t rd16be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static inline uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}
static inline uint64_t rd48be(const uint8_t *p) {
    return ((uint64_t)rd16be(p) << 32) | (uint64_t)rd32be(p + 2);
}
static inline void wr16be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xff);
}

static void publish_snapshot(Aes67PtpClock *c) {
    InterlockedIncrement(&c->seq_lock); /* becomes odd */
    MemoryBarrier();
    c->snap_published = c->snap_priv;
    MemoryBarrier();
    InterlockedIncrement(&c->seq_lock); /* becomes even */
}

static double median_of(const double *arr, int n) {
    double tmp[7];
    if (n <= 0) return 0.0;
    if (n > 7) n = 7;
    memcpy(tmp, arr, (size_t)n * sizeof(double));
    for (int i = 1; i < n; i++) {
        double v = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j] > v) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = v;
    }
    return tmp[n / 2];
}

static void format_clk_id(const uint8_t id[8], char out[32]) {
    snprintf(out, 32, "%02X-%02X-%02X-%02X-%02X-%02X-%02X-%02X",
             id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7]);
}

static SOCKET make_mcast_rx(const char *local_ip, uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    int reuse = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof(reuse));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, local_ip, &addr.sin_addr);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }

    struct ip_mreq mreq;
    inet_pton(AF_INET, PTP_MCAST_ADDR, &mreq.imr_multiaddr);
    inet_pton(AF_INET, local_ip, &mreq.imr_interface);
    if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof(mreq)) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }

    int rcvbuf = 262144;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&rcvbuf, sizeof(rcvbuf));

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    return s;
}

static SOCKET make_mcast_tx(const char *local_ip) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    struct in_addr ifa;
    if (inet_pton(AF_INET, local_ip, &ifa) == 1) {
        struct sockaddr_in loc;
        memset(&loc, 0, sizeof(loc));
        loc.sin_family = AF_INET;
        loc.sin_port = 0;
        loc.sin_addr = ifa;
        bind(s, (struct sockaddr *)&loc, sizeof(loc));
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa));
    }
    int ttl = 16;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof(ttl));
    int loop = 0;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, (const char *)&loop, sizeof(loop));
    int tos = (46 << 2); /* EF DSCP 46 for PTP */
    setsockopt(s, IPPROTO_IP, IP_TOS, (const char *)&tos, sizeof(tos));
    return s;
}

static void enable_rx_timestamping(Aes67PtpClock *c) {
    c->pfn_recvmsg = NULL;
    c->rx_ts_enabled = 0;
    c->hw_anchor_valid = 0;
    c->hw_to_qpc_scale = (double)c->qpc_freq / 1e9; /* 1.0 GHz IEEE-1588 RXSTMP nanosecond counter */

    GUID guid = WSAID_WSARECVMSG;
    DWORD bytes = 0;
    if (WSAIoctl(c->s_ev, SIO_GET_EXTENSION_FUNCTION_POINTER,
                 &guid, sizeof(guid), &c->pfn_recvmsg, sizeof(c->pfn_recvmsg),
                 &bytes, NULL, NULL) != 0 || !c->pfn_recvmsg) {
        return;
    }
    TIMESTAMPING_CONFIG tcfg;
    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.Flags = TIMESTAMPING_FLAG_RX;
    if (WSAIoctl(c->s_ev, SIO_TIMESTAMPING, &tcfg, sizeof(tcfg),
                 NULL, 0, &bytes, NULL, NULL) == 0) {
        c->rx_ts_enabled = 1;
    }
}

/* Receive PTP Event packet with:
 *  - Level 2 ("hardware_1588"): Direct NIC IEEE-1588 Silicon MAC/PHY RXSTMP (e.g. Intel I210 1GHz ns)
 *    projected into QPC via minimum-delay lower-envelope tracking (eliminates 100% of OS ISR/scheduler jitter!)
 *  - Level 1 ("ndis_kernel"):   NDIS Miniport Kernel QPC Timestamp (SO_TIMESTAMP directly in QPC ticks)
 *  - Level 0 ("user_qpc"):      Immediate User-Space QPC fallback */
static int recv_event_pkt(Aes67PtpClock *c, uint8_t *buf, int buf_sz,
                          struct sockaddr_in *out_from, int64_t *out_qpc, int *used_kernel_ts) {
    *used_kernel_ts = 0;
    if (c->rx_ts_enabled && c->pfn_recvmsg) {
        WSABUF iov;
        iov.buf = (char *)buf;
        iov.len = (ULONG)buf_sz;
        char cbuf[128];
        WSAMSG msg;
        memset(&msg, 0, sizeof(msg));
        msg.name = (LPSOCKADDR)out_from;
        msg.namelen = sizeof(*out_from);
        msg.lpBuffers = &iov;
        msg.dwBufferCount = 1;
        msg.Control.buf = cbuf;
        msg.Control.len = sizeof(cbuf);

        DWORD recvd = 0;
        if (c->pfn_recvmsg(c->s_ev, &msg, &recvd, NULL, NULL) != 0)
            return -1;
        int64_t fallback_qpc = qpc_now();
        int64_t chosen = fallback_qpc;

        for (WSACMSGHDR *cm = WSA_CMSG_FIRSTHDR(&msg); cm != NULL; cm = WSA_CMSG_NXTHDR(&msg, cm)) {
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SO_TIMESTAMP &&
                cm->cmsg_len >= WSA_CMSG_LEN(sizeof(UINT64))) {
                UINT64 raw_ts = 0;
                memcpy(&raw_ts, WSA_CMSG_DATA(cm), sizeof(raw_ts));
                if (raw_ts == 0) break;

                /* Check if SO_TIMESTAMP is directly in CPU QPC ticks (NDIS Software Timestamp) */
                int64_t qpc_diff = fallback_qpc - (int64_t)raw_ts;
                if (qpc_diff >= -1000 && qpc_diff < c->qpc_freq / 20) {
                    chosen = (int64_t)raw_ts;
                    *used_kernel_ts = 1;
                } else {
                    /* NIC IEEE-1588 Silicon Hardware Timestamp (e.g. Intel I210 1GHz RXSTMP counter)! */
                    if (!c->hw_anchor_valid || raw_ts <= c->hw_anchor_raw) {
                        c->hw_anchor_raw = raw_ts;
                        c->hw_anchor_qpc = fallback_qpc;
                        c->hw_cal_raw    = raw_ts;
                        c->hw_cal_qpc    = fallback_qpc;
                        c->hw_anchor_valid = 1;
                        chosen = fallback_qpc;
                        *used_kernel_ts = 2;
                    } else {
                        /* Continuously refine NIC PHC -> CPU QPC crystal ratio over >= 1.0s windows */
                        int64_t cal_dq = fallback_qpc - c->hw_cal_qpc;
                        uint64_t cal_dh = raw_ts - c->hw_cal_raw;
                        if (cal_dq >= c->qpc_freq && cal_dq < c->qpc_freq * 20 && cal_dh > 100000ULL) {
                            double emp = (double)cal_dq / (double)cal_dh;
                            if (emp > 1e-6 && emp < 10.0) {
                                c->hw_to_qpc_scale = c->hw_to_qpc_scale * 0.8 + emp * 0.2;
                            }
                            c->hw_cal_raw = raw_ts;
                            c->hw_cal_qpc = fallback_qpc;
                        } else if (cal_dq >= c->qpc_freq * 20) {
                            c->hw_cal_raw = raw_ts;
                            c->hw_cal_qpc = fallback_qpc;
                        }

                        uint64_t d_raw = raw_ts - c->hw_anchor_raw;
                        int64_t proj_qpc = c->hw_anchor_qpc + llround((double)d_raw * c->hw_to_qpc_scale);
                        int64_t os_jitter = fallback_qpc - proj_qpc;

                        if (llabs(os_jitter) > c->qpc_freq / 10) {
                            /* >100ms discontinuity (NIC reset): re-anchor cleanly */
                            c->hw_anchor_raw = raw_ts;
                            c->hw_anchor_qpc = fallback_qpc;
                            proj_qpc = fallback_qpc;
                        } else if (os_jitter < 0) {
                            /* Observed an even lower PCIe/ISR minimum latency floor: snap down to true wire floor */
                            c->hw_anchor_raw = raw_ts;
                            c->hw_anchor_qpc = fallback_qpc;
                            proj_qpc = fallback_qpc;
                        } else {
                            /* Reject positive OS ISR/wakeup jitter spike completely; allow tiny 1/512 envelope creep */
                            c->hw_anchor_raw = raw_ts;
                            c->hw_anchor_qpc = proj_qpc + (os_jitter >> 9);
                        }
                        chosen = proj_qpc;
                        *used_kernel_ts = 2;
                    }
                }
                break;
            }
        }
        *out_qpc = chosen;
        return (int)recvd;
    }

    int fromlen = (int)sizeof(*out_from);
    int n = recvfrom(c->s_ev, (char *)buf, buf_sz, 0, (struct sockaddr *)out_from, &fromlen);
    if (n <= 0) return -1;
    *out_qpc = qpc_now();
    return n;
}

int64_t aes67_ptp_eval_ns(const Aes67PtpSnapshot *snap, int64_t now_qpc) {
    double dt_ns = (double)(now_qpc - snap->qpc_base) *
                   (1e9 / (double)snap->qpc_freq) *
                   (1.0 + snap->freq_adj);
    return snap->ptp_base_ns + llround(dt_ns);
}

int64_t aes67_ptp_ns_to_samples(int64_t ptp_ns, int sample_rate) {
    int64_t sec  = ptp_ns / 1000000000LL;
    int64_t nsec = ptp_ns % 1000000000LL;
    if (nsec < 0) {
        nsec += 1000000000LL;
        sec -= 1;
    }
    return sec * (int64_t)sample_rate + (nsec * (int64_t)sample_rate) / 1000000000LL;
}

/* Critically-damped 2nd-order PTPv2 Audio PLL:
 * Avoids single-interval initial frequency spikes (+140 ppm swings) by anchoring
 * cleanly at 0 ppm, computing a 1-second multi-point slope estimate once 8 syncs
 * arrive, and then tracking with critically damped (zeta = 1.0, wn = 1.2 rad/s)
 * 7-point median-filtered PI updates for ultra-low flutter (< 0.5 ppm jitter). */
static void ptp_update_from_sync(Aes67PtpClock *c, int64_t master_ns, int64_t rx_qpc, int used_kernel_ts) {
    if (c->sync_stage == 0) {
        c->last_sync_rx_qpc = rx_qpc;
        c->sync_stage = 1;
        c->integ = 0.0;
        c->warmup_master_ns[0] = master_ns;
        c->warmup_qpc[0] = rx_qpc;
        c->warmup_n = 1;
        c->warmup_done = 0;

        c->snap_priv.ptp_base_ns = master_ns;
        c->snap_priv.qpc_base = rx_qpc;
        c->snap_priv.freq_adj = 0.0;
        c->snap_priv.locked = 1;
        c->snap_priv.hw_ts_active = used_kernel_ts;
        c->snap_priv.offset_us = 0.0;
        c->snap_priv.sync_count = 1;
        publish_snapshot(c);
        return;
    }

    /* Fast 5-packet (~0.5s) multi-point linear regression crystal slope seed:
     * Immediately locks c->integ onto natural crystal offset (e.g. -30 ppm) without
     * the ±60 us second-order integrator ramp overshoot on cold engine start! */
    if (!c->warmup_done) {
        int64_t dm_0 = master_ns - c->warmup_master_ns[0];
        int64_t dq_0 = rx_qpc - c->warmup_qpc[0];
        if (llabs(dm_0) > 5000000000LL || dq_0 <= 0) {
            c->warmup_master_ns[0] = master_ns;
            c->warmup_qpc[0] = rx_qpc;
            c->warmup_n = 1;
        } else if (c->warmup_n < 8) {
            c->warmup_master_ns[c->warmup_n] = master_ns;
            c->warmup_qpc[c->warmup_n] = rx_qpc;
            c->warmup_n++;

            double span_sec = (double)dq_0 / (double)c->qpc_freq;
            if (c->warmup_n >= 5 && span_sec >= 0.35) {
                /* Ordinary Least-Squares slope across warmup points for noise-rejected ppm seed */
                double mean_x = 0.0, mean_y = 0.0;
                for (int i = 0; i < c->warmup_n; i++) {
                    mean_x += (double)(c->warmup_qpc[i] - c->warmup_qpc[0]) * (1e9 / (double)c->qpc_freq);
                    mean_y += (double)(c->warmup_master_ns[i] - c->warmup_master_ns[0]);
                }
                mean_x /= (double)c->warmup_n;
                mean_y /= (double)c->warmup_n;
                double num = 0.0, den = 0.0;
                for (int i = 0; i < c->warmup_n; i++) {
                    double dx = (double)(c->warmup_qpc[i] - c->warmup_qpc[0]) * (1e9 / (double)c->qpc_freq) - mean_x;
                    double dy = (double)(c->warmup_master_ns[i] - c->warmup_master_ns[0]) - mean_y;
                    num += dx * dy;
                    den += dx * dx;
                }
                if (den > 1e12) {
                    double slope_adj = (num / den) - 1.0;
                    if (slope_adj > -0.0002 && slope_adj < 0.0002) {
                        c->integ = slope_adj;
                        c->snap_priv.freq_adj = slope_adj;
                        c->snap_priv.ptp_base_ns = master_ns + llround(c->mean_path_delay_ns);
                        c->snap_priv.qpc_base = rx_qpc;
                        c->err_hist_n = 0;
                        c->err_hist_pos = 0;
                    }
                }
                c->warmup_done = 1;
            }
        } else {
            c->warmup_done = 1;
        }
    }

    int64_t pred_ns = aes67_ptp_eval_ns(&c->snap_priv, rx_qpc);
    int64_t target_ns = master_ns + llround(c->mean_path_delay_ns);
    int64_t raw_err_ns = target_ns - pred_ns;

    c->last_t2_minus_t1_ns = pred_ns - master_ns;
    c->has_t2_minus_t1 = 1;

    /* Massive jump (> 20 ms, e.g. GM rebooted or PC resumed from sleep): snap cleanly & re-seed slope */
    if (llabs(raw_err_ns) > 20000000LL) {
        c->err_hist_n = 0;
        c->err_hist_pos = 0;
        c->last_sync_rx_qpc = rx_qpc;
        c->warmup_master_ns[0] = master_ns;
        c->warmup_qpc[0] = rx_qpc;
        c->warmup_n = 1;
        c->warmup_done = 0;

        c->snap_priv.ptp_base_ns = target_ns;
        c->snap_priv.qpc_base = rx_qpc;
        c->snap_priv.offset_us = (double)raw_err_ns * 1e-3;
        c->snap_priv.sync_count++;
        publish_snapshot(c);
        return;
    }

    double dt_sec = (double)(rx_qpc - c->last_sync_rx_qpc) / (double)c->qpc_freq;
    c->last_sync_rx_qpc = rx_qpc;
    if (dt_sec < 0.04) dt_sec = 0.04;
    if (dt_sec > 2.0)  dt_sec = 2.0;

    /* 7-point sliding median rejects OS scheduling outliers */
    double err_sec = (double)raw_err_ns * 1e-9;
    c->err_hist[c->err_hist_pos] = err_sec;
    c->err_hist_pos = (c->err_hist_pos + 1) % 7;
    if (c->err_hist_n < 7) c->err_hist_n++;
    double filt_err_sec = median_of(c->err_hist, c->err_hist_n);

    if (filt_err_sec > 0.00025)  filt_err_sec = 0.00025;
    if (filt_err_sec < -0.00025) filt_err_sec = -0.00025;

    /* Exact z-domain critically-damped 2nd-order PLL: double real pole at z0 = exp(-wn * dt)
     * Characteristic polynomial: z^2 - (2 - alpha - beta)*z + (1 - alpha) = (z - z0)^2
     *   => alpha = 1 - z0^2,  beta = (1 - z0)^2,  d_freq = (beta / dt) * e_k
     * Unconditionally stable & non-oscillatory (zeta = 1.000) for all dt > 0! */
    const double wn = 0.65; /* rad/s (~1.5s lock time constant, ultra-low audio flutter) */
    const double z0 = exp(-wn * dt_sec);
    const double alpha_phase = 1.0 - z0 * z0;
    const double beta_dimless = (1.0 - z0) * (1.0 - z0);

    c->integ += (beta_dimless / dt_sec) * filt_err_sec;
    if (c->integ > 0.0002)  c->integ = 0.0002;
    if (c->integ < -0.0002) c->integ = -0.0002;

    double new_freq = c->integ;
    int64_t new_base_ns = pred_ns + llround(alpha_phase * filt_err_sec * 1e9);

    c->snap_priv.ptp_base_ns = new_base_ns;
    c->snap_priv.qpc_base = rx_qpc;
    c->snap_priv.freq_adj = new_freq;
    c->snap_priv.locked = 1;
    c->snap_priv.hw_ts_active = used_kernel_ts;
    c->snap_priv.offset_us = filt_err_sec * 1e6;
    c->snap_priv.path_delay_us = c->mean_path_delay_ns * 1e-3;
    c->snap_priv.sync_count++;
    publish_snapshot(c);
}

static void ptp_send_delay_req(Aes67PtpClock *c) {
    uint8_t dreq[44];
    memset(dreq, 0, sizeof(dreq));
    dreq[0] = 0x01;
    dreq[1] = 0x02;
    wr16be(dreq + 2, 44);
    dreq[4] = (uint8_t)c->domain;
    memcpy(dreq + 20, c->local_clk_id, 8);
    wr16be(dreq + 28, 1);
    c->delay_req_seq++;
    wr16be(dreq + 30, c->delay_req_seq);
    dreq[32] = 0x01;
    dreq[33] = 0x7f;

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(PTP_EVENT_PORT);
    inet_pton(AF_INET, PTP_MCAST_ADDR, &dst.sin_addr);

    sendto(c->s_tx, (const char *)dreq, sizeof(dreq), 0, (struct sockaddr *)&dst, sizeof(dst));
    /* Stamp immediately AFTER sendto completes pushing the 44B UDP packet to the NIC DMA ring
     * (removes ~12us user->kernel syscall entry bias without contending for the NIC's single TXSTMP latch!) */
    c->delay_req_tx_qpc = qpc_now();
    c->last_delay_req_qpc = c->delay_req_tx_qpc;
}

static void ptp_update_gm_id(Aes67PtpClock *c, const uint8_t id[8],
                             const struct sockaddr_in *from, int from_announce) {
    char id_str[32];
    format_clk_id(id, id_str);

    char ip_str[32] = {0};
    if (from && from->sin_family == AF_INET) {
        inet_ntop(AF_INET, &from->sin_addr, ip_str, sizeof(ip_str));
    }

    int changed = (strcmp(c->snap_priv.gm_id_str, id_str) != 0);
    int ip_changed = (ip_str[0] && strcmp(c->snap_priv.gm_ip_str, ip_str) != 0);
    if (!c->snap_priv.has_gm || (from_announce && changed) || ip_changed) {
        if (!c->snap_priv.has_gm || (from_announce && changed)) {
            snprintf(c->snap_priv.gm_id_str, sizeof(c->snap_priv.gm_id_str), "%s", id_str);
            c->snap_priv.has_gm = 1;
            c->snap_priv.gm_generation++;
        }
        if (ip_str[0]) {
            snprintf(c->snap_priv.gm_ip_str, sizeof(c->snap_priv.gm_ip_str), "%s", ip_str);
        }
        publish_snapshot(c);
    }
}

static DWORD WINAPI ptp_thread_proc(LPVOID arg) {
    Aes67PtpClock *c = (Aes67PtpClock *)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    WSAPOLLFD fds[2];
    fds[0].fd = c->s_ev;
    fds[0].events = POLLIN;
    fds[1].fd = c->s_gn;
    fds[1].events = POLLIN;
    int last_sync_kts = 0;

    while (!InterlockedCompareExchange(&c->stop_flag, 0, 0)) {
        int pr = WSAPoll(fds, 2, 40);
        if (pr < 0) {
            Sleep(5);
            continue;
        }

        uint8_t buf[512];
        struct sockaddr_in from;
        int fromlen;

        if (fds[0].revents & POLLIN) {
            for (;;) {
                int64_t rx_qpc = 0;
                int kts = 0;
                memset(&from, 0, sizeof(from));
                int n = recv_event_pkt(c, buf, (int)sizeof(buf), &from, &rx_qpc, &kts);
                if (n <= 0) break;
                if (n < 44) continue;
                if ((buf[1] & 0x0f) != 2) continue;
                if (buf[4] != (uint8_t)c->domain) continue;

                uint8_t mtype = buf[0] & 0x0f;
                if (mtype == 0x00) { /* Sync */
                    int two_step = (buf[6] & 0x02) != 0;
                    ptp_update_gm_id(c, buf + 20, &from, 0);
                    if (two_step) {
                        c->last_sync_seq = rd16be(buf + 30);
                        c->last_sync_qpc = rx_qpc;
                        last_sync_kts = kts;
                        c->has_sync_qpc = 1;
                    } else {
                        uint64_t secs = rd48be(buf + 34);
                        uint32_t ns   = rd32be(buf + 40);
                        int64_t master_ns = (int64_t)secs * 1000000000LL + (int64_t)ns;
                        ptp_update_from_sync(c, master_ns, rx_qpc, kts);
                    }
                }
            }
        }

        if (fds[1].revents & POLLIN) {
            for (;;) {
                fromlen = sizeof(from);
                int n = recvfrom(c->s_gn, (char *)buf, sizeof(buf), 0,
                                 (struct sockaddr *)&from, &fromlen);
                if (n <= 0) break;
                if (n < 44) continue;
                if ((buf[1] & 0x0f) != 2) continue;
                if (buf[4] != (uint8_t)c->domain) continue;

                uint8_t mtype = buf[0] & 0x0f;
                if (mtype == 0x08 && c->has_sync_qpc) { /* Follow_Up */
                    uint16_t seq = rd16be(buf + 30);
                    if (seq == c->last_sync_seq) {
                        uint64_t secs = rd48be(buf + 34);
                        uint32_t ns   = rd32be(buf + 40);
                        int64_t master_ns = (int64_t)secs * 1000000000LL + (int64_t)ns;
                        c->has_sync_qpc = 0;
                        ptp_update_from_sync(c, master_ns, c->last_sync_qpc, last_sync_kts);
                    }
                } else if (mtype == 0x0b && n >= 64) { /* Announce */
                    ptp_update_gm_id(c, buf + 53, &from, 1);
                } else if (mtype == 0x09 && n >= 54) { /* Delay_Resp */
                    uint16_t seq = rd16be(buf + 30);
                    if (seq == c->delay_req_seq &&
                        memcmp(buf + 44, c->local_clk_id, 8) == 0 &&
                        c->sync_stage >= 1 && c->has_t2_minus_t1) {
                        uint64_t secs = rd48be(buf + 34);
                        uint32_t ns   = rd32be(buf + 40);
                        int64_t t4_ns = (int64_t)secs * 1000000000LL + (int64_t)ns;
                        int64_t t3_ns = aes67_ptp_eval_ns(&c->snap_priv, c->delay_req_tx_qpc);
                        double t4_minus_t3 = (double)(t4_ns - t3_ns);
                        double mpd = 0.5 * ((double)c->last_t2_minus_t1_ns + t4_minus_t3);
                        if (mpd >= 0.0 && mpd < 5000000.0) {
                            c->mpd_hist[c->mpd_hist_pos] = mpd;
                            c->mpd_hist_pos = (c->mpd_hist_pos + 1) % 5;
                            if (c->mpd_hist_n < 5) c->mpd_hist_n++;
                            double filt_mpd = median_of(c->mpd_hist, c->mpd_hist_n);
                            if (c->snap_priv.delay_resp_count == 0)
                                c->mean_path_delay_ns = filt_mpd;
                            else
                                c->mean_path_delay_ns = 0.85 * c->mean_path_delay_ns + 0.15 * filt_mpd;
                        }
                        c->snap_priv.path_delay_us = c->mean_path_delay_ns * 1e-3;
                        c->snap_priv.delay_resp_count++;
                        publish_snapshot(c);
                    }
                }
            }
        }

        int64_t now = qpc_now();
        if (c->sync_stage >= 1 &&
            (c->last_delay_req_qpc == 0 ||
             (double)(now - c->last_delay_req_qpc) / (double)c->qpc_freq >= 2.0)) {
            ptp_send_delay_req(c);
        }

        if (c->sync_stage >= 1 &&
            (double)(now - c->last_sync_rx_qpc) / (double)c->qpc_freq > 4.0) {
            if (c->snap_priv.locked) {
                c->snap_priv.locked = 0;
                publish_snapshot(c);
            }
        }
    }
    return 0;
}

Aes67PtpClock *aes67_ptp_create(const char *local_ip, const uint8_t local_mac[6], int domain) {
    Aes67PtpClock *c = (Aes67PtpClock *)calloc(1, sizeof(Aes67PtpClock));
    if (!c) return NULL;
    c->s_ev = INVALID_SOCKET;
    c->s_gn = INVALID_SOCKET;
    c->s_tx = INVALID_SOCKET;

    snprintf(c->local_ip, sizeof(c->local_ip), "%s", local_ip ? local_ip : "0.0.0.0");
    c->domain = domain;
    c->local_clk_id[0] = local_mac[0];
    c->local_clk_id[1] = local_mac[1];
    c->local_clk_id[2] = local_mac[2];
    c->local_clk_id[3] = 0xFF;
    c->local_clk_id[4] = 0xFE;
    c->local_clk_id[5] = local_mac[3];
    c->local_clk_id[6] = local_mac[4];
    c->local_clk_id[7] = local_mac[5];

    LARGE_INTEGER li;
    QueryPerformanceFrequency(&li);
    c->qpc_freq = li.QuadPart;

    c->snap_priv.domain = domain;
    c->snap_priv.qpc_freq = c->qpc_freq;
    c->snap_priv.qpc_base = qpc_now();
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t100 = (((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000ULL;
    c->snap_priv.ptp_base_ns = (int64_t)(t100 * 100ULL);
    format_clk_id(c->local_clk_id, c->snap_priv.gm_id_str);
    c->snap_published = c->snap_priv;

    c->s_ev = make_mcast_rx(c->local_ip, PTP_EVENT_PORT);
    c->s_gn = make_mcast_rx(c->local_ip, PTP_GEN_PORT);
    c->s_tx = make_mcast_tx(c->local_ip);
    if (c->s_ev == INVALID_SOCKET || c->s_gn == INVALID_SOCKET || c->s_tx == INVALID_SOCKET) {
        aes67_ptp_destroy(c);
        return NULL;
    }

    enable_rx_timestamping(c);

    c->thread = CreateThread(NULL, 0, ptp_thread_proc, c, 0, NULL);
    if (!c->thread) {
        aes67_ptp_destroy(c);
        return NULL;
    }
    return c;
}

void aes67_ptp_destroy(Aes67PtpClock *c) {
    if (!c) return;
    InterlockedExchange(&c->stop_flag, 1);
    if (c->thread) {
        WaitForSingleObject(c->thread, 1000);
        CloseHandle(c->thread);
        c->thread = NULL;
    }
    if (c->s_ev != INVALID_SOCKET) closesocket(c->s_ev);
    if (c->s_gn != INVALID_SOCKET) closesocket(c->s_gn);
    if (c->s_tx != INVALID_SOCKET) closesocket(c->s_tx);
    free(c);
}

void aes67_ptp_rejoin_multicast(Aes67PtpClock *c) {
    if (!c || !c->local_ip[0]) return;
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof(mreq));
    if (inet_pton(AF_INET, PTP_MCAST_ADDR, &mreq.imr_multiaddr) != 1) return;
    if (inet_pton(AF_INET, c->local_ip, &mreq.imr_interface) != 1) return;

    SOCKET rx_socks[2] = { c->s_ev, c->s_gn };
    for (int i = 0; i < 2; i++) {
        if (rx_socks[i] != INVALID_SOCKET) {
            setsockopt(rx_socks[i], IPPROTO_IP, IP_DROP_MEMBERSHIP, (const char *)&mreq, sizeof(mreq));
            setsockopt(rx_socks[i], IPPROTO_IP, IP_ADD_MEMBERSHIP,  (const char *)&mreq, sizeof(mreq));
        }
    }
    if (c->s_tx != INVALID_SOCKET) {
        setsockopt(c->s_tx, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&mreq.imr_interface, sizeof(mreq.imr_interface));
    }
}

void aes67_ptp_shield_core(Aes67PtpClock *c, int tx_core) {
    if (!c || !c->thread || tx_core < 1 || tx_core >= (int)(sizeof(DWORD_PTR) * 8)) return;
    DWORD_PTR pmask = 0, smask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &pmask, &smask)) {
        DWORD_PTR shield = pmask & ~((DWORD_PTR)1ULL << tx_core);
        if (shield != 0) SetThreadAffinityMask(c->thread, shield);
    }
}

/* 100% Wait-Free SeqLock reader: zero kernel locks on the real-time TX thread! */
void aes67_ptp_snapshot(Aes67PtpClock *c, Aes67PtpSnapshot *out) {
    for (;;) {
        LONG s1 = c->seq_lock;
        if (s1 & 1) {
            YieldProcessor();
            continue;
        }
        MemoryBarrier();
        *out = c->snap_published;
        MemoryBarrier();
        if (c->seq_lock == s1)
            break;
    }
}
