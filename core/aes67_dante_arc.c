#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>
#include <stdint.h>
typedef int arc_socklen_t;
static inline void arc_sleep_ms(int ms) { Sleep((DWORD)(ms)); }
static inline uint32_t arc_tick_ms(void) { return (uint32_t)GetTickCount(); }
static inline void arc_set_rcvtimeo(SOCKET s, int ms) {
    DWORD tv = (DWORD)(ms > 0 ? ms : 600);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
}
static inline void arc_set_reuse(SOCKET s) {
    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof(reuse));
}
static inline void arc_set_nonblock(SOCKET s) {
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
}
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
typedef int SOCKET;
typedef socklen_t arc_socklen_t;
#define INVALID_SOCKET (-1)
#define closesocket(s) close(s)
static inline void arc_sleep_ms(int ms) { usleep((useconds_t)(ms > 0 ? ms : 1) * 1000u); }
static inline uint32_t arc_tick_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}
static inline void arc_set_rcvtimeo(SOCKET s, int ms) {
    int use_ms = (ms > 0) ? ms : 600;
    struct timeval tv;
    tv.tv_sec = use_ms / 1000;
    tv.tv_usec = (use_ms % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}
static inline void arc_set_reuse(SOCKET s) {
    int reuse = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#ifdef SO_REUSEPORT
    setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
#endif
}
static inline void arc_set_nonblock(SOCKET s) {
    int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0) fcntl(s, F_SETFL, fl | O_NONBLOCK);
}
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aes67_dante_arc.h"

static uint16_t rd16be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void wr16be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void wr32be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFF);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8)  & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static void wr64be(uint8_t *p, uint64_t v) {
    wr32be(p, (uint32_t)(v >> 32));
    wr32be(p + 4, (uint32_t)(v & 0xFFFFFFFFULL));
}

static void read_cstr_safe(const uint8_t *buf, int buf_len, uint16_t off, char *out, int out_sz) {
    if (!out || out_sz <= 0) return;
    out[0] = '\0';
    if (off == 0 || (int)off >= buf_len) return;
    int max_copy = out_sz - 1;
    int j = 0;
    for (int i = (int)off; i < buf_len && j < max_copy; i++) {
        if (buf[i] == 0) break;
        out[j++] = (char)buf[i];
    }
    out[j] = '\0';
}

static SOCKET open_arc_socket(const char *local_ip, int timeout_ms) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    arc_set_rcvtimeo(s, timeout_ms);

    struct sockaddr_in loc;
    memset(&loc, 0, sizeof(loc));
    loc.sin_family = AF_INET;
    loc.sin_port = 0;
    if (local_ip && local_ip[0] && inet_pton(AF_INET, local_ip, &loc.sin_addr) == 1) {
        if (bind(s, (struct sockaddr *)&loc, sizeof(loc)) != 0) {
            loc.sin_addr.s_addr = htonl(INADDR_ANY);
            bind(s, (struct sockaddr *)&loc, sizeof(loc));
        }
    } else {
        loc.sin_addr.s_addr = htonl(INADDR_ANY);
        bind(s, (struct sockaddr *)&loc, sizeof(loc));
    }
    return s;
}

static int arc_transact(SOCKET s,
                        const char *target_ip,
                        uint16_t port,
                        uint16_t proto,
                        uint16_t seq,
                        uint16_t opcode,
                        const uint8_t *payload,
                        int payload_len,
                        uint8_t *resp_buf,
                        int resp_cap,
                        uint16_t *out_res_code) {
    if (10 + payload_len > 1460) return -1;
    uint8_t req[1472];
    int total_len = 10 + payload_len;
    wr16be(req + 0, proto);
    wr16be(req + 2, (uint16_t)total_len);
    wr16be(req + 4, seq);
    wr16be(req + 6, opcode);
    wr16be(req + 8, 0);
    if (payload && payload_len > 0)
        memcpy(req + 10, payload, (size_t)payload_len);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port ? port : AES67_ARC_DEFAULT_PORT);
    if (inet_pton(AF_INET, target_ip, &dst.sin_addr) != 1) return -1;

    if (sendto(s, (const char *)req, total_len, 0, (struct sockaddr *)&dst, sizeof(dst)) != total_len)
        return -1;

    for (int tries = 0; tries < 4; tries++) {
        struct sockaddr_in from;
        arc_socklen_t from_len = (arc_socklen_t)sizeof(from);
        int r = (int)recvfrom(s, (char *)resp_buf, (size_t)resp_cap, 0, (struct sockaddr *)&from, &from_len);
        if (r < 10) return -1;
        uint16_t r_seq = rd16be(resp_buf + 4);
        uint16_t r_op  = rd16be(resp_buf + 6);
        if (r_seq == seq && r_op == opcode) {
            if (out_res_code) *out_res_code = rd16be(resp_buf + 8);
            return r;
        }
    }
    return -1;
}

#ifdef _WIN32
static void get_appdata_file_wpath(const wchar_t *filename, wchar_t *out_wpath, size_t cap) {
    wchar_t appdata[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        wchar_t dir[MAX_PATH] = {0};
        _snwprintf(dir, MAX_PATH, L"%ls\\AES67VirtualSoundcard", appdata);
        CreateDirectoryW(dir, NULL);
        _snwprintf(out_wpath, cap, L"%ls\\%ls", dir, filename);
    } else {
        _snwprintf(out_wpath, cap, L"%ls", filename);
    }
}

static FILE *open_appdata_file(const char *ascii_name, const char *custom_path, const char *mode) {
    wchar_t wpath[MAX_PATH] = {0}, wmode[16] = {0};
    MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 16);
    if (custom_path && custom_path[0]) {
        MultiByteToWideChar(CP_UTF8, 0, custom_path, -1, wpath, MAX_PATH);
    } else {
        wchar_t wname[128] = {0};
        MultiByteToWideChar(CP_UTF8, 0, ascii_name, -1, wname, 128);
        get_appdata_file_wpath(wname, wpath, MAX_PATH);
    }
    return _wfopen(wpath, wmode);
}

static void remove_appdata_file(const char *ascii_name) {
    wchar_t wname[128] = {0}, wpath[MAX_PATH] = {0};
    MultiByteToWideChar(CP_UTF8, 0, ascii_name, -1, wname, 128);
    get_appdata_file_wpath(wname, wpath, MAX_PATH);
    DeleteFileW(wpath);
}
#else
static void get_posix_cfg_dir(char *dir, size_t cap) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) home = "/tmp";
    char base[448];
    snprintf(base, sizeof(base), "%.420s/.config", home);
    mkdir(base, 0755);
    snprintf(dir, cap, "%.*s/aes67-virtual-asio", (int)(cap > 24 ? cap - 24 : 0), base);
    mkdir(dir, 0755);
}

static FILE *open_appdata_file(const char *ascii_name, const char *custom_path, const char *mode) {
    if (custom_path && custom_path[0]) return fopen(custom_path, mode);
    char dir[512], path[640];
    get_posix_cfg_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, ascii_name);
    return fopen(path, mode);
}

static void remove_appdata_file(const char *ascii_name) {
    char dir[512], path[640];
    get_posix_cfg_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, ascii_name);
    unlink(path);
}
#endif

#ifdef _WIN32
/* In-memory cache of auto_route_binding.ini (zero SSD disk reads during steady-state watchdog checks!) */
static struct {
    int      valid;
    int      has_profile;
    FILETIME last_write;
    char     ip[32];
    uint16_t port;
    int      rx_cnt;
    int      map[AES67_ARC_MAX_RX];
} s_wd_cache;
#endif

static void save_watchdog_profile(const Aes67ArcDevice *dev, const int *rx_to_local_ch) {
#ifdef _WIN32
    s_wd_cache.valid = 0;
#endif
    if (!dev || dev->rx_count <= 0 || !rx_to_local_ch) return;
    int any_aes67 = 0;
    for (int i = 0; i < dev->rx_count; i++) {
        if (rx_to_local_ch[i] > 0) { any_aes67 = 1; break; }
    }
    if (!any_aes67) {
        remove_appdata_file("auto_route_binding.ini");
        return;
    }
    FILE *fp = open_appdata_file("auto_route_binding.ini", NULL, "wb");
    if (!fp) return;
    fprintf(fp, "[AutoBinding]\r\n");
    fprintf(fp, "active=1\r\n");
    fprintf(fp, "ip=%s\r\n", dev->ip);
    fprintf(fp, "port=%u\r\n", (unsigned)dev->arc_port);
    fprintf(fp, "rx_count=%d\r\n", dev->rx_count);
    for (int i = 0; i < dev->rx_count; i++) {
        fprintf(fp, "rx%d=%d\r\n", i, rx_to_local_ch[i]);
    }
    fclose(fp);
}

static void clear_watchdog_profile(void) {
#ifdef _WIN32
    s_wd_cache.valid = 0;
#endif
    remove_appdata_file("auto_route_binding.ini");
}

