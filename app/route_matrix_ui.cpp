#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <gdiplus.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "route_matrix_ui.h"
#include "../core/aes67_dante_arc.h"

using namespace Gdiplus;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

#define WM_ROUTE_SYNC_DONE (WM_APP + 42)
#define IDC_REDIT_BASE     4100

enum RouteWidgetId {
    RWID_NONE = 0,
    RBTN_DEV_SWITCH,
    RBTN_REFRESH,
    RBTN_EXPORT_SDP,
    RBTN_ENABLE_HW_AES67,
    RBTN_OPEN_DC,
    RBTN_SEMANTIC_MATCH,
    RBTN_AUTO_INHERIT_APPLY,
    RBTN_FILL_1TO1,
    RBTN_CLEAR_ALL,
    RBTN_SAVE_BACKUP,
    RBTN_RESTORE_BACKUP,
    RBTN_LAT_1MS,
    RBTN_LAT_2MS,
    RBTN_LAT_5MS,
    RBTN_LAT_10MS,
    RBTN_APPLY_HARDWARE,
    RBTN_PAGE_0,
    RBTN_PAGE_1,
    RBTN_PAGE_2,
    RBTN_PAGE_3,
    RSEL_ROW_BASE = 200,   /* 200 .. 263: per-RX source selector pill */
    RPOP_UNBIND   = 400,
    RPOP_CH_BASE  = 500,   /* 500 .. 564: channel grid popover items (Ch 1..64) */
    RPOP_DEV_BASE = 700    /* 700 .. 707: multi-decoder selector items */
};

struct RHitZone {
    int   id;
    RectF rc;
};

struct REditSlot {
    HWND  hwnd;
    RectF pillRc;
    int   rxIdx;
};

static const int ROUTE_BASE_W = 944;
static const int ROUTE_BASE_H = 688;

static HINSTANCE          s_hInst = NULL;
static int                s_dpi = 96;
static float              s_uiScale = 1.0f;
static float              s_extraW  = 0.0f;
static float              s_extraH  = 0.0f;
static int                s_curEditFontH = 0;
static HWND               s_mainHwnd = NULL;
static HWND               s_hwnd = NULL;
static HICON              s_icon = NULL;
static Aes67Engine       *s_engine = NULL;
static const Aes67Config *s_cfg = NULL;
static HFONT              s_fontEdit = NULL;
static HBRUSH             s_brEditBg = NULL;
static bool               s_classReg = false;

static CRITICAL_SECTION   s_cs;
static bool               s_csInit = false;
static HANDLE             s_hSyncEvent = NULL;
static HANDLE             s_hSyncThread = NULL;
static volatile LONG      s_syncStop = 0;
static volatile LONG      s_syncPending = 0;
static uint64_t           s_lastPollMs = 0;

/* Shared synced state (protected by s_cs) */
static Aes67ArcDevice     s_dev;
static wchar_t            s_pcSpeakerLabel[AES67VSC_MAX_CHANNELS][32];
static int                s_aes67LockedCount = 0;
static int                s_danteLockedCount = 0;

/* Multi-decoder & Route Matrix Window UI state */
static Aes67ArcDevice     s_devList[AES67_ARC_MAX_DEVICES];
static int                s_devCount = 0;
static int                s_selDevIdx = 0;
static Aes67ArcDevice     s_uiDev;
static int                s_editMap[AES67_ARC_MAX_RX];
static bool               s_dirty = false;
static int                s_page = 0;
static REditSlot          s_edits[16];
static std::vector<RHitZone> s_hits;
static int                s_hoverId = RWID_NONE;
static std::wstring       s_statusMsg = L"支持任意 1–64 通道与局域网多台解码器直连路由、硬件缓冲延迟调节及标准 .SDP 导出";
static bool               s_statusOk = true;

/* Popover state (popMode: 0=none, 1=channel grid picker, 2=multi-device selector) */
static int                s_popMode = 0;
static int                s_popRxIdx = -1;
static RectF              s_popRect;
static std::vector<RHitZone> s_popHits;
static int                s_popHoverId = RWID_NONE;

static inline int RS(int px) { return (int)lroundf((float)px * s_uiScale); }
static inline REAL RSF(float px) { return (REAL)(px * s_uiScale); }

static void update_route_ui_scale(int clientW, int clientH) {
    if (clientW <= 0 || clientH <= 0) return;
    float sx = (float)clientW / (float)ROUTE_BASE_W;
    float sy = (float)clientH / (float)ROUTE_BASE_H;
    float sc = (sx < sy) ? sx : sy;
    if (sc < 0.45f) sc = 0.45f;
    s_uiScale = sc;
    s_extraW = ((float)clientW / sc) - (float)ROUTE_BASE_W;
    s_extraH = ((float)clientH / sc) - (float)ROUTE_BASE_H;
    if (s_extraW < 0.0f) s_extraW = 0.0f;
    if (s_extraH < 0.0f) s_extraH = 0.0f;
}

static std::wstring r_u8_to_w(const char *s) {
    if (!s || !s[0]) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

static void r_w_to_u8(const wchar_t *w, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!w || !w[0]) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    out[cap - 1] = '\0';
}

static void r_add_round(GraphicsPath &p, RectF r, REAL rad) {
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

static void r_fill_round(Graphics &g, RectF r, REAL rad, const Brush &br) {
    GraphicsPath p;
    r_add_round(p, r, rad);
    g.FillPath(&br, &p);
}

static void r_draw_round(Graphics &g, RectF r, REAL rad, const Pen &pen) {
    GraphicsPath p;
    r_add_round(p, r, rad);
    g.DrawPath(&pen, &p);
}

static void make_clean_speaker_short(const char *utf8_rx_name, wchar_t *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = L'\0';
    if (!utf8_rx_name || !utf8_rx_name[0]) return;
    const char *p = utf8_rx_name;
    while (*p >= '0' && *p <= '9') p++;
    while (*p == ' ' || *p == '-' || *p == '_' || *p == '.') p++;
    if (!*p) return;
    std::wstring w = r_u8_to_w(p);
    if ((int)w.size() > 5) w.resize(5);
    _snwprintf(out, (size_t)cap, L"%ls", w.c_str());
    out[cap - 1] = L'\0';
}

static void rebuild_speaker_lookup_locked(const Aes67ArcDevice *dev) {
    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++)
        s_pcSpeakerLabel[c][0] = L'\0';
    s_aes67LockedCount = 0;
    s_danteLockedCount = 0;

    if (!dev || !dev->online) return;

    for (int i = 0; i < dev->rx_count; i++) {
        const Aes67ArcChannel *ch = &dev->rx[i];
        int pc_ch = 0;
        if (ch->is_external_aes67) {
            if (ch->rx_status == 0x0101) s_aes67LockedCount++;
            if (ch->mapped_local_ch >= 1 && ch->mapped_local_ch <= AES67VSC_MAX_CHANNELS)
                pc_ch = ch->mapped_local_ch;
        } else if (ch->tx_channel[0]) {
            if (ch->rx_status == 0x0101) s_danteLockedCount++;
            int n = atoi(ch->tx_channel);
            if (n >= 1 && n <= AES67VSC_MAX_CHANNELS)
                pc_ch = n;
        }

        if (pc_ch >= 1 && pc_ch <= AES67VSC_MAX_CHANNELS) {
            wchar_t clean[32] = {0};
            make_clean_speaker_short(ch->rx_name, clean, 32);
            if (clean[0] && !s_pcSpeakerLabel[pc_ch - 1][0]) {
                _snwprintf(s_pcSpeakerLabel[pc_ch - 1], 32, L"%ls", clean);
            }
        }
    }
}

static bool query_primary_decoder_now(Aes67ArcDevice *out, bool full_discover,
                                      Aes67ArcDevice *list_out, int *list_cnt_out,
                                      const char *preferred_ip) {
    Aes67SapFlow flows[AES67VSC_MAX_FLOWS];
    char local_ip[64] = {0};
    int ch_pf = 8;
    int nflows = aes67_engine_get_flows(s_engine, flows, AES67VSC_MAX_FLOWS, local_ip, sizeof(local_ip), &ch_pf);
    if (!local_ip[0] && s_cfg && s_cfg->nic_ip[0] && _stricmp(s_cfg->nic_ip, "auto") != 0) {
        snprintf(local_ip, sizeof(local_ip), "%s", s_cfg->nic_ip);
    }

    char gm_ip[64] = {0};
    aes67_engine_get_decoder_ip(s_engine, gm_ip, sizeof(gm_ip));

    if (!full_discover) {
        const char *try_ip = (preferred_ip && preferred_ip[0]) ? preferred_ip : gm_ip;
        if (try_ip && try_ip[0]) {
            if (aes67_arc_query_device(local_ip, try_ip, AES67_ARC_DEFAULT_PORT,
                                       flows, nflows, ch_pf, out) == 0 && out->online) {
                return true;
            }
        }
    }

    Aes67ArcDevice devs[AES67_ARC_MAX_DEVICES];
    int found = aes67_arc_discover(local_ip, gm_ip, devs, AES67_ARC_MAX_DEVICES);
    if (list_out && list_cnt_out) {
        for (int i = 0; i < found; i++) {
            aes67_arc_query_device(local_ip, devs[i].ip, devs[i].arc_port,
                                   flows, nflows, ch_pf, &list_out[i]);
        }
        *list_cnt_out = found;
    }
    if (found > 0) {
        int pick = 0;
        if (preferred_ip && preferred_ip[0]) {
            for (int i = 0; i < found; i++) {
                if (strcmp(devs[i].ip, preferred_ip) == 0) { pick = i; break; }
            }
        }
        if (list_out && list_cnt_out) {
            *out = list_out[pick];
            return out->online != 0;
        }
        return aes67_arc_query_device(local_ip, devs[pick].ip, devs[pick].arc_port,
                                      flows, nflows, ch_pf, out) == 0 && out->online;
    }
    return false;
}

/* Persistent event-driven decoder sync worker:
 * Eliminates 22,000+ CreateThread/day handle & stack churn during 24/7 background tray operation! */
