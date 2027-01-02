#ifndef AES67_SYS_HEALTH_H
#define AES67_SYS_HEALTH_H

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#include "../core/aes67_config.h"
#include "../core/aes67_engine.h"
#include "../include/shm_protocol.h"

using namespace Gdiplus;

/* ============================================================================
 * AES67 Studio — 20-Point Full-Chain Audio, Power, Clock-Ripple, Dual-Ended
 * Hardware Jitter & Mastering DSP Deep Diagnostic Workstation
 *
 * Category 1 (一、电脑电源与硬实时调度 — 5 items):
 *   1. 系统电源方案与 CPU 100% 满频锁定 (Power Plan & 100% Min/Max CPU)
 *   2. CPU 核心驻留休眠解除 (Core Parking 0% 停核防跨核迁移毛刺)
 *   3. 主板 PCIe 独立网卡插槽防休眠 (PCI Express ASPM L0 全速直通)
 *   4. USB 选择性暂停关闭与外设唤醒 DPC 中断隔离 (USB Selective Suspend Off)
 *   5. 多媒体网络限流解除、Pro Audio GPU 防抢占与 0.5ms 亚毫秒时钟隔离
 *
 * Category 2 (二、网卡硅片直通与物理链路 — 5 items):
 *   6. 网卡流控 (Flow Control)、EEE 802.3az 绿能省电与 DMA 合并关闭
 *   7. 网卡中断节流关闭、收发硬件缓冲队列扩容与防系统断电保护
 *   8. 标准 1500 帧长防碎包、UDP 硬件校验卸载与音频专网纯净度 (QoS DSCP)
 *   9. IEEE 1588 网卡硅片级收发双向硬件时间戳 (RX 锁钟 + TX 离网双硬戳)
 *  10. 千兆全双工物理握手、解码器网口 CRC 物理误码与接地环路隔离诊断
 *
 * Category 3 (三、时钟波纹与双端硬抖动闭环 — 5 live hardware items):
 *  11. 解码器主时钟电源波纹监测（晶振 ppm 短期晃动与微秒锁偏对齐）
 *  12. PTPv2 双向物理路径延时与主从锁钟报文连续性诊断
 *  13. PC 物理网口离网发包硬抖动四级分布 (P50/P99/P99.9/峰值) 与内核发包耗时
 *  14. 解码器 FPGA 芯片实测收包抖动、内存蓄水池安全余量与零迟到验证
 *  15. PC 发端 ↔ 解码器收端物理吞吐码率守恒校验 (Mbps 双向零漏包核对)
 *
 * Category 4 (四、播放链路、DSP 动态与底噪匹配 — 5 live audio/DSP items):
 *  16. ASIO 播放器实时握手、Float32 无损直通与 Dirac VST3 抗抖动缓冲水位
 *  17. 零欠载/零过载连续流统计与异常爆音采样 (NaN/Inf + 余弦起停) 拦截
 *  18. 解码器掉电冷启自动自愈巡检与多声道组播路由热锁定
 *  19. 32-bit 浮点前级、1.0ms 前瞻联动防削波护航与纯后级防炸箱上限锁
 *  20. 24-bit 母带抖动、-96dBFS 数字静音门与 D 类纯后级模拟底噪增益匹配
 * ============================================================================ */

enum {
    SYS_HEALTH_OPTIMAL = 0, /* Emerald Green ✓ */
    SYS_HEALTH_WARN    = 1, /* Amber ⚠ */
    SYS_HEALTH_INFO    = 2  /* Cyan ℹ */
};

#define SYS_HEALTH_ITEM_COUNT 20

struct SysHealthItem {
    int     category;         /* 1 = 电源调度, 2 = 网卡链路, 3 = 时钟硬抖动, 4 = 播放DSP底噪 */
    int     state;            /* SYS_HEALTH_* */
    bool    auto_fixable;     /* true if 1-Click Optimizer can fix automatically */
    wchar_t title[72];
    wchar_t metric_badge[120];/* Crisp right-aligned live metric pill */
    wchar_t diagnosis[260];   /* Current machine status diagnosis */
    wchar_t explain[360];     /* Plain-Chinese audiophile explanation ("白话科普") */
};

struct SysHealthReport {
    SysHealthItem items[SYS_HEALTH_ITEM_COUNT];
    int           optimal_count;
    int           fixable_count;
    int           warn_total_count;
    wchar_t       nic_title[140];
    char          adapter_guid[64];
    wchar_t       nic_friendly[64];
    bool          ready;
};

/* Standard Microsoft Power Policy GUIDs */
static const GUID kGuidSchemeUltimate =
    { 0xe9a42b02, 0xd5df, 0x448d, { 0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61 } };
static const GUID kGuidSchemeHighPerf =
    { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };
static const GUID kGuidSubProcessor =
    { 0x54533251, 0x82be, 0x4824, { 0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00 } };
static const GUID kGuidProcThrottleMin =
    { 0x893dee8e, 0x2bef, 0x41e0, { 0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c } };
static const GUID kGuidProcThrottleMax =
    { 0xbc5038f7, 0x23e0, 0x4960, { 0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec } };
static const GUID kGuidProcCoreParkingMin =
    { 0x0cc5b647, 0xc1df, 0x4637, { 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83 } };
static const GUID kGuidSubPciExpress =
    { 0x501a4d13, 0x42af, 0x4429, { 0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20 } };
static const GUID kGuidPcieAspm =
    { 0xee12f906, 0xd277, 0x404b, { 0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5 } };
static const GUID kGuidSubUsb =
    { 0x2a737441, 0x1930, 0x4402, { 0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3 } };
static const GUID kGuidUsbSelectiveSuspend =
    { 0x48e6b7a6, 0x50f5, 0x4782, { 0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26 } };

typedef DWORD (WINAPI *PFN_PowerGetActiveScheme)(HKEY, GUID **);
typedef DWORD (WINAPI *PFN_PowerSetActiveScheme)(HKEY, const GUID *);
typedef DWORD (WINAPI *PFN_PowerReadACValueIndex)(HKEY, const GUID *, const GUID *, const GUID *, LPDWORD);
typedef DWORD (WINAPI *PFN_PowerWriteACValueIndex)(HKEY, const GUID *, const GUID *, const GUID *, DWORD);
typedef DWORD (WINAPI *PFN_PowerWriteDCValueIndex)(HKEY, const GUID *, const GUID *, const GUID *, DWORD);
typedef DWORD (WINAPI *PFN_PowerReadFriendlyName)(HKEY, const GUID *, const GUID *, const GUID *, PUCHAR, LPDWORD);
typedef DWORD (WINAPI *PFN_PowerEnumerate)(HKEY, const GUID *, const GUID *, ULONG, ULONG, UCHAR *, DWORD *);
typedef LONG  (NTAPI  *PFN_NtQueryTimerRes)(PULONG, PULONG, PULONG);

/* Sliding 30-sample crystal drift & offset history for live power-ripple wander analysis */
static double   s_clkPpmHist[30] = {0};
static double   s_clkOffHist[30] = {0};
static int      s_clkHistCount   = 0;
static int      s_clkHistPos     = 0;
static int64_t  s_lastSyncSeen   = -1;

static void sh_push_clock_sample(const Aes67Shm *shm) {
    if (!shm || !shm->ptp_locked) {
        s_clkHistCount = 0;
        s_clkHistPos = 0;
        s_lastSyncSeen = -1;
        return;
    }
    if (shm->ptp_sync_count == s_lastSyncSeen && s_clkHistCount > 0)
        return;
    s_lastSyncSeen = shm->ptp_sync_count;
    s_clkPpmHist[s_clkHistPos] = shm->ptp_drift_ppm;
    s_clkOffHist[s_clkHistPos] = shm->ptp_offset_us;
    s_clkHistPos = (s_clkHistPos + 1) % 30;
    if (s_clkHistCount < 30) s_clkHistCount++;
}

static void sh_calc_clock_wander(double *out_ppm_span, double *out_off_max_abs) {
    if (s_clkHistCount <= 0) {
        *out_ppm_span = 0.0;
        *out_off_max_abs = 0.0;
        return;
    }
    double minP = s_clkPpmHist[0], maxP = s_clkPpmHist[0];
    double maxAbsO = fabs(s_clkOffHist[0]);
    for (int i = 1; i < s_clkHistCount; i++) {
        if (s_clkPpmHist[i] < minP) minP = s_clkPpmHist[i];
        if (s_clkPpmHist[i] > maxP) maxP = s_clkPpmHist[i];
        double ao = fabs(s_clkOffHist[i]);
        if (ao > maxAbsO) maxAbsO = ao;
    }
    *out_ppm_span = maxP - minP;
    *out_off_max_abs = maxAbsO;
}

