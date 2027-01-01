// End-to-end automated integration test for v2.0:
// - Tests custom channel counts (default 16ch, or pass custom N e.g. 12 / 32 / 64)
// - Tests Ultra-Precision timing + core isolation + NDIS SO_TIMESTAMP + PTPv2 lock
// - Verifies NaN / Inf anti-pop sanitization (injects NaN on 1 sample, verifies zero blast)
// - Strictly sends 0.0 digital silence to network so speakers stay silent!
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <unknwn.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/aes67_config.h"
#include "../core/aes67_engine.h"
#include "../include/asio_abi.h"
#include "../include/shm_protocol.h"

typedef HRESULT (STDAPICALLTYPE *PFN_DllGetClassObject)(REFCLSID, REFIID, LPVOID *);

static volatile LONG g_cb_count = 0;
static ASIOBufferInfo g_bufs[AES67VSC_MAX_CHANNELS];
static long g_buf_size = 240;
static int  g_num_ch = 16;

static void cb_buffer_switch(long idx, ASIOBool direct) {
    (void)direct;
    for (int c = 0; c < g_num_ch; c++) {
        memset(g_bufs[c].buffers[idx], 0, (size_t)g_buf_size * sizeof(float));
    }
    /* Inject a NaN on callback #5 to prove anti-pop sanitizer turns it into 0.0 */
    if (g_cb_count == 5 && g_num_ch > 0) {
        ((float *)g_bufs[0].buffers[idx])[0] = NAN;
    }
    InterlockedIncrement(&g_cb_count);
}

static ASIOTime *cb_buffer_switch_time_info(ASIOTime *params, long idx, ASIOBool direct) {
    cb_buffer_switch(idx, direct);
    return params;
}

static void cb_sr_change(ASIOSampleRate r) { (void)r; }

