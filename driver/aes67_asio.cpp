#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <olectl.h>
#include <avrt.h>
#include <mmsystem.h>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/asio_abi.h"
#include "../include/shm_protocol.h"

static HMODULE g_hModule = NULL;
static volatile LONG g_dllRefCount = 0;

static void get_process_basename_utf8(char *out, size_t cap) {
    wchar_t wpath[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, wpath, MAX_PATH);
    const wchar_t *base = wcsrchr(wpath, L'\\');
    base = base ? (base + 1) : wpath;
    WideCharToMultiByte(CP_UTF8, 0, base, -1, out, (int)cap, NULL, NULL);
    out[cap - 1] = '\0';
}

static bool launch_engine_if_needed(void) {
    wchar_t dll_path[MAX_PATH] = {0};
    if (!GetModuleFileNameW(g_hModule, dll_path, MAX_PATH))
        return false;
    wchar_t *slash = wcsrchr(dll_path, L'\\');
    if (!slash) return false;
    *(slash + 1) = L'\0';

    wchar_t exe_path[MAX_PATH] = {0};
    _snwprintf(exe_path, MAX_PATH, L"%lsAES67VirtualSoundcard.exe", dll_path);
    if (GetFileAttributesW(exe_path) == INVALID_FILE_ATTRIBUTES)
        return false;

    wchar_t cmd[MAX_PATH + 32] = {0};
    _snwprintf(cmd, MAX_PATH + 32, L"\"%ls\" --minimized", exe_path);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe_path, cmd, NULL, NULL, FALSE,
                        DETACHED_PROCESS, NULL, dll_path, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static inline float read_asio_sample_as_f32(const uint8_t *buf, long i, int fmt, int64_t *nan_cnt) {
    if (fmt == AES67_ASIO_FMT_INT32) {
        int32_t v;
        memcpy(&v, buf + (size_t)i * 4, 4);
        return (float)((double)v / 2147483648.0);
    }
    if (fmt == AES67_ASIO_FMT_INT24) {
        const uint8_t *p = buf + (size_t)i * 3;
        int32_t v = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16));
        if (v & 0x800000) v |= (int32_t)0xFF000000u;
        return (float)((double)v / 8388608.0);
    }
    float f;
    memcpy(&f, buf + (size_t)i * 4, 4);
    if (!isfinite(f)) {
        if (nan_cnt) (*nan_cnt)++;
        return 0.0f;
    }
    /* Preserve up to +30.1 dBFS (±32.0f) of unclipped 32-bit float headroom from VST3/Dirac/mpv
     * so downstream Digital Preamp & Lookahead Anti-Clip Limiter can recover peaks cleanly without flat-topping! */
    if (f > 32.0f)  return 32.0f;
    if (f < -32.0f) return -32.0f;
    return f;
}

static size_t bytes_per_asio_sample(int fmt) {
    if (fmt == AES67_ASIO_FMT_INT24) return 3;
    return 4; /* Float32LSB or Int32LSB */
}

static const char *asio_role_tag(long total_ch, long ch) {
    static const char *const r2[2]   = {"FL", "FR"};
    static const char *const r6[6]   = {"FL", "FR", "FC", "LFE", "SL", "SR"};
    static const char *const r8[8]   = {"FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR"};
    static const char *const r10[10] = {"FL", "FR", "FC", "LFE", "SL", "SR", "TFL", "TFR", "TBL", "TBR"};
    static const char *const r12[12] = {"FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR", "TFL", "TFR", "TBL", "TBR"};
    static const char *const r16[16] = {"FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR", "FWL", "FWR", "TFL", "TFR", "TSL", "TSR", "TBL", "TBR"};
    if (ch < 0 || ch >= total_ch) return NULL;
    switch (total_ch) {
    case 2:  return r2[ch];
    case 6:  return r6[ch];
    case 8:  return r8[ch];
    case 10: return r10[ch];
    case 12: return r12[ch];
    case 16: return r16[ch];
    default: return NULL;
    }
}

static ASIOSampleType asio_type_for_fmt(int fmt) {
    if (fmt == AES67_ASIO_FMT_INT32) return ASIOSTInt32LSB;
    if (fmt == AES67_ASIO_FMT_INT24) return ASIOSTInt24LSB;
    return ASIOSTFloat32LSB;
}

