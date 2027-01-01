/*
 * AES67 Virtual Soundcard Studio - macOS CoreAudio HAL AudioServerPlugin
 * Pure user-space virtual multi-channel soundcard (Universal2 arm64 + x86_64).
 * Bridges macOS CoreAudio Float32 mix buffer into /tmp/aes67vsc_shm_v6 SPSC ringbuffer.
 */
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>

#include "../posix/aes67_posix_shm.h"

enum {
    kObjID_PlugIn        = kAudioObjectPlugInObject,
    kObjID_Device        = 2,
    kObjID_Stream_Output = 3,
    kObjID_Volume_Master = 4
};

#define kZeroTsPeriodFrames 4096

static pthread_mutex_t          g_mtx = PTHREAD_MUTEX_INITIALIZER;
static UInt32                   g_ref_count = 0;
static AudioServerPlugInHostRef g_host = NULL;
static UInt32                   g_io_clients = 0;
static Float64                  g_sample_rate = 48000.0;
static UInt32                   g_channels = 16;
static UInt64                   g_anchor_host_time = 0;
static UInt64                   g_ts_seed = 1;
static double                   g_host_ticks_per_frame = 0.0;
static Aes67PosixShm           *g_shm = NULL;

static void connect_posix_shm(void) {
    if (g_shm) return;
    int fd = open(AES67_POSIX_SHM_PATH, O_RDWR, 0666);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) == 0 && (size_t)st.st_size >= sizeof(Aes67PosixShm)) {
        void *p = mmap(NULL, sizeof(Aes67PosixShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) {
            Aes67PosixShm *s = (Aes67PosixShm *)p;
            if (s->magic == AES67_POSIX_MAGIC && s->version == AES67_POSIX_VERSION) {
                g_shm = s;
            } else {
                munmap(p, sizeof(Aes67PosixShm));
            }
        }
    }
    close(fd);
}

static void update_timebase(void) {
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    double ns_per_frame = 1000000000.0 / (g_sample_rate > 0.0 ? g_sample_rate : 48000.0);
    g_host_ticks_per_frame = ns_per_frame * ((double)tb.denom / (double)tb.numer);
}

static HRESULT AES67_QueryInterface(void *inDriver, REFIID inUUID, LPVOID *outInterface);
static ULONG   AES67_AddRef(void *inDriver);
static ULONG   AES67_Release(void *inDriver);

static OSStatus AES67_Initialize(AudioServerPlugInDriverRef inDriver, AudioServerPlugInHostRef inHost) {
    (void)inDriver;
    g_host = inHost;
    connect_posix_shm();
    if (g_shm) {
        if (g_shm->sample_rate == 48000 || g_shm->sample_rate == 96000)
            g_sample_rate = (Float64)g_shm->sample_rate;
        if (g_shm->num_channels >= 1 && g_shm->num_channels <= 64)
            g_channels = (UInt32)g_shm->num_channels;
    }
    update_timebase();
    return kAudioHardwareNoError;
}

static OSStatus AES67_CreateDevice(AudioServerPlugInDriverRef d, CFDictionaryRef desc,
                                   const AudioServerPlugInClientInfo *ci, AudioObjectID *outID) {
    (void)d; (void)desc; (void)ci; (void)outID;
    return kAudioHardwareUnsupportedOperationError;
}
static OSStatus AES67_DestroyDevice(AudioServerPlugInDriverRef d, AudioObjectID id) {
    (void)d; (void)id;
    return kAudioHardwareUnsupportedOperationError;
}
static OSStatus AES67_AddDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID id,
                                      const AudioServerPlugInClientInfo *ci) {
    (void)d; (void)id; (void)ci;
    return kAudioHardwareNoError;
}
static OSStatus AES67_RemoveDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID id,
                                         const AudioServerPlugInClientInfo *ci) {
    (void)d; (void)id; (void)ci;
    return kAudioHardwareNoError;
}
static OSStatus AES67_PerformDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID id,
                                                       UInt64 act, void *info) {
    (void)d; (void)id; (void)info;
    pthread_mutex_lock(&g_mtx);
    if (act == 48000 || act == 96000) {
        g_sample_rate = (Float64)act;
        update_timebase();
        g_ts_seed++;
    }
    pthread_mutex_unlock(&g_mtx);
    return kAudioHardwareNoError;
}
static OSStatus AES67_AbortDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID id,
                                                     UInt64 act, void *info) {
    (void)d; (void)id; (void)act; (void)info;
    return kAudioHardwareNoError;
}