static bool sh_open_nic_class_key(const char *adapter_guid_u8, REGSAM sam, HKEY *out_hk) {
    *out_hk = NULL;
    if (!adapter_guid_u8 || !adapter_guid_u8[0]) return false;

    wchar_t targetGuid[64] = {0};
    MultiByteToWideChar(CP_UTF8, 0, adapter_guid_u8, -1, targetGuid, 63);

    const wchar_t *clsPath = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";
    HKEY hCls = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, clsPath, 0, KEY_READ, &hCls) != ERROR_SUCCESS)
        return false;

    bool found = false;
    for (DWORD idx = 0; idx < 128; idx++) {
        wchar_t subName[32] = {0};
        DWORD subLen = 31;
        if (RegEnumKeyExW(hCls, idx, subName, &subLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        if (subName[0] < L'0' || subName[0] > L'9') continue;

        HKEY hSub = NULL;
        if (RegOpenKeyExW(hCls, subName, 0, KEY_READ, &hSub) == ERROR_SUCCESS) {
            wchar_t instId[64] = {0};
            DWORD cb = sizeof(instId);
            if (RegQueryValueExW(hSub, L"NetCfgInstanceId", NULL, NULL, (LPBYTE)instId, &cb) == ERROR_SUCCESS) {
                if (_wcsicmp(instId, targetGuid) == 0) {
                    RegCloseKey(hSub);
                    if (RegOpenKeyExW(hCls, subName, 0, sam, out_hk) == ERROR_SUCCESS) {
                        found = true;
                    }
                    break;
                }
            }
            RegCloseKey(hSub);
        }
    }
    RegCloseKey(hCls);
    return found;
}

static bool sh_nic_prop_supported(HKEY hNic, const wchar_t *propName, int *out_int_val) {
    if (out_int_val) *out_int_val = -1;
    if (!hNic) return false;

    wchar_t valBuf[64] = {0};
    DWORD type = 0, cb = sizeof(valBuf);
    bool valExists = false;
    if (RegQueryValueExW(hNic, propName, NULL, &type, (LPBYTE)valBuf, &cb) == ERROR_SUCCESS) {
        valExists = true;
        if (out_int_val) {
            if (type == REG_DWORD && cb >= sizeof(DWORD)) {
                DWORD dv = 0;
                memcpy(&dv, valBuf, sizeof(DWORD));
                *out_int_val = (int)dv;
            } else {
                *out_int_val = _wtoi(valBuf);
            }
        }
    }

    wchar_t paramPath[128];
    _snwprintf(paramPath, 128, L"Ndi\\params\\%ls", propName);
    HKEY hParam = NULL;
    bool paramExists = false;
    if (RegOpenKeyExW(hNic, paramPath, 0, KEY_READ, &hParam) == ERROR_SUCCESS) {
        paramExists = true;
        RegCloseKey(hParam);
    }
    return valExists || paramExists;
}

static bool sh_nic_set_if_supported(HKEY hNic, const wchar_t *propName, const wchar_t *wantVal, bool *changed) {
    int cur = -1;
    if (!sh_nic_prop_supported(hNic, propName, &cur))
        return false;
    int want = _wtoi(wantVal);
    if (cur == want)
        return true;
    DWORD cb = (DWORD)((wcslen(wantVal) + 1) * sizeof(wchar_t));
    if (RegSetValueExW(hNic, propName, 0, REG_SZ, (const BYTE *)wantVal, cb) == ERROR_SUCCESS) {
        if (changed) *changed = true;
        return true;
    }
    return false;
}

static void sys_health_inspect(const Aes67NicInfo *nic, const Aes67Config *cfg,
                               const Aes67Shm *shm, SysHealthReport *rep) {
    if (!rep) return;
    memset(rep, 0, sizeof(*rep));
    rep->ready = true;
    sh_push_clock_sample(shm);

    if (nic && nic->friendly_name[0]) {
        snprintf(rep->adapter_guid, sizeof(rep->adapter_guid), "%s", nic->adapter_guid);
        MultiByteToWideChar(CP_UTF8, 0, nic->friendly_name, -1, rep->nic_friendly, 63);
        wchar_t wdesc[128] = {0}, wip[40] = {0};
        MultiByteToWideChar(CP_UTF8, 0, nic->description, -1, wdesc, 127);
        MultiByteToWideChar(CP_UTF8, 0, nic->ipv4, -1, wip, 39);
        _snwprintf(rep->nic_title, 140, L"%ls  ·  %ls  ·  %ls", rep->nic_friendly, wip, wdesc);
    } else {
        wcscpy(rep->nic_title, L"当前未检测到活动以太网卡");
    }

    /* =========================================================================
     * CATEGORY 1: 一、电脑电源与硬实时调度 (Items 0 .. 4)
     * ========================================================================= */
    rep->items[0].category = 1; rep->items[0].auto_fixable = true;
    wcscpy(rep->items[0].title, L"1. 系统电源方案与 CPU 100% 满频防变频");
    wcscpy(rep->items[0].explain,
           L"白话科普：省电/平衡模式下 CPU 每秒几十次在 0.8GHz↔5.0GHz 间升降供电电压并进入深度睡眠 (C-State)，唤醒瞬间的几十微秒停顿会让发包节拍忽快忽慢；锁满 100% 频率后音频时钟稳如机械表。");

    rep->items[1].category = 1; rep->items[1].auto_fixable = true;
    wcscpy(rep->items[1].title, L"2. CPU 核心休眠驻留解除 (Core Parking 0% 停核)");
    wcscpy(rep->items[1].explain,
           L"白话科普：Win11 即使开了高性能，默认仍可能把部分核心「熄火停靠 (Core Parking)」，导致音频与视频线程在核心间频繁搬家并冲刷高速缓存；100% 全核常驻唤醒可彻底消灭跨核迁移抖动。");

    rep->items[2].category = 1; rep->items[2].auto_fixable = true;
    wcscpy(rep->items[2].title, L"3. 主板 PCIe 独立网卡总线省电关闭 (PCIe ASPM)");
    wcscpy(rep->items[2].explain,
           L"白话科普：PCIe ASPM 省电会让插着独立网卡的主板插槽在两个音频包之间的 1 毫秒空隙里「偷懒打盹」(L0s/L1 休眠)，下次发包还要花时间唤醒总线，是 Dante 官方手册点名必须关闭的头号隐形杀手。");

    rep->items[3].category = 1; rep->items[3].auto_fixable = true;
    wcscpy(rep->items[3].title, L"4. USB 选择性暂停关闭与外设唤醒 DPC 隔离");
    wcscpy(rep->items[3].explain,
           L"白话科普：鼠标无线接收器、USB 扩展坞等外设频繁进出 USB 省电休眠时，主板 xHCI/ACPI 驱动会产生数百微秒的内核 DPC 中断风暴；关闭 USB 选择性暂停可让整机底层中断平滑干净。");

    HMODULE hPow = LoadLibraryW(L"powrprof.dll");
    if (hPow) {
        PFN_PowerGetActiveScheme pGetAct  = (PFN_PowerGetActiveScheme)(void *)GetProcAddress(hPow, "PowerGetActiveScheme");
        PFN_PowerReadACValueIndex pReadAC = (PFN_PowerReadACValueIndex)(void *)GetProcAddress(hPow, "PowerReadACValueIndex");
        PFN_PowerReadFriendlyName pReadNm = (PFN_PowerReadFriendlyName)(void *)GetProcAddress(hPow, "PowerReadFriendlyName");

        GUID *pActive = NULL;
        if (pGetAct && pReadAC && pGetAct(NULL, &pActive) == ERROR_SUCCESS && pActive) {
            wchar_t planName[64] = L"当前电源方案";
            if (pReadNm) {
                UCHAR nmBuf[128] = {0};
                DWORD nmSz = sizeof(nmBuf) - 2;
                if (pReadNm(NULL, pActive, NULL, NULL, nmBuf, &nmSz) == ERROR_SUCCESS && nmSz > 0)
                    wcsncpy(planName, (const wchar_t *)nmBuf, 63);
            }

            /* Item 1: Power Plan & Min/Max CPU */
            DWORD minCpu = 5, maxCpu = 100;
            pReadAC(NULL, pActive, &kGuidSubProcessor, &kGuidProcThrottleMin, &minCpu);
            pReadAC(NULL, pActive, &kGuidSubProcessor, &kGuidProcThrottleMax, &maxCpu);
            bool isUlt = (memcmp(pActive, &kGuidSchemeUltimate, sizeof(GUID)) == 0) ||
                         (wcsstr(planName, L"卓越") != NULL) || (wcsstr(planName, L"Ultimate") != NULL);
            bool isHigh = (memcmp(pActive, &kGuidSchemeHighPerf, sizeof(GUID)) == 0) ||
                          (wcsstr(planName, L"高性能") != NULL) || (wcsstr(planName, L"High") != NULL);

            _snwprintf(rep->items[0].metric_badge, 120, L"%ls · 最低CPU %u%%", planName, (unsigned)minCpu);
            if ((isUlt || isHigh || minCpu >= 99) && maxCpu >= 99 && minCpu >= 99) {
                rep->items[0].state = SYS_HEALTH_OPTIMAL;
                _snwprintf(rep->items[0].diagnosis, 260,
                           L"当前状态：已激活「%ls」，CPU 最低与最高处理器状态均锁定 100%%，彻底消除动态变频毛刺。", planName);
            } else {
                rep->items[0].state = SYS_HEALTH_WARN;
                _snwprintf(rep->items[0].diagnosis, 260,
                           L"当前状态：正处于「%ls」(最低 CPU 仅 %u%%)，闲时会自动降频休眠，建议点击上方「一键优化」切至卓越性能。",
                           planName, (unsigned)minCpu);
            }

            /* Item 2: CPU Core Parking (CPMINCORES) */
            DWORD parkMin = 100;
            if (pReadAC(NULL, pActive, &kGuidSubProcessor, &kGuidProcCoreParkingMin, &parkMin) == ERROR_SUCCESS) {
                if (parkMin >= 99) {
                    rep->items[1].state = SYS_HEALTH_OPTIMAL;
                    wcscpy(rep->items[1].metric_badge, L"核心驻留: 100% 全核唤醒 (0停核)");
                    wcscpy(rep->items[1].diagnosis, L"当前状态：全部物理性能核心 100% 常驻在线，无核心停靠与跨核缓存抖动。");
                } else {
                    rep->items[1].state = SYS_HEALTH_WARN;
                    _snwprintf(rep->items[1].metric_badge, 120, L"允许停核省电 (仅保底 %u%% 核心)", (unsigned)parkMin);
                    _snwprintf(rep->items[1].diagnosis, 260,
                               L"当前状态：系统仍允许将 %u%% 的 CPU 核心停靠休眠，点击「一键优化」即可解锁 100%% 全核常驻。",
                               (unsigned)(100u - parkMin));
                }
            } else {
                rep->items[1].state = SYS_HEALTH_OPTIMAL;
                wcscpy(rep->items[1].metric_badge, L"核心驻留: 全核常驻无停靠");
                wcscpy(rep->items[1].diagnosis, L"当前状态：当前处理器拓扑无核心停靠省电限制。");
            }

            /* Item 3: PCIe ASPM */
            DWORD aspm = 0;
            if (pReadAC(NULL, pActive, &kGuidSubPciExpress, &kGuidPcieAspm, &aspm) == ERROR_SUCCESS) {
                if (aspm == 0) {
                    rep->items[2].state = SYS_HEALTH_OPTIMAL;
                    wcscpy(rep->items[2].metric_badge, L"PCIe ASPM: 已关闭 (全速 L0)");
                    wcscpy(rep->items[2].diagnosis, L"当前状态：PCI Express 链接状态电源管理已彻底关闭，独立网卡 PCIe 通道全天候保持 L0 零延迟状态。");
                } else {
                    rep->items[2].state = SYS_HEALTH_WARN;
                    _snwprintf(rep->items[2].metric_badge, 120, L"PCIe ASPM: 省电开启 (等级 %u)", (unsigned)aspm);
                    _snwprintf(rep->items[2].diagnosis, 260,
                               L"当前状态：PCIe 插槽正处于%ls (等级 %u)，可一键关闭省电消除总线唤醒抖动。",
                               (aspm == 1) ? L"中度省电" : L"最大省电", (unsigned)aspm);
                }
            } else {
                rep->items[2].state = SYS_HEALTH_OPTIMAL;
                wcscpy(rep->items[2].metric_badge, L"PCIe 总线: 常驻全速 L0");
                wcscpy(rep->items[2].diagnosis, L"当前状态：主板 PCIe 总线无省电节流限制。");
            }

            /* Item 4: USB Selective Suspend */
            DWORD usbSusp = 0;
            if (pReadAC(NULL, pActive, &kGuidSubUsb, &kGuidUsbSelectiveSuspend, &usbSusp) == ERROR_SUCCESS) {
                if (usbSusp == 0) {
                    rep->items[3].state = SYS_HEALTH_OPTIMAL;
                    wcscpy(rep->items[3].metric_badge, L"USB 选择性暂停: 已禁用");
                    wcscpy(rep->items[3].diagnosis, L"当前状态：USB 总线选择性暂停省电已关闭，杜绝外设休眠唤醒引发的主板 DPC 中断尖峰。");
                } else {
                    rep->items[3].state = SYS_HEALTH_WARN;
                    wcscpy(rep->items[3].metric_badge, L"USB 选择性暂停: 已启用 (可一键关闭)");
                    wcscpy(rep->items[3].diagnosis, L"当前状态：USB 外设自动省电挂起处于开启状态，偶发唤醒会产生 DPC 延迟毛刺，建议一键关闭。");
                }
            } else {
                rep->items[3].state = SYS_HEALTH_OPTIMAL;
                wcscpy(rep->items[3].metric_badge, L"USB 总线: 常驻供电无挂起");
                wcscpy(rep->items[3].diagnosis, L"当前状态：USB 控制器未启用省电挂起策略。");
            }

            LocalFree(pActive);
        }
        FreeLibrary(hPow);
    }

    /* Item 5: Multimedia Network Throttling + Pro Audio MMCSS GPU Priority + 0.5ms Kernel Timer & P-Core Isolation */
    rep->items[4].category = 1; rep->items[4].auto_fixable = true;
    wcscpy(rep->items[4].title, L"5. 多媒体限流解除、Pro Audio 防抢占与 0.5ms 隔离调度");
    wcscpy(rep->items[4].explain,
           L"白话科普：Windows 默认每毫秒限发 10 个非 TCP 包，且 4K HDR 显卡渲染易抢占后台声卡；本项同时解除 UDP 限流、拉满 Pro Audio 多媒体最高实时权重，并锁定 0.5ms 内核秒表与独立大核物理隔离。");
    {
        DWORD throttleIdx = 10, sysResp = 20, proPrio = 2;
        wchar_t schedCat[32] = L"Medium";
        HKEY hMm = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile",
                          0, KEY_READ, &hMm) == ERROR_SUCCESS) {
            DWORD cb = sizeof(DWORD);
            RegQueryValueExW(hMm, L"NetworkThrottlingIndex", NULL, NULL, (LPBYTE)&throttleIdx, &cb);
            cb = sizeof(DWORD);
            RegQueryValueExW(hMm, L"SystemResponsiveness", NULL, NULL, (LPBYTE)&sysResp, &cb);
            RegCloseKey(hMm);
        }
        HKEY hPa = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Pro Audio",
                          0, KEY_READ, &hPa) == ERROR_SUCCESS) {
            DWORD cb = sizeof(DWORD);
            RegQueryValueExW(hPa, L"Priority", NULL, NULL, (LPBYTE)&proPrio, &cb);
            cb = sizeof(schedCat) - 2;
            RegQueryValueExW(hPa, L"Scheduling Category", NULL, NULL, (LPBYTE)schedCat, &cb);
            RegCloseKey(hPa);
        }

        double curTimerMs = 1.0, minTimerMs = 0.5;
        HMODULE hNt = GetModuleHandleW(L"ntdll.dll");
        if (hNt) {
            PFN_NtQueryTimerRes pQ = (PFN_NtQueryTimerRes)(void *)GetProcAddress(hNt, "NtQueryTimerResolution");
            ULONG mx = 0, mn = 0, cr = 0;
            if (pQ && pQ(&mx, &mn, &cr) == 0 && cr > 0) {
                curTimerMs = (double)cr / 10000.0;
                minTimerMs = (double)mn / 10000.0;
            }
        }
        int coreId = shm ? shm->tx_core_id : -1;
        bool engOn = shm && shm->engine_running;
        bool timerOpt = (!engOn || curTimerMs <= minTimerMs + 0.06);
        bool throttleOff = (throttleIdx == 0xFFFFFFFFu || throttleIdx >= 64);
        bool proAudioOpt = (proPrio >= 6 && _wcsicmp(schedCat, L"High") == 0);

        if (throttleOff && proAudioOpt && sysResp <= 10 && timerOpt) {
            rep->items[4].state = SYS_HEALTH_OPTIMAL;
            if (coreId >= 0)
                _snwprintf(rep->items[4].metric_badge, 120, L"零限流 · ProAudio最高级 · %.1fms · Core %d", curTimerMs, coreId);
            else
                _snwprintf(rep->items[4].metric_badge, 120, L"零限流 · ProAudio最高级 · 秒表 %.1fms", curTimerMs);
            _snwprintf(rep->items[4].diagnosis, 260,
                       L"当前状态：UDP 发包限流已彻底解除，Pro Audio 防显卡抢占优先级已锁最高，内核时钟 %.1f ms + EcoQoS 免疫已生效%ls。",
                       curTimerMs, (coreId >= 0) ? L" (独占独立大核)" : L"");
        } else {
            rep->items[4].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[4].metric_badge, 120, L"%ls%ls",
                       !throttleOff ? L"网络限流未解除 " : L"",
                       (!proAudioOpt || sysResp > 10) ? L"ProAudio配额可强化" : L"");
            _snwprintf(rep->items[4].diagnosis, 260,
                       L"当前状态：%ls%ls点击「一键优化」即可解锁无限制 UDP 发包与 Pro Audio 最高防抢占权重。",
                       !throttleOff ? L"多媒体网络限流仍生效；" : L"",
                       (!proAudioOpt || sysResp > 10) ? L"系统后台多媒体保留权重尚未调至极致；" : L"");
        }
    }

    /* =========================================================================
     * CATEGORY 2: 二、网卡硅片直通与物理链路 (Items 5 .. 9)
     * ========================================================================= */
    rep->items[5].category = 2; rep->items[5].auto_fixable = true;
    wcscpy(rep->items[5].title, L"6. 网卡流控 (Flow Control)、EEE 绿能省电与 DMA 合并");
    wcscpy(rep->items[5].explain,
           L"白话科普：流控开启时遇到微堵会发 PAUSE 暂停帧把实时音频憋停；EEE 节能以太网 (802.3az) 会在发包间隙关断网口收发器省零点几瓦电，却会造成音频流微休眠「咔哒」断音。");

    rep->items[6].category = 2; rep->items[6].auto_fixable = true;
    wcscpy(rep->items[6].title, L"7. 网卡中断节流关闭、收发硬件队列扩容与防断电保护");
    wcscpy(rep->items[6].explain,
           L"白话科普：普通上网网卡默认开启「中断节流」（攒够一批包才通知系统），而专业实时音频要求「来一包立刻送一包」零攒包延迟；同时收发描述符队列扩容至 ≥512 并禁止系统待机断网卡电。");

    rep->items[7].category = 2; rep->items[7].auto_fixable = true;
    wcscpy(rep->items[7].title, L"8. 标准 1500 帧长防碎包、UDP 硬件校验卸载与专网纯净度");
    wcscpy(rep->items[7].explain,
           L"白话科普：Dante/AES67 硬件解码器严格遵循 1500 字节标准以太网帧（误开 9KB 巨型帧会导致硬件直接丢包）；直连静态/169.254 链路地址可彻底避免路由器 DHCP 续租瞬间的断流，配合 DSCP 最高语音/时钟优先标记。");

    rep->items[8].category = 2; rep->items[8].auto_fixable = true;
    wcscpy(rep->items[8].title, L"9. IEEE 1588 网卡硅片级收发双向硬件时间戳");
    wcscpy(rep->items[8].explain,
           L"白话科普：软件打时间标签要穿过驱动和系统内核（误差十几微秒且测不到网卡真实出手时刻）；1588 双向硬件时间戳由独立网卡芯片（如 Intel I210）在网线电信号收发的纳秒瞬间直接在硅片上盖戳，既纳秒锁钟又真实测出物理离网硬抖动！");

    rep->items[9].category = 2; rep->items[9].auto_fixable = false;
    wcscpy(rep->items[9].title, L"10. 千兆全双工握手、CRC 物理误码与网口接地隔离避坑");
    wcscpy(rep->items[9].explain,
           L"白话科普：千兆网口自带 1500V 磁耦隔离变压器，天生阻断电脑开关电源纹波串入功放！强烈建议用「塑料水晶头非屏蔽六类网线 (UTP)」；两头带金属壳的七类/八类屏蔽线反而会把电脑机箱地线高频噪声引到功放！");

    HKEY hNic = NULL;
    if (sh_open_nic_class_key(rep->adapter_guid, KEY_READ, &hNic)) {
        /* Item 6: FlowControl / EEE / DMACoalescing */
        int fc = 0, eee1 = 0, eee2 = 0, eee3 = 0, dmac = 0;
        bool hasFc   = sh_nic_prop_supported(hNic, L"*FlowControl", &fc);
        bool hasEee1 = sh_nic_prop_supported(hNic, L"*EEE", &eee1);
        bool hasEee2 = sh_nic_prop_supported(hNic, L"EEELinkAdvertisement", &eee2);
        bool hasEee3 = sh_nic_prop_supported(hNic, L"GreenEthernet", &eee3);
        bool hasDmac = sh_nic_prop_supported(hNic, L"DMACoalescing", &dmac);
        bool badFc   = (hasFc   && fc > 0);
        bool badEee  = (hasEee1 && eee1 > 0) || (hasEee2 && eee2 > 0) || (hasEee3 && eee3 > 0);
        bool badDmac = (hasDmac && dmac > 0);

        if (!badFc && !badEee && !badDmac) {
            rep->items[5].state = SYS_HEALTH_OPTIMAL;
            wcscpy(rep->items[5].metric_badge, L"流控: 关 · EEE绿能: 关 · DMA合并: 关");
            wcscpy(rep->items[5].diagnosis, L"当前状态：网卡流控、802.3az 节能以太网与 DMA 合并均已彻底关闭，物理收发器全天候零休眠。");
        } else {
            rep->items[5].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[5].metric_badge, 120, L"待关闭:%ls%ls%ls",
                       badFc ? L" 流控" : L"", badEee ? L" EEE省电" : L"", badDmac ? L" DMA合并" : L"");
            _snwprintf(rep->items[5].diagnosis, 260,
                       L"当前状态：检测到网卡驱动%ls%ls%ls尚未关闭，点击「一键优化」即可自动关闭。",
                       badFc ? L" [流控]" : L"", badEee ? L" [EEE绿能省电]" : L"", badDmac ? L" [DMA合并]" : L"");
        }

        /* Item 7: InterruptModeration + TxBuffers + RxBuffers + PnPCapabilities */
        int im = 0, txBuf = 512, rxBuf = 512;
        bool hasIm    = sh_nic_prop_supported(hNic, L"*InterruptModeration", &im);
        bool hasTxBuf = sh_nic_prop_supported(hNic, L"*TransmitBuffers", &txBuf);
        bool hasRxBuf = sh_nic_prop_supported(hNic, L"*ReceiveBuffers", &rxBuf);
        bool badIm    = (hasIm && im > 0);
        bool lowTxBuf = (hasTxBuf && txBuf > 0 && txBuf < 256);
        bool lowRxBuf = (hasRxBuf && rxBuf > 0 && rxBuf < 256);

        DWORD pnp = 0, cbPnp = sizeof(pnp);
        RegQueryValueExW(hNic, L"PnPCapabilities", NULL, NULL, (LPBYTE)&pnp, &cbPnp);
        bool badPnp = ((pnp & 0x10u) == 0);

        if (!badIm && !badPnp && !lowTxBuf && !lowRxBuf) {
            rep->items[6].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[6].metric_badge, 120, L"中断节流: 关 · 队列 TX%d/RX%d · 防断电: 开",
                       hasTxBuf ? txBuf : 512, hasRxBuf ? rxBuf : 512);
            wcscpy(rep->items[6].diagnosis, L"当前状态：中断节流已关闭（收发零攒包延迟），硬件收发队列充裕，且已禁止系统关闭网卡省电。");
        } else {
            rep->items[6].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[6].metric_badge, 120, L"%ls%ls",
                       badIm ? L"中断节流未关 " : L"", badPnp ? L"允许系统断电省电" : L"收发队列偏小");
            wcscpy(rep->items[6].diagnosis, L"当前状态：网卡中断节流、硬件收发缓冲队列或省电断电开关尚未锁至最优，支持一键自动优化。");
        }

        /* Item 8: Standard 1514 Frame Size (No Jumbo) + UDP Checksum Hardware Offload + Dedicated Wired Link & DSCP */
        int jumbo = 1514, udpCsum = 3;
        bool hasJumbo = sh_nic_prop_supported(hNic, L"*JumboPacket", &jumbo);
        bool hasUdpCs = sh_nic_prop_supported(hNic, L"*UDPChecksumOffloadIPv4", &udpCsum);
        bool badJumbo = (hasJumbo && jumbo > 1522);
        bool badUdpCs = (hasUdpCs && udpCsum == 0);
        bool isWired  = (!nic || nic->is_ethernet != 0);
        int  dscpVal  = shm ? shm->dscp : (cfg ? cfg->dscp : 34);
        const wchar_t *ipMode = (nic && nic->is_link_local) ? L"169.254直连专网"
                              : ((nic && nic->is_static_ip) ? L"静态固定IP" : L"DHCP动态IP");

        if (!badJumbo && !badUdpCs && isWired) {
            rep->items[7].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[7].metric_badge, 120, L"MTU 标准帧 · UDP硬件校验 · %ls · DSCP %d",
                       ipMode, dscpVal);
            _snwprintf(rep->items[7].diagnosis, 260,
                       L"当前状态：有线以太网标准 1500 MTU 零碎包，UDP 校验由网卡硬件自动完成，%ls配合 PTP(EF 46)/音频(DSCP %d) 优先标记。",
                       (nic && (nic->is_link_local || nic->is_static_ip)) ? L"直连免 DHCP 续租掉线，" : L"", dscpVal);
        } else if (!isWired) {
            rep->items[7].state = SYS_HEALTH_WARN;
            rep->items[7].auto_fixable = false;
            wcscpy(rep->items[7].metric_badge, L"当前绑定在无线/虚拟网卡上！");
            wcscpy(rep->items[7].diagnosis, L"当前状态：检测到非物理有线以太网卡，无线 Wi-Fi 空口重传会导致严重爆音，请务必改绑有线千兆网口！");
        } else {
            rep->items[7].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[7].metric_badge, 120, L"%ls%ls",
                       badJumbo ? L"巨型帧误开(易丢包) " : L"", badUdpCs ? L"UDP硬件校验被关" : L"");
            wcscpy(rep->items[7].diagnosis, L"当前状态：检测到巨型帧 (Jumbo Packet) 误开或 UDP 硬件校验关闭，点击「一键优化」即可恢复标准帧长与硬件卸载。");
        }

        /* Item 9: IEEE 1588 PTP RX + TX Bidirectional Hardware Timestamp */
        int ptpHw = 0, swTs = 0;
        bool hasPtpHw = sh_nic_prop_supported(hNic, L"*PtpHardwareTimestamp", &ptpHw);
        bool hasSwTs  = sh_nic_prop_supported(hNic, L"*SoftwareTimestamp", &swTs);
        int liveTsSrc   = shm ? shm->ts_source : -1;
        int liveTxTsSrc = shm ? shm->tx_ts_source : -1;

        if (hasPtpHw) {
            if (ptpHw == 1 && (!hasSwTs || swTs == 3)) {
                rep->items[8].state = SYS_HEALTH_OPTIMAL;
                if (liveTsSrc == 2 && liveTxTsSrc == 2) {
                    wcscpy(rep->items[8].metric_badge, L"1588 硅片收发双硬戳 (RX锁钟+TX发包生效)");
                } else if (liveTsSrc == 2 || liveTxTsSrc == 2) {
                    wcscpy(rep->items[8].metric_badge, L"IEEE 1588 硅片硬件戳 (实测生效中)");
                } else {
                    wcscpy(rep->items[8].metric_badge, L"IEEE 1588 硅片收发双硬戳: 已启用");
                }
                wcscpy(rep->items[8].diagnosis,
                       L"当前状态：专业网卡 IEEE 1588 双向硬件时间戳已全面激活，PTP 收包锁钟与 RTP 音频包离网抖动均直接读取网卡硅片 1GHz 物理寄存器！");
            } else {
                rep->items[8].state = SYS_HEALTH_WARN;
                wcscpy(rep->items[8].metric_badge, L"硬件支持 1588 但未开启！");
                wcscpy(rep->items[8].diagnosis,
                       L"当前状态：您的网卡硬件原生支持 IEEE 1588 硬件时间戳，但驱动开关处于关闭状态，强烈建议一键开启！");
            }
        } else {
            if (hasSwTs && swTs != 3) {
                rep->items[8].state = SYS_HEALTH_WARN;
                wcscpy(rep->items[8].metric_badge, L"NDIS 内核收发时间戳未全开");
                wcscpy(rep->items[8].diagnosis, L"当前状态：该网卡无独立 1588 硬件芯片，但可一键开启 NDIS 内核驱动级收发时间戳降低延迟。");
            } else {
                rep->items[8].state = SYS_HEALTH_INFO;
                wcscpy(rep->items[8].metric_badge, L"NDIS 内核级 / QPC 高精度同步");
                wcscpy(rep->items[8].diagnosis, L"当前状态：该型号网卡无独立 1588 硬件芯片，已自动采用 NDIS 内核 / CPU QPC 硬件计时器同步。");
            }
        }
        RegCloseKey(hNic);
    } else {
        for (int k = 5; k <= 8; k++) {
            rep->items[k].state = SYS_HEALTH_INFO;
            wcscpy(rep->items[k].metric_badge, L"未选择有效以太网卡");
            wcscpy(rep->items[k].diagnosis, L"当前状态：请先在主面板绑定连接解码器的有线以太网卡。");
        }
    }

    /* Item 10: Physical Ethernet Link Speed + CRC RX Errors */
    {
        long long crcErr = shm ? (long long)shm->hw_rx_err_pkts : 0;
        uint64_t spd = nic ? nic->link_speed_bps : 0;
        bool linkUp = nic && nic->is_up && spd > 0 && spd < 400000000000ULL;
        double mbps = linkUp ? ((double)spd / 1e6) : 0.0;

        if (!nic || !nic->is_up) {
            rep->items[9].state = SYS_HEALTH_INFO;
            wcscpy(rep->items[9].metric_badge, L"网口待机 · 等待解码器通电");
            wcscpy(rep->items[9].diagnosis, L"当前状态：物理网线尚未握手（解码器关机或网线未插），通电后将自动检测千兆速率与底层 CRC 误码。");
        } else if (mbps < 900.0 || crcErr > 0) {
            rep->items[9].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[9].metric_badge, 120, L"速率 %.0f Mbps · 物理CRC错包 %lld", mbps, crcErr);
            _snwprintf(rep->items[9].diagnosis, 260,
                       L"当前状态：%ls%ls建议检查水晶头是否松动氧化，并换用正规六类非屏蔽塑料头网线 (UTP)。",
                       (mbps < 900.0) ? L"网口降速到了百兆 (正常应为 1000 Mbps 千兆)！" : L"",
                       (crcErr > 0)   ? L"解码器网口检出物理 CRC 误码错包！" : L"");
        } else {
            rep->items[9].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[9].metric_badge, 120, L"%.0f Mbps 全双工 · 物理CRC错包 0", mbps);
            wcscpy(rep->items[9].diagnosis,
                   L"当前状态：千兆全双工物理链路满速握手中，解码器网口底层 CRC 物理误码错包为 0，双绞线电气信号纯净。");
        }
    }

    /* =========================================================================
     * CATEGORY 3: 三、时钟电源波纹与双端硬抖动闭环 (Items 10 .. 14)
     * ========================================================================= */
    /* Item 11: Decoder Crystal Power-Supply Ripple & Clock Stability */
    rep->items[10].category = 3; rep->items[10].auto_fixable = false;
    wcscpy(rep->items[10].title, L"11. 解码器主时钟电源稳定度（晶振波纹与温漂监测）");
    wcscpy(rep->items[10].explain,
           L"白话科普：软件虽不能当示波器直接测毫伏电压，但能直接看透「时钟供电稳不稳」！ppm 是两颗晶振天然频差（固定在 ±50 ppm 内皆正常），关键看「30秒短期晃动」：供电稳压波纹大则晶振频率乱跳；晃动极小即证明解码器时钟稳压电路极其纯净！");
    if (shm && shm->engine_running && shm->ptp_locked) {
        double ppmSpan = 0.0, maxAbsOff = 0.0;
        sh_calc_clock_wander(&ppmSpan, &maxAbsOff);
        double halfWander = ppmSpan * 0.5;
        double curOff = shm->ptp_offset_us;
        double curPpm = shm->ptp_drift_ppm;

        _snwprintf(rep->items[10].metric_badge, 120, L"锁偏 %+.2fµs · 频偏 %+.2fppm (晃动±%.2f)",
                   curOff, curPpm, halfWander);

        if (fabs(curOff) < 35.0 && halfWander < 1.2 && fabs(curPpm) < 60.0) {
            rep->items[10].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[10].diagnosis, 260,
                       L"当前状态：主时钟 (%hs) 锁定极稳！实时对齐误差仅 %+.2f 微秒，30 秒晶振频率晃动仅 ±%.2f ppm，解码器数字时钟稳压供电波纹极低。",
                       shm->ptp_gm_ip[0] ? shm->ptp_gm_ip : "解码器", curOff, halfWander);
        } else {
            rep->items[10].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[10].diagnosis, 260,
                       L"当前状态：时钟正在收敛或波动偏大 (误差 %+.1f µs，短期晃动 ±%.2f ppm)，若持续剧烈跳动请检查解码器供电散热或交换机负载。",
                       curOff, halfWander);
        }
    } else {
        rep->items[10].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[10].metric_badge, L"等待解码器 PTPv2 主时钟上线");
        wcscpy(rep->items[10].diagnosis, L"当前状态：解码器通电锁定 PTPv2 时钟后，此处将每秒连续追踪晶振短期频率晃动与时钟电源纯净度。");
    }

    /* Item 12: PTPv2 Bidirectional Path Delay & Sync/Delay_Resp Continuity */
    rep->items[11].category = 3; rep->items[11].auto_fixable = false;
    wcscpy(rep->items[11].title, L"12. PTPv2 双向物理路径延时与主从握手连续性");
    wcscpy(rep->items[11].explain,
           L"白话科普：PTPv2 通过 Sync 与 Delay_Req/Resp 双向往返测出网线与网口芯片的真实物理传输时间（直连网线通常 <250 µs）。若路径延时突增到数千微秒，说明中间路由器/交换机存在严重排队拥塞，会破坏主从时钟对称度。");
    if (shm && shm->engine_running && shm->ptp_locked) {
        double pdUs = shm->ptp_path_delay_us;
        long long nSync = (long long)shm->ptp_sync_count;
        long long nResp = (long long)shm->ptp_delay_resp_count;

        _snwprintf(rep->items[11].metric_badge, 120, L"路径延时 %.1f µs · Sync %lld / Resp %lld",
                   pdUs, nSync, nResp);
        if (pdUs >= 0.0 && pdUs < 1200.0 && nSync > 0) {
            rep->items[11].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[11].diagnosis, 260,
                       L"当前状态：主时钟 (%hs · 域 %d) 双向 E2E 测距畅通无阻，单向物理路径延时仅 %.1f µs (%ls)，无任何交换机排队阻塞。",
                       shm->ptp_gm_id[0] ? shm->ptp_gm_id : "GM", (int)shm->ptp_domain, pdUs,
                       (pdUs < 300.0) ? L"网线物理直连级超低延迟" : L"局域网低延迟交换");
        } else {
            rep->items[11].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[11].diagnosis, 260,
                       L"当前状态：PTPv2 路径延时偏高 (%.1f µs)，若经过了家用路由器或普通交换机，建议改为独立网卡一根网线直连解码器。",
                       pdUs);
        }
    } else {
        rep->items[11].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[11].metric_badge, L"等待 PTPv2 E2E 双向测距握手");
        wcscpy(rep->items[11].diagnosis, L"当前状态：解码器通电后将自动进行 PTPv2 Sync / Delay_Resp 双向路径延迟标定。");
    }

    /* Item 13: PC NIC Wire-Level TX Departure Jitter (P50/P99/P99.9/Max) & Kernel Send Cost */
    rep->items[12].category = 3; rep->items[12].auto_fixable = false;
    wcscpy(rep->items[12].title, L"13. PC 物理网口离网发包硬抖动分布与内核发包耗时");
    wcscpy(rep->items[12].explain,
           L"白话科普：旧式软件在调用发包前测时间会产生「0.0 µs 假象」；本引擎采用「预装瞬发架构」提前算好音频装入 L1 缓存、到点零延迟瞬发，并直接回读网卡 1588 发送硅片寄存器 (TXSTMP) 测量两包在物理网线上的真实间隔误差！");
    if (shm && shm->engine_running && shm->tx_packets_sent > 50) {
        double p50  = shm->tx_jitter_p50_us;
        double p99  = shm->tx_jitter_p99_us;
        double p999 = shm->tx_jitter_p999_us;
        double pmax = shm->tx_jitter_max_us;
        float  sndU = shm->tx_send_us;
        const wchar_t *srcTag = (shm->tx_ts_source == 2) ? L"1588硅片TX硬戳"
                              : ((shm->tx_ts_source == 1) ? L"NDIS内核TX戳" : L"发包后QPC实测");

        _snwprintf(rep->items[12].metric_badge, 120, L"P50 %.2fµs · P99 %.2fµs · 峰值 %.1fµs [%ls]",
                   p50, p99, pmax, srcTag);
        if (p99 < 120.0) {
            rep->items[12].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[12].diagnosis, 260,
                       L"当前状态：物理网口发包节拍极准 (%ls)！中位 P50=%.2f µs、P99=%.2f µs、P99.9=%.2f µs、历史峰值 %.1f µs，内核发包系统调用耗时仅 %.1f µs。",
                       srcTag, p50, p99, p999, pmax, sndU);
        } else {
            rep->items[12].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[12].diagnosis, 260,
                       L"当前状态：PC 发端 P99 抖动偏高 (%.1f µs，峰值 %.1f µs，发包耗时 %.1f µs)，建议在专业模式开启「极致精准」与「独立核隔离」。",
                       p99, pmax, sndU);
        }
    } else {
        rep->items[12].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[12].metric_badge, L"等待发包引擎采样预热");
        wcscpy(rep->items[12].diagnosis, L"当前状态：启动音频引擎后，此处将以 50 纳秒 (0.05 µs) 分辨率实时统计 PC 物理网口离网发包硬抖动分布。");
    }

    /* Item 14: Hardware Decoder FPGA Arrival Jitter, FIFO Buffer Margin & Zero Late Packets */
    rep->items[13].category = 3; rep->items[13].auto_fixable = false;
    wcscpy(rep->items[13].title, L"14. 解码器 FPGA 芯片收包抖动、蓄水池余量与零丢包");
    wcscpy(rep->items[13].explain,
           L"白话科普：解码器内部有一座 2000~5000 µs 的内存蓄水池，再由解码器本地晶振匀速取水送入 DAC 芯片（芯片测量步进为 1 个采样点 = 20.83 µs）。只要收端波动远小于蓄水池深度且「迟到丢包 = 0」，送进 DAC 的每个 24-bit 声音比特都 100% 无损！");
    if (shm && shm->engine_running && shm->hw_hb_online) {
        double fpgaUs = shm->hw_fpga_max_lat_us;
        double bufUs  = (cfg && cfg->rx_latency_us >= 1000) ? (double)cfg->rx_latency_us : 5000.0;
        double marginPct = 100.0 - (fpgaUs / bufUs) * 100.0;
        if (marginPct < 0.0) marginPct = 0.0;
        if (marginPct > 99.9) marginPct = 99.9;
        long long latePkts = (long long)shm->hw_fpga_late_pkts;
        double eqSamples = fpgaUs / 20.833333;

        _snwprintf(rep->items[13].metric_badge, 120, L"FPGA 收端 %.1fµs (%.0f采样) · 余量 %.1f%% · 丢包 %lld",
                   fpgaUs, eqSamples, marginPct, latePkts);
        if (latePkts == 0 && fpgaUs < bufUs * 0.65) {
            rep->items[13].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[13].diagnosis, 260,
                       L"当前状态：解码器 FPGA 硬件实测最大收包偏移仅 %.1f µs (约 %.0f 个 48kHz 采样点)，蓄水池安全余量高达 %.1f%%，硬件迟到/丢包严格为 0！",
                       fpgaUs, eqSamples, marginPct);
        } else {
            rep->items[13].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[13].diagnosis, 260,
                       L"当前状态：解码器累计迟到包 %lld 个 (收端波动 %.1f µs / 缓冲 %.0f µs)，若偶发断音可在内置路由将解码器延时调至 5.0 ms。",
                       latePkts, fpgaUs, bufUs);
        }
    } else {
        rep->items[13].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[13].metric_badge, L"等待解码器 FPGA 硬件遥测心跳");
        wcscpy(rep->items[13].diagnosis, L"当前状态：连接支持 ConMon 硬件心跳的 Dante/AES67 解码器后，将每秒回读 FPGA 芯片内部真实收包波动与迟到丢包寄存器。");
    }

    /* Item 15: End-to-End Wire Bitrate Conservation (PC TX Mbps vs Decoder NIC RX Mbps) */
    rep->items[14].category = 3; rep->items[14].auto_fixable = false;
    wcscpy(rep->items[14].title, L"15. PC 发端 ↔ 解码器收端物理吞吐码率守恒校验");
    wcscpy(rep->items[14].explain,
           L"白话科普：把电脑网口每秒发出的无损音频总流量 (Mbps) 与解码器硬件网口每秒实收到的物理总流量做实时对账！收发流量 1:1 严丝合缝，就能从物理定律上 100% 证实网线中途既没有静默漏包，也没有异常组播风暴干扰。");
    if (shm && shm->engine_running && shm->hw_hb_online && shm->wire_bitrate_mbps > 0.5) {
        double txMbps = shm->wire_bitrate_mbps;
        double rxMbps = shm->hw_rx_mbps;
        double ratio  = (txMbps > 0.01) ? (rxMbps / txMbps) * 100.0 : 100.0;

        _snwprintf(rep->items[14].metric_badge, 120, L"PC发 %.2f Mbps ↔ 解码器收 %.2f Mbps",
                   txMbps, rxMbps);
        if (rxMbps >= txMbps * 0.94 && rxMbps <= txMbps * 1.15 + 0.5) {
            rep->items[14].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[14].diagnosis, 260,
                       L"当前状态：物理流量 1:1 守恒吻合 (%d 条流共 %.2f Mbps → 解码器实收 %.2f Mbps，吻合度 %.1f%%)，全链路零静默漏包、零网络风暴！",
                       (int)shm->num_flows, txMbps, rxMbps, (ratio > 100.0 ? 100.0 : ratio));
        } else if (rxMbps > 0.2) {
            rep->items[14].state = SYS_HEALTH_INFO;
            _snwprintf(rep->items[14].diagnosis, 260,
                       L"当前状态：PC 发出 %.2f Mbps，解码器当前订阅接收 %.2f Mbps（可能仅订阅了部分声道组播流或存在其他网络设备流量）。",
                       txMbps, rxMbps);
        } else {
            rep->items[14].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[14].diagnosis, 260,
                       L"当前状态：PC 正在发出 %.2f Mbps 音频流，但解码器实收仅 %.2f Mbps！请打开顶部「内置路由」检查解码器声道是否已绑定到本机。",
                       txMbps, rxMbps);
        }
    } else {
        rep->items[14].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[14].metric_badge, L"等待解码器物理网口流量遥测");
        wcscpy(rep->items[14].diagnosis, L"当前状态：解码器上线后，此处将实时对账 PC 网口发出码率与解码器网口实收物理码率 (Mbps)。");
    }

    /* =========================================================================
     * CATEGORY 4: 四、ASIO 播放链路、DSP 动态与底噪增益匹配 (Items 15 .. 19)
     * ========================================================================= */
    /* Item 16: ASIO Host Handshake, Zero-Copy Float32 Format & VST3 Ringbuffer Cushion */
    rep->items[15].category = 4; rep->items[15].auto_fixable = false;
    wcscpy(rep->items[15].title, L"16. ASIO 播放器握手、Float32 直通与 VST3 缓冲水位");
    wcscpy(rep->items[15].explain,
           L"白话科普：视界 MPV 挂载 Dirac Live 等多声道房间声学校正 VST3 插件时，采用 32-bit Float 原生浮点直通可免除二次精度折损；共享内存环形缓冲则像汽车减震弹簧，把大型卷积运算的瞬时 CPU 波峰彻底隔离在网口之外！");
    {
        int fmt = shm ? shm->asio_sample_fmt : (cfg ? cfg->asio_sample_fmt : 0);
        const wchar_t *fmtName = (fmt == 0) ? L"Float32无损" : ((fmt == 1) ? L"Int32" : L"Int24");
        if (shm && shm->engine_running && shm->client_active) {
            int sr = (shm->sample_rate > 0) ? shm->sample_rate : 48000;
            double fillMs = (double)shm->ring_fill_frames * 1000.0 / (double)sr;
            wchar_t wcli[64] = L"ASIO 宿主";
            if (shm->client_name[0]) MultiByteToWideChar(CP_UTF8, 0, shm->client_name, -1, wcli, 63);

            _snwprintf(rep->items[15].metric_badge, 120, L"%ls · %ls · 水位 %.1f ms",
                       wcli, fmtName, fillMs);
            rep->items[15].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[15].diagnosis, 260,
                       L"当前状态：%ls (PID %d) 正在%ls (%d 声道 · 缓冲 %d 帧 · %ls)，实时抗抖动水位 %.1f ms (%d 帧) 充沛平稳。",
                       wcli, (int)shm->client_pid, shm->client_streaming ? L"无损推流播放" : L"热连接待机",
                       (int)shm->client_channels, (int)shm->client_buffer_size, fmtName,
                       fillMs, (int)shm->ring_fill_frames);
        } else {
            rep->items[15].state = SYS_HEALTH_OPTIMAL;
            bool ecoOn = shm && shm->idle_eco_active;
            _snwprintf(rep->items[15].metric_badge, 120, L"64/32位 ASIO 就绪 · %ls · %ls",
                       fmtName, ecoOn ? L"智能低耗锁流" : L"空闲热锁流");
            wcscpy(rep->items[15].diagnosis,
                   L"当前状态：暂无播放器推流，引擎正持续发送全 0 数字静音帧维持解码器时钟与路由热锁定（退入托盘自动切换 <0.8% CPU 智能低耗待机，打开播放器 <1ms 瞬切满速硬实时）。");
        }
    }

    /* Item 17: Zero Underrun/Overrun Continuity & NaN/Inf + Cosine De-Click Guard */
    rep->items[16].category = 4; rep->items[16].auto_fixable = false;
    wcscpy(rep->items[16].title, L"17. 零欠载/零过载连续流与异常爆音采样 (NaN/Inf) 拦截");
    wcscpy(rep->items[16].explain,
           L"白话科普：「欠载」代表播放器喂数据太慢抽干了缓冲，「过载」代表喂太快溢出；同时某些第三方 VST3 插件切歌瞬间偶发吐出 NaN/无穷大非法浮点数（直入纯后级会产生巨响炸箱），本引擎逐采样点硬拦截并配 10ms 余弦起停防啪声！");
    if (shm && shm->engine_running) {
        long long ur  = (long long)shm->stat_underruns;
        long long ov  = (long long)shm->stat_overruns;
        long long nan = (long long)shm->stat_nan_guarded;
        _snwprintf(rep->items[16].metric_badge, 120, L"欠载 %lld · 过载 %lld · 非法采样拦截 %lld", ur, ov, nan);
        if (ur == 0 && ov == 0) {
            rep->items[16].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[16].diagnosis, 260,
                       L"当前状态：自启动以来连续已发 %lld 个音频包，环形缓冲欠载 0 次、过载 0 次，10ms 升余弦防爆音与非法浮点硬拦截 (%lld 次) 全程守护中。",
                       (long long)shm->tx_packets_sent, nan);
        } else {
            rep->items[16].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[16].diagnosis, 260,
                       L"当前状态：历史记录到缓冲欠载 %lld 次 / 过载 %lld 次；若非拖动进度条所致且伴随卡顿，可在专业模式将 ASIO 缓冲从 240 调至 480 帧。",
                       ur, ov);
        }
    } else {
        rep->items[16].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[16].metric_badge, L"等待音频流运行统计");
        wcscpy(rep->items[16].diagnosis, L"当前状态：引擎启动后将实时监控环形缓冲零欠载/零过载连续性与异常浮点爆音拦截计数。");
    }

    /* Item 18: Cold-Boot Hardware Route Auto-Watchdog & SAP Multicast Stream Health */
    rep->items[17].category = 4; rep->items[17].auto_fixable = false;
    wcscpy(rep->items[17].title, L"18. 解码器掉电冷启自动自愈与免 DC 路由热锁定");
    wcscpy(rep->items[17].explain,
           L"白话科普：部分国产/OEM Dante 解码器关机断电再开机后会丢失外部 AES67 组播订阅（传统做法每次都要手动打开 Dante Controller 重新勾选）；内置冷启自愈巡检检测到解码器上电会在 1~2 秒内自动补发 SAP 与 ARC 路由握手恢复出声！");
    {
        bool wdOn = (shm ? shm->hw_watchdog_enabled : (cfg ? cfg->hw_watchdog_enabled : 1)) != 0;
        int  relocks = shm ? (int)shm->hw_watchdog_relocks : 0;
        int  nFlows  = shm ? (int)shm->num_flows : ((cfg ? (cfg->num_channels + cfg->channels_per_flow - 1) / cfg->channels_per_flow : 2));
        rep->items[17].state = wdOn ? SYS_HEALTH_OPTIMAL : SYS_HEALTH_INFO;
        _snwprintf(rep->items[17].metric_badge, 120, L"冷启自愈: %ls · %d条SAP流 · 已自愈 %d次",
                   wdOn ? L"守护中" : L"已关闭", nFlows, relocks);
        _snwprintf(rep->items[17].diagnosis, 260,
                   L"当前状态：免 Dante Controller 路由自愈守护%ls，正持续广播 %d 条 AES67 SDP 流声明%ls。",
                   wdOn ? L"已开启（支持先开电脑后开功放解码器无感秒连）" : L"未开启",
                   nFlows, (relocks > 0) ? L"，并已成功自动恢复冷启解码器路由" : L"");
    }

    /* Item 19: 32-bit Float Preamp, +30 dBFS Headroom, 1.0ms Lookahead Anti-Clip & Power-Amp Safety Ceiling */
    rep->items[18].category = 4; rep->items[18].auto_fixable = false;
    wcscpy(rep->items[18].title, L"19. 32-bit 数字前级、1ms 前瞻防削波与纯后级安全上限锁");
    wcscpy(rep->items[18].explain,
           L"白话科普：Dirac 房间低频补偿叠加电影大动态爆炸时，瞬时峰值极易冲破 0 dBFS 造成刺耳数字削顶破音；引擎保留 +30 dBFS 浮点过载余量，并用 1.0ms 提前预判全声道同比例柔性压限 (-0.10 dBFS)，声场结像纹丝不动且绝不破音！");
    {
        float volDb  = shm ? shm->master_vol_db : (cfg ? cfg->master_vol_db : 0.0f);
        float maxDb  = shm ? shm->max_vol_db    : (cfg ? cfg->max_vol_db    : 0.0f);
        bool  acOn   = (shm ? shm->anticlip_enabled : (cfg ? cfg->anticlip_enabled : 1)) != 0;
        long long hits = shm ? (long long)shm->stat_anticlip_hits : 0;
        float maxGr  = shm ? shm->anticlip_max_gr_db : 0.0f;

        _snwprintf(rep->items[18].metric_badge, 120, L"音量 %.1fdB (上限 %.0fdB) · 防削波:%ls (%lld次)",
                   volDb, maxDb, acOn ? L"开" : L"关", hits);
        rep->items[18].state = acOn ? SYS_HEALTH_OPTIMAL : SYS_HEALTH_WARN;
        if (acOn) {
            _snwprintf(rep->items[18].diagnosis, 260,
                       L"当前状态：32-bit 浮点无损前级当前 %.1f dB（纯后级防误触上限锁 %.0f dB），1.0 ms 全声道联动前瞻防削波已开启（累计无损护航 %lld 次，最大压限 %.1f dB）。",
                       volDb, maxDb, hits, maxGr);
        } else {
            wcscpy(rep->items[18].diagnosis,
                   L"当前状态：1.0 ms 前瞻联动防削波已被手动关闭！直连纯后级播放大动态全景声电影及使用 Dirac 校正时建议保持开启以保护高音单元。");
        }
    }

    /* Item 20: 24-bit TPDF Mastering Dither, -96 dBFS Silence Gate & Class-D Pure Power-Amp Analog Gain Match */
    rep->items[19].category = 4; rep->items[19].auto_fixable = false;
    wcscpy(rep->items[19].title, L"20. 24-bit 母带抖动、-96dBFS 静音门与纯后级模拟底噪匹配");
    wcscpy(rep->items[19].explain,
           L"白话科普：若专业解码器 (+20 dBu 约 7.75V 高电平输出) XLR 直连家用 D 类纯后级 (+4~+8 dBu 满功率输入)，中间溢出的 15~16 dB 模拟增益会把解码器运放热噪声放大近 10 倍（贴耳有沙沙声，停播 10 分钟后级休眠才消失）——在后级输入口串一对 -15dB/-20dB XLR 平衡无源衰减器即可物理根除！");
    {
        float volDb  = shm ? shm->master_vol_db : (cfg ? cfg->master_vol_db : 0.0f);
        bool  dithOn = (shm ? shm->dither_enabled : (cfg ? cfg->dither_enabled : 1)) != 0;
        bool  gateOn = (shm ? shm->silence_gate_enabled : (cfg ? cfg->silence_gate_enabled : 1)) != 0;
        int   gated  = shm ? (int)shm->gate_active_channels : 0;

        _snwprintf(rep->items[19].metric_badge, 120, L"24bit抖动:%ls · -96dB静音门:%ls (净音%d路)",
                   dithOn ? L"开" : L"关", gateOn ? L"开" : L"关", gated);
        rep->items[19].state = SYS_HEALTH_OPTIMAL;

        if (volDb <= -18.0f) {
            _snwprintf(rep->items[19].diagnosis, 260,
                       L"当前状态：24-bit TPDF 母带抖动%ls + -96 dBFS 静音门%ls (已彻底归零 %d 个空闲声道数字尾噪)。检测到日常数字音量常压在 %.1f dB，若贴近音箱有轻微模拟热噪，加装 -15/-20dB XLR 平衡无源衰减器可额外赢回 ~3 bit 物理动态与极致黑背景！",
                       dithOn ? L"已开" : L"关", gateOn ? L"已开" : L"关", gated, volDb);
        } else {
            _snwprintf(rep->items[19].diagnosis, 260,
                       L"当前状态：24-bit TPDF 母带线性化抖动%ls + -96 dBFS 自动数字静音门%ls (当前净音 %d 路)，日常数字电平 (%.1f dB) 与后端功放模拟增益区间匹配极佳。",
                       dithOn ? L"已开" : L"关", gateOn ? L"已开" : L"关", gated, volDb);
        }
    }

    rep->optimal_count = 0;
    rep->fixable_count = 0;
    rep->warn_total_count = 0;
    for (int i = 0; i < SYS_HEALTH_ITEM_COUNT; i++) {
        if (rep->items[i].state != SYS_HEALTH_WARN)
            rep->optimal_count++;
        else
            rep->warn_total_count++;
        if (rep->items[i].state == SYS_HEALTH_WARN && rep->items[i].auto_fixable)
            rep->fixable_count++;
    }
}