class Aes67AsioDriver final : public IASIO {
public:
    Aes67AsioDriver()
        : ref_count_(1),
          h_shm_(NULL),
          shm_(NULL),
          h_tick_(NULL),
          inited_(false),
          buffers_created_(false),
          running_(false),
          use_time_info_(false),
          num_active_ch_(0),
          buffer_size_(240),
          sample_rate_(48000.0),
          sample_fmt_(AES67_ASIO_FMT_FLOAT32),
          buf_storage_(NULL),
          cb_thread_(NULL),
          stop_flag_(0),
          cur_buf_idx_(0) {
        InterlockedIncrement(&g_dllRefCount);
        memset(err_msg_, 0, sizeof(err_msg_));
        memset(&callbacks_, 0, sizeof(callbacks_));
        memset(chan_map_, 0, sizeof(chan_map_));
        memset(buf_ptrs_, 0, sizeof(buf_ptrs_));
        memset(&asio_time_, 0, sizeof(asio_time_));
    }

    ~Aes67AsioDriver() {
        cleanup_all();
        InterlockedDecrement(&g_dllRefCount);
    }

    /* ---- IUnknown ---- */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, CLSID_AES67VirtualASIO)) {
            *ppv = static_cast<IASIO *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return (ULONG)InterlockedIncrement(&ref_count_);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = (ULONG)InterlockedDecrement(&ref_count_);
        if (c == 0) delete this;
        return c;
    }

    /* ---- IASIO ---- */
    ASIOBool ASIO_METHOD_CALL init(void *sysHandle) override {
        (void)sysHandle;
        if (inited_) return ASIOTrue;

        if (!connect_shm()) {
            if (launch_engine_if_needed()) {
                for (int i = 0; i < 30; i++) {
                    Sleep(100);
                    if (connect_shm() && shm_->engine_running)
                        break;
                }
            }
        }

        if (!shm_ || shm_->magic != AES67VSC_SHM_MAGIC || shm_->version != AES67VSC_SHM_VERSION) {
            snprintf(err_msg_, sizeof(err_msg_),
                     "AES67VirtualSoundcard engine is not running. Please launch it first.");
            disconnect_shm();
            return ASIOFalse;
        }

        if (!shm_->engine_running) {
            for (int i = 0; i < 20 && !shm_->engine_running; i++) Sleep(50);
            if (!shm_->engine_running) {
                snprintf(err_msg_, sizeof(err_msg_),
                         "AES67 engine is stopped. Click Start in AES67 Virtual Soundcard.");
                disconnect_shm();
                return ASIOFalse;
            }
        }

        int32_t cur_pid = shm_->client_pid;
        DWORD my_pid = GetCurrentProcessId();
        if (shm_->client_active && cur_pid != 0 && (DWORD)cur_pid != my_pid) {
            int64_t hb = shm_->client_heartbeat_ms;
            int64_t now_ms = (int64_t)GetTickCount64();
            HANDLE hOther = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)cur_pid);
            bool alive = false;
            if (hOther) {
                DWORD code = 0;
                if (GetExitCodeProcess(hOther, &code) && code == STILL_ACTIVE)
                    alive = true;
                CloseHandle(hOther);
            }
            if (alive && (!shm_->client_streaming || (now_ms - hb) < 1000)) {
                snprintf(err_msg_, sizeof(err_msg_),
                         "AES67 Virtual ASIO is already in use by %s (PID %d).",
                         shm_->client_name[0] ? shm_->client_name : "another app", (int)cur_pid);
                disconnect_shm();
                return ASIOFalse;
            }
        }

        sample_rate_ = (shm_->sample_rate > 0) ? (double)shm_->sample_rate : 48000.0;
        buffer_size_ = (shm_->preferred_buf_size >= 48) ? shm_->preferred_buf_size : 240;
        sample_fmt_  = shm_->asio_sample_fmt;

        shm_->client_pid = (int32_t)my_pid;
        shm_->client_active = 1;
        shm_->client_streaming = 0;
        shm_->client_heartbeat_ms = (int64_t)GetTickCount64();
        get_process_basename_utf8(shm_->client_name, sizeof(shm_->client_name));

        inited_ = true;
        err_msg_[0] = '\0';
        return ASIOTrue;
    }

    void ASIO_METHOD_CALL getDriverName(char *name) override {
        if (name) snprintf(name, 32, "AES67 Virtual ASIO");
    }

    long ASIO_METHOD_CALL getDriverVersion() override {
        return 200;
    }

    void ASIO_METHOD_CALL getErrorMessage(char *string) override {
        if (string) snprintf(string, 124, "%s", err_msg_);
    }

    long cushion_blocks() const {
        if (buffer_size_ <= 0) return 3;
        /* Guarantee >= 15 ms (720 frames @ 48kHz) ringbuffer cushion to absorb heavy VST3/Dirac FFT blocks */
        long min_frames = (long)(sample_rate_ * 0.015);
        long blks = (min_frames + buffer_size_ - 1) / buffer_size_;
        if (blks < 3) blks = 3;
        if (blks * buffer_size_ > 3072) blks = 3072 / buffer_size_;
        return (blks >= 2) ? blks : 2;
    }

    ASIOError ASIO_METHOD_CALL start() override {
        if (!inited_ || !buffers_created_ || !shm_) return ASE_NotPresent;
        if (running_) return ASE_OK;
        if (!shm_->engine_running) {
            snprintf(err_msg_, sizeof(err_msg_), "AES67 engine is stopped");
            return ASE_HWMalfunction;
        }

        /* Pre-fill cushion_blocks (>= 15 ms) ahead of read_frame:
         * first (N-1) blocks silence cushion, final block preserves any samples
         * the ASIO host pre-wrote into buffer B (index 1) per Steinberg ASIO 2.3 spec. */
        int64_t rf = InterlockedCompareExchange64(&shm_->read_frame, 0, 0);
        int total_ch = shm_->num_channels;
        if (total_ch < 1 || total_ch > AES67VSC_MAX_CHANNELS)
            total_ch = AES67VSC_MAX_CHANNELS;

        long cblks = cushion_blocks();
        long silence_frames = (cblks - 1) * buffer_size_;
        for (long i = 0; i < silence_frames; i++) {
            int idx0 = (int)((rf + i) & AES67VSC_RING_MASK);
            memset(&shm_->ring[idx0 * AES67VSC_MAX_CHANNELS], 0,
                   AES67VSC_MAX_CHANNELS * sizeof(float));
        }
        for (long i = 0; i < buffer_size_; i++) {
            int idx1 = (int)((rf + silence_frames + i) & AES67VSC_RING_MASK);
            float *dst1 = &shm_->ring[idx1 * AES67VSC_MAX_CHANNELS];
            memset(dst1, 0, AES67VSC_MAX_CHANNELS * sizeof(float));
            for (int c = 0; c < num_active_ch_; c++) {
                long ch = chan_map_[c];
                if (ch >= 0 && ch < total_ch && buf_ptrs_[c][1])
                    dst1[ch] = read_asio_sample_as_f32(buf_ptrs_[c][1], i, sample_fmt_, NULL);
            }
        }
        MemoryBarrier();
        InterlockedExchange64(&shm_->write_frame, rf + cblks * buffer_size_);
        InterlockedExchange64(&shm_->sample_position, 0);
        shm_->client_buffer_size = buffer_size_;
        shm_->client_channels = num_active_ch_;
        shm_->client_heartbeat_ms = (int64_t)GetTickCount64();
        shm_->client_streaming = 1;

        cur_buf_idx_ = 0;
        InterlockedExchange(&stop_flag_, 0);
        if (h_tick_) ResetEvent(h_tick_);

        cb_thread_ = CreateThread(NULL, 0, callback_thread_entry, this, 0, NULL);
        if (!cb_thread_) {
            shm_->client_streaming = 0;
            return ASE_HWMalfunction;
        }
        running_ = true;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL stop() override {
        if (!running_) return ASE_OK;
        InterlockedExchange(&stop_flag_, 1);
        if (shm_) shm_->client_streaming = 0;
        if (h_tick_) SetEvent(h_tick_);
        if (cb_thread_) {
            WaitForSingleObject(cb_thread_, 2000);
            CloseHandle(cb_thread_);
            cb_thread_ = NULL;
        }
        running_ = false;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL getChannels(long *numInputChannels, long *numOutputChannels) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        if (numInputChannels) *numInputChannels = 0;
        if (numOutputChannels) {
            long ch = shm_->num_channels;
            if (ch < 1) ch = 16;
            if (ch > AES67VSC_MAX_CHANNELS) ch = AES67VSC_MAX_CHANNELS;
            *numOutputChannels = ch;
        }
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL getLatencies(long *inputLatency, long *outputLatency) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        if (inputLatency) *inputLatency = 0;
        if (outputLatency) {
            long rx_frames = (long)(((int64_t)shm_->rx_latency_us * (int64_t)sample_rate_) / 1000000LL);
            *outputLatency = buffer_size_ * cushion_blocks() + rx_frames;
        }
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL getBufferSize(long *minSize, long *maxSize,
                                             long *preferredSize, long *granularity) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        long pref = shm_->preferred_buf_size;
        if (pref < 48 || pref > 2048) pref = 240;
        if (minSize)       *minSize = 48;
        if (maxSize)       *maxSize = 2048;
        if (preferredSize) *preferredSize = pref;
        if (granularity)   *granularity = 16;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL canSampleRate(ASIOSampleRate sampleRate) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        double eng_sr = (shm_->sample_rate > 0) ? (double)shm_->sample_rate : 48000.0;
        if (sampleRate > eng_sr - 1.0 && sampleRate < eng_sr + 1.0)
            return ASE_OK;
        return ASE_NoClock;
    }

    ASIOError ASIO_METHOD_CALL getSampleRate(ASIOSampleRate *sampleRate) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        if (sampleRate) *sampleRate = sample_rate_;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL setSampleRate(ASIOSampleRate sampleRate) override {
        if (canSampleRate(sampleRate) != ASE_OK) return ASE_NoClock;
        sample_rate_ = sampleRate;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL getClockSources(ASIOClockSource *clocks, long *numSources) override {
        if (!inited_ || !shm_ || !clocks || !numSources || *numSources < 1)
            return ASE_InvalidParameter;
        clocks[0].index = 0;
        clocks[0].associatedChannel = -1;
        clocks[0].associatedGroup = -1;
        clocks[0].isCurrentSource = ASIOTrue;
        snprintf(clocks[0].name, sizeof(clocks[0].name), "AES67 PTPv2");
        *numSources = 1;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL setClockSource(long reference) override {
        return (reference == 0) ? ASE_OK : ASE_NotPresent;
    }

    ASIOError ASIO_METHOD_CALL getSamplePosition(ASIOSamples *sPos, ASIOTimeStamp *tStamp) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        uint64_t pos = (uint64_t)InterlockedCompareExchange64(&shm_->sample_position, 0, 0);
        uint64_t ns  = (uint64_t)InterlockedCompareExchange64(&shm_->last_tick_qpc_ns, 0, 0);
        if (sPos) {
            sPos->hi = (unsigned long)(pos >> 32);
            sPos->lo = (unsigned long)(pos & 0xFFFFFFFFu);
        }
        if (tStamp) {
            tStamp->hi = (unsigned long)(ns >> 32);
            tStamp->lo = (unsigned long)(ns & 0xFFFFFFFFu);
        }
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL getChannelInfo(ASIOChannelInfo *info) override {
        if (!inited_ || !shm_ || !info) return ASE_NotPresent;
        if (info->isInput) return ASE_InvalidParameter;
        long max_ch = shm_->num_channels;
        if (info->channel < 0 || info->channel >= max_ch)
            return ASE_InvalidParameter;

        int ch_pf = shm_->channels_per_flow > 0 ? shm_->channels_per_flow : 8;
        info->isActive = ASIOFalse;
        for (int i = 0; i < num_active_ch_; i++) {
            if (chan_map_[i] == info->channel) {
                info->isActive = ASIOTrue;
                break;
            }
        }
        info->channelGroup = info->channel / ch_pf;
        info->type = asio_type_for_fmt(sample_fmt_);
        const char *role = asio_role_tag(max_ch, info->channel);
        if (role)
            snprintf(info->name, sizeof(info->name), "%02ld %s (AES67)", info->channel + 1, role);
        else
            snprintf(info->name, sizeof(info->name), "AES67 Out %02ld", info->channel + 1);
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL createBuffers(ASIOBufferInfo *bufferInfos, long numChannels,
                                             long bufferSize, ASIOCallbacks *callbacks) override {
        if (!inited_ || !shm_) return ASE_NotPresent;
        if (!bufferInfos || !callbacks || numChannels <= 0 || numChannels > AES67VSC_MAX_CHANNELS)
            return ASE_InvalidParameter;
        if (bufferSize < 48 || bufferSize > 2048)
            return ASE_InvalidParameter;

        disposeBuffers();

        long max_ch = shm_->num_channels;
        for (long i = 0; i < numChannels; i++) {
            if (bufferInfos[i].isInput || bufferInfos[i].channelNum < 0 ||
                bufferInfos[i].channelNum >= max_ch) {
                return ASE_InvalidParameter;
            }
        }

        sample_fmt_ = shm_->asio_sample_fmt;
        size_t bps = bytes_per_asio_sample(sample_fmt_);
        size_t half_bytes = (size_t)bufferSize * bps;
        size_t total_bytes = (size_t)numChannels * 2 * half_bytes;
        buf_storage_ = (uint8_t *)calloc(total_bytes, 1);
        if (!buf_storage_) return ASE_NoMemory;

        num_active_ch_ = (int)numChannels;
        buffer_size_ = bufferSize;
        callbacks_ = *callbacks;

        for (int i = 0; i < num_active_ch_; i++) {
            chan_map_[i] = bufferInfos[i].channelNum;
            buf_ptrs_[i][0] = buf_storage_ + (size_t)(i * 2 + 0) * half_bytes;
            buf_ptrs_[i][1] = buf_storage_ + (size_t)(i * 2 + 1) * half_bytes;
            bufferInfos[i].buffers[0] = buf_ptrs_[i][0];
            bufferInfos[i].buffers[1] = buf_ptrs_[i][1];
        }

        use_time_info_ = false;
        if (callbacks_.asioMessage && callbacks_.bufferSwitchTimeInfo) {
            long sel_ok = callbacks_.asioMessage(kAsioSelectorSupported, kAsioSupportsTimeInfo, NULL, NULL);
            if (sel_ok == 1 && callbacks_.asioMessage(kAsioSupportsTimeInfo, 0, NULL, NULL) == 1)
                use_time_info_ = true;
        }

        shm_->client_channels = num_active_ch_;
        shm_->client_buffer_size = buffer_size_;
        buffers_created_ = true;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL disposeBuffers() override {
        stop();
        if (buf_storage_) {
            free(buf_storage_);
            buf_storage_ = NULL;
        }
        memset(buf_ptrs_, 0, sizeof(buf_ptrs_));
        num_active_ch_ = 0;
        buffers_created_ = false;
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL controlPanel() override {
        UINT msg = RegisterWindowMessageW(AES67VSC_SHOW_MSG_NAME);
        if (msg) PostMessageW(HWND_BROADCAST, msg, 0, 0);
        return ASE_OK;
    }

    ASIOError ASIO_METHOD_CALL future(long selector, void *opt) override {
        (void)opt;
        switch (selector) {
        case kAsioCanTimeInfo:
            return ASE_SUCCESS;
        default:
            return ASE_NotPresent;
        }
    }

    ASIOError ASIO_METHOD_CALL outputReady() override {
        return ASE_OK;
    }

private:
    bool connect_shm() {
        if (shm_) return true;
        h_shm_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, AES67VSC_SHM_NAME);
        if (!h_shm_) return false;
        shm_ = (Aes67Shm *)MapViewOfFile(h_shm_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Aes67Shm));
        if (!shm_) {
            CloseHandle(h_shm_);
            h_shm_ = NULL;
            return false;
        }
        h_tick_ = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, AES67VSC_TICK_EVENT_NAME);
        if (!h_tick_) {
            h_tick_ = CreateEventW(NULL, FALSE, FALSE, AES67VSC_TICK_EVENT_NAME);
        }
        return true;
    }

    void disconnect_shm() {
        if (shm_) {
            if ((DWORD)shm_->client_pid == GetCurrentProcessId()) {
                shm_->client_streaming = 0;
                shm_->client_active = 0;
                shm_->client_pid = 0;
                shm_->client_name[0] = '\0';
            }
            UnmapViewOfFile(shm_);
            shm_ = NULL;
        }
        if (h_shm_) { CloseHandle(h_shm_); h_shm_ = NULL; }
        if (h_tick_) { CloseHandle(h_tick_); h_tick_ = NULL; }
    }

    void cleanup_all() {
        disposeBuffers();
        disconnect_shm();
        inited_ = false;
    }

    static DWORD WINAPI callback_thread_entry(LPVOID param) {
        return static_cast<Aes67AsioDriver *>(param)->callback_loop();
    }

    DWORD callback_loop() {
        DWORD task_idx = 0;
        HANDLE avrt = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_idx);
        if (avrt)
            AvSetMmThreadPriority(avrt, AVRT_PRIORITY_CRITICAL);
        else
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

        /* Shield the dedicated AES67 Hard-RT TX core so our Priority-26 ASIO/VST3 callback never preempts it! */
        if (shm_) {
            int tx_core = shm_->tx_core_id;
            if (tx_core >= 1 && tx_core < (int)(sizeof(DWORD_PTR) * 8)) {
                DWORD_PTR proc_mask = 0, sys_mask = 0;
                if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask)) {
                    DWORD_PTR shield_mask = proc_mask & ~((DWORD_PTR)1ULL << tx_core);
                    if (shield_mask != 0)
                        SetThreadAffinityMask(GetCurrentThread(), shield_mask);
                }
            }
        }

        const size_t half_bytes = (size_t)buffer_size_ * bytes_per_asio_sample(sample_fmt_);
        const int64_t target_fill = (int64_t)buffer_size_ * (int64_t)cushion_blocks();
        int64_t last_seq = shm_ ? InterlockedCompareExchange64(&shm_->tick_seq, 0, 0) : 0;

        while (!InterlockedCompareExchange(&stop_flag_, 0, 0)) {
            DWORD wr = WaitForSingleObject(h_tick_, 50);
            if (InterlockedCompareExchange(&stop_flag_, 0, 0)) break;
            if (wr != WAIT_OBJECT_0) {
                if (shm_) shm_->client_heartbeat_ms = (int64_t)GetTickCount64();
                continue;
            }
            if (!shm_ || !shm_->engine_running) continue;

            int64_t cur_seq = InterlockedCompareExchange64(&shm_->tick_seq, 0, 0);
            int64_t pending = cur_seq - last_seq;
            if (pending < 1) pending = 1;
            if (pending > 3) pending = 3; /* cap catch-up burst after heavy VST3/Dirac block */
            last_seq = cur_seq;

            for (int64_t step = 0; step < pending; step++) {
                if (InterlockedCompareExchange(&stop_flag_, 0, 0)) break;
                if (step > 0) {
                    int64_t cur_wf = InterlockedCompareExchange64(&shm_->write_frame, 0, 0);
                    int64_t cur_rf = InterlockedCompareExchange64(&shm_->read_frame, 0, 0);
                    if ((cur_wf - cur_rf) >= target_fill) break;
                }

                shm_->client_heartbeat_ms = (int64_t)GetTickCount64();
                long idx = cur_buf_idx_;

                for (int c = 0; c < num_active_ch_; c++) {
                    memset(buf_ptrs_[c][idx], 0, half_bytes);
                }

                if (use_time_info_ && callbacks_.bufferSwitchTimeInfo) {
                    uint64_t pos = (uint64_t)InterlockedCompareExchange64(&shm_->sample_position, 0, 0);
                    uint64_t ns  = (uint64_t)InterlockedCompareExchange64(&shm_->last_tick_qpc_ns, 0, 0);
                    memset(&asio_time_, 0, sizeof(asio_time_));
                    asio_time_.timeInfo.speed = 1.0;
                    asio_time_.timeInfo.sampleRate = sample_rate_;
                    asio_time_.timeInfo.samplePosition.hi = (unsigned long)(pos >> 32);
                    asio_time_.timeInfo.samplePosition.lo = (unsigned long)(pos & 0xFFFFFFFFu);
                    asio_time_.timeInfo.systemTime.hi = (unsigned long)(ns >> 32);
                    asio_time_.timeInfo.systemTime.lo = (unsigned long)(ns & 0xFFFFFFFFu);
                    asio_time_.timeInfo.flags = kSystemTimeValid | kSamplePositionValid |
                                                kSampleRateValid | kSpeedValid;
                    callbacks_.bufferSwitchTimeInfo(&asio_time_, idx, ASIOTrue);
                } else if (callbacks_.bufferSwitch) {
                    callbacks_.bufferSwitch(idx, ASIOTrue);
                }

                if (InterlockedCompareExchange(&stop_flag_, 0, 0)) break;

                int64_t wf = InterlockedCompareExchange64(&shm_->write_frame, 0, 0);
                int64_t rf = InterlockedCompareExchange64(&shm_->read_frame, 0, 0);
                MemoryBarrier();
                if ((wf - rf) + buffer_size_ >= (AES67VSC_RING_FRAMES - 64)) {
                    InterlockedIncrement64(&shm_->stat_overruns);
                    cur_buf_idx_ ^= 1;
                    break;
                }

                int total_ch = shm_->num_channels;
                if (total_ch < 1 || total_ch > AES67VSC_MAX_CHANNELS)
                    total_ch = AES67VSC_MAX_CHANNELS;

                int64_t nan_cnt = 0;
                bool identity_f32 = (sample_fmt_ == AES67_ASIO_FMT_FLOAT32 && num_active_ch_ <= total_ch);
                if (identity_f32) {
                    for (int c = 0; c < num_active_ch_; c++) {
                        if (chan_map_[c] != c) { identity_f32 = false; break; }
                    }
                }

                if (identity_f32) {
                    const size_t tail_zero_bytes = (size_t)(total_ch - num_active_ch_) * sizeof(float);
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                    const __m128 vmax = _mm_set1_ps(32.0f);
                    const __m128 vmin = _mm_set1_ps(-32.0f);
                    const __m128i vexp = _mm_set1_epi32(0x7F800000);
                    long i = 0;
                    for (; i + 3 < buffer_size_; i += 4) {
                        float *d0 = &shm_->ring[((int)((wf + i + 0) & AES67VSC_RING_MASK)) * AES67VSC_MAX_CHANNELS];
                        float *d1 = &shm_->ring[((int)((wf + i + 1) & AES67VSC_RING_MASK)) * AES67VSC_MAX_CHANNELS];
                        float *d2 = &shm_->ring[((int)((wf + i + 2) & AES67VSC_RING_MASK)) * AES67VSC_MAX_CHANNELS];
                        float *d3 = &shm_->ring[((int)((wf + i + 3) & AES67VSC_RING_MASK)) * AES67VSC_MAX_CHANNELS];
                        for (int c = 0; c < num_active_ch_; c++) {
                            __m128 vf = _mm_loadu_ps(((const float *)buf_ptrs_[c][idx]) + i);
                            __m128i vi = _mm_castps_si128(vf);
                            __m128i vbad = _mm_cmpeq_epi32(_mm_and_si128(vi, vexp), vexp);
                            int bmask = _mm_movemask_ps(_mm_castsi128_ps(vbad));
                            if (bmask) {
                                nan_cnt += (bmask & 1) + ((bmask >> 1) & 1) + ((bmask >> 2) & 1) + ((bmask >> 3) & 1);
                                vf = _mm_andnot_ps(_mm_castsi128_ps(vbad), vf);
                            }
                            vf = _mm_min_ps(_mm_max_ps(vf, vmin), vmax);
                            alignas(16) float tmp[4];
                            _mm_store_ps(tmp, vf);
                            d0[c] = tmp[0];
                            d1[c] = tmp[1];
                            d2[c] = tmp[2];
                            d3[c] = tmp[3];
                        }
                        if (tail_zero_bytes > 0) {
                            memset(d0 + num_active_ch_, 0, tail_zero_bytes);
                            memset(d1 + num_active_ch_, 0, tail_zero_bytes);
                            memset(d2 + num_active_ch_, 0, tail_zero_bytes);
                            memset(d3 + num_active_ch_, 0, tail_zero_bytes);
                        }
                    }
                    for (; i < buffer_size_; i++) {
                        int ridx = (int)((wf + i) & AES67VSC_RING_MASK);
                        float *dst = &shm_->ring[ridx * AES67VSC_MAX_CHANNELS];
                        for (int c = 0; c < num_active_ch_; c++) {
                            float v = ((const float *)buf_ptrs_[c][idx])[i];
                            if (!isfinite(v)) { nan_cnt++; v = 0.0f; }
                            else if (v > 32.0f) v = 32.0f;
                            else if (v < -32.0f) v = -32.0f;
                            dst[c] = v;
                        }
                        if (tail_zero_bytes > 0)
                            memset(dst + num_active_ch_, 0, tail_zero_bytes);
                    }
#else
                    for (long i = 0; i < buffer_size_; i++) {
                        int ridx = (int)((wf + i) & AES67VSC_RING_MASK);
                        float *dst = &shm_->ring[ridx * AES67VSC_MAX_CHANNELS];
                        for (int c = 0; c < num_active_ch_; c++) {
                            float v = ((const float *)buf_ptrs_[c][idx])[i];
                            if (!isfinite(v)) { nan_cnt++; v = 0.0f; }
                            else if (v > 32.0f) v = 32.0f;
                            else if (v < -32.0f) v = -32.0f;
                            dst[c] = v;
                        }
                        if (tail_zero_bytes > 0)
                            memset(dst + num_active_ch_, 0, tail_zero_bytes);
                    }
#endif
                } else {
                    for (long i = 0; i < buffer_size_; i++) {
                        int ridx = (int)((wf + i) & AES67VSC_RING_MASK);
                        float *dst = &shm_->ring[ridx * AES67VSC_MAX_CHANNELS];
                        memset(dst, 0, (size_t)total_ch * sizeof(float));
                        for (int c = 0; c < num_active_ch_; c++) {
                            long ch = chan_map_[c];
                            if (ch >= 0 && ch < total_ch)
                                dst[ch] = read_asio_sample_as_f32(buf_ptrs_[c][idx], i, sample_fmt_, &nan_cnt);
                        }
                    }
                }
                if (nan_cnt > 0)
                    InterlockedExchangeAdd64(&shm_->stat_nan_guarded, nan_cnt);
                MemoryBarrier();
                InterlockedExchange64(&shm_->write_frame, wf + buffer_size_);
                cur_buf_idx_ ^= 1;
            }
        }

        if (avrt) AvRevertMmThreadCharacteristics(avrt);
        return 0;
    }

    volatile LONG ref_count_;
    HANDLE        h_shm_;
    Aes67Shm     *shm_;
    HANDLE        h_tick_;

    bool          inited_;
    bool          buffers_created_;
    bool          running_;
    bool          use_time_info_;

    int           num_active_ch_;
    long          buffer_size_;
    double        sample_rate_;
    int           sample_fmt_;
    long          chan_map_[AES67VSC_MAX_CHANNELS];
    uint8_t      *buf_storage_;
    uint8_t      *buf_ptrs_[AES67VSC_MAX_CHANNELS][2];
    ASIOCallbacks callbacks_;
    ASIOTime      asio_time_;

    HANDLE        cb_thread_;
    volatile LONG stop_flag_;
    long          cur_buf_idx_;
    char          err_msg_[128];
};

