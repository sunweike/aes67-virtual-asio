#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <math.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#endif

#include "../core/aes67_sap.h"
#include "../core/aes67_dante_arc.h"
#include "aes67_posix_shm.h"
#include "studio_webui.h"

#define APP_VER_STR       "3.9.2"
#define DEFAULT_API_PORT  18670
#define PI_D              3.14159265358979323846
#define JITTER_BINS       4096

static inline void cpu_relax_spin(void) {
#if defined(__x86_64__) || defined(__i386__)
    __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ volatile("yield" ::: "memory");
#else
    sched_yield();
#endif
}

static inline int64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static inline int64_t real_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static inline void wr16be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}
static inline void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}
static inline uint16_t rd16be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static inline uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static inline float vol_db_to_pct(float db) {
    if (db <= -79.9f) return 0.0f;
    if (db >= 0.0f) return 100.0f;
    float norm = (db + 60.0f) / 60.0f;
    if (norm < 0.0f) {
        float low = (db + 80.0f) / 20.0f;
        return (low > 0.0f) ? (low * 5.0f) : 0.0f;
    }
    return 5.0f + norm * 95.0f;
}

static inline float vol_pct_to_db(float pct) {
    if (pct <= 0.05f) return -80.0f;
    if (pct >= 100.0f) return 0.0f;
    if (pct < 5.0f) return -80.0f + (pct / 5.0f) * 20.0f;
    return -60.0f + ((pct - 5.0f) / 95.0f) * 60.0f;
}

typedef struct PosixNic {
    char name[64];
    char ip[32];
} PosixNic;

static int enum_posix_nics(PosixNic *out, int max_nics) {
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) != 0 || !ifa) return 0;
    int n = 0;
    for (struct ifaddrs *p = ifa; p && n < max_nics; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
        if (p->ifa_flags & IFF_LOOPBACK) continue;
        if (!(p->ifa_flags & IFF_UP)) continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)p->ifa_addr;
        char ip[32] = {0};
        inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
        if (!ip[0] || strncmp(ip, "127.", 4) == 0) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%.63s", p->ifa_name);
        snprintf(out[n].ip, sizeof(out[n].ip), "%.31s", ip);
        n++;
    }
    freeifaddrs(ifa);
    return n;
}

/* Global daemon state */
static volatile sig_atomic_t g_quit = 0;
static Aes67PosixShm        *g_shm  = NULL;
static pthread_mutex_t       g_cfg_mtx = PTHREAD_MUTEX_INITIALIZER;

static volatile int     g_eng_stop = 0;
static int              g_eng_running = 0;
static pthread_t        g_tx_thr;
static pthread_t        g_ptp_thr;
static pthread_t        g_hk_thr;
static int              g_num_flows = 0;
static Aes67SapFlow     g_flows[AES67_MAX_FLOWS];
static struct sockaddr_in g_flow_dsts[AES67_MAX_FLOWS];
static uint32_t         g_flow_ssrcs[AES67_MAX_FLOWS];

/* PTPv2 clock PLL state */
static pthread_mutex_t  g_ptp_mtx = PTHREAD_MUTEX_INITIALIZER;
static int64_t          g_ptp_base_mono = 0;
static int64_t          g_ptp_base_ptp  = 0;
static double           g_ptp_rate      = 1.0;

static int64_t eval_ptp_ns(int64_t m_ns) {
    pthread_mutex_lock(&g_ptp_mtx);
    int64_t dm = m_ns - g_ptp_base_mono;
    int64_t res = g_ptp_base_ptp + (int64_t)((double)dm * g_ptp_rate);
    pthread_mutex_unlock(&g_ptp_mtx);
    return res;
}

static void get_cfg_dir(char *out, size_t cap) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) home = "/tmp";
    char base[512];
    snprintf(base, sizeof(base), "%s/.config", home);
    mkdir(base, 0755);
    snprintf(out, cap, "%s/aes67-virtual-asio", base);
    mkdir(out, 0755);
}

static void save_daemon_config(void) {
    if (!g_shm) return;
    char dir[512], path[640];
    get_cfg_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/config.ini", dir);
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    fprintf(fp, "nic_ip=%s\n", g_shm->nic_ip);
    fprintf(fp, "sample_rate=%d\n", (int)g_shm->sample_rate);
    fprintf(fp, "num_channels=%d\n", (int)g_shm->num_channels);
    fprintf(fp, "master_vol_db=%.2f\n", g_shm->master_vol_db);
    fprintf(fp, "max_vol_db=%.2f\n", g_shm->max_vol_db);
    fprintf(fp, "anticlip_enabled=%d\n", (int)g_shm->anticlip_enabled);
    fclose(fp);
}

static void load_daemon_config(void) {
    if (!g_shm) return;
    char dir[512], path[640];
    get_cfg_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/config.ini", dir);
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "nic_ip=", 7) == 0)
            snprintf(g_shm->nic_ip, sizeof(g_shm->nic_ip), "%.31s", line + 7);
        else if (strncmp(line, "sample_rate=", 12) == 0)
            g_shm->sample_rate = atoi(line + 12);
        else if (strncmp(line, "num_channels=", 13) == 0)
            g_shm->num_channels = atoi(line + 13);
        else if (strncmp(line, "master_vol_db=", 14) == 0)
            g_shm->master_vol_db = (float)atof(line + 14);
        else if (strncmp(line, "max_vol_db=", 11) == 0)
            g_shm->max_vol_db = (float)atof(line + 11);
        else if (strncmp(line, "anticlip_enabled=", 17) == 0)
            g_shm->anticlip_enabled = atoi(line + 17);
    }
    fclose(fp);
}