static int load_watchdog_profile(char *out_ip, int ip_sz, uint16_t *out_port,
                                 int *out_rx_cnt, int *out_map) {
#ifdef _WIN32
    wchar_t wpath[MAX_PATH] = {0};
    get_appdata_file_wpath(L"auto_route_binding.ini", wpath, MAX_PATH);
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &fad)) {
        s_wd_cache.valid = 1;
        s_wd_cache.has_profile = 0;
        memset(&s_wd_cache.last_write, 0, sizeof(s_wd_cache.last_write));
        return -1;
    }
    if (s_wd_cache.valid &&
        CompareFileTime(&s_wd_cache.last_write, &fad.ftLastWriteTime) == 0) {
        if (!s_wd_cache.has_profile) return -1;
        if (out_ip && ip_sz > 0) snprintf(out_ip, (size_t)ip_sz, "%s", s_wd_cache.ip);
        if (out_port)   *out_port = s_wd_cache.port;
        if (out_rx_cnt) *out_rx_cnt = s_wd_cache.rx_cnt;
        if (out_map)    memcpy(out_map, s_wd_cache.map, sizeof(int) * AES67_ARC_MAX_RX);
        return 0;
    }
#endif
    FILE *fp = open_appdata_file("auto_route_binding.ini", NULL, "rb");
    if (!fp) return -1;

    int active = 0;
    char tmp_ip[32] = {0};
    uint16_t tmp_port = AES67_ARC_DEFAULT_PORT;
    int tmp_cnt = 0;
    int tmp_map[AES67_ARC_MAX_RX] = {0};

    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        char *cr = strpbrk(line, "\r\n");
        if (cr) *cr = '\0';
        if (strncmp(line, "active=", 7) == 0) active = atoi(line + 7);
        else if (strncmp(line, "ip=", 3) == 0) snprintf(tmp_ip, sizeof(tmp_ip), "%.31s", line + 3);
        else if (strncmp(line, "port=", 5) == 0) tmp_port = (uint16_t)atoi(line + 5);
        else if (strncmp(line, "rx_count=", 9) == 0) tmp_cnt = atoi(line + 9);
        else if (strncmp(line, "rx", 2) == 0) {
            char *eq = strchr(line + 2, '=');
            if (eq) {
                int idx = atoi(line + 2);
                if (idx >= 0 && idx < AES67_ARC_MAX_RX) tmp_map[idx] = atoi(eq + 1);
            }
        }
    }
    fclose(fp);

    int ok = (active && tmp_ip[0]) ? 1 : 0;
#ifdef _WIN32
    s_wd_cache.last_write = fad.ftLastWriteTime;
    s_wd_cache.has_profile = ok;
    snprintf(s_wd_cache.ip, sizeof(s_wd_cache.ip), "%s", tmp_ip);
    s_wd_cache.port = tmp_port;
    s_wd_cache.rx_cnt = tmp_cnt;
    memcpy(s_wd_cache.map, tmp_map, sizeof(tmp_map));
    s_wd_cache.valid = 1;
#endif
    if (!ok) return -1;
    if (out_ip && ip_sz > 0) snprintf(out_ip, (size_t)ip_sz, "%s", tmp_ip);
    if (out_port)   *out_port = tmp_port;
    if (out_rx_cnt) *out_rx_cnt = tmp_cnt;
    if (out_map)    memcpy(out_map, tmp_map, sizeof(tmp_map));
    return 0;
}

static void add_candidate_ip(char cands[][32], uint16_t *ports, int *num,
                             const char *ip, uint16_t port, const char *skip_local_ip) {
    if (!ip || !ip[0] || strcmp(ip, "0.0.0.0") == 0) return;
    if (skip_local_ip && skip_local_ip[0] && strcmp(ip, skip_local_ip) == 0) return;
    if (*num >= AES67_ARC_MAX_DEVICES) return;
    for (int i = 0; i < *num; i++) {
        if (strcmp(cands[i], ip) == 0) return;
    }
    snprintf(cands[*num], 32, "%.31s", ip);
    ports[*num] = port ? port : AES67_ARC_DEFAULT_PORT;
    (*num)++;
}

int aes67_arc_discover(const char *local_ip,
                       const char *hint_gm_ip,
                       Aes67ArcDevice *out_devs,
                       int max_devs) {
    if (!out_devs || max_devs <= 0) return 0;
    char candidate_ips[AES67_ARC_MAX_DEVICES][32];
    uint16_t candidate_ports[AES67_ARC_MAX_DEVICES];
    int num_cands = 0;

    add_candidate_ip(candidate_ips, candidate_ports, &num_cands, hint_gm_ip, AES67_ARC_DEFAULT_PORT, local_ip);

    char saved_ip[32] = {0};
    uint16_t saved_port = AES67_ARC_DEFAULT_PORT;
    if (load_watchdog_profile(saved_ip, sizeof(saved_ip), &saved_port, NULL, NULL) == 0) {
        add_candidate_ip(candidate_ips, candidate_ports, &num_cands, saved_ip, saved_port, local_ip);
    }

    /* Multi-decoder mDNS discovery for _netaudio-arc._udp.local */
    SOCKET ms = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ms != INVALID_SOCKET) {
        arc_set_reuse(ms);
        arc_set_rcvtimeo(ms, 200);

        struct sockaddr_in bind_addr;
        memset(&bind_addr, 0, sizeof(bind_addr));
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_port = htons(5353);
        bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(ms, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) == 0) {
            struct ip_mreq mreq;
            memset(&mreq, 0, sizeof(mreq));
            inet_pton(AF_INET, "224.0.0.251", &mreq.imr_multiaddr);
            if (local_ip && local_ip[0] && inet_pton(AF_INET, local_ip, &mreq.imr_interface) == 1) {
                setsockopt(ms, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&mreq.imr_interface, sizeof(mreq.imr_interface));
            } else {
                mreq.imr_interface.s_addr = htonl(INADDR_ANY);
            }
            setsockopt(ms, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof(mreq));

            static const uint8_t mdns_q[] = {
                0x00,0x00, 0x00,0x00, 0x00,0x01, 0x00,0x00, 0x00,0x00, 0x00,0x00,
                13,'_','n','e','t','a','u','d','i','o','-','a','r','c',
                4,'_','u','d','p',
                5,'l','o','c','a','l', 0x00,
                0x00,0x0c, 0x00,0x01
            };
            struct sockaddr_in mdst;
            memset(&mdst, 0, sizeof(mdst));
            mdst.sin_family = AF_INET;
            mdst.sin_port = htons(5353);
            inet_pton(AF_INET, "224.0.0.251", &mdst.sin_addr);
            sendto(ms, (const char *)mdns_q, (int)sizeof(mdns_q), 0, (struct sockaddr *)&mdst, sizeof(mdst));

            uint8_t mbuf[2048];
            for (int k = 0; k < 12 && num_cands < AES67_ARC_MAX_DEVICES; k++) {
                struct sockaddr_in from;
                arc_socklen_t flen = (arc_socklen_t)sizeof(from);
                int r = (int)recvfrom(ms, (char *)mbuf, sizeof(mbuf), 0, (struct sockaddr *)&from, &flen);
                if (r <= 12) break;
                int has_arc = 0;
                for (int i = 12; i + 13 < r; i++) {
                    if (memcmp(mbuf + i, "_netaudio-arc", 13) == 0) { has_arc = 1; break; }
                }
                if (!has_arc) continue;

                char ip_str[32] = {0};
                inet_ntop(AF_INET, &from.sin_addr, ip_str, sizeof(ip_str));
                uint16_t srv_port = AES67_ARC_DEFAULT_PORT;
                for (int i = 12; i + 16 <= r; i++) {
                    if (mbuf[i] == 0x00 && mbuf[i+1] == 0x21 &&
                        (mbuf[i+2] == 0x80 || mbuf[i+2] == 0x00) && mbuf[i+3] == 0x01) {
                        uint16_t p = rd16be(mbuf + i + 14);
                        if (p >= 1024) { srv_port = p; break; }
                    }
                }
                add_candidate_ip(candidate_ips, candidate_ports, &num_cands, ip_str, srv_port, local_ip);
            }
        }
        closesocket(ms);
    }

    int count = 0;
    for (int c = 0; c < num_cands && count < max_devs; c++) {
        Aes67ArcDevice dev;
        if (aes67_arc_query_device(local_ip, candidate_ips[c], candidate_ports[c],
                                   NULL, 0, 8, &dev) == 0 && dev.rx_count > 0) {
            out_devs[count++] = dev;
        }
    }
    return count;
}

