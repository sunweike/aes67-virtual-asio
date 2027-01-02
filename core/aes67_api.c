#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <shlobj.h>
#include <windows.h>

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aes67_api.h"
#include "aes67_config.h"

struct Aes67ApiServer {
    Aes67Engine  *engine;
    SOCKET        listen_sock;
    int           bound_port;
    HANDLE        thread;
    volatile LONG stop_flag;
};

static void write_endpoint_discovery_file(int port, int active) {
    wchar_t appdata[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata)))
        return;
    wchar_t dir[MAX_PATH] = {0};
    _snwprintf(dir, MAX_PATH, L"%ls\\AES67VirtualSoundcard", appdata);
    CreateDirectoryW(dir, NULL);

    wchar_t path[MAX_PATH] = {0};
    _snwprintf(path, MAX_PATH, L"%ls\\api_endpoint.json", dir);
    if (!active) {
        DeleteFileW(path);
        return;
    }
    FILE *fp = _wfopen(path, L"wb");
    if (!fp) return;
    fprintf(fp,
        "{\n"
        "  \"service\": \"aes67-virtual-asio\",\n"
        "  \"version\": \"3.9.2\",\n"
        "  \"active\": true,\n"
        "  \"host\": \"127.0.0.1\",\n"
        "  \"port\": %d,\n"
        "  \"base_url\": \"http://127.0.0.1:%d/api/v1\",\n"
        "  \"pid\": %lu,\n"
        "  \"shm_name\": \"Local\\\\AES67VSC_SHM_V6\"\n"
        "}\n",
        port, port, (unsigned long)GetCurrentProcessId());
    fclose(fp);
}

/* Lightweight query-string & flat JSON key extractor (supports float/int/bool values) */
static int extract_param_number(const char *query, const char *body, const char *key, float *out_val) {
    size_t klen = strlen(key);
    /* 1. Check URL query string (?key=val&...) */
    if (query && query[0]) {
        const char *p = query;
        while (*p) {
            if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
                const char *v = p + klen + 1;
                if (_strnicmp(v, "true", 4) == 0) { *out_val = 1.0f; return 1; }
                if (_strnicmp(v, "false", 5) == 0) { *out_val = 0.0f; return 1; }
                char *endp = NULL;
                double d = strtod(v, &endp);
                if (endp != v && isfinite(d)) { *out_val = (float)d; return 1; }
            }
            const char *amp = strchr(p, '&');
            if (!amp) break;
            p = amp + 1;
        }
    }
    /* 2. Check JSON body ({"key": val}) */
    if (body && body[0]) {
        char pat[64];
        snprintf(pat, sizeof(pat), "\"%s\"", key);
        const char *p = strstr(body, pat);
        if (p) {
            p += strlen(pat);
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (*p == ':') {
                p++;
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '"') p++;
                if (_strnicmp(p, "true", 4) == 0) { *out_val = 1.0f; return 1; }
                if (_strnicmp(p, "false", 5) == 0) { *out_val = 0.0f; return 1; }
                char *endp = NULL;
                double d = strtod(p, &endp);
                if (endp != p && isfinite(d)) { *out_val = (float)d; return 1; }
            }
        }
    }
    return 0;
}