static DWORD WINAPI bg_sync_worker_loop(LPVOID) {
    while (!InterlockedCompareExchange(&s_syncStop, 0, 0)) {
        WaitForSingleObject(s_hSyncEvent, 2000);
        if (InterlockedCompareExchange(&s_syncStop, 0, 0)) break;
        if (InterlockedExchange(&s_syncPending, 0) == 0) continue;
        aes67_engine_shield_current_thread(s_engine);

        char cur_ip[32] = {0};
        if (s_csInit) {
            EnterCriticalSection(&s_cs);
            if (s_dev.online) snprintf(cur_ip, sizeof(cur_ip), "%s", s_dev.ip);
            LeaveCriticalSection(&s_cs);
        }

        Aes67ArcDevice tmp;
        memset(&tmp, 0, sizeof(tmp));
        bool ok = query_primary_decoder_now(&tmp, false, NULL, NULL, cur_ip);
        if (InterlockedCompareExchange(&s_syncStop, 0, 0)) break;

        if (s_csInit) {
            EnterCriticalSection(&s_cs);
            if (ok) {
                s_dev = tmp;
                rebuild_speaker_lookup_locked(&s_dev);
            } else {
                s_dev.online = 0;
            }
            LeaveCriticalSection(&s_cs);
        }

        if (s_mainHwnd && IsWindow(s_mainHwnd) && IsWindowVisible(s_mainHwnd) && !IsIconic(s_mainHwnd))
            InvalidateRect(s_mainHwnd, NULL, FALSE);
        if (s_hwnd && IsWindow(s_hwnd))
            PostMessageW(s_hwnd, WM_ROUTE_SYNC_DONE, ok ? 1 : 0, 0);
    }
    return 0;
}

void route_ui_init(HINSTANCE hInst, int dpi, HWND mainHwnd,
                   Aes67Engine *engine, const Aes67Config *cfg_ptr, HICON icon) {
    s_hInst = hInst;
    s_dpi = (dpi >= 96) ? dpi : 96;
    s_uiScale = (float)s_dpi / 96.0f;
    s_mainHwnd = mainHwnd;
    s_engine = engine;
    s_cfg = cfg_ptr;
    s_icon = icon;
    if (!s_csInit) {
        InitializeCriticalSection(&s_cs);
        s_csInit = true;
    }
    memset(&s_dev, 0, sizeof(s_dev));
    memset(&s_uiDev, 0, sizeof(s_uiDev));
    s_devCount = 0;
    s_selDevIdx = 0;
    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++)
        s_pcSpeakerLabel[c][0] = L'\0';

    s_curEditFontH = -RS(12);
    s_fontEdit = CreateFontW(s_curEditFontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    s_brEditBg = CreateSolidBrush(RGB(22, 32, 50));

    InterlockedExchange(&s_syncStop, 0);
    InterlockedExchange(&s_syncPending, 0);
    if (!s_hSyncEvent) s_hSyncEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!s_hSyncThread && s_hSyncEvent) {
        s_hSyncThread = CreateThread(NULL, 0, bg_sync_worker_loop, NULL, 0, NULL);
    }
}

void route_ui_shutdown(void) {
    if (s_hwnd && IsWindow(s_hwnd)) {
        DestroyWindow(s_hwnd);
        s_hwnd = NULL;
    }
    InterlockedExchange(&s_syncStop, 1);
    if (s_hSyncEvent) SetEvent(s_hSyncEvent);
    if (s_hSyncThread) {
        WaitForSingleObject(s_hSyncThread, 2500);
        CloseHandle(s_hSyncThread);
        s_hSyncThread = NULL;
    }
    if (s_hSyncEvent) {
        CloseHandle(s_hSyncEvent);
        s_hSyncEvent = NULL;
    }
    if (s_fontEdit) { DeleteObject(s_fontEdit); s_fontEdit = NULL; }
    if (s_brEditBg) { DeleteObject(s_brEditBg); s_brEditBg = NULL; }
    if (s_csInit) {
        DeleteCriticalSection(&s_cs);
        s_csInit = false;
    }
}

HWND route_ui_get_hwnd(void) {
    return (s_hwnd && IsWindow(s_hwnd)) ? s_hwnd : NULL;
}

void route_ui_trigger_bg_sync(bool force_now) {
    if (!s_csInit || !s_hSyncEvent) return;
    bool routeWndVis = (s_hwnd && IsWindow(s_hwnd) && IsWindowVisible(s_hwnd) && !IsIconic(s_hwnd));
    bool mainWndVis  = (s_mainHwnd && IsWindow(s_mainHwnd) && IsWindowVisible(s_mainHwnd) && !IsIconic(s_mainHwnd));
    if (!force_now && !routeWndVis && !mainWndVis) {
        /* Both windows hidden in tray: zero UDP 4440 queries to decoder MCU! */
        return;
    }
    uint64_t now = GetTickCount64();
    uint64_t minIntervalMs = routeWndVis ? 4000ULL : (s_dev.online ? 30000ULL : 6000ULL);
    if (!force_now && (now - s_lastPollMs) < minIntervalMs) return;
    s_lastPollMs = now;
    InterlockedExchange(&s_syncPending, 1);
    SetEvent(s_hSyncEvent);
}

void route_ui_get_speaker_label(int pc_ch_zero_based, wchar_t *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = L'\0';
    if (!s_csInit || pc_ch_zero_based < 0 || pc_ch_zero_based >= AES67VSC_MAX_CHANNELS) return;
    EnterCriticalSection(&s_cs);
    if (s_pcSpeakerLabel[pc_ch_zero_based][0]) {
        _snwprintf(out, (size_t)cap, L"%ls", s_pcSpeakerLabel[pc_ch_zero_based]);
        out[cap - 1] = L'\0';
    }
    LeaveCriticalSection(&s_cs);
}

void route_ui_get_active_decoder_ip(char *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = '\0';
    if (!s_csInit) return;
    EnterCriticalSection(&s_cs);
    if (s_dev.online && s_dev.ip[0]) {
        snprintf(out, (size_t)cap, "%s", s_dev.ip);
    }
    LeaveCriticalSection(&s_cs);
}

void route_ui_get_summary(wchar_t *out, int cap, int *out_aes67_locked, int *out_rx_total) {
    if (out && cap > 0) out[0] = L'\0';
    if (out_aes67_locked) *out_aes67_locked = 0;
    if (out_rx_total) *out_rx_total = 0;
    if (!s_csInit) return;

    EnterCriticalSection(&s_cs);
    if (s_dev.online && s_dev.rx_count > 0) {
        if (out_aes67_locked) *out_aes67_locked = s_aes67LockedCount;
        if (out_rx_total) *out_rx_total = s_dev.rx_count;
        if (out && cap > 0) {
            double hw_ms = (double)s_dev.hw_rx_latency_ns / 1e6;
            if (s_aes67LockedCount > 0) {
                _snwprintf(out, (size_t)cap, L"本机AES67已锁 %d/%d路 · 硬件缓冲 %.1fms",
                           s_aes67LockedCount, s_dev.rx_count, hw_ms);
            } else if (s_danteLockedCount > 0) {
                _snwprintf(out, (size_t)cap, L"当前绑于DVS (%d/%d) · 点「内置路由」一键接管",
                           s_danteLockedCount, s_dev.rx_count);
            } else {
                _snwprintf(out, (size_t)cap, L"%ls (%d路 · 缓冲 %.1fms)",
                           r_u8_to_w(s_dev.friendly_name).c_str(), s_dev.rx_count, hw_ms);
            }
            out[cap - 1] = L'\0';
        }
    }
    LeaveCriticalSection(&s_cs);
}

static void close_popover(void) {
    if (s_popMode == 0) return;
    s_popMode = 0;
    s_popRxIdx = -1;
    s_popHoverId = RWID_NONE;
    s_popHits.clear();
    for (int i = 0; i < 16; i++) {
        if (s_edits[i].hwnd && s_edits[i].rxIdx >= 0)
            ShowWindow(s_edits[i].hwnd, SW_SHOW);
    }
    if (s_hwnd) InvalidateRect(s_hwnd, NULL, FALSE);
}

static void hide_overlapping_edits(RectF popRc) {
    for (int i = 0; i < 16; i++) {
        if (s_edits[i].hwnd && s_edits[i].rxIdx >= 0) {
            if (popRc.IntersectsWith(s_edits[i].pillRc))
                ShowWindow(s_edits[i].hwnd, SW_HIDE);
        }
    }
}

static void sync_page_edits_from_uidev(void) {
    int baseIdx = s_page * 16;
    for (int slot = 0; slot < 16; slot++) {
        int rxIdx = baseIdx + slot;
        s_edits[slot].rxIdx = (s_uiDev.online && rxIdx < s_uiDev.rx_count) ? rxIdx : -1;
        if (!s_edits[slot].hwnd) continue;

        if (s_edits[slot].rxIdx >= 0) {
            std::wstring wname = r_u8_to_w(s_uiDev.rx[rxIdx].rx_name);
            SetWindowTextW(s_edits[slot].hwnd, wname.c_str());
            ShowWindow(s_edits[slot].hwnd, (s_popMode == 0) ? SW_SHOW : SW_HIDE);
        } else {
            SetWindowTextW(s_edits[slot].hwnd, L"");
            ShowWindow(s_edits[slot].hwnd, SW_HIDE);
        }
    }
}

static void load_edit_map_from_uidev(void) {
    for (int i = 0; i < AES67_ARC_MAX_RX; i++) s_editMap[i] = 0;
    if (!s_uiDev.online) return;
    for (int i = 0; i < s_uiDev.rx_count; i++) {
        const Aes67ArcChannel *ch = &s_uiDev.rx[i];
        if (ch->is_external_aes67 && ch->mapped_local_ch > 0) {
            s_editMap[i] = ch->mapped_local_ch;
        } else if (!ch->is_external_aes67 && ch->tx_channel[0] && ch->tx_device[0]) {
            s_editMap[i] = -1;
        } else {
            s_editMap[i] = 0;
        }
    }
    s_dirty = false;
}