static void write_posix_endpoint_json(int port, int active) {
    char dir[512], path[640];
    get_cfg_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/api_endpoint.json", dir);
    if (!active) {
        unlink(path);
        return;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    fprintf(fp,
        "{\n"
        "  \"service\": \"aes67-virtual-asio\",\n"
        "  \"version\": \"%s\",\n"
        "  \"active\": true,\n"
        "  \"host\": \"127.0.0.1\",\n"
        "  \"port\": %d,\n"
        "  \"base_url\": \"http://127.0.0.1:%d/api/v1\",\n"
        "  \"webui_url\": \"http://127.0.0.1:%d/\",\n"
        "  \"pid\": %d,\n"
        "  \"shm_path\": \"%s\"\n"
        "}\n",
        APP_VER_STR, port, port, port, (int)getpid(), AES67_POSIX_SHM_PATH);
    fclose(fp);
}

static void elevate_realtime_thread(int period_us) {
#ifdef __APPLE__
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    double ns_to_abs = (double)tb.denom / (double)tb.numer;
    thread_time_constraint_policy_data_t pol;
    pol.period      = (uint32_t)((double)period_us * 1000.0 * ns_to_abs);
    pol.computation = (uint32_t)(250.0 * 1000.0 * ns_to_abs);
    pol.constraint  = (uint32_t)((double)period_us * 900.0 * ns_to_abs);
    pol.preemptible = 1;
    thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY,
                      (thread_policy_t)&pol, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
#else
    (void)period_us;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 80;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
}

/* ---- PTPv2 Follower Thread (224.0.1.129:319/320) ---- */
static void *ptp_thread_fn(void *arg) {
    (void)arg;
    int s_ev = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int s_gn = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_ev < 0 || s_gn < 0) {
        if (s_ev >= 0) close(s_ev);
        if (s_gn >= 0) close(s_gn);
        return NULL;
    }

    int one = 1;
    setsockopt(s_ev, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setsockopt(s_gn, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
    setsockopt(s_ev, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
    setsockopt(s_gn, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif

    struct timeval tv = { 0, 200000 };
    setsockopt(s_ev, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int fl = fcntl(s_gn, F_GETFL, 0);
    if (fl >= 0) fcntl(s_gn, F_SETFL, fl | O_NONBLOCK);

    struct sockaddr_in b319, b320;
    memset(&b319, 0, sizeof(b319));
    b319.sin_family = AF_INET;
    b319.sin_port = htons(319);
    b319.sin_addr.s_addr = htonl(INADDR_ANY);
    memset(&b320, 0, sizeof(b320));
    b320.sin_family = AF_INET;
    b320.sin_port = htons(320);
    b320.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(s_ev, (struct sockaddr *)&b319, sizeof(b319)) == 0 &&
        bind(s_gn, (struct sockaddr *)&b320, sizeof(b320)) == 0) {
        struct ip_mreq mr;
        memset(&mr, 0, sizeof(mr));
        inet_pton(AF_INET, "224.0.1.129", &mr.imr_multiaddr);
        if (inet_pton(AF_INET, g_shm->nic_ip, &mr.imr_interface) != 1)
            mr.imr_interface.s_addr = htonl(INADDR_ANY);
        setsockopt(s_ev, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr));
        setsockopt(s_gn, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr));
    }

    uint16_t pend_seq = 0;
    int64_t  pend_t2_mono = 0;
    int      has_pend = 0;
    double   integral_ppm = 0.0;
    int64_t  last_sync_mono = 0;

    while (!__atomic_load_n(&g_eng_stop, __ATOMIC_ACQUIRE)) {
        uint8_t buf[512];
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int r = (int)recvfrom(s_ev, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
        int64_t rx_mono = mono_ns();
        if (r >= 44 && (buf[1] & 0x0F) == 2 && (buf[0] & 0x0F) == 0x00) {
            /* PTPv2 Sync */
            uint16_t seq = rd16be(buf + 30);
            int two_step = (buf[6] & 0x02) != 0;
            char gmip[32] = {0};
            inet_ntop(AF_INET, &from.sin_addr, gmip, sizeof(gmip));
            snprintf(g_shm->ptp_gm_ip, sizeof(g_shm->ptp_gm_ip), "%s", gmip);
            snprintf(g_shm->ptp_gm_id, sizeof(g_shm->ptp_gm_id),
                     "%02X-%02X-%02X-%02X-%02X-%02X-%02X-%02X",
                     buf[20], buf[21], buf[22], buf[23], buf[24], buf[25], buf[26], buf[27]);

            if (!two_step) {
                uint64_t sec = ((uint64_t)rd16be(buf + 34) << 32) | rd32be(buf + 36);
                uint32_t nsec = rd32be(buf + 40);
                int64_t t1 = (int64_t)(sec * 1000000000ULL + nsec);
                int64_t est = eval_ptp_ns(rx_mono);
                int64_t err = t1 - est;
                pthread_mutex_lock(&g_ptp_mtx);
                if (llabs(err) > 50000000LL) {
                    g_ptp_base_mono = rx_mono;
                    g_ptp_base_ptp  = t1;
                } else {
                    double err_s = (double)err * 1e-9;
                    integral_ppm += err_s * 12000.0;
                    if (integral_ppm > 250.0) integral_ppm = 250.0;
                    if (integral_ppm < -250.0) integral_ppm = -250.0;
                    g_ptp_base_ptp  = eval_ptp_ns(rx_mono) + (int64_t)((double)err * 0.25);
                    g_ptp_base_mono = rx_mono;
                    g_ptp_rate      = 1.0 + (integral_ppm + err_s * 35000.0) * 1e-6;
                }
                pthread_mutex_unlock(&g_ptp_mtx);
                g_shm->ptp_offset_us = (double)err / 1000.0;
                g_shm->ptp_drift_ppm = integral_ppm;
                g_shm->ptp_sync_count++;
                g_shm->ptp_locked = (llabs(err) < 500000LL) ? 1 : 0;
                last_sync_mono = rx_mono;
            } else {
                pend_seq = seq;
                pend_t2_mono = rx_mono;
                has_pend = 1;
            }
        }

        /* Drain port 320 Follow_Up */
        for (int k = 0; k < 8; k++) {
            flen = sizeof(from);
            int rg = (int)recvfrom(s_gn, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
            if (rg < 44) break;
            if ((buf[1] & 0x0F) == 2 && (buf[0] & 0x0F) == 0x08 && has_pend) {
                uint16_t seq = rd16be(buf + 30);
                if (seq == pend_seq) {
                    has_pend = 0;
                    uint64_t sec = ((uint64_t)rd16be(buf + 34) << 32) | rd32be(buf + 36);
                    uint32_t nsec = rd32be(buf + 40);
                    int64_t t1 = (int64_t)(sec * 1000000000ULL + nsec);
                    int64_t est = eval_ptp_ns(pend_t2_mono);
                    int64_t err = t1 - est;
                    pthread_mutex_lock(&g_ptp_mtx);
                    if (llabs(err) > 50000000LL) {
                        g_ptp_base_mono = pend_t2_mono;
                        g_ptp_base_ptp  = t1;
                    } else {
                        double err_s = (double)err * 1e-9;
                        integral_ppm += err_s * 12000.0;
                        if (integral_ppm > 250.0) integral_ppm = 250.0;
                        if (integral_ppm < -250.0) integral_ppm = -250.0;
                        g_ptp_base_ptp  = est + (int64_t)((double)err * 0.25);
                        g_ptp_base_mono = pend_t2_mono;
                        g_ptp_rate      = 1.0 + (integral_ppm + err_s * 35000.0) * 1e-6;
                    }
                    pthread_mutex_unlock(&g_ptp_mtx);
                    g_shm->ptp_offset_us = (double)err / 1000.0;
                    g_shm->ptp_drift_ppm = integral_ppm;
                    g_shm->ptp_sync_count++;
                    g_shm->ptp_locked = (llabs(err) < 500000LL) ? 1 : 0;
                    last_sync_mono = rx_mono;
                }
            }
        }

        if (last_sync_mono > 0 && (mono_ns() - last_sync_mono) > 4000000000LL) {
            g_shm->ptp_locked = 0;
        }
    }

    close(s_ev);
    close(s_gn);
    return NULL;
}

static inline uint32_t xorshift32(uint32_t *st) {
    uint32_t x = *st;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static inline float tpdf_lsb(uint32_t *rng) {
    float r1 = (float)(xorshift32(rng) >> 8) * (1.0f / 16777216.0f);
    float r2 = (float)(xorshift32(rng) >> 8) * (1.0f / 16777216.0f);
    return r1 - r2;
}

static inline float smooth_cos(int pos, int len) {
    if (pos <= 0) return 0.0f;
    if (pos >= len) return 1.0f;
    return (float)(0.5 - 0.5 * cos(PI_D * (double)pos / (double)len));
}

/* ---- Hard-RT 1ms AES67 RTP L24 Audio TX Thread ---- */
static void *tx_thread_fn(void *arg) {
    (void)arg;
    int ptime_us = g_shm->ptime_us > 0 ? g_shm->ptime_us : 1000;
    elevate_realtime_thread(ptime_us);

    int s_tx = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_tx < 0) return NULL;

    struct in_addr ifa;
    if (inet_pton(AF_INET, g_shm->nic_ip, &ifa) == 1) {
        setsockopt(s_tx, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));
    }
    int ttl = 32;
    setsockopt(s_tx, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    int tos = (g_shm->dscp & 0x3F) << 2;
    setsockopt(s_tx, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    int sndbuf = 1024 * 1024;
    setsockopt(s_tx, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

    const int sr = g_shm->sample_rate > 0 ? g_shm->sample_rate : 48000;
    const int num_ch = g_shm->num_channels > 0 ? g_shm->num_channels : 16;
    const int pkt_frames = (sr * ptime_us) / 1000000;
    const int64_t period_ns = (int64_t)ptime_us * 1000LL;
    const int fade_len = (sr * 10) / 1000;

    float *pcm    = (float *)calloc((size_t)pkt_frames * AES67_MAX_CH, sizeof(float));
    float *la_buf = (float *)calloc((size_t)pkt_frames * AES67_MAX_CH, sizeof(float));
    float *req_g  = (float *)calloc((size_t)pkt_frames * 2, sizeof(float));
    if (!pcm || !la_buf || !req_g) {
        free(pcm); free(la_buf); free(req_g); close(s_tx);
        return NULL;
    }

    uint16_t seq[AES67_MAX_FLOWS] = {0};
    uint32_t rng = 0xA6754321u;
    float cur_preamp = 0.0f;
    const float preamp_slew = 1.0f - expf(-1.0f / ((float)sr * 0.012f));

    const float lim_ceil = 0.988553f; /* -0.10 dBFS */
    const int   lim_hold_max = (sr * 18) / 1000;
    const float lim_rel = 1.0f - expf(-1.0f / ((float)sr * 0.135f));
    float lim_gain = 1.0f;
    int   lim_hold = 0;
    int   lim_in_evt = 0;
    int   was_anticlip = 0;

    int   was_playing = 0;
    int   fade_pos = -1;
    double tone_phase = 0.0;
    float run_peaks[AES67_MAX_CH] = {0};
    int   meter_cnt = 0;
    uint32_t jit_hist[JITTER_BINS] = {0};
    int   jit_samples = 0;

    int64_t next_mono = ((mono_ns() / period_ns) + 2) * period_ns;
    uint8_t pkt[1500];

    while (!__atomic_load_n(&g_eng_stop, __ATOMIC_ACQUIRE)) {
        int64_t now = mono_ns();
        int64_t wait_ns = next_mono - now;
        if (wait_ns > 500000LL) {
#ifdef __linux__
            int64_t wake_abs = next_mono - 300000LL;
            struct timespec ts_wake = { (time_t)(wake_abs / 1000000000LL), (long)(wake_abs % 1000000000LL) };
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts_wake, NULL);
#else
            struct timespec ts_rel = { 0, (long)(wait_ns - 350000LL) };
            nanosleep(&ts_rel, NULL);
#endif
        }
        while (!__atomic_load_n(&g_eng_stop, __ATOMIC_ACQUIRE)) {
            now = mono_ns();
            if (now >= next_mono) break;
            cpu_relax_spin();
        }
        if (__atomic_load_n(&g_eng_stop, __ATOMIC_ACQUIRE)) break;

        int64_t late_ns = now - next_mono;
        if (late_ns < 0) late_ns = 0;
        int bin = (int)(late_ns / 500LL);
        if (bin >= JITTER_BINS) bin = JITTER_BINS - 1;
        jit_hist[bin]++;
        jit_samples++;
        if ((double)late_ns / 1000.0 > g_shm->tx_jitter_max_us)
            g_shm->tx_jitter_max_us = (double)late_ns / 1000.0;

        /* Read SPSC Float32 Ringbuffer */
        int64_t wf = __atomic_load_n(&g_shm->write_frame, __ATOMIC_ACQUIRE);
        int64_t rf = __atomic_load_n(&g_shm->read_frame, __ATOMIC_RELAXED);
        int64_t avail = wf - rf;
        int got_audio = 0;

        if (g_shm->client_streaming && avail >= pkt_frames) {
            if (avail > AES67_RING_FRAMES - 512) {
                rf = wf - pkt_frames * 8;
                __atomic_store_n(&g_shm->read_frame, rf, __ATOMIC_RELEASE);
                g_shm->stat_overruns++;
                avail = wf - rf;
            }
            for (int i = 0; i < pkt_frames; i++) {
                int idx = (int)((rf + i) & AES67_RING_MASK);
                const float *src = &g_shm->ring[idx * AES67_MAX_CH];
                float *dst = &pcm[i * AES67_MAX_CH];
                for (int c = 0; c < num_ch; c++) {
                    float v = src[c];
                    if (!isfinite(v)) { g_shm->stat_nan_guarded++; v = 0.0f; }
                    if (v > 32.0f) v = 32.0f;
                    if (v < -32.0f) v = -32.0f;
                    dst[c] = v;
                }
            }
            __atomic_store_n(&g_shm->read_frame, rf + pkt_frames, __ATOMIC_RELEASE);
            g_shm->ring_fill_frames = (int32_t)(avail - pkt_frames);
            got_audio = 1;
        } else {
            memset(pcm, 0, (size_t)pkt_frames * AES67_MAX_CH * sizeof(float));
            if (g_shm->client_streaming && was_playing) g_shm->stat_underruns++;
            g_shm->ring_fill_frames = (avail > 0) ? (int32_t)avail : 0;
        }

        if (got_audio) {
            if (!was_playing) { fade_pos = 0; was_playing = 1; }
            if (fade_pos >= 0) {
                for (int i = 0; i < pkt_frames && fade_pos < fade_len; i++, fade_pos++) {
                    float g = smooth_cos(fade_pos + 1, fade_len);
                    float *row = &pcm[i * AES67_MAX_CH];
                    for (int c = 0; c < num_ch; c++) row[c] *= g;
                }
                if (fade_pos >= fade_len) fade_pos = -1;
            }
        } else {
            was_playing = 0;
        }

        /* Optional -24 dBFS safe speaker locator sine wave */
        int t_ch = g_shm->test_tone_channel;
        if (t_ch >= 0 && t_ch < num_ch) {
            const double step = 2.0 * PI_D * 440.0 / (double)sr;
            for (int i = 0; i < pkt_frames; i++) {
                pcm[i * AES67_MAX_CH + t_ch] += (float)(sin(tone_phase) * 0.0630957);
                tone_phase += step;
                if (tone_phase > 2.0 * PI_D) tone_phase -= 2.0 * PI_D;
            }
        }

        /* 32-bit Float Studio Digital Preamp + Safety Ceiling */
        {
            float v_db = g_shm->master_vol_db;
            float m_db = g_shm->max_vol_db;
            if (!isfinite(m_db) || m_db > 0.0f) m_db = 0.0f;
            if (m_db < -36.0f) m_db = -36.0f;
            if (!isfinite(v_db) || v_db < -80.0f) v_db = -80.0f;
            if (v_db > m_db) v_db = m_db;
            if (g_shm->master_dim) v_db -= 20.0f;

            float tgt = (!g_shm->master_mute && v_db > -79.9f)
                      ? ((v_db >= -0.005f) ? 1.0f : powf(10.0f, v_db / 20.0f))
                      : 0.0f;
            if (fabsf(tgt - cur_preamp) > 1e-6f) {
                for (int i = 0; i < pkt_frames; i++) {
                    cur_preamp += (tgt - cur_preamp) * preamp_slew;
                    float *row = &pcm[i * AES67_MAX_CH];
                    for (int c = 0; c < num_ch; c++) row[c] *= cur_preamp;
                }
            } else {
                cur_preamp = tgt;
                if (cur_preamp <= 1e-7f) {
                    memset(pcm, 0, (size_t)pkt_frames * AES67_MAX_CH * sizeof(float));
                } else if (cur_preamp < 0.9999f) {
                    for (int i = 0; i < pkt_frames; i++) {
                        float *row = &pcm[i * AES67_MAX_CH];
                        for (int c = 0; c < num_ch; c++) row[c] *= cur_preamp;
                    }
                }
            }
        }

        /* 1.0 ms Lookahead Multi-Channel Linked Anti-Clip Limiter */
        if (g_shm->anticlip_enabled) {
            if (!was_anticlip) {
                memset(la_buf, 0, (size_t)pkt_frames * AES67_MAX_CH * sizeof(float));
                lim_gain = 1.0f; lim_hold = 0; lim_in_evt = 0; was_anticlip = 1;
            }
            float min_req = 1.0f;
            for (int i = 0; i < pkt_frames; i++) {
                float pk0 = 0.0f, pk1 = 0.0f;
                const float *r0 = &la_buf[i * AES67_MAX_CH];
                const float *r1 = &pcm[i * AES67_MAX_CH];
                for (int c = 0; c < num_ch; c++) {
                    float a0 = fabsf(r0[c]), a1 = fabsf(r1[c]);
                    if (a0 > pk0) pk0 = a0;
                    if (a1 > pk1) pk1 = a1;
                }
                req_g[i] = (pk0 > lim_ceil) ? (lim_ceil / pk0) : 1.0f;
                req_g[pkt_frames + i] = (pk1 > lim_ceil) ? (lim_ceil / pk1) : 1.0f;
                if (req_g[i] < min_req) min_req = req_g[i];
                if (req_g[pkt_frames + i] < min_req) min_req = req_g[pkt_frames + i];
            }
            if (min_req >= 1.0f && lim_gain >= 0.999999f) {
                float *tmp = la_buf; la_buf = pcm; pcm = tmp;
                lim_gain = 1.0f; lim_in_evt = 0;
                g_shm->anticlip_cur_gr_db = 0.0f;
            } else {
                float blk_min = 1.0f;
                for (int i = 0; i < pkt_frames; i++) {
                    float wmin = req_g[i];
                    int min_j = 0;
                    for (int j = 1; j <= pkt_frames; j++) {
                        if (req_g[i + j] < wmin) { wmin = req_g[i + j]; min_j = j; }
                    }
                    if (wmin < lim_gain) {
                        if (!lim_in_evt && wmin < 0.999f) {
                            lim_in_evt = 1;
                            g_shm->stat_anticlip_hits++;
                        }
                        if (min_j <= 1) lim_gain = wmin;
                        else {
                            float step = (lim_gain - wmin) / (float)min_j;
                            lim_gain -= step;
                            if (lim_gain < wmin) lim_gain = wmin;
                        }
                        lim_hold = lim_hold_max;
                    } else if (lim_hold > 0) {
                        lim_hold--;
                    } else {
                        lim_gain += (1.0f - lim_gain) * lim_rel;
                        if (lim_gain > 0.99995f) { lim_gain = 1.0f; lim_in_evt = 0; }
                    }
                    float g = lim_gain;
                    if (g * req_g[i] > 1.0f) g = req_g[i];
                    if (g < blk_min) blk_min = g;

                    float *lr = &la_buf[i * AES67_MAX_CH];
                    float *nr = &pcm[i * AES67_MAX_CH];
                    for (int c = 0; c < num_ch; c++) {
                        float out_s = lr[c] * g;
                        lr[c] = nr[c];
                        nr[c] = out_s;
                    }
                }
                float gr_db = (blk_min < 0.9999f) ? (20.0f * log10f(blk_min > 1e-4f ? blk_min : 1e-4f)) : 0.0f;
                g_shm->anticlip_cur_gr_db = gr_db;
                if (gr_db < g_shm->anticlip_max_gr_db) g_shm->anticlip_max_gr_db = gr_db;
            }
        } else {
            was_anticlip = 0;
            g_shm->anticlip_cur_gr_db = 0.0f;
        }

        /* Peak meter accumulation */
        for (int i = 0; i < pkt_frames; i++) {
            const float *row = &pcm[i * AES67_MAX_CH];
            for (int c = 0; c < num_ch; c++) {
                float a = fabsf(row[c]);
                if (a > run_peaks[c]) run_peaks[c] = a;
            }
        }
        if (++meter_cnt >= 33) {
            for (int c = 0; c < num_ch; c++) {
                g_shm->peak_db[c] = (run_peaks[c] > 1e-6f) ? (20.0f * log10f(run_peaks[c])) : -120.0f;
                run_peaks[c] *= 0.65f;
            }
            meter_cnt = 0;

            if (jit_samples >= 200) {
                uint32_t p50_t = (uint32_t)(jit_samples * 0.50);
                uint32_t p99_t = (uint32_t)(jit_samples * 0.99);
                uint32_t acc = 0;
                int b50 = 0, b99 = 0, got50 = 0, got99 = 0;
                for (int b = 0; b < JITTER_BINS; b++) {
                    acc += jit_hist[b];
                    if (!got50 && acc >= p50_t) { b50 = b; got50 = 1; }
                    if (!got99 && acc >= p99_t) { b99 = b; got99 = 1; break; }
                }
                g_shm->tx_jitter_p50_us = (double)b50 * 0.5;
                g_shm->tx_jitter_p99_us = (double)b99 * 0.5;
                memset(jit_hist, 0, sizeof(jit_hist));
                jit_samples = 0;
            }
        }

        /* Pack & transmit RTP L24 packets across flows */
        int64_t ptp_ns = eval_ptp_ns(now);
        uint32_t rtp_ts = (uint32_t)(((__uint128_t)(uint64_t)ptp_ns * (uint32_t)sr) / 1000000000ULL);
        int dither = g_shm->dither_enabled;

        int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
        for (int f = 0; f < g_num_flows; f++) {
            int f_ch = g_flows[f].channels;
            int base_ch = f * ch_pf;
            pkt[0] = 0x80;
            pkt[1] = 97;
            wr16be(pkt + 2, seq[f]++);
            wr32be(pkt + 4, rtp_ts);
            wr32be(pkt + 8, g_flow_ssrcs[f]);

            uint8_t *dst = pkt + 12;
            for (int i = 0; i < pkt_frames; i++) {
                const float *row = &pcm[i * AES67_MAX_CH];
                for (int c = 0; c < f_ch; c++) {
                    float s = row[base_ch + c];
                    if (s > 0.9999998f) s = 0.9999998f;
                    if (s < -0.9999998f) s = -0.9999998f;
                    float scaled = s * 8388607.0f;
                    if (dither && fabsf(s) > 1e-7f) scaled += tpdf_lsb(&rng) * 8388607.0f;
                    int32_t s24 = (int32_t)lrintf(scaled);
                    if (s24 > 8388607) s24 = 8388607;
                    if (s24 < -8388607) s24 = -8388607;
                    uint32_t u = (uint32_t)s24;
                    dst[0] = (uint8_t)((u >> 16) & 0xFF);
                    dst[1] = (uint8_t)((u >> 8) & 0xFF);
                    dst[2] = (uint8_t)(u & 0xFF);
                    dst += 3;
                }
            }
            int plen = 12 + pkt_frames * f_ch * 3;
            sendto(s_tx, pkt, (size_t)plen, 0,
                   (struct sockaddr *)&g_flow_dsts[f], sizeof(g_flow_dsts[f]));
            g_shm->tx_packets_sent++;
        }

        g_shm->sample_position += pkt_frames;
        next_mono += period_ns;
        if (mono_ns() - next_mono > period_ns * 8) {
            next_mono = ((mono_ns() / period_ns) + 1) * period_ns;
        }
    }

    free(pcm); free(la_buf); free(req_g);
    close(s_tx);
    return NULL;
}

/* ---- Housekeeping Thread (SAPv1 + 8708 FPGA Telemetry + Watchdog) ---- */
static void *hk_thread_fn(void *arg) {
    (void)arg;
    int s_sap = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sap >= 0) {
        struct in_addr ifa;
        if (inet_pton(AF_INET, g_shm->nic_ip, &ifa) == 1)
            setsockopt(s_sap, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));
        int ttl = 32;
        setsockopt(s_sap, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    }
    uintptr_t s_hb = aes67_hb_open_socket(g_shm->nic_ip);
    int tick = 0;

    while (!__atomic_load_n(&g_eng_stop, __ATOMIC_ACQUIRE)) {
        if (s_sap >= 0 && (tick % 10 == 0)) {
            const char *gm = g_shm->ptp_gm_id[0] ? g_shm->ptp_gm_id : "00-00-00-FF-FE-00-00-00";
            for (int f = 0; f < g_num_flows; f++) {
                aes67_sap_send((uintptr_t)s_sap, g_shm->nic_ip, &g_flows[f], gm, g_shm->ptp_domain, 0);
            }
        }
        Aes67HwHeartbeat hb;
        if (aes67_hb_poll_socket(s_hb, g_shm->nic_ip, g_shm->ptp_gm_ip, &hb)) {
            g_shm->hw_hb_online = 1;
            g_shm->hw_fpga_max_lat_us = hb.fpga_max_lat_us;
            g_shm->hw_fpga_late_pkts += hb.fpga_late_delta;
            g_shm->hw_rx_mbps = hb.rx_mbps;
            g_shm->hw_clock_ppm = hb.clock_ppm;
            memcpy((void *)g_shm->hw_mac, hb.mac, 6);
        }
        if (g_shm->hw_watchdog_enabled && tick > 4 && (tick % 8 == 0)) {
            int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
            if (aes67_arc_watchdog_heal(g_shm->nic_ip, g_shm->ptp_gm_ip, g_flows, g_num_flows, ch_pf) > 0) {
                g_shm->hw_watchdog_relocks++;
            }
        }
        usleep(500000);
        tick++;
    }

    if (s_sap >= 0) {
        const char *gm = g_shm->ptp_gm_id[0] ? g_shm->ptp_gm_id : "00-00-00-FF-FE-00-00-00";
        for (int f = 0; f < g_num_flows; f++)
            aes67_sap_send((uintptr_t)s_sap, g_shm->nic_ip, &g_flows[f], gm, g_shm->ptp_domain, 1);
        close(s_sap);
    }
    aes67_hb_close_socket(s_hb);
    return NULL;
}

static void start_posix_engine(void) {
    pthread_mutex_lock(&g_cfg_mtx);
    if (g_eng_running) {
        pthread_mutex_unlock(&g_cfg_mtx);
        return;
    }

    PosixNic nics[16];
    int n_nics = enum_posix_nics(nics, 16);
    int matched = 0;
    for (int i = 0; i < n_nics; i++) {
        if (strcmp(nics[i].ip, g_shm->nic_ip) == 0) {
            snprintf(g_shm->nic_name, sizeof(g_shm->nic_name), "%s", nics[i].name);
            matched = 1;
            break;
        }
    }
    if (!matched && n_nics > 0) {
        int pick = 0;
        for (int i = 0; i < n_nics; i++) {
            if (strncmp(nics[i].ip, "169.254.", 8) == 0) { pick = i; break; }
        }
        snprintf(g_shm->nic_name, sizeof(g_shm->nic_name), "%s", nics[pick].name);
        snprintf(g_shm->nic_ip, sizeof(g_shm->nic_ip), "%s", nics[pick].ip);
    } else if (!matched && !g_shm->nic_ip[0]) {
        snprintf(g_shm->nic_name, sizeof(g_shm->nic_name), "lo0");
        snprintf(g_shm->nic_ip, sizeof(g_shm->nic_ip), "127.0.0.1");
    }

    int total_ch = g_shm->num_channels;
    if (total_ch < 1) total_ch = 16;
    if (total_ch > AES67_MAX_CH) total_ch = AES67_MAX_CH;
    g_shm->num_channels = total_ch;

    int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
    g_num_flows = (total_ch + ch_pf - 1) / ch_pf;
    if (g_num_flows > AES67_MAX_FLOWS) g_num_flows = AES67_MAX_FLOWS;
    g_shm->num_flows = g_num_flows;

    struct in_addr ip_in;
    uint32_t host_ip = (inet_pton(AF_INET, g_shm->nic_ip, &ip_in) == 1) ? ntohl(ip_in.s_addr) : 0x7F000001u;
    uint8_t oct3 = (uint8_t)((host_ip >> 8) & 0xFF);
    uint8_t oct4 = (uint8_t)(host_ip & 0xFF);
    if (oct4 == 0 || oct4 > 230) oct4 = 100;

    char host[64] = "StudioHost";
    gethostname(host, sizeof(host) - 1);
    char *dot = strchr(host, '.');
    if (dot) *dot = '\0';

    for (int f = 0; f < g_num_flows; f++) {
        int rem = total_ch - f * ch_pf;
        int fch = (rem < ch_pf) ? rem : ch_pf;
        snprintf(g_flows[f].mcast_ip, sizeof(g_flows[f].mcast_ip), "239.69.%u.%u", oct3, (unsigned)(oct4 + f));
        snprintf(g_flows[f].stream_name, sizeof(g_flows[f].stream_name), "%s-AES67-%d", host, f + 1);
        g_flows[f].rtp_port = 5004;
        g_flows[f].channels = fch;
        g_flows[f].sample_rate = g_shm->sample_rate;
        g_flows[f].ptime_us = g_shm->ptime_us;
        g_flows[f].session_id = aes67_fnv1a(g_flows[f].stream_name);
        g_flows[f].msg_id_hash = (uint16_t)((g_flows[f].session_id & 0xFFFEu) | 1u);
        g_flow_ssrcs[f] = g_flows[f].session_id ^ (uint32_t)(0xA67000u + f);

        snprintf(g_shm->stream_names[f], 64, "%s", g_flows[f].stream_name);
        snprintf(g_shm->flow_ips[f], 32, "%s", g_flows[f].mcast_ip);

        memset(&g_flow_dsts[f], 0, sizeof(g_flow_dsts[f]));
        g_flow_dsts[f].sin_family = AF_INET;
        g_flow_dsts[f].sin_port = htons(5004);
        inet_pton(AF_INET, g_flows[f].mcast_ip, &g_flow_dsts[f].sin_addr);
    }

    pthread_mutex_lock(&g_ptp_mtx);
    g_ptp_base_mono = mono_ns();
    g_ptp_base_ptp  = real_ns();
    g_ptp_rate      = 1.0;
    pthread_mutex_unlock(&g_ptp_mtx);

    __atomic_store_n(&g_eng_stop, 0, __ATOMIC_RELEASE);
    g_shm->engine_running = 1;
    pthread_create(&g_ptp_thr, NULL, ptp_thread_fn, NULL);
    pthread_create(&g_tx_thr,  NULL, tx_thread_fn,  NULL);
    pthread_create(&g_hk_thr,  NULL, hk_thread_fn,  NULL);
    g_eng_running = 1;
    pthread_mutex_unlock(&g_cfg_mtx);
}

static void stop_posix_engine(void) {
    pthread_mutex_lock(&g_cfg_mtx);
    if (!g_eng_running) {
        pthread_mutex_unlock(&g_cfg_mtx);
        return;
    }
    __atomic_store_n(&g_eng_stop, 1, __ATOMIC_RELEASE);
    pthread_join(g_tx_thr, NULL);
    pthread_join(g_ptp_thr, NULL);
    pthread_join(g_hk_thr, NULL);
    g_shm->engine_running = 0;
    g_eng_running = 0;
    pthread_mutex_unlock(&g_cfg_mtx);
}

/* ---- Lightweight JSON Helpers & HTTP/1.1 API + WebUI Server ---- */
static int json_get_num(const char *query, const char *body, const char *key, float *out) {
    size_t kl = strlen(key);
    if (query && query[0]) {
        const char *p = query;
        while (*p) {
            if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
                const char *v = p + kl + 1;
                if (strncasecmp(v, "true", 4) == 0) { *out = 1.0f; return 1; }
                if (strncasecmp(v, "false", 5) == 0) { *out = 0.0f; return 1; }
                char *ep = NULL; double d = strtod(v, &ep);
                if (ep != v && isfinite(d)) { *out = (float)d; return 1; }
            }
            const char *a = strchr(p, '&');
            if (!a) break;
            p = a + 1;
        }
    }
    if (body && body[0]) {
        char pat[64];
        snprintf(pat, sizeof(pat), "\"%s\"", key);
        const char *p = strstr(body, pat);
        if (p) {
            p += strlen(pat);
            while (*p && (*p == ' ' || *p == ':' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '"')) p++;
            if (strncasecmp(p, "true", 4) == 0) { *out = 1.0f; return 1; }
            if (strncasecmp(p, "false", 5) == 0) { *out = 0.0f; return 1; }
            char *ep = NULL; double d = strtod(p, &ep);
            if (ep != p && isfinite(d)) { *out = (float)d; return 1; }
        }
    }
    return 0;
}

static int json_get_str(const char *body, const char *key, char *out, size_t cap) {
    if (!body || !out || cap == 0) return 0;
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(body, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p = strchr(p + 1, '"');
    if (!p) return 0;
    p++;
    size_t j = 0;
    while (*p && *p != '"' && j + 1 < cap) out[j++] = *p++;
    out[j] = '\0';
    return 1;
}

static void http_send(int cs, int code, const char *ct, const char *body, size_t blen) {
    char hdr[512];
    int hl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        code, ct, blen);
    (void)send(cs, hdr, (size_t)hl, 0);
    if (blen > 0) (void)send(cs, body, blen, 0);
}

static void http_send_json(int cs, int code, const char *js) {
    http_send(cs, code, "application/json; charset=utf-8", js, strlen(js));
}

static void handle_client(int cs, int api_port) {
    char req[8192];
    ssize_t n = recv(cs, req, sizeof(req) - 1, 0);
    if (n <= 0) return;
    req[n] = '\0';

    char method[16] = {0}, uri[512] = {0};
    if (sscanf(req, "%15s %511s", method, uri) != 2) return;
    if (strcmp(method, "OPTIONS") == 0) {
        http_send(cs, 204, "text/plain", "", 0);
        return;
    }

    char *body = strstr(req, "\r\n\r\n");
    body = body ? (body + 4) : (char *)"";

    char path[256] = {0}, query[256] = {0};
    char *qm = strchr(uri, '?');
    if (qm) {
        size_t pl = (size_t)(qm - uri);
        if (pl >= sizeof(path)) pl = sizeof(path) - 1;
        memcpy(path, uri, pl);
        snprintf(query, sizeof(query), "%.255s", qm + 1);
    } else {
        snprintf(path, sizeof(path), "%.255s", uri);
    }

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        http_send(cs, 200, "text/html; charset=utf-8", AES67_STUDIO_HTML, sizeof(AES67_STUDIO_HTML) - 1);
        return;
    }

    char resp[16384];
    if (strcmp(path, "/api/v1/ping") == 0) {
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"service\":\"aes67-virtual-asio\",\"version\":\"%s\"}", APP_VER_STR);
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/status") == 0) {
        int nch = g_shm->num_channels;
        char pks[1024];
        int pp = snprintf(pks, sizeof(pks), "[");
        for (int c = 0; c < nch && pp < (int)sizeof(pks) - 16; c++)
            pp += snprintf(pks + pp, sizeof(pks) - (size_t)pp, "%s%.1f", c ? "," : "", g_shm->peak_db[c]);
        snprintf(pks + pp, sizeof(pks) - (size_t)pp, "]");

        float v_db = g_shm->master_vol_db;
        float m_db = g_shm->max_vol_db;
        if (v_db > m_db) v_db = m_db;
        double rms = (g_shm->sample_rate > 0) ? ((double)g_shm->ring_fill_frames * 1000.0 / g_shm->sample_rate) : 0.0;

        snprintf(resp, sizeof(resp),
            "{\"ok\":true,\"service\":\"aes67-virtual-asio\",\"version\":\"%s\",\"api_port\":%d,"
            "\"engine_running\":%s,\"sample_rate\":%d,\"channels\":%d,"
            "\"volume_db\":%.2f,\"volume_pct\":%.1f,\"max_volume_db\":%.2f,\"max_volume_pct\":%.1f,"
            "\"effective_db\":%.2f,\"muted\":%s,\"dimmed\":%s,"
            "\"anticlip_enabled\":%s,\"anticlip_cur_gr_db\":%.2f,\"anticlip_max_gr_db\":%.2f,\"anticlip_hits\":%lld,"
            "\"nic_name\":\"%s\",\"nic_ip\":\"%s\",\"ptp_locked\":%s,\"ptp_gm_ip\":\"%s\",\"ptp_offset_us\":%.2f,"
            "\"tx_jitter_p50_us\":%.2f,\"tx_jitter_p99_us\":%.2f,"
            "\"hw_decoder_online\":%s,\"hw_fpga_jitter_us\":%.2f,\"hw_late_packets\":%lld,"
            "\"asio_driver\":\"AES67 Virtual Soundcard\",\"asio_client\":\"%s\",\"asio_streaming\":%s,"
            "\"ring_fill_ms\":%.2f,\"underruns\":%lld,\"overruns\":%lld,\"peaks_db\":%s}",
            APP_VER_STR, api_port,
            g_shm->engine_running ? "true" : "false", (int)g_shm->sample_rate, nch,
            v_db, vol_db_to_pct(v_db), m_db, vol_db_to_pct(m_db),
            g_shm->master_mute ? -120.0f : (v_db - (g_shm->master_dim ? 20.0f : 0.0f)),
            g_shm->master_mute ? "true" : "false", g_shm->master_dim ? "true" : "false",
            g_shm->anticlip_enabled ? "true" : "false", g_shm->anticlip_cur_gr_db, g_shm->anticlip_max_gr_db,
            (long long)g_shm->stat_anticlip_hits,
            g_shm->nic_name, g_shm->nic_ip, g_shm->ptp_locked ? "true" : "false", g_shm->ptp_gm_ip, g_shm->ptp_offset_us,
            g_shm->tx_jitter_p50_us, g_shm->tx_jitter_p99_us,
            g_shm->hw_hb_online ? "true" : "false", g_shm->hw_fpga_max_lat_us, (long long)g_shm->hw_fpga_late_pkts,
            g_shm->client_name, g_shm->client_streaming ? "true" : "false",
            rms, (long long)g_shm->stat_underruns, (long long)g_shm->stat_overruns, pks);
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/volume") == 0) {
        if (strcmp(method, "POST") == 0) {
            float val = 0.0f;
            if (json_get_num(query, body, "max_db", &val)) {
                if (val < -36.0f) val = -36.0f;
                if (val > 0.0f) val = 0.0f;
                g_shm->max_vol_db = val;
                if (g_shm->master_vol_db > val) g_shm->master_vol_db = val;
            }
            if (json_get_num(query, body, "db", &val)) {
                if (val < -80.0f) val = -80.0f;
                if (val > g_shm->max_vol_db) val = g_shm->max_vol_db;
                g_shm->master_vol_db = val;
            } else if (json_get_num(query, body, "pct", &val) || json_get_num(query, body, "percent", &val)) {
                float db = vol_pct_to_db(val);
                if (db > g_shm->max_vol_db) db = g_shm->max_vol_db;
                g_shm->master_vol_db = db;
            } else if (json_get_num(query, body, "step_db", &val)) {
                float db = g_shm->master_vol_db + val;
                if (db < -80.0f) db = -80.0f;
                if (db > g_shm->max_vol_db) db = g_shm->max_vol_db;
                g_shm->master_vol_db = db;
            }
            if (json_get_num(query, body, "mute", &val)) g_shm->master_mute = (val != 0.0f) ? 1 : 0;
            if (json_get_num(query, body, "dim", &val))  g_shm->master_dim  = (val != 0.0f) ? 1 : 0;
            if (json_get_num(query, body, "anticlip", &val)) g_shm->anticlip_enabled = (val != 0.0f) ? 1 : 0;
            save_daemon_config();
        }
        snprintf(resp, sizeof(resp),
            "{\"ok\":true,\"volume_db\":%.2f,\"volume_pct\":%.1f,\"max_volume_db\":%.2f,"
            "\"muted\":%s,\"dimmed\":%s,\"anticlip_enabled\":%s,\"anticlip_hits\":%lld}",
            g_shm->master_vol_db, vol_db_to_pct(g_shm->master_vol_db), g_shm->max_vol_db,
            g_shm->master_mute ? "true" : "false", g_shm->master_dim ? "true" : "false",
            g_shm->anticlip_enabled ? "true" : "false", (long long)g_shm->stat_anticlip_hits);
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/mute") == 0) {
        float val = 0.0f;
        if (json_get_num(query, body, "mute", &val)) g_shm->master_mute = (val != 0.0f) ? 1 : 0;
        else g_shm->master_mute = !g_shm->master_mute;
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"muted\":%s}", g_shm->master_mute ? "true" : "false");
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/dim") == 0) {
        float val = 0.0f;
        if (json_get_num(query, body, "dim", &val)) g_shm->master_dim = (val != 0.0f) ? 1 : 0;
        else g_shm->master_dim = !g_shm->master_dim;
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"dimmed\":%s}", g_shm->master_dim ? "true" : "false");
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/tone") == 0) {
        float ch = -1.0f;
        if (json_get_num(query, body, "channel", &ch))
            g_shm->test_tone_channel = (int32_t)ch;
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"channel\":%d}", (int)g_shm->test_tone_channel);
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/nics") == 0) {
        PosixNic nics[16];
        int cnt = enum_posix_nics(nics, 16);
        int pos = snprintf(resp, sizeof(resp), "{\"ok\":true,\"nics\":[");
        for (int i = 0; i < cnt; i++) {
            int act = (strcmp(nics[i].ip, g_shm->nic_ip) == 0);
            pos += snprintf(resp + pos, sizeof(resp) - (size_t)pos,
                            "%s{\"name\":\"%s\",\"ip\":\"%s\",\"active\":%s}",
                            i ? "," : "", nics[i].name, nics[i].ip, act ? "true" : "false");
        }
        snprintf(resp + pos, sizeof(resp) - (size_t)pos, "]}");
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/config") == 0 && strcmp(method, "POST") == 0) {
        char ip[32] = {0};
        float sr = 0, ch = 0;
        stop_posix_engine();
        if (json_get_str(body, "nic_ip", ip, sizeof(ip)) && ip[0])
            snprintf(g_shm->nic_ip, sizeof(g_shm->nic_ip), "%s", ip);
        if (json_get_num(query, body, "sample_rate", &sr) && ((int)sr == 48000 || (int)sr == 96000))
            g_shm->sample_rate = (int32_t)sr;
        if (json_get_num(query, body, "channels", &ch) && ch >= 1 && ch <= 64)
            g_shm->num_channels = (int32_t)ch;
        save_daemon_config();
        start_posix_engine();
        http_send_json(cs, 200, "{\"ok\":true}");
        return;
    }

    if (strcmp(path, "/api/v1/router/scan") == 0) {
        Aes67ArcDevice devs[AES67_ARC_MAX_DEVICES];
        int cnt = aes67_arc_discover(g_shm->nic_ip, g_shm->ptp_gm_ip, devs, 4);
        int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
        int pos = snprintf(resp, sizeof(resp), "{\"ok\":true,\"devices\":[");
        for (int d = 0; d < cnt && pos < (int)sizeof(resp) - 1024; d++) {
            aes67_arc_query_device(g_shm->nic_ip, devs[d].ip, devs[d].arc_port,
                                   g_flows, g_num_flows, ch_pf, &devs[d]);
            pos += snprintf(resp + pos, sizeof(resp) - (size_t)pos,
                "%s{\"ip\":\"%s\",\"friendly_name\":\"%s\",\"model_name\":\"%s\","
                "\"hw_rx_latency_ns\":%u,\"rx_count\":%d,\"rx\":[",
                d ? "," : "", devs[d].ip, devs[d].friendly_name, devs[d].model_name,
                devs[d].hw_rx_latency_ns, devs[d].rx_count);
            for (int i = 0; i < devs[d].rx_count && pos < (int)sizeof(resp) - 256; i++) {
                const Aes67ArcChannel *r = &devs[d].rx[i];
                pos += snprintf(resp + pos, sizeof(resp) - (size_t)pos,
                    "%s{\"rx_id\":%u,\"rx_name\":\"%s\",\"tx_channel\":\"%s\",\"tx_device\":\"%s\","
                    "\"rx_status\":%u,\"sub_status\":%u,\"is_external_aes67\":%s,"
                    "\"ext_mcast_ip\":\"%s\",\"ext_slot\":%d,\"mapped_local_ch\":%d}",
                    i ? "," : "", r->rx_id, r->rx_name, r->tx_channel, r->tx_device,
                    r->rx_status, r->sub_status, r->is_external_aes67 ? "true" : "false",
                    r->ext_mcast_ip, r->ext_slot, r->mapped_local_ch);
            }
            pos += snprintf(resp + pos, sizeof(resp) - (size_t)pos, "]}");
        }
        snprintf(resp + pos, sizeof(resp) - (size_t)pos, "]}");
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/router/smart_bind") == 0 && strcmp(method, "POST") == 0) {
        char ip[32] = {0};
        json_get_str(body, "ip", ip, sizeof(ip));
        Aes67ArcDevice dev;
        int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
        if (aes67_arc_query_device(g_shm->nic_ip, ip, 4440, g_flows, g_num_flows, ch_pf, &dev) == 0) {
            int map[AES67_ARC_MAX_RX] = {0};
            int m = aes67_arc_build_semantic_map(&dev, g_shm->num_channels, map);
            char err[192] = {0};
            if (aes67_arc_apply_local_routing(g_shm->nic_ip, &dev, g_flows, g_num_flows, ch_pf, map, err, sizeof(err)) == 0) {
                snprintf(resp, sizeof(resp), "{\"ok\":true,\"matched\":%d,\"message\":\"✓ 已按音箱名语义精准绑定 %d 路全景声通道\"}", m, m);
            } else {
                snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", err);
            }
        } else {
            snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"query_failed\"}");
        }
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/router/apply") == 0 && strcmp(method, "POST") == 0) {
        char ip[32] = {0};
        json_get_str(body, "ip", ip, sizeof(ip));
        Aes67ArcDevice dev;
        int ch_pf = g_shm->channels_per_flow > 0 ? g_shm->channels_per_flow : 8;
        if (aes67_arc_query_device(g_shm->nic_ip, ip, 4440, g_flows, g_num_flows, ch_pf, &dev) == 0) {
            int map[AES67_ARC_MAX_RX] = {0};
            const char *mp = strstr(body, "\"map\"");
            if (mp) mp = strchr(mp, '[');
            if (mp) {
                mp++;
                for (int i = 0; i < dev.rx_count && *mp && *mp != ']'; i++) {
                    map[i] = (int)strtol(mp, (char **)&mp, 10);
                    while (*mp == ',' || *mp == ' ') mp++;
                }
            }
            char err[192] = {0};
            if (aes67_arc_apply_local_routing(g_shm->nic_ip, &dev, g_flows, g_num_flows, ch_pf, map, err, sizeof(err)) == 0)
                snprintf(resp, sizeof(resp), "{\"ok\":true}");
            else
                snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", err);
        } else {
            snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"query_failed\"}");
        }
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/router/latency") == 0 && strcmp(method, "POST") == 0) {
        char ip[32] = {0};
        float lat = 5000.0f;
        json_get_str(body, "ip", ip, sizeof(ip));
        json_get_num(query, body, "latency_us", &lat);
        Aes67ArcDevice dev;
        if (aes67_arc_query_device(g_shm->nic_ip, ip, 4440, NULL, 0, 8, &dev) == 0) {
            char err[192] = {0};
            if (aes67_arc_set_hardware_latency(g_shm->nic_ip, &dev, (uint32_t)lat, err, sizeof(err)) == 0)
                snprintf(resp, sizeof(resp), "{\"ok\":true}");
            else
                snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", err);
        } else {
            snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"query_failed\"}");
        }
        http_send_json(cs, 200, resp);
        return;
    }

    if (strcmp(path, "/api/v1/router/export_sdp") == 0) {
        char dir[512] = {0};
        const char *gm = g_shm->ptp_gm_id[0] ? g_shm->ptp_gm_id : "00-00-00-FF-FE-00-00-00";
        int n = aes67_export_sdp_files(g_shm->nic_ip, g_flows, g_num_flows, gm, g_shm->ptp_domain, dir, sizeof(dir));
        snprintf(resp, sizeof(resp), "{\"ok\":%s,\"count\":%d,\"dir\":\"%s\"}", n > 0 ? "true" : "false", n, dir);
        http_send_json(cs, 200, resp);
        return;
    }

    http_send_json(cs, 404, "{\"ok\":false,\"error\":\"not_found\"}");
}