static Boolean AES67_HasProperty(AudioServerPlugInDriverRef d, AudioObjectID objID,
                                 pid_t pid, const AudioObjectPropertyAddress *addr) {
    (void)d; (void)pid;
    if (!addr) return false;
    if (objID == kObjID_PlugIn) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
        case kAudioObjectPropertyManufacturer:
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList:
        case kAudioPlugInPropertyTranslateUIDToDevice:
        case kAudioPlugInPropertyResourceBundle:
            return true;
        }
    } else if (objID == kObjID_Device) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
        case kAudioObjectPropertyName:
        case kAudioObjectPropertyManufacturer:
        case kAudioObjectPropertyOwnedObjects:
        case kAudioDevicePropertyDeviceUID:
        case kAudioDevicePropertyModelUID:
        case kAudioDevicePropertyTransportType:
        case kAudioDevicePropertyRelatedDevices:
        case kAudioDevicePropertyClockDomain:
        case kAudioDevicePropertyDeviceIsAlive:
        case kAudioDevicePropertyDeviceIsRunning:
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
        case kAudioDevicePropertyLatency:
        case kAudioDevicePropertyStreams:
        case kAudioObjectPropertyControlList:
        case kAudioDevicePropertySafetyOffset:
        case kAudioDevicePropertyNominalSampleRate:
        case kAudioDevicePropertyAvailableNominalSampleRates:
        case kAudioDevicePropertyIsHidden:
        case kAudioDevicePropertyZeroTimeStampPeriod:
            return true;
        }
    } else if (objID == kObjID_Stream_Output) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
        case kAudioStreamPropertyIsActive:
        case kAudioStreamPropertyDirection:
        case kAudioStreamPropertyTerminalType:
        case kAudioStreamPropertyStartingChannel:
        case kAudioStreamPropertyLatency:
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats:
            return true;
        }
    }
    return false;
}

static OSStatus AES67_IsPropertySettable(AudioServerPlugInDriverRef d, AudioObjectID objID,
                                         pid_t pid, const AudioObjectPropertyAddress *addr,
                                         Boolean *outSettable) {
    (void)d; (void)pid;
    if (!addr || !outSettable) return kAudioHardwareIllegalOperationError;
    *outSettable = (objID == kObjID_Device && addr->mSelector == kAudioDevicePropertyNominalSampleRate);
    return kAudioHardwareNoError;
}

static void fill_stream_asbd(AudioStreamBasicDescription *asbd, Float64 sr, UInt32 ch) {
    memset(asbd, 0, sizeof(*asbd));
    asbd->mSampleRate       = sr;
    asbd->mFormatID         = kAudioFormatLinearPCM;
    asbd->mFormatFlags      = kAudioFormatFlagsNativeFloatPacked;
    asbd->mBytesPerPacket   = 4 * ch;
    asbd->mFramesPerPacket  = 1;
    asbd->mBytesPerFrame    = 4 * ch;
    asbd->mChannelsPerFrame = ch;
    asbd->mBitsPerChannel   = 32;
}