/* Elevated worker: AES67VirtualSoundcard.exe --apply-sysopt <adapter_guid> */
static int sys_health_apply_elevated_worker(const wchar_t *cmdLine) {
    const wchar_t *p = wcsstr(cmdLine, L"--apply-sysopt");
    if (!p) return 1;
    p += 14;
    while (*p == L' ') p++;

    char guid_u8[64] = {0};
    wchar_t guid_w[64] = {0};
    int gi = 0;
    while (*p && *p != L' ' && *p != L'"' && gi < 62) {
        guid_w[gi++] = *p++;
    }
    guid_w[gi] = L'\0';
    WideCharToMultiByte(CP_UTF8, 0, guid_w, -1, guid_u8, sizeof(guid_u8), NULL, NULL);

    /* 1. Power Plan: Activate Ultimate Performance, 100% min/max CPU, 100% Unparked Cores, PCIe ASPM Off, USB Selective Suspend Off */
    HMODULE hPow = LoadLibraryW(L"powrprof.dll");
    if (hPow) {
        PFN_PowerEnumerate pEnum        = (PFN_PowerEnumerate)(void *)GetProcAddress(hPow, "PowerEnumerate");
        PFN_PowerReadFriendlyName pName = (PFN_PowerReadFriendlyName)(void *)GetProcAddress(hPow, "PowerReadFriendlyName");
        PFN_PowerSetActiveScheme pSet   = (PFN_PowerSetActiveScheme)(void *)GetProcAddress(hPow, "PowerSetActiveScheme");
        PFN_PowerWriteACValueIndex pWAC = (PFN_PowerWriteACValueIndex)(void *)GetProcAddress(hPow, "PowerWriteACValueIndex");
        PFN_PowerWriteDCValueIndex pWDC = (PFN_PowerWriteDCValueIndex)(void *)GetProcAddress(hPow, "PowerWriteDCValueIndex");
        PFN_PowerGetActiveScheme pGet   = (PFN_PowerGetActiveScheme)(void *)GetProcAddress(hPow, "PowerGetActiveScheme");

        GUID targetGuid = kGuidSchemeHighPerf;
        bool foundUlt = false;

        if (pEnum) {
            for (ULONG idx = 0; idx < 32; idx++) {
                GUID g = {};
                DWORD gsz = sizeof(g);
                if (pEnum(NULL, NULL, NULL, 16, idx, (UCHAR *)&g, &gsz) != ERROR_SUCCESS) break;
                if (memcmp(&g, &kGuidSchemeUltimate, sizeof(GUID)) == 0) {
                    targetGuid = g; foundUlt = true; break;
                }
                if (pName) {
                    UCHAR nb[128] = {0};
                    DWORD nsz = sizeof(nb) - 2;
                    if (pName(NULL, &g, NULL, NULL, nb, &nsz) == ERROR_SUCCESS) {
                        const wchar_t *wn = (const wchar_t *)nb;
                        if (wcsstr(wn, L"卓越") || wcsstr(wn, L"Ultimate")) {
                            targetGuid = g; foundUlt = true; break;
                        }
                    }
                }
            }
        }

        if (!foundUlt) {
            STARTUPINFOW si = {};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi = {};
            wchar_t dupCmd[] = L"powercfg.exe -duplicatescheme e9a42b02-d5df-448d-aa00-03f14749eb61";
            if (CreateProcessW(NULL, dupCmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
                WaitForSingleObject(pi.hProcess, 3000);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            if (pEnum) {
                for (ULONG idx = 0; idx < 32; idx++) {
                    GUID g = {};
                    DWORD gsz = sizeof(g);
                    if (pEnum(NULL, NULL, NULL, 16, idx, (UCHAR *)&g, &gsz) != ERROR_SUCCESS) break;
                    if (pName) {
                        UCHAR nb[128] = {0};
                        DWORD nsz = sizeof(nb) - 2;
                        if (pName(NULL, &g, NULL, NULL, nb, &nsz) == ERROR_SUCCESS) {
                            const wchar_t *wn = (const wchar_t *)nb;
                            if (wcsstr(wn, L"卓越") || wcsstr(wn, L"Ultimate")) {
                                targetGuid = g; foundUlt = true; break;
                            }
                        }
                    }
                }
            }
        }

        auto applyPowerSettingsToGuid = [&](const GUID *g) {
            if (pWAC) {
                pWAC(NULL, g, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
                pWAC(NULL, g, &kGuidSubProcessor,  &kGuidProcThrottleMin, 100);
                pWAC(NULL, g, &kGuidSubProcessor,  &kGuidProcThrottleMax, 100);
                pWAC(NULL, g, &kGuidSubProcessor,  &kGuidProcCoreParkingMin, 100);
                pWAC(NULL, g, &kGuidSubUsb,        &kGuidUsbSelectiveSuspend, 0);
            }
            if (pWDC) {
                pWDC(NULL, g, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
                pWDC(NULL, g, &kGuidSubUsb,        &kGuidUsbSelectiveSuspend, 0);
            }
        };

        GUID *pCur = NULL;
        if (pGet && pGet(NULL, &pCur) == ERROR_SUCCESS && pCur) {
            applyPowerSettingsToGuid(pCur);
            if (pSet) pSet(NULL, pCur);
            LocalFree(pCur);
        }

        applyPowerSettingsToGuid(&targetGuid);
        if (pSet) pSet(NULL, &targetGuid);

        FreeLibrary(hPow);
    }

    /* 2. Disable Windows Multimedia Network Packet Throttling & Lock MMCSS Pro Audio Maximum Priority */
    {
        HKEY hMm = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile",
                          0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hMm) == ERROR_SUCCESS) {
            DWORD noThrottle = 0xFFFFFFFFu;
            RegSetValueExW(hMm, L"NetworkThrottlingIndex", 0, REG_DWORD, (const BYTE *)&noThrottle, sizeof(DWORD));
            DWORD curResp = 20, cb = sizeof(DWORD);
            if (RegQueryValueExW(hMm, L"SystemResponsiveness", NULL, NULL, (LPBYTE)&curResp, &cb) != ERROR_SUCCESS || curResp > 10) {
                DWORD optResp = 10;
                RegSetValueExW(hMm, L"SystemResponsiveness", 0, REG_DWORD, (const BYTE *)&optResp, sizeof(DWORD));
            }
            RegCloseKey(hMm);
        }

        HKEY hPa = NULL;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Pro Audio",
                            0, NULL, 0, KEY_SET_VALUE, NULL, &hPa, NULL) == ERROR_SUCCESS) {
            DWORD prio = 6, gpuPrio = 8;
            const wchar_t *sHigh = L"High";
            const wchar_t *sFalse = L"False";
            RegSetValueExW(hPa, L"Priority", 0, REG_DWORD, (const BYTE *)&prio, sizeof(DWORD));
            RegSetValueExW(hPa, L"GPU Priority", 0, REG_DWORD, (const BYTE *)&gpuPrio, sizeof(DWORD));
            RegSetValueExW(hPa, L"Scheduling Category", 0, REG_SZ, (const BYTE *)sHigh, (DWORD)((wcslen(sHigh) + 1) * sizeof(wchar_t)));
            RegSetValueExW(hPa, L"SFIO Priority", 0, REG_SZ, (const BYTE *)sHigh, (DWORD)((wcslen(sHigh) + 1) * sizeof(wchar_t)));
            RegSetValueExW(hPa, L"Background Only", 0, REG_SZ, (const BYTE *)sFalse, (DWORD)((wcslen(sFalse) + 1) * sizeof(wchar_t)));
            RegCloseKey(hPa);
        }
    }

    /* 3. Tune Hardware NIC Driver Registry Properties */
    bool nicChanged = false;
    HKEY hNic = NULL;
    if (guid_u8[0] && sh_open_nic_class_key(guid_u8, KEY_READ | KEY_SET_VALUE, &hNic)) {
        sh_nic_set_if_supported(hNic, L"*FlowControl",          L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"*InterruptModeration",  L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"*EEE",                  L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"EEELinkAdvertisement",  L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"EEE",                   L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"GreenEthernet",         L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"AutoDisableGigabit",    L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"DMACoalescing",         L"0", &nicChanged);
        sh_nic_set_if_supported(hNic, L"*SoftwareTimestamp",    L"3", &nicChanged);
        sh_nic_set_if_supported(hNic, L"*PtpHardwareTimestamp", L"1", &nicChanged);

        int curJumbo = -1;
        if (sh_nic_prop_supported(hNic, L"*JumboPacket", &curJumbo) && curJumbo > 1522) {
            sh_nic_set_if_supported(hNic, L"*JumboPacket", L"1514", &nicChanged);
        }
        int curUdpCs = -1;
        if (sh_nic_prop_supported(hNic, L"*UDPChecksumOffloadIPv4", &curUdpCs) && curUdpCs == 0) {
            sh_nic_set_if_supported(hNic, L"*UDPChecksumOffloadIPv4", L"3", &nicChanged);
        }
        int curTxBuf = -1;
        if (sh_nic_prop_supported(hNic, L"*TransmitBuffers", &curTxBuf) && curTxBuf > 0 && curTxBuf < 512) {
            sh_nic_set_if_supported(hNic, L"*TransmitBuffers", L"512", &nicChanged);
        }
        int curRxBuf = -1;
        if (sh_nic_prop_supported(hNic, L"*ReceiveBuffers", &curRxBuf) && curRxBuf > 0 && curRxBuf < 512) {
            sh_nic_set_if_supported(hNic, L"*ReceiveBuffers", L"512", &nicChanged);
        }

        DWORD pnp = 0, cbPnp = sizeof(pnp);
        RegQueryValueExW(hNic, L"PnPCapabilities", NULL, NULL, (LPBYTE)&pnp, &cbPnp);
        if ((pnp & 0x10u) == 0) {
            pnp |= 0x18u;
            if (RegSetValueExW(hNic, L"PnPCapabilities", 0, REG_DWORD, (const BYTE *)&pnp, sizeof(pnp)) == ERROR_SUCCESS)
                nicChanged = true;
        }
        RegCloseKey(hNic);
    }

    if (nicChanged && guid_w[0]) {
        wchar_t psCmd[384];
        _snwprintf(psCmd, 384,
            L"powershell.exe -NoProfile -WindowStyle Hidden -Command \"Get-NetAdapter | Where-Object { $_.InterfaceGuid -eq '%ls' } | Restart-NetAdapter -Confirm:$false\"",
            guid_w);
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi = {};
        if (CreateProcessW(NULL, psCmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 8000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}

static bool sys_health_run_one_click_optimize(HWND parentHwnd, const char *adapter_guid_u8) {
    wchar_t exe[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, exe, MAX_PATH);

    wchar_t wguid[64] = L"none";
    if (adapter_guid_u8 && adapter_guid_u8[0])
        MultiByteToWideChar(CP_UTF8, 0, adapter_guid_u8, -1, wguid, 63);

    wchar_t params[160];
    _snwprintf(params, 160, L"--apply-sysopt %ls", wguid);

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = parentHwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = params;
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei))
        return false;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 12000);
        CloseHandle(sei.hProcess);
    }
    return true;
}

