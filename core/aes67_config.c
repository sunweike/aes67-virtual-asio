#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <shlobj.h>
#include <windows.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aes67_config.h"
#include "../include/shm_protocol.h"

static void wide_to_utf8(const wchar_t *src, char *dst, int dst_sz) {
    if (!dst || dst_sz <= 0) return;
    dst[0] = '\0';
    if (!src || !src[0]) return;
    WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, dst_sz, NULL, NULL);
    dst[dst_sz - 1] = '\0';
}

static int str_icontains(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == nlen) return 1;
    }
    return 0;
}

static int nic_score(const Aes67NicInfo *n) {
    int s = 0;
    if (n->is_ethernet) s += 100;
    if (n->is_up) s += 35;
    if (n->is_link_local) s += 80;
    if (n->is_static_ip) s += 40;
    if (str_icontains(n->friendly_name, "dante") || str_icontains(n->friendly_name, "aes67")) s += 220;
    if (str_icontains(n->description, "I210") || str_icontains(n->description, "I211") ||
        str_icontains(n->description, "I225") || str_icontains(n->description, "I226") ||
        str_icontains(n->description, "Intel")) s += 40;
    if (str_icontains(n->description, "Virtual") || str_icontains(n->description, "Hyper-V") ||
        str_icontains(n->description, "TAP-") || str_icontains(n->description, "VPN") ||
        str_icontains(n->description, "Tunnel") || str_icontains(n->description, "Wintun") ||
        str_icontains(n->description, "Clash") || str_icontains(n->description, "Mihomo") ||
        str_icontains(n->description, "SingBox") ||
        str_icontains(n->description, "Tailscale") || str_icontains(n->description, "WireGuard") ||
        str_icontains(n->description, "WSL") || str_icontains(n->description, "Loopback")) s -= 200;
    if (n->link_speed_bps >= 1000000000ULL && n->link_speed_bps <= 40000000000ULL) s += 20;
    return s;
}

static int cmp_nic(const void *a, const void *b) {
    const Aes67NicInfo *na = (const Aes67NicInfo *)a;
    const Aes67NicInfo *nb = (const Aes67NicInfo *)b;
    int sa = nic_score(na);
    int sb = nic_score(nb);
    if (sa != sb) return sb - sa;
    return strcmp(na->friendly_name, nb->friendly_name);
}

int aes67_enum_nics(Aes67NicInfo *out, int max_count) {
    if (!out || max_count <= 0) return 0;

    ULONG sz = 16384;
    IP_ADAPTER_ADDRESSES *aa = (IP_ADAPTER_ADDRESSES *)malloc(sz);
    if (!aa) return 0;

    DWORD rc = GetAdaptersAddresses(AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        NULL, aa, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        free(aa);
        aa = (IP_ADAPTER_ADDRESSES *)malloc(sz);
        if (!aa) return 0;
        rc = GetAdaptersAddresses(AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            NULL, aa, &sz);
    }
    if (rc != NO_ERROR) {
        free(aa);
        return 0;
    }

    int count = 0;
    for (IP_ADAPTER_ADDRESSES *p = aa; p && count < max_count; p = p->Next) {
        if (p->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        int is_up = (p->OperStatus == IfOperStatusUp) ? 1 : 0;
        /* Allow link-down physical Ethernet adapters if they hold a static IP or dedicated Dante/AES67 alias
         * (critical when PC boots before a direct-wired Dante/AES67 hardware decoder is powered ON!) */
        if (!is_up && p->IfType != IF_TYPE_ETHERNET_CSMACD) continue;

        char fname_tmp[64] = {0};
        wide_to_utf8(p->FriendlyName, fname_tmp, (int)sizeof(fname_tmp));
        int is_named_audio = str_icontains(fname_tmp, "dante") || str_icontains(fname_tmp, "aes67");

        for (IP_ADAPTER_UNICAST_ADDRESS *u = p->FirstUnicastAddress; u && count < max_count; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            int is_manual = (u->PrefixOrigin == IpPrefixOriginManual) ? 1 : 0;
            if (!is_up && !is_manual && !is_named_audio)
                continue;

            struct sockaddr_in *sin = (struct sockaddr_in *)u->Address.lpSockaddr;
            char ipbuf[32] = {0};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipbuf, sizeof(ipbuf)))
                continue;
            if (strncmp(ipbuf, "127.", 4) == 0 || strcmp(ipbuf, "0.0.0.0") == 0) continue;

            Aes67NicInfo *dst = &out[count];
            memset(dst, 0, sizeof(*dst));
            snprintf(dst->friendly_name, sizeof(dst->friendly_name), "%s", fname_tmp);
            wide_to_utf8(p->Description, dst->description, (int)sizeof(dst->description));
            if (p->AdapterName) {
                snprintf(dst->adapter_guid, sizeof(dst->adapter_guid), "%s", p->AdapterName);
            }
            snprintf(dst->ipv4, sizeof(dst->ipv4), "%s", ipbuf);
            if (p->PhysicalAddressLength >= 6) {
                memcpy(dst->mac, p->PhysicalAddress, 6);
            } else {
                dst->mac[0] = 0x02; dst->mac[1] = 0x67;
                memcpy(dst->mac + 2, &sin->sin_addr, 4);
            }
            dst->if_index = p->IfIndex;
            dst->link_speed_bps = p->TransmitLinkSpeed;
            dst->is_ethernet = (p->IfType == IF_TYPE_ETHERNET_CSMACD) ? 1 : 0;
            dst->is_link_local = (strncmp(ipbuf, "169.254.", 8) == 0) ? 1 : 0;
            dst->is_up = is_up;
            dst->is_static_ip = is_manual;
            count++;
            break;
        }
    }

    free(aa);
    if (count > 1)
        qsort(out, (size_t)count, sizeof(Aes67NicInfo), cmp_nic);
    return count;
}