static OSStatus AES67_GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID objID,
                                          pid_t pid, const AudioObjectPropertyAddress *addr,
                                          UInt32 qSize, const void *qData, UInt32 *outSize) {
    (void)d; (void)pid; (void)qSize; (void)qData;
    if (!addr || !outSize) return kAudioHardwareIllegalOperationError;

    if (objID == kObjID_PlugIn) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList:
        case kAudioPlugInPropertyTranslateUIDToDevice:
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyManufacturer:
        case kAudioPlugInPropertyResourceBundle:
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        }
    } else if (objID == kObjID_Device) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
        case kAudioDevicePropertyRelatedDevices:
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyName:
        case kAudioObjectPropertyManufacturer:
        case kAudioDevicePropertyDeviceUID:
        case kAudioDevicePropertyModelUID:
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyTransportType:
        case kAudioDevicePropertyClockDomain:
        case kAudioDevicePropertyDeviceIsAlive:
        case kAudioDevicePropertyDeviceIsRunning:
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
        case kAudioDevicePropertyLatency:
        case kAudioDevicePropertySafetyOffset:
        case kAudioDevicePropertyIsHidden:
        case kAudioDevicePropertyZeroTimeStampPeriod:
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwnedObjects:
        case kAudioDevicePropertyStreams:
            *outSize = (addr->mScope == kAudioObjectPropertyScopeInput) ? 0 : sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyControlList:
            *outSize = 0;
            return kAudioHardwareNoError;
        case kAudioDevicePropertyNominalSampleRate:
            *outSize = sizeof(Float64);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyAvailableNominalSampleRates:
            *outSize = 2 * sizeof(AudioValueRange);
            return kAudioHardwareNoError;
        }
    } else if (objID == kObjID_Stream_Output) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
        case kAudioObjectPropertyClass:
        case kAudioObjectPropertyOwner:
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyIsActive:
        case kAudioStreamPropertyDirection:
        case kAudioStreamPropertyTerminalType:
        case kAudioStreamPropertyStartingChannel:
        case kAudioStreamPropertyLatency:
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
            *outSize = sizeof(AudioStreamBasicDescription);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats:
            *outSize = 2 * sizeof(AudioStreamRangedDescription);
            return kAudioHardwareNoError;
        }
    }
    return kAudioHardwareUnknownPropertyError;
}