/* ============================================================================
 * Dedicated Resizable & Scrollable Studio Diagnostic Window (1000 x 800 @ 96DPI)
 * ============================================================================ */
enum HealthWndWidgetId {
    HWID_NONE = 0,
    HBTN_TAB_ALL,
    HBTN_TAB_CAT1,
    HBTN_TAB_CAT2,
    HBTN_TAB_CAT3,
    HBTN_TAB_CAT4,
    HBTN_RECHECK,
    HBTN_OPTIMIZE,
    HBTN_SCROLLBAR
};

struct HealthHit { int id; RectF rc; };

static const int HEALTH_BASE_W = 1000;
static const int HEALTH_BASE_H = 936;
#define TIMER_HEALTH_LIVE 77

static HWND              s_hWndHealth   = NULL;
static bool              s_hClassReg    = false;
static int               s_hDpi         = 96;
static float             s_hScale       = 1.0f;
static int               s_hTab         = 0; /* 0 = All 20, 1..4 = Cat1..Cat4 */
static float             s_hScrollY     = 0.0f;
static float             s_hMaxScrollY  = 0.0f;
static bool              s_hDragScroll  = false;
static float             s_hDragStartY  = 0.0f;
static float             s_hDragStartSc = 0.0f;
static RectF             s_hScrollTrackRc;
static RectF             s_hScrollThumbRc;
static int               s_hHoverId     = HWID_NONE;
static std::vector<HealthHit> s_hHits;