int aes67_resolve_nic(const Aes67Config *cfg, Aes67NicInfo *out) {
    Aes67NicInfo list[AES67_MAX_NICS];
    int n = aes67_enum_nics(list, AES67_MAX_NICS);
    if (n <= 0) return -1;

    if (cfg && cfg->nic_ip[0] && _stricmp(cfg->nic_ip, "auto") != 0) {
        for (int i = 0; i < n; i++) {
            if (strcmp(list[i].ipv4, cfg->nic_ip) == 0) {
                *out = list[i];
                return 0;
            }
        }
    }
    if (cfg && cfg->nic_name[0] && _stricmp(cfg->nic_name, "auto") != 0) {
        for (int i = 0; i < n; i++) {
            if (_stricmp(list[i].friendly_name, cfg->nic_name) == 0) {
                *out = list[i];
                return 0;
            }
        }
    }
    *out = list[0];
    return 0;
}

int aes67_nic_is_link_up(uint32_t if_index) {
    if (if_index == 0) return 1;
    MIB_IF_ROW2 row;
    memset(&row, 0, sizeof(row));
    row.InterfaceIndex = (NET_IFINDEX)if_index;
    if (GetIfEntry2(&row) != NO_ERROR) return 0;
    return (row.OperStatus == IfOperStatusUp) ? 1 : 0;
}

void aes67_config_defaults(Aes67Config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->nic_ip, sizeof(cfg->nic_ip), "auto");
    snprintf(cfg->nic_name, sizeof(cfg->nic_name), "auto");
    snprintf(cfg->stream_name, sizeof(cfg->stream_name), "AES67VSC");
    snprintf(cfg->mcast_base, sizeof(cfg->mcast_base), "239.69.10.1");
    cfg->rtp_port = 5004;
    cfg->sample_rate = 48000;
    cfg->num_channels = 16;
    cfg->channels_per_flow = 8;
    cfg->ptime_us = 1000; /* 1.0 ms (AES67/Dante standard) */
    cfg->buffer_size = 240;
    cfg->rx_latency_us = 5000;
    cfg->ptp_domain = 0;
    cfg->dscp = 34; /* AF41 */
    cfg->timing_mode = AES67_TIMING_ULTRA_PRECISION;
    cfg->asio_sample_fmt = AES67_ASIO_FMT_FLOAT32;
    cfg->dither_enabled = 1;
    cfg->silence_gate_enabled = 1;
    cfg->hw_watchdog_enabled = 1;
    cfg->pin_tx_core = 1;
    cfg->tx_offset_us = 0;
    cfg->auto_start_engine = 1;
    cfg->start_minimized = 0;
    cfg->master_vol_db = 0.0f;
    cfg->max_vol_db = 0.0f;
    cfg->master_mute = 0;
    cfg->anticlip_enabled = 1;
    cfg->media_keys_enabled = 0;
    cfg->api_enabled = 1;
    cfg->api_port = 18670;
}

