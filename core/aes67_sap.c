#ifdef _WIN32
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#endif

#include <stdio.h>
#include <string.h>

#include "aes67_sap.h"

#define SAP_MCAST_ADDR "239.255.255.255"
#define SAP_PORT       9875

uint32_t aes67_fnv1a(const char *s) {
    uint32_t h = 2166136261u;
    if (!s) return h;
    while (*s) {
        h ^= (uint8_t)(*s++);
        h *= 16777619u;
    }
    return h;
}

int aes67_sap_send(uintptr_t udp_sock,
                   const char *local_ip,
                   const Aes67SapFlow *flow,
                   const char *gm_id_str,
                   int ptp_domain,
                   int is_deletion) {
    if (!local_ip || !flow || !gm_id_str) return -1;
    SOCKET s = (SOCKET)udp_sock;
    if (s == INVALID_SOCKET) return -1;

    const char *ptime_str = "1";
    if (flow->ptime_us == 250) ptime_str = "0.25";
    else if (flow->ptime_us == 125) ptime_str = "0.125";

    int frame_cnt = (flow->sample_rate * flow->ptime_us) / 1000000;
    if (frame_cnt < 1) frame_cnt = 48;

    /* RFC 2974 (SAP) & RFC 4566 (SDP) dynamic Grandmaster cache invalidation:
     * Mix gm_id_str + ptp_domain into SDP <sess-version> and SAP msg_id_hash so strict
     * AES67 / RAVENNA / Merging / Q-SYS / Dante receivers immediately refresh ts-refclk
     * whenever the hardware decoder powers on and takes over PTPv2 Grandmaster! */
    uint32_t gm_hash = aes67_fnv1a(gm_id_str) ^ ((uint32_t)(ptp_domain & 0xFF) * 2654435761u);
    uint32_t sess_ver = 1u + (gm_hash & 0x7FFFFFu);
    uint16_t sap_hash = (uint16_t)(flow->msg_id_hash ^ (uint16_t)((gm_hash >> 16) ^ (gm_hash & 0xFFFFu)));
    if (sap_hash == 0) sap_hash = 0x5601u;

    char sdp[1024];
    int sdp_len = snprintf(sdp, sizeof(sdp),
        "v=0\r\n"
        "o=- %u %u IN IP4 %s\r\n"
        "s=%s\r\n"
        "c=IN IP4 %s/32\r\n"
        "t=0 0\r\n"
        "a=clock-domain:PTPv2 %d\r\n"
        "m=audio %u RTP/AVP 97\r\n"
        "a=rtpmap:97 L24/%d/%d\r\n"
        "a=recvonly\r\n"
        "a=ptime:%s\r\n"
        "a=framecount:%d\r\n"
        "a=ts-refclk:ptp=IEEE1588-2008:%s:%d\r\n"
        "a=mediaclk:direct=0\r\n",
        (unsigned)flow->session_id,
        (unsigned)sess_ver,
        local_ip,
        flow->stream_name,
        flow->mcast_ip,
        ptp_domain,
        (unsigned)flow->rtp_port,
        flow->sample_rate,
        flow->channels,
        ptime_str,
        frame_cnt,
        gm_id_str,
        ptp_domain);
    if (sdp_len <= 0 || sdp_len >= (int)sizeof(sdp)) return -1;

    uint8_t pkt[1400];
    pkt[0] = is_deletion ? 0x24 : 0x20;
    pkt[1] = 0;
    pkt[2] = (uint8_t)(sap_hash >> 8);
    pkt[3] = (uint8_t)(sap_hash & 0xff);

    struct in_addr src;
    if (inet_pton(AF_INET, local_ip, &src) != 1) return -1;
    memcpy(pkt + 4, &src, 4);

    const char *mime = "application/sdp";
    size_t mime_len = strlen(mime) + 1;
    if (8 + mime_len + (size_t)sdp_len > sizeof(pkt)) return -1;
    memcpy(pkt + 8, mime, mime_len);
    memcpy(pkt + 8 + mime_len, sdp, (size_t)sdp_len);

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(SAP_PORT);
    inet_pton(AF_INET, SAP_MCAST_ADDR, &dst.sin_addr);

    int total = (int)(8 + mime_len + (size_t)sdp_len);
    int sent = (int)sendto(s, (const char *)pkt, (size_t)total, 0, (struct sockaddr *)&dst, sizeof(dst));
    return (sent == total) ? 0 : -1;
}