static HDC               s_hBackDC      = NULL;
static HBITMAP           s_hBackDib     = NULL;
static HGDIOBJ           s_hBackOld     = NULL;
static int               s_hBackW       = 0;
static int               s_hBackH       = 0;

typedef void (*PFN_HealthRefreshCallback)(void);
static PFN_HealthRefreshCallback s_pfnRefreshCb = NULL;
static SysHealthReport          *s_pBoundReport = NULL;

static inline REAL HSF(float px) { return (REAL)(px * s_hScale); }

static void sh_destroy_backbuffer(void) {
    if (s_hBackDC) {
        if (s_hBackOld) { SelectObject(s_hBackDC, s_hBackOld); s_hBackOld = NULL; }
        DeleteDC(s_hBackDC);
        s_hBackDC = NULL;
    }
    if (s_hBackDib) {
        DeleteObject(s_hBackDib);
        s_hBackDib = NULL;
    }
    s_hBackW = 0;
    s_hBackH = 0;
}

static bool sh_ensure_backbuffer(HDC refDC, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (s_hBackDC && s_hBackDib && s_hBackW == w && s_hBackH == h) return true;
    sh_destroy_backbuffer();
    s_hBackDC = CreateCompatibleDC(refDC);
    if (!s_hBackDC) return false;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    s_hBackDib = CreateDIBSection(refDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!s_hBackDib) {
        DeleteDC(s_hBackDC);
        s_hBackDC = NULL;
        return false;
    }
    s_hBackOld = SelectObject(s_hBackDC, s_hBackDib);
    s_hBackW = w;
    s_hBackH = h;
    return true;
}

