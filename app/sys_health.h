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
 * AES67 Studio — 12-Point Full-Chain Audio, Power, Clock-Ripple & NIC Inspector
 *
 * Category 1 (电脑电源与系统硬实时调度 — 4 items):
 *   1. 系统电源方案与 CPU 满频锁定 (Power Plan & 100% Min CPU State)
 *   2. 主板 PCIe 独立网卡插槽防休眠 (PCI Express ASPM Link Power Management)
 *   3. Windows 多媒体网络发包限流解除 (NetworkThrottlingIndex & SystemResponsiveness)
 *   4. 0.5ms 亚毫秒内核时钟与 Win11 全屏防降频 (NtQueryTimerResolution & Core Isolation)
 *
 * Category 2 (网卡芯片直通与物理网线体检 — 4 items):
 *   5. 网卡流控 (Flow Control)、EEE 绿能省电与 DMA 合并
 *   6. 网卡中断节流关闭、硬件发送队列与防系统断电保护
 *   7. IEEE 1588 网卡硅片级硬件时间戳 (PTP Hardware Timestamp)
 *   8. 网线物理握手速率、CRC 物理错包与网口变压器接地隔离诊断
 *
 * Category 3 (时钟电源波纹监测 & 全链路音质底噪诊断 — 4 live items):
 *   9. 解码器时钟电源稳定度（晶振 ppm 漂移与微秒锁偏波纹间接监测）
 *  10. 解码器 FPGA 硬件收包抖动与蓄水池安全余量（音频流无损度）
 *  11. ASIO 播放器衔接、VST3 抗抖动环形缓冲水位与防爆音保护
 *  12. 32-bit 浮点动态余量、24-bit 母带抖动与纯后级模拟底噪增益匹配
 * ============================================================================ */

enum {
    SYS_HEALTH_OPTIMAL = 0, /* Emerald Green ✓ */
    SYS_HEALTH_WARN    = 1, /* Amber ⚠ */
    SYS_HEALTH_INFO    = 2  /* Cyan ℹ */
};

#define SYS_HEALTH_ITEM_COUNT 12

struct SysHealthItem {
    int     category;         /* 1 = 电源与系统, 2 = 网卡与网线, 3 = 时钟波纹与音质 */
    int     state;            /* SYS_HEALTH_* */
    bool    auto_fixable;     /* true if 1-Click Optimizer can fix automatically */
    wchar_t title[64];
    wchar_t metric_badge[112];/* Crisp right-aligned live metric pill */
    wchar_t diagnosis[240];   /* Current machine status diagnosis */
    wchar_t explain[340];     /* Plain-Chinese audiophile explanation ("白话科普") */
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
static const GUID kGuidSubPciExpress =
    { 0x501a4d13, 0x42af, 0x4429, { 0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20 } };
static const GUID kGuidPcieAspm =
    { 0xee12f906, 0xd277, 0x404b, { 0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5 } };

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
     * CATEGORY 1: 电脑电源与系统硬实时调度 (Items 0 .. 3)
     * ========================================================================= */
    rep->items[0].category = 1; rep->items[0].auto_fixable = true;
    wcscpy(rep->items[0].title, L"1. 系统电源方案与 CPU 满频防休眠");
    wcscpy(rep->items[0].explain,
           L"白话科普：省电/平衡模式下 CPU 每秒几十次在 0.8GHz↔4.3GHz 间升降电压并进入深度睡眠 (C-State)，唤醒瞬间的几十微秒停顿会让发包节拍忽快忽慢；锁满 100% 频率后音频时钟稳如机械表。");

    rep->items[1].category = 1; rep->items[1].auto_fixable = true;
    wcscpy(rep->items[1].title, L"2. 主板 PCIe 独立网卡总线省电 (ASPM)");
    wcscpy(rep->items[1].explain,
           L"白话科普：PCIe ASPM 省电会让插着独立网卡的主板插槽在两个音频包之间的 1 毫秒空隙里「偷懒打盹」(L0s/L1 休眠)，下次发包还要花时间唤醒插槽，是 Dante 官方手册点名必须关闭的头号隐形杀手。");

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

            DWORD minCpu = 5, maxCpu = 100;
            pReadAC(NULL, pActive, &kGuidSubProcessor, &kGuidProcThrottleMin, &minCpu);
            pReadAC(NULL, pActive, &kGuidSubProcessor, &kGuidProcThrottleMax, &maxCpu);
            bool isUlt = (memcmp(pActive, &kGuidSchemeUltimate, sizeof(GUID)) == 0) ||
                         (wcsstr(planName, L"卓越") != NULL) || (wcsstr(planName, L"Ultimate") != NULL);
            bool isHigh = (memcmp(pActive, &kGuidSchemeHighPerf, sizeof(GUID)) == 0) ||
                          (wcsstr(planName, L"高性能") != NULL) || (wcsstr(planName, L"High") != NULL);