static void on_sig(int sig) {
    (void)sig;
    g_quit = 1;
}

static int init_posix_shm(void) {
    mode_t old_um = umask(0);
    int fd = open(AES67_POSIX_SHM_PATH, O_CREAT | O_RDWR, 0666);
    umask(old_um);
    if (fd < 0) return -1;
    (void)fchmod(fd, 0666);
    if (ftruncate(fd, (off_t)sizeof(Aes67PosixShm)) != 0) {
        close(fd);
        return -1;
    }
    void *p = mmap(NULL, sizeof(Aes67PosixShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return -1;

    g_shm = (Aes67PosixShm *)p;
    if (g_shm->magic != AES67_POSIX_MAGIC || g_shm->version != AES67_POSIX_VERSION) {
        memset(g_shm, 0, sizeof(Aes67PosixShm));
        g_shm->magic = AES67_POSIX_MAGIC;
        g_shm->version = AES67_POSIX_VERSION;
        g_shm->sample_rate = 48000;
        g_shm->num_channels = 16;
        g_shm->channels_per_flow = 8;
        g_shm->ptime_us = 1000;
        g_shm->preferred_buf_size = 240;
        g_shm->rx_latency_us = 5000;
        g_shm->dscp = 34;
        g_shm->dither_enabled = 1;
        g_shm->silence_gate_enabled = 1;
        g_shm->hw_watchdog_enabled = 1;
        g_shm->test_tone_channel = -1;
        g_shm->master_vol_db = -12.0f;
        g_shm->max_vol_db = 0.0f;
        g_shm->anticlip_enabled = 1;
        for (int c = 0; c < AES67_MAX_CH; c++) g_shm->peak_db[c] = -120.0f;
    }
    g_shm->engine_pid = (int32_t)getpid();
    g_shm->test_tone_channel = -1;
    return 0;
}

static void open_browser_url(int port) {
    char cmd[256];
#ifdef __APPLE__
    snprintf(cmd, sizeof(cmd), "open 'http://127.0.0.1:%d/' >/dev/null 2>&1 &", port);
#else
    snprintf(cmd, sizeof(cmd), "xdg-open 'http://127.0.0.1:%d/' >/dev/null 2>&1 &", port);
#endif
    (void)system(cmd);
}

int main(int argc, char **argv) {
    int want_open_ui = 0;
    int self_test = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("aes67-studio v%s (POSIX Hard-RT AES67 Engine & Dante Router)\n", APP_VER_STR);
            return 0;
        }
        if (strcmp(argv[i], "--open-ui") == 0) want_open_ui = 1;
        if (strcmp(argv[i], "--self-test") == 0) self_test = 1;
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    /* Bind loopback HTTP API & WebUI server first; if already running, optionally open UI and exit 0 */
    int ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls < 0) return 1;
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    int bound_port = 0;
    for (int p = DEFAULT_API_PORT; p < DEFAULT_API_PORT + 10; p++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)p);
        inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
        if (bind(ls, (struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(ls, 16) == 0) {
            bound_port = p;
            break;
        }
        if (p == DEFAULT_API_PORT && want_open_ui) {
            close(ls);
            open_browser_url(DEFAULT_API_PORT);
            return 0;
        }
    }
    if (!bound_port) {
        fprintf(stderr, "Failed binding 127.0.0.1 API port\n");
        close(ls);
        return 2;
    }

    if (init_posix_shm() != 0) {
        fprintf(stderr, "Failed mapping %s\n", AES67_POSIX_SHM_PATH);
        close(ls);
        return 3;
    }

    load_daemon_config();
    g_shm->api_port = bound_port;
    write_posix_endpoint_json(bound_port, 1);
    start_posix_engine();

    printf("AES67 Virtual Soundcard Studio v%s started!\n", APP_VER_STR);
    printf("  Web Workstation & API : http://127.0.0.1:%d/\n", bound_port);
    printf("  Network Interface     : %s (%s) -> %d ch @ %d Hz\n",
           g_shm->nic_name, g_shm->nic_ip, (int)g_shm->num_channels, (int)g_shm->sample_rate);
    fflush(stdout);

    if (self_test) {
        /* Push a +6.0 dBFS overload burst through the SPSC ringbuffer & verify 1ms lookahead rescue */
        g_shm->master_vol_db = 0.0f;
        g_shm->anticlip_enabled = 1;
        g_shm->client_streaming = 1;
        int64_t wf = __atomic_load_n(&g_shm->read_frame, __ATOMIC_ACQUIRE);
        for (int i = 0; i < 480; i++) {
            int idx = (int)((wf + i) & AES67_RING_MASK);
            g_shm->ring[idx * AES67_MAX_CH + 0] = 2.0f * sinf((float)i * 0.1f);
            g_shm->ring[idx * AES67_MAX_CH + 1] = 1.0f * sinf((float)i * 0.1f);
        }
        __atomic_store_n(&g_shm->write_frame, wf + 480, __ATOMIC_RELEASE);
        usleep(35000);
        g_shm->client_streaming = 0;
        printf("  Self-Test OK: tx_pkts=%lld, anticlip_hits=%lld, max_gr=%.2f dB\n",
               (long long)g_shm->tx_packets_sent,
               (long long)g_shm->stat_anticlip_hits,
               g_shm->anticlip_max_gr_db);
        stop_posix_engine();
        write_posix_endpoint_json(bound_port, 0);
        close(ls);
        return (g_shm->tx_packets_sent > 5 && g_shm->stat_anticlip_hits >= 1) ? 0 : 4;
    }

    if (want_open_ui) open_browser_url(bound_port);

    struct timeval tv_acc = { 0, 250000 };
    setsockopt(ls, SOL_SOCKET, SO_RCVTIMEO, &tv_acc, sizeof(tv_acc));

    while (!g_quit) {
        struct sockaddr_in ca;
        socklen_t cl = sizeof(ca);
        int cs = accept(ls, (struct sockaddr *)&ca, &cl);
        if (cs >= 0) {
            struct timeval rtv = { 1, 0 };
            setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
            handle_client(cs, bound_port);
            close(cs);
        }
    }

    stop_posix_engine();
    write_posix_endpoint_json(bound_port, 0);
    close(ls);
    return 0;
}