float aes67_vol_pct_to_db(float pct) {
    if (!isfinite(pct) || pct <= 0.1f) return -80.0f;
    if (pct >= 100.0f) return 0.0f;
    /* Quadratic amplitude taper: 50% -> -12.04 dB, 25% -> -24.08 dB, 10% -> -40.0 dB, 1% -> -80.0 dB */
    float db = 40.0f * log10f(pct * 0.01f);
    if (db < -80.0f) db = -80.0f;
    if (db > 0.0f) db = 0.0f;
    return db;
}

float aes67_vol_db_to_pct(float db) {
    if (!isfinite(db) || db <= -79.9f) return 0.0f;
    if (db >= 0.0f) return 100.0f;
    float pct = 100.0f * powf(10.0f, db / 40.0f);
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 100.0f) pct = 100.0f;
    return pct;
}

void aes67_config_sanitize(Aes67Config *cfg) {
    if (!cfg) return;
    if (!cfg->stream_name[0]) snprintf(cfg->stream_name, sizeof(cfg->stream_name), "AES67VSC");
    if (!cfg->mcast_base[0]) snprintf(cfg->mcast_base, sizeof(cfg->mcast_base), "239.69.10.1");
    if (cfg->rtp_port < 1024 || cfg->rtp_port > 65535) cfg->rtp_port = 5004;
    if (cfg->sample_rate != 48000 && cfg->sample_rate != 96000) cfg->sample_rate = 48000;
    if (cfg->num_channels < 1) cfg->num_channels = 1;
    if (cfg->num_channels > AES67VSC_MAX_CHANNELS) cfg->num_channels = AES67VSC_MAX_CHANNELS;
    if (cfg->ptime_us != 1000 && cfg->ptime_us != 250 && cfg->ptime_us != 125) cfg->ptime_us = 1000;

    /* MTU safety: 1500B Eth - 20B IP - 8B UDP - 12B RTP = 1460B max payload */
    int pkt_frames = (cfg->sample_rate * cfg->ptime_us) / 1000000;
    if (pkt_frames < 1) pkt_frames = 48;
    int max_mtu_ch = 1440 / (pkt_frames * 3);
    if (max_mtu_ch < 1) max_mtu_ch = 1;
    if (max_mtu_ch > 16) max_mtu_ch = 16;

    if (cfg->channels_per_flow < 1) cfg->channels_per_flow = 1;
    if (cfg->channels_per_flow > max_mtu_ch) cfg->channels_per_flow = max_mtu_ch;
    /* Ensure total flows fit in AES67VSC_MAX_FLOWS */
    while ((cfg->num_channels + cfg->channels_per_flow - 1) / cfg->channels_per_flow > AES67VSC_MAX_FLOWS) {
        if (cfg->channels_per_flow < max_mtu_ch) cfg->channels_per_flow++;
        else { cfg->num_channels = cfg->channels_per_flow * AES67VSC_MAX_FLOWS; break; }
    }

    if (cfg->buffer_size < 48 || cfg->buffer_size > 2048) cfg->buffer_size = 240;
    if (cfg->rx_latency_us < 500 || cfg->rx_latency_us > 50000) cfg->rx_latency_us = 5000;
    if (cfg->ptp_domain < 0 || cfg->ptp_domain > 127) cfg->ptp_domain = 0;
    if (cfg->dscp < 0 || cfg->dscp > 63) cfg->dscp = 34;
    if (cfg->timing_mode < 0 || cfg->timing_mode > 2) cfg->timing_mode = AES67_TIMING_ULTRA_PRECISION;
    if (cfg->asio_sample_fmt < 0 || cfg->asio_sample_fmt > 2) cfg->asio_sample_fmt = AES67_ASIO_FMT_FLOAT32;
    cfg->dither_enabled = cfg->dither_enabled ? 1 : 0;
    cfg->silence_gate_enabled = cfg->silence_gate_enabled ? 1 : 0;
    cfg->hw_watchdog_enabled = cfg->hw_watchdog_enabled ? 1 : 0;
    cfg->pin_tx_core = cfg->pin_tx_core ? 1 : 0;
    if (cfg->tx_offset_us < -500) cfg->tx_offset_us = -500;
    if (cfg->tx_offset_us > 500) cfg->tx_offset_us = 500;
    if (!isfinite(cfg->master_vol_db) || cfg->master_vol_db < -80.0f) cfg->master_vol_db = -80.0f;
    if (cfg->master_vol_db > 0.0f) cfg->master_vol_db = 0.0f;
    if (!isfinite(cfg->max_vol_db) || cfg->max_vol_db < -36.0f) cfg->max_vol_db = -36.0f;
    if (cfg->max_vol_db > 0.0f) cfg->max_vol_db = 0.0f;
    if (cfg->master_vol_db > cfg->max_vol_db) cfg->master_vol_db = cfg->max_vol_db;
    cfg->master_mute = cfg->master_mute ? 1 : 0;
    cfg->anticlip_enabled = cfg->anticlip_enabled ? 1 : 0;
    cfg->media_keys_enabled = cfg->media_keys_enabled ? 1 : 0;
    cfg->api_enabled = cfg->api_enabled ? 1 : 0;
    if (cfg->api_port < 1024 || cfg->api_port > 65535) cfg->api_port = 18670;
}