int aes67_arc_query_device(const char *local_ip,
                           const char *target_ip,
                           uint16_t arc_port,
                           const Aes67SapFlow *local_flows,
                           int num_local_flows,
                           int ch_per_flow,
                           Aes67ArcDevice *out_dev) {
    if (!target_ip || !target_ip[0] || !out_dev) return -1;
    memset(out_dev, 0, sizeof(*out_dev));
    snprintf(out_dev->ip, sizeof(out_dev->ip), "%.31s", target_ip);
    out_dev->arc_port = arc_port ? arc_port : AES67_ARC_DEFAULT_PORT;
    out_dev->hw_rx_latency_ns  = 5000000;
    out_dev->hw_min_latency_ns = 1000000;
    if (ch_per_flow <= 0) ch_per_flow = 8;

    SOCKET s = open_arc_socket(local_ip, 280);
    if (s == INVALID_SOCKET) return -1;

    uint8_t rbuf[4096];
    uint16_t res_code = 0;
    uint16_t seq = (uint16_t)(arc_tick_ms() & 0x7FFFu) | 0x1000u;

    /* 1. Negotiate ARC protocol version via 0x1003 (Device Info) */
    static const uint16_t protos[] = {0x2729, 0x27FF, 0x2809};
    int rlen = -1;
    for (int p = 0; p < 3; p++) {
        rlen = arc_transact(s, target_ip, out_dev->arc_port, protos[p], ++seq,
                            0x1003, NULL, 0, rbuf, sizeof(rbuf), &res_code);
        if (rlen >= 32 && res_code == 0x0001) {
            out_dev->proto_id = protos[p];
            break;
        }
        rlen = -1;
    }
    if (rlen < 0) {
        closesocket(s);
        return -1;
    }

    out_dev->online = 1;
    uint16_t ptr_friendly = (rlen >= 26) ? rd16be(rbuf + 22) : 0;
    uint16_t ptr_model    = (rlen >= 26) ? rd16be(rbuf + 24) : 0;
    read_cstr_safe(rbuf, rlen, ptr_friendly, out_dev->friendly_name, sizeof(out_dev->friendly_name));
    read_cstr_safe(rbuf, rlen, ptr_model, out_dev->model_name, sizeof(out_dev->model_name));

    if (!out_dev->friendly_name[0]) {
        int nl = arc_transact(s, target_ip, out_dev->arc_port, out_dev->proto_id, ++seq,
                              0x1002, NULL, 0, rbuf, sizeof(rbuf), &res_code);
        if (nl > 10 && res_code == 0x0001)
            read_cstr_safe(rbuf, nl, 10, out_dev->friendly_name, sizeof(out_dev->friendly_name));
    }
    if (!out_dev->friendly_name[0])
        snprintf(out_dev->friendly_name, sizeof(out_dev->friendly_name), "Dante-%.50s", target_ip);

    /* 2. Query hardware device settings (0x1100): actual configured RX latency & min latency capability */
    int plen = arc_transact(s, target_ip, out_dev->arc_port, out_dev->proto_id, ++seq,
                            0x1100, NULL, 0, rbuf, sizeof(rbuf), &res_code);
    if (plen >= 14 && res_code == 0x0001) {
        int pcnt = rbuf[11];
        for (int i = 0; i < pcnt && (12 + (i + 1) * 4) <= plen; i++) {
            uint16_t prop_id = rd16be(rbuf + 12 + i * 4);
            uint16_t val_ptr = rd16be(rbuf + 14 + i * 4);
            if ((prop_id & 0x8000) && ((int)val_ptr + 4 <= plen)) {
                uint32_t v32 = rd32be(rbuf + val_ptr);
                if (prop_id == 0x8204 && v32 >= 125000 && v32 <= 20000000)
                    out_dev->hw_min_latency_ns = v32;
                else if ((prop_id == 0x8301 || prop_id == 0x8205) && v32 >= 125000 && v32 <= 50000000)
                    out_dev->hw_rx_latency_ns = v32;
                else if (prop_id == 0x8060 && v32 != 0) {
                    struct in_addr pa;
                    pa.s_addr = htonl(v32);
                    inet_ntop(AF_INET, &pa, out_dev->aes67_prefix, sizeof(out_dev->aes67_prefix));
                }
            }
        }
    }

    /* 3. Query RX channels (0x3000) across pages (up to 64 channels) */
    int total_rx = 0;
    for (uint16_t first_ch = 1; first_ch <= AES67_ARC_MAX_RX; first_ch += 16) {
        uint8_t qpay[6];
        wr16be(qpay + 0, 0x0001);
        wr16be(qpay + 2, first_ch);
        wr16be(qpay + 4, 0x0000);

        int clen = arc_transact(s, target_ip, out_dev->arc_port, out_dev->proto_id, ++seq,
                                0x3000, qpay, 6, rbuf, sizeof(rbuf), &res_code);
        if (clen < 12 || (res_code != 0x0001 && res_code != 0x8112)) break;

        int cnt = rbuf[11];
        if (cnt <= 0) break;
        for (int i = 0; i < cnt && total_rx < AES67_ARC_MAX_RX; i++) {
            int base = 12 + i * 20;
            if (base + 20 > clen) break;
            uint16_t rx_id = rd16be(rbuf + base + 0);
            if (rx_id == 0) continue;

            Aes67ArcChannel *ch = &out_dev->rx[total_rx++];
            memset(ch, 0, sizeof(*ch));
            ch->rx_id      = rx_id;
            ch->rx_status  = rd16be(rbuf + base + 12);
            ch->sub_status = rd16be(rbuf + base + 14);

            read_cstr_safe(rbuf, clen, rd16be(rbuf + base + 6),  ch->tx_channel, sizeof(ch->tx_channel));
            read_cstr_safe(rbuf, clen, rd16be(rbuf + base + 8),  ch->tx_device,  sizeof(ch->tx_device));
            read_cstr_safe(rbuf, clen, rd16be(rbuf + base + 10), ch->rx_name,    sizeof(ch->rx_name));
            if (!ch->rx_name[0])
                snprintf(ch->rx_name, sizeof(ch->rx_name), "%02u", (unsigned)rx_id);
        }
        if (res_code != 0x8112 || cnt < 16) break;
    }
    out_dev->rx_count = total_rx;

    /* 4. Query RX flows (0x3200) to map external AES67 RTP multicast flows & slots */
    for (uint16_t first_fl = 1; first_fl <= 32; first_fl += 16) {
        uint8_t qpay[6];
        wr16be(qpay + 0, 0x0001);
        wr16be(qpay + 2, first_fl);
        wr16be(qpay + 4, 0x0000);

        int flen = arc_transact(s, target_ip, out_dev->arc_port, out_dev->proto_id, ++seq,
                                0x3200, qpay, 6, rbuf, sizeof(rbuf), &res_code);
        if (flen < 12 || (res_code != 0x0001 && res_code != 0x8112)) break;

        int cap = rbuf[10];
        int cnt = rbuf[11];
        if (cap <= 0 || cap > 32 || cnt <= 0) break;

        for (int i = 0; i < cap; i++) {
            if (12 + (i + 1) * 2 > flen) break;
            uint16_t rec_off = rd16be(rbuf + 12 + i * 2);
            if (rec_off == 0 || (int)rec_off + 18 > flen) continue;

            uint16_t flags     = rd16be(rbuf + rec_off + 2);
            if (flags & 0x4000) continue;
            uint16_t iface_cnt = rd16be(rbuf + rec_off + 12);
            uint16_t slot_cnt  = rd16be(rbuf + rec_off + 14);
            uint16_t bm_words  = rd16be(rbuf + rec_off + 16);
            if (iface_cnt == 0 || iface_cnt > 4 || slot_cnt == 0 || slot_cnt > 64 || bm_words == 0 || bm_words > 8)
                continue;

            int pt = (int)rec_off + 18;
            int ptr_total = (int)iface_cnt + (int)slot_cnt + 1;
            if (pt + ptr_total * 2 > flen) continue;

            uint16_t ep_off = rd16be(rbuf + pt);
            uint16_t st_off = rd16be(rbuf + pt + ((int)iface_cnt + (int)slot_cnt) * 2);
            if ((int)ep_off + 8 > flen || (int)st_off + 14 > flen) continue;
            if (rbuf[ep_off] < 8 || rbuf[ep_off + 1] != 2) continue;

            uint16_t rx_port = rd16be(rbuf + ep_off + 2);
            char mcast_ip[32] = {0};
            struct in_addr ina;
            memcpy(&ina, rbuf + ep_off + 4, 4);
            inet_ntop(AF_INET, &ina, mcast_ip, sizeof(mcast_ip));

            uint16_t transport = rd16be(rbuf + st_off + 12);
            int is_ext = (transport == 3) || ((rbuf[ep_off + 4] == 239) && (rbuf[ep_off + 5] == 69));
            if (!is_ext) continue;

            int matched_flow_idx = -1;
            if (local_flows && num_local_flows > 0) {
                for (int lf = 0; lf < num_local_flows; lf++) {
                    if (strcmp(local_flows[lf].mcast_ip, mcast_ip) == 0 &&
                        local_flows[lf].rtp_port == rx_port) {
                        matched_flow_idx = lf;
                        break;
                    }
                }
            }

            for (int sl = 1; sl <= (int)slot_cnt; sl++) {
                uint16_t bm_off = rd16be(rbuf + pt + ((int)iface_cnt + (sl - 1)) * 2);
                if (bm_off == 0 || (int)bm_off + (int)bm_words * 2 > flen) continue;
                for (int w = 0; w < (int)bm_words; w++) {
                    uint16_t word = rd16be(rbuf + bm_off + w * 2);
                    if (!word) continue;
                    for (int b = 0; b < 16; b++) {
                        if (word & (1u << b)) {
                            uint16_t target_rx_id = (uint16_t)(w * 16 + b + 1);
                            for (int k = 0; k < out_dev->rx_count; k++) {
                                if (out_dev->rx[k].rx_id == target_rx_id) {
                                    out_dev->rx[k].is_external_aes67 = 1;
                                    snprintf(out_dev->rx[k].ext_mcast_ip, sizeof(out_dev->rx[k].ext_mcast_ip), "%s", mcast_ip);
                                    out_dev->rx[k].ext_port = rx_port;
                                    out_dev->rx[k].ext_slot = sl;
                                    if (matched_flow_idx >= 0) {
                                        out_dev->rx[k].mapped_local_ch = matched_flow_idx * ch_per_flow + sl;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (res_code != 0x8112 || cnt < 16) break;
    }

    closesocket(s);
    return 0;
}

int aes67_arc_set_hardware_latency(const char *local_ip,
                                   const Aes67ArcDevice *dev,
                                   uint32_t latency_us,
                                   char *err_buf,
                                   int err_sz) {
    if (!dev || !dev->online) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "解码器未连接");
        return -1;
    }
    uint64_t req_ns = (uint64_t)latency_us * 1000ULL;
    uint32_t min_ns = dev->hw_min_latency_ns ? dev->hw_min_latency_ns : 250000u;
    if (req_ns < min_ns) {
        if (err_buf && err_sz > 0)
            snprintf(err_buf, (size_t)err_sz, "该解码器硬件支持的最低缓冲延迟为 %.2f ms", (double)min_ns / 1e6);
        return -1;
    }
    if (req_ns > 50000000ULL) req_ns = 50000000ULL;
    uint32_t lat_ns = (uint32_t)req_ns;

    static const uint8_t preamble[22] = {
        0x05, 0x04, 0x82, 0x05, 0x00, 0x20, 0x02, 0x11, 0x00, 0x04, 0x83, 0x01,
        0x00, 0x24, 0x03, 0x10, 0x00, 0x04, 0x83, 0x02, 0x83, 0x06
    };
    uint8_t pay[30];
    memcpy(pay, preamble, 22);
    wr32be(pay + 22, lat_ns);
    wr32be(pay + 26, lat_ns);

    SOCKET s = open_arc_socket(local_ip, 600);
    if (s == INVALID_SOCKET) return -1;

    uint16_t seq = (uint16_t)(arc_tick_ms() & 0x7FFFu) | 0x4400u;
    uint16_t proto = dev->proto_id ? dev->proto_id : 0x2729;
    if (proto > 0x2809) proto = 0x2809;

    uint8_t rbuf[256];
    uint16_t res_code = 0;
    int r = arc_transact(s, dev->ip, dev->arc_port, proto, ++seq,
                         0x1101, pay, 30, rbuf, sizeof(rbuf), &res_code);
    if (r < 10 || res_code != 0x0001) {
        closesocket(s);
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "硬件拒绝修改延迟 (0x%04X)", (unsigned)res_code);
        return -1;
    }

    /* Best-effort persist configuration into flash (0x1F01) */
    arc_transact(s, dev->ip, dev->arc_port, proto, ++seq,
                 0x1F01, NULL, 0, rbuf, sizeof(rbuf), &res_code);
    closesocket(s);
    return 0;
}

static void send_conmon_settings(SOCKET s, const char *local_ip, const char *target_ip,
                                 uint16_t seq, const uint8_t mac[6], uint8_t suffix,
                                 const uint8_t *tail, int tail_len) {
    uint8_t pkt[256];
    int total = 6 + 20 + tail_len;
    if (total > (int)sizeof(pkt)) return;
    memset(pkt, 0, (size_t)total);

    /* ConmonHeader (6 bytes): protocol=0xFFFF, length, seq */
    wr16be(pkt + 0, 0xFFFF);
    wr16be(pkt + 2, (uint16_t)total);
    wr16be(pkt + 4, seq);

    /* Body: [00 00] [8-byte device_id: mac + 00 00] ["Audinate"] [0x07] [suffix] [tail] */
    if (mac) memcpy(pkt + 8, mac, 6);
    memcpy(pkt + 16, "Audinate", 8);
    pkt[24] = 0x07;
    pkt[25] = suffix;
    if (tail && tail_len > 0) memcpy(pkt + 26, tail, (size_t)tail_len);

    if (local_ip && local_ip[0]) {
        struct in_addr lif;
        if (inet_pton(AF_INET, local_ip, &lif) == 1)
            setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&lif, sizeof(lif));
    }

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(8700);
    if (target_ip && target_ip[0] && inet_pton(AF_INET, target_ip, &dst.sin_addr) == 1)
        sendto(s, (const char *)pkt, total, 0, (struct sockaddr *)&dst, sizeof(dst));

    inet_pton(AF_INET, "224.0.0.231", &dst.sin_addr);
    sendto(s, (const char *)pkt, total, 0, (struct sockaddr *)&dst, sizeof(dst));
}

int aes67_conmon_enable_aes67(const char *local_ip,
                              const char *target_ip,
                              const uint8_t mac[6],
                              int enable,
                              int reboot_now) {
    if (!mac || (mac[0] == 0 && mac[1] == 0 && mac[2] == 0 && mac[3] == 0 && mac[4] == 0 && mac[5] == 0))
        return -1;

    SOCKET s = open_arc_socket(local_ip, 300);
    if (s == INVALID_SOCKET) return -1;

    uint16_t seq = (uint16_t)((arc_tick_ms() & 0x7FFEu) + 1u);
    uint8_t tail_aes67[10] = {
        0x10, 0x06, 0x00, 0x00, 0x00, 0x64,
        0x00, 0x01, 0x00, (uint8_t)(enable ? 1 : 0)
    };
    send_conmon_settings(s, local_ip, target_ip, seq, mac, 0x34, tail_aes67, 10);

    if (reboot_now) {
        arc_sleep_ms(80);
        uint8_t tail_reboot[10] = {
            0x00, 0x90, 0x00, 0x00, 0x00, 0x64,
            0x00, 0x01, 0x00, 0x00
        };
        send_conmon_settings(s, local_ip, target_ip, (uint16_t)(seq + 1), mac, 0x3A, tail_reboot, 10);
    }

    closesocket(s);
    return 0;
}

int aes67_export_sdp_files(const char *local_ip,
                           const Aes67SapFlow *flows,
                           int num_flows,
                           const char *gm_id_str,
                           int ptp_domain,
                           char *out_dir_used,
                           int dir_sz) {
    if (!flows || num_flows <= 0 || !local_ip || !local_ip[0]) return 0;

    const char *use_gm = (gm_id_str && gm_id_str[0]) ? gm_id_str : "00-00-00-FF-FE-00-00-00";
    int written = 0;
#ifdef _WIN32
    wchar_t exe_dir[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, exe_dir, MAX_PATH);
    wchar_t *sl = wcsrchr(exe_dir, L'\\');
    if (sl) *(sl + 1) = L'\0';

    wchar_t sdp_dir[MAX_PATH] = {0};
    _snwprintf(sdp_dir, MAX_PATH, L"%lsSDP_Exports", exe_dir);
    CreateDirectoryW(sdp_dir, NULL);

    if (out_dir_used && dir_sz > 0) {
        WideCharToMultiByte(CP_UTF8, 0, sdp_dir, -1, out_dir_used, dir_sz, NULL, NULL);
        out_dir_used[dir_sz - 1] = '\0';
    }
#else
    char cfg_dir[512], sdp_dir[576];
    get_posix_cfg_dir(cfg_dir, sizeof(cfg_dir));
    snprintf(sdp_dir, sizeof(sdp_dir), "%s/SDP_Exports", cfg_dir);
    mkdir(sdp_dir, 0755);
    if (out_dir_used && dir_sz > 0) {
        snprintf(out_dir_used, (size_t)dir_sz, "%s", sdp_dir);
    }
#endif

    for (int f = 0; f < num_flows; f++) {
        const Aes67SapFlow *fl = &flows[f];
        const char *ptime_str = (fl->ptime_us == 250) ? "0.25" : ((fl->ptime_us == 125) ? "0.125" : "1");
#ifdef _WIN32
        wchar_t wname[128] = {0};
        MultiByteToWideChar(CP_UTF8, 0, fl->stream_name, -1, wname, 120);
        for (int i = 0; wname[i]; i++) {
            if (wcschr(L"\\/:*?\"<>|", wname[i])) wname[i] = L'_';
        }
        wchar_t fpath[MAX_PATH] = {0};
        _snwprintf(fpath, MAX_PATH, L"%ls\\%ls.sdp", sdp_dir, wname);
        FILE *fp = _wfopen(fpath, L"wb");
#else
        char sname[128];
        snprintf(sname, sizeof(sname), "%.120s", fl->stream_name);
        for (int i = 0; sname[i]; i++) {
            if (strchr("\\/:*?\"<>|", sname[i])) sname[i] = '_';
        }
        char fpath[720];
        snprintf(fpath, sizeof(fpath), "%s/%s.sdp", sdp_dir, sname);
        FILE *fp = fopen(fpath, "wb");
#endif
        if (!fp) continue;
        fprintf(fp,
            "v=0\r\n"
            "o=- %u 1 IN IP4 %s\r\n"
            "s=%s\r\n"
            "c=IN IP4 %s/32\r\n"
            "t=0 0\r\n"
            "a=clock-domain:PTPv2 %d\r\n"
            "m=audio %u RTP/AVP 97\r\n"
            "a=rtpmap:97 L24/%d/%d\r\n"
            "a=recvonly\r\n"
            "a=ptime:%s\r\n"
            "a=ts-refclk:ptp=IEEE1588-2008:%s:%d\r\n"
            "a=mediaclk:direct=0\r\n",
            (unsigned)fl->session_id, local_ip, fl->stream_name, fl->mcast_ip,
            ptp_domain, (unsigned)fl->rtp_port, fl->sample_rate, fl->channels,
            ptime_str, use_gm, ptp_domain);
        fclose(fp);
        written++;
    }
    return written;
}

static int send_3010_page(SOCKET s,
                          const char *target_ip,
                          uint16_t port,
                          uint16_t proto,
                          uint16_t *io_seq,
                          int count,
                          const uint16_t *rx_ids,
                          const char (*tx_chs)[64],
                          const char (*tx_devs)[64]) {
    for (int start = 0; start < count; start += 32) {
        int batch = count - start;
        if (batch > 32) batch = 32;

        uint8_t pay[1400];
        memset(pay, 0, sizeof(pay));
        int str_base_pkt = 0x028C;
        int str_base_pay = str_base_pkt - 10;
        int str_len = 0;

        pay[0] = 32;
        pay[1] = (uint8_t)batch;

        for (int i = 0; i < batch; i++) {
            uint16_t rx_id = rx_ids[start + i];
            const char *tch = tx_chs ? tx_chs[start + i] : "";
            const char *tdv = tx_devs ? tx_devs[start + i] : "";
            uint16_t p_ch = 0, p_dv = 0;

            if (tch[0] && tdv[0]) {
                int l1 = (int)strlen(tch) + 1;
                int l2 = (int)strlen(tdv) + 1;
                if (str_base_pay + str_len + l1 + l2 < (int)sizeof(pay)) {
                    p_ch = (uint16_t)(str_base_pkt + str_len);
                    memcpy(pay + str_base_pay + str_len, tch, (size_t)l1);
                    str_len += l1;

                    p_dv = (uint16_t)(str_base_pkt + str_len);
                    memcpy(pay + str_base_pay + str_len, tdv, (size_t)l2);
                    str_len += l2;
                }
            }
            int roff = 2 + i * 6;
            wr16be(pay + roff + 0, rx_id);
            wr16be(pay + roff + 2, p_ch);
            wr16be(pay + roff + 4, p_dv);
        }

        uint8_t rbuf[512];
        uint16_t res_code = 0;
        int r = arc_transact(s, target_ip, port, proto, ++(*io_seq),
                             0x3010, pay, str_base_pay + str_len, rbuf, sizeof(rbuf), &res_code);
        if (r < 10 || res_code != 0x0001) return -1;
    }
    return 0;
}

static int send_3201_external_flow(SOCKET s,
                                   const char *target_ip,
                                   uint16_t port,
                                   uint16_t proto,
                                   uint16_t *io_seq,
                                   const char *src_ip,
                                   const Aes67SapFlow *flow,
                                   int num_mappings,
                                   const uint16_t *rx_ids,
                                   const uint16_t *slots) {
    if (num_mappings <= 0 || !flow || flow->channels <= 0) return 0;

    uint16_t max_rx = 1;
    for (int i = 0; i < num_mappings; i++) {
        if (rx_ids[i] > max_rx) max_rx = rx_ids[i];
    }

    uint16_t slot_count = (uint16_t)flow->channels;
    uint16_t bm_words   = (uint16_t)((max_rx + 15) / 16);
    int bm_size         = (int)bm_words * 2;
    int dest_cnt        = 1;
    int ptr_cnt         = dest_cnt + (int)slot_count + 1;

    const int RECORD_OFFSET        = 16;
    const int POINTER_TABLE_OFFSET = RECORD_OFFSET + 18;
    int bitmaps_offset      = POINTER_TABLE_OFFSET + ptr_cnt * 2;
    int bitmaps_end         = bitmaps_offset + (int)slot_count * bm_size;
    int status_offset       = (bitmaps_end + 3) & ~3;
    int identity_offset     = status_offset + 16;
    int destinations_offset = identity_offset + 32;
    int packet_size         = destinations_offset + 8;
    if (packet_size > 1400) return -1;

    uint8_t pkt_full[1400];
    memset(pkt_full, 0, (size_t)packet_size);

    wr16be(pkt_full + 10, 0x0101);
    wr16be(pkt_full + 12, (uint16_t)RECORD_OFFSET);
    wr16be(pkt_full + RECORD_OFFSET + 2,  0x0202);
    wr16be(pkt_full + RECORD_OFFSET + 12, (uint16_t)dest_cnt);
    wr16be(pkt_full + RECORD_OFFSET + 14, slot_count);
    wr16be(pkt_full + RECORD_OFFSET + 16, bm_words);

    int poff = POINTER_TABLE_OFFSET;
    wr16be(pkt_full + poff, (uint16_t)destinations_offset);
    poff += 2;

    pkt_full[destinations_offset + 0] = 8;
    pkt_full[destinations_offset + 1] = 2;
    wr16be(pkt_full + destinations_offset + 2, flow->rtp_port ? flow->rtp_port : 5004);
    struct in_addr mcast_ina;
    if (inet_pton(AF_INET, flow->mcast_ip, &mcast_ina) != 1) return -1;
    memcpy(pkt_full + destinations_offset + 4, &mcast_ina, 4);

    for (int sl = 0; sl < (int)slot_count; sl++) {
        wr16be(pkt_full + poff, (uint16_t)(bitmaps_offset + sl * bm_size));
        poff += 2;
    }
    wr16be(pkt_full + poff, (uint16_t)status_offset);

    for (int i = 0; i < num_mappings; i++) {
        uint16_t rx_id = rx_ids[i];
        uint16_t slot  = slots[i];
        if (rx_id == 0 || slot == 0 || slot > slot_count) continue;
        int z = (int)rx_id - 1;
        int woff = bitmaps_offset + ((int)slot - 1) * bm_size + (z / 16) * 2;
        uint16_t cur = rd16be(pkt_full + woff);
        wr16be(pkt_full + woff, (uint16_t)(cur | (uint16_t)(1u << (z % 16))));
    }

    wr16be(pkt_full + status_offset + 4,  0x0800);
    wr16be(pkt_full + status_offset + 12, 3);
    wr16be(pkt_full + status_offset + 14, (uint16_t)identity_offset);

    struct in_addr src_ina;
    if (inet_pton(AF_INET, src_ip, &src_ina) != 1) return -1;
    pkt_full[identity_offset + 0] = 0x10;
    wr16be(pkt_full + identity_offset + 2, 0x000B);
    memcpy(pkt_full + identity_offset + 4, &src_ina, 4);
    wr64be(pkt_full + identity_offset + 8, (uint64_t)flow->session_id);
    wr32be(pkt_full + identity_offset + 24, 0);

    uint16_t use_proto = (proto > 0x2809) ? 0x2809 : (proto ? proto : 0x2729);
    uint8_t rbuf[512];
    uint16_t res_code = 0;
    int r = arc_transact(s, target_ip, port, use_proto, ++(*io_seq),
                         0x3201, pkt_full + 10, packet_size - 10, rbuf, sizeof(rbuf), &res_code);
    return (r >= 10 && res_code == 0x0001) ? 0 : -1;
}

int aes67_arc_save_backup(const Aes67ArcDevice *dev, const char *custom_path) {
    if (!dev || dev->rx_count <= 0) return -1;
    FILE *fp = open_appdata_file("dvs_route_backup.ini", custom_path, "wb");
    if (!fp) return -1;

    fprintf(fp, "[DecoderBackup]\r\n");
    fprintf(fp, "ip=%s\r\n", dev->ip);
    fprintf(fp, "friendly_name=%s\r\n", dev->friendly_name);
    fprintf(fp, "rx_count=%d\r\n\r\n", dev->rx_count);

    for (int i = 0; i < dev->rx_count; i++) {
        const Aes67ArcChannel *ch = &dev->rx[i];
        int mode = 0;
        if (ch->is_external_aes67) mode = 2;
        else if (ch->tx_channel[0] && ch->tx_device[0]) mode = 1;

        fprintf(fp, "[RX%u]\r\n", (unsigned)ch->rx_id);
        fprintf(fp, "rx_name=%s\r\n", ch->rx_name);
        fprintf(fp, "mode=%d\r\n", mode);
        fprintf(fp, "tx_channel=%s\r\n", ch->tx_channel);
        fprintf(fp, "tx_device=%s\r\n", ch->tx_device);
        fprintf(fp, "mapped_local_ch=%d\r\n", ch->mapped_local_ch);
        fprintf(fp, "ext_mcast_ip=%s\r\n", ch->ext_mcast_ip);
        fprintf(fp, "ext_port=%u\r\n", (unsigned)ch->ext_port);
        fprintf(fp, "ext_slot=%d\r\n\r\n", ch->ext_slot);
    }
    fclose(fp);
    return 0;
}

int aes67_arc_has_backup(const char *custom_path, char *summary_out, int summary_sz) {
    FILE *fp = open_appdata_file("dvs_route_backup.ini", custom_path, "rb");
    if (!fp) {
        if (summary_out && summary_sz > 0) summary_out[0] = '\0';
        return 0;
    }
    char line[256];
    char dev_name[64] = {0};
    char first_tx_dev[64] = {0};
    int rx_cnt = 0;
    while (fgets(line, sizeof(line), fp)) {
        char *cr = strpbrk(line, "\r\n");
        if (cr) *cr = '\0';
        if (strncmp(line, "friendly_name=", 14) == 0)
            snprintf(dev_name, sizeof(dev_name), "%.63s", line + 14);
        else if (strncmp(line, "rx_count=", 9) == 0)
            rx_cnt = atoi(line + 9);
        else if (!first_tx_dev[0] && strncmp(line, "tx_device=", 10) == 0 && line[10])
            snprintf(first_tx_dev, sizeof(first_tx_dev), "%.63s", line + 10);
    }
    fclose(fp);
    if (summary_out && summary_sz > 0) {
        if (first_tx_dev[0])
            snprintf(summary_out, (size_t)summary_sz, "%s (%dch ← %s)", dev_name[0] ? dev_name : "Decoder", rx_cnt, first_tx_dev);
        else
            snprintf(summary_out, (size_t)summary_sz, "%s (%dch AES67)", dev_name[0] ? dev_name : "Decoder", rx_cnt);
    }
    return 1;
}

int aes67_arc_apply_local_routing(const char *local_ip,
                                  const Aes67ArcDevice *dev,
                                  const Aes67SapFlow *local_flows,
                                  int num_local_flows,
                                  int ch_per_flow,
                                  const int *rx_to_local_ch,
                                  char *err_buf,
                                  int err_sz) {
    if (!dev || !dev->online || dev->rx_count <= 0 || !rx_to_local_ch) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "解码器未连接");
        return -1;
    }
    if (!local_ip || !local_ip[0] || !local_flows || num_local_flows <= 0) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "请先启动本机 AES67 引擎");
        return -1;
    }
    if (ch_per_flow <= 0) ch_per_flow = 8;

    int has_native_dante = 0;
    for (int i = 0; i < dev->rx_count; i++) {
        if (!dev->rx[i].is_external_aes67 && dev->rx[i].tx_device[0]) {
            has_native_dante = 1;
            break;
        }
    }
    if (has_native_dante && !aes67_arc_has_backup(NULL, NULL, 0)) {
        aes67_arc_save_backup(dev, NULL);
    }

    SOCKET s = open_arc_socket(local_ip, 800);
    if (s == INVALID_SOCKET) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "创建控制套接字失败");
        return -1;
    }

    uint16_t seq = (uint16_t)(arc_tick_ms() & 0x7FFFu) | 0x2000u;
    uint16_t proto = dev->proto_id ? dev->proto_id : 0x2729;

    uint16_t step1_ids[AES67_ARC_MAX_RX];
    char step1_chs[AES67_ARC_MAX_RX][64];
    char step1_devs[AES67_ARC_MAX_RX][64];
    memset(step1_chs, 0, sizeof(step1_chs));
    memset(step1_devs, 0, sizeof(step1_devs));

    for (int i = 0; i < dev->rx_count; i++) {
        step1_ids[i] = dev->rx[i].rx_id;
        if (rx_to_local_ch[i] == -1 && !dev->rx[i].is_external_aes67 &&
            dev->rx[i].tx_channel[0] && dev->rx[i].tx_device[0]) {
            memcpy(step1_chs[i], dev->rx[i].tx_channel, 64);
            memcpy(step1_devs[i], dev->rx[i].tx_device, 64);
        }
    }

    if (send_3010_page(s, dev->ip, dev->arc_port, proto, &seq, dev->rx_count,
                       step1_ids, step1_chs, step1_devs) != 0) {
        closesocket(s);
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "清理旧订阅失败 (0x3010)");
        return -1;
    }

    arc_sleep_ms(30);

    for (int f = 0; f < num_local_flows; f++) {
        uint16_t f_rx_ids[AES67_ARC_MAX_RX];
        uint16_t f_slots[AES67_ARC_MAX_RX];
        int mcnt = 0;

        for (int i = 0; i < dev->rx_count; i++) {
            int lch = rx_to_local_ch[i];
            if (lch <= 0) continue;
            int flow_idx = (lch - 1) / ch_per_flow;
            int slot     = ((lch - 1) % ch_per_flow) + 1;
            if (flow_idx == f && slot <= local_flows[f].channels) {
                f_rx_ids[mcnt] = dev->rx[i].rx_id;
                f_slots[mcnt]  = (uint16_t)slot;
                mcnt++;
            }
        }

        if (mcnt > 0) {
            if (send_3201_external_flow(s, dev->ip, dev->arc_port, proto, &seq,
                                        local_ip, &local_flows[f], mcnt, f_rx_ids, f_slots) != 0) {
                closesocket(s);
                if (err_buf && err_sz > 0)
                    snprintf(err_buf, (size_t)err_sz, "写入 AES67 组播流 #%d (%s) 订阅失败 (0x3201)", f + 1, local_flows[f].mcast_ip);
                return -1;
            }
            arc_sleep_ms(15);
        }
    }

    closesocket(s);
    save_watchdog_profile(dev, rx_to_local_ch);
    return 0;
}