static void json_escape_copy(const char *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 3 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = (char)c;
        } else if (c >= 0x20) {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

static int build_volume_json(Aes67Shm *shm, char *buf, int cap) {
    float v_db = shm->master_vol_db;
    float m_db = shm->max_vol_db;
    if (v_db > m_db) v_db = m_db;
    float pct = aes67_vol_db_to_pct(v_db);
    float max_pct = aes67_vol_db_to_pct(m_db);
    float eff_db = shm->master_mute ? -120.0f : (v_db - (shm->master_dim ? 20.0f : 0.0f));
    return snprintf(buf, (size_t)cap,
        "{\"ok\":true,\"volume_db\":%.2f,\"volume_pct\":%.1f,\"max_volume_db\":%.2f,"
        "\"max_volume_pct\":%.1f,\"effective_db\":%.2f,\"muted\":%s,\"dimmed\":%s,"
        "\"anticlip_enabled\":%s,\"anticlip_hits\":%lld,\"anticlip_max_gr_db\":%.2f}",
        v_db, pct, m_db, max_pct, eff_db,
        shm->master_mute ? "true" : "false",
        shm->master_dim ? "true" : "false",
        shm->anticlip_enabled ? "true" : "false",
        (long long)shm->stat_anticlip_hits,
        shm->anticlip_max_gr_db);
}

static int build_full_status_json(Aes67Engine *eng, int api_port, char *buf, int cap) {
    Aes67Shm *shm = aes67_engine_shm(eng);
    if (!shm) return snprintf(buf, (size_t)cap, "{\"ok\":false,\"error\":\"shm_unavailable\"}");

    float v_db = shm->master_vol_db;
    float m_db = shm->max_vol_db;
    if (v_db > m_db) v_db = m_db;
    float pct = aes67_vol_db_to_pct(v_db);
    float max_pct = aes67_vol_db_to_pct(m_db);
    float eff_db = shm->master_mute ? -120.0f : (v_db - (shm->master_dim ? 20.0f : 0.0f));

    char nic_esc[128], client_esc[128], gm_esc[64];
    json_escape_copy(shm->nic_name, nic_esc, sizeof(nic_esc));
    json_escape_copy(shm->client_name, client_esc, sizeof(client_esc));
    json_escape_copy(shm->ptp_gm_ip, gm_esc, sizeof(gm_esc));

    int nch = shm->num_channels;
    if (nch < 1) nch = 1;
    if (nch > AES67VSC_MAX_CHANNELS) nch = AES67VSC_MAX_CHANNELS;

    char peaks[1024];
    int ppos = 0;
    ppos += snprintf(peaks + ppos, sizeof(peaks) - (size_t)ppos, "[");
    for (int c = 0; c < nch && ppos < (int)sizeof(peaks) - 24; c++) {
        ppos += snprintf(peaks + ppos, sizeof(peaks) - (size_t)ppos,
                         "%s%.1f", (c > 0 ? "," : ""), shm->peak_db[c]);
    }
    snprintf(peaks + ppos, sizeof(peaks) - (size_t)ppos, "]");

    double ring_ms = (shm->sample_rate > 0)
        ? ((double)shm->ring_fill_frames * 1000.0 / (double)shm->sample_rate)
        : 0.0;

    return snprintf(buf, (size_t)cap,
        "{"
        "\"ok\":true,"
        "\"service\":\"aes67-virtual-asio\","
        "\"version\":\"3.9.2\","
        "\"api_port\":%d,"
        "\"engine_running\":%s,"
        "\"idle_eco_active\":%s,"
        "\"sample_rate\":%d,"
        "\"channels\":%d,"
        "\"volume_db\":%.2f,"
        "\"volume_pct\":%.1f,"
        "\"max_volume_db\":%.2f,"
        "\"max_volume_pct\":%.1f,"
        "\"effective_db\":%.2f,"
        "\"muted\":%s,"
        "\"dimmed\":%s,"
        "\"anticlip_enabled\":%s,"
        "\"anticlip_cur_gr_db\":%.2f,"
        "\"anticlip_max_gr_db\":%.2f,"
        "\"anticlip_hits\":%lld,"
        "\"nic_name\":\"%s\","
        "\"nic_ip\":\"%s\","
        "\"ptp_locked\":%s,"
        "\"ptp_gm_ip\":\"%s\","
        "\"ptp_offset_us\":%.2f,"
        "\"ptp_ts_source\":\"%s\","
        "\"tx_ts_source\":\"%s\","
        "\"tx_send_us\":%.2f,"
        "\"tx_core_id\":%d,"
        "\"tx_jitter_p50_us\":%.2f,"
        "\"tx_jitter_p99_us\":%.2f,"
        "\"tx_jitter_p999_us\":%.2f,"
        "\"tx_jitter_max_us\":%.2f,"
        "\"hw_decoder_online\":%s,"
        "\"hw_fpga_jitter_us\":%.2f,"
        "\"hw_late_packets\":%lld,"
        "\"asio_driver\":\"AES67 Virtual ASIO\","
        "\"asio_client\":\"%s\","
        "\"asio_streaming\":%s,"
        "\"ring_fill_ms\":%.2f,"
        "\"underruns\":%lld,"
        "\"overruns\":%lld,"
        "\"peaks_db\":%s"
        "}",
        api_port,
        aes67_engine_is_running(eng) ? "true" : "false",
        shm->idle_eco_active ? "true" : "false",
        (int)shm->sample_rate,
        nch,
        v_db, pct, m_db, max_pct, eff_db,
        shm->master_mute ? "true" : "false",
        shm->master_dim ? "true" : "false",
        shm->anticlip_enabled ? "true" : "false",
        shm->anticlip_cur_gr_db,
        shm->anticlip_max_gr_db,
        (long long)shm->stat_anticlip_hits,
        nic_esc, shm->nic_ip,
        shm->ptp_locked ? "true" : "false",
        gm_esc,
        shm->ptp_offset_us,
        (shm->ts_source == 2) ? "hardware_1588" : (shm->ts_source ? "ndis_kernel" : "user_qpc"),
        (shm->tx_ts_source == 2) ? "hardware_1588_tx" : ((shm->tx_ts_source == 1) ? "ndis_kernel_tx" : "post_sendto_qpc"),
        shm->tx_send_us,
        (int)shm->tx_core_id,
        shm->tx_jitter_p50_us,
        shm->tx_jitter_p99_us,
        shm->tx_jitter_p999_us,
        shm->tx_jitter_max_us,
        shm->hw_hb_online ? "true" : "false",
        shm->hw_fpga_max_lat_us,
        (long long)shm->hw_fpga_late_pkts,
        client_esc,
        shm->client_streaming ? "true" : "false",
        ring_ms,
        (long long)shm->stat_underruns,
        (long long)shm->stat_overruns,
        peaks);
}

static void send_http_json(SOCKET cs, int status_code, const char *status_text, const char *json_body) {
    int blen = json_body ? (int)strlen(json_body) : 0;
    char pkt[4096];
    int hlen = snprintf(pkt, sizeof(pkt),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %d\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        status_code, status_text, blen);
    /* Coalesce HTTP headers + JSON body into a single atomic send() syscall (<0.08ms zero-Nagle response!) */
    if (hlen > 0 && blen > 0 && hlen + blen < (int)sizeof(pkt)) {
        memcpy(pkt + hlen, json_body, (size_t)blen);
        send(cs, pkt, hlen + blen, 0);
    } else {
        if (hlen > 0) send(cs, pkt, hlen, 0);
        if (blen > 0) send(cs, json_body, blen, 0);
    }
}

static void notify_preamp_dirty(Aes67Shm *shm) {
    InterlockedIncrement((volatile LONG *)&shm->preamp_DirtySeq);
}

static void handle_client_request(Aes67ApiServer *srv, SOCKET cs) {
    BOOL nodelay = TRUE;
    setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay, sizeof(nodelay));
    DWORD tv = 400;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
    setsockopt(cs, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));

    char req[4096];
    int total = 0;
    int hdr_end = -1;
    int content_len = 0;

    while (total < (int)sizeof(req) - 1) {
        int r = recv(cs, req + total, (int)sizeof(req) - 1 - total, 0);
        if (r <= 0) break;
        total += r;
        req[total] = '\0';
        if (hdr_end < 0) {
            char * sep = strstr(req, "\r\n\r\n");
            if (sep) {
                hdr_end = (int)(sep - req) + 4;
                const char *cl = strstr(req, "Content-Length:");
                if (!cl) cl = strstr(req, "content-length:");
                if (cl) content_len = atoi(cl + 15);
            }
        }
        if (hdr_end >= 0 && total >= hdr_end + content_len) break;
    }
    if (total <= 0) return;

    char method[16] = {0};
    char uri[512] = {0};
    if (sscanf(req, "%15s %511s", method, uri) != 2) return;

    if (_stricmp(method, "OPTIONS") == 0) {
        send_http_json(cs, 200, "OK", "");
        return;
    }

    char path[256] = {0};
    const char *query = "";
    const char *qmark = strchr(uri, '?');
    if (qmark) {
        size_t plen = (size_t)(qmark - uri);
        if (plen >= sizeof(path)) plen = sizeof(path) - 1;
        memcpy(path, uri, plen);
        path[plen] = '\0';
        query = qmark + 1;
    } else {
        snprintf(path, sizeof(path), "%s", uri);
    }
    const char *body = (hdr_end >= 0 && hdr_end <= total) ? (req + hdr_end) : "";

    Aes67Shm *shm = aes67_engine_shm(srv->engine);
    if (!shm) {
        send_http_json(cs, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"engine_not_ready\"}");
        return;
    }

    char out[3072];
    if (strcmp(path, "/") == 0 || strcmp(path, "/api/v1/ping") == 0 || strcmp(path, "/ping") == 0) {
        snprintf(out, sizeof(out),
                 "{\"ok\":true,\"service\":\"aes67-virtual-asio\",\"version\":\"3.9.2\","
                 "\"asio_driver\":\"AES67 Virtual ASIO\",\"api_port\":%d,\"pid\":%lu}",
                 srv->bound_port, (unsigned long)GetCurrentProcessId());
        send_http_json(cs, 200, "OK", out);
        return;
    }

    if (strcmp(path, "/api/v1/reset_stats") == 0 || strcmp(path, "/reset_stats") == 0) {
        aes67_engine_reset_stats(srv->engine);
        send_http_json(cs, 200, "OK", "{\"ok\":true,\"reset\":true}");
        return;
    }

    if (strcmp(path, "/api/v1/status") == 0 || strcmp(path, "/status") == 0) {
        build_full_status_json(srv->engine, srv->bound_port, out, (int)sizeof(out));
        send_http_json(cs, 200, "OK", out);
        return;
    }

    if (strcmp(path, "/api/v1/volume") == 0 || strcmp(path, "/volume") == 0) {
        float v_db = shm->master_vol_db;
        float m_db = shm->max_vol_db;
        int   mute = shm->master_mute;
        int   dim  = shm->master_dim;
        int   changed = 0;
        float val = 0.0f;

        if (extract_param_number(query, body, "max_db", &val)) {
            if (val > 0.0f) val = 0.0f;
            if (val < -36.0f) val = -36.0f;
            m_db = val;
            changed = 1;
        }
        if (extract_param_number(query, body, "db", &val)) {
            v_db = val;
            changed = 1;
        } else if (extract_param_number(query, body, "pct", &val)) {
            v_db = aes67_vol_pct_to_db(val);
            changed = 1;
        }
        if (extract_param_number(query, body, "step_db", &val)) {
            v_db += val;
            changed = 1;
        }
        if (extract_param_number(query, body, "step_pct", &val)) {
            float cur_pct = aes67_vol_db_to_pct(v_db);
            v_db = aes67_vol_pct_to_db(cur_pct + val);
            changed = 1;
        }
        if (extract_param_number(query, body, "mute", &val)) {
            mute = (val != 0.0f) ? 1 : 0;
            changed = 1;
        }
        if (extract_param_number(query, body, "dim", &val)) {
            dim = (val != 0.0f) ? 1 : 0;
            changed = 1;
        }
        if (extract_param_number(query, body, "anticlip", &val)) {
            shm->anticlip_enabled = (val != 0.0f) ? 1 : 0;
            changed = 1;
        }

        if (changed) {
            aes67_engine_set_preamp(srv->engine, v_db, m_db, mute, dim);
            notify_preamp_dirty(shm);
        }
        build_volume_json(shm, out, (int)sizeof(out));
        send_http_json(cs, 200, "OK", out);
        return;
    }

    if (strcmp(path, "/api/v1/mute") == 0 || strcmp(path, "/mute") == 0) {
        int mute = shm->master_mute;
        float val = 0.0f;
        if (extract_param_number(query, body, "toggle", &val) && val != 0.0f) {
            mute = !mute;
        } else if (extract_param_number(query, body, "mute", &val)) {
            mute = (val != 0.0f) ? 1 : 0;
        } else if (_stricmp(method, "POST") == 0) {
            mute = !mute;
        }
        aes67_engine_set_preamp(srv->engine, shm->master_vol_db, shm->max_vol_db, mute, shm->master_dim);
        notify_preamp_dirty(shm);
        build_volume_json(shm, out, (int)sizeof(out));
        send_http_json(cs, 200, "OK", out);
        return;
    }

    if (strcmp(path, "/api/v1/dim") == 0 || strcmp(path, "/dim") == 0) {
        int dim = shm->master_dim;
        float val = 0.0f;
        if (extract_param_number(query, body, "toggle", &val) && val != 0.0f) {
            dim = !dim;
        } else if (extract_param_number(query, body, "dim", &val)) {
            dim = (val != 0.0f) ? 1 : 0;
        } else if (_stricmp(method, "POST") == 0) {
            dim = !dim;
        }
        aes67_engine_set_preamp(srv->engine, shm->master_vol_db, shm->max_vol_db, shm->master_mute, dim);
        notify_preamp_dirty(shm);
        build_volume_json(shm, out, (int)sizeof(out));
        send_http_json(cs, 200, "OK", out);
        return;
    }

    send_http_json(cs, 404, "Not Found",
                   "{\"ok\":false,\"error\":\"unknown_endpoint\","
                   "\"endpoints\":[\"/api/v1/ping\",\"/api/v1/status\",\"/api/v1/volume\",\"/api/v1/mute\",\"/api/v1/dim\"]}");
}