static OSStatus AES67_GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID objID,
                                      pid_t pid, const AudioObjectPropertyAddress *addr,
                                      UInt32 qSize, const void *qData,
                                      UInt32 inSize, UInt32 *outSize, void *outData) {
    (void)d; (void)pid; (void)qSize;
    if (!addr || !outSize || !outData) return kAudioHardwareIllegalOperationError;

    if (objID == kObjID_PlugIn) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
            if (inSize < sizeof(AudioClassID)) return kAudioHardwareBadPropertySizeError;
            *((AudioClassID *)outData) = kAudioObjectClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyClass:
            if (inSize < sizeof(AudioClassID)) return kAudioHardwareBadPropertySizeError;
            *((AudioClassID *)outData) = kAudioPlugInClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwner:
            if (inSize < sizeof(AudioObjectID)) return kAudioHardwareBadPropertySizeError;
            *((AudioObjectID *)outData) = kAudioObjectUnknown;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyManufacturer:
            if (inSize < sizeof(CFStringRef)) return kAudioHardwareBadPropertySizeError;
            *((CFStringRef *)outData) = CFSTR("AES67 Virtual Soundcard Open Source Studio");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList:
            if (inSize < sizeof(AudioObjectID)) return kAudioHardwareBadPropertySizeError;
            *((AudioObjectID *)outData) = kObjID_Device;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioPlugInPropertyTranslateUIDToDevice: {
            if (inSize < sizeof(AudioObjectID) || !qData) return kAudioHardwareBadPropertySizeError;
            CFStringRef uid = *((const CFStringRef *)qData);
            *((AudioObjectID *)outData) = (uid && CFEqual(uid, CFSTR("AES67VirtualSoundcard_UID")))
                                        ? kObjID_Device : kAudioObjectUnknown;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        }
        case kAudioPlugInPropertyResourceBundle:
            if (inSize < sizeof(CFStringRef)) return kAudioHardwareBadPropertySizeError;
            *((CFStringRef *)outData) = CFSTR("");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        }
    } else if (objID == kObjID_Device) {
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
            *((AudioClassID *)outData) = kAudioObjectClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyClass:
            *((AudioClassID *)outData) = kAudioDeviceClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwner:
            *((AudioObjectID *)outData) = kObjID_PlugIn;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyName:
            *((CFStringRef *)outData) = CFSTR("AES67 Virtual Soundcard Studio");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyManufacturer:
            *((CFStringRef *)outData) = CFSTR("AES67 Open Source Studio");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyDeviceUID:
            *((CFStringRef *)outData) = CFSTR("AES67VirtualSoundcard_UID");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyModelUID:
            *((CFStringRef *)outData) = CFSTR("AES67VirtualSoundcard_Model_v3_8");
            *outSize = sizeof(CFStringRef);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyTransportType:
            *((UInt32 *)outData) = kAudioDeviceTransportTypeAVB;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyRelatedDevices:
            *((AudioObjectID *)outData) = kObjID_Device;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyClockDomain:
            *((UInt32 *)outData) = 0;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyDeviceIsAlive:
            *((UInt32 *)outData) = 1;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyDeviceIsRunning:
            *((UInt32 *)outData) = (g_io_clients > 0) ? 1 : 0;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
            *((UInt32 *)outData) = (addr->mScope == kAudioObjectPropertyScopeInput) ? 0 : 1;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyLatency:
        case kAudioDevicePropertySafetyOffset:
            *((UInt32 *)outData) = 48;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyIsHidden:
            *((UInt32 *)outData) = 0;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyZeroTimeStampPeriod:
            *((UInt32 *)outData) = kZeroTsPeriodFrames;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwnedObjects:
        case kAudioDevicePropertyStreams:
            if (addr->mScope == kAudioObjectPropertyScopeInput) {
                *outSize = 0;
                return kAudioHardwareNoError;
            }
            *((AudioObjectID *)outData) = kObjID_Stream_Output;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyControlList:
            *outSize = 0;
            return kAudioHardwareNoError;
        case kAudioDevicePropertyNominalSampleRate:
            *((Float64 *)outData) = g_sample_rate;
            *outSize = sizeof(Float64);
            return kAudioHardwareNoError;
        case kAudioDevicePropertyAvailableNominalSampleRates: {
            if (inSize < 2 * sizeof(AudioValueRange)) return kAudioHardwareBadPropertySizeError;
            AudioValueRange *r = (AudioValueRange *)outData;
            r[0].mMinimum = 48000.0; r[0].mMaximum = 48000.0;
            r[1].mMinimum = 96000.0; r[1].mMaximum = 96000.0;
            *outSize = 2 * sizeof(AudioValueRange);
            return kAudioHardwareNoError;
        }
        }
    } else if (objID == kObjID_Stream_Output) {
        connect_posix_shm();
        if (g_shm && g_shm->num_channels >= 1 && g_shm->num_channels <= 64)
            g_channels = (UInt32)g_shm->num_channels;
        switch (addr->mSelector) {
        case kAudioObjectPropertyBaseClass:
            *((AudioClassID *)outData) = kAudioObjectClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyClass:
            *((AudioClassID *)outData) = kAudioStreamClassID;
            *outSize = sizeof(AudioClassID);
            return kAudioHardwareNoError;
        case kAudioObjectPropertyOwner:
            *((AudioObjectID *)outData) = kObjID_Device;
            *outSize = sizeof(AudioObjectID);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyIsActive:
            *((UInt32 *)outData) = 1;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyDirection:
            *((UInt32 *)outData) = 0; /* 0 = output */
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyTerminalType:
            *((UInt32 *)outData) = kAudioStreamTerminalTypeSpeaker;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyStartingChannel:
            *((UInt32 *)outData) = 1;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyLatency:
            *((UInt32 *)outData) = 0;
            *outSize = sizeof(UInt32);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
            if (inSize < sizeof(AudioStreamBasicDescription)) return kAudioHardwareBadPropertySizeError;
            fill_stream_asbd((AudioStreamBasicDescription *)outData, g_sample_rate, g_channels);
            *outSize = sizeof(AudioStreamBasicDescription);
            return kAudioHardwareNoError;
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats: {
            if (inSize < 2 * sizeof(AudioStreamRangedDescription)) return kAudioHardwareBadPropertySizeError;
            AudioStreamRangedDescription *rd = (AudioStreamRangedDescription *)outData;
            fill_stream_asbd(&rd[0].mFormat, 48000.0, g_channels);
            rd[0].mSampleRateRange.mMinimum = 48000.0;
            rd[0].mSampleRateRange.mMaximum = 48000.0;
            fill_stream_asbd(&rd[1].mFormat, 96000.0, g_channels);
            rd[1].mSampleRateRange.mMinimum = 96000.0;
            rd[1].mSampleRateRange.mMaximum = 96000.0;
            *outSize = 2 * sizeof(AudioStreamRangedDescription);
            return kAudioHardwareNoError;
        }
        }
    }
    return kAudioHardwareUnknownPropertyError;
}