int aes67_arc_rename_rx_channel(const char *local_ip,
                                const Aes67ArcDevice *dev,
                                uint16_t rx_id,
                                const char *new_utf8_name) {
    if (!dev || !dev->online || rx_id == 0 || !new_utf8_name) return -1;
    int slen = (int)strlen(new_utf8_name);
    if (slen <= 0 || slen > 30) return -1;

    SOCKET s = open_arc_socket(local_ip, 600);
    if (s == INVALID_SOCKET) return -1;

    uint8_t pay[64];
    memset(pay, 0, sizeof(pay));
    pay[0] = 0x02;
    pay[1] = 0x01;
    wr16be(pay + 2, rx_id);
    wr16be(pay + 4, 0x0014);
    memcpy(pay + 10, new_utf8_name, (size_t)slen + 1);

    uint16_t seq = (uint16_t)(arc_tick_ms() & 0x7FFFu) | 0x3000u;
    uint16_t proto = dev->proto_id ? dev->proto_id : 0x2729;
    uint8_t rbuf[256];
    uint16_t res_code = 0;
    int r = arc_transact(s, dev->ip, dev->arc_port, proto, seq,
                         0x3001, pay, 10 + slen + 1, rbuf, sizeof(rbuf), &res_code);
    closesocket(s);
    return (r >= 10 && res_code == 0x0001) ? 0 : -1;
}