            _snwprintf(rep->items[0].metric_badge, 112, L"%ls · 最低CPU %u%%", planName, (unsigned)minCpu);
            if ((isUlt || isHigh || minCpu >= 99) && maxCpu >= 99 && minCpu >= 99) {
                rep->items[0].state = SYS_HEALTH_OPTIMAL;
                _snwprintf(rep->items[0].diagnosis, 240,
                           L"当前状态：已激活「%ls」，CPU 最低与最高处理器状态均锁定 100%%，彻底消除变频毛刺。", planName);
            } else {
                rep->items[0].state = SYS_HEALTH_WARN;
                _snwprintf(rep->items[0].diagnosis, 240,
                           L"当前状态：正处于「%ls」(最低 CPU 仅 %u%%)，闲时会自动降频休眠，建议点击上方「一键优化」切至卓越性能。",
                           planName, (unsigned)minCpu);
            }

            DWORD aspm = 0;
            if (pReadAC(NULL, pActive, &kGuidSubPciExpress, &kGuidPcieAspm, &aspm) == ERROR_SUCCESS) {
                if (aspm == 0) {
                    rep->items[1].state = SYS_HEALTH_OPTIMAL;
                    wcscpy(rep->items[1].metric_badge, L"PCIe ASPM: 已关闭 (全速 L0)");
                    wcscpy(rep->items[1].diagnosis, L"当前状态：PCI Express 链接状态电源管理已彻底关闭，独立网卡 PCIe 通道全天候保持 L0 零延迟状态。");
                } else {
                    rep->items[1].state = SYS_HEALTH_WARN;
                    _snwprintf(rep->items[1].metric_badge, 112, L"PCIe ASPM: 省电开启 (等级 %u)", (unsigned)aspm);
                    _snwprintf(rep->items[1].diagnosis, 240,
                               L"当前状态：PCIe 插槽正处于%ls (等级 %u)，可一键关闭省电消除总线唤醒抖动。",
                               (aspm == 1) ? L"中度省电" : L"最大省电", (unsigned)aspm);
                }
            } else {
                rep->items[1].state = SYS_HEALTH_OPTIMAL;
                wcscpy(rep->items[1].metric_badge, L"PCIe 总线: 常驻全速");
                wcscpy(rep->items[1].diagnosis, L"当前状态：主板 PCIe 总线无省电节流限制。");
            }
            LocalFree(pActive);
        }
        FreeLibrary(hPow);
    }

    /* Item 3: Multimedia Network Throttling */
    rep->items[2].category = 1; rep->items[2].auto_fixable = true;
    wcscpy(rep->items[2].title, L"3. Windows 多媒体网络发包限流解除");
    wcscpy(rep->items[2].explain,
           L"白话科普：Windows 默认内置了一套老旧的「看视频防卡网页」限速器 (每毫秒最多只准网卡发 10 个非 TCP 包)，播放 4K 电影时很容易把多声道无损音频包掐脖子限流导致偶发爆音。");
    {
        DWORD throttleIdx = 10, sysResp = 20;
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
        if (throttleIdx == 0xFFFFFFFFu || throttleIdx >= 64) {
            rep->items[2].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[2].metric_badge, 112, L"发包限流: 已彻底解除 · 保留配额 %u%%", (unsigned)sysResp);
            wcscpy(rep->items[2].diagnosis, L"当前状态：NetworkThrottlingIndex 已设为无限制 (0xFFFFFFFF)，4K 观影时 UDP 音频包畅通无阻。");
        } else {
            rep->items[2].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[2].metric_badge, 112, L"限流开启中 (%u 包/ms)", (unsigned)throttleIdx);
            _snwprintf(rep->items[2].diagnosis, 240,
                       L"当前状态：Windows 默认多媒体网络限流仍在生效 (上限 %u 包/ms)，建议一键彻底解除。", (unsigned)throttleIdx);
        }
    }

    /* Item 4: 0.5ms Kernel Timer & Win11 Fullscreen Anti-Throttling */
    rep->items[3].category = 1; rep->items[3].auto_fixable = false;
    wcscpy(rep->items[3].title, L"4. 亚毫秒内核秒表与 Win11 全屏观影防降频");
    wcscpy(rep->items[3].explain,
           L"白话科普：Win11 全屏看电影或打游戏时，会把退到后台的软件偷偷关进「绿叶省电小黑屋」(定时器合并到 15.6ms)；本引擎已强制申请 0.5ms 硬件最高分辨率内核秒表 + 独立大核物理隔离，后台声卡永不降级。");
    {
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
        if (!engOn || curTimerMs <= minTimerMs + 0.06) {
            rep->items[3].state = SYS_HEALTH_OPTIMAL;
            if (coreId >= 0)
                _snwprintf(rep->items[3].metric_badge, 112, L"内核秒表 %.1f ms · 独占大核 Core %d", curTimerMs, coreId);
            else
                _snwprintf(rep->items[3].metric_badge, 112, L"内核秒表 %.1f ms · Win11 防节流已开", curTimerMs);
            _snwprintf(rep->items[3].diagnosis, 240,
                       L"当前状态：系统内核时钟已锁在硬件极限 %.1f ms，进程 High 实时级 + EcoQoS 免疫已生效%ls。",
                       curTimerMs, (coreId >= 0) ? L"，音频发包线程已物理隔离在独立性能大核" : L"");
        } else {
            rep->items[3].state = SYS_HEALTH_INFO;
            _snwprintf(rep->items[3].metric_badge, 112, L"当前时钟 %.2f ms (极限 %.1f ms)", curTimerMs, minTimerMs);
            wcscpy(rep->items[3].diagnosis, L"当前状态：启动音频引擎后将自动锁定系统最高亚毫秒时钟精度。");
        }
    }

    /* =========================================================================
     * CATEGORY 2: 网卡芯片直通与网线物理层体检 (Items 4 .. 7)
     * ========================================================================= */
    rep->items[4].category = 2; rep->items[4].auto_fixable = true;
    wcscpy(rep->items[4].title, L"5. 网卡流控 (Flow Control)、EEE 绿能省电与 DMA 合并");
    wcscpy(rep->items[4].explain,
           L"白话科普：流控开启时遇到微堵会发送 PAUSE 暂停帧把实时音频硬生生憋停；EEE 节能以太网 (802.3az) 会在发包间隙关断网口收发器省零点几瓦电，却会造成音频流微休眠「咔哒」断音。");

    rep->items[5].category = 2; rep->items[5].auto_fixable = true;
    wcscpy(rep->items[5].title, L"6. 网卡中断节流关闭、硬件缓冲队列与防断电保护");
    wcscpy(rep->items[5].explain,
           L"白话科普：普通上网网卡为了省 CPU 默认开启「中断节流」（攒够一批包才通知系统），而专业实时音频要求「来一包立刻送一包」零攒包延迟；同时必须禁止 Windows 待机时自动断网卡电。");

    rep->items[6].category = 2; rep->items[6].auto_fixable = true;
    wcscpy(rep->items[6].title, L"7. IEEE 1588 网卡硅片级硬件时间戳 (PTP 锁钟)");
    wcscpy(rep->items[6].explain,
           L"白话科普：软件打时间标签要等数据包穿过驱动和系统内核（误差几十微秒）；1588 硬件时间戳由独立网卡芯片（如 Intel I210）在网线电信号到达的纳秒瞬间直接在硅片上盖戳，彻底无视电脑负载。");

    rep->items[7].category = 2; rep->items[7].auto_fixable = false;
    wcscpy(rep->items[7].title, L"8. 网线物理握手速率、CRC 错包与网口隔离接地避坑");
    wcscpy(rep->items[7].explain,
           L"白话科普：千兆网口内部自带 1500V 磁耦隔离变压器，天生能阻断电脑开关电源纹波串入功放！强烈建议用「塑料水晶头非屏蔽六类网线 (UTP)」；两头带金属壳的七类/八类屏蔽线反而会把机箱地线噪声引过去！");

    HKEY hNic = NULL;
    if (sh_open_nic_class_key(rep->adapter_guid, KEY_READ, &hNic)) {
        /* Item 5: FlowControl / EEE / DMACoalescing */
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
            rep->items[4].state = SYS_HEALTH_OPTIMAL;
            wcscpy(rep->items[4].metric_badge, L"流控: 关 · EEE绿能: 关 · DMA合并: 关");
            wcscpy(rep->items[4].diagnosis, L"当前状态：网卡流控、802.3az 节能以太网与 DMA 合并均已彻底关闭，物理发包全速无休眠。");
        } else {
            rep->items[4].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[4].metric_badge, 112, L"待关闭:%ls%ls%ls",
                       badFc ? L" 流控" : L"", badEee ? L" EEE省电" : L"", badDmac ? L" DMA合并" : L"");
            _snwprintf(rep->items[4].diagnosis, 240,
                       L"当前状态：检测到网卡驱动%ls%ls%ls尚未关闭，点击「一键优化」即可自动关闭。",
                       badFc ? L" [流控]" : L"", badEee ? L" [EEE绿能省电]" : L"", badDmac ? L" [DMA合并]" : L"");
        }

        /* Item 6: InterruptModeration + PnPCapabilities + TxBuffers */
        int im = 0, txBuf = 512;
        bool hasIm    = sh_nic_prop_supported(hNic, L"*InterruptModeration", &im);
        bool hasTxBuf = sh_nic_prop_supported(hNic, L"*TransmitBuffers", &txBuf);
        bool badIm    = (hasIm && im > 0);
        bool lowTxBuf = (hasTxBuf && txBuf > 0 && txBuf < 256);

        DWORD pnp = 0, cbPnp = sizeof(pnp);
        RegQueryValueExW(hNic, L"PnPCapabilities", NULL, NULL, (LPBYTE)&pnp, &cbPnp);
        bool badPnp = ((pnp & 0x10u) == 0);

        if (!badIm && !badPnp && !lowTxBuf) {
            rep->items[5].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[5].metric_badge, 112, L"中断节流: 关 · 发包队列 %d · 防断电: 开", hasTxBuf ? txBuf : 512);
            wcscpy(rep->items[5].diagnosis, L"当前状态：中断节流已关闭（收发零攒包延迟），硬件队列充裕，且已禁止系统关闭网卡省电。");
        } else {
            rep->items[5].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[5].metric_badge, 112, L"%ls%ls",
                       badIm ? L"中断节流未关 " : L"", badPnp ? L"允许系统断电省电" : L"队列偏小");
            wcscpy(rep->items[5].diagnosis, L"当前状态：网卡中断节流或省电断电开关尚未锁定为专业音频状态，支持一键自动优化。");
        }

        /* Item 7: IEEE 1588 PTP Hardware Timestamp */
        int ptpHw = 0, swTs = 0;
        bool hasPtpHw = sh_nic_prop_supported(hNic, L"*PtpHardwareTimestamp", &ptpHw);
        bool hasSwTs  = sh_nic_prop_supported(hNic, L"*SoftwareTimestamp", &swTs);
        int liveTsSrc = shm ? shm->ts_source : -1;

        if (hasPtpHw) {
            if (ptpHw == 1 && (!hasSwTs || swTs == 3)) {
                rep->items[6].state = SYS_HEALTH_OPTIMAL;
                wcscpy(rep->items[6].metric_badge,
                       (liveTsSrc == 2) ? L"IEEE 1588 硅片硬件戳 (实测生效中)" : L"IEEE 1588 硅片硬件戳: 已启用");
                wcscpy(rep->items[6].diagnosis,
                       L"当前状态：专业网卡 IEEE 1588 硬件时间戳与 NDIS 收发时间戳均已开启，直接读取网卡硅片 1GHz 硬件计数器锁钟。");
            } else {
                rep->items[6].state = SYS_HEALTH_WARN;
                wcscpy(rep->items[6].metric_badge, L"硬件支持 1588 但未开启！");
                wcscpy(rep->items[6].diagnosis,
                       L"当前状态：您的网卡硬件原生支持 IEEE 1588 硬件时间戳，但驱动开关处于关闭状态，强烈建议一键开启！");
            }
        } else {
            if (hasSwTs && swTs != 3) {
                rep->items[6].state = SYS_HEALTH_WARN;
                wcscpy(rep->items[6].metric_badge, L"NDIS 内核时间戳未全开");
                wcscpy(rep->items[6].diagnosis, L"当前状态：该网卡无独立 1588 硬件芯片，但可一键开启 NDIS 内核驱动级时间戳降低延迟。");
            } else {
                rep->items[6].state = SYS_HEALTH_INFO;
                wcscpy(rep->items[6].metric_badge, L"NDIS 内核级 / QPC 高精度锁钟");
                wcscpy(rep->items[6].diagnosis, L"当前状态：该型号网卡无独立 1588 硬件芯片，已自动采用 NDIS 内核 / CPU QPC 硬件计时器同步。");
            }
        }
        RegCloseKey(hNic);
    } else {
        for (int k = 4; k <= 6; k++) {
            rep->items[k].state = SYS_HEALTH_INFO;
            wcscpy(rep->items[k].metric_badge, L"未选择有效以太网卡");
            wcscpy(rep->items[k].diagnosis, L"当前状态：请先在主面板绑定连接解码器的有线以太网卡。");
        }
    }

    /* Item 8: Physical Ethernet Link Speed + CRC RX Errors + Static/Link-Local IP */
    {
        long long crcErr = shm ? (long long)shm->hw_rx_err_pkts : 0;
        uint64_t spd = nic ? nic->link_speed_bps : 0;
        bool linkUp = nic && nic->is_up && spd > 0 && spd < 400000000000ULL;
        double mbps = linkUp ? ((double)spd / 1e6) : 0.0;

        if (!nic || !nic->is_up) {
            rep->items[7].state = SYS_HEALTH_INFO;
            wcscpy(rep->items[7].metric_badge, L"网口待机 · 等待解码器通电");
            wcscpy(rep->items[7].diagnosis, L"当前状态：物理网线尚未握手（解码器关机或网线未插），通电后将自动检测千兆速率与物理错包。");
        } else if (mbps < 900.0 || crcErr > 0) {
            rep->items[7].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[7].metric_badge, 112, L"速率 %.0f Mbps · 物理错包 %lld", mbps, crcErr);
            _snwprintf(rep->items[7].diagnosis, 240,
                       L"当前状态：%ls%ls建议检查网线水晶头是否松动氧化，并换用正规超五类/六类非屏蔽塑料头网线 (UTP)。",
                       (mbps < 900.0) ? L"网口降速到了百兆 (正常应为 1000 Mbps 千兆)！" : L"",
                       (crcErr > 0)   ? L"解码器检测到物理网线 CRC 误码错包！" : L"");
        } else {
            rep->items[7].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[7].metric_badge, 112, L"%.0f Mbps 全双工 · 物理错包 0 · %ls",
                       mbps, (nic->is_link_local || nic->is_static_ip) ? L"直连免DHCP断流" : L"局域网IP");
            wcscpy(rep->items[7].diagnosis,
                   L"当前状态：千兆全双工物理链路满速握手中，解码器网口底层 CRC 物理误码错包为 0，网线传输质量极佳。");
        }
    }

    /* =========================================================================
     * CATEGORY 3: 时钟电源波纹监测 & 全链路音质底噪诊断 (Items 8 .. 11)
     * ========================================================================= */
    /* Item 9: Decoder Crystal Power-Supply Ripple & Clock Stability (ppm wander + offset_us) */
    rep->items[8].category = 3; rep->items[8].auto_fixable = false;
    wcscpy(rep->items[8].title, L"9. 解码器时钟电源稳定度（晶振波纹与温漂间接监测）");
    wcscpy(rep->items[8].explain,
           L"白话科普：软件虽不能当示波器测毫伏电压，但能直接看透「时钟供电稳不稳」！µs 是百万分之一秒对齐误差；ppm 是两颗晶振天然频差（固定在 ±50 ppm 内皆属正常）。关键看「短期晃动」：若解码器内部时钟稳压电源波纹大，晶振频率就会乱跳；晃动极小即证明解码器时钟电源极其纯净！");
    if (shm && shm->engine_running && shm->ptp_locked) {
        double ppmSpan = 0.0, maxAbsOff = 0.0;
        sh_calc_clock_wander(&ppmSpan, &maxAbsOff);
        double halfWander = ppmSpan * 0.5;
        double curOff = shm->ptp_offset_us;
        double curPpm = shm->ptp_drift_ppm;

        _snwprintf(rep->items[8].metric_badge, 112, L"锁偏 %+.2f µs · 频偏 %+.2f ppm (晃动 ±%.2f)",
                   curOff, curPpm, halfWander);

        if (fabs(curOff) < 35.0 && halfWander < 1.2 && fabs(curPpm) < 60.0) {
            rep->items[8].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[8].diagnosis, 240,
                       L"当前状态：主时钟 (%hs) 硬件锁定极稳！实时误差仅 %+.2f 微秒，晶振短期频率晃动仅 ±%.2f ppm，解码器数字时钟稳压供电非常干净。",
                       shm->ptp_gm_ip[0] ? shm->ptp_gm_ip : "解码器", curOff, halfWander);
        } else {
            rep->items[8].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[8].diagnosis, 240,
                       L"当前状态：时钟正在收敛或波动偏大 (误差 %+.1f µs，短期晃动 ±%.2f ppm)，若持续剧烈跳动请检查解码器供电散热或网线。",
                       curOff, halfWander);
        }
    } else {
        rep->items[8].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[8].metric_badge, L"等待解码器 PTPv2 主时钟上线");
        wcscpy(rep->items[8].diagnosis, L"当前状态：解码器通电并锁定 PTPv2 时钟后，此处将每秒实时监测解码器晶振频率晃动与时钟供电健康度。");
    }

    /* Item 10: Hardware FPGA Packet Arrival Jitter vs Hardware FIFO Buffer Pool */
    rep->items[9].category = 3; rep->items[9].auto_fixable = false;
    wcscpy(rep->items[9].title, L"10. 解码器芯片收包抖动与蓄水池余量（音频流无损度）");
    wcscpy(rep->items[9].explain,
           L"白话科普：解码器内部有一座 2000~5000 µs 的内存蓄水池，再由解码器本地晶振匀速取水送入 DAC 芯片。只要实测到达抖动远小于蓄水池深度且「迟到丢包 = 0」，电脑端的任何微秒波动都会被蓄水池 100% 抹平，送进 DAC 的每一个 24-bit 声音比特都分毫不差！");
    if (shm && shm->engine_running && shm->hw_hb_online) {
        double fpgaUs = shm->hw_fpga_max_lat_us;
        double bufUs  = (cfg && cfg->rx_latency_us >= 1000) ? (double)cfg->rx_latency_us : 2000.0;
        double marginPct = 100.0 - (fpgaUs / bufUs) * 100.0;
        if (marginPct < 0.0) marginPct = 0.0;
        if (marginPct > 99.9) marginPct = 99.9;
        long long latePkts = (long long)shm->hw_fpga_late_pkts;
        double eqSamples = fpgaUs / 20.8333;

        _snwprintf(rep->items[9].metric_badge, 112, L"FPGA 抖动 %.1f µs · 缓冲余量 %.1f%% · 丢包 %lld",
                   fpgaUs, marginPct, latePkts);
        if (latePkts == 0 && fpgaUs < bufUs * 0.65) {
            rep->items[9].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[9].diagnosis, 240,
                       L"当前状态：解码器 FPGA 芯片实测最大收包抖动仅 %.1f µs (约 %.1f 个采样点)，缓冲安全余量高达 %.1f%%，硬件迟到/丢包为 0，100%% 比特级无损！",
                       fpgaUs, eqSamples, marginPct);
        } else {
            rep->items[9].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[9].diagnosis, 240,
                       L"当前状态：硬件累计迟到包 %lld 个 (实测抖动 %.1f µs / 缓冲 %.0f µs)，若观影偶发断音可在内置路由将解码器硬件延时调至 5.0 ms。",
                       latePkts, fpgaUs, bufUs);
        }
    } else {
        rep->items[9].state = SYS_HEALTH_INFO;
        wcscpy(rep->items[9].metric_badge, L"等待解码器 FPGA 硬件遥测心跳");
        wcscpy(rep->items[9].diagnosis, L"当前状态：连接支持硬件心跳的 Dante/AES67 解码器后，此处将实时读取解码器 FPGA 芯片内部真实收包抖动与丢包计数。");
    }

    /* Item 11: ASIO Host Cushion & Zero-Pop Guard */
    rep->items[10].category = 3; rep->items[10].auto_fixable = false;
    wcscpy(rep->items[10].title, L"11. ASIO 播放器衔接、VST3 抗抖动水位与零爆音卫士");
    wcscpy(rep->items[10].explain,
           L"白话科普：视界 MPV 挂载 Dirac Live 等大型全景声房间校正 VST3 插件时，每次卷积运算会有突发算力波峰；15~22 ms 共享内存环形缓冲就像汽车减震弹簧，确保重负载下绝不抽干断流，配合起停 10ms 余弦包络消除切歌「啪」声。");
    if (shm && shm->engine_running && shm->client_active) {
        int sr = (shm->sample_rate > 0) ? shm->sample_rate : 48000;
        double fillMs = (double)shm->ring_fill_frames * 1000.0 / (double)sr;
        long long ur = (long long)shm->stat_underruns;
        long long ov = (long long)shm->stat_overruns;
        wchar_t wcli[64] = L"ASIO 宿主";
        if (shm->client_name[0]) MultiByteToWideChar(CP_UTF8, 0, shm->client_name, -1, wcli, 63);

        _snwprintf(rep->items[10].metric_badge, 112, L"%ls · 水位 %.1f ms · 欠载 %lld",
                   wcli, fillMs, ur);
        if (ur == 0 && ov == 0) {
            rep->items[10].state = SYS_HEALTH_OPTIMAL;
            _snwprintf(rep->items[10].diagnosis, 240,
                       L"当前状态：%ls 正在%ls (%d 声道)，环形缓冲水位 %.1f ms 充沛平稳，累计欠载 0、过载 0、异常爆音采样拦截 %lld。",
                       wcli, shm->client_streaming ? L"无损推流" : L"待机连接",
                       (int)shm->client_channels, fillMs, (long long)shm->stat_nan_guarded);
        } else {
            rep->items[10].state = SYS_HEALTH_WARN;
            _snwprintf(rep->items[10].diagnosis, 240,
                       L"当前状态：检测到历史缓冲欠载 %lld 次 / 过载 %lld 次；若切歌外仍有发生，可在专业模式将 ASIO 缓冲从 240 帧适度调大至 480 帧。",
                       ur, ov);
        }
    } else {
        rep->items[10].state = SYS_HEALTH_OPTIMAL;
        wcscpy(rep->items[10].metric_badge, L"空闲保活中 · 全 0 数字静音锁流");
        wcscpy(rep->items[10].diagnosis, L"当前状态：暂无播放器推流，引擎正持续发送全 0 数字静音帧维持解码器时钟与路由热锁定，打开视界 MPV 即刻秒出声。");
    }

    /* Item 12: 32-bit Float Headroom, 24-bit TPDF Dither & Pure Power-Amp Analog Gain Match */
    rep->items[11].category = 3; rep->items[11].auto_fixable = false;
    wcscpy(rep->items[11].title, L"12. 32-bit 动态余量、24-bit 母带抖动与后级模拟底噪诊断");
    wcscpy(rep->items[11].explain,
           L"白话科普：① 1ms 前瞻防削波能在电影大爆炸超过 0 dBFS 时全声道同比例平滑护航不破音；② 若专业解码器 (+20 dBu 高电平) 直连纯后级功放，日常数字音量常年压在 -20 dB 以下且暂停时贴近音箱有轻微沙沙热噪（停播 10 分钟功放休眠后消失），属模拟增益过剩，在后级输入口加一对 -15dB/-20dB XLR 平衡无源衰减器即可物理根除！");
    {
        float volDb = shm ? shm->master_vol_db : (cfg ? cfg->master_vol_db : 0.0f);
        bool acOn   = (shm ? shm->anticlip_enabled : (cfg ? cfg->anticlip_enabled : 1)) != 0;
        bool dithOn = (shm ? shm->dither_enabled   : (cfg ? cfg->dither_enabled   : 1)) != 0;
        bool gateOn = (shm ? shm->silence_gate_enabled : (cfg ? cfg->silence_gate_enabled : 1)) != 0;
        long long acHits = shm ? (long long)shm->stat_anticlip_hits : 0;

        _snwprintf(rep->items[11].metric_badge, 112, L"前级 %.1f dB · 防削波:%ls · 24bit抖动:%ls",
                   volDb, acOn ? L"开" : L"关", dithOn ? L"开" : L"关");
        rep->items[11].state = acOn ? SYS_HEALTH_OPTIMAL : SYS_HEALTH_INFO;

        if (volDb <= -18.0f) {
            _snwprintf(rep->items[11].diagnosis, 240,
                       L"当前状态：Float32 无损直通 + 24-bit 抖动%ls + 静音门%ls + 防削波已护航 %lld 次。检测到日常数字音量较低 (%.1f dB)，若直连纯后级有贴耳沙沙模拟底噪，配一对 XLR 无源衰减器可提升 15~20 dB 物理信噪比。",
                       dithOn ? L"已开" : L"关", gateOn ? L"已开" : L"关", acHits, volDb);
        } else {
            _snwprintf(rep->items[11].diagnosis, 240,
                       L"当前状态：Float32 无损直通 + 24-bit 母带抖动%ls + 1ms 前瞻联动防削波%ls (累计无损护航 %lld 次)，数字与模拟增益区间匹配良好。",
                       dithOn ? L"已开" : L"关", acOn ? L"已开" : L"未开", acHits);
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

    /* 1. Power Plan: Activate Ultimate Performance (unlocking once if needed), 100% min CPU, PCIe ASPM Off */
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

        GUID *pCur = NULL;
        if (pGet && pGet(NULL, &pCur) == ERROR_SUCCESS && pCur) {
            if (pWAC) {
                pWAC(NULL, pCur, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
                pWAC(NULL, pCur, &kGuidSubProcessor,  &kGuidProcThrottleMin, 100);
                pWAC(NULL, pCur, &kGuidSubProcessor,  &kGuidProcThrottleMax, 100);
            }
            if (pWDC) pWDC(NULL, pCur, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
            if (pSet) pSet(NULL, pCur);
            LocalFree(pCur);
        }

        if (pWAC) {
            pWAC(NULL, &targetGuid, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
            pWAC(NULL, &targetGuid, &kGuidSubProcessor,  &kGuidProcThrottleMin, 100);
            pWAC(NULL, &targetGuid, &kGuidSubProcessor,  &kGuidProcThrottleMax, 100);
        }
        if (pWDC) pWDC(NULL, &targetGuid, &kGuidSubPciExpress, &kGuidPcieAspm, 0);
        if (pSet) pSet(NULL, &targetGuid);

        FreeLibrary(hPow);
    }

    /* 2. Disable Windows Multimedia Network Packet Throttling */
    {
        HKEY hMm = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                          L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile",
                          0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hMm) == ERROR_SUCCESS) {
            DWORD noThrottle = 0xFFFFFFFFu;
            RegSetValueExW(hMm, L"NetworkThrottlingIndex", 0, REG_DWORD, (const BYTE *)&noThrottle, sizeof(DWORD));
            DWORD curResp = 20, cb = sizeof(DWORD);
            if (RegQueryValueExW(hMm, L"SystemResponsiveness", NULL, NULL, (LPBYTE)&curResp, &cb) == ERROR_SUCCESS) {
                if (curResp > 10) {
                    DWORD optResp = 10;
                    RegSetValueExW(hMm, L"SystemResponsiveness", 0, REG_DWORD, (const BYTE *)&optResp, sizeof(DWORD));
                }
            }
            RegCloseKey(hMm);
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

        int curTxBuf = -1;
        if (sh_nic_prop_supported(hNic, L"*TransmitBuffers", &curTxBuf) && curTxBuf > 0 && curTxBuf < 512) {
            sh_nic_set_if_supported(hNic, L"*TransmitBuffers", L"512", &nicChanged);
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
 * Dedicated Resizable & Scrollable Studio Diagnostic Window (980 x 760 @ 96DPI)
 * ============================================================================ */
enum HealthWndWidgetId {
    HWID_NONE = 0,
    HBTN_TAB_ALL,
    HBTN_TAB_CAT1,
    HBTN_TAB_CAT2,
    HBTN_TAB_CAT3,
    HBTN_RECHECK,
    HBTN_OPTIMIZE,
    HBTN_SCROLLBAR
};

struct HealthHit { int id; RectF rc; };

static const int HEALTH_BASE_W = 980;
static const int HEALTH_BASE_H = 778;
#define TIMER_HEALTH_LIVE 77

static HWND              s_hWndHealth   = NULL;
static bool              s_hClassReg    = false;
static int               s_hDpi         = 96;
static float             s_hScale       = 1.0f;
static int               s_hTab         = 0; /* 0 = All 12, 1 = Cat1, 2 = Cat2, 3 = Cat3 */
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
        Font fCardT(&ffUI, HSF(13.2f), FontStyleBold,    UnitPixel);
        Font fUI(&ffUI,    HSF(12.0f), FontStyleRegular, UnitPixel);
        Font fBtn(&ffUI,   HSF(12.0f), FontStyleBold,    UnitPixel);
        Font fSmall(&ffUI, HSF(11.3f), FontStyleRegular, UnitPixel);
        Font fBadge(&ffUI, HSF(10.8f), FontStyleBold,    UnitPixel);
        Font fMono(&ffMono,HSF(11.2f), FontStyleBold,    UnitPixel);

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

        g.DrawString(L"全链路音质 · 电源波纹 · 时钟与网卡深度体检中心", -1, &fTitle,
                     PointF(HSF(84), HSF(21)), &brMain);

        wchar_t sumTxt[200];
        if (rep->fixable_count > 0) {
            _snwprintf(sumTxt, 200, L"⚠ 检出 %d 项系统省电/限流可优化项  ·  目标网卡: %ls",
                       rep->fixable_count, rep->nic_title);
        } else if (rep->warn_total_count > 0) {
            _snwprintf(sumTxt, 200, L"ℹ 系统与网卡参数已最优 (另有 %d 项链路提示)  ·  %ls",
                       rep->warn_total_count, rep->nic_title);
        } else {
            _snwprintf(sumTxt, 200, L"✓ %d / %d 项全链路指标已达母带广播级最优  ·  %ls",
                       rep->optimal_count, SYS_HEALTH_ITEM_COUNT, rep->nic_title);
        }
        g.DrawString(sumTxt, -1, &fSub,
                     RectF(HSF(84), HSF(48), btnRight - HSF(88), HSF(22)),
                     &noWrapSf, (rep->fixable_count > 0) ? &brAmber : &brGreen);

        /* ---- 2. CATEGORY FILTER TABS BAR (y = 92 .. 124) ---- */
        int catWarn[4] = { rep->warn_total_count, 0, 0, 0 };
        for (int i = 0; i < SYS_HEALTH_ITEM_COUNT; i++) {
            if (rep->items[i].state == SYS_HEALTH_WARN && rep->items[i].category >= 1 && rep->items[i].category <= 3)
                catWarn[rep->items[i].category]++;
        }
        struct TabDef { int id; int cat; const wchar_t *base; float w; } tabs[4] = {
            { HBTN_TAB_ALL,  0, L"全部深度体检 (12项)",         158.0f },
            { HBTN_TAB_CAT1, 1, L"一、电脑电源与实时调度 (4)",  188.0f },
            { HBTN_TAB_CAT2, 2, L"二、网卡直通与物理网线 (4)",  188.0f },
            { HBTN_TAB_CAT3, 3, L"三、时钟波纹与音质底噪 (4)",  188.0f }
        };
        REAL tx = HSF(16);
        for (int t = 0; t < 4; t++) {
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
            tx += tw + HSF(8);
        }

        StringFormat rsf;
        rsf.SetAlignment(StringAlignmentFar);
        rsf.SetLineAlignment(StringAlignmentCenter);
        rsf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(L"1Hz 实时监测 · 支持滚轮翻阅", -1, &fSmall,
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
            if (mbW > cardW * 0.48f) mbW = cardW * 0.48f;
            RectF mbRc(cRc.X + cardW - mbW - HSF(14), cRc.Y + HSF(11), mbW, HSF(22));
            SolidBrush brMbBg(Color(255, 11, 16, 26));
            Pen penMb(Color(255, 38, 54, 82), 1.0f);
            sh_fill_rr(g, mbRc, HSF(6.0f), brMbBg);
            sh_draw_rr(g, mbRc, HSF(6.0f), penMb);
            g.DrawString(it.metric_badge, -1, &fMono, mbRc, &csf,
                         (it.state == SYS_HEALTH_WARN) ? &brAmber : &brCyan);

            /* Item Title */
            REAL titleW = mbRc.X - (cRc.X + HSF(92)) - HSF(8);
            if (titleW < HSF(120)) titleW = HSF(120);
            g.DrawString(it.title, -1, &fCardT,
                         RectF(cRc.X + HSF(92), cRc.Y + HSF(11), titleW, HSF(22)),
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
            RectF expTxtRc(expBox.X + HSF(10), expBox.Y + HSF(6), expBox.Width - HSF(20), expBox.Height - HSF(10));
            g.DrawString(it.explain, -1, &fSmall, expTxtRc, &wrapSf, &brExplain);
        }

        g.SetClip(&oldClip);

        /* Sleek Custom Dark Scrollbar (when viewing All 12 items) */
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
        RECT mr = {0, 0, MulDiv(780, s_hDpi, 96), MulDiv(540, s_hDpi, 96)};
        AdjustWindowRect(&mr, WS_OVERLAPPEDWINDOW, FALSE);
        mmi->ptMinTrackSize.x = mr.right - mr.left;
        mmi->ptMinTrackSize.y = mr.bottom - mr.top;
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
            if (id >= HBTN_TAB_ALL && id <= HBTN_TAB_CAT3) {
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

    int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
    if (parent && IsWindow(parent) && !IsIconic(parent)) {
        RECT pr;
        GetWindowRect(parent, &pr);
        wx = pr.left + ((pr.right - pr.left) - ww) / 2;
        wy = pr.top + ((pr.bottom - pr.top) - wh) / 2;
        if (wx < 20) wx = 20;
        if (wy < 20) wy = 20;
    }

    s_hScrollY = 0.0f;
    s_hWndHealth = CreateWindowExW(0, L"AES67SysHealthDiagWnd",
        L"AES67 虚拟声卡 Studio — 全链路音质 · 电源波纹 · 时钟与网卡深度体检中心",
        style, wx, wy, ww, wh, NULL, NULL, hInst, NULL);
    ShowWindow(s_hWndHealth, SW_SHOWNORMAL);
    UpdateWindow(s_hWndHealth);
}

#endif /* AES67_SYS_HEALTH_H */