static OSStatus AES67_SetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID objID,
                                      pid_t pid, const AudioObjectPropertyAddress *addr,
                                      UInt32 qSize, const void *qData, UInt32 inSize, const void *inData) {
    (void)d; (void)pid; (void)qSize; (void)qData;
    if (objID == kObjID_Device && addr && addr->mSelector == kAudioDevicePropertyNominalSampleRate) {
        if (inSize < sizeof(Float64) || !inData) return kAudioHardwareBadPropertySizeError;
        Float64 sr = *((const Float64 *)inData);
        if (sr != 48000.0 && sr != 96000.0) return kAudioDeviceUnsupportedFormatError;
        if (g_host) g_host->RequestDeviceConfigurationChange(g_host, kObjID_Device, (UInt64)sr, NULL);
        return kAudioHardwareNoError;
    }
    return kAudioHardwareUnsupportedOperationError;
}

static OSStatus AES67_StartIO(AudioServerPlugInDriverRef d, AudioObjectID devID, UInt32 clientID) {
    (void)d; (void)devID; (void)clientID;
    pthread_mutex_lock(&g_mtx);
    connect_posix_shm();
    if (g_io_clients == 0) {
        g_anchor_host_time = mach_absolute_time();
        update_timebase();
        if (g_shm) {
            int64_t rf = __atomic_load_n(&g_shm->read_frame, __ATOMIC_ACQUIRE);
            __atomic_store_n(&g_shm->write_frame, rf + 720, __ATOMIC_RELEASE);
            snprintf(g_shm->client_name, sizeof(g_shm->client_name), "macOS CoreAudio HAL");
            g_shm->client_active = 1;
            g_shm->client_streaming = 1;
        }
    }
    g_io_clients++;
    pthread_mutex_unlock(&g_mtx);
    return kAudioHardwareNoError;
}

static OSStatus AES67_StopIO(AudioServerPlugInDriverRef d, AudioObjectID devID, UInt32 clientID) {
    (void)d; (void)devID; (void)clientID;
    pthread_mutex_lock(&g_mtx);
    if (g_io_clients > 0) g_io_clients--;
    if (g_io_clients == 0 && g_shm) {
        g_shm->client_streaming = 0;
        g_shm->client_active = 0;
    }
    pthread_mutex_unlock(&g_mtx);
    return kAudioHardwareNoError;
}

static OSStatus AES67_GetZeroTimeStamp(AudioServerPlugInDriverRef d, AudioObjectID devID,
                                       UInt32 clientID, Float64 *outSampleTime,
                                       UInt64 *outHostTime, UInt64 *outSeed) {
    (void)d; (void)devID; (void)clientID;
    UInt64 now = mach_absolute_time();
    double ticks_per_period = g_host_ticks_per_frame * (double)kZeroTsPeriodFrames;
    if (ticks_per_period <= 1.0) ticks_per_period = 1000000.0;
    UInt64 elapsed = (now > g_anchor_host_time) ? (now - g_anchor_host_time) : 0;
    UInt64 periods = (UInt64)((double)elapsed / ticks_per_period);
    if (outSampleTime) *outSampleTime = (Float64)(periods * kZeroTsPeriodFrames);
    if (outHostTime)   *outHostTime   = g_anchor_host_time + (UInt64)((double)periods * ticks_per_period);
    if (outSeed)       *outSeed       = g_ts_seed;
    return kAudioHardwareNoError;
}

static OSStatus AES67_WillDoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID devID,
                                        UInt32 clientID, UInt32 opID,
                                        Boolean *outWillDo, Boolean *outInPlace) {
    (void)d; (void)devID; (void)clientID;
    Boolean will = (opID == kAudioServerPlugInIOOperationWriteMix);
    if (outWillDo)  *outWillDo  = will;
    if (outInPlace) *outInPlace = true;
    return kAudioHardwareNoError;
}

static OSStatus AES67_BeginIOOperation(AudioServerPlugInDriverRef d, AudioObjectID devID,
                                       UInt32 clientID, UInt32 opID, UInt32 frames,
                                       const AudioServerPlugInIOCycleInfo *ci) {
    (void)d; (void)devID; (void)clientID; (void)opID; (void)frames; (void)ci;
    return kAudioHardwareNoError;
}