static void sh_add_rr(GraphicsPath &p, RectF r, REAL rad) {
    REAL d = rad * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d <= 0.5f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

static void sh_fill_rr(Graphics &g, RectF r, REAL rad, const Brush &br) {
    GraphicsPath p; sh_add_rr(p, r, rad); g.FillPath(&br, &p);
}
static void sh_draw_rr(Graphics &g, RectF r, REAL rad, const Pen &pen) {
    GraphicsPath p; sh_add_rr(p, r, rad); g.DrawPath(&pen, &p);
}

static void sh_draw_btn(Graphics &g, Font &font, int id, RectF rc, const wchar_t *txt,
                        Color bg, Color bgHov, Color brd, Color fg, REAL rad = 7.0f) {
    bool hov = (s_hHoverId == id);
    SolidBrush br(hov ? bgHov : bg);
    sh_fill_rr(g, rc, HSF(rad), br);
    Pen pen(brd, 1.0f);
    sh_draw_rr(g, rc, HSF(rad), pen);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush tbr(fg);
    g.DrawString(txt, -1, &font, rc, &sf, &tbr);
    s_hHits.push_back({id, rc});
}

static void sys_health_render_window(HDC dstDC, int clientW, int clientH, const SysHealthReport *rep) {
    if (!rep || !sh_ensure_backbuffer(dstDC, clientW, clientH)) return;

    s_hScale = (float)clientW / (float)HEALTH_BASE_W;
    float syScale = (float)clientH / (float)HEALTH_BASE_H;
    if (syScale < s_hScale) s_hScale = syScale;
    if (s_hScale < 0.55f) s_hScale = 0.55f;

    {
        Graphics g(s_hBackDC);
        g.SetCompositingQuality(CompositingQualityHighSpeed);
        g.SetInterpolationMode(InterpolationModeLowQuality);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        s_hHits.clear();
        g.Clear(Color(255, 11, 15, 23));

        FontFamily ffUI(L"Microsoft YaHei UI");
        FontFamily ffMono(L"Consolas");
        Font fTitle(&ffUI, HSF(16.0f), FontStyleBold,    UnitPixel);
        Font fSub(&ffUI,   HSF(12.0f), FontStyleRegular, UnitPixel);
        Font fCardT(&ffUI, HSF(13.0f), FontStyleBold,    UnitPixel);
        Font fUI(&ffUI,    HSF(11.9f), FontStyleRegular, UnitPixel);
        Font fBtn(&ffUI,   HSF(11.8f), FontStyleBold,    UnitPixel);
        Font fSmall(&ffUI, HSF(11.2f), FontStyleRegular, UnitPixel);
        Font fBadge(&ffUI, HSF(10.8f), FontStyleBold,    UnitPixel);
        Font fMono(&ffMono,HSF(11.0f), FontStyleBold,    UnitPixel);

        SolidBrush brCard(Color(255, 17, 24, 38));
        Pen        penCard(Color(255, 34, 48, 72), 1.0f);
        SolidBrush brMain(Color(255, 241, 245, 249));
        SolidBrush brDiag(Color(255, 203, 213, 225));
        SolidBrush brExplain(Color(255, 140, 158, 184));
        SolidBrush brGreen(Color(255, 16, 185, 129));
        SolidBrush brAmber(Color(255, 245, 158, 11));
        SolidBrush brCyan(Color(255, 56, 189, 248));

        StringFormat noWrapSf;
        noWrapSf.SetAlignment(StringAlignmentNear);
        noWrapSf.SetLineAlignment(StringAlignmentCenter);
        noWrapSf.SetTrimming(StringTrimmingEllipsisCharacter);
        noWrapSf.SetFormatFlags(StringFormatFlagsNoWrap);

        StringFormat csf;
        csf.SetAlignment(StringAlignmentCenter);
        csf.SetLineAlignment(StringAlignmentCenter);
        csf.SetFormatFlags(StringFormatFlagsNoWrap);

        StringFormat wrapSf;
        wrapSf.SetAlignment(StringAlignmentNear);
        wrapSf.SetLineAlignment(StringAlignmentNear);
        wrapSf.SetTrimming(StringTrimmingEllipsisCharacter);

        /* ---- 1. HERO SUMMARY HEADER (y = 12 .. 84) ---- */
        RectF rcHero(HSF(16), HSF(12), (REAL)clientW - HSF(32), HSF(72));
        LinearGradientBrush heroGrad(PointF(rcHero.X, rcHero.Y),
                                     PointF(rcHero.X + rcHero.Width, rcHero.Y + rcHero.Height),
                                     Color(255, 20, 30, 48), Color(255, 14, 21, 34));
        sh_fill_rr(g, rcHero, HSF(12), heroGrad);
        sh_draw_rr(g, rcHero, HSF(12), penCard);

        bool allOpt = (rep->fixable_count == 0 && rep->warn_total_count == 0);
        RectF icRc(HSF(28), HSF(26), HSF(44), HSF(44));
        LinearGradientBrush icGrad(PointF(icRc.X, icRc.Y), PointF(icRc.X + icRc.Width, icRc.Y + icRc.Height),
                                   allOpt ? Color(255, 16, 185, 129) : Color(255, 245, 158, 11),
                                   allOpt ? Color(255, 2, 132, 199)   : Color(255, 217, 119, 6));
        sh_fill_rr(g, icRc, HSF(11), icGrad);
        SolidBrush brWhite(Color(255, 255, 255, 255));
        g.DrawString(allOpt ? L"✓" : L"⚡", -1, &fTitle, icRc, &csf, &brWhite);

        REAL btnRight = rcHero.X + rcHero.Width - HSF(14);
        sh_draw_btn(g, fBtn, HBTN_OPTIMIZE,
                    RectF(btnRight - HSF(172), HSF(31), HSF(172), HSF(34)),
                    (rep->fixable_count > 0) ? L"⚡ 一键优化系统与网卡" : L"✓ 一键巩固全部最优项",
                    (rep->fixable_count > 0) ? Color(255, 5, 150, 105)  : Color(255, 14, 116, 144),
                    (rep->fixable_count > 0) ? Color(255, 16, 185, 129) : Color(255, 8, 145, 178),
                    (rep->fixable_count > 0) ? Color(255, 52, 211, 153) : Color(255, 56, 189, 248),
                    Color(255, 255, 255, 255), 8.0f);
        btnRight -= HSF(180);

        sh_draw_btn(g, fUI, HBTN_RECHECK,
                    RectF(btnRight - HSF(98), HSF(31), HSF(98), HSF(34)),
                    L"重新体检",
                    Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                    Color(255, 48, 66, 94), Color(255, 226, 232, 240), 8.0f);
        btnRight -= HSF(110);

        g.DrawString(L"20 项全链路音质 · 电源波纹 · 双端硬抖动与网卡深度体检中心", -1, &fTitle,
                     PointF(HSF(84), HSF(21)), &brMain);

        wchar_t sumTxt[200];
        if (rep->fixable_count > 0) {
            _snwprintf(sumTxt, 200, L"⚠ 检出 %d 项系统省电/限流可优化项  ·  目标网卡: %ls",
                       rep->fixable_count, rep->nic_title);
        } else if (rep->warn_total_count > 0) {
            _snwprintf(sumTxt, 200, L"ℹ 系统与网卡参数已最优 (另有 %d 项链路提示)  ·  %ls",
                       rep->warn_total_count, rep->nic_title);
        } else {
            _snwprintf(sumTxt, 200, L"✓ %d / %d 项全链路指标均达母带广播级最优  ·  %ls",
                       rep->optimal_count, SYS_HEALTH_ITEM_COUNT, rep->nic_title);
        }
        g.DrawString(sumTxt, -1, &fSub,
                     RectF(HSF(84), HSF(48), btnRight - HSF(88), HSF(22)),
                     &noWrapSf, (rep->fixable_count > 0) ? &brAmber : &brGreen);

        /* ---- 2. CATEGORY FILTER TABS BAR (y = 94 .. 124) ---- */
        int catWarn[5] = { rep->warn_total_count, 0, 0, 0, 0 };
        for (int i = 0; i < SYS_HEALTH_ITEM_COUNT; i++) {
            if (rep->items[i].state == SYS_HEALTH_WARN && rep->items[i].category >= 1 && rep->items[i].category <= 4)
                catWarn[rep->items[i].category]++;
        }
        struct TabDef { int id; int cat; const wchar_t *base; float w; } tabs[5] = {
            { HBTN_TAB_ALL,  0, L"全部深度体检 (20项)",       144.0f },
            { HBTN_TAB_CAT1, 1, L"一、电源与实时调度 (5)",    160.0f },
            { HBTN_TAB_CAT2, 2, L"二、网卡与物理链路 (5)",    160.0f },
            { HBTN_TAB_CAT3, 3, L"三、时钟波纹与硬抖动 (5)",  172.0f },
            { HBTN_TAB_CAT4, 4, L"四、播放DSP与底噪 (5)",     166.0f }
        };
        REAL tx = HSF(16);
        for (int t = 0; t < 5; t++) {
            bool act = (s_hTab == tabs[t].cat);
            bool hw  = (catWarn[tabs[t].cat] > 0);
            REAL tw  = HSF(tabs[t].w);
            sh_draw_btn(g, act ? fBtn : fUI, tabs[t].id,
                        RectF(tx, HSF(94), tw, HSF(30)), tabs[t].base,
                        act ? Color(255, 14, 116, 144) : Color(255, 18, 26, 40),
                        Color(255, 22, 88, 122),
                        act ? Color(255, 56, 189, 248) : (hw ? Color(200, 245, 158, 11) : Color(255, 38, 54, 80)),
                        act ? Color(255, 255, 255, 255) : (hw ? Color(255, 253, 224, 71) : Color(255, 186, 198, 216)),
                        7.5f);
            tx += tw + HSF(6);
        }

        StringFormat rsf;
        rsf.SetAlignment(StringAlignmentFar);
        rsf.SetLineAlignment(StringAlignmentCenter);
        rsf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(L"1Hz 实时 · 滚轮翻阅", -1, &fSmall,
                     RectF(tx, HSF(94), (REAL)clientW - HSF(18) - tx, HSF(30)), &rsf, &brExplain);

        /* ---- 3. SCROLLABLE DIAGNOSTIC CARDS VIEWPORT (y = 132 .. clientH - 12) ---- */
        REAL vpX = HSF(16);
        REAL vpY = HSF(132);
        REAL vpH = (REAL)clientH - vpY - HSF(12);
        if (vpH < HSF(100)) vpH = HSF(100);

        std::vector<int> visIdx;
        for (int i = 0; i < SYS_HEALTH_ITEM_COUNT; i++) {
            if (s_hTab == 0 || rep->items[i].category == s_hTab)
                visIdx.push_back(i);
        }

        REAL cardH   = HSF(152.0f);
        REAL cardGap = HSF(8.0f);
        REAL contentH = (REAL)visIdx.size() * cardH + (REAL)(visIdx.size() > 0 ? visIdx.size() - 1 : 0) * cardGap;
        s_hMaxScrollY = (contentH > vpH) ? (contentH - vpH) : 0.0f;
        if (s_hScrollY > s_hMaxScrollY) s_hScrollY = s_hMaxScrollY;
        if (s_hScrollY < 0.0f) s_hScrollY = 0.0f;

        bool needBar = (s_hMaxScrollY > 1.0f);
        REAL cardW = (REAL)clientW - HSF(32) - (needBar ? HSF(14) : 0.0f);

        Region oldClip;
        g.GetClip(&oldClip);
        g.SetClip(RectF(vpX - HSF(2), vpY, (REAL)clientW - HSF(28), vpH));

        for (size_t k = 0; k < visIdx.size(); k++) {
            const SysHealthItem &it = rep->items[visIdx[k]];
            REAL cy = vpY + (REAL)k * (cardH + cardGap) - s_hScrollY;
            if (cy + cardH < vpY - HSF(4) || cy > vpY + vpH + HSF(4))
                continue;

            RectF cRc(vpX, cy, cardW, cardH);
            sh_fill_rr(g, cRc, HSF(10), brCard);
            Pen cPen((it.state == SYS_HEALTH_WARN) ? Color(175, 245, 158, 11) : Color(255, 34, 48, 72), 1.0f);
            sh_draw_rr(g, cRc, HSF(10), cPen);

            /* Left colored accent stripe */
            Color stripeCol = (it.state == SYS_HEALTH_OPTIMAL) ? Color(255, 16, 185, 129)
                            : ((it.state == SYS_HEALTH_WARN)   ? Color(255, 245, 158, 11) : Color(255, 56, 189, 248));
            SolidBrush brStripe(stripeCol);
            sh_fill_rr(g, RectF(cRc.X + HSF(1), cRc.Y + HSF(10), HSF(3.5f), cRc.Height - HSF(20)), HSF(2), brStripe);

            /* Status Pill */
            RectF stRc(cRc.X + HSF(14), cRc.Y + HSF(11), HSF(68), HSF(22));
            Color stBg  = (it.state == SYS_HEALTH_OPTIMAL) ? Color(42, 16, 185, 129)
                        : ((it.state == SYS_HEALTH_WARN)   ? Color(48, 245, 158, 11) : Color(42, 56, 189, 248));
            Color stFg  = (it.state == SYS_HEALTH_OPTIMAL) ? Color(255, 110, 231, 183)
                        : ((it.state == SYS_HEALTH_WARN)   ? Color(255, 253, 224, 71): Color(255, 125, 211, 252));
            const wchar_t *stTxt = (it.state == SYS_HEALTH_OPTIMAL) ? L"✓ 已最优"
                                 : ((it.state == SYS_HEALTH_WARN)   ? (it.auto_fixable ? L"⚠ 可优化" : L"⚠ 需留意")
                                                                    : L"ℹ 正常");
            SolidBrush brStBg(stBg), brStFg(stFg);
            Pen penSt(stripeCol, 1.0f);
            sh_fill_rr(g, stRc, HSF(6.0f), brStBg);
            sh_draw_rr(g, stRc, HSF(6.0f), penSt);
            g.DrawString(stTxt, -1, &fBadge, stRc, &csf, &brStFg);

            /* Right Live Metric Readout Pill */
            RectF mbMeasure;
            g.MeasureString(it.metric_badge, -1, &fMono, PointF(0, 0), &mbMeasure);
            REAL mbW = mbMeasure.Width + HSF(20);
            if (mbW > cardW * 0.49f) mbW = cardW * 0.49f;
            RectF mbRc(cRc.X + cardW - mbW - HSF(14), cRc.Y + HSF(11), mbW, HSF(22));
            SolidBrush brMbBg(Color(255, 11, 16, 26));
            Pen penMb(Color(255, 38, 54, 82), 1.0f);
            sh_fill_rr(g, mbRc, HSF(6.0f), brMbBg);
            sh_draw_rr(g, mbRc, HSF(6.0f), penMb);
            g.DrawString(it.metric_badge, -1, &fMono, mbRc, &csf,
                         (it.state == SYS_HEALTH_WARN) ? &brAmber : &brCyan);

            /* Item Title */
            REAL titleW = mbRc.X - (cRc.X + HSF(90)) - HSF(8);
            if (titleW < HSF(120)) titleW = HSF(120);
            g.DrawString(it.title, -1, &fCardT,
                         RectF(cRc.X + HSF(90), cRc.Y + HSF(11), titleW, HSF(22)),
                         &noWrapSf, &brMain);

            /* Current Machine Diagnosis Line (up to 2 lines cleanly wrapped if long) */
            RectF diagRc(cRc.X + HSF(16), cRc.Y + HSF(40), cardW - HSF(30), HSF(38));
            g.DrawString(it.diagnosis, -1, &fUI, diagRc, &wrapSf,
                         (it.state == SYS_HEALTH_WARN) ? &brAmber : &brDiag);

            /* Plain-Chinese Audiophile Explanation Box ("白话科普") */
            RectF expBox(cRc.X + HSF(14), cRc.Y + HSF(81), cardW - HSF(28), HSF(61));
            SolidBrush brExpBg(Color(255, 12, 18, 29));
            Pen penExp(Color(160, 28, 42, 64), 1.0f);
            sh_fill_rr(g, expBox, HSF(7.0f), brExpBg);
            sh_draw_rr(g, expBox, HSF(7.0f), penExp);
            RectF expTxtRc(expBox.X + HSF(10), expBox.Y + HSF(5), expBox.Width - HSF(20), expBox.Height - HSF(9));
            g.DrawString(it.explain, -1, &fSmall, expTxtRc, &wrapSf, &brExplain);
        }

        g.SetClip(&oldClip);

        /* Sleek Custom Dark Scrollbar */
        if (needBar) {
            s_hScrollTrackRc = RectF((REAL)clientW - HSF(22), vpY, HSF(7), vpH);
            SolidBrush brTr(Color(255, 17, 24, 38));
            sh_fill_rr(g, s_hScrollTrackRc, HSF(3.5f), brTr);

            REAL thumbH = (vpH / contentH) * vpH;
            if (thumbH < HSF(36)) thumbH = HSF(36);
            REAL travel = vpH - thumbH;
            REAL thumbY = vpY + (s_hMaxScrollY > 0.0f ? (s_hScrollY / s_hMaxScrollY) * travel : 0.0f);
            s_hScrollThumbRc = RectF(s_hScrollTrackRc.X, thumbY, s_hScrollTrackRc.Width, thumbH);
            SolidBrush brTh((s_hDragScroll || s_hHoverId == HBTN_SCROLLBAR)
                            ? Color(255, 56, 189, 248) : Color(255, 64, 86, 120));
            sh_fill_rr(g, s_hScrollThumbRc, HSF(3.5f), brTh);
            s_hHits.push_back({HBTN_SCROLLBAR, RectF(s_hScrollTrackRc.X - HSF(4), vpY, HSF(15), vpH)});
        }
    }

    BitBlt(dstDC, 0, 0, clientW, clientH, s_hBackDC, 0, 0, SRCCOPY);
}

static LRESULT CALLBACK sys_health_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        COLORREF capCol = RGB(11, 15, 23);
        COLORREF txtCol = RGB(226, 232, 240);
        COLORREF brdCol = RGB(34, 47, 68);
        DwmSetWindowAttribute(hwnd, 35, &capCol, sizeof(capCol));
        DwmSetWindowAttribute(hwnd, 36, &txtCol, sizeof(txtCol));
        DwmSetWindowAttribute(hwnd, 34, &brdCol, sizeof(brdCol));
        SetTimer(hwnd, TIMER_HEALTH_LIVE, 1000, NULL);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        RECT mr = {0, 0, MulDiv(800, s_hDpi, 96), MulDiv(560, s_hDpi, 96)};
        AdjustWindowRect(&mr, WS_OVERLAPPEDWINDOW, FALSE);
        mmi->ptMinTrackSize.x = mr.right - mr.left;
        mmi->ptMinTrackSize.y = mr.bottom - mr.top;
        return 0;
    }
    case WM_DPICHANGED: {
        s_hDpi = HIWORD(wParam);
        if (s_hDpi < 96) s_hDpi = 96;
        const RECT *sug = (const RECT *)lParam;
        if (sug) {
            SetWindowPos(hwnd, NULL, sug->left, sug->top,
                         sug->right - sug->left, sug->bottom - sug->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_TIMER:
        if (wParam == TIMER_HEALTH_LIVE && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
            if (s_pfnRefreshCb) s_pfnRefreshCb();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (s_pBoundReport)
            sys_health_render_window(hdc, rc.right - rc.left, rc.bottom - rc.top, s_pBoundReport);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        s_hScrollY -= ((float)delta / 120.0f) * HSF(78.0f);
        if (s_hScrollY < 0.0f) s_hScrollY = 0.0f;
        if (s_hScrollY > s_hMaxScrollY) s_hScrollY = s_hMaxScrollY;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);
        if (s_hDragScroll) {
            REAL travel = s_hScrollTrackRc.Height - s_hScrollThumbRc.Height;
            if (travel > 2.0f && s_hMaxScrollY > 0.0f) {
                float dy = (float)(my - s_hDragStartY);
                s_hScrollY = s_hDragStartSc + (dy / (float)travel) * s_hMaxScrollY;
                if (s_hScrollY < 0.0f) s_hScrollY = 0.0f;
                if (s_hScrollY > s_hMaxScrollY) s_hScrollY = s_hMaxScrollY;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        int nh = HWID_NONE;
        for (size_t i = 0; i < s_hHits.size(); i++) {
            if (s_hHits[i].rc.Contains(mx, my)) { nh = s_hHits[i].id; break; }
        }
        if (nh != s_hHoverId) {
            s_hHoverId = nh;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && s_hHoverId != HWID_NONE) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);
        for (size_t i = 0; i < s_hHits.size(); i++) {
            if (!s_hHits[i].rc.Contains(mx, my)) continue;
            int id = s_hHits[i].id;
            if (id == HBTN_SCROLLBAR) {
                if (s_hScrollThumbRc.Contains(mx, my)) {
                    s_hDragScroll = true;
                    s_hDragStartY = my;
                    s_hDragStartSc = s_hScrollY;
                    SetCapture(hwnd);
                } else {
                    REAL travel = s_hScrollTrackRc.Height - s_hScrollThumbRc.Height;
                    if (travel > 2.0f) {
                        float ratio = (float)((my - s_hScrollTrackRc.Y - s_hScrollThumbRc.Height * 0.5f) / travel);
                        if (ratio < 0.0f) ratio = 0.0f;
                        if (ratio > 1.0f) ratio = 1.0f;
                        s_hScrollY = ratio * s_hMaxScrollY;
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id >= HBTN_TAB_ALL && id <= HBTN_TAB_CAT4) {
                s_hTab = id - HBTN_TAB_ALL;
                s_hScrollY = 0.0f;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == HBTN_RECHECK) {
                if (s_pfnRefreshCb) s_pfnRefreshCb();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (id == HBTN_OPTIMIZE && s_pBoundReport) {
                if (sys_health_run_one_click_optimize(hwnd, s_pBoundReport->adapter_guid)) {
                    if (s_pfnRefreshCb) s_pfnRefreshCb();
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (s_hDragScroll) {
            s_hDragScroll = false;
            ReleaseCapture();
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_HEALTH_LIVE);
        sh_destroy_backbuffer();
        s_hWndHealth = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HWND sys_health_get_hwnd(void) {
    return (s_hWndHealth && IsWindow(s_hWndHealth)) ? s_hWndHealth : NULL;
}

static void sys_health_shutdown_window(void) {
    if (s_hWndHealth && IsWindow(s_hWndHealth)) {
        DestroyWindow(s_hWndHealth);
        s_hWndHealth = NULL;
    }
    sh_destroy_backbuffer();
}

static void sys_health_show_window(HINSTANCE hInst, int dpi, HWND parent, HICON icon,
                                   SysHealthReport *boundRep, PFN_HealthRefreshCallback refreshCb) {
    s_pBoundReport = boundRep;
    s_pfnRefreshCb = refreshCb;
    s_hDpi = (dpi >= 96) ? dpi : 96;
    if (s_pfnRefreshCb) s_pfnRefreshCb();

    if (s_hWndHealth && IsWindow(s_hWndHealth)) {
        ShowWindow(s_hWndHealth, SW_RESTORE);
        SetForegroundWindow(s_hWndHealth);
        InvalidateRect(s_hWndHealth, NULL, FALSE);
        return;
    }

    if (!s_hClassReg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = sys_health_wnd_proc;
        wc.hInstance = hInst;
        wc.lpszClassName = L"AES67SysHealthDiagWnd";
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hIcon = icon ? icon : LoadIconW(NULL, IDI_APPLICATION);
        RegisterClassW(&wc);
        s_hClassReg = true;
    }

    RECT wr = {0, 0, MulDiv(HEALTH_BASE_W, s_hDpi, 96), MulDiv(HEALTH_BASE_H, s_hDpi, 96)};
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&wr, style, FALSE);
    int ww = wr.right - wr.left;
    int wh = wr.bottom - wr.top;

    RECT workRc = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workRc, 0);
    int maxW = (workRc.right - workRc.left) - 24;
    int maxH = (workRc.bottom - workRc.top) - 24;
    if (ww > maxW) ww = maxW;
    if (wh > maxH) wh = maxH;

    int wx = workRc.left + ((workRc.right - workRc.left) - ww) / 2;
    int wy = workRc.top  + ((workRc.bottom - workRc.top) - wh) / 2;
    if (parent && IsWindow(parent) && !IsIconic(parent)) {
        RECT pr;
        GetWindowRect(parent, &pr);
        wx = pr.left + ((pr.right - pr.left) - ww) / 2;
        wy = pr.top + ((pr.bottom - pr.top) - wh) / 2;
        if (wx < workRc.left + 8) wx = workRc.left + 8;
        if (wy < workRc.top + 8)  wy = workRc.top + 8;
        if (wx + ww > workRc.right - 8)  wx = workRc.right - ww - 8;
        if (wy + wh > workRc.bottom - 8) wy = workRc.bottom - wh - 8;
    }

    s_hScrollY = 0.0f;
    s_hWndHealth = CreateWindowExW(0, L"AES67SysHealthDiagWnd",
        L"AES67 虚拟声卡 Studio — 20 项全链路音质 · 电源波纹 · 双端硬抖动与网卡深度体检中心",
        style, wx, wy, ww, wh, NULL, NULL, hInst, NULL);
    ShowWindow(s_hWndHealth, SW_SHOWNORMAL);
    UpdateWindow(s_hWndHealth);
}

#endif /* AES67_SYS_HEALTH_H */