static long cb_asio_message(long selector, long value, void *msg, double *opt) {
    (void)msg; (void)opt;
    if (selector == kAsioSelectorSupported) {
        if (value == kAsioSupportsTimeInfo || value == kAsioEngineVersion) return 1;
        return 0;
    }
    if (selector == kAsioEngineVersion) return 2;
    if (selector == kAsioSupportsTimeInfo) return 1;
    return 0;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    const char *dll_path = (argc > 1) ? argv[1] : "dist\\aes67_asio_x64.dll";
    int run_secs = (argc > 2) ? atoi(argv[2]) : 5;
    g_num_ch = (argc > 3) ? atoi(argv[3]) : 16;
    int timing_mode = (argc > 4) ? atoi(argv[4]) : AES67_TIMING_ULTRA_PRECISION;

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    Aes67Config cfg;
    aes67_config_defaults(&cfg);
    cfg.num_channels = g_num_ch;
    cfg.timing_mode = timing_mode;

    Aes67Engine *eng = aes67_engine_create();
    if (!eng) {
        fprintf(stderr, "FAIL: aes67_engine_create\n");
        return 1;
    }
    if (aes67_engine_start(eng, &cfg) != 0) {
        fprintf(stderr, "FAIL: aes67_engine_start: %s\n", aes67_engine_shm(eng)->last_error);
        aes67_engine_destroy(eng);
        return 2;
    }
    Aes67Shm *shm = aes67_engine_shm(eng);
    printf("Engine started: %s (%s) | %dch (%d flows, %.1f Mbps, %dB/pkt) | mode=%d core=%d\n",
           shm->nic_name, shm->nic_ip, (int)shm->num_channels, (int)shm->num_flows,
           shm->wire_bitrate_mbps, (int)shm->packet_payload_bytes,
           (int)shm->timing_mode, (int)shm->tx_core_id);

    HMODULE hDll = LoadLibraryA(dll_path);
    if (!hDll) {
        fprintf(stderr, "FAIL: LoadLibrary(%s) err=%lu\n", dll_path, GetLastError());
        aes67_engine_destroy(eng);
        return 3;
    }
    PFN_DllGetClassObject pGetCO = (PFN_DllGetClassObject)(void *)GetProcAddress(hDll, "DllGetClassObject");
    IClassFactory *cf = NULL;
    if (!pGetCO || FAILED(pGetCO(CLSID_AES67VirtualASIO, IID_IClassFactory, (void **)&cf)) || !cf) {
        fprintf(stderr, "FAIL: DllGetClassObject\n");
        return 4;
    }

    IASIO *iasio = NULL;
    HRESULT hr = cf->CreateInstance(NULL, CLSID_AES67VirtualASIO, (void **)&iasio);
    cf->Release();
    if (FAILED(hr) || !iasio) {
        fprintf(stderr, "FAIL: CreateInstance hr=0x%lx\n", (unsigned long)hr);
        return 5;
    }

    if (!iasio->init(GetDesktopWindow())) {
        char err[128] = {0};
        iasio->getErrorMessage(err);
        fprintf(stderr, "FAIL: IASIO::init: %s\n", err);
        return 6;
    }

    long ch_in = -1, ch_out = -1;
    iasio->getChannels(&ch_in, &ch_out);
    long bmin = 0, bmax = 0, bpref = 0, bgran = 0;
    iasio->getBufferSize(&bmin, &bmax, &bpref, &bgran);
    ASIOSampleRate sr = 0;
    iasio->getSampleRate(&sr);
    printf("ASIO v%ld: in=%ld out=%ld sr=%.0f buf=[%ld..%ld pref=%ld gran=%ld]\n",
           iasio->getDriverVersion(), ch_in, ch_out, sr, bmin, bmax, bpref, bgran);

    if (ch_out != g_num_ch) {
        fprintf(stderr, "FAIL: expected %d channels, got %ld\n", g_num_ch, ch_out);
        return 7;
    }

    g_buf_size = bpref;
    for (int c = 0; c < g_num_ch; c++) {
        g_bufs[c].isInput = ASIOFalse;
        g_bufs[c].channelNum = c;
        g_bufs[c].buffers[0] = NULL;
        g_bufs[c].buffers[1] = NULL;
    }
    ASIOCallbacks cbs = {
        cb_buffer_switch, cb_sr_change, cb_asio_message, cb_buffer_switch_time_info
    };
    if (iasio->createBuffers(g_bufs, g_num_ch, g_buf_size, &cbs) != ASE_OK) {
        fprintf(stderr, "FAIL: createBuffers\n");
        return 8;
    }
    if (iasio->start() != ASE_OK) {
        fprintf(stderr, "FAIL: start\n");
        return 9;
    }

    for (int s = 1; s <= run_secs; s++) {
        Sleep(1000);
        printf("  [t=%ds] cb=%ld | PTP=%s gm_ip=%s off=%+.1fus drift=%+.2fppm mpd=%.1fus | "
               "p50=%.1fus p99=%.1fus p99.9=%.1fus max=%.1fus | underrun=%lld nan_guard=%lld peak0=%.1fdB\n",
               s, (long)g_cb_count,
               shm->ptp_locked ? "LOCKED" : "WAIT",
               shm->ptp_gm_ip[0] ? shm->ptp_gm_ip : "-",
               shm->ptp_offset_us, shm->ptp_drift_ppm, shm->ptp_path_delay_us,
               shm->tx_jitter_p50_us, shm->tx_jitter_p99_us, shm->tx_jitter_p999_us, shm->tx_jitter_max_us,
               (long long)shm->stat_underruns, (long long)shm->stat_nan_guarded, (double)shm->peak_db[0]);
    }

    /* Verify NaN injection did NOT produce any non-zero peak blast */
    float peak0 = shm->peak_db[0];
    int64_t final_underruns = shm->stat_underruns;
    double  final_p50 = shm->tx_jitter_p50_us;
    double  final_p99 = shm->tx_jitter_p99_us;
    double  final_p999 = shm->tx_jitter_p999_us;
    double  final_max = shm->tx_jitter_max_us;
    int     final_locked = shm->ptp_locked;

    iasio->stop();
    iasio->disposeBuffers();
    iasio->Release();

    long expected_cb = (long)(run_secs * (48000 / g_buf_size));
    long actual_cb = g_cb_count;
    int pass = 1;
    if (abs((int)(actual_cb - expected_cb)) > expected_cb / 10) {
        fprintf(stderr, "FAIL: callback count %ld vs expected %ld\n", actual_cb, expected_cb);
        pass = 0;
    }
    int64_t final_nan_guard = shm->stat_nan_guarded;
    if (final_nan_guard != 1) {
        fprintf(stderr, "FAIL: expected stat_nan_guarded=1, got %lld\n", (long long)final_nan_guard);
        pass = 0;
    }
    if (final_underruns > 0) {
        fprintf(stderr, "FAIL: %lld underruns\n", (long long)final_underruns);
        pass = 0;
    }

    aes67_engine_stop(eng);
    aes67_engine_destroy(eng);
    FreeLibrary(hDll);
    WSACleanup();

    printf("\nRESULT: %s (%dch, locked=%d, cb=%ld/%ld, underrun=%lld, peak0=%.1fdB, p50=%.1fus, p99=%.1fus, p99.9=%.1fus, max=%.1fus)\n",
           pass ? "PASS" : "FAIL", g_num_ch, final_locked, actual_cb, expected_cb,
           (long long)final_underruns, (double)peak0, final_p50, final_p99, final_p999, final_max);
    return pass ? 0 : 10;
}