int aes67_arc_restore_backup(const char *local_ip,
                             const Aes67ArcDevice *dev,
                             const Aes67SapFlow *local_flows,
                             int num_local_flows,
                             int ch_per_flow,
                             const char *custom_path,
                             char *err_buf,
                             int err_sz) {
    if (!dev || !dev->online) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "解码器未连接");
        return -1;
    }
    FILE *fp = open_appdata_file("dvs_route_backup.ini", custom_path, "rb");
    if (!fp) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "未找到备份文件");
        return -1;
    }

    int modes[AES67_ARC_MAX_RX] = {0};
    char tx_chs[AES67_ARC_MAX_RX][64];
    char tx_devs[AES67_ARC_MAX_RX][64];
    int local_chs[AES67_ARC_MAX_RX] = {0};
    memset(tx_chs, 0, sizeof(tx_chs));
    memset(tx_devs, 0, sizeof(tx_devs));

    int cur_idx = -1;
    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        char *cr = strpbrk(line, "\r\n");
        if (cr) *cr = '\0';
        if (strncmp(line, "[RX", 3) == 0) {
            int id = atoi(line + 3);
            cur_idx = -1;
            for (int i = 0; i < dev->rx_count; i++) {
                if ((int)dev->rx[i].rx_id == id) { cur_idx = i; break; }
            }
        } else if (cur_idx >= 0) {
            if (strncmp(line, "mode=", 5) == 0) modes[cur_idx] = atoi(line + 5);
            else if (strncmp(line, "tx_channel=", 11) == 0) snprintf(tx_chs[cur_idx], 64, "%.63s", line + 11);
            else if (strncmp(line, "tx_device=", 10) == 0)  snprintf(tx_devs[cur_idx], 64, "%.63s", line + 10);
            else if (strncmp(line, "mapped_local_ch=", 16) == 0) local_chs[cur_idx] = atoi(line + 16);
        }
    }
    fclose(fp);

    SOCKET s = open_arc_socket(local_ip, 800);
    if (s == INVALID_SOCKET) return -1;

    uint16_t rx_ids[AES67_ARC_MAX_RX];
    char use_chs[AES67_ARC_MAX_RX][64];
    char use_devs[AES67_ARC_MAX_RX][64];
    int has_aes67 = 0;
    for (int i = 0; i < dev->rx_count; i++) {
        rx_ids[i] = dev->rx[i].rx_id;
        if (modes[i] == 1 && tx_chs[i][0] && tx_devs[i][0]) {
            memcpy(use_chs[i], tx_chs[i], 64);
            memcpy(use_devs[i], tx_devs[i], 64);
        } else {
            use_chs[i][0] = '\0';
            use_devs[i][0] = '\0';
            if (modes[i] == 2 && local_chs[i] > 0) has_aes67 = 1;
        }
    }

    uint16_t seq = (uint16_t)(arc_tick_ms() & 0x7FFFu) | 0x5000u;
    uint16_t proto = dev->proto_id ? dev->proto_id : 0x2729;
    int rc = send_3010_page(s, dev->ip, dev->arc_port, proto, &seq, dev->rx_count, rx_ids, use_chs, use_devs);
    closesocket(s);
    if (rc != 0) {
        if (err_buf && err_sz > 0) snprintf(err_buf, (size_t)err_sz, "还原 Dante 路由失败 (0x3010)");
        return -1;
    }

    if (has_aes67 && local_flows && num_local_flows > 0) {
        arc_sleep_ms(25);
        return aes67_arc_apply_local_routing(local_ip, dev, local_flows, num_local_flows,
                                             ch_per_flow, local_chs, err_buf, err_sz);
    }
    clear_watchdog_profile();
    return 0;
}

