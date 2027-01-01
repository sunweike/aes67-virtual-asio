#ifndef AES67VSC_ASIO_ABI_H
#define AES67VSC_ASIO_ABI_H

/* Clean-room Windows x64 ASIO 2.3 binary COM ABI definitions.
 * Field order, sizes, and vtable slots match Steinberg's public ASIO 2.3
 * specification and mpv's ao_asio.h / REAPER / REW on 64-bit Windows. */

#include <windows.h>
#include <unknwn.h>
#include <stdint.h>

#pragma pack(push, 4)

typedef struct ASIOSamples {
    unsigned long hi;
    unsigned long lo;
} ASIOSamples;

typedef struct ASIOTimeStamp {
    unsigned long hi;
    unsigned long lo;
} ASIOTimeStamp;

typedef double ASIOSampleRate;

typedef long ASIOBool;
enum {
    ASIOFalse = 0,
    ASIOTrue  = 1
};

typedef long ASIOSampleType;
enum {
    ASIOSTInt16MSB   = 0,
    ASIOSTInt24MSB   = 1,
    ASIOSTInt32MSB   = 2,
    ASIOSTFloat32MSB = 3,
    ASIOSTFloat64MSB = 4,

    ASIOSTInt16LSB   = 16,
    ASIOSTInt24LSB   = 17,
    ASIOSTInt32LSB   = 18,
    ASIOSTFloat32LSB = 19,
    ASIOSTFloat64LSB = 20
};

typedef long ASIOError;
enum {
    ASE_OK               = 0,
    ASE_SUCCESS          = 0x3f4847a0,
    ASE_NotPresent       = -1000,
    ASE_HWMalfunction    = -999,
    ASE_InvalidParameter = -998,
    ASE_InvalidMode      = -997,
    ASE_SPNotAdvancing   = -996,
    ASE_NoClock          = -995,
    ASE_NoMemory         = -994
};

typedef struct ASIOTimeCode {
    double        speed;
    ASIOSamples   timeCodeSamples;
    unsigned long flags;
    char          future[64];
} ASIOTimeCode;

typedef struct AsioTimeInfo {
    double         speed;
    ASIOTimeStamp  systemTime;
    ASIOSamples    samplePosition;
    ASIOSampleRate sampleRate;
    unsigned long  flags;
    char           reserved[12];
} AsioTimeInfo;

enum {
    kSystemTimeValid     = 1,
    kSamplePositionValid = 1 << 1,
    kSampleRateValid     = 1 << 2,
    kSpeedValid          = 1 << 3,
    kSampleRateChanged   = 1 << 4,
    kClockSourceChanged  = 1 << 5
};

typedef struct ASIOTime {
    long         reserved[4];
    AsioTimeInfo timeInfo;
    ASIOTimeCode timeCode;
} ASIOTime;

typedef struct ASIOCallbacks {
    void      (*bufferSwitch)(long doubleBufferIndex, ASIOBool directProcess);
    void      (*sampleRateDidChange)(ASIOSampleRate sRate);
    long      (*asioMessage)(long selector, long value, void *message, double *opt);
    ASIOTime *(*bufferSwitchTimeInfo)(ASIOTime *params, long doubleBufferIndex, ASIOBool directProcess);
} ASIOCallbacks;

enum {
    kAsioSelectorSupported    = 1,
    kAsioEngineVersion        = 2,
    kAsioResetRequest         = 3,
    kAsioBufferSizeChange     = 4,
    kAsioResyncRequest        = 5,
    kAsioLatenciesChanged     = 6,
    kAsioSupportsTimeInfo     = 7,
    kAsioSupportsTimeCode     = 8,
    kAsioMMCCommand           = 9,
    kAsioSupportsInputMonitor = 10,
    kAsioSupportsInputGain    = 11,
    kAsioSupportsInputMeter   = 12,
    kAsioSupportsOutputGain   = 13,
    kAsioSupportsOutputMeter  = 14,
    kAsioOverload             = 15
};

enum {
    kAsioEnableTimeCodeRead  = 1,
    kAsioDisableTimeCodeRead = 2,
    kAsioSetInputMonitor     = 3,
    kAsioTransport           = 4,
    kAsioSetInputGain        = 5,
    kAsioGetInputMeter       = 6,
    kAsioSetOutputGain       = 7,
    kAsioGetOutputMeter      = 8,
    kAsioCanInputMonitor     = 9,
    kAsioCanTimeInfo         = 10,
    kAsioCanTimeCode         = 11,
    kAsioCanTransport        = 12,
    kAsioCanInputGain        = 13,
    kAsioCanInputMeter       = 14,
    kAsioCanOutputGain       = 15,
    kAsioCanOutputMeter      = 16
};