static int get_config_path(wchar_t *path, size_t cap) {
    wchar_t appdata[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata)))
        return -1;
    wchar_t dir[MAX_PATH] = {0};
    _snwprintf(dir, MAX_PATH, L"%ls\\AES67VirtualSoundcard", appdata);
    CreateDirectoryW(dir, NULL);
    _snwprintf(path, cap, L"%ls\\config.ini", dir);
    return 0;
}

static void trim_crlf(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t'))
        s[--len] = '\0';
}

int aes67_config_load(Aes67Config *cfg) {
    aes67_config_defaults(cfg);
    wchar_t path[MAX_PATH] = {0};
    if (get_config_path(path, MAX_PATH) != 0) return -1;

    FILE *f = _wfopen(path, L"rb");
    if (!f) return -1;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        trim_crlf(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;

        if (strcmp(k, "nic_ip") == 0) snprintf(cfg->nic_ip, sizeof(cfg->nic_ip), "%s", v);
        else if (strcmp(k, "nic_name") == 0) snprintf(cfg->nic_name, sizeof(cfg->nic_name), "%s", v);
        else if (strcmp(k, "stream_name") == 0 && v[0]) snprintf(cfg->stream_name, sizeof(cfg->stream_name), "%s", v);
        else if (strcmp(k, "mcast_base") == 0 && v[0]) snprintf(cfg->mcast_base, sizeof(cfg->mcast_base), "%s", v);
        else if (strcmp(k, "rtp_port") == 0) cfg->rtp_port = atoi(v);
        else if (strcmp(k, "sample_rate") == 0) cfg->sample_rate = atoi(v);
        else if (strcmp(k, "num_channels") == 0) cfg->num_channels = atoi(v);
        else if (strcmp(k, "channels_per_flow") == 0) cfg->channels_per_flow = atoi(v);
        else if (strcmp(k, "ptime_us") == 0) cfg->ptime_us = atoi(v);
        else if (strcmp(k, "buffer_size") == 0) cfg->buffer_size = atoi(v);
        else if (strcmp(k, "rx_latency_us") == 0) cfg->rx_latency_us = atoi(v);
        else if (strcmp(k, "ptp_domain") == 0) cfg->ptp_domain = atoi(v);
        else if (strcmp(k, "dscp") == 0) cfg->dscp = atoi(v);
        else if (strcmp(k, "timing_mode") == 0) cfg->timing_mode = atoi(v);
        else if (strcmp(k, "asio_sample_fmt") == 0) cfg->asio_sample_fmt = atoi(v);
        else if (strcmp(k, "dither_enabled") == 0) cfg->dither_enabled = atoi(v);
        else if (strcmp(k, "silence_gate_enabled") == 0) cfg->silence_gate_enabled = atoi(v);
        else if (strcmp(k, "hw_watchdog_enabled") == 0) cfg->hw_watchdog_enabled = atoi(v);
        else if (strcmp(k, "pin_tx_core") == 0) cfg->pin_tx_core = atoi(v);
        else if (strcmp(k, "tx_offset_us") == 0) cfg->tx_offset_us = atoi(v);
        else if (strcmp(k, "auto_start_engine") == 0) cfg->auto_start_engine = atoi(v) ? 1 : 0;
        else if (strcmp(k, "start_minimized") == 0) cfg->start_minimized = atoi(v) ? 1 : 0;
        else if (strcmp(k, "master_vol_db") == 0) cfg->master_vol_db = (float)atof(v);
        else if (strcmp(k, "max_vol_db") == 0) cfg->max_vol_db = (float)atof(v);
        else if (strcmp(k, "master_mute") == 0) cfg->master_mute = atoi(v) ? 1 : 0;
        else if (strcmp(k, "anticlip_enabled") == 0) cfg->anticlip_enabled = atoi(v) ? 1 : 0;
        else if (strcmp(k, "media_keys_enabled") == 0) cfg->media_keys_enabled = atoi(v) ? 1 : 0;
        else if (strcmp(k, "api_enabled") == 0) cfg->api_enabled = atoi(v) ? 1 : 0;
        else if (strcmp(k, "api_port") == 0) cfg->api_port = atoi(v);
    }
    fclose(f);
    aes67_config_sanitize(cfg);
    return 0;
}