void aes67_arc_build_inherited_map(const Aes67ArcDevice *dev,
                                   int max_local_channels,
                                   int *out_rx_to_local_ch) {
    if (!dev || !out_rx_to_local_ch) return;
    if (max_local_channels <= 0) max_local_channels = 16;

    int backup_ch[AES67_ARC_MAX_RX] = {0};
    FILE *fp = open_appdata_file("dvs_route_backup.ini", NULL, "rb");
    if (fp) {
        int cur_idx = -1;
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            char *cr = strpbrk(line, "\r\n");
            if (cr) *cr = '\0';
            if (strncmp(line, "[RX", 3) == 0) {
                int id = atoi(line + 3);
                cur_idx = -1;
                for (int i = 0; i < dev->rx_count; i++) {
                    if ((int)dev->rx[i].rx_id == id) { cur_idx = i; break; }
                }
            } else if (cur_idx >= 0 && strncmp(line, "tx_channel=", 11) == 0) {
                int n = atoi(line + 11);
                if (n >= 1 && n <= AES67_ARC_MAX_RX) backup_ch[cur_idx] = n;
            }
        }
        fclose(fp);
    }

    for (int i = 0; i < dev->rx_count; i++) {
        int chosen = 0;
        if (dev->rx[i].mapped_local_ch >= 1 && dev->rx[i].mapped_local_ch <= max_local_channels) {
            chosen = dev->rx[i].mapped_local_ch;
        } else if (dev->rx[i].tx_channel[0]) {
            int n = atoi(dev->rx[i].tx_channel);
            if (n >= 1 && n <= max_local_channels) chosen = n;
        }
        if (chosen == 0 && backup_ch[i] >= 1 && backup_ch[i] <= max_local_channels) {
            chosen = backup_ch[i];
        }
        if (chosen == 0 && (int)dev->rx[i].rx_id <= max_local_channels) {
            chosen = (int)dev->rx[i].rx_id;
        }
        out_rx_to_local_ch[i] = chosen;
    }
}

