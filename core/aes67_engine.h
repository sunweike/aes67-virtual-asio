#ifndef AES67_ENGINE_H
#define AES67_ENGINE_H

#include "aes67_config.h"
#include "aes67_sap.h"
#include "../include/shm_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Aes67Engine Aes67Engine;

Aes67Engine *aes67_engine_create(void);
void         aes67_engine_destroy(Aes67Engine *eng);

int          aes67_engine_start(Aes67Engine *eng, const Aes67Config *cfg);
void         aes67_engine_stop(Aes67Engine *eng);
int          aes67_engine_is_running(const Aes67Engine *eng);

Aes67Shm    *aes67_engine_shm(Aes67Engine *eng);

/* Safe speaker test tone helper (channel = -1 disables; gain_db hard-clamped <= -20 dBFS). */
void         aes67_engine_set_test_tone(Aes67Engine *eng, int channel, int mode, float gain_db);
void         aes67_engine_set_preamp(Aes67Engine *eng, float vol_db, float max_db, int mute, int dim);
void         aes67_engine_reset_stats(Aes67Engine *eng);
void         aes67_engine_notify_power_resume(Aes67Engine *eng);
int          aes67_engine_shield_current_thread(const Aes67Engine *eng);
void         aes67_engine_get_decoder_ip(Aes67Engine *eng, char *out, int out_sz);
int          aes67_engine_get_flows(const Aes67Engine *eng, Aes67SapFlow *out_flows, int max_flows,
                                    char *out_local_ip, int ip_sz, int *out_ch_per_flow);

#ifdef __cplusplus
}
#endif

#endif /* AES67_ENGINE_H */
