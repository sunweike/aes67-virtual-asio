#ifndef AES67_SAP_H
#define AES67_SAP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Aes67SapFlow {
    char     stream_name[64];
    char     mcast_ip[32];
    uint16_t rtp_port;
    int      sample_rate;
    int      channels;
    int      ptime_us;     /* 1000, 250, or 125 */
    uint16_t msg_id_hash;
    uint32_t session_id;
} Aes67SapFlow;

uint32_t aes67_fnv1a(const char *s);

int aes67_sap_send(uintptr_t udp_sock,
                   const char *local_ip,
                   const Aes67SapFlow *flow,
                   const char *gm_id_str,
                   int ptp_domain,
                   int is_deletion);

#ifdef __cplusplus
}
#endif

#endif /* AES67_SAP_H */