static DWORD WINAPI api_thread_proc(LPVOID arg) {
    Aes67ApiServer *srv = (Aes67ApiServer *)arg;
    while (!InterlockedCompareExchange(&srv->stop_flag, 0, 0)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv->listen_sock, &rfds);
        struct timeval tv = {0, 150000}; /* 150ms poll */
        int r = select(0, &rfds, NULL, NULL, &tv);
        aes67_engine_shield_current_thread(srv->engine);
        if (r > 0 && FD_ISSET(srv->listen_sock, &rfds)) {
            struct sockaddr_in caddr;
            int clen = sizeof(caddr);
            SOCKET cs = accept(srv->listen_sock, (struct sockaddr *)&caddr, &clen);
            if (cs != INVALID_SOCKET) {
                handle_client_request(srv, cs);
                closesocket(cs);
            }
        }
    }
    return 0;
}

Aes67ApiServer *aes67_api_start(Aes67Engine *engine, int preferred_port) {
    if (!engine) return NULL;
    if (preferred_port < 1024 || preferred_port > 65525) preferred_port = 18670;

    SOCKET ls = INVALID_SOCKET;
    int bound_port = 0;

    for (int i = 0; i < 10; i++) {
        int try_port = preferred_port + i;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) continue;

        /* Exclusive bind on 127.0.0.1 prevents port hijacking and never prompts Windows Firewall */
        BOOL excl = TRUE;
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&excl, sizeof(excl));

        struct sockaddr_in sin;
        memset(&sin, 0, sizeof(sin));
        sin.sin_family = AF_INET;
        sin.sin_port = htons((uint16_t)try_port);
        inet_pton(AF_INET, "127.0.0.1", &sin.sin_addr);

        if (bind(s, (struct sockaddr *)&sin, sizeof(sin)) == 0 && listen(s, 16) == 0) {
            ls = s;
            bound_port = try_port;
            break;
        }
        closesocket(s);
    }

    if (ls == INVALID_SOCKET) return NULL;

    Aes67ApiServer *srv = (Aes67ApiServer *)calloc(1, sizeof(Aes67ApiServer));
    if (!srv) {
        closesocket(ls);
        return NULL;
    }
    srv->engine = engine;
    srv->listen_sock = ls;
    srv->bound_port = bound_port;

    Aes67Shm *shm = aes67_engine_shm(engine);
    if (shm) shm->api_port = bound_port;
    write_endpoint_discovery_file(bound_port, 1);

    srv->thread = CreateThread(NULL, 0, api_thread_proc, srv, 0, NULL);
    if (!srv->thread) {
        write_endpoint_discovery_file(bound_port, 0);
        closesocket(ls);
        free(srv);
        return NULL;
    }
    return srv;
}

void aes67_api_stop(Aes67ApiServer *srv) {
    if (!srv) return;
    InterlockedExchange(&srv->stop_flag, 1);
    if (srv->listen_sock != INVALID_SOCKET) {
        closesocket(srv->listen_sock);
        srv->listen_sock = INVALID_SOCKET;
    }
    if (srv->thread) {
        WaitForSingleObject(srv->thread, 1000);
        CloseHandle(srv->thread);
        srv->thread = NULL;
    }
    Aes67Shm *shm = aes67_engine_shm(srv->engine);
    if (shm) shm->api_port = 0;
    write_endpoint_discovery_file(srv->bound_port, 0);
    free(srv);
}

int aes67_api_get_port(const Aes67ApiServer *srv) {
    return srv ? srv->bound_port : 0;
}