int aes67_config_save(const Aes67Config *cfg) {
    if (!cfg) return -1;
    wchar_t path[MAX_PATH] = {0};
    if (get_config_path(path, MAX_PATH) != 0) return -1;

    FILE *f = _wfopen(path, L"wb");
    if (!f) return -1;
    fprintf(f,
        "[aes67]\n"
        "nic_ip=%s\n"
        "nic_name=%s\n"
        "stream_name=%s\n"
        "mcast_base=%s\n"
        "rtp_port=%d\n"
        "sample_rate=%d\n"
        "num_channels=%d\n"
        "channels_per_flow=%d\n"
        "ptime_us=%d\n"
        "buffer_size=%d\n"
        "rx_latency_us=%d\n"
        "ptp_domain=%d\n"
        "dscp=%d\n"
        "timing_mode=%d\n"
        "asio_sample_fmt=%d\n"
        "dither_enabled=%d\n"
        "silence_gate_enabled=%d\n"
        "hw_watchdog_enabled=%d\n"
        "pin_tx_core=%d\n"
        "tx_offset_us=%d\n"
        "auto_start_engine=%d\n"
        "start_minimized=%d\n"
        "master_vol_db=%.2f\n"
        "max_vol_db=%.2f\n"
        "master_mute=%d\n"
        "anticlip_enabled=%d\n"
        "media_keys_enabled=%d\n"
        "api_enabled=%d\n"
        "api_port=%d\n",
        cfg->nic_ip, cfg->nic_name, cfg->stream_name, cfg->mcast_base,
        cfg->rtp_port, cfg->sample_rate, cfg->num_channels, cfg->channels_per_flow,
        cfg->ptime_us, cfg->buffer_size, cfg->rx_latency_us, cfg->ptp_domain,
        cfg->dscp, cfg->timing_mode, cfg->asio_sample_fmt, cfg->dither_enabled,
        cfg->silence_gate_enabled, cfg->hw_watchdog_enabled,
        cfg->pin_tx_core, cfg->tx_offset_us, cfg->auto_start_engine, cfg->start_minimized,
        cfg->master_vol_db, cfg->max_vol_db, cfg->master_mute, cfg->anticlip_enabled,
        cfg->media_keys_enabled, cfg->api_enabled, cfg->api_port);
    fclose(f);
    return 0;
}

int aes67_flow_mcast_ip(const char *mcast_base, int flow_index, char *out, int out_sz) {
    struct in_addr addr;
    if (!mcast_base || inet_pton(AF_INET, mcast_base, &addr) != 1) {
        snprintf(out, (size_t)out_sz, "239.69.10.%d", 1 + flow_index);
        return -1;
    }
    uint32_t h = ntohl(addr.s_addr);
    h += (uint32_t)flow_index;
    addr.s_addr = htonl(h);
    if (!inet_ntop(AF_INET, &addr, out, (socklen_t)out_sz)) {
        snprintf(out, (size_t)out_sz, "239.69.10.%d", 1 + flow_index);
        return -1;
    }
    return 0;
}