static void refresh_route_window_sync(bool reset_edits, bool full_discover) {
    close_popover();
    const char *pref_ip = (s_uiDev.online && s_uiDev.ip[0]) ? s_uiDev.ip : NULL;
    Aes67ArcDevice fresh;
    bool ok = query_primary_decoder_now(&fresh, full_discover,
                                        full_discover ? s_devList : NULL,
                                        full_discover ? &s_devCount : NULL,
                                        pref_ip);
    if (ok && !full_discover && s_devCount == 0) {
        s_devList[0] = fresh;
        s_devCount = 1;
        s_selDevIdx = 0;
    } else if (ok && full_discover) {
        s_selDevIdx = 0;
        for (int i = 0; i < s_devCount; i++) {
            if (strcmp(s_devList[i].ip, fresh.ip) == 0) { s_selDevIdx = i; break; }
        }
    }

    if (s_csInit) {
        EnterCriticalSection(&s_cs);
        if (ok) {
            s_dev = fresh;
            rebuild_speaker_lookup_locked(&s_dev);
        } else {
            s_dev.online = 0;
        }
        LeaveCriticalSection(&s_cs);
    }
    if (ok) {
        s_uiDev = fresh;
        if (s_page * 16 >= s_uiDev.rx_count) s_page = 0;
        if (reset_edits || !s_dirty) {
            load_edit_map_from_uidev();
            sync_page_edits_from_uidev();
        }
    } else {
        s_uiDev.online = 0;
        sync_page_edits_from_uidev();
        s_statusMsg = L"⚠ 未检测到局域网 Dante/AES67 解码器（若是纯 RAVENNA/Q-SYS 设备，可点右上角「导出 .SDP」导入）";
        s_statusOk = false;
    }
    if (s_mainHwnd) InvalidateRect(s_mainHwnd, NULL, FALSE);
    if (s_hwnd) InvalidateRect(s_hwnd, NULL, FALSE);
}

static void apply_hardware_latency_us(uint32_t lat_us) {
    close_popover();
    if (!s_uiDev.online) return;
    char local_ip[64] = {0};
    aes67_engine_get_flows(s_engine, NULL, 0, local_ip, sizeof(local_ip), NULL);
    if (!local_ip[0] && s_cfg) snprintf(local_ip, sizeof(local_ip), "%s", s_cfg->nic_ip);

    char err[160] = {0};
    if (aes67_arc_set_hardware_latency(local_ip, &s_uiDev, lat_us, err, sizeof(err)) == 0) {
        Sleep(120);
        refresh_route_window_sync(false, false);
        wchar_t msg[180];
        _snwprintf(msg, 180, L"✓ 已将解码器硬件接收缓冲延迟修改并固化为 %.1f ms (ARC 0x1101)",
                   (double)s_uiDev.hw_rx_latency_ns / 1e6);
        s_statusMsg = msg;
        s_statusOk = true;
    } else {
        s_statusMsg = L"⚠ 修改硬件延迟失败: " + r_u8_to_w(err);
        s_statusOk = false;
    }
    InvalidateRect(s_hwnd, NULL, FALSE);
}

static void apply_changes_to_hardware(void) {
    close_popover();
    if (!s_uiDev.online || s_uiDev.rx_count <= 0) {
        s_statusMsg = L"⚠ 解码器未在线，无法写入路由";
        s_statusOk = false;
        InvalidateRect(s_hwnd, NULL, FALSE);
        return;
    }

    Aes67SapFlow flows[AES67VSC_MAX_FLOWS];
    char local_ip[64] = {0};
    int ch_pf = 8;
    int nflows = aes67_engine_get_flows(s_engine, flows, AES67VSC_MAX_FLOWS, local_ip, sizeof(local_ip), &ch_pf);
    if (nflows <= 0 || !local_ip[0]) {
        s_statusMsg = L"⚠ 请先在主界面启动本机 AES67 引擎，再写入路由";
        s_statusOk = false;
        InvalidateRect(s_hwnd, NULL, FALSE);
        return;
    }

    int renamed = 0;
    for (int slot = 0; slot < 16; slot++) {
        int rxIdx = s_edits[slot].rxIdx;
        if (rxIdx < 0 || !s_edits[slot].hwnd) continue;
        wchar_t wtxt[64] = {0};
        GetWindowTextW(s_edits[slot].hwnd, wtxt, 60);
        char u8[64] = {0};
        r_w_to_u8(wtxt, u8, sizeof(u8));
        if (u8[0] && strcmp(u8, s_uiDev.rx[rxIdx].rx_name) != 0) {
            if (aes67_arc_rename_rx_channel(local_ip, &s_uiDev, s_uiDev.rx[rxIdx].rx_id, u8) == 0) {
                snprintf(s_uiDev.rx[rxIdx].rx_name, sizeof(s_uiDev.rx[rxIdx].rx_name), "%s", u8);
                renamed++;
            }
        }
    }

    char err[160] = {0};
    if (aes67_arc_apply_local_routing(local_ip, &s_uiDev, flows, nflows, ch_pf,
                                      s_editMap, err, sizeof(err)) != 0) {
        s_statusMsg = L"⚠ 路由写入失败: " + r_u8_to_w(err);
        s_statusOk = false;
        InvalidateRect(s_hwnd, NULL, FALSE);
        return;
    }

    Sleep(450);
    refresh_route_window_sync(true, false);

    int expected_aes67 = 0;
    int confirmed_locked = 0;
    for (int i = 0; i < s_uiDev.rx_count; i++) {
        if (s_uiDev.rx[i].is_external_aes67 && s_uiDev.rx[i].mapped_local_ch > 0) {
            expected_aes67++;
            if (s_uiDev.rx[i].rx_status == 0x0101) confirmed_locked++;
        }
    }
    if (expected_aes67 > 0 && confirmed_locked < expected_aes67) {
        Sleep(350);
        refresh_route_window_sync(true, false);
        confirmed_locked = 0;
        for (int i = 0; i < s_uiDev.rx_count; i++) {
            if (s_uiDev.rx[i].is_external_aes67 && s_uiDev.rx[i].rx_status == 0x0101)
                confirmed_locked++;
        }
    }

    wchar_t msg[240];
    if (expected_aes67 > 0) {
        _snwprintf(msg, 240,
                   L"✓ 已写入解码器硬件并开启断电重连自愈看门狗！实测 %d / %d 路 AES67 组播已锁流%ls",
                   confirmed_locked, expected_aes67, renamed > 0 ? L" · 改名已生效" : L"");
    } else {
        _snwprintf(msg, 240, L"✓ 已更新解码器路由状态%ls", renamed > 0 ? L"及通道名称" : L"");
    }
    s_statusMsg = msg;
    s_statusOk = true;
    InvalidateRect(s_hwnd, NULL, FALSE);
}

static void open_channel_popover(int rxIdx, RectF anchorRc) {
    if (s_popMode == 1 && s_popRxIdx == rxIdx) {
        close_popover();
        return;
    }
    close_popover();
    if (!s_uiDev.online || rxIdx < 0 || rxIdx >= s_uiDev.rx_count) return;

    int maxCh = (s_cfg && s_cfg->num_channels >= 1) ? s_cfg->num_channels : 16;
    if (maxCh > AES67VSC_MAX_CHANNELS) maxCh = AES67VSC_MAX_CHANNELS;

    int cols = (maxCh <= 16) ? 4 : 8;
    int rows = (maxCh + cols - 1) / cols;
    REAL cellW = RSF(64.0f), cellH = RSF(28.0f), gap = RSF(6.0f), pad = RSF(12.0f), headH = RSF(34.0f);

    REAL popW = pad * 2.0f + (REAL)cols * cellW + (REAL)(cols - 1) * gap;
    REAL popH = pad + headH + (REAL)rows * cellH + (REAL)(rows - 1) * gap + pad;

    RECT crc;
    GetClientRect(s_hwnd, &crc);
    REAL px = anchorRc.X + anchorRc.Width - popW;
    if (px < RSF(16)) px = RSF(16);
    if (px + popW > (REAL)crc.right - RSF(16)) px = (REAL)crc.right - RSF(16) - popW;

    REAL py = anchorRc.Y + anchorRc.Height + RSF(5);
    if (py + popH > (REAL)crc.bottom - RSF(14)) {
        py = anchorRc.Y - popH - RSF(5);
        if (py < RSF(14)) py = RSF(14);
    }

    s_popMode = 1;
    s_popRxIdx = rxIdx;
    s_popRect = RectF(px, py, popW, popH);
    hide_overlapping_edits(s_popRect);
    SetFocus(s_hwnd);
    InvalidateRect(s_hwnd, NULL, FALSE);
}

static void open_device_popover(RectF anchorRc) {
    if (s_popMode == 2) {
        close_popover();
        return;
    }
    refresh_route_window_sync(false, true);
    if (s_devCount <= 0) return;

    REAL itemH = RSF(32.0f);
    REAL popW = (anchorRc.Width < RSF(320)) ? RSF(320) : anchorRc.Width;
    REAL popH = RSF(10.0f) + (REAL)s_devCount * itemH;

    s_popMode = 2;
    s_popRect = RectF(anchorRc.X, anchorRc.Y + anchorRc.Height + RSF(4), popW, popH);
    hide_overlapping_edits(s_popRect);
    SetFocus(s_hwnd);
    InvalidateRect(s_hwnd, NULL, FALSE);
}

static void draw_rbtn(Graphics &g, Font &font, int id, RectF rc, const wchar_t *txt,
                      Color bg, Color bgHov, Color brd, Color fg, REAL rad = 7.0f) {
    bool hov = (s_popMode == 0 && s_hoverId == id);
    SolidBrush br(hov ? bgHov : bg);
    r_fill_round(g, rc, RSF(rad), br);
    Pen pen(brd, 1.0f);
    r_draw_round(g, rc, RSF(rad), pen);

    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    SolidBrush tbr(fg);
    g.DrawString(txt, -1, &font, rc, &sf, &tbr);
    s_hits.push_back({id, rc});
}

static HDC     s_backDC     = NULL;
static HBITMAP s_backDib    = NULL;
static HGDIOBJ s_backOldBmp = NULL;
static int     s_backW      = 0;
static int     s_backH      = 0;

static void destroy_route_backbuffer(void) {
    if (s_backDC) {
        if (s_backOldBmp) { SelectObject(s_backDC, s_backOldBmp); s_backOldBmp = NULL; }
        DeleteDC(s_backDC);
        s_backDC = NULL;
    }
    if (s_backDib) {
        DeleteObject(s_backDib);
        s_backDib = NULL;
    }
    s_backW = 0;
    s_backH = 0;
}