class Aes67ClassFactory final : public IClassFactory {
public:
    Aes67ClassFactory() : ref_count_(1) { InterlockedIncrement(&g_dllRefCount); }
    ~Aes67ClassFactory() { InterlockedDecrement(&g_dllRefCount); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_count_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = (ULONG)InterlockedDecrement(&ref_count_);
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *pUnkOuter, REFIID riid, void **ppv) override {
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        Aes67AsioDriver *drv = new Aes67AsioDriver();
        if (!drv) return E_OUTOFMEMORY;
        HRESULT hr = drv->QueryInterface(riid, ppv);
        drv->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) InterlockedIncrement(&g_dllRefCount);
        else       InterlockedDecrement(&g_dllRefCount);
        return S_OK;
    }

private:
    volatile LONG ref_count_;
};

static LONG reg_set_sz(HKEY root, const wchar_t *subkey, const wchar_t *val_name, const wchar_t *data) {
    HKEY hk = NULL;
    LONG rc = RegCreateKeyExW(root, subkey, 0, NULL, 0, KEY_WRITE, NULL, &hk, NULL);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExW(hk, val_name, 0, REG_SZ,
                        (const BYTE *)data, (DWORD)((wcslen(data) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return rc;
}

extern "C" {

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hInst;
        DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

HRESULT STDAPICALLTYPE DllCanUnloadNow(void) {
    return (g_dllRefCount == 0) ? S_OK : S_FALSE;
}

HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv) {
    if (!IsEqualCLSID(rclsid, CLSID_AES67VirtualASIO))
        return CLASS_E_CLASSNOTAVAILABLE;
    Aes67ClassFactory *cf = new Aes67ClassFactory();
    if (!cf) return E_OUTOFMEMORY;
    HRESULT hr = cf->QueryInterface(riid, ppv);
    cf->Release();
    return hr;
}

HRESULT STDAPICALLTYPE DllRegisterServer(void) {
    wchar_t dll_path[MAX_PATH] = {0};
    if (!GetModuleFileNameW(g_hModule, dll_path, MAX_PATH))
        return E_FAIL;

    wchar_t clsid_key[128];
    wchar_t inproc_key[160];
    wchar_t asio_key[128];
    _snwprintf(clsid_key, 128, L"SOFTWARE\\Classes\\CLSID\\%ls", AES67_ASIO_CLSID_STR);
    _snwprintf(inproc_key, 160, L"SOFTWARE\\Classes\\CLSID\\%ls\\InprocServer32", AES67_ASIO_CLSID_STR);
    _snwprintf(asio_key, 128, L"SOFTWARE\\ASIO\\%ls", AES67_ASIO_DRV_NAME);

    if (reg_set_sz(HKEY_LOCAL_MACHINE, clsid_key, NULL, AES67_ASIO_DRV_DESC) != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    if (reg_set_sz(HKEY_LOCAL_MACHINE, inproc_key, NULL, dll_path) != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    if (reg_set_sz(HKEY_LOCAL_MACHINE, inproc_key, L"ThreadingModel", L"Both") != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    if (reg_set_sz(HKEY_LOCAL_MACHINE, asio_key, L"CLSID", AES67_ASIO_CLSID_STR) != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    if (reg_set_sz(HKEY_LOCAL_MACHINE, asio_key, L"Description", AES67_ASIO_DRV_DESC) != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    return S_OK;
}

HRESULT STDAPICALLTYPE DllUnregisterServer(void) {
    wchar_t clsid_key[128];
    wchar_t asio_key[128];
    _snwprintf(clsid_key, 128, L"SOFTWARE\\Classes\\CLSID\\%ls", AES67_ASIO_CLSID_STR);
    _snwprintf(asio_key, 128, L"SOFTWARE\\ASIO\\%ls", AES67_ASIO_DRV_NAME);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, asio_key);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid_key);
    return S_OK;
}

} /* extern "C" */