typedef struct ASIOClockSource {
    long     index;
    long     associatedChannel;
    long     associatedGroup;
    ASIOBool isCurrentSource;
    char     name[32];
} ASIOClockSource;

typedef struct ASIOChannelInfo {
    long           channel;
    ASIOBool       isInput;
    ASIOBool       isActive;
    long           channelGroup;
    ASIOSampleType type;
    char           name[32];
} ASIOChannelInfo;

typedef struct ASIOBufferInfo {
    ASIOBool isInput;
    long     channelNum;
    void    *buffers[2];
} ASIOBufferInfo;

#pragma pack(pop)

/* Fixed CLSID / IID for AES67 Virtual ASIO:
 * {7A3E67C1-4800-4E24-A670-8F21D0E4B203}
 * Note: Steinberg ASIO convention uses the same GUID for CLSID and IID. */
static const GUID CLSID_AES67VirtualASIO = {
    0x7a3e67c1, 0x4800, 0x4e24,
    { 0xa6, 0x70, 0x8f, 0x21, 0xd0, 0xe4, 0xb2, 0x03 }
};

#define AES67_ASIO_CLSID_STR  L"{7A3E67C1-4800-4E24-A670-8F21D0E4B203}"
#define AES67_ASIO_DRV_NAME   L"AES67 Virtual ASIO"
#define AES67_ASIO_DRV_DESC   L"AES67 Virtual Soundcard ASIO Driver"

#ifdef __cplusplus
/* Steinberg ASIO 2.3 calling convention:
 * - On 64-bit Windows (x64 & ARM64): unified MS ABI (STDMETHODCALLTYPE == __thiscall).
 * - On 32-bit Windows (x86 / WOW64): IUnknown uses __stdcall, IASIO methods use C++ __thiscall. */
#if defined(__i386__) || defined(_M_IX86)
#define ASIO_METHOD_CALL __thiscall
#else
#define ASIO_METHOD_CALL STDMETHODCALLTYPE
#endif

/* Exact IASIO COM interface (21 methods after IUnknown = 24 vtbl slots). */
struct IASIO : public IUnknown {
    virtual ASIOBool  ASIO_METHOD_CALL init(void *sysHandle) = 0;
    virtual void      ASIO_METHOD_CALL getDriverName(char *name) = 0;
    virtual long      ASIO_METHOD_CALL getDriverVersion() = 0;
    virtual void      ASIO_METHOD_CALL getErrorMessage(char *string) = 0;
    virtual ASIOError ASIO_METHOD_CALL start() = 0;
    virtual ASIOError ASIO_METHOD_CALL stop() = 0;
    virtual ASIOError ASIO_METHOD_CALL getChannels(long *numInputChannels, long *numOutputChannels) = 0;
    virtual ASIOError ASIO_METHOD_CALL getLatencies(long *inputLatency, long *outputLatency) = 0;
    virtual ASIOError ASIO_METHOD_CALL getBufferSize(long *minSize, long *maxSize,
                                                     long *preferredSize, long *granularity) = 0;
    virtual ASIOError ASIO_METHOD_CALL canSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError ASIO_METHOD_CALL getSampleRate(ASIOSampleRate *sampleRate) = 0;
    virtual ASIOError ASIO_METHOD_CALL setSampleRate(ASIOSampleRate sampleRate) = 0;
    virtual ASIOError ASIO_METHOD_CALL getClockSources(ASIOClockSource *clocks, long *numSources) = 0;
    virtual ASIOError ASIO_METHOD_CALL setClockSource(long reference) = 0;
    virtual ASIOError ASIO_METHOD_CALL getSamplePosition(ASIOSamples *sPos, ASIOTimeStamp *tStamp) = 0;
    virtual ASIOError ASIO_METHOD_CALL getChannelInfo(ASIOChannelInfo *info) = 0;
    virtual ASIOError ASIO_METHOD_CALL createBuffers(ASIOBufferInfo *bufferInfos, long numChannels,
                                                     long bufferSize, ASIOCallbacks *callbacks) = 0;
    virtual ASIOError ASIO_METHOD_CALL disposeBuffers() = 0;
    virtual ASIOError ASIO_METHOD_CALL controlPanel() = 0;
    virtual ASIOError ASIO_METHOD_CALL future(long selector, void *opt) = 0;
    virtual ASIOError ASIO_METHOD_CALL outputReady() = 0;
};
#endif

#endif /* AES67VSC_ASIO_ABI_H */
