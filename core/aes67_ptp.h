#ifndef AES67_PTP_H
#define AES67_PTP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Aes67PtpClock Aes67PtpClock;

typedef struct Aes67PtpSnapshot {
    int      locked;
    int      has_gm;
    int      hw_ts_active;
    int      domain;
    uint32_t gm_generation;
    char     gm_id_str[32];    /* "00-AC-20-FF-FE-58-08-16" */
    char     gm_ip_str[32];    /* "169.254.8.22" */
    int64_t  ptp_base_ns;      /* PTP nanoseconds at qpc_base */
    int64_t  qpc_base;         /* QueryPerformanceCounter tick */
    int64_t  qpc_freq;
    double   freq_adj;         /* fractional frequency adjustment (e.g. -7e-6) */
    double   offset_us;
    double   path_delay_us;
    int64_t  sync_count;
    int64_t  delay_resp_count;
} Aes67PtpSnapshot;

Aes67PtpClock *aes67_ptp_create(const char *local_ip, const uint8_t local_mac[6], int domain);
void           aes67_ptp_destroy(Aes67PtpClock *ptp);
void           aes67_ptp_rejoin_multicast(Aes67PtpClock *ptp);
void           aes67_ptp_shield_core(Aes67PtpClock *ptp, int tx_core);

/* Thread-safe fast snapshot (<10ns) and helper to evaluate PTP ns at any QPC. */
void           aes67_ptp_snapshot(Aes67PtpClock *ptp, Aes67PtpSnapshot *out);
int64_t        aes67_ptp_eval_ns(const Aes67PtpSnapshot *snap, int64_t qpc_now);

/* Convert PTP ns to exact integer sample index at sample_rate (zero float drift). */
int64_t        aes67_ptp_ns_to_samples(int64_t ptp_ns, int sample_rate);

#ifdef __cplusplus
}
#endif

#endif /* AES67_PTP_H */