static OSStatus AES67_DoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID devID,
                                    AudioObjectID streamID, UInt32 clientID, UInt32 opID,
                                    UInt32 frames, const AudioServerPlugInIOCycleInfo *ci,
                                    void *ioMainBuffer, void *ioSecondaryBuffer) {
    (void)d; (void)devID; (void)streamID; (void)clientID; (void)ci; (void)ioSecondaryBuffer;
    if (opID == kAudioServerPlugInIOOperationWriteMix && ioMainBuffer && g_shm) {
        const float *src = (const float *)ioMainBuffer;
        UInt32 ch = g_channels;
        if (ch > AES67_MAX_CH) ch = AES67_MAX_CH;
        int64_t wf = __atomic_load_n(&g_shm->write_frame, __ATOMIC_RELAXED);
        for (UInt32 i = 0; i < frames; i++) {
            int idx = (int)((wf + i) & AES67_RING_MASK);
            float *dst = &g_shm->ring[idx * AES67_MAX_CH];
            memcpy(dst, src + (size_t)i * ch, ch * sizeof(float));
        }
        __atomic_store_n(&g_shm->write_frame, wf + (int64_t)frames, __ATOMIC_RELEASE);
        g_shm->client_streaming = 1;
    }
    return kAudioHardwareNoError;
}

static OSStatus AES67_EndIOOperation(AudioServerPlugInDriverRef d, AudioObjectID devID,
                                     UInt32 clientID, UInt32 opID, UInt32 frames,
                                     const AudioServerPlugInIOCycleInfo *ci) {
    (void)d; (void)devID; (void)clientID; (void)opID; (void)frames; (void)ci;
    return kAudioHardwareNoError;
}

static AudioServerPlugInDriverInterface g_Interface = {
    NULL,
    AES67_QueryInterface,
    AES67_AddRef,
    AES67_Release,
    AES67_Initialize,
    AES67_CreateDevice,
    AES67_DestroyDevice,
    AES67_AddDeviceClient,
    AES67_RemoveDeviceClient,
    AES67_PerformDeviceConfigurationChange,
    AES67_AbortDeviceConfigurationChange,
    AES67_HasProperty,
    AES67_IsPropertySettable,
    AES67_GetPropertyDataSize,
    AES67_GetPropertyData,
    AES67_SetPropertyData,
    AES67_StartIO,
    AES67_StopIO,
    AES67_GetZeroTimeStamp,
    AES67_WillDoIOOperation,
    AES67_BeginIOOperation,
    AES67_DoIOOperation,
    AES67_EndIOOperation
};

static AudioServerPlugInDriverInterface *g_DriverPtr = &g_Interface;

static HRESULT AES67_QueryInterface(void *inDriver, REFIID inUUID, LPVOID *outInterface) {
    (void)inDriver;
    if (!outInterface) return kAudioHardwareIllegalOperationError;
    CFUUIDRef req = CFUUIDCreateFromUUIDBytes(NULL, inUUID);
    if (req && (CFEqual(req, IUnknownUUID) || CFEqual(req, kAudioServerPlugInDriverInterfaceUUID))) {
        CFRelease(req);
        AES67_AddRef(&g_DriverPtr);
        *outInterface = &g_DriverPtr;
        return S_OK;
    }
    if (req) CFRelease(req);
    *outInterface = NULL;
    return E_NOINTERFACE;
}

static ULONG AES67_AddRef(void *inDriver) {
    (void)inDriver;
    return __atomic_add_fetch(&g_ref_count, 1, __ATOMIC_SEQ_CST);
}

static ULONG AES67_Release(void *inDriver) {
    (void)inDriver;
    UInt32 cur = __atomic_load_n(&g_ref_count, __ATOMIC_SEQ_CST);
    return (cur > 0) ? __atomic_sub_fetch(&g_ref_count, 1, __ATOMIC_SEQ_CST) : 0;
}

__attribute__((visibility("default")))
void *AES67AudioServerPlugIn_Create(CFAllocatorRef inAllocator, CFUUIDRef inRequestedTypeUUID) {
    (void)inAllocator;
    if (inRequestedTypeUUID && CFEqual(inRequestedTypeUUID, kAudioServerPlugInTypeUUID)) {
        AES67_AddRef(&g_DriverPtr);
        return &g_DriverPtr;
    }
    return NULL;
}