static int is_ascii_alpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i]) {
            unsigned char a = (unsigned char)p[i];
            unsigned char b = (unsigned char)needle[i];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
            if (a != b) break;
            i++;
        }
        if (i == nl) return 1;
    }
    return 0;
}

/* Word-boundary case-insensitive token match for short abbreviations (FL, FR, SL, TBR, etc.) */
static int ci_token(const char *hay, const char *tok) {
    if (!hay || !tok || !tok[0]) return 0;
    size_t tl = strlen(tok);
    for (const char *p = hay; *p; p++) {
        if (p > hay && is_ascii_alpha(p[-1])) continue;
        size_t i = 0;
        while (i < tl && p[i]) {
            unsigned char a = (unsigned char)p[i];
            unsigned char b = (unsigned char)tok[i];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
            if (a != b) break;
            i++;
        }
        if (i == tl && !is_ascii_alpha(p[i])) return 1;
    }
    return 0;
}

int aes67_arc_build_semantic_map(const Aes67ArcDevice *dev,
                                 int max_local_channels,
                                 int *out_rx_to_local_ch) {
    if (!dev || !out_rx_to_local_ch) return 0;
    if (max_local_channels <= 0) max_local_channels = 16;

    int has_wide_or_topmid = 0;
    for (int i = 0; i < dev->rx_count; i++) {
        const char *nm = dev->rx[i].rx_name;
        if (strstr(nm, "宽") || strstr(nm, "中空") || strstr(nm, "中天") ||
            ci_has(nm, "wide") || ci_token(nm, "tsl") || ci_token(nm, "tsr")) {
            has_wide_or_topmid = 1;
            break;
        }
    }

    int is_51_bed = (max_local_channels == 6 || max_local_channels == 10);
    int used[AES67_ARC_MAX_RX + 1] = {0};
    int matched = 0;

    for (int i = 0; i < dev->rx_count; i++) {
        const char *nm = dev->rx[i].rx_name;
        int is_top  = (strstr(nm, "天空") != NULL || strstr(nm, "顶") != NULL || strstr(nm, "空") != NULL ||
                       ci_has(nm, "top") || ci_has(nm, "height") || ci_has(nm, "ceil") ||
                       ci_token(nm, "tfl") || ci_token(nm, "tfr") ||
                       ci_token(nm, "tbl") || ci_token(nm, "tbr") ||
                       ci_token(nm, "tsl") || ci_token(nm, "tsr") ||
                       ci_token(nm, "hl")  || ci_token(nm, "hr"));
        int is_L    = (strstr(nm, "左") != NULL || ci_has(nm, "left")  || ci_token(nm, "l"));
        int is_R    = (strstr(nm, "右") != NULL || ci_has(nm, "right") || ci_token(nm, "r"));
        int is_F    = (strstr(nm, "前") != NULL || ci_has(nm, "front"));
        int is_B    = (strstr(nm, "后") != NULL || ci_has(nm, "back") || ci_has(nm, "rear"));
        int is_side = (strstr(nm, "侧") != NULL || ci_has(nm, "side"));
        int is_wide = (strstr(nm, "宽") != NULL || ci_has(nm, "wide"));
        int is_mid  = (strstr(nm, "中") != NULL || ci_has(nm, "mid"));

        int ch = 0;
        if (strstr(nm, "炮") || strstr(nm, "超低") || strstr(nm, "低音") ||
            ci_token(nm, "lfe") || ci_has(nm, "sub")) {
            ch = (max_local_channels == 3) ? 3 : 4;
        } else if (!is_top && (strstr(nm, "中置") || ci_token(nm, "c") || ci_has(nm, "center") || ci_token(nm, "fc"))) {
            ch = 3;
        } else if (is_top) {
            int base_t = is_51_bed ? 7 : 9;
            if ((is_F && is_L) || ci_token(nm, "tfl") || ci_token(nm, "hl")) ch = base_t + 0;
            else if ((is_F && is_R) || ci_token(nm, "tfr") || ci_token(nm, "hr")) ch = base_t + 1;
            else if ((is_B && is_L) || ci_token(nm, "tbl")) ch = base_t + 2;
            else if ((is_B && is_R) || ci_token(nm, "tbr")) ch = base_t + 3;
            else if (has_wide_or_topmid && ((is_mid && is_L) || ci_token(nm, "tsl"))) ch = 15;
            else if (has_wide_or_topmid && ((is_mid && is_R) || ci_token(nm, "tsr"))) ch = 16;
        } else if (is_wide && has_wide_or_topmid) {
            if (is_L || ci_token(nm, "wl")) ch = 13;
            else if (is_R || ci_token(nm, "wr")) ch = 14;
        } else if (is_side || ci_token(nm, "sl") || ci_token(nm, "sr")) {
            if (is_L || ci_token(nm, "sl")) ch = is_51_bed ? 5 : 7;
            else if (is_R || ci_token(nm, "sr")) ch = is_51_bed ? 6 : 8;
        } else if (is_B || ci_token(nm, "bl") || ci_token(nm, "br")) {
            if (is_L || ci_token(nm, "bl")) ch = 5;
            else if (is_R || ci_token(nm, "br")) ch = 6;
        } else if (is_F || ci_token(nm, "fl") || ci_token(nm, "fr") ||
                   (max_local_channels == 2 && (is_L || is_R))) {
            if (is_L || ci_token(nm, "fl")) ch = 1;
            else if (is_R || ci_token(nm, "fr")) ch = 2;
        } else if (strstr(nm, "环绕") || ci_has(nm, "sur")) {
            if (is_L) ch = is_51_bed ? 5 : 7;
            else if (is_R) ch = is_51_bed ? 6 : 8;
        }

        if (ch >= 1 && ch <= max_local_channels && !used[ch]) {
            out_rx_to_local_ch[i] = ch;
            used[ch] = 1;
            matched++;
        } else {
            out_rx_to_local_ch[i] = 0;
        }
    }

    /* Fill remaining pure-numeric spare channels (e.g. "13".."16") if free */
    for (int i = 0; i < dev->rx_count; i++) {
        if (out_rx_to_local_ch[i] != 0) continue;
        int n = atoi(dev->rx[i].rx_name);
        if (n >= 1 && n <= max_local_channels && !used[n]) {
            out_rx_to_local_ch[i] = n;
            used[n] = 1;
        } else if ((int)dev->rx[i].rx_id <= max_local_channels && !used[dev->rx[i].rx_id]) {
            out_rx_to_local_ch[i] = (int)dev->rx[i].rx_id;
            used[dev->rx[i].rx_id] = 1;
        }
    }
    return matched;
}

