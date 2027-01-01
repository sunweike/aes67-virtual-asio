#ifndef AES67_API_H
#define AES67_API_H

#include "aes67_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Aes67ApiServer Aes67ApiServer;

/* Start local loopback (127.0.0.1) HTTP/1.1 JSON control API server for VisionMPV integration.
 * Automatically probes preferred_port..preferred_port+9 if preferred_port is busy, writes
 * %APPDATA%\AES67VirtualSoundcard\api_endpoint.json, and publishes active port into shm->api_port. */
Aes67ApiServer *aes67_api_start(Aes67Engine *engine, int preferred_port);
void            aes67_api_stop(Aes67ApiServer *srv);
int             aes67_api_get_port(const Aes67ApiServer *srv);

#ifdef __cplusplus
}
#endif

#endif /* AES67_API_H */
