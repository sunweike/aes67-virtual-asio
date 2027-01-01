/*
 * AES67 Virtual Soundcard Studio - Linux PipeWire / PulseAudio / ALSA Float32 Bridge
 * Reads raw interleaved float32le multi-channel audio from stdin (e.g. parec monitor)
 * and writes lock-free frames into /tmp/aes67vsc_shm_v6 SPSC ringbuffer.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../posix/aes67_posix_shm.h"

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

int main(int argc, char **argv) {
    int channels = (argc > 1) ? atoi(argv[1]) : 16;
    if (channels < 1) channels = 2;
    if (channels > AES67_MAX_CH) channels = AES67_MAX_CH;

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    int fd = -1;
    for (int retry = 0; retry < 50 && !g_stop; retry++) {
        fd = open(AES67_POSIX_SHM_PATH, O_RDWR, 0666);
        if (fd >= 0) break;
        usleep(100000);
    }
    if (fd < 0) {
        fprintf(stderr, "aes67-pcm-feeder: cannot open %s\n", AES67_POSIX_SHM_PATH);
        return 1;
    }

    Aes67PosixShm *shm = (Aes67PosixShm *)mmap(NULL, sizeof(Aes67PosixShm),
                                               PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (shm == MAP_FAILED) return 2;

    const int chunk_frames = 240; /* 5 ms @ 48 kHz */
    const size_t frame_bytes = (size_t)channels * sizeof(float);
    float *buf = (float *)calloc((size_t)chunk_frames * (size_t)channels, sizeof(float));
    if (!buf) return 3;

    int64_t rf = __atomic_load_n(&shm->read_frame, __ATOMIC_ACQUIRE);
    __atomic_store_n(&shm->write_frame, rf + 720, __ATOMIC_RELEASE);
    snprintf(shm->client_name, sizeof(shm->client_name), "PipeWire / PulseAudio Sink (%dch)", channels);
    shm->client_channels = channels;
    shm->client_buffer_size = chunk_frames;
    shm->client_active = 1;
    shm->client_streaming = 1;

    while (!g_stop) {
        size_t want = (size_t)chunk_frames * frame_bytes;
        size_t got = 0;
        uint8_t *p = (uint8_t *)buf;
        while (got < want && !g_stop) {
            ssize_t r = read(STDIN_FILENO, p + got, want - got);
            if (r <= 0) { g_stop = 1; break; }
            got += (size_t)r;
        }
        if (got < frame_bytes) break;

        int frames = (int)(got / frame_bytes);
        int64_t wf = __atomic_load_n(&shm->write_frame, __ATOMIC_RELAXED);
        for (int i = 0; i < frames; i++) {
            int idx = (int)((wf + i) & AES67_RING_MASK);
            float *dst = &shm->ring[idx * AES67_MAX_CH];
            memcpy(dst, buf + (size_t)i * (size_t)channels, frame_bytes);
        }
        __atomic_store_n(&shm->write_frame, wf + frames, __ATOMIC_RELEASE);
        shm->client_streaming = 1;
    }

    shm->client_streaming = 0;
    shm->client_active = 0;
    free(buf);
    munmap(shm, sizeof(Aes67PosixShm));
    return 0;
}