/* ---- 224.0.0.233:8708 ConMon 1Hz Hardware Heartbeat Telemetry ---- */
uintptr_t aes67_hb_open_socket(const char *local_ip) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return (uintptr_t)INVALID_SOCKET;

    arc_set_reuse(s);
    arc_set_nonblock(s);

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(8708);
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) != 0) {
        closesocket(s);
        return (uintptr_t)INVALID_SOCKET;
    }

    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof(mreq));
    inet_pton(AF_INET, "224.0.0.233", &mreq.imr_multiaddr);
    if (local_ip && local_ip[0] && inet_pton(AF_INET, local_ip, &mreq.imr_interface) == 1) {
        setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof(mreq));
    } else {
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof(mreq));
    }
    return (uintptr_t)s;
}

void aes67_hb_close_socket(uintptr_t sock) {
    SOCKET s = (SOCKET)sock;
#ifdef _WIN32
    if (s != INVALID_SOCKET && s != 0) closesocket(s);
#else
    if (s != INVALID_SOCKET) closesocket(s);
#endif
}

void aes67_hb_rejoin_multicast(uintptr_t sock, const char *local_ip) {
    SOCKET s = (SOCKET)sock;
#ifdef _WIN32
    if (s == INVALID_SOCKET || s == 0) return;
#else
    if (s == INVALID_SOCKET) return;
#endif
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof(mreq));
    inet_pton(AF_INET, "224.0.0.233", &mreq.imr_multiaddr);
    if (!local_ip || !local_ip[0] || inet_pton(AF_INET, local_ip, &mreq.imr_interface) != 1)
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, (const char *)&mreq, sizeof(mreq));
    setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP,  (const char *)&mreq, sizeof(mreq));
}

int aes67_hb_poll_socket(uintptr_t sock, const char *local_ip,
                         const char *prefer_ip, Aes67HwHeartbeat *out_hb) {
    SOCKET s = (SOCKET)sock;
#ifdef _WIN32
    if (s == INVALID_SOCKET || s == 0 || !out_hb) return 0;
#else
    if (s == INVALID_SOCKET || !out_hb) return 0;
#endif

    int got = 0;
    uint8_t pkt[2048];
    for (int loop = 0; loop < 8; loop++) {
        struct sockaddr_in from;
        arc_socklen_t flen = (arc_socklen_t)sizeof(from);
        int r = (int)recvfrom(s, (char *)pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &flen);
        if (r < 32) break;
        if (rd16be(pkt) != 0xFFFE) continue;
        if (memcmp(pkt + 16, "Audinate", 8) != 0) continue;

        char sip[32] = {0};
        inet_ntop(AF_INET, &from.sin_addr, sip, sizeof(sip));
        if (!sip[0]) continue;
        if (local_ip && local_ip[0] && strcmp(sip, local_ip) == 0) continue; /* skip local PC DVS */
        if (prefer_ip && prefer_ip[0] && got && strcmp(sip, prefer_ip) != 0) continue;

        Aes67HwHeartbeat hb;
        memset(&hb, 0, sizeof(hb));
        snprintf(hb.src_ip, sizeof(hb.src_ip), "%s", sip);
        memcpy(hb.mac, pkt + 8, 6);
        for (int c = 0; c < AES67_ARC_MAX_RX; c++) hb.ch_db[c] = -127;

        int off = 32;
        while (off + 8 <= r) {
            uint16_t blen  = rd16be(pkt + off + 0);
            uint16_t btype = rd16be(pkt + off + 2);
            if (blen < 8 || off + (int)blen > r) break;

            if (btype == 0x8001 && blen >= 16) {
                int32_t ppb = (int32_t)rd32be(pkt + off + 12);
                hb.clock_ppm = (double)ppb / 1000.0;
            } else if (btype == 0x8000 && blen >= 36) {
                uint32_t rx_bps = rd32be(pkt + off + 24);
                uint32_t rx_err = rd32be(pkt + off + 32);
                hb.rx_mbps = (double)rx_bps * 8.0 / 1e6;
                hb.rx_err_delta = rx_err;
            } else if (btype == 0x8002 && blen >= 25) {
                uint16_t nch = rd16be(pkt + off + 16);
                if (nch > AES67_ARC_MAX_RX) nch = AES67_ARC_MAX_RX;
                hb.ch_count = (int)nch;
                for (int c = 0; c < (int)nch && (off + 24 + c) < (off + (int)blen); c++) {
                    uint8_t lv = pkt[off + 24 + c];
                    hb.ch_db[c] = (lv == 0xFE) ? -127 : ((lv == 0xFF) ? 0 : -(int8_t)(lv > 120 ? 120 : lv));
                }
            } else if (btype == 0x8003 && blen >= 24) {
                uint16_t n_ent = rd16be(pkt + off + 12);
                uint16_t e_off = rd16be(pkt + off + 16);
                uint32_t sr    = rd32be(pkt + off + 20);
                if (sr >= 32000 && sr <= 192000 && e_off >= 20) {
                    uint32_t max_samp = 0;
                    for (int i = 0; i < (int)n_ent && (int)e_off + (i + 1) * 4 <= (int)blen; i++) {
                        uint32_t sv = rd32be(pkt + off + e_off + i * 4);
                        if (sv == 0) continue;
                        /* Dante/Hex4000 encodes signed 16-bit sample phase error in low 16 bits (e.g. 0x0000FFFC = -4 spl) */
                        int16_t s16 = (int16_t)(sv & 0xFFFFu);
                        uint32_t abs_s = (uint32_t)(s16 < 0 ? -(int)s16 : (int)s16);
                        if (abs_s < (sr / 2) && abs_s > max_samp) max_samp = abs_s;
                    }
                    hb.fpga_max_lat_us = (double)max_samp * 1e6 / (double)sr;
                }
            } else if (btype == 0x8004 && blen >= 20) {
                uint16_t n_ent = rd16be(pkt + off + 12);
                uint16_t e_off = rd16be(pkt + off + 16);
                if (e_off >= 16) {
                    uint32_t late_sum = 0;
                    for (int i = 0; i < (int)n_ent && (int)e_off + (i + 1) * 4 <= (int)blen; i++) {
                        late_sum += rd32be(pkt + off + e_off + i * 4);
                    }
                    hb.fpga_late_delta = late_sum;
                }
            }
            off += (int)blen;
        }

        *out_hb = hb;
        got = 1;
    }
    return got;
}

int aes67_arc_watchdog_heal(const char *local_ip,
                            const char *hint_ip,
                            const Aes67SapFlow *local_flows,
                            int num_local_flows,
                            int ch_per_flow) {
    if (!local_ip || !local_ip[0] || !local_flows || num_local_flows <= 0) return 0;

    char prof_ip[32] = {0};
    uint16_t prof_port = AES67_ARC_DEFAULT_PORT;
    int prof_cnt = 0;
    int prof_map[AES67_ARC_MAX_RX] = {0};
    if (load_watchdog_profile(prof_ip, sizeof(prof_ip), &prof_port, &prof_cnt, prof_map) != 0)
        return 0;

    const char *use_ip = prof_ip[0] ? prof_ip : hint_ip;
    if (!use_ip || !use_ip[0]) return 0;

    Aes67ArcDevice dev;
    if (aes67_arc_query_device(local_ip, use_ip, prof_port, local_flows, num_local_flows, ch_per_flow, &dev) != 0 || !dev.online)
        return 0;

    int max_local_ch = 0;
    for (int f = 0; f < num_local_flows; f++) max_local_ch += local_flows[f].channels;

    int need_heal = 0;
    for (int i = 0; i < dev.rx_count && i < prof_cnt; i++) {
        int want_ch = prof_map[i];
        if (want_ch > max_local_ch) {
            prof_map[i] = 0;
            want_ch = 0;
        }
        if (want_ch > 0) {
            if (!dev.rx[i].is_external_aes67 || dev.rx[i].mapped_local_ch != want_ch || dev.rx[i].rx_status != 0x0101) {
                need_heal = 1;
                break;
            }
        }
    }
    if (!need_heal) return 0;

    char dummy[128];
    if (aes67_arc_apply_local_routing(local_ip, &dev, local_flows, num_local_flows,
                                      ch_per_flow, prof_map, dummy, sizeof(dummy)) == 0) {
        return 1;
    }
    return 0;
}