static bool ensure_route_backbuffer(HDC refDC, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (s_backDC && s_backDib && s_backW == w && s_backH == h) return true;
    destroy_route_backbuffer();
    s_backDC = CreateCompatibleDC(refDC);
    if (!s_backDC) return false;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    s_backDib = CreateDIBSection(refDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!s_backDib) {
        DeleteDC(s_backDC);
        s_backDC = NULL;
        return false;
    }
    s_backOldBmp = SelectObject(s_backDC, s_backDib);
    s_backW = w;
    s_backH = h;
    return true;
}

static void render_route_window(HDC dstDC, int clientW, int clientH) {
    if (!ensure_route_backbuffer(dstDC, clientW, clientH)) return;

    {
        Graphics g(s_backDC);
        g.SetCompositingQuality(CompositingQualityHighSpeed);
        g.SetInterpolationMode(InterpolationModeLowQuality);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        s_hits.clear();
        g.Clear(Color(255, 11, 15, 23));

        FontFamily ffUI(L"Microsoft YaHei UI");
        FontFamily ffMono(L"Consolas");
        Font fTitle(&ffUI, RSF(15.0f), FontStyleBold, UnitPixel);
        Font fSub(&ffUI, RSF(11.3f), FontStyleRegular, UnitPixel);
        Font fSec(&ffUI, RSF(12.0f), FontStyleBold, UnitPixel);
        Font fUI(&ffUI, RSF(11.8f), FontStyleRegular, UnitPixel);
        Font fSmall(&ffUI, RSF(10.8f), FontStyleRegular, UnitPixel);
        Font fMono(&ffMono, RSF(11.5f), FontStyleBold, UnitPixel);

        SolidBrush brCard(Color(255, 17, 23, 35));
        Pen        penCard(Color(255, 34, 47, 68), 1.0f);
        SolidBrush brTextMain(Color(255, 241, 245, 249));
        SolidBrush brTextMuted(Color(255, 148, 163, 184));
        SolidBrush brCyan(Color(255, 56, 189, 248));
        SolidBrush brGreen(Color(255, 16, 185, 129));
        SolidBrush brAmber(Color(255, 245, 158, 11));

        StringFormat csf;
        csf.SetAlignment(StringAlignmentCenter);
        csf.SetLineAlignment(StringAlignmentCenter);

        StringFormat lsf;
        lsf.SetAlignment(StringAlignmentNear);
        lsf.SetLineAlignment(StringAlignmentCenter);
        lsf.SetTrimming(StringTrimmingEllipsisCharacter);
        lsf.SetFormatFlags(StringFormatFlagsNoWrap);

        Aes67Shm *shm = aes67_engine_shm(s_engine);

        /* =========================================================
         * 1. TOP HEADER & MULTI-DECODER BAR (y = 12..82)
         * ========================================================= */
        RectF rcHead(RSF(16), RSF(12), (REAL)clientW - RSF(32), RSF(70));
        LinearGradientBrush headGrad(PointF(rcHead.X, rcHead.Y),
                                     PointF(rcHead.X + rcHead.Width, rcHead.Y + rcHead.Height),
                                     Color(255, 20, 30, 48), Color(255, 15, 21, 33));
        r_fill_round(g, rcHead, RSF(11), headGrad);
        r_draw_round(g, rcHead, RSF(11), penCard);

        g.DrawString(L"解码器内置路由与硬件配置中心  ·  免安装 Dante Controller",
                     -1, &fTitle, PointF(RSF(28), RSF(19)), &brTextMain);

        /* Multi-decoder selector pill (stretches smoothly across extra horizontal width) */
        const float rew = s_extraW;
        const float reh = s_extraH;
        RectF devRc(RSF(28), RSF(46), RSF(488.0f + rew), RSF(28));
        bool devHov = (s_popMode == 0 && s_hoverId == RBTN_DEV_SWITCH) || (s_popMode == 2);
        SolidBrush brDev(devHov ? Color(255, 26, 40, 64) : Color(255, 22, 32, 50));
        Pen penDev((s_popMode == 2) ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86), 1.0f);
        r_fill_round(g, devRc, RSF(6.5f), brDev);
        r_draw_round(g, devRc, RSF(6.5f), penDev);

        wchar_t devSummary[180];
        if (s_uiDev.online) {
            int aesLock = 0;
            for (int i = 0; i < s_uiDev.rx_count; i++) {
                if (s_uiDev.rx[i].is_external_aes67 && s_uiDev.rx[i].rx_status == 0x0101) aesLock++;
            }
            char tmp[180];
            snprintf(tmp, sizeof(tmp), "当前设备: %s (%s · %d路接收 · AES67已锁 %d/%d)",
                     s_uiDev.friendly_name, s_uiDev.ip, s_uiDev.rx_count, aesLock, s_uiDev.rx_count);
            _snwprintf(devSummary, 180, L"%ls", r_u8_to_w(tmp).c_str());
        } else {
            wcscpy(devSummary, L"未发现解码器 — 点击此处重新扫描局域网多台 Dante/AES67 设备");
        }
        g.DrawString(devSummary, -1, &fUI,
                     RectF(devRc.X + RSF(10), devRc.Y, devRc.Width - RSF(28), devRc.Height),
                     &lsf, s_uiDev.online ? &brGreen : &brAmber);
        Pen dChev(Color(255, 148, 163, 184), RSF(1.5f));
        REAL dcx = devRc.X + devRc.Width - RSF(13), dcy = devRc.Y + devRc.Height * 0.5f;
        g.DrawLine(&dChev, dcx - RSF(3.5f), dcy - RSF(1.5f), dcx, dcy + RSF(2.0f));
        g.DrawLine(&dChev, dcx, dcy + RSF(2.0f), dcx + RSF(3.5f), dcy - RSF(1.5f));
        s_hits.push_back({RBTN_DEV_SWITCH, devRc});

        /* Top-right interoperability & refresh buttons */
        REAL rxRight = rcHead.X + rcHead.Width - RSF(12);
        draw_rbtn(g, fUI, RBTN_OPEN_DC, RectF(rxRight - RSF(72), RSF(46), RSF(72), RSF(28)),
                  L"官方 DC", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 48, 66, 94), Color(255, 186, 198, 216), 6.5f);
        rxRight -= RSF(79);

        draw_rbtn(g, fUI, RBTN_ENABLE_HW_AES67, RectF(rxRight - RSF(108), RSF(46), RSF(108), RSF(28)),
                  L"开启硬件AES67", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 48, 66, 94), Color(255, 186, 230, 253), 6.5f);
        rxRight -= RSF(115);

        draw_rbtn(g, fUI, RBTN_EXPORT_SDP, RectF(rxRight - RSF(92), RSF(46), RSF(92), RSF(28)),
                  L"导出 .SDP", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 56, 189, 248), Color(255, 224, 242, 254), 6.5f);
        rxRight -= RSF(99);

        draw_rbtn(g, fUI, RBTN_REFRESH, RectF(rxRight - RSF(82), RSF(46), RSF(82), RSF(28)),
                  L"刷新扫描", Color(255, 14, 116, 144), Color(255, 8, 145, 178),
                  Color(255, 56, 189, 248), Color(255, 255, 255, 255), 6.5f);

        /* Show live FPGA hardware arrival jitter badge on top-right row 1 */
        if (shm && shm->hw_hb_online) {
            char hbTxt[128];
            snprintf(hbTxt, sizeof(hbTxt), "FPGA实测抖动: %.1f us  ·  硬件迟到/丢包: %lld  ·  解码时钟: %+.1f ppm",
                     shm->hw_fpga_max_lat_us, (long long)shm->hw_fpga_late_pkts, shm->hw_clock_ppm);
            StringFormat rsf;
            rsf.SetAlignment(StringAlignmentFar);
            g.DrawString(r_u8_to_w(hbTxt).c_str(), -1, &fSmall,
                         RectF(RSF(440), RSF(21), (REAL)clientW - RSF(468), RSF(18)), &rsf, &brCyan);
        }

        /* =========================================================
         * 2. QUICK ROUTING & HARDWARE LATENCY TOOLBAR (y = 90..168, 2 compact rows)
         * ========================================================= */
        RectF rcBar(RSF(16), RSF(90), (REAL)clientW - RSF(32), RSF(76));
        r_fill_round(g, rcBar, RSF(10), brCard);
        r_draw_round(g, rcBar, RSF(10), penCard);

        /* Toolbar Row 1: Smart speaker-name semantic matching, inherited routing & backup */
        draw_rbtn(g, fSec, RBTN_SEMANTIC_MATCH,
                  RectF(RSF(26), RSF(98), RSF(186), RSF(28)),
                  L"★ 按音箱名智能绑定 (MPV)",
                  Color(255, 5, 150, 105), Color(255, 16, 185, 129),
                  Color(255, 52, 211, 153), Color(255, 255, 255, 255), 6.5f);

        draw_rbtn(g, fUI, RBTN_AUTO_INHERIT_APPLY,
                  RectF(RSF(218), RSF(98), RSF(152), RSF(28)),
                  L"⚡ 继承原通道号绑定",
                  Color(255, 14, 116, 144), Color(255, 8, 145, 178),
                  Color(255, 56, 189, 248), Color(255, 255, 255, 255), 6.5f);

        draw_rbtn(g, fUI, RBTN_FILL_1TO1,
                  RectF(RSF(376), RSF(98), RSF(86), RSF(28)),
                  L"1:1 顺序", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 48, 66, 94), Color(255, 226, 232, 240), 6.5f);

        draw_rbtn(g, fUI, RBTN_CLEAR_ALL,
                  RectF(RSF(468), RSF(98), RSF(76), RSF(28)),
                  L"全部置空", Color(255, 24, 34, 52), Color(255, 68, 30, 42),
                  Color(255, 48, 66, 94), Color(255, 203, 213, 225), 6.5f);

        draw_rbtn(g, fUI, RBTN_SAVE_BACKUP,
                  RectF(RSF(550), RSF(98), RSF(90), RSF(28)),
                  L"备份路由", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 48, 66, 94), Color(255, 226, 232, 240), 6.5f);

        bool hasBak = aes67_arc_has_backup(NULL, NULL, 0) != 0;
        draw_rbtn(g, fUI, RBTN_RESTORE_BACKUP,
                  RectF(RSF(646), RSF(98), RSF(136), RSF(28)),
                  hasBak ? L"还原备份(切回DVS)" : L"暂无本地备份",
                  hasBak ? Color(255, 30, 41, 66) : Color(255, 20, 27, 42),
                  Color(255, 45, 62, 98),
                  hasBak ? Color(255, 96, 165, 250) : Color(255, 38, 50, 72),
                  hasBak ? Color(255, 191, 219, 254) : Color(255, 100, 116, 139), 6.5f);

        /* Page selector for 1..64 RX channels */
        int totalPages = (s_uiDev.rx_count > 16) ? ((s_uiDev.rx_count + 15) / 16) : 1;
        if (totalPages > 1) {
            const wchar_t *plbls[] = {L"1-16", L"17-32", L"33-48", L"49-64"};
            REAL px = RSF(792.0f + rew);
            for (int p = 0; p < totalPages && p < 4; p++) {
                bool act = (s_page == p);
                draw_rbtn(g, fSmall, RBTN_PAGE_0 + p, RectF(px, RSF(99), RSF(29), RSF(26)),
                          plbls[p],
                          act ? Color(255, 14, 116, 144) : Color(255, 24, 34, 52),
                          Color(255, 8, 145, 178),
                          act ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86),
                          Color(255, 241, 245, 249), 5.0f);
                px += RSF(31);
            }
        } else {
            wchar_t chCntTxt[32];
            _snwprintf(chCntTxt, 32, L"设备物理输出: %d 路", s_uiDev.online ? s_uiDev.rx_count : 0);
            StringFormat rChSf;
            rChSf.SetAlignment(StringAlignmentFar);
            rChSf.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(chCntTxt, -1, &fSmall,
                         RectF(RSF(786), RSF(98), rcBar.X + rcBar.Width - RSF(800), RSF(28)),
                         &rChSf, &brTextMuted);
        }

        /* Toolbar Row 2: Direct Hardware RX Buffer Latency Control (ARC 0x1100 / 0x1101) */
        g.DrawString(L"解码器硬件接收缓冲延迟 (ARC直写闪存):",
                     -1, &fSmall, PointF(RSF(28), RSF(138)), &brTextMuted);

        struct LatOpt { int id; uint32_t ns; const wchar_t *lbl; REAL w; };
        LatOpt lats[] = {
            {RBTN_LAT_1MS,  1000000,  L"1.0 ms (极低延时)",   108.0f},
            {RBTN_LAT_2MS,  2000000,  L"2.0 ms (独享网卡推荐)", 128.0f},
            {RBTN_LAT_5MS,  5000000,  L"5.0 ms (交换机标准)", 114.0f},
            {RBTN_LAT_10MS, 10000000, L"10.0 ms (复杂网络)",  110.0f}
        };
        REAL lx = RSF(262);
        for (int i = 0; i < 4; i++) {
            REAL lw = RSF(lats[i].w);
            bool supported = !s_uiDev.online || (lats[i].ns >= s_uiDev.hw_min_latency_ns);
            bool active = s_uiDev.online &&
                          (s_uiDev.hw_rx_latency_ns >= lats[i].ns - 300000 &&
                           s_uiDev.hw_rx_latency_ns <= lats[i].ns + 300000);
            draw_rbtn(g, fSmall, lats[i].id, RectF(lx, RSF(133), lw, RSF(25)), lats[i].lbl,
                      active ? Color(255, 14, 116, 144) : Color(255, 22, 31, 47),
                      supported ? Color(255, 8, 145, 178) : Color(255, 22, 31, 47),
                      active ? Color(255, 56, 189, 248) : Color(255, 38, 52, 76),
                      supported ? (active ? Color(255, 255, 255, 255) : Color(255, 198, 210, 228))
                                : Color(255, 82, 96, 118), 5.5f);
            lx += lw + RSF(7);
        }
        StringFormat wdR;
        wdR.SetAlignment(StringAlignmentFar);
        g.DrawString(L"✓ 断电重连自愈已启用", -1, &fSmall,
                     RectF(RSF(748), RSF(138), rcBar.X + rcBar.Width - RSF(762), RSF(18)),
                     &wdR, &brGreen);

        /* =========================================================
         * 3. 2-COLUMN 16-CHANNEL ROUTING MATRIX (y = 176..618+reh)
         * ========================================================= */
        RectF rcMat(RSF(16), RSF(176), (REAL)clientW - RSF(32), RSF(444.0f + reh));
        r_fill_round(g, rcMat, RSF(12), brCard);
        r_draw_round(g, rcMat, RSF(12), penCard);

        REAL colW = (rcMat.Width - RSF(36)) * 0.5f;
        REAL colX[2] = { rcMat.X + RSF(12), rcMat.X + RSF(24) + colW };
        float colExtra = rew * 0.5f;
        float editLogicalW = 120.0f + colExtra * 0.45f;
        float selLogicalX  = 184.0f + colExtra * 0.45f;
        float selLogicalW  = 162.0f + colExtra * 0.55f;
        float stLogicalX   = 352.0f + colExtra;
        float rowStepLog   = 50.0f + (reh / 8.0f);

        for (int col = 0; col < 2; col++) {
            REAL cx = colX[col];
            g.DrawString(L"输出口",             -1, &fSmall, PointF(cx + RSF(6),   RSF(186)), &brCyan);
            g.DrawString(L"硬件通道名 (可编辑)", -1, &fSmall, PointF(cx + RSF(60),  RSF(186)), &brCyan);
            g.DrawString(L"订阅音源通道",       -1, &fSmall, PointF(cx + RSF(selLogicalX + 4.0f), RSF(186)), &brCyan);
            g.DrawString(L"锁流状态",           -1, &fSmall, PointF(cx + RSF(stLogicalX + 6.0f),  RSF(186)), &brCyan);
        }

        Pen divPen(Color(120, 34, 47, 68), 1.0f);
        g.DrawLine(&divPen, rcMat.X + rcMat.Width * 0.5f, RSF(186), rcMat.X + rcMat.Width * 0.5f, RSF(608.0f + reh));

        HWND focused = GetFocus();
        SolidBrush brRowBg(Color(255, 13, 19, 30));
        Pen        penRow(Color(255, 28, 39, 58), 1.0f);
        SolidBrush brEditPill(Color(255, 22, 32, 50));
        Pen        penEditIdle(Color(255, 42, 58, 86), 1.0f);
        Pen        penEditFocus(Color(255, 56, 189, 248), 1.5f);
        (void)editLogicalW;

        for (int slot = 0; slot < 16; slot++) {
            int rxIdx = s_edits[slot].rxIdx;
            if (rxIdx < 0 || !s_uiDev.online) continue;

            int col = slot / 8;
            int row = slot % 8;
            REAL cx = colX[col];
            REAL ry = RSF(208.0f + (float)row * rowStepLog);

            RectF rowRc(cx, ry, colW, RSF(42));
            r_fill_round(g, rowRc, RSF(8), brRowBg);
            r_draw_round(g, rowRc, RSF(8), penRow);

            const Aes67ArcChannel &ch = s_uiDev.rx[rxIdx];

            RectF badgeRc(cx + RSF(6), ry + RSF(7), RSF(48), RSF(28));
            SolidBrush brBadge(Color(255, 22, 33, 52));
            r_fill_round(g, badgeRc, RSF(6), brBadge);
            wchar_t rxLbl[16];
            _snwprintf(rxLbl, 16, L"RX %02u", (unsigned)ch.rx_id);
            g.DrawString(rxLbl, -1, &fMono, badgeRc, &csf, &brCyan);

            if (s_edits[slot].hwnd && IsWindowVisible(s_edits[slot].hwnd)) {
                r_fill_round(g, s_edits[slot].pillRc, RSF(6.5f), brEditPill);
                r_draw_round(g, s_edits[slot].pillRc, RSF(6.5f),
                             (focused == s_edits[slot].hwnd) ? penEditFocus : penEditIdle);
            }

            int selId = RSEL_ROW_BASE + rxIdx;
            RectF selRc(cx + RSF(selLogicalX), ry + RSF(7), RSF(selLogicalW), RSF(28));
            bool isOpen = (s_popMode == 1 && s_popRxIdx == rxIdx);
            bool isHov  = (s_popMode == 0 && s_hoverId == selId) || isOpen;

            int mv = s_editMap[rxIdx];
            wchar_t srcTxt[64];
            Color srcTxtCol(255, 241, 245, 249);
            Color selBg = isHov ? Color(255, 26, 40, 64) : Color(255, 22, 32, 50);
            Color selBrd = isOpen ? Color(255, 56, 189, 248)
                         : (isHov ? Color(255, 71, 112, 164) : Color(255, 42, 58, 86));

            if (mv > 0) {
                bool changed = !(ch.is_external_aes67 && ch.mapped_local_ch == mv);
                _snwprintf(srcTxt, 64, changed ? L"本机 AES67 Ch %02d *" : L"本机 AES67 Ch %02d", mv);
                srcTxtCol = changed ? Color(255, 253, 224, 71) : Color(255, 52, 211, 153);
                if (!isOpen && !isHov) selBrd = Color(255, 22, 101, 84);
            } else if (mv == -1) {
                char dstr[64];
                snprintf(dstr, sizeof(dstr), "原Dante: %s@%s", ch.tx_channel, ch.tx_device);
                _snwprintf(srcTxt, 64, L"%ls", r_u8_to_w(dstr).c_str());
                srcTxtCol = Color(255, 125, 211, 252);
            } else {
                wcscpy(srcTxt, L"未绑定 (静音)");
                srcTxtCol = Color(255, 148, 163, 184);
            }

            SolidBrush brSel(selBg);
            r_fill_round(g, selRc, RSF(6.5f), brSel);
            Pen penSel(selBrd, isOpen ? 1.5f : 1.0f);
            r_draw_round(g, selRc, RSF(6.5f), penSel);

            RectF stRc(selRc.X + RSF(8), selRc.Y, selRc.Width - RSF(24), selRc.Height);
            SolidBrush brSrcTxt(srcTxtCol);
            g.DrawString(srcTxt, -1, &fUI, stRc, &lsf, &brSrcTxt);

            REAL ax = selRc.X + selRc.Width - RSF(12);
            REAL ay = selRc.Y + selRc.Height * 0.5f;
            Pen chevPen(Color(255, 148, 163, 184), RSF(1.5f));
            g.DrawLine(&chevPen, ax - RSF(3.5f), ay - RSF(1.5f), ax, ay + RSF(2.0f));
            g.DrawLine(&chevPen, ax, ay + RSF(2.0f), ax + RSF(3.5f), ay - RSF(1.5f));
            s_hits.push_back({selId, selRc});

            RectF stBadge(cx + RSF(stLogicalX), ry + RSF(8), colW - RSF(stLogicalX + 6.0f), RSF(26));
            Color bBg, bFg;
            const wchar_t *bLbl = L"○ 空闲";
            if (ch.is_external_aes67 && ch.rx_status == 0x0101) {
                bBg = Color(45, 16, 185, 129);
                bFg = Color(255, 52, 211, 153);
                bLbl = L"● AES67锁";
            } else if (!ch.is_external_aes67 && ch.rx_status == 0x0101) {
                bBg = Color(45, 56, 189, 248);
                bFg = Color(255, 125, 211, 252);
                bLbl = L"● Dante锁";
            } else if (ch.sub_status != 0 || ch.is_external_aes67) {
                bBg = Color(45, 245, 158, 11);
                bFg = Color(255, 251, 191, 36);
                bLbl = L"● 待锁流";
            } else {
                bBg = Color(35, 51, 65, 85);
                bFg = Color(255, 100, 116, 139);
            }
            SolidBrush brStBg(bBg), brStFg(bFg);
            r_fill_round(g, stBadge, RSF(6), brStBg);
            g.DrawString(bLbl, -1, &fSmall, stBadge, &csf, &brStFg);
        }

        /* =========================================================
         * 4. BOTTOM STATUS & COMMIT BAR (y = 634+reh .. 670+reh)
         * ========================================================= */
        RectF msgRc(RSF(20), RSF(634.0f + reh), (REAL)clientW - RSF(248), RSF(36));
        g.DrawString(s_statusMsg.c_str(), -1, &fUI, msgRc, &lsf,
                     s_statusOk ? &brGreen : &brAmber);

        draw_rbtn(g, fSec, RBTN_APPLY_HARDWARE,
                  RectF((REAL)clientW - RSF(218), RSF(634.0f + reh), RSF(202), RSF(36)),
                  s_dirty ? L"保存并写入解码器 *" : L"保存路由与名称到解码器",
                  s_dirty ? Color(255, 2, 132, 199) : Color(255, 14, 116, 144),
                  Color(255, 14, 165, 233),
                  Color(255, 56, 189, 248), Color(255, 255, 255, 255), 8.0f);

        /* =========================================================
         * 5. FLOATING POPOVERS (Channel Grid OR Multi-Decoder List)
         * ========================================================= */
        s_popHits.clear();
        if (s_popMode == 1 && s_popRxIdx >= 0 && s_popRxIdx < s_uiDev.rx_count) {
            SolidBrush brSh(Color(145, 0, 0, 0));
            r_fill_round(g, RectF(s_popRect.X + RSF(3), s_popRect.Y + RSF(5),
                                  s_popRect.Width, s_popRect.Height), RSF(10), brSh);

            SolidBrush brPop(Color(255, 16, 24, 39));
            Pen penPop(Color(255, 56, 189, 248), 1.4f);
            r_fill_round(g, s_popRect, RSF(10), brPop);
            r_draw_round(g, s_popRect, RSF(10), penPop);

            REAL pad = RSF(12.0f);
            wchar_t ptitle[96];
            _snwprintf(ptitle, 96, L"为 RX %02u (%ls) 选择音源:",
                       (unsigned)s_uiDev.rx[s_popRxIdx].rx_id,
                       r_u8_to_w(s_uiDev.rx[s_popRxIdx].rx_name).c_str());
            g.DrawString(ptitle, -1, &fSec, PointF(s_popRect.X + pad, s_popRect.Y + RSF(11)), &brCyan);

            RectF unbRc(s_popRect.X + s_popRect.Width - pad - RSF(76), s_popRect.Y + RSF(8), RSF(76), RSF(24));
            bool unbHov = (s_popHoverId == RPOP_UNBIND);
            bool unbSel = (s_editMap[s_popRxIdx] == 0);
            SolidBrush brUnb(unbHov ? Color(255, 127, 29, 29) : (unbSel ? Color(255, 69, 26, 38) : Color(255, 28, 39, 58)));
            Pen penUnb(unbSel ? Color(255, 244, 63, 94) : Color(255, 51, 65, 85), 1.0f);
            r_fill_round(g, unbRc, RSF(5.5f), brUnb);
            r_draw_round(g, unbRc, RSF(5.5f), penUnb);
            g.DrawString(L"断开/静音", -1, &fSmall, unbRc, &csf, &brTextMain);
            s_popHits.push_back({RPOP_UNBIND, unbRc});

            int maxCh = (s_cfg && s_cfg->num_channels >= 1) ? s_cfg->num_channels : 16;
            if (maxCh > AES67VSC_MAX_CHANNELS) maxCh = AES67VSC_MAX_CHANNELS;
            int cols = (maxCh <= 16) ? 4 : 8;
            REAL cellW = RSF(64.0f), cellH = RSF(28.0f), gap = RSF(6.0f);
            REAL startY = s_popRect.Y + pad + RSF(34.0f);

            for (int c = 1; c <= maxCh; c++) {
                int r = (c - 1) / cols;
                int cl = (c - 1) % cols;
                RectF cRc(s_popRect.X + pad + (REAL)cl * (cellW + gap),
                          startY + (REAL)r * (cellH + gap), cellW, cellH);
                int cid = RPOP_CH_BASE + c;
                bool isSel = (s_editMap[s_popRxIdx] == c);
                bool isHov = (s_popHoverId == cid);

                Color cBg = isSel ? Color(255, 5, 150, 105)
                          : (isHov ? Color(255, 30, 58, 95) : Color(255, 24, 35, 54));
                Color cBrd = isSel ? Color(255, 52, 211, 153)
                           : (isHov ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86));
                SolidBrush brCell(cBg);
                Pen penCell(cBrd, 1.0f);
                r_fill_round(g, cRc, RSF(6.0f), brCell);
                r_draw_round(g, cRc, RSF(6.0f), penCell);

                wchar_t clbl[16];
                _snwprintf(clbl, 16, L"Ch %02d", c);
                g.DrawString(clbl, -1, &fMono, cRc, &csf, &brTextMain);
                s_popHits.push_back({cid, cRc});
            }
        } else if (s_popMode == 2 && s_devCount > 0) {
            SolidBrush brSh(Color(145, 0, 0, 0));
            r_fill_round(g, RectF(s_popRect.X + RSF(3), s_popRect.Y + RSF(5),
                                  s_popRect.Width, s_popRect.Height), RSF(9), brSh);
            SolidBrush brPop(Color(255, 18, 26, 42));
            Pen penPop(Color(255, 56, 189, 248), 1.3f);
            r_fill_round(g, s_popRect, RSF(9), brPop);
            r_draw_round(g, s_popRect, RSF(9), penPop);

            REAL itemH = RSF(32.0f);
            for (int i = 0; i < s_devCount; i++) {
                RectF iRc(s_popRect.X + RSF(5), s_popRect.Y + RSF(5) + (REAL)i * itemH,
                          s_popRect.Width - RSF(10), itemH);
                int did = RPOP_DEV_BASE + i;
                bool isSel = (i == s_selDevIdx);
                bool isHov = (s_popHoverId == did);
                if (isHov || isSel) {
                    SolidBrush brHi(isHov ? Color(255, 30, 58, 95) : Color(255, 23, 38, 62));
                    r_fill_round(g, iRc, RSF(6), brHi);
                }
                char dline[160];
                snprintf(dline, sizeof(dline), "%s  ·  %s:%u  (%d路接收 · 缓冲 %.1fms)",
                         s_devList[i].friendly_name, s_devList[i].ip, (unsigned)s_devList[i].arc_port,
                         s_devList[i].rx_count, (double)s_devList[i].hw_rx_latency_ns / 1e6);
                g.DrawString(r_u8_to_w(dline).c_str(), -1, &fUI,
                             RectF(iRc.X + RSF(12), iRc.Y, iRc.Width - RSF(18), iRc.Height),
                             &lsf, isSel ? &brGreen : &brTextMain);
                s_popHits.push_back({did, iRc});
            }
        }
    }

    BitBlt(dstDC, 0, 0, clientW, clientH, s_backDC, 0, 0, SRCCOPY);
}

static void layout_route_edits(HWND hwnd) {
    RECT crc;
    GetClientRect(hwnd, &crc);
    int cw = crc.right - crc.left;
    int ch = crc.bottom - crc.top;
    if (cw <= 0 || ch <= 0) return;

    REAL matW = (REAL)cw - RSF(32);
    REAL colW = (matW - RSF(36)) * 0.5f;
    REAL colX[2] = { RSF(28), RSF(40) + colW };
    float colExtra = s_extraW * 0.5f;
    float editLogicalW = 120.0f + colExtra * 0.45f;
    float rowStepLog = 50.0f + (s_extraH / 8.0f);

    int wantFontH = -RS(12);
    if (wantFontH > -8) wantFontH = -8;
    if (wantFontH != s_curEditFontH) {
        HFONT nf = CreateFontW(wantFontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        if (nf) {
            HFONT oldF = s_fontEdit;
            s_fontEdit = nf;
            s_curEditFontH = wantFontH;
            for (int i = 0; i < 16; i++) {
                if (s_edits[i].hwnd) SendMessageW(s_edits[i].hwnd, WM_SETFONT, (WPARAM)s_fontEdit, FALSE);
            }
            if (oldF) DeleteObject(oldF);
        }
    }

    int editH = RS(18);
    int padX  = RS(7);
    HDWP hdwp = BeginDeferWindowPos(16);
    for (int slot = 0; slot < 16; slot++) {
        int col = slot / 8;
        int row = slot % 8;
        REAL px = colX[col] + RSF(58);
        REAL py = RSF(208.0f + (float)row * rowStepLog) + RSF(7);
        REAL pw = RSF(editLogicalW);
        REAL ph = RSF(28);
        s_edits[slot].pillRc = RectF(px, py, pw, ph);
        if (s_edits[slot].hwnd) {
            int ex = (int)lroundf(px) + padX;
            int ew = (int)lroundf(pw) - padX * 2;
            if (ew < 20) ew = 20;
            int ey = (int)lroundf(py) + ((int)lroundf(ph) - editH) / 2 + 1;
            if (hdwp) {
                hdwp = DeferWindowPos(hdwp, s_edits[slot].hwnd, NULL,
                                      ex, ey, ew, editH, SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                MoveWindow(s_edits[slot].hwnd, ex, ey, ew, editH, FALSE);
            }
        }
    }
    if (hdwp) EndDeferWindowPos(hdwp);
}

static void create_route_edits(HWND hwnd) {
    RECT crc;
    GetClientRect(hwnd, &crc);
    update_route_ui_scale(crc.right - crc.left, crc.bottom - crc.top);

    for (int slot = 0; slot < 16; slot++) {
        s_edits[slot].rxIdx = -1;
        HWND hw = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            0, 0, 80, 18,
            hwnd, (HMENU)(uintptr_t)(IDC_REDIT_BASE + slot), s_hInst, NULL);
        SendMessageW(hw, WM_SETFONT, (WPARAM)s_fontEdit, TRUE);
        s_edits[slot].hwnd = hw;
    }
    layout_route_edits(hwnd);
}

static void open_official_dc(HWND hwnd) {
    const wchar_t *cands[] = {
        L"C:\\Program Files\\Audinate\\Dante Controller\\DanteController.exe",
        L"C:\\Program Files (x86)\\Audinate\\Dante Controller\\DanteController.exe"
    };
    for (int i = 0; i < 2; i++) {
        if (GetFileAttributesW(cands[i]) != INVALID_FILE_ATTRIBUTES) {
            ShellExecuteW(hwnd, L"open", cands[i], NULL, NULL, SW_SHOWNORMAL);
            return;
        }
    }
    MessageBoxW(hwnd, L"本机未安装官方 Dante Controller（使用当前内置路由矩阵即可完成全部路由与延迟管理）。",
                L"内置路由矩阵", MB_ICONINFORMATION);
}

static void handle_route_btn(HWND hwnd, int id, RectF rc) {
    if (id >= RSEL_ROW_BASE && id < RSEL_ROW_BASE + AES67_ARC_MAX_RX) {
        open_channel_popover(id - RSEL_ROW_BASE, rc);
        return;
    }
    if (id == RBTN_DEV_SWITCH) {
        open_device_popover(rc);
        return;
    }

    int maxCh = (s_cfg && s_cfg->num_channels >= 1) ? s_cfg->num_channels : 16;
    switch (id) {
    case RBTN_REFRESH:
        refresh_route_window_sync(true, true);
        if (s_uiDev.online) {
            wchar_t msg[160];
            _snwprintf(msg, 160, L"✓ 已扫描局域网发现 %d 台解码器，并同步最新通道与硬件缓冲状态",
                       s_devCount > 0 ? s_devCount : 1);
            s_statusMsg = msg;
            s_statusOk = true;
        }
        break;

    case RBTN_EXPORT_SDP: {
        Aes67SapFlow flows[AES67VSC_MAX_FLOWS];
        char local_ip[64] = {0};
        int ch_pf = 8;
        int nflows = aes67_engine_get_flows(s_engine, flows, AES67VSC_MAX_FLOWS, local_ip, sizeof(local_ip), &ch_pf);
        Aes67Shm *shm = aes67_engine_shm(s_engine);
        char out_dir[MAX_PATH] = {0};
        int cnt = aes67_export_sdp_files(local_ip, flows, nflows,
                                         (shm && shm->ptp_gm_id[0]) ? shm->ptp_gm_id : NULL,
                                         s_cfg ? s_cfg->ptp_domain : 0,
                                         out_dir, sizeof(out_dir));
        if (cnt > 0) {
            std::wstring wdir = r_u8_to_w(out_dir);
            ShellExecuteW(hwnd, L"open", wdir.c_str(), NULL, NULL, SW_SHOWNORMAL);
            s_statusMsg = L"✓ 已导出标准 AES67 .SDP 描述文件（可直接导入 RAVENNA / Q-SYS / Merging / PipeWire 设备）";
            s_statusOk = true;
        } else {
            s_statusMsg = L"⚠ 请先启动本机 AES67 引擎后再导出 .SDP 文件";
            s_statusOk = false;
        }
        break;
    }

    case RBTN_ENABLE_HW_AES67: {
        Aes67Shm *shm = aes67_engine_shm(s_engine);
        if (!s_uiDev.online || !shm || !shm->hw_hb_online) {
            MessageBoxW(hwnd, L"需要先收到解码器在线心跳 (UDP 8708) 获取设备硬件 MAC 后才能下发 AES67 模式指令。",
                        L"开启硬件 AES67 模式", MB_ICONINFORMATION);
            break;
        }
        int ans = MessageBoxW(hwnd,
            L"即将向当前解码器发送「开启硬件 AES67 RTP 模式并重启解码器」指令 (ConMon 0x1006)。\n\n"
            L"注意：如果您的解码器已经开启了 AES67（已能锁流），无需重复执行。\n"
            L"重启过程约需 5 秒（请确保纯后级功放处于安全音量）。是否继续？",
            L"开启解码器硬件 AES67 模式", MB_YESNO | MB_ICONQUESTION);
        if (ans == IDYES) {
            char local_ip[64] = {0};
            aes67_engine_get_flows(s_engine, NULL, 0, local_ip, sizeof(local_ip), NULL);
            uint8_t mac[6];
            memcpy(mac, (const void *)shm->hw_mac, 6);
            if (aes67_conmon_enable_aes67(local_ip, s_uiDev.ip, mac, 1, 1) == 0) {
                s_statusMsg = L"✓ 已下发开启硬件 AES67 及重启指令，请等待约 5–8 秒解码器自动重新上线锁流";
                s_statusOk = true;
            }
        }
        break;
    }

    case RBTN_OPEN_DC:
        open_official_dc(hwnd);
        break;

    case RBTN_LAT_1MS:  apply_hardware_latency_us(1000);  return;
    case RBTN_LAT_2MS:  apply_hardware_latency_us(2000);  return;
    case RBTN_LAT_5MS:  apply_hardware_latency_us(5000);  return;
    case RBTN_LAT_10MS: apply_hardware_latency_us(10000); return;

    case RBTN_SEMANTIC_MATCH:
        if (!s_uiDev.online) refresh_route_window_sync(true, false);
        if (s_uiDev.online) {
            int matched = aes67_arc_build_semantic_map(&s_uiDev, maxCh, s_editMap);
            s_dirty = true;
            apply_changes_to_hardware();
            if (s_statusOk && matched > 0) {
                wchar_t extra[96];
                _snwprintf(extra, 96, L" (已按标准 SMPTE/视界MPV 声道序智能识别 %d 只音箱)", matched);
                s_statusMsg += extra;
            }
        }
        break;

    case RBTN_AUTO_INHERIT_APPLY:
        if (!s_uiDev.online) refresh_route_window_sync(true, false);
        if (s_uiDev.online) {
            aes67_arc_build_inherited_map(&s_uiDev, maxCh, s_editMap);
            s_dirty = true;
            apply_changes_to_hardware();
        }
        break;

    case RBTN_FILL_1TO1:
        if (s_uiDev.online) {
            for (int i = 0; i < s_uiDev.rx_count; i++) {
                int ch = (int)s_uiDev.rx[i].rx_id;
                s_editMap[i] = (ch <= maxCh) ? ch : 0;
            }
            s_dirty = true;
            s_statusMsg = L"已按 1:1 顺序填入，点击右下角「保存并写入解码器」生效";
            s_statusOk = true;
        }
        break;

    case RBTN_CLEAR_ALL:
        if (s_uiDev.online) {
            for (int i = 0; i < s_uiDev.rx_count; i++) s_editMap[i] = 0;
            s_dirty = true;
            s_statusMsg = L"已全部置空，点击右下角「保存并写入解码器」即可解除全部订阅";
            s_statusOk = true;
        }
        break;

    case RBTN_SAVE_BACKUP:
        if (s_uiDev.online && aes67_arc_save_backup(&s_uiDev, NULL) == 0) {
            char sum[128] = {0};
            aes67_arc_has_backup(NULL, sum, sizeof(sum));
            s_statusMsg = L"✓ 已备份当前解码器硬件路由: " + r_u8_to_w(sum);
            s_statusOk = true;
        }
        break;

    case RBTN_RESTORE_BACKUP:
        if (s_uiDev.online && aes67_arc_has_backup(NULL, NULL, 0)) {
            Aes67SapFlow flows[AES67VSC_MAX_FLOWS];
            char local_ip[64] = {0};
            int ch_pf = 8;
            int nflows = aes67_engine_get_flows(s_engine, flows, AES67VSC_MAX_FLOWS, local_ip, sizeof(local_ip), &ch_pf);
            if (!local_ip[0] && s_cfg) snprintf(local_ip, sizeof(local_ip), "%s", s_cfg->nic_ip);
            char err[160] = {0};
            if (aes67_arc_restore_backup(local_ip, &s_uiDev, flows, nflows, ch_pf, NULL, err, sizeof(err)) == 0) {
                Sleep(400);
                refresh_route_window_sync(true, false);
                s_statusMsg = L"✓ 已一键还原备份路由到解码器硬件！";
                s_statusOk = true;
            } else {
                s_statusMsg = L"⚠ 还原备份失败: " + r_u8_to_w(err);
                s_statusOk = false;
            }
        }
        break;

    case RBTN_APPLY_HARDWARE:
        apply_changes_to_hardware();
        break;

    case RBTN_PAGE_0:
    case RBTN_PAGE_1:
    case RBTN_PAGE_2:
    case RBTN_PAGE_3:
        s_page = id - RBTN_PAGE_0;
        sync_page_edits_from_uidev();
        break;

    default:
        break;
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static LRESULT CALLBACK route_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        COLORREF capCol = RGB(11, 15, 23);
        COLORREF txtCol = RGB(226, 232, 240);
        COLORREF brdCol = RGB(34, 47, 68);
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &capCol, sizeof(capCol));
        DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR,    &txtCol, sizeof(txtCol));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR,  &brdCol, sizeof(brdCol));

        create_route_edits(hwnd);
        refresh_route_window_sync(true, true);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        RECT mr = {0, 0, MulDiv(700, s_dpi, 96), MulDiv(510, s_dpi, 96)};
        AdjustWindowRect(&mr, WS_OVERLAPPEDWINDOW, FALSE);
        mmi->ptMinTrackSize.x = mr.right - mr.left;
        mmi->ptMinTrackSize.y = mr.bottom - mr.top;
        return 0;
    }

    case WM_DPICHANGED: {
        s_dpi = HIWORD(wParam);
        if (s_dpi < 96) s_dpi = 96;
        const RECT *sug = (const RECT *)lParam;
        if (sug) {
            SetWindowPos(hwnd, NULL, sug->left, sug->top,
                         sug->right - sug->left, sug->bottom - sug->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
            close_popover();
            update_route_ui_scale(LOWORD(lParam), HIWORD(lParam));
            layout_route_edits(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, RGB(241, 245, 249));
        SetBkColor(hdc, RGB(22, 32, 50));
        return (LRESULT)s_brEditBg;
    }

    case WM_ROUTE_SYNC_DONE:
        if (!s_dirty && s_popMode == 0) {
            EnterCriticalSection(&s_cs);
            if (s_dev.online && (!s_uiDev.online || strcmp(s_dev.ip, s_uiDev.ip) == 0))
                s_uiDev = s_dev;
            LeaveCriticalSection(&s_cs);
            load_edit_map_from_uidev();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        render_route_window(hdc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);

        if (s_popMode != 0) {
            int nh = RWID_NONE;
            for (size_t i = 0; i < s_popHits.size(); i++) {
                if (s_popHits[i].rc.Contains(mx, my)) { nh = s_popHits[i].id; break; }
            }
            if (nh != s_popHoverId) {
                s_popHoverId = nh;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        int nh = RWID_NONE;
        for (size_t i = 0; i < s_hits.size(); i++) {
            if (s_hits[i].rc.Contains(mx, my)) { nh = s_hits[i].id; break; }
        }
        if (nh != s_hoverId) {
            s_hoverId = nh;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            if ((s_popMode != 0 && s_popHoverId != RWID_NONE) ||
                (s_popMode == 0 && s_hoverId != RWID_NONE)) {
                SetCursor(LoadCursorW(NULL, IDC_HAND));
                return TRUE;
            }
        }
        break;

    case WM_LBUTTONDOWN: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);

        if (s_popMode != 0) {
            for (size_t i = 0; i < s_popHits.size(); i++) {
                if (s_popHits[i].rc.Contains(mx, my)) {
                    int pid = s_popHits[i].id;
                    if (s_popMode == 1) {
                        if (pid == RPOP_UNBIND) {
                            s_editMap[s_popRxIdx] = 0;
                            s_dirty = true;
                        } else if (pid > RPOP_CH_BASE && pid <= RPOP_CH_BASE + AES67VSC_MAX_CHANNELS) {
                            s_editMap[s_popRxIdx] = pid - RPOP_CH_BASE;
                            s_dirty = true;
                        }
                    } else if (s_popMode == 2 && pid >= RPOP_DEV_BASE) {
                        int didx = pid - RPOP_DEV_BASE;
                        if (didx >= 0 && didx < s_devCount) {
                            s_selDevIdx = didx;
                            s_uiDev = s_devList[didx];
                            s_page = 0;
                            load_edit_map_from_uidev();
                        }
                    }
                    close_popover();
                    sync_page_edits_from_uidev();
                    return 0;
                }
            }
            close_popover();
            return 0;
        }

        for (int i = 0; i < 16; i++) {
            if (s_edits[i].hwnd && s_edits[i].rxIdx >= 0 && s_edits[i].pillRc.Contains(mx, my)) {
                SetFocus(s_edits[i].hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
        }

        for (size_t i = 0; i < s_hits.size(); i++) {
            if (s_hits[i].rc.Contains(mx, my)) {
                handle_route_btn(hwnd, s_hits[i].id, s_hits[i].rc);
                return 0;
            }
        }

        SetFocus(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_COMMAND: {
        int code = HIWORD(wParam);
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            if (code == EN_SETFOCUS && s_popMode != 0) close_popover();
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (code == EN_CHANGE) {
            int slot = LOWORD(wParam) - IDC_REDIT_BASE;
            if (slot >= 0 && slot < 16 && s_edits[slot].rxIdx >= 0 && GetFocus() == s_edits[slot].hwnd) {
                s_dirty = true;
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return 0;
    }

    case WM_CLOSE:
        close_popover();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        for (int i = 0; i < 16; i++) {
            s_edits[i].hwnd = NULL;
            s_edits[i].rxIdx = -1;
        }
        destroy_route_backbuffer();
        s_hwnd = NULL;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void route_ui_show_window(HWND parent) {
    if (s_hwnd && IsWindow(s_hwnd)) {
        ShowWindow(s_hwnd, SW_RESTORE);
        SetForegroundWindow(s_hwnd);
        return;
    }

    if (!s_classReg) {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = route_wnd_proc;
        wc.hInstance = s_hInst;
        wc.lpszClassName = L"AES67BuiltInRouteMatrixWnd";
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hIcon = s_icon ? s_icon : LoadIconW(NULL, IDI_APPLICATION);
        RegisterClassW(&wc);
        s_classReg = true;
    }

    s_uiScale = (float)s_dpi / 96.0f;
    RECT wr = {0, 0, MulDiv(ROUTE_BASE_W, s_dpi, 96), MulDiv(ROUTE_BASE_H, s_dpi, 96)};
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&wr, style, FALSE);

    int ww = wr.right - wr.left;
    int wh = wr.bottom - wr.top;
    int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
    if (parent && IsWindow(parent)) {
        RECT pr;
        GetWindowRect(parent, &pr);
        wx = pr.left + ((pr.right - pr.left) - ww) / 2;
        wy = pr.top + ((pr.bottom - pr.top) - wh) / 2;
    }

    s_hwnd = CreateWindowExW(0, L"AES67BuiltInRouteMatrixWnd",
                             L"AES67 虚拟声卡 Studio  ·  内置解码器路由与硬件配置中心",
                             style, wx, wy, ww, wh,
                             parent, NULL, s_hInst, NULL);
    ShowWindow(s_hwnd, SW_SHOWNORMAL);
    UpdateWindow(s_hwnd);
}

int route_ui_cli_action(Aes67Engine *engine, const Aes67Config *cfg,
                        int route_mode, int set_hw_lat_us,
                        char *report_out, int report_cap) {
    Aes67SapFlow flows[AES67VSC_MAX_FLOWS];
    char local_ip[64] = {0};
    int ch_pf = 8;
    int nflows = aes67_engine_get_flows(engine, flows, AES67VSC_MAX_FLOWS, local_ip, sizeof(local_ip), &ch_pf);
    if (!local_ip[0] && cfg) snprintf(local_ip, sizeof(local_ip), "%s", cfg->nic_ip);

    char gm_ip[64] = {0};
    aes67_engine_get_decoder_ip(engine, gm_ip, sizeof(gm_ip));

    Aes67ArcDevice devs[4];
    int found = aes67_arc_discover(local_ip, gm_ip, devs, 4);
    if (found <= 0) {
        if (report_out && report_cap > 0)
            snprintf(report_out, (size_t)report_cap, "FAIL: no ARC decoder discovered on %s", local_ip);
        return -1;
    }

    Aes67ArcDevice dev;
    if (aes67_arc_query_device(local_ip, devs[0].ip, devs[0].arc_port, flows, nflows, ch_pf, &dev) != 0) {
        if (report_out && report_cap > 0)
            snprintf(report_out, (size_t)report_cap, "FAIL: cannot query decoder %s", devs[0].ip);
        return -1;
    }

    char err[160] = {0};
    int semantic_matched = 0;
    if (set_hw_lat_us > 0) {
        if (aes67_arc_set_hardware_latency(local_ip, &dev, (uint32_t)set_hw_lat_us, err, sizeof(err)) != 0) {
            if (report_out && report_cap > 0)
                snprintf(report_out, (size_t)report_cap, "FAIL set_lat: %s", err);
            return -1;
        }
    } else if (route_mode == 1) {
        if (aes67_arc_restore_backup(local_ip, &dev, flows, nflows, ch_pf, NULL, err, sizeof(err)) != 0) {
            if (report_out && report_cap > 0)
                snprintf(report_out, (size_t)report_cap, "FAIL restore: %s", err);
            return -1;
        }
    } else if (route_mode == 2) {
        int map[AES67_ARC_MAX_RX] = {0};
        semantic_matched = aes67_arc_build_semantic_map(&dev, cfg ? cfg->num_channels : 16, map);
        if (aes67_arc_apply_local_routing(local_ip, &dev, flows, nflows, ch_pf, map, err, sizeof(err)) != 0) {
            if (report_out && report_cap > 0)
                snprintf(report_out, (size_t)report_cap, "FAIL semantic apply: %s", err);
            return -1;
        }
    } else {
        int map[AES67_ARC_MAX_RX] = {0};
        aes67_arc_build_inherited_map(&dev, cfg ? cfg->num_channels : 16, map);
        if (aes67_arc_apply_local_routing(local_ip, &dev, flows, nflows, ch_pf, map, err, sizeof(err)) != 0) {
            if (report_out && report_cap > 0)
                snprintf(report_out, (size_t)report_cap, "FAIL apply: %s", err);
            return -1;
        }
    }

    Sleep(600);
    Aes67ArcDevice after;
    if (aes67_arc_query_device(local_ip, dev.ip, dev.arc_port, flows, nflows, ch_pf, &after) != 0) {
        if (report_out && report_cap > 0)
            snprintf(report_out, (size_t)report_cap, "FAIL readback");
        return -1;
    }

    int aes_lock = 0, dan_lock = 0;
    for (int i = 0; i < after.rx_count; i++) {
        if (after.rx[i].rx_status == 0x0101) {
            if (after.rx[i].is_external_aes67) aes_lock++;
            else dan_lock++;
        }
    }
    if (report_out && report_cap > 0) {
        snprintf(report_out, (size_t)report_cap,
                 "OK dev=%s ip=%s rx=%d aes67_locked=%d dante_locked=%d semantic=%d hw_lat_us=%u min_lat_us=%u",
                 after.friendly_name, after.ip, after.rx_count, aes_lock, dan_lock, semantic_matched,
                 (unsigned)(after.hw_rx_latency_ns / 1000u),
                 (unsigned)(after.hw_min_latency_ns / 1000u));
    }
    return 0;
}
