#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "../core/aes67_api.h"
#include "../core/aes67_config.h"
#include "../core/aes67_engine.h"
#include "../include/asio_abi.h"
#include "../include/shm_protocol.h"
#include "route_matrix_ui.h"
#include "sys_health.h"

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

#define WM_TRAYICON       (WM_APP + 1)
#define TIMER_UI_REFRESH  1
#define TIMER_AUTO_ROUTER 2

#define STUDIO_VER_WSTR   L"v3.9.2"

#define ID_TRAY_SHOW      1001
#define ID_TRAY_TOGGLE    1002
#define ID_TRAY_MUTE      1007
#define ID_TRAY_DANTE     1003
#define ID_TRAY_WEB       1004
#define ID_TRAY_AUTORUN   1005
#define ID_TRAY_EXIT      1006
#define ID_TRAY_PRO_MODE  1008
#define ID_TRAY_ABOUT     1009
#define ID_TRAY_HEALTH    1010

/* Borderless inset text inputs */
#define IDC_EDT_CH        2012
#define IDC_EDT_CHFLOW    2013
#define IDC_EDT_BUF       2016
#define IDC_EDT_STREAM    2018
#define IDC_EDT_MCAST     2019
#define IDC_EDT_PORT      2020
#define IDC_EDT_DOMAIN    2021

/* Custom canvas interactive widget IDs */
enum CanvasWidgetId {
    CWID_NONE = 0,
    /* Buttons */
    CBTN_START_STOP,
    CBTN_REG_ASIO,
    CBTN_UNREG_ASIO,
    CBTN_DANTE_CTRL,
    CBTN_DECODER_WEB,
    CBTN_REFRESH_NIC,
    CBTN_APPLY,
    CBTN_RESET_STATS,
    CBTN_AUTO_TOUR,
    CBTN_STOP_TONE,
    CBTN_VOL_MUTE,
    CBTN_VOL_DIM,
    CBTN_TOGGLE_PRO,
    CBTN_ABOUT,
    CBTN_ABOUT_CLOSE,
    CBTN_ABOUT_GITHUB,
    CBTN_SYS_HEALTH,
    CBTN_HEALTH_CLOSE,
    CBTN_HEALTH_RECHECK,
    CBTN_HEALTH_OPTIMIZE,
    CSLIDER_MASTER_VOL,
    /* Toggles */
    CTOG_AUTORUN,
    CTOG_AUTOENGINE,
    CTOG_PINCORE,
    CTOG_DITHER,
    CTOG_SILENCE_GATE,
    CTOG_ANTICLIP,
    CTOG_MEDIA_KEYS,
    /* Universal Channel Layout Quick Presets */
    CPRESET_2,
    CPRESET_6,
    CPRESET_8,
    CPRESET_10,
    CPRESET_12,
    CPRESET_16,
    CPRESET_24,
    CPRESET_32,
    CPRESET_64,
    /* Custom GDI+ rounded dropdown selectors (replaces ugly Win32 grey COMBOBOX!) */
    CDROP_NIC,
    CDROP_SR,
    CDROP_PTIME,
    CDROP_RXLAT,
    CDROP_TIMING,
    CDROP_ASIOFMT,
    CDROP_TONE_TYPE,
    CDROP_TONE_DB,
    CDROP_VOL_MAX
};

struct HitZone {
    int   id;
    RectF rc;
};

struct EditPill {
    HWND  hwnd;
    RectF pillRc;
};

/* Logical base dimensions at 96 DPI (Simple default view vs Pro expanded view) */
static const int BASE_W        = 940;
static const int BASE_H_SIMPLE = 532;
static const int BASE_H_PRO    = 816;

static bool            g_pro_mode    = false;
static bool            g_about_open  = false;
static RectF           g_aboutCardRc;
static SysHealthReport g_healthRep   = {};
static bool            g_is_installed_ed = false;
static bool            g_preview_mock    = false;
static wchar_t         g_exe_dir[MAX_PATH] = {0};

static inline int cur_base_h(void) { return g_pro_mode ? BASE_H_PRO : BASE_H_SIMPLE; }

static HWND            g_hwnd = NULL;
static HINSTANCE       g_hInst = NULL;
static UINT            g_msgShow = 0;
static UINT            g_msgTaskbarCreated = 0;
static ULONG_PTR       g_gdiplusToken = 0;
static int             g_dpi = 96;
static float           g_uiScale = 1.0f;
static float           g_extraW  = 0.0f;
static float           g_extraH  = 0.0f;
static int             g_curEditFontH = 0;

static NOTIFYICONDATAW g_nid;
static bool            g_trayAdded = false;
static HICON           g_iconLocked = NULL;
static HICON           g_iconWait   = NULL;
static HICON           g_iconIdle   = NULL;
static int             g_lastTrayState = -1;

static HFONT           g_fontEdit = NULL;
static HBRUSH          g_brEditBg = NULL;

static Aes67Engine    *g_engine = NULL;
static Aes67ApiServer *g_api_srv = NULL;
static Aes67Config     g_cfg;
static Aes67NicInfo    g_nics[AES67_MAX_NICS];
static int             g_nic_count = 0;
static int             g_sel_nic   = 0;
static int             g_sel_sr    = 0;
static int             g_sel_ptime = 0;
static int             g_sel_rxlat = 1;
static int             g_sel_timing  = 1;
static int             g_sel_asiofmt = 0;
static int             g_sel_tone_type = 0;
static int             g_sel_tone_db   = 1;
static int             g_sel_vol_max   = 0;

/* Preamp slider & remote media-key state */
static bool            g_draggingVol = false;
static RectF           g_volTrackRc;
static RectF           g_preampCardRc;
static uint32_t        g_lastPreampSeq = 0;
static bool            g_volSavePending = false;
static uint64_t        g_volLastChangeMs = 0;
static HHOOK           g_mediaKeyHook = NULL;

static bool            g_asio_registered = false;
static bool            g_autorun_on = false;
static bool            g_tour_active = false;
static int             g_tour_ch = 0;
static uint64_t        g_tour_step_ms = 0;

static HWND g_edtCh, g_edtChFlow, g_edtBuf, g_edtStream, g_edtMcast, g_edtPort, g_edtDomain;
static std::vector<EditPill> g_editPills;

static std::vector<HitZone> g_hits;
static std::vector<RectF>   g_meterRects;
static int                  g_hoverId = CWID_NONE;
static int                  g_hoverMeter = -1;

/* Custom Dark Floating Dropdown Overlay State */
static int                       g_openDropId = CWID_NONE;
static RectF                     g_openDropMenuRc;
static REAL                      g_openDropItemH = 0.0f;
static std::vector<std::wstring> g_openDropItems;
static int                       g_openDropCurSel = 0;
static int                       g_openDropHoverIdx = -1;

/* Peak-hold state for smooth studio meter ballistics */
static float    g_smoothDb[AES67VSC_MAX_CHANNELS];
static float    g_peakHoldDb[AES67VSC_MAX_CHANNELS];
static uint64_t g_peakHoldTick[AES67VSC_MAX_CHANNELS];

/* Persistent zero-copy 32-bit DIBSection backbuffer & cached GDI+ Font bank
 * (eliminates 250+ MB/s win32k kernel DDB churn & 440/sec font lookups on 4K 250%-DPI screens!) */
static HDC      g_backDC     = NULL;
static HBITMAP  g_backDib    = NULL;
static HGDIOBJ  g_backOldBmp = NULL;
static int      g_backW      = 0;
static int      g_backH      = 0;
static uint32_t g_uiTimerTick = 0;

struct UiFontBank {
    bool        ready;
    float       scale;
    FontFamily *ffUI;
    FontFamily *ffMono;
    Font       *fTitle;
    Font       *fSub;
    Font       *fSec;
    Font       *fUI;
    Font       *fBtn;
    Font       *fSmall;
    Font       *fMono;
    Font       *fMeter;
    Font       *fBadge;
    Font       *fSpk;
    Font       *fAbTitle;
};
static UiFontBank g_fonts = {};

static void destroy_main_backbuffer(void) {
    if (g_backDC) {
        if (g_backOldBmp) { SelectObject(g_backDC, g_backOldBmp); g_backOldBmp = NULL; }
        DeleteDC(g_backDC);
        g_backDC = NULL;
    }
    if (g_backDib) {
        DeleteObject(g_backDib);
        g_backDib = NULL;
    }
    g_backW = 0;
    g_backH = 0;
}

static bool ensure_main_backbuffer(HDC refDC, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (g_backDC && g_backDib && g_backW == w && g_backH == h) return true;
    destroy_main_backbuffer();

    g_backDC = CreateCompatibleDC(refDC);
    if (!g_backDC) return false;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; /* Top-down 32bpp direct user-space DIB */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    g_backDib = CreateDIBSection(refDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!g_backDib) {
        DeleteDC(g_backDC);
        g_backDC = NULL;
        return false;
    }
    g_backOldBmp = SelectObject(g_backDC, g_backDib);
    g_backW = w;
    g_backH = h;
    return true;
}

static void destroy_ui_fonts(void) {
    delete g_fonts.fTitle;   g_fonts.fTitle   = NULL;
    delete g_fonts.fSub;     g_fonts.fSub     = NULL;
    delete g_fonts.fSec;     g_fonts.fSec     = NULL;
    delete g_fonts.fUI;      g_fonts.fUI      = NULL;
    delete g_fonts.fBtn;     g_fonts.fBtn     = NULL;
    delete g_fonts.fSmall;   g_fonts.fSmall   = NULL;
    delete g_fonts.fMono;    g_fonts.fMono    = NULL;
    delete g_fonts.fMeter;   g_fonts.fMeter   = NULL;
    delete g_fonts.fBadge;   g_fonts.fBadge   = NULL;
    delete g_fonts.fSpk;     g_fonts.fSpk     = NULL;
    delete g_fonts.fAbTitle; g_fonts.fAbTitle = NULL;
    delete g_fonts.ffUI;     g_fonts.ffUI     = NULL;
    delete g_fonts.ffMono;   g_fonts.ffMono   = NULL;
    g_fonts.ready = false;
    g_fonts.scale = 0.0f;
}

static inline int S(int px) { return (int)lroundf((float)px * g_uiScale); }
static inline REAL SF(float px) { return (REAL)(px * g_uiScale); }

static void ensure_ui_fonts(void) {
    if (g_fonts.ready && fabsf(g_fonts.scale - g_uiScale) <= 0.001f)
        return;
    destroy_ui_fonts();
    g_fonts.ffUI     = new FontFamily(L"Microsoft YaHei UI");
    g_fonts.ffMono   = new FontFamily(L"Consolas");
    g_fonts.fTitle   = new Font(g_fonts.ffUI,   SF(16.0f), FontStyleBold,    UnitPixel);
    g_fonts.fSub     = new Font(g_fonts.ffUI,   SF(11.8f), FontStyleRegular, UnitPixel);
    g_fonts.fSec     = new Font(g_fonts.ffUI,   SF(13.0f), FontStyleBold,    UnitPixel);
    g_fonts.fUI      = new Font(g_fonts.ffUI,   SF(12.2f), FontStyleRegular, UnitPixel);
    g_fonts.fBtn     = new Font(g_fonts.ffUI,   SF(12.2f), FontStyleBold,    UnitPixel);
    g_fonts.fSmall   = new Font(g_fonts.ffUI,   SF(11.0f), FontStyleRegular, UnitPixel);
    g_fonts.fMono    = new Font(g_fonts.ffMono, SF(12.0f), FontStyleRegular, UnitPixel);
    g_fonts.fMeter   = new Font(g_fonts.ffMono, SF(10.5f), FontStyleRegular, UnitPixel);
    g_fonts.fBadge   = new Font(g_fonts.ffUI,   SF(10.5f), FontStyleBold,    UnitPixel);
    g_fonts.fSpk     = new Font(g_fonts.ffUI,   SF(9.6f),  FontStyleRegular, UnitPixel);
    g_fonts.fAbTitle = new Font(g_fonts.ffUI,   SF(17.0f), FontStyleBold,    UnitPixel);
    g_fonts.scale    = g_uiScale;
    g_fonts.ready    = true;
}

#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif

static int compute_window_visibility_tier(HWND hwnd) {
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
        return 0;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
        return 0;

    HWND fg = GetForegroundWindow();
    HWND routeHwnd  = route_ui_get_hwnd();
    HWND healthHwnd = sys_health_get_hwnd();
    if (!fg || fg == hwnd || (routeHwnd && fg == routeHwnd) || (healthHwnd && fg == healthHwnd) ||
        g_draggingVol || g_openDropId != CWID_NONE || g_tour_active)
        return 2;

    if (IsWindowVisible(fg) && !IsIconic(fg)) {
        DWORD fgEx = (DWORD)GetWindowLongW(fg, GWL_EXSTYLE);
        if ((fgEx & WS_EX_TRANSPARENT) == 0 && (fgEx & WS_EX_LAYERED) == 0) {
            RECT fgRc = {}, myRc = {};
            if (GetWindowRect(fg, &fgRc) && GetWindowRect(hwnd, &myRc)) {
                if (fgRc.left <= myRc.left && fgRc.top <= myRc.top &&
                    fgRc.right >= myRc.right && fgRc.bottom >= myRc.bottom) {
                    /* 100% occluded by fullscreen/maximized foreground app (e.g. VisionMPV movie playback) */
                    return 0;
                }
            }
        }
    }
    return 1;
}

static void update_main_ui_scale(int clientW, int clientH) {
    if (clientW <= 0 || clientH <= 0) return;
    int bh = cur_base_h();
    float sx = (float)clientW / (float)BASE_W;
    float sy = (float)clientH / (float)bh;
    float sc = (sx < sy) ? sx : sy;
    if (sc < 0.45f) sc = 0.45f;
    g_uiScale = sc;
    g_extraW = ((float)clientW / sc) - (float)BASE_W;
    g_extraH = ((float)clientH / sc) - (float)bh;
    if (g_extraW < 0.0f) g_extraW = 0.0f;
    if (g_extraH < 0.0f) g_extraH = 0.0f;
}

static void detect_install_edition_and_ui_pref(void) {
    wchar_t exe[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wcsncpy(g_exe_dir, exe, MAX_PATH - 1);
    wchar_t *sl = wcsrchr(g_exe_dir, L'\\');
    if (sl) *sl = L'\0';

    wchar_t uninst[MAX_PATH] = {0};
    _snwprintf(uninst, MAX_PATH, L"%ls\\Uninstall.exe", g_exe_dir);
    g_is_installed_ed = (GetFileAttributesW(uninst) != INVALID_FILE_ATTRIBUTES) ||
                        (wcsstr(g_exe_dir, L"Program Files") != NULL);

    wchar_t appd[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appd))) {
        wchar_t p[MAX_PATH] = {0};
        _snwprintf(p, MAX_PATH, L"%ls\\AES67VirtualSoundcard\\ui_prefs.ini", appd);
        g_pro_mode = (GetPrivateProfileIntW(L"ui", L"pro_mode", 0, p) != 0);
    }
}

static void save_ui_pref(void) {
    wchar_t appd[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appd))) {
        wchar_t dir[MAX_PATH] = {0}, p[MAX_PATH] = {0};
        _snwprintf(dir, MAX_PATH, L"%ls\\AES67VirtualSoundcard", appd);
        CreateDirectoryW(dir, NULL);
        _snwprintf(p, MAX_PATH, L"%ls\\ui_prefs.ini", dir);
        WritePrivateProfileStringW(L"ui", L"pro_mode", g_pro_mode ? L"1" : L"0", p);
    }
}

static void sync_edit_visibility(void) {
    int cmd = (g_pro_mode && !g_about_open) ? SW_SHOW : SW_HIDE;
    for (size_t i = 0; i < g_editPills.size(); i++) {
        ShowWindow(g_editPills[i].hwnd, cmd);
    }
}

static void refresh_sys_health(void) {
    const Aes67NicInfo *nic = (g_sel_nic >= 0 && g_sel_nic < g_nic_count) ? &g_nics[g_sel_nic] : NULL;
    const Aes67Shm *shm = aes67_engine_shm(g_engine);
    HANDLE hRoMap = NULL;
    const Aes67Shm *roShm = NULL;
    if (!shm && g_preview_mock) {
        hRoMap = OpenFileMappingW(FILE_MAP_READ, FALSE, AES67VSC_SHM_NAME);
        if (hRoMap) {
            roShm = (const Aes67Shm *)MapViewOfFile(hRoMap, FILE_MAP_READ, 0, 0, sizeof(Aes67Shm));
            if (roShm && roShm->magic == AES67VSC_SHM_MAGIC) shm = roShm;
        }
    }
    sys_health_inspect(nic, &g_cfg, shm, &g_healthRep);
    if (roShm) UnmapViewOfFile(roShm);
    if (hRoMap) CloseHandle(hRoMap);
}

static std::wstring utf8_to_wide(const char *s) {
    if (!s || !s[0]) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring res((size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &res[0], n);
    return res;
}

static void wide_to_utf8(const wchar_t *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src || !src[0]) return;
    WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)cap, NULL, NULL);
    dst[cap - 1] = '\0';
}

static HICON create_status_icon(Color ringColor, Color coreColor) {
    Bitmap bmp(32, 32, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.Clear(Color(0, 0, 0, 0));

        SolidBrush bg(Color(245, 13, 18, 28));
        g.FillEllipse(&bg, 1.0f, 1.0f, 30.0f, 30.0f);

        Pen ringPen(ringColor, 3.0f);
        g.DrawEllipse(&ringPen, 3.0f, 3.0f, 26.0f, 26.0f);

        SolidBrush core(coreColor);
        g.FillEllipse(&core, 10.5f, 10.5f, 11.0f, 11.0f);
    }
    HICON hIcon = NULL;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

static void add_round_rect(GraphicsPath &path, RectF r, REAL rad) {
    REAL d = rad * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void fill_round_rect(Graphics &g, RectF r, REAL rad, const Brush &br) {
    GraphicsPath p;
    add_round_rect(p, r, rad);
    g.FillPath(&br, &p);
}

static void draw_round_rect(Graphics &g, RectF r, REAL rad, const Pen &pen) {
    GraphicsPath p;
    add_round_rect(p, r, rad);
    g.DrawPath(&pen, &p);
}

static bool check_asio_registered(void) {
    HKEY hk = NULL;
    wchar_t key[128];
    _snwprintf(key, 128, L"SOFTWARE\\ASIO\\%ls", AES67_ASIO_DRV_NAME);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        RegCloseKey(hk);
        return true;
    }
    return false;
}

static bool check_autorun_enabled(void) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    wchar_t val[MAX_PATH] = {0};
    DWORD sz = sizeof(val);
    bool ok = (RegQueryValueExW(hk, L"AES67VirtualSoundcard", NULL, NULL, (BYTE *)val, &sz) == ERROR_SUCCESS);
    RegCloseKey(hk);
    return ok;
}

static void set_autorun_enabled(bool enable) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_WRITE, &hk) != ERROR_SUCCESS)
        return;
    if (enable) {
        wchar_t exe[MAX_PATH] = {0};
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wchar_t cmd[MAX_PATH + 32];
        _snwprintf(cmd, MAX_PATH + 32, L"\"%ls\" --minimized", exe);
        RegSetValueExW(hk, L"AES67VirtualSoundcard", 0, REG_SZ,
                       (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hk, L"AES67VirtualSoundcard");
    }
    RegCloseKey(hk);
    g_autorun_on = check_autorun_enabled();
}

#if defined(__aarch64__) || defined(_M_ARM64)
#define AES67_NATIVE_ASIO_DLL_NAME L"aes67_asio_arm64.dll"
#else
#define AES67_NATIVE_ASIO_DLL_NAME L"aes67_asio_x64.dll"
#endif

static void run_regsvr32_uac(bool unregister) {
    wchar_t dir[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) *(slash + 1) = L'\0';

    wchar_t dll[MAX_PATH] = {0};
    _snwprintf(dll, MAX_PATH, L"%ls%ls", dir, AES67_NATIVE_ASIO_DLL_NAME);
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) {
        wchar_t msg[256];
        _snwprintf(msg, 256, L"未找到同目录下的 %ls！", AES67_NATIVE_ASIO_DLL_NAME);
        MessageBoxW(g_hwnd, msg, L"AES67 虚拟声卡", MB_ICONERROR);
        return;
    }

    wchar_t params[MAX_PATH + 32];
    if (unregister) _snwprintf(params, MAX_PATH + 32, L"/u /s \"%ls\"", dll);
    else            _snwprintf(params, MAX_PATH + 32, L"/s \"%ls\"", dll);

    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = g_hwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = L"regsvr32.exe";
    sei.lpParameters = params;
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei)) {
        if (sei.hProcess) {
            WaitForSingleObject(sei.hProcess, 5000);
            CloseHandle(sei.hProcess);
        }
        /* Also register/unregister optional 32-bit WOW64 ASIO driver if bundled */
        wchar_t dll86[MAX_PATH] = {0};
        _snwprintf(dll86, MAX_PATH, L"%lsaes67_asio_x86.dll", dir);
        if (GetFileAttributesW(dll86) != INVALID_FILE_ATTRIBUTES) {
            wchar_t winDir[MAX_PATH] = {0}, reg32[MAX_PATH] = {0}, p32[MAX_PATH + 32] = {0};
            if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
                _snwprintf(reg32, MAX_PATH, L"%ls\\SysWOW64\\regsvr32.exe", winDir);
                if (GetFileAttributesW(reg32) != INVALID_FILE_ATTRIBUTES) {
                    _snwprintf(p32, MAX_PATH + 32, unregister ? L"/u /s \"%ls\"" : L"/s \"%ls\"", dll86);
                    SHELLEXECUTEINFOW s32 = {};
                    s32.cbSize = sizeof(s32);
                    s32.fMask = SEE_MASK_NOCLOSEPROCESS;
                    s32.hwnd = g_hwnd;
                    s32.lpVerb = L"runas";
                    s32.lpFile = reg32;
                    s32.lpParameters = p32;
                    s32.nShow = SW_HIDE;
                    if (ShellExecuteExW(&s32) && s32.hProcess) {
                        WaitForSingleObject(s32.hProcess, 5000);
                        CloseHandle(s32.hProcess);
                    }
                }
            }
        }
        g_asio_registered = check_asio_registered();
        if (!unregister && g_asio_registered) {
            MessageBoxW(g_hwnd,
                L"ASIO 驱动注册成功！\n\n现在打开视界 MPV / 视界中心，在音频输出设备中选择：\nASIO：AES67 Virtual ASIO",
                L"AES67 虚拟声卡", MB_ICONINFORMATION);
        } else if (unregister && !g_asio_registered) {
            MessageBoxW(g_hwnd, L"ASIO 驱动已卸载。", L"AES67 虚拟声卡", MB_ICONINFORMATION);
        }
        InvalidateRect(g_hwnd, NULL, FALSE);
    }
}

static void open_decoder_web_ui(void) {
    Aes67Shm *shm = aes67_engine_shm(g_engine);
    char dec_ip[64] = {0};
    if (shm && shm->ptp_gm_ip[0]) {
        snprintf(dec_ip, sizeof(dec_ip), "%s", shm->ptp_gm_ip);
    } else {
        route_ui_get_active_decoder_ip(dec_ip, sizeof(dec_ip));
    }
    if (!dec_ip[0]) {
        MessageBoxW(g_hwnd,
            L"当前尚未在所选网卡上探测到在线的 PTPv2 / Dante / AES67 解码器 IP。\n请确认网线连接并启动引擎后再试。",
            L"解码器 Web 后台", MB_ICONINFORMATION);
        return;
    }
    char url_u8[96];
    snprintf(url_u8, sizeof(url_u8), "http://%s/", dec_ip);
    std::wstring url = utf8_to_wide(url_u8);
    ShellExecuteW(g_hwnd, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

static const wchar_t *get_standard_layout_role(int total_ch, int ch_zero_based) {
    static const wchar_t *const k20[2]  = {L"左声道", L"右声道"};
    static const wchar_t *const k21[3]  = {L"左前", L"右前", L"低音炮"};
    static const wchar_t *const k40[4]  = {L"左前", L"右前", L"左环绕", L"右环绕"};
    static const wchar_t *const k51[6]  = {L"左前", L"右前", L"中置", L"低音炮", L"左环绕", L"右环绕"};
    static const wchar_t *const k71[8]  = {L"左前", L"右前", L"中置", L"低音炮", L"左后环", L"右后环", L"左环绕", L"右环绕"};
    static const wchar_t *const k514[10]= {L"左前", L"右前", L"中置", L"低音炮", L"左环绕", L"右环绕", L"前空左", L"前空右", L"后空左", L"后空右"};
    static const wchar_t *const k714[12]= {L"左前", L"右前", L"中置", L"低音炮", L"左后环", L"右后环", L"左环绕", L"右环绕", L"前空左", L"前空右", L"后空左", L"后空右"};
    static const wchar_t *const k914[14]= {L"左前", L"右前", L"中置", L"低音炮", L"左后", L"右后", L"左环", L"右环", L"左宽", L"右宽", L"前空左", L"前空右", L"后空左", L"后空右"};
    static const wchar_t *const k916[16]= {L"左前", L"右前", L"中置", L"低音炮", L"左后", L"右后", L"左环", L"右环", L"左宽", L"右宽", L"前空左", L"前空右", L"中空左", L"中空右", L"后空左", L"后空右"};
    if (ch_zero_based < 0 || ch_zero_based >= total_ch) return L"";
    switch (total_ch) {
    case 2:  return k20[ch_zero_based];
    case 3:  return k21[ch_zero_based];
    case 4:  return k40[ch_zero_based];
    case 6:  return k51[ch_zero_based];
    case 8:  return k71[ch_zero_based];
    case 10: return k514[ch_zero_based];
    case 12: return k714[ch_zero_based];
    case 14: return k914[ch_zero_based];
    case 16: return k916[ch_zero_based];
    default: return L"";
    }
}

static const wchar_t *const kSrItems[]      = {L"48000 Hz", L"96000 Hz"};
static const wchar_t *const kPtimeItems[]   = {L"1.0 ms (Dante / AES67 标准)", L"0.25 ms (超低延时)", L"0.125 ms (ST 2110-30)"};
static const wchar_t *const kRxLatItems[]   = {L"2.0 ms", L"5.0 ms (推荐)", L"10.0 ms"};
static const wchar_t *const kTimingItems[]  = {L"均衡模式 (低CPU · P99<15us)", L"极致精准 (影院推荐 · P99<2us)", L"节能模式 (极低CPU)"};
static const wchar_t *const kAsioFmtItems[] = {L"Float32 (视界MPV / Dirac 无损)", L"Int32 LSB", L"Int24 LSB"};
static const wchar_t *const kToneTypeItems[]= {L"440 Hz 柔和正弦波", L"1000 Hz 基准正弦波", L"粉红噪声 (Pink Noise)"};
static const wchar_t *const kToneDbItems[]  = {L"-48 dBFS (极轻微音)", L"-42 dBFS (轻柔推荐)", L"-36 dBFS (安全测试)", L"-24 dBFS (标准校准)"};
static const wchar_t *const kVolMaxItems[]  = {L"0 dB (无限制)", L"-6 dB (安全)", L"-12 dB (后级推荐)", L"-18 dB (夜间锁)", L"-24 dB (轻音锁)"};
static const float          kVolMaxValues[] = {0.0f, -6.0f, -12.0f, -18.0f, -24.0f};

static int match_vol_max_index(float max_db) {
    int best = 0;
    float best_d = 999.0f;
    for (int i = 0; i < 5; i++) {
        float d = fabsf(max_db - kVolMaxValues[i]);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static void apply_gui_preamp_change(float new_vol_db, float new_max_db, int new_mute, int new_dim, bool immediate_save) {
    if (new_max_db > 0.0f) new_max_db = 0.0f;
    if (new_max_db < -36.0f) new_max_db = -36.0f;
    if (new_vol_db < -80.0f) new_vol_db = -80.0f;
    if (new_vol_db > new_max_db) new_vol_db = new_max_db;

    g_cfg.master_vol_db = new_vol_db;
    g_cfg.max_vol_db = new_max_db;
    g_cfg.master_mute = new_mute ? 1 : 0;
    g_sel_vol_max = match_vol_max_index(new_max_db);

    aes67_engine_set_preamp(g_engine, new_vol_db, new_max_db, new_mute, new_dim);
    Aes67Shm *shm = aes67_engine_shm(g_engine);
    if (shm) g_lastPreampSeq = shm->preamp_DirtySeq;

    if (immediate_save) {
        aes67_config_save(&g_cfg);
        g_volSavePending = false;
    } else {
        g_volSavePending = true;
        g_volLastChangeMs = GetTickCount64();
    }
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

static LRESULT CALLBACK low_level_media_key_proc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_cfg.media_keys_enabled && g_engine) {
        const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lParam;
        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            Aes67Shm *shm = aes67_engine_shm(g_engine);
            int cur_dim = shm ? shm->master_dim : 0;
            if (kb->vkCode == VK_VOLUME_UP) {
                float next_db = (g_cfg.master_vol_db <= -78.0f) ? -60.0f : (g_cfg.master_vol_db + 1.5f);
                apply_gui_preamp_change(next_db, g_cfg.max_vol_db, 0, cur_dim, false);
                return 1;
            } else if (kb->vkCode == VK_VOLUME_DOWN) {
                float next_db = g_cfg.master_vol_db - 1.5f;
                apply_gui_preamp_change(next_db, g_cfg.max_vol_db, g_cfg.master_mute, cur_dim, false);
                return 1;
            } else if (kb->vkCode == VK_VOLUME_MUTE) {
                apply_gui_preamp_change(g_cfg.master_vol_db, g_cfg.max_vol_db, !g_cfg.master_mute, cur_dim, true);
                return 1;
            }
        } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
            if (kb->vkCode == VK_VOLUME_UP || kb->vkCode == VK_VOLUME_DOWN || kb->vkCode == VK_VOLUME_MUTE)
                return 1;
        }
    }
    return CallNextHookEx(g_mediaKeyHook, nCode, wParam, lParam);
}

static void update_media_key_hook(void) {
    if (g_cfg.media_keys_enabled && !g_mediaKeyHook) {
        g_mediaKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, low_level_media_key_proc, g_hInst, 0);
    } else if (!g_cfg.media_keys_enabled && g_mediaKeyHook) {
        UnhookWindowsHookEx(g_mediaKeyHook);
        g_mediaKeyHook = NULL;
    }
}

static void refresh_nics(void) {
    g_nic_count = aes67_enum_nics(g_nics, AES67_MAX_NICS);
    g_sel_nic = 0;
    for (int i = 0; i < g_nic_count; i++) {
        if (strcmp(g_cfg.nic_ip, g_nics[i].ipv4) == 0 ||
            _stricmp(g_cfg.nic_name, g_nics[i].friendly_name) == 0) {
            g_sel_nic = i;
            break;
        }
    }
}

static std::wstring format_nic_item(int idx) {
    if (idx < 0 || idx >= g_nic_count) return L"未检测到活动网卡";
    char buf[256];
    uint64_t spd = g_nics[idx].link_speed_bps;
    /* Windows reports TransmitLinkSpeed = ULONG64_MAX when Ethernet link is disconnected/powered off */
    if (!g_nics[idx].is_up || spd == ~(uint64_t)0 || spd > 400000000000ULL) {
        snprintf(buf, sizeof(buf), "%s  ·  %s  ·  %s (%s)",
                 g_nics[idx].friendly_name, g_nics[idx].ipv4, g_nics[idx].description,
                 g_nics[idx].is_up ? "已连接" : "待机·等待解码器上电");
        return utf8_to_wide(buf);
    }
    double gbps = (double)spd / 1e9;
    if (gbps >= 0.99) {
        snprintf(buf, sizeof(buf), "%s  ·  %s  ·  %s (%.0f Gbps)",
                 g_nics[idx].friendly_name, g_nics[idx].ipv4, g_nics[idx].description, gbps);
    } else if (spd >= 1000000ULL) {
        snprintf(buf, sizeof(buf), "%s  ·  %s  ·  %s (%llu Mbps)",
                 g_nics[idx].friendly_name, g_nics[idx].ipv4, g_nics[idx].description,
                 (unsigned long long)(spd / 1000000ULL));
    } else {
        snprintf(buf, sizeof(buf), "%s  ·  %s  ·  %s",
                 g_nics[idx].friendly_name, g_nics[idx].ipv4, g_nics[idx].description);
    }
    return utf8_to_wide(buf);
}

static float get_selected_tone_db(void) {
    float dbs[] = {-48.0f, -42.0f, -36.0f, -24.0f};
    return (g_sel_tone_db >= 0 && g_sel_tone_db < 4) ? dbs[g_sel_tone_db] : -42.0f;
}

static void sync_controls_from_cfg(void) {
    refresh_nics();

    wchar_t tmp[32];
    _snwprintf(tmp, 32, L"%d", g_cfg.num_channels);
    SetWindowTextW(g_edtCh, tmp);

    _snwprintf(tmp, 32, L"%d", g_cfg.channels_per_flow);
    SetWindowTextW(g_edtChFlow, tmp);

    g_sel_sr = (g_cfg.sample_rate == 96000) ? 1 : 0;
    g_sel_ptime = (g_cfg.ptime_us == 125) ? 2 : (g_cfg.ptime_us == 250 ? 1 : 0);

    _snwprintf(tmp, 32, L"%d", g_cfg.buffer_size);
    SetWindowTextW(g_edtBuf, tmp);

    g_sel_rxlat = (g_cfg.rx_latency_us <= 2500) ? 0 : ((g_cfg.rx_latency_us >= 8000) ? 2 : 1);

    SetWindowTextW(g_edtStream, utf8_to_wide(g_cfg.stream_name).c_str());
    SetWindowTextW(g_edtMcast, utf8_to_wide(g_cfg.mcast_base).c_str());
    _snwprintf(tmp, 32, L"%d", g_cfg.rtp_port);
    SetWindowTextW(g_edtPort, tmp);
    _snwprintf(tmp, 32, L"%d", g_cfg.ptp_domain);
    SetWindowTextW(g_edtDomain, tmp);

    g_sel_timing  = (g_cfg.timing_mode >= 0 && g_cfg.timing_mode <= 2) ? g_cfg.timing_mode : 1;
    g_sel_asiofmt = (g_cfg.asio_sample_fmt >= 0 && g_cfg.asio_sample_fmt <= 2) ? g_cfg.asio_sample_fmt : 0;
    g_sel_vol_max = match_vol_max_index(g_cfg.max_vol_db);
}

static void read_cfg_from_controls(void) {
    if (g_sel_nic >= 0 && g_sel_nic < g_nic_count) {
        snprintf(g_cfg.nic_ip, sizeof(g_cfg.nic_ip), "%s", g_nics[g_sel_nic].ipv4);
        snprintf(g_cfg.nic_name, sizeof(g_cfg.nic_name), "%s", g_nics[g_sel_nic].friendly_name);
    }

    wchar_t wbuf[128] = {0};
    GetWindowTextW(g_edtCh, wbuf, 64);
    g_cfg.num_channels = _wtoi(wbuf);

    GetWindowTextW(g_edtChFlow, wbuf, 64);
    g_cfg.channels_per_flow = _wtoi(wbuf);

    g_cfg.sample_rate = (g_sel_sr == 1) ? 96000 : 48000;

    int pt_vals[] = {1000, 250, 125};
    g_cfg.ptime_us = pt_vals[g_sel_ptime];

    GetWindowTextW(g_edtBuf, wbuf, 64);
    g_cfg.buffer_size = _wtoi(wbuf);

    int lat_vals[] = {2000, 5000, 10000};
    g_cfg.rx_latency_us = lat_vals[g_sel_rxlat];

    GetWindowTextW(g_edtStream, wbuf, 64);
    wide_to_utf8(wbuf, g_cfg.stream_name, sizeof(g_cfg.stream_name));

    GetWindowTextW(g_edtMcast, wbuf, 64);
    wide_to_utf8(wbuf, g_cfg.mcast_base, sizeof(g_cfg.mcast_base));

    GetWindowTextW(g_edtPort, wbuf, 32);
    g_cfg.rtp_port = _wtoi(wbuf);

    GetWindowTextW(g_edtDomain, wbuf, 32);
    g_cfg.ptp_domain = _wtoi(wbuf);

    g_cfg.timing_mode = g_sel_timing;
    g_cfg.asio_sample_fmt = g_sel_asiofmt;

    aes67_config_sanitize(&g_cfg);

    _snwprintf(wbuf, 32, L"%d", g_cfg.num_channels);
    SetWindowTextW(g_edtCh, wbuf);
    _snwprintf(wbuf, 32, L"%d", g_cfg.channels_per_flow);
    SetWindowTextW(g_edtChFlow, wbuf);
    _snwprintf(wbuf, 32, L"%d", g_cfg.buffer_size);
    SetWindowTextW(g_edtBuf, wbuf);
}

static void update_tray_state(void) {
    if (!g_trayAdded) return;
    Aes67Shm *shm = aes67_engine_shm(g_engine);
    bool running = aes67_engine_is_running(g_engine) != 0;
    bool locked  = running && shm && shm->ptp_locked;
    int st = locked ? 2 : (running ? 1 : 0);
    if (st != g_lastTrayState) {
        g_lastTrayState = st;
        g_nid.hIcon = (st == 2) ? g_iconLocked : ((st == 1) ? g_iconWait : g_iconIdle);
        if (st == 2) {
            _snwprintf(g_nid.szTip, 128, L"AES67 虚拟声卡 · PTPv2 已锁定 (%dch)", g_cfg.num_channels);
        } else if (st == 1) {
            _snwprintf(g_nid.szTip, 128, L"AES67 虚拟声卡 · 运行中 (等待解码器时钟)");
        } else {
            _snwprintf(g_nid.szTip, 128, L"AES67 虚拟声卡 · 已停止");
        }
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

static void close_dropdown_overlay(void) {
    if (g_openDropId == CWID_NONE) return;
    g_openDropId = CWID_NONE;
    g_openDropHoverIdx = -1;
    sync_edit_visibility();
    if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE);
}

static void open_dropdown_overlay(int dropId, RectF anchorRc) {
    if (g_openDropId == dropId) {
        close_dropdown_overlay();
        return;
    }
    close_dropdown_overlay();

    g_openDropItems.clear();
    g_openDropCurSel = 0;

    switch (dropId) {
    case CDROP_NIC:
        for (int i = 0; i < g_nic_count; i++) g_openDropItems.push_back(format_nic_item(i));
        if (g_openDropItems.empty()) g_openDropItems.push_back(L"未检测到活动网卡");
        g_openDropCurSel = g_sel_nic;
        break;
    case CDROP_SR:
        for (int i = 0; i < 2; i++) g_openDropItems.push_back(kSrItems[i]);
        g_openDropCurSel = g_sel_sr;
        break;
    case CDROP_PTIME:
        for (int i = 0; i < 3; i++) g_openDropItems.push_back(kPtimeItems[i]);
        g_openDropCurSel = g_sel_ptime;
        break;
    case CDROP_RXLAT:
        for (int i = 0; i < 3; i++) g_openDropItems.push_back(kRxLatItems[i]);
        g_openDropCurSel = g_sel_rxlat;
        break;
    case CDROP_TIMING:
        for (int i = 0; i < 3; i++) g_openDropItems.push_back(kTimingItems[i]);
        g_openDropCurSel = g_sel_timing;
        break;
    case CDROP_ASIOFMT:
        for (int i = 0; i < 3; i++) g_openDropItems.push_back(kAsioFmtItems[i]);
        g_openDropCurSel = g_sel_asiofmt;
        break;
    case CDROP_TONE_TYPE:
        for (int i = 0; i < 3; i++) g_openDropItems.push_back(kToneTypeItems[i]);
        g_openDropCurSel = g_sel_tone_type;
        break;
    case CDROP_TONE_DB:
        for (int i = 0; i < 4; i++) g_openDropItems.push_back(kToneDbItems[i]);
        g_openDropCurSel = g_sel_tone_db;
        break;
    case CDROP_VOL_MAX:
        for (int i = 0; i < 5; i++) g_openDropItems.push_back(kVolMaxItems[i]);
        g_openDropCurSel = g_sel_vol_max;
        break;
    default:
        return;
    }

    g_openDropId = dropId;
    g_openDropItemH = SF(30.0f);
    REAL menuH = (REAL)g_openDropItems.size() * g_openDropItemH + SF(8.0f);
    REAL menuW = (anchorRc.Width < SF(180)) ? SF(180) : anchorRc.Width;

    RECT crc;
    GetClientRect(g_hwnd, &crc);
    REAL menuY = anchorRc.Y + anchorRc.Height + SF(4.0f);
    if (menuY + menuH > (REAL)crc.bottom - SF(8.0f)) {
        menuY = anchorRc.Y - menuH - SF(4.0f); /* flip upward for bottom bar selectors */
    }
    REAL menuX = anchorRc.X;
    if (menuX + menuW > (REAL)crc.right - SF(16.0f))
        menuX = (REAL)crc.right - SF(16.0f) - menuW;

    g_openDropMenuRc = RectF(menuX, menuY, menuW, menuH);
    g_openDropHoverIdx = g_openDropCurSel;

    /* Temporarily hide any child EDIT window overlapping the floating menu */
    for (size_t i = 0; i < g_editPills.size(); i++) {
        if (g_openDropMenuRc.IntersectsWith(g_editPills[i].pillRc)) {
            ShowWindow(g_editPills[i].hwnd, SW_HIDE);
        }
    }
    SetFocus(g_hwnd);
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void apply_and_restart_engine(HWND hwnd);

static void commit_dropdown_selection(int idx) {
    int id = g_openDropId;
    close_dropdown_overlay();
    if (idx < 0) return;

    switch (id) {
    case CDROP_NIC:
        g_sel_nic = idx;
        refresh_sys_health();
        if (!g_pro_mode) apply_and_restart_engine(g_hwnd);
        break;
    case CDROP_SR:        g_sel_sr = idx; break;
    case CDROP_PTIME:     g_sel_ptime = idx; break;
    case CDROP_RXLAT:     g_sel_rxlat = idx; break;
    case CDROP_TIMING:    g_sel_timing = idx; break;
    case CDROP_ASIOFMT:   g_sel_asiofmt = idx; break;
    case CDROP_TONE_TYPE:
        g_sel_tone_type = idx;
        if (aes67_engine_shm(g_engine) && aes67_engine_shm(g_engine)->test_tone_channel >= 0) {
            aes67_engine_set_test_tone(g_engine, aes67_engine_shm(g_engine)->test_tone_channel,
                                       g_sel_tone_type, get_selected_tone_db());
        }
        break;
    case CDROP_TONE_DB:
        g_sel_tone_db = idx;
        if (aes67_engine_shm(g_engine) && aes67_engine_shm(g_engine)->test_tone_channel >= 0) {
            aes67_engine_set_test_tone(g_engine, aes67_engine_shm(g_engine)->test_tone_channel,
                                       g_sel_tone_type, get_selected_tone_db());
        }
        break;
    case CDROP_VOL_MAX:
        if (idx >= 0 && idx < 5) {
            g_sel_vol_max = idx;
            Aes67Shm *shm = aes67_engine_shm(g_engine);
            apply_gui_preamp_change(g_cfg.master_vol_db, kVolMaxValues[idx],
                                    g_cfg.master_mute, shm ? shm->master_dim : 0, true);
        }
        break;
    default:
        break;
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* Draw sleek GDI+ rounded pill button */
static void draw_pill_btn(Graphics &g, Font &font, int id, RectF rc,
                          const wchar_t *label, Color bg, Color bgHover,
                          Color borderCol, Color textCol, REAL radius = 7.0f) {
    bool hov = (g_openDropId == CWID_NONE && g_hoverId == id);
    SolidBrush br(hov ? bgHover : bg);
    fill_round_rect(g, rc, SF(radius), br);
    Pen pen(borderCol, 1.0f);
    draw_round_rect(g, rc, SF(radius), pen);

    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    SolidBrush tbr(textCol);
    g.DrawString(label, -1, &font, rc, &sf, &tbr);
    g_hits.push_back({id, rc});
}

/* Draw sleek GDI+ rounded selector pill (100% replaces grey Win32 COMBOBOX!) */
static void draw_selector_pill(Graphics &g, Font &font, int id, RectF rc, const wchar_t *text) {
    bool open = (g_openDropId == id);
    bool hov  = (g_hoverId == id) || open;

    Color bgCol  = hov ? Color(255, 26, 38, 60)  : Color(255, 22, 32, 50);
    Color brdCol = open ? Color(255, 56, 189, 248)
                 : (hov ? Color(255, 71, 112, 164) : Color(255, 42, 58, 86));

    SolidBrush br(bgCol);
    fill_round_rect(g, rc, SF(7.0f), br);
    Pen pen(brdCol, open ? 1.5f : 1.0f);
    draw_round_rect(g, rc, SF(7.0f), pen);

    RectF txtRc(rc.X + SF(10.0f), rc.Y, rc.Width - SF(30.0f), rc.Height);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentNear);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush tbr(Color(255, 241, 245, 249));
    g.DrawString(text, -1, &font, txtRc, &sf, &tbr);

    /* Crisp anti-aliased vector chevron arrow */
    REAL cx = rc.X + rc.Width - SF(14.0f);
    REAL cy = rc.Y + rc.Height * 0.5f;
    Pen chevPen(hov ? Color(255, 56, 189, 248) : Color(255, 148, 163, 184), SF(1.6f));
    if (open) {
        g.DrawLine(&chevPen, cx - SF(4.0f), cy + SF(2.0f), cx, cy - SF(2.0f));
        g.DrawLine(&chevPen, cx, cy - SF(2.0f), cx + SF(4.0f), cy + SF(2.0f));
    } else {
        g.DrawLine(&chevPen, cx - SF(4.0f), cy - SF(1.5f), cx, cy + SF(2.5f));
        g.DrawLine(&chevPen, cx, cy + SF(2.5f), cx + SF(4.0f), cy - SF(1.5f));
    }

    g_hits.push_back({id, rc});
}

/* Draw GDI+ rounded container behind borderless inset EDIT controls */
static void draw_edit_pills(Graphics &g, Font *mockFont = NULL) {
    HWND focused = GetFocus();
    SolidBrush brBg(Color(255, 22, 32, 50));
    Pen penIdle(Color(255, 42, 58, 86), 1.0f);
    Pen penFocus(Color(255, 56, 189, 248), 1.5f);
    SolidBrush brTxt(Color(255, 241, 245, 249));

    for (size_t i = 0; i < g_editPills.size(); i++) {
        bool vis = g_preview_mock ? (g_pro_mode && !g_about_open) : (IsWindowVisible(g_editPills[i].hwnd) != FALSE);
        if (!vis) continue;
        fill_round_rect(g, g_editPills[i].pillRc, SF(7.0f), brBg);
        draw_round_rect(g, g_editPills[i].pillRc, SF(7.0f),
                        (focused == g_editPills[i].hwnd) ? penFocus : penIdle);
        if (g_preview_mock && mockFont) {
            wchar_t txt[64] = {0};
            GetWindowTextW(g_editPills[i].hwnd, txt, 63);
            StringFormat sf;
            DWORD st = (DWORD)GetWindowLongW(g_editPills[i].hwnd, GWL_STYLE);
            sf.SetAlignment((st & ES_CENTER) ? StringAlignmentCenter : StringAlignmentNear);
            sf.SetLineAlignment(StringAlignmentCenter);
            RectF tr = g_editPills[i].pillRc;
            if (!(st & ES_CENTER)) { tr.X += SF(9); tr.Width -= SF(14); }
            g.DrawString(txt, -1, mockFont, tr, &sf, &brTxt);
        }
    }
}

/* Draw sleek studio toggle switch */
static void draw_toggle_switch(Graphics &g, Font &font, int id, REAL x, REAL y,
                               bool checked, const wchar_t *label, REAL hitW) {
    REAL sw_w = SF(34.0f), sw_h = SF(19.0f);
    RectF swRc(x, y, sw_w, sw_h);
    bool hov = (g_openDropId == CWID_NONE && g_hoverId == id);

    Color trackCol = checked
        ? (hov ? Color(255, 22, 201, 141) : Color(255, 16, 185, 129))
        : (hov ? Color(255, 55, 70, 96)   : Color(255, 34, 46, 66));
    SolidBrush brTrack(trackCol);
    fill_round_rect(g, swRc, sw_h * 0.5f, brTrack);

    REAL knob_d = sw_h - SF(4.0f);
    REAL kx = checked ? (x + sw_w - knob_d - SF(2.0f)) : (x + SF(2.0f));
    SolidBrush brKnob(Color(255, 248, 250, 252));
    g.FillEllipse(&brKnob, kx, y + SF(2.0f), knob_d, knob_d);

    SolidBrush brTxt(checked ? Color(255, 236, 244, 255) : Color(255, 176, 190, 210));
    PointF pt(x + sw_w + SF(7.0f), y + SF(0.5f));
    g.DrawString(label, -1, &font, pt, &brTxt);

    g_hits.push_back({id, RectF(x, y - SF(2.0f), hitW, sw_h + SF(4.0f))});
}

static void render_studio_ui(HDC dstDC, int clientW, int clientH) {
    if (!ensure_main_backbuffer(dstDC, clientW, clientH)) return;
    ensure_ui_fonts();

    {
        Graphics g(g_backDC);
        g.SetCompositingQuality(CompositingQualityHighSpeed);
        g.SetInterpolationMode(InterpolationModeLowQuality);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        g_hits.clear();
        g_meterRects.clear();

        /* Deep obsidian studio backdrop */
        g.Clear(Color(255, 11, 15, 23));

        Font &fTitle   = *g_fonts.fTitle;
        Font &fSub     = *g_fonts.fSub;
        Font &fSec     = *g_fonts.fSec;
        Font &fUI      = *g_fonts.fUI;
        Font &fBtn     = *g_fonts.fBtn;
        Font &fSmall   = *g_fonts.fSmall;
        Font &fMono    = *g_fonts.fMono;
        Font &fMeter   = *g_fonts.fMeter;
        Font &fBadge   = *g_fonts.fBadge;
        Font &fSpk     = *g_fonts.fSpk;
        Font &fAbTitle = *g_fonts.fAbTitle;

        Aes67Shm *shm = aes67_engine_shm(g_engine);
        static Aes67Shm *s_mockShm = NULL;
        if (g_preview_mock && !shm) {
            if (!s_mockShm) s_mockShm = (Aes67Shm *)calloc(1, sizeof(Aes67Shm));
            if (s_mockShm) {
                HANDLE hLive = OpenFileMappingW(FILE_MAP_READ, FALSE, AES67VSC_SHM_NAME);
                const Aes67Shm *liveMap = hLive ? (const Aes67Shm *)MapViewOfFile(hLive, FILE_MAP_READ, 0, 0, sizeof(Aes67Shm)) : NULL;
                if (liveMap && liveMap->magic == AES67VSC_SHM_MAGIC && liveMap->engine_running) {
                    memcpy(s_mockShm, (const void *)liveMap, offsetof(Aes67Shm, ring));
                } else {
                    s_mockShm->engine_running = 1;
                    s_mockShm->ptp_locked = 1;
                    s_mockShm->ts_source = 2;
                    s_mockShm->tx_ts_source = 2;
                    s_mockShm->tx_send_us = 6.4f;
                    s_mockShm->tx_core_id = 10;
                    s_mockShm->tx_jitter_p50_us = 0.58;
                    s_mockShm->tx_jitter_p99_us = 5.92;
                    s_mockShm->tx_jitter_p999_us = 14.80;
                    s_mockShm->tx_jitter_max_us = 17.60;
                    s_mockShm->sample_rate = g_cfg.sample_rate;
                    s_mockShm->num_channels = g_cfg.num_channels;
                    s_mockShm->master_vol_db = g_cfg.master_vol_db;
                    s_mockShm->max_vol_db = g_cfg.max_vol_db;
                    s_mockShm->anticlip_enabled = g_cfg.anticlip_enabled;
                    s_mockShm->test_tone_channel = -1;
                    s_mockShm->ptp_offset_us = -0.8;
                    s_mockShm->ptp_drift_ppm = 4.12;
                    s_mockShm->ptp_path_delay_us = 124.5;
                    s_mockShm->hw_hb_online = 1;
                    s_mockShm->hw_fpga_max_lat_us = 41.7;
                    s_mockShm->num_flows = 2;
                    s_mockShm->wire_bitrate_mbps = 14.8;
                    s_mockShm->packet_payload_bytes = 1164;
                    s_mockShm->tx_packets_sent = 128400;
                    s_mockShm->rtp_port = 5004;
                    strcpy(s_mockShm->ptp_gm_ip, "169.254.8.22");
                    strcpy(s_mockShm->ptp_gm_id, "00-1D-C1-FF-FE-08-16-00");
                    strcpy(s_mockShm->stream_names[0], "AES67VSC-Ch1-8");
                    strcpy(s_mockShm->flow_ips[0], "239.69.10.1");
                    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) s_mockShm->peak_db[c] = -120.0f;
                }
                if (liveMap) UnmapViewOfFile(liveMap);
                if (hLive) CloseHandle(hLive);
                shm = s_mockShm;
            }
        }
        bool running = g_preview_mock ? true : (aes67_engine_is_running(g_engine) != 0);
        bool locked  = running && shm && shm->ptp_locked;

        SolidBrush brCard(Color(255, 17, 23, 35));
        SolidBrush brCardAlt(Color(255, 24, 33, 50));
        Pen        penCard(Color(255, 34, 47, 68), 1.0f);
        SolidBrush brTextMain(Color(255, 241, 245, 249));
        SolidBrush brTextMuted(Color(255, 148, 163, 184));
        SolidBrush brAccentCyan(Color(255, 56, 189, 248));
        SolidBrush brAccentGreen(Color(255, 16, 185, 129));
        SolidBrush brAccentAmber(Color(255, 245, 158, 11));

        /* =========================================================
         * 1. HERO HEADER CARD (y = 12 .. 84)
         * ========================================================= */
        RectF rcHero(SF(16), SF(12), (REAL)clientW - SF(32), SF(72));
        LinearGradientBrush heroGrad(
            PointF(rcHero.X, rcHero.Y),
            PointF(rcHero.X + rcHero.Width, rcHero.Y + rcHero.Height),
            Color(255, 20, 29, 46), Color(255, 15, 21, 33));
        fill_round_rect(g, rcHero, SF(12), heroGrad);
        draw_round_rect(g, rcHero, SF(12), penCard);

        Color orbCore = locked ? Color(255, 16, 185, 129)
                      : (running ? Color(255, 245, 158, 11) : Color(255, 100, 116, 139));
        Color orbGlow = locked ? Color(65, 16, 185, 129)
                      : (running ? Color(65, 245, 158, 11) : Color(35, 100, 116, 139));
        SolidBrush brGlow(orbGlow), brOrb(orbCore);
        g.FillEllipse(&brGlow, SF(28), SF(32), SF(28), SF(28));
        g.FillEllipse(&brOrb,  SF(35), SF(39), SF(14), SF(14));

        /* Render right-hand action buttons first so left-hand title & subtitle strictly respect btnLeft */
        REAL btnRight = rcHero.X + rcHero.Width - SF(14);

        draw_pill_btn(g, fUI, CBTN_ABOUT,
                      RectF(btnRight - SF(52), SF(27), SF(52), SF(32)),
                      L"关于", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                      Color(255, 48, 66, 94), Color(255, 203, 213, 225));
        btnRight -= SF(58);

        draw_pill_btn(g, fUI, CBTN_TOGGLE_PRO,
                      RectF(btnRight - SF(80), SF(27), SF(80), SF(32)),
                      g_pro_mode ? L"✓ 专业模式" : L"专业模式",
                      g_pro_mode ? Color(255, 30, 58, 95) : Color(255, 24, 34, 52),
                      Color(255, 36, 68, 108),
                      g_pro_mode ? Color(255, 56, 189, 248) : Color(255, 48, 66, 94),
                      g_pro_mode ? Color(255, 186, 230, 253) : Color(255, 203, 213, 225));
        btnRight -= SF(86);

        {
            bool hasWarn = (g_healthRep.ready && g_healthRep.fixable_count > 0);
            draw_pill_btn(g, fUI, CBTN_SYS_HEALTH,
                          RectF(btnRight - SF(82), SF(27), SF(82), SF(32)),
                          hasWarn ? L"⚡ 系统调优" : L"✓ 系统体检",
                          hasWarn ? Color(255, 120, 53, 15) : Color(255, 15, 48, 44),
                          hasWarn ? Color(255, 146, 64, 14) : Color(255, 20, 68, 60),
                          hasWarn ? Color(255, 245, 158, 11) : Color(255, 52, 211, 153),
                          hasWarn ? Color(255, 254, 243, 199) : Color(255, 167, 243, 208));
            btnRight -= SF(88);
        }

        draw_pill_btn(g, fBtn, CBTN_DANTE_CTRL,
                      RectF(btnRight - SF(80), SF(27), SF(80), SF(32)),
                      L"内置路由", Color(255, 14, 116, 144), Color(255, 8, 145, 178),
                      Color(255, 56, 189, 248), Color(255, 240, 249, 255));
        btnRight -= SF(86);

        if (!g_asio_registered) {
            draw_pill_btn(g, fBtn, CBTN_REG_ASIO,
                          RectF(btnRight - SF(80), SF(27), SF(80), SF(32)),
                          L"注册驱动",
                          Color(255, 37, 99, 235), Color(255, 59, 130, 246),
                          Color(255, 96, 165, 250), Color(255, 248, 250, 252));
            btnRight -= SF(86);
        }

        REAL btnLeft = btnRight - SF(86);
        draw_pill_btn(g, fBtn, CBTN_START_STOP,
                      RectF(btnLeft, SF(27), SF(86), SF(32)),
                      running ? L"■  停止" : L"▶  启动",
                      running ? Color(255, 190, 24, 60) : Color(255, 5, 150, 105),
                      running ? Color(255, 225, 29, 72) : Color(255, 16, 185, 129),
                      running ? Color(255, 244, 63, 94) : Color(255, 52, 211, 153),
                      Color(255, 255, 255, 255));

        StringFormat heroSf;
        heroSf.SetAlignment(StringAlignmentNear);
        heroSf.SetLineAlignment(StringAlignmentCenter);
        heroSf.SetTrimming(StringTrimmingEllipsisCharacter);
        heroSf.SetFormatFlags(StringFormatFlagsNoWrap);
        REAL heroTxtW = btnLeft - SF(74);
        if (heroTxtW < SF(200)) heroTxtW = SF(200);

        const wchar_t *appBrand = L"AES67 虚拟声卡 Studio";
        g.DrawString(appBrand, -1, &fTitle, PointF(SF(62), SF(19)), &brTextMain);
        RectF brandBox;
        g.MeasureString(appBrand, -1, &fTitle, PointF(SF(62), SF(19)), &brandBox);

        /* Sleek Version + Install/Portable Edition Badge right beside title */
        wchar_t verBadge[48];
        _snwprintf(verBadge, 48, L"%ls · %ls", STUDIO_VER_WSTR, g_is_installed_ed ? L"安装版" : L"便携版");
        REAL badgeX = brandBox.X + brandBox.Width + SF(8);
        REAL badgeW = SF(94);
        if (badgeX + badgeW < btnLeft - SF(10)) {
            RectF vbRc(badgeX, SF(21), badgeW, SF(20));
            SolidBrush brVbBg(g_is_installed_ed ? Color(42, 16, 185, 129) : Color(42, 56, 189, 248));
            Pen penVb(g_is_installed_ed ? Color(170, 52, 211, 153) : Color(170, 56, 189, 248), 1.0f);
            fill_round_rect(g, vbRc, SF(10), brVbBg);
            draw_round_rect(g, vbRc, SF(10), penVb);
            StringFormat csfVb;
            csfVb.SetAlignment(StringAlignmentCenter);
            csfVb.SetLineAlignment(StringAlignmentCenter);
            SolidBrush brVbTxt(g_is_installed_ed ? Color(255, 110, 231, 183) : Color(255, 125, 211, 252));
            g.DrawString(verBadge, -1, &fBadge, vbRc, &csfVb, &brVbTxt);
            g_hits.push_back({CBTN_ABOUT, vbRc});
        }

        wchar_t subBuf[220];
        Brush *subBrush = &brAccentGreen;
        if (!g_asio_registered) {
            wcscpy(subBuf, L"⚠ ASIO 驱动未注册 — 点击右侧「注册驱动」即可在视界 MPV 中选用");
            subBrush = &brAccentAmber;
        } else if (!running) {
            wcscpy(subBuf, L"○ 音频引擎已暂停 — 点击右侧「▶ 启动」即可恢复音频输出");
            subBrush = &brTextMuted;
        } else if (shm && shm->client_streaming) {
            std::wstring cname = shm->client_name[0] ? utf8_to_wide(shm->client_name) : L"ASIO 播放器";
            long long drops = (long long)(shm->stat_underruns + shm->hw_fpga_late_pkts);
            _snwprintf(subBuf, 220, L"▶ 正在无损播放: %ls (%d 声道 · %ls)  ·  %ls",
                       cname.c_str(), g_cfg.num_channels,
                       (drops == 0) ? L"零丢包" : L"运行中",
                       locked ? ((shm->ts_source == 2) ? L"IEEE1588 硬件时钟已锁" : L"硬件主时钟已同步")
                              : L"本机高精度时钟驱动");
            subBrush = &brAccentGreen;
        } else if (locked) {
            wchar_t rsum[128] = {0};
            int aesLk = 0, rxTot = 0;
            route_ui_get_summary(rsum, 128, &aesLk, &rxTot);
            if (aesLk > 0) {
                _snwprintf(subBuf, 220, L"✓ 已连接解码器 (%ls · 零丢包)  ·  打开视界 MPV 即可出声", rsum);
            } else {
                _snwprintf(subBuf, 220, L"✓ 解码器硬件时钟已锁定 (%d 声道就绪 · 零丢包)  ·  打开视界 MPV 即可出声",
                           g_cfg.num_channels);
            }
            subBrush = &brAccentGreen;
        } else {
            wcscpy(subBuf, L"○ 待机保活中 · 等待解码器通电上线（通电后 <0.2 秒自动连接锁流）");
            subBrush = &brAccentAmber;
        }
        g.DrawString(subBuf, -1, &fSub, RectF(SF(62), SF(47), heroTxtW, SF(20)), &heroSf, subBrush);

        const float ew = g_extraW;
        const float eh = g_extraH;

        if (!g_pro_mode) {
            /* =========================================================
             * 2A. FRIENDLY SIMPLE MODE CARD (y = 94 .. 180)
             * ========================================================= */
            RectF rcSimple(SF(16), SF(94), (REAL)clientW - SF(32), SF(86));
            fill_round_rect(g, rcSimple, SF(12), brCard);
            draw_round_rect(g, rcSimple, SF(12), penCard);

            g.DrawString(L"音箱规格", -1, &fSec, PointF(SF(30), SF(107)), &brAccentCyan);
            struct SimplePreset { int id; int ch; const wchar_t *lbl; REAL w; };
            SimplePreset sp[] = {
                {CPRESET_2,  2,  L"2.0 立体声",   74.0f},
                {CPRESET_6,  6,  L"5.1 环绕",     64.0f},
                {CPRESET_8,  8,  L"7.1 环绕",     64.0f},
                {CPRESET_10, 10, L"5.1.4",        54.0f},
                {CPRESET_12, 12, L"7.1.4 全景声", 88.0f},
                {CPRESET_16, 16, L"9.1.6 全景声", 88.0f}
            };
            REAL spx = SF(106.0f);
            bool hitStd = false;
            for (int i = 0; i < 6; i++) {
                REAL pw = SF(sp[i].w);
                bool act = (g_cfg.num_channels == sp[i].ch);
                if (act) hitStd = true;
                draw_pill_btn(g, fSmall, sp[i].id,
                              RectF(spx, SF(105), pw, SF(24)), sp[i].lbl,
                              act ? Color(255, 14, 116, 144) : Color(255, 24, 34, 52),
                              Color(255, 8, 145, 178),
                              act ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86),
                              act ? Color(255, 255, 255, 255) : Color(255, 186, 198, 216), 6.0f);
                spx += pw + SF(6);
            }
            if (!hitStd) {
                wchar_t custLbl[32];
                _snwprintf(custLbl, 32, L"自定义 %d 通道", g_cfg.num_channels);
                draw_pill_btn(g, fSmall, CBTN_TOGGLE_PRO,
                              RectF(spx, SF(105), SF(92), SF(24)), custLbl,
                              Color(255, 14, 116, 144), Color(255, 8, 145, 178),
                              Color(255, 56, 189, 248), Color(255, 255, 255, 255), 6.0f);
            }

            draw_toggle_switch(g, fUI, CTOG_AUTORUN, (REAL)clientW - SF(132), SF(107),
                               g_autorun_on, L"开机自启", SF(104));

            g.DrawString(L"输出网卡", -1, &fUI, PointF(SF(30), SF(145)), &brTextMuted);
            std::wstring nicText = format_nic_item(g_sel_nic);
            draw_selector_pill(g, fUI, CDROP_NIC, RectF(SF(106), SF(140), SF(646.0f + ew), SF(28)), nicText.c_str());
            draw_pill_btn(g, fUI, CBTN_REFRESH_NIC,
                          RectF(SF(760.0f + ew), SF(140), SF(56), SF(28)),
                          L"刷新", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                          Color(255, 48, 66, 94), Color(255, 226, 232, 240), 7.0f);
            draw_pill_btn(g, fUI, CBTN_DECODER_WEB,
                          RectF(SF(822.0f + ew), SF(140), SF(86), SF(28)),
                          L"解码器后台", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                          Color(255, 48, 66, 94), Color(255, 186, 230, 253), 7.0f);
        } else {
            /* =========================================================
             * 2B. PRO ENGINEERING CONFIGURATION & BENTO TELEMETRY (y = 96 .. 486)
             * ========================================================= */
            RectF rcCfg(SF(16), SF(96), (REAL)clientW - SF(32), SF(234));
        fill_round_rect(g, rcCfg, SF(12), brCard);
        draw_round_rect(g, rcCfg, SF(12), penCard);

        g.DrawString(L"网络与自定义多声道引擎配置", -1, &fSec, PointF(SF(30), SF(109)), &brAccentCyan);

        g.DrawString(L"声道规格:", -1, &fSmall, PointF(SF(232.0f + ew), SF(111)), &brTextMuted);
        struct PresetItem { int id; int ch; const wchar_t *lbl; REAL w; };
        PresetItem presets[] = {
            {CPRESET_2,  2,  L"2.0",       42.0f},
            {CPRESET_6,  6,  L"5.1",       42.0f},
            {CPRESET_8,  8,  L"7.1",       42.0f},
            {CPRESET_10, 10, L"5.1.4(10)", 68.0f},
            {CPRESET_12, 12, L"7.1.4(12)", 68.0f},
            {CPRESET_16, 16, L"9.1.6/16",  68.0f},
            {CPRESET_24, 24, L"24ch",      46.0f},
            {CPRESET_32, 32, L"32ch",      46.0f},
            {CPRESET_64, 64, L"64ch",      46.0f}
        };
        REAL px = SF(292.0f + ew);
        for (int i = 0; i < 9; i++) {
            REAL pw = SF(presets[i].w);
            bool active = (g_cfg.num_channels == presets[i].ch);
            draw_pill_btn(g, fSmall, presets[i].id,
                          RectF(px, SF(107), pw, SF(22)), presets[i].lbl,
                          active ? Color(255, 14, 116, 144) : Color(255, 24, 34, 52),
                          Color(255, 8, 145, 178),
                          active ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86),
                          active ? Color(255, 255, 255, 255) : Color(255, 186, 198, 216), 5.5f);
            px += pw + SF(5);
        }

        /* Draw rounded pills behind all borderless inset EDIT boxes */
        draw_edit_pills(g, &fUI);

        /* Row 1: NIC Binding */
        g.DrawString(L"绑定网卡", -1, &fUI, PointF(SF(30), SF(145)), &brTextMuted);
        std::wstring nicText = format_nic_item(g_sel_nic);
        draw_selector_pill(g, fUI, CDROP_NIC, RectF(SF(106), SF(140), SF(704.0f + ew), SF(28)), nicText.c_str());
        draw_pill_btn(g, fUI, CBTN_REFRESH_NIC,
                      RectF(SF(820.0f + ew), SF(140), SF(88), SF(28)),
                      L"刷新网卡", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                      Color(255, 48, 66, 94), Color(255, 226, 232, 240), 7.0f);

        /* Row 2: Custom Channels, Ch/Flow, Sample Rate, Packet Time */
        g.DrawString(L"通道数(1-64)", -1, &fUI, PointF(SF(30),  SF(183)), &brTextMuted);
        g.DrawString(L"每流通道",     -1, &fUI, PointF(SF(206), SF(183)), &brTextMuted);
        g.DrawString(L"采样率",       -1, &fUI, PointF(SF(354), SF(183)), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_SR, RectF(SF(410), SF(178), SF(118.0f + ew * 0.35f), SF(28)), kSrItems[g_sel_sr]);
        g.DrawString(L"发包间隔",     -1, &fUI, PointF(SF(548.0f + ew * 0.35f), SF(183)), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_PTIME, RectF(SF(616.0f + ew * 0.35f), SF(178), SF(292.0f + ew * 0.65f), SF(28)), kPtimeItems[g_sel_ptime]);

        /* Row 3: Stream Name, Multicast IP, Port, PTP Domain, Rx Latency */
        g.DrawString(L"流名称",       -1, &fUI, PointF(SF(30),  SF(221)), &brTextMuted);
        g.DrawString(L"组播起始 IP",  -1, &fUI, PointF(SF(232.0f + ew * 0.35f), SF(221)), &brTextMuted);
        g.DrawString(L"端口",         -1, &fUI, PointF(SF(460.0f + ew * 0.70f), SF(221)), &brTextMuted);
        g.DrawString(L"PTP 域",       -1, &fUI, PointF(SF(580.0f + ew * 0.70f), SF(221)), &brTextMuted);
        g.DrawString(L"解码延时",     -1, &fUI, PointF(SF(700.0f + ew * 0.70f), SF(221)), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_RXLAT, RectF(SF(768.0f + ew * 0.70f), SF(216), SF(140.0f + ew * 0.30f), SF(28)), kRxLatItems[g_sel_rxlat]);

        /* Row 4: Timing Mode, ASIO Buffer, ASIO Format */
        g.DrawString(L"实时调度",     -1, &fUI, PointF(SF(30),  SF(259)), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_TIMING, RectF(SF(106), SF(254), SF(248.0f + ew * 0.50f), SF(28)), kTimingItems[g_sel_timing]);
        g.DrawString(L"ASIO 缓冲(帧)",-1, &fUI, PointF(SF(374.0f + ew * 0.50f), SF(259)), &brTextMuted);
        g.DrawString(L"ASIO 格式",    -1, &fUI, PointF(SF(566.0f + ew * 0.50f), SF(259)), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_ASIOFMT, RectF(SF(642.0f + ew * 0.50f), SF(254), SF(266.0f + ew * 0.50f), SF(28)), kAsioFmtItems[g_sel_asiofmt]);

        /* Row 5: Daily-driver Switches + Reset / Save */
        draw_toggle_switch(g, fUI, CTOG_AUTORUN,      SF(28),  SF(296), g_autorun_on,                    L"开机自启",      SF(102));
        draw_toggle_switch(g, fUI, CTOG_AUTOENGINE,   SF(140), SF(296), g_cfg.auto_start_engine != 0,    L"自动开引擎",    SF(116));
        draw_toggle_switch(g, fUI, CTOG_PINCORE,      SF(268), SF(296), g_cfg.pin_tx_core != 0,          L"独立核隔离",    SF(116));
        draw_toggle_switch(g, fUI, CTOG_DITHER,       SF(396), SF(296), g_cfg.dither_enabled != 0,       L"24bit抖动",     SF(112));
        draw_toggle_switch(g, fUI, CTOG_SILENCE_GATE, SF(520), SF(296), g_cfg.silence_gate_enabled != 0, L"静音门(-96dB)", SF(142));

        draw_pill_btn(g, fUI, CBTN_RESET_STATS,
                      RectF(SF(684.0f + ew), SF(292), SF(84), SF(28)),
                      L"清零统计", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                      Color(255, 48, 66, 94), Color(255, 203, 213, 225), 7.0f);

        draw_pill_btn(g, fBtn, CBTN_APPLY,
                      RectF(SF(776.0f + ew), SF(292), SF(132), SF(28)),
                      L"保存并应用设置", Color(255, 2, 132, 199), Color(255, 14, 165, 233),
                      Color(255, 56, 189, 248), Color(255, 255, 255, 255), 7.0f);

        /* =========================================================
         * 3. 4 BENTO TELEMETRY CARDS (y = 340 .. 486)
         * ========================================================= */
        REAL gap = SF(12);
        REAL totalW = (REAL)clientW - SF(32);
        REAL cardW = (totalW - gap) * 0.5f;
        REAL cardH = SF(68);

        /* Card A */
        RectF rcA(SF(16), SF(340), cardW, cardH);
        fill_round_rect(g, rcA, SF(10), brCard);
        draw_round_rect(g, rcA, SF(10), penCard);
        g.DrawString(L"PTPv2 主时钟与解码器联动", -1, &fSmall, PointF(rcA.X + SF(14), rcA.Y + SF(8)), &brAccentCyan);
        if (running && shm && shm->ptp_locked) {
            char b1[160];
            snprintf(b1, sizeof(b1), "在线 %s   ·   误差 %+.1f us   ·   频偏 %+.2f ppm",
                     shm->ptp_gm_ip[0] ? shm->ptp_gm_ip : "已锁定",
                     shm->ptp_offset_us, shm->ptp_drift_ppm);
            g.DrawString(utf8_to_wide(b1).c_str(), -1, &fMono, PointF(rcA.X + SF(14), rcA.Y + SF(27)), &brAccentGreen);

            wchar_t rsum[128] = {0};
            int aesLk = 0, rxTot = 0;
            route_ui_get_summary(rsum, 128, &aesLk, &rxTot);
            const wchar_t *ts_lbl_w = (shm->ts_source == 2) ? L"IEEE1588硬件戳"
                                    : (shm->ts_source ? L"NDIS内核戳" : L"高精度QPC");
            const char *ts_lbl_a = (shm->ts_source == 2) ? "IEEE1588硬件戳"
                                 : (shm->ts_source ? "NDIS内核戳" : "高精度QPC");
            if (rsum[0]) {
                wchar_t b2w[220];
                _snwprintf(b2w, 220, L"延时 %.1f us (%ls)  ·  %ls",
                           shm->ptp_path_delay_us, ts_lbl_w, rsum);
                g.DrawString(b2w, -1, &fSmall, PointF(rcA.X + SF(14), rcA.Y + SF(47)),
                             (aesLk > 0) ? &brAccentGreen : &brAccentCyan);
            } else {
                char b2[160];
                snprintf(b2, sizeof(b2), "GM: %s (域 %d)  ·  路径延时 %.1f us  ·  %s",
                         shm->ptp_gm_id, (int)shm->ptp_domain, shm->ptp_path_delay_us, ts_lbl_a);
                g.DrawString(utf8_to_wide(b2).c_str(), -1, &fSmall, PointF(rcA.X + SF(14), rcA.Y + SF(47)), &brTextMuted);
            }
        } else if (running) {
            g.DrawString(L"解码器待机或离线中（上电后 <0.2 秒自动重锁并唤醒订阅）", -1, &fUI,
                         PointF(rcA.X + SF(14), rcA.Y + SF(32)), &brAccentAmber);
        } else {
            g.DrawString(L"引擎未启动", -1, &fUI, PointF(rcA.X + SF(14), rcA.Y + SF(32)), &brTextMuted);
        }

        /* Card B */
        RectF rcB(SF(16) + cardW + gap, SF(340), cardW, cardH);
        fill_round_rect(g, rcB, SF(10), brCard);
        draw_round_rect(g, rcB, SF(10), penCard);
        g.DrawString(L"PC 物理网口发包抖动 (TX硬戳) & 解码器 FPGA 实测收流", -1, &fSmall, PointF(rcB.X + SF(14), rcB.Y + SF(8)), &brAccentCyan);
        if (running && shm) {
            const char *tx_tag = (shm->tx_ts_source == 2) ? "1588物理TX戳"
                               : ((shm->tx_ts_source == 1) ? "NDIS内核TX戳" : "发后QPC实测");
            char j1[180];
            snprintf(j1, sizeof(j1), "网口 P50 %.2fus · P99 %.2fus · 峰值 %.1fus [%s]",
                     shm->tx_jitter_p50_us, shm->tx_jitter_p99_us, shm->tx_jitter_max_us, tx_tag);
            StringFormat cardLineSf;
            cardLineSf.SetAlignment(StringAlignmentNear);
            cardLineSf.SetLineAlignment(StringAlignmentCenter);
            cardLineSf.SetTrimming(StringTrimmingEllipsisCharacter);
            cardLineSf.SetFormatFlags(StringFormatFlagsNoWrap);
            g.DrawString(utf8_to_wide(j1).c_str(), -1, &fMono,
                         RectF(rcB.X + SF(14), rcB.Y + SF(25), cardW - SF(24), SF(19)), &cardLineSf, &brTextMain);

            if (shm->hw_hb_online) {
                char hbLine[200];
                snprintf(hbLine, sizeof(hbLine), "FPGA收端 %.1fus · 迟到丢包 %lld · 内核发包 %.1fus · %s%d",
                         shm->hw_fpga_max_lat_us,
                         (long long)(shm->hw_fpga_late_pkts + shm->hw_rx_err_pkts),
                         shm->tx_send_us,
                         (shm->tx_core_id >= 0) ? "Core " : "多核 ",
                         (shm->tx_core_id >= 0) ? (int)shm->tx_core_id : 0);
                bool hwClean = (shm->hw_fpga_late_pkts == 0 && shm->hw_rx_err_pkts == 0);
                g.DrawString(utf8_to_wide(hbLine).c_str(), -1, &fSmall,
                             RectF(rcB.X + SF(14), rcB.Y + SF(45), cardW - SF(24), SF(19)), &cardLineSf,
                             hwClean ? &brAccentGreen : &brAccentAmber);
            } else {
                REAL barX = rcB.X + SF(14), barY = rcB.Y + SF(51), barW = cardW - SF(142), barH = SF(7);
                fill_round_rect(g, RectF(barX, barY, barW, barH), SF(3), brCardAlt);
                double budget = (shm->rx_latency_us > 500) ? (double)shm->rx_latency_us : 5000.0;
                double ratio = shm->tx_jitter_p999_us / budget;
                if (ratio < 0.03) ratio = 0.03;
                if (ratio > 1.0) ratio = 1.0;
                Color hCol = (ratio < 0.35) ? Color(255, 16, 185, 129)
                           : ((ratio < 0.7) ? Color(255, 245, 158, 11) : Color(255, 244, 63, 94));
                SolidBrush brH(hCol);
                fill_round_rect(g, RectF(barX, barY, (REAL)(barW * ratio), barH), SF(3), brH);

                char cstr[48];
                if (shm->tx_core_id >= 0) snprintf(cstr, sizeof(cstr), "隔离核 Core %d", (int)shm->tx_core_id);
                else snprintf(cstr, sizeof(cstr), "自动多核调度");
                g.DrawString(utf8_to_wide(cstr).c_str(), -1, &fSmall,
                             PointF(barX + barW + SF(10), rcB.Y + SF(46)), &brTextMuted);
            }
        } else {
            g.DrawString(L"—", -1, &fUI, PointF(rcB.X + SF(14), rcB.Y + SF(32)), &brTextMuted);
        }

        /* Card C */
        RectF rcC(SF(16), SF(340) + cardH + SF(10), cardW, cardH);
        fill_round_rect(g, rcC, SF(10), brCard);
        draw_round_rect(g, rcC, SF(10), penCard);
        g.DrawString(L"AES67 组播流广播 & 防爆音卫士", -1, &fSmall, PointF(rcC.X + SF(14), rcC.Y + SF(8)), &brAccentCyan);
        if (running && shm) {
            char s1[180];
            snprintf(s1, sizeof(s1), "%d 条流 (%.1f Mbps · %dB/包)   ·   已发 %lld 包",
                     (int)shm->num_flows, shm->wire_bitrate_mbps,
                     (int)shm->packet_payload_bytes, (long long)shm->tx_packets_sent);
            g.DrawString(utf8_to_wide(s1).c_str(), -1, &fMono, PointF(rcC.X + SF(14), rcC.Y + SF(27)), &brTextMain);

            char s2[220];
            snprintf(s2, sizeof(s2), "%s (%s:%d)%s  |  欠载 %lld · 过载 %lld · 防削波护航 %lld",
                     shm->stream_names[0], shm->flow_ips[0], (int)shm->rtp_port,
                     (shm->num_flows > 1 ? " 等" : ""),
                     (long long)shm->stat_underruns, (long long)shm->stat_overruns,
                     (long long)shm->stat_anticlip_hits);
            bool clean = (shm->stat_underruns == 0 && shm->stat_overruns == 0);
            g.DrawString(utf8_to_wide(s2).c_str(), -1, &fSmall, PointF(rcC.X + SF(14), rcC.Y + SF(47)),
                         clean ? &brAccentGreen : &brAccentAmber);
        } else {
            g.DrawString(L"—", -1, &fUI, PointF(rcC.X + SF(14), rcC.Y + SF(32)), &brTextMuted);
        }

        /* Card D */
        RectF rcD(SF(16) + cardW + gap, SF(340) + cardH + SF(10), cardW, cardH);
        fill_round_rect(g, rcD, SF(10), brCard);
        draw_round_rect(g, rcD, SF(10), penCard);
        g.DrawString(L"ASIO 宿主连接与环形缓冲水位", -1, &fSmall, PointF(rcD.X + SF(14), rcD.Y + SF(8)), &brAccentCyan);
        if (running && shm && shm->client_active) {
            char a1[160];
            snprintf(a1, sizeof(a1), "%s (PID %d)   ·   %d 通道   ·   缓冲 %d 帧",
                     shm->client_name[0] ? shm->client_name : "ASIO Host",
                     (int)shm->client_pid, (int)shm->client_channels, (int)shm->client_buffer_size);
            g.DrawString(utf8_to_wide(a1).c_str(), -1, &fMono, PointF(rcD.X + SF(14), rcD.Y + SF(27)), &brAccentGreen);

            char a2[128];
            snprintf(a2, sizeof(a2), "状态: %s   ·   抗抖动环形缓冲余量: %d 帧 (%.1f ms)",
                     shm->client_streaming ? "正在无损推流" : "已连接(待机)",
                     (int)shm->ring_fill_frames,
                     (double)shm->ring_fill_frames * 1000.0 / (double)(shm->sample_rate > 0 ? shm->sample_rate : 48000));
            g.DrawString(utf8_to_wide(a2).c_str(), -1, &fSmall, PointF(rcD.X + SF(14), rcD.Y + SF(47)), &brTextMuted);
        } else if (running) {
            g.DrawString(L"空闲待机（持续发送全 0 数字静音保活，Dante 订阅永不掉锁）", -1, &fUI,
                         PointF(rcD.X + SF(14), rcD.Y + SF(32)), &brTextMuted);
        } else if (shm && shm->last_error[0]) {
            SolidBrush brErr(Color(255, 248, 113, 113));
            g.DrawString(utf8_to_wide(shm->last_error).c_str(), -1, &fSmall,
                         PointF(rcD.X + SF(14), rcD.Y + SF(32)), &brErr);
        } else {
            g.DrawString(L"等待宿主接入 (视界 MPV / REAPER / REW)", -1, &fUI,
                         PointF(rcD.X + SF(14), rcD.Y + SF(32)), &brTextMuted);
        }
        } /* end g_pro_mode */

        /* =========================================================
         * 3.5. 32-BIT FLOAT STUDIO DIGITAL PREAMP & ANTI-CLIP CARD
         * ========================================================= */
        REAL preY = g_pro_mode ? SF(496.0f) : SF(190.0f);
        RectF rcPre(SF(16), preY, (REAL)clientW - SF(32), SF(64));
        g_preampCardRc = rcPre;
        fill_round_rect(g, rcPre, SF(11), brCard);
        draw_round_rect(g, rcPre, SF(11), penCard);

        {
            float curGr = shm ? shm->anticlip_cur_gr_db : 0.0f;
            float maxGr = shm ? shm->anticlip_max_gr_db : 0.0f;
            long long acHits = shm ? (long long)shm->stat_anticlip_hits : 0;
            wchar_t preTitle[180];
            if (curGr < -0.05f) {
                _snwprintf(preTitle, 180, L"32-bit 无损数字前级  ·  ★ 前瞻防削波正在无损护航 (实时压限 %.1f dB)", curGr);
                g.DrawString(preTitle, -1, &fSec, PointF(rcPre.X + SF(14), rcPre.Y + SF(7)), &brAccentAmber);
            } else if (acHits > 0) {
                _snwprintf(preTitle, 180, L"32-bit 无损数字前级  ·  前瞻防削波已护航 %lld 次 (最大压限 %.1f dB)", acHits, maxGr);
                g.DrawString(preTitle, -1, &fSec, PointF(rcPre.X + SF(14), rcPre.Y + SF(7)), &brAccentCyan);
            } else {
                g.DrawString(L"32-bit 无损数字前级  ·  1ms 前瞻联动防削波 & 纯后级保护", -1, &fSec,
                             PointF(rcPre.X + SF(14), rcPre.Y + SF(7)), &brAccentCyan);
            }
        }

        {
            int apiPort = g_preview_mock ? 18670 : aes67_api_get_port(g_api_srv);
            wchar_t apiTxt[128];
            if (apiPort > 0) {
                _snwprintf(apiTxt, 128, L"✓ 视界 MPV 本地联动已就绪 (127.0.0.1:%d)", apiPort);
            } else {
                wcscpy(apiTxt, L"○ 本地联动 API 未启用");
            }
            StringFormat apiRsf;
            apiRsf.SetAlignment(StringAlignmentFar);
            apiRsf.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(apiTxt, -1, &fSmall,
                         RectF(rcPre.X + SF(430), rcPre.Y + SF(6), rcPre.Width - SF(444), SF(18)),
                         &apiRsf, (apiPort > 0) ? &brAccentGreen : &brTextMuted);
        }

        /* Interactive Studio Fader Track (x = 30..256+ew, w = 226+ew) */
        {
            float curVolDb = shm ? shm->master_vol_db : g_cfg.master_vol_db;
            float maxVolDb = shm ? shm->max_vol_db    : g_cfg.max_vol_db;
            bool  isMuted  = (shm ? shm->master_mute  : g_cfg.master_mute) != 0;
            bool  isDimmed = (shm ? shm->master_dim   : 0) != 0;
            bool  acOn     = (shm ? shm->anticlip_enabled : g_cfg.anticlip_enabled) != 0;
            float curGrDb  = shm ? shm->anticlip_cur_gr_db : 0.0f;
            if (curVolDb > maxVolDb) curVolDb = maxVolDb;

            float volNorm = aes67_vol_db_to_pct(curVolDb) * 0.01f;
            float maxNorm = aes67_vol_db_to_pct(maxVolDb) * 0.01f;
            if (volNorm < 0.0f) volNorm = 0.0f;
            if (volNorm > maxNorm) volNorm = maxNorm;

            REAL trX = SF(30), trY = preY + SF(38), trW = SF(226.0f + ew), trH = SF(8);
            g_volTrackRc = RectF(trX, preY + SF(27), trW, SF(28));

            SolidBrush brTrBg(Color(255, 11, 16, 26));
            Pen penTr(Color(255, 36, 50, 74), 1.0f);
            fill_round_rect(g, RectF(trX, trY, trW, trH), SF(4), brTrBg);

            if (maxNorm < 0.995f) {
                REAL lockX = trX + trW * maxNorm;
                SolidBrush brLockZone(Color(75, 190, 24, 60));
                fill_round_rect(g, RectF(lockX, trY, (trX + trW) - lockX, trH), SF(3), brLockZone);
            }

            REAL fillW = trW * volNorm;
            if (fillW > SF(3.0f)) {
                Color cL = isMuted ? Color(255, 100, 116, 139)
                         : (isDimmed ? Color(255, 217, 119, 6) : Color(255, 14, 165, 233));
                Color cR = isMuted ? Color(255, 148, 163, 184)
                         : (isDimmed ? Color(255, 245, 158, 11) : Color(255, 16, 185, 129));
                LinearGradientBrush fGrad(PointF(trX, trY), PointF(trX + fillW, trY), cL, cR);
                fill_round_rect(g, RectF(trX, trY, fillW, trH), SF(4), fGrad);
            }
            draw_round_rect(g, RectF(trX, trY, trW, trH), SF(4), penTr);

            if (maxNorm < 0.995f) {
                REAL lx = trX + trW * maxNorm;
                Pen lockPen(Color(255, 244, 63, 94), SF(2.0f));
                g.DrawLine(&lockPen, lx, trY - SF(4), lx, trY + trH + SF(4));
            }

            REAL kx = trX + fillW;
            REAL ky = trY + trH * 0.5f;
            bool slHov = g_draggingVol || (g_openDropId == CWID_NONE && g_hoverId == CSLIDER_MASTER_VOL);
            SolidBrush brThumbGlow(slHov ? Color(80, 56, 189, 248) : Color(40, 56, 189, 248));
            g.FillEllipse(&brThumbGlow, kx - SF(10), ky - SF(10), SF(20), SF(20));
            SolidBrush brThumb(isMuted ? Color(255, 203, 213, 225) : Color(255, 248, 250, 252));
            Pen penThumb(isMuted ? Color(255, 244, 63, 94) : Color(255, 56, 189, 248), SF(1.8f));
            g.FillEllipse(&brThumb, kx - SF(6.5f), ky - SF(6.5f), SF(13), SF(13));
            g.DrawEllipse(&penThumb, kx - SF(6.5f), ky - SF(6.5f), SF(13), SF(13));
            g_hits.push_back({CSLIDER_MASTER_VOL, g_volTrackRc});

            bool grActive = (acOn && curGrDb < -0.1f && !isMuted);
            RectF rdRc(SF(270.0f + ew), preY + SF(28), SF(116), SF(27));
            Color rdBg  = isMuted  ? Color(55, 190, 24, 60)
                        : ((isDimmed || grActive) ? Color(45, 217, 119, 6) : Color(255, 13, 20, 33));
            Color rdBrd = isMuted  ? Color(255, 244, 63, 94)
                        : ((isDimmed || grActive) ? Color(255, 245, 158, 11) : Color(255, 38, 54, 80));
            Color rdFg  = isMuted  ? Color(255, 253, 164, 175)
                        : ((isDimmed || grActive) ? Color(255, 253, 224, 71) : Color(255, 52, 211, 153));
            SolidBrush brRdBg(rdBg), brRdFg(rdFg);
            Pen penRd(rdBrd, 1.0f);
            fill_round_rect(g, rdRc, SF(6.5f), brRdBg);
            draw_round_rect(g, rdRc, SF(6.5f), penRd);

            wchar_t rdTxt[48];
            if (isMuted || curVolDb <= -79.9f) {
                wcscpy(rdTxt, L"已静音 MUTE");
            } else if (grActive) {
                _snwprintf(rdTxt, 48, L"防削波 %.1fdB", curGrDb);
            } else if (isDimmed) {
                _snwprintf(rdTxt, 48, L"%.1fdB [闪避]", curVolDb - 20.0f);
            } else {
                _snwprintf(rdTxt, 48, L"%.1f dB (%d%%)", curVolDb, (int)roundf(volNorm * 100.0f));
            }
            StringFormat csfRd;
            csfRd.SetAlignment(StringAlignmentCenter);
            csfRd.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(rdTxt, -1, &fMono, rdRc, &csfRd, &brRdFg);

            draw_pill_btn(g, fUI, CBTN_VOL_MUTE,
                          RectF(SF(393.0f + ew), preY + SF(28), SF(54), SF(27)),
                          isMuted ? L"取消静" : L"静音",
                          isMuted ? Color(255, 190, 24, 60) : Color(255, 24, 34, 52),
                          isMuted ? Color(255, 225, 29, 72) : Color(255, 36, 51, 76),
                          isMuted ? Color(255, 244, 63, 94) : Color(255, 48, 66, 94),
                          Color(255, 248, 250, 252), 6.5f);

            draw_pill_btn(g, fUI, CBTN_VOL_DIM,
                          RectF(SF(453.0f + ew), preY + SF(28), SF(78), SF(27)),
                          L"闪避-20dB",
                          isDimmed ? Color(255, 180, 83, 9)  : Color(255, 24, 34, 52),
                          isDimmed ? Color(255, 217, 119, 6) : Color(255, 36, 51, 76),
                          isDimmed ? Color(255, 251, 191, 36): Color(255, 48, 66, 94),
                          Color(255, 241, 245, 249), 6.5f);

            g.DrawString(L"上限锁", -1, &fSmall, PointF(SF(539.0f + ew), preY + SF(34)), &brTextMuted);
            draw_selector_pill(g, fSmall, CDROP_VOL_MAX,
                               RectF(SF(580.0f + ew), preY + SF(28), SF(112), SF(27)),
                               kVolMaxItems[g_sel_vol_max]);

            draw_toggle_switch(g, fSmall, CTOG_ANTICLIP, SF(702.0f + ew), preY + SF(32),
                               acOn, L"防削波", SF(88));

            draw_toggle_switch(g, fSmall, CTOG_MEDIA_KEYS, SF(802.0f + ew), preY + SF(32),
                               g_cfg.media_keys_enabled != 0, L"遥控音量", SF(106));
        }

        /* =========================================================
         * 4. PRO STUDIO LED PEAK-HOLD METER BRIDGE
         * ========================================================= */
        REAL mCardY = g_pro_mode ? SF(568.0f) : SF(264.0f);
        REAL mCardH = g_pro_mode ? SF(194.0f + eh) : SF(218.0f + eh);
        RectF rcM(SF(16), mCardY, (REAL)clientW - SF(32), mCardH);
        fill_round_rect(g, rcM, SF(12), brCard);
        draw_round_rect(g, rcM, SF(12), penCard);

        int total_ch = g_cfg.num_channels;
        if (total_ch < 1) total_ch = 1;
        if (total_ch > AES67VSC_MAX_CHANNELS) total_ch = AES67VSC_MAX_CHANNELS;

        int rows = (total_ch <= 16) ? 1 : 2;
        int cols = (total_ch + rows - 1) / rows;

        bool hasDecoderSpkLabel = false;
        if (rows == 1) {
            for (int c = 0; c < total_ch; c++) {
                wchar_t tmpSpk[32] = {0};
                route_ui_get_speaker_label(c, tmpSpk, 32);
                if (tmpSpk[0]) { hasDecoderSpkLabel = true; break; }
            }
        }

        int activeToneCh = (running && shm) ? shm->test_tone_channel : -1;
        wchar_t mTitle[160];
        if (activeToneCh >= 0) {
            wchar_t spk[32] = {0};
            route_ui_get_speaker_label(activeToneCh, spk, 32);
            if (spk[0]) {
                _snwprintf(mTitle, 160, L"实时通道电平桥 (%d 通道)  ·  ▶ 正在单独测试 Ch %02d [%ls] (再次点击柱条即停)",
                           g_cfg.num_channels, activeToneCh + 1, spk);
            } else {
                _snwprintf(mTitle, 160, L"实时通道电平桥 (%d 通道)  ·  ▶ 正在单独测试 Ch %02d (再次点击柱条或点下方按钮即停)",
                           g_cfg.num_channels, activeToneCh + 1);
            }
        } else if (hasDecoderSpkLabel) {
            _snwprintf(mTitle, 160, L"实时通道电平桥 (%d 通道 · dBFS)  —  已同步解码器音箱名，点击任意柱条即可单独测箱",
                       g_cfg.num_channels);
        } else {
            _snwprintf(mTitle, 160, L"实时通道电平桥 (%d 通道 · dBFS)  —  标准声道视图，点击任意柱条即可单独测箱",
                       g_cfg.num_channels);
        }
        g.DrawString(mTitle, -1, &fSec, PointF(rcM.X + SF(16), rcM.Y + SF(11)),
                     activeToneCh >= 0 ? &brAccentAmber : &brAccentCyan);
        bool hasAnySpkLabel = hasDecoderSpkLabel || (rows == 1 && get_standard_layout_role(total_ch, 0)[0] != L'\0');
        REAL bottomLabelReserve = (rows == 1 && hasAnySpkLabel) ? SF(34) : SF(22);

        REAL mLeft = rcM.X + SF(44);
        REAL mRight = rcM.X + rcM.Width - SF(16);
        REAL mTop = rcM.Y + SF(38);
        REAL mBot = rcM.Y + rcM.Height - SF(8);
        REAL rowH = (mBot - mTop) / (REAL)rows;

        if (rows == 1) {
            const wchar_t *marks[] = {L"  0", L"-12", L"-24", L"-42", L"-60"};
            float mdbs[] = {0.0f, -12.0f, -24.0f, -42.0f, -60.0f};
            REAL bTop = mTop + SF(2);
            REAL bBot = mTop + rowH - bottomLabelReserve;
            Pen gridPen(Color(70, 51, 65, 85), 1.0f);
            for (int m = 0; m < 5; m++) {
                float norm = (mdbs[m] + 60.0f) / 60.0f;
                REAL yy = bBot - norm * (bBot - bTop);
                g.DrawString(marks[m], -1, &fMeter, PointF(rcM.X + SF(10), yy - SF(6)), &brTextMuted);
                g.DrawLine(&gridPen, mLeft, yy, mRight, yy);
            }
        }

        uint64_t now_ms = GetTickCount64();
        SolidBrush brWell(Color(255, 11, 16, 26));
        Pen penLedSlot(Color(110, 22, 32, 48), 1.0f);
        Pen penWell(Color(255, 32, 45, 66), 1.0f);
        Pen penActiveTone(Color(255, 56, 189, 248), 2.0f);
        Pen penHoverMeter(Color(190, 125, 211, 252), 1.3f);
        Pen penPeakHold(Color(240, 248, 250, 252), 1.8f);

        g_meterRects.resize((size_t)total_ch);

        for (int c = 0; c < total_ch; c++) {
            int r = c / cols;
            int col = c % cols;
            REAL slotW = (mRight - mLeft) / (REAL)cols;
            REAL pad = (cols > 24) ? SF(2.0f) : SF(4.5f);
            REAL barW = slotW - pad * 2.0f;
            if (barW < SF(6.0f)) barW = SF(6.0f);

            REAL x = mLeft + (REAL)col * slotW + pad;
            REAL top = mTop + (REAL)r * rowH + SF(2);
            REAL bot = top + rowH - bottomLabelReserve;

            RectF wellRc(x, top, barW, bot - top);
            RectF clickRc(x - SF(2), top, barW + SF(4), rowH - SF(2));
            g_meterRects[(size_t)c] = clickRc;

            fill_round_rect(g, wellRc, SF(4.5f), brWell);

            /* Subtle unlit studio LED segment dividers inside each meter well (crisp integer horizontal lines) */
            int segs = (rows == 1) ? 16 : 8;
            g.SetSmoothingMode(SmoothingModeNone);
            for (int sg = 1; sg < segs; sg++) {
                int sy = (int)(wellRc.Y + (wellRc.Height * (REAL)sg) / (REAL)segs);
                g.DrawLine(&penLedSlot, (int)(wellRc.X + 2.0f), sy, (int)(wellRc.X + wellRc.Width - 2.0f), sy);
            }
            g.SetSmoothingMode(SmoothingModeAntiAlias);

            float raw_db = (running && shm) ? shm->peak_db[c] : -120.0f;
            if (raw_db >= g_smoothDb[c]) {
                g_smoothDb[c] = raw_db;
            } else {
                g_smoothDb[c] -= 1.25f;
                if (g_smoothDb[c] < raw_db) g_smoothDb[c] = raw_db;
            }
            if (raw_db >= g_peakHoldDb[c] || (now_ms - g_peakHoldTick[c]) > 1800) {
                if (raw_db >= g_peakHoldDb[c]) {
                    g_peakHoldDb[c] = raw_db;
                    g_peakHoldTick[c] = now_ms;
                } else {
                    g_peakHoldDb[c] -= 0.9f;
                    if (g_peakHoldDb[c] < -120.0f) g_peakHoldDb[c] = -120.0f;
                }
            }

            float norm = (g_smoothDb[c] + 60.0f) / 60.0f;
            if (norm < 0.0f) norm = 0.0f;
            if (norm > 1.0f) norm = 1.0f;
            REAL fillH = norm * wellRc.Height;

            if (fillH > 1.0f) {
                RectF fillRc(wellRc.X + 1.5f, wellRc.Y + wellRc.Height - fillH,
                             wellRc.Width - 3.0f, fillH);
                Color cBot(255, 16, 185, 129);
                Color cTop = (g_smoothDb[c] > -3.0f) ? Color(255, 244, 63, 94)
                           : ((g_smoothDb[c] > -14.0f) ? Color(255, 245, 158, 11)
                                                       : Color(255, 52, 211, 153));
                LinearGradientBrush barGrad(
                    PointF(wellRc.X, wellRc.Y + wellRc.Height),
                    PointF(wellRc.X, wellRc.Y), cBot, cTop);
                fill_round_rect(g, fillRc, SF(3.5f), barGrad);

                /* Crisp LED segment cuts over active bar */
                Pen penActiveCut(Color(95, 11, 16, 26), 1.0f);
                g.SetSmoothingMode(SmoothingModeNone);
                for (int sg = 1; sg < segs; sg++) {
                    REAL sy = wellRc.Y + (wellRc.Height * (REAL)sg) / (REAL)segs;
                    if (sy >= fillRc.Y) {
                        int isy = (int)sy;
                        g.DrawLine(&penActiveCut, (int)(wellRc.X + 1.5f), isy, (int)(wellRc.X + wellRc.Width - 1.5f), isy);
                    }
                }
                g.SetSmoothingMode(SmoothingModeAntiAlias);
            }

            float holdNorm = (g_peakHoldDb[c] + 60.0f) / 60.0f;
            if (holdNorm > 0.02f && holdNorm <= 1.0f) {
                REAL hy = wellRc.Y + wellRc.Height - holdNorm * wellRc.Height;
                g.DrawLine(&penPeakHold, wellRc.X + 2.0f, hy, wellRc.X + wellRc.Width - 2.0f, hy);
            }

            if (activeToneCh == c) {
                draw_round_rect(g, wellRc, SF(4.5f), penActiveTone);
            } else if (g_openDropId == CWID_NONE && g_hoverMeter == c) {
                draw_round_rect(g, wellRc, SF(4.5f), penHoverMeter);
            } else {
                draw_round_rect(g, wellRc, SF(4.5f), penWell);
            }

            wchar_t chLbl[8];
            _snwprintf(chLbl, 8, (cols > 24) ? L"%d" : L"%02d", c + 1);
            StringFormat csf;
            csf.SetAlignment(StringAlignmentCenter);
            RectF lblRc(x - SF(3), bot + SF(2), barW + SF(6), SF(14));
            g.DrawString(chLbl, -1, &fMeter, lblRc, &csf,
                         (activeToneCh == c) ? &brAccentCyan : &brTextMuted);

            if (rows == 1 && hasAnySpkLabel) {
                wchar_t spk[32] = {0};
                if (hasDecoderSpkLabel) {
                    route_ui_get_speaker_label(c, spk, 32);
                } else {
                    const wchar_t *stdRole = get_standard_layout_role(total_ch, c);
                    if (stdRole[0]) _snwprintf(spk, 32, L"%ls", stdRole);
                }
                if (spk[0]) {
                    SolidBrush brSpk((activeToneCh == c) ? Color(255, 253, 224, 71)
                                   : (hasDecoderSpkLabel ? Color(255, 125, 211, 252) : Color(255, 148, 163, 184)));
                    RectF spkRc(x - SF(5), bot + SF(16), barW + SF(10), SF(15));
                    g.DrawString(spk, -1, &fSpk, spkRc, &csf, &brSpk);
                }
            }
        }

        /* =========================================================
         * 5. BOTTOM SPEAKER TEST & AUTO-TOUR BAR
         * ========================================================= */
        REAL by = g_pro_mode ? SF(771.0f + eh) : SF(492.0f + eh);
        REAL bty = by + SF(5.0f);
        g.DrawString(L"测试信号:", -1, &fUI, PointF(SF(20), bty), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_TONE_TYPE, RectF(SF(84), by, SF(166), SF(28)),
                           kToneTypeItems[g_sel_tone_type]);

        g.DrawString(L"安全音量:", -1, &fUI, PointF(SF(262), bty), &brTextMuted);
        draw_selector_pill(g, fUI, CDROP_TONE_DB, RectF(SF(326), by, SF(158), SF(28)),
                           kToneDbItems[g_sel_tone_db]);

        draw_pill_btn(g, fUI, CBTN_AUTO_TOUR,
                      RectF(SF(496), by, SF(110), SF(28)),
                      g_tour_active ? L"■ 停止巡检" : L"▶ 全通道巡检",
                      g_tour_active ? Color(255, 180, 83, 9)  : Color(255, 14, 116, 144),
                      g_tour_active ? Color(255, 217, 119, 6) : Color(255, 8, 145, 178),
                      g_tour_active ? Color(255, 251, 191, 36): Color(255, 56, 189, 248),
                      Color(255, 255, 255, 255), 7.0f);

        draw_pill_btn(g, fUI, CBTN_STOP_TONE,
                      RectF(SF(614), by, SF(98), SF(28)),
                      L"静音 / 停止",
                      (activeToneCh >= 0 && !g_tour_active) ? Color(255, 190, 24, 60) : Color(255, 24, 34, 52),
                      (activeToneCh >= 0 && !g_tour_active) ? Color(255, 225, 29, 72) : Color(255, 36, 51, 76),
                      Color(255, 48, 66, 94), Color(255, 241, 245, 249), 7.0f);

        StringFormat rsf;
        rsf.SetAlignment(StringAlignmentFar);
        rsf.SetLineAlignment(StringAlignmentCenter);
        rsf.SetFormatFlags(StringFormatFlagsNoWrap);
        RectF tipRc(SF(714), by, (REAL)clientW - SF(730), SF(28));
        g.DrawString(g_pro_mode ? L"关闭窗口自动驻留托盘持续保活" : L"关闭驻留托盘 · 右上切专业模式",
                     -1, &fSmall, tipRc, &rsf, &brTextMuted);

        /* =========================================================
         * 6. FLOATING DARK DROPDOWN OVERLAY (if open)
         * ========================================================= */
        if (g_openDropId != CWID_NONE && !g_openDropItems.empty()) {
            /* Subtle drop shadow */
            SolidBrush brShadow(Color(130, 0, 0, 0));
            RectF shRc(g_openDropMenuRc.X + SF(2), g_openDropMenuRc.Y + SF(4),
                       g_openDropMenuRc.Width, g_openDropMenuRc.Height);
            fill_round_rect(g, shRc, SF(9.0f), brShadow);

            SolidBrush brMenu(Color(255, 18, 26, 42));
            Pen penMenu(Color(255, 56, 189, 248), 1.3f);
            fill_round_rect(g, g_openDropMenuRc, SF(8.0f), brMenu);
            draw_round_rect(g, g_openDropMenuRc, SF(8.0f), penMenu);

            StringFormat isf;
            isf.SetAlignment(StringAlignmentNear);
            isf.SetLineAlignment(StringAlignmentCenter);
            isf.SetTrimming(StringTrimmingEllipsisCharacter);
            isf.SetFormatFlags(StringFormatFlagsNoWrap);

            for (size_t i = 0; i < g_openDropItems.size(); i++) {
                RectF itemRc(g_openDropMenuRc.X + SF(4),
                             g_openDropMenuRc.Y + SF(4) + (REAL)i * g_openDropItemH,
                             g_openDropMenuRc.Width - SF(8),
                             g_openDropItemH);
                bool isHov = ((int)i == g_openDropHoverIdx);
                bool isSel = ((int)i == g_openDropCurSel);
                if (isHov) {
                    SolidBrush brHov(Color(255, 30, 58, 95));
                    fill_round_rect(g, itemRc, SF(5.5f), brHov);
                } else if (isSel) {
                    SolidBrush brSel(Color(255, 23, 38, 62));
                    fill_round_rect(g, itemRc, SF(5.5f), brSel);
                }

                if (isSel) {
                    SolidBrush dot(Color(255, 16, 185, 129));
                    g.FillEllipse(&dot, itemRc.X + SF(8), itemRc.Y + itemRc.Height * 0.5f - SF(3.5f), SF(7), SF(7));
                }
                RectF tRc(itemRc.X + SF(22), itemRc.Y, itemRc.Width - SF(28), itemRc.Height);
                SolidBrush itBr(isSel ? Color(255, 125, 211, 252) : Color(255, 241, 245, 249));
                g.DrawString(g_openDropItems[i].c_str(), -1, &fUI, tRc, &isf, &itBr);
            }
        }

        /* =========================================================
         * 7. MODAL "ABOUT & VERSION CENTER" STUDIO OVERLAY CARD
         * ========================================================= */
        if (g_about_open) {
            g_hits.clear();
            g_meterRects.clear();

            SolidBrush brDim(Color(200, 6, 9, 16));
            g.FillRectangle(&brDim, 0, 0, clientW, clientH);

            REAL aw = SF(556.0f), ah = SF(368.0f);
            REAL ax = ((REAL)clientW - aw) * 0.5f;
            REAL ay = ((REAL)clientH - ah) * 0.5f;
            if (ax < SF(12)) ax = SF(12);
            if (ay < SF(12)) ay = SF(12);
            g_aboutCardRc = RectF(ax, ay, aw, ah);

            SolidBrush brSh(Color(160, 0, 0, 0));
            fill_round_rect(g, RectF(ax + SF(4), ay + SF(8), aw, ah), SF(16), brSh);

            LinearGradientBrush abGrad(PointF(ax, ay), PointF(ax + aw, ay + ah),
                                       Color(255, 18, 27, 43), Color(255, 13, 19, 31));
            Pen penAb(Color(255, 56, 189, 248), 1.4f);
            fill_round_rect(g, g_aboutCardRc, SF(14), abGrad);
            draw_round_rect(g, g_aboutCardRc, SF(14), penAb);

            /* Studio 5-bar waveform logo badge */
            RectF lgRc(ax + SF(24), ay + SF(22), SF(48), SF(48));
            LinearGradientBrush lgGrad(PointF(lgRc.X, lgRc.Y), PointF(lgRc.X + lgRc.Width, lgRc.Y + lgRc.Height),
                                       Color(255, 16, 185, 129), Color(255, 2, 132, 199));
            fill_round_rect(g, lgRc, SF(12), lgGrad);
            const float bh[5] = { 0.27f, 0.50f, 0.70f, 0.47f, 0.25f };
            SolidBrush brWhite(Color(255, 255, 255, 255));
            for (int b = 0; b < 5; b++) {
                REAL h = lgRc.Height * bh[b];
                REAL bx = lgRc.X + SF(9.5f) + (REAL)b * SF(6.2f);
                REAL by2 = lgRc.Y + (lgRc.Height - h) * 0.5f;
                fill_round_rect(g, RectF(bx, by2, SF(3.8f), h), SF(1.9f), brWhite);
            }

            g.DrawString(L"AES67 虚拟声卡 Studio", -1, &fAbTitle, PointF(ax + SF(84), ay + SF(22)), &brTextMain);

            wchar_t edTag[64];
            _snwprintf(edTag, 64, L"%ls  ·  %ls", STUDIO_VER_WSTR,
                       g_is_installed_ed ? L"官方正式安装版" : L"绿色免安装便携版");
            g.DrawString(edTag, -1, &fSec, PointF(ax + SF(84), ay + SF(48)), &brAccentGreen);

            draw_pill_btn(g, fBtn, CBTN_ABOUT_CLOSE,
                          RectF(ax + aw - SF(54), ay + SF(18), SF(36), SF(30)),
                          L"✕", Color(255, 24, 34, 52), Color(255, 190, 24, 60),
                          Color(255, 48, 66, 94), Color(255, 226, 232, 240), 7.0f);

            g.DrawString(L"一根网线直连全景声影院与录音棚 · 免装 DVS 与 Dante Controller 的无损网络声卡",
                         -1, &fSmall, PointF(ax + SF(24), ay + SF(80)), &brTextMuted);

            /* Structured Info Panel */
            RectF infoRc(ax + SF(22), ay + SF(106), aw - SF(44), SF(192));
            SolidBrush brInfo(Color(255, 11, 16, 26));
            Pen penInfo(Color(255, 32, 46, 68), 1.0f);
            fill_round_rect(g, infoRc, SF(10), brInfo);
            draw_round_rect(g, infoRc, SF(10), penInfo);

            const wchar_t *tsDesc = (shm && shm->ts_source == 2 && shm->tx_ts_source == 2)
                                  ? L"IEEE 1588 网卡硅片收发双硬件戳"
                                  : ((shm && shm->ts_source == 2) ? L"IEEE 1588 网卡硅片硬件时间戳"
                                  : ((shm && shm->ts_source == 1) ? L"NDIS 内核高精度时间戳" : L"高精度 QPC 硬件计时器"));
            wchar_t rowDrv[160], rowApi[160], rowPath[MAX_PATH + 32];
            _snwprintf(rowDrv, 160, L"%ls  ·  时钟源: %ls",
                       g_asio_registered ? L"✓ 64/32 位 ASIO 驱动已注册" : L"⚠ ASIO 驱动尚未注册", tsDesc);
            int apiP = g_preview_mock ? 18670 : aes67_api_get_port(g_api_srv);
            _snwprintf(rowApi, 160, L"http://127.0.0.1:%d/api/v1  (视界 MPV 原生前级音量直连)", apiP > 0 ? apiP : 18670);
            _snwprintf(rowPath, MAX_PATH + 32, L"%ls", g_exe_dir[0] ? g_exe_dir : L".");

            const wchar_t *keys[5] = { L"当前版本", L"安装目录", L"驱动与时钟", L"本机联动", L"开源许可" };
            const wchar_t *vals[5] = {
                L"v3.9.2 (Windows 64-bit Native · 双套接字1588硬戳与智能零耗版)",
                rowPath,
                rowDrv,
                rowApi,
                L"MIT License · 免费开源 · 纯原生 C11/C++17 零第三方运行库依赖"
            };

            StringFormat valSf;
            valSf.SetAlignment(StringAlignmentNear);
            valSf.SetLineAlignment(StringAlignmentCenter);
            valSf.SetTrimming(StringTrimmingEllipsisPath);
            valSf.SetFormatFlags(StringFormatFlagsNoWrap);
            Pen sepPen(Color(70, 36, 50, 74), 1.0f);

            for (int r = 0; r < 5; r++) {
                REAL ry = infoRc.Y + SF(6) + (REAL)r * SF(36);
                if (r > 0) g.DrawLine(&sepPen, infoRc.X + SF(12), ry, infoRc.X + infoRc.Width - SF(12), ry);
                g.DrawString(keys[r], -1, &fSmall, RectF(infoRc.X + SF(14), ry, SF(74), SF(34)), &valSf, &brAccentCyan);
                g.DrawString(vals[r], -1, &fSmall,
                             RectF(infoRc.X + SF(92), ry, infoRc.Width - SF(104), SF(34)),
                             &valSf, (r == 2 && g_asio_registered) ? &brAccentGreen : &brTextMain);
            }

            /* Modal Footer Action Buttons (including safely tucked ASIO repair/unregister!) */
            REAL fy = ay + ah - SF(50);
            draw_pill_btn(g, fUI, CBTN_ABOUT_GITHUB,
                          RectF(ax + SF(22), fy, SF(132), SF(32)),
                          L"GitHub 开源主页", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                          Color(255, 56, 189, 248), Color(255, 186, 230, 253), 7.5f);

            draw_pill_btn(g, fUI, CBTN_REG_ASIO,
                          RectF(ax + SF(162), fy, SF(104), SF(32)),
                          g_asio_registered ? L"修复注册驱动" : L"注册 ASIO 驱动",
                          Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                          Color(255, 48, 66, 94), Color(255, 226, 232, 240), 7.5f);

            if (g_asio_registered) {
                draw_pill_btn(g, fUI, CBTN_UNREG_ASIO,
                              RectF(ax + SF(274), fy, SF(84), SF(32)),
                              L"注销驱动", Color(255, 24, 34, 52), Color(255, 88, 28, 42),
                              Color(255, 48, 66, 94), Color(255, 180, 192, 210), 7.5f);
            }

            draw_pill_btn(g, fBtn, CBTN_ABOUT_CLOSE,
                          RectF(ax + aw - SF(112), fy, SF(90), SF(32)),
                          L"知道了", Color(255, 2, 132, 199), Color(255, 14, 165, 233),
                          Color(255, 56, 189, 248), Color(255, 255, 255, 255), 7.5f);
        }
    }

    BitBlt(dstDC, 0, 0, clientW, clientH, g_backDC, 0, 0, SRCCOPY);
}

static void layout_edit_controls(void) {
    if (g_editPills.size() < 7) return;
    const float ew = g_extraW;
    struct PillSpec { float x, y, w, h; } specs[7] = {
        { 122.0f,               178.0f, 64.0f,                28.0f }, /* g_edtCh */
        { 274.0f,               178.0f, 58.0f,                28.0f }, /* g_edtChFlow */
        {  86.0f,               216.0f, 128.0f + ew * 0.35f,  28.0f }, /* g_edtStream */
        { 318.0f + ew * 0.35f,  216.0f, 124.0f + ew * 0.35f,  28.0f }, /* g_edtMcast */
        { 498.0f + ew * 0.70f,  216.0f, 64.0f,                28.0f }, /* g_edtPort */
        { 634.0f + ew * 0.70f,  216.0f, 48.0f,                28.0f }, /* g_edtDomain */
        { 472.0f + ew * 0.50f,  254.0f, 74.0f,                28.0f }  /* g_edtBuf */
    };

    int wantFontH = -S(13);
    if (wantFontH > -8) wantFontH = -8;
    if (wantFontH != g_curEditFontH) {
        HFONT nf = CreateFontW(wantFontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        if (nf) {
            HFONT oldF = g_fontEdit;
            g_fontEdit = nf;
            g_curEditFontH = wantFontH;
            for (size_t i = 0; i < g_editPills.size(); i++) {
                SendMessageW(g_editPills[i].hwnd, WM_SETFONT, (WPARAM)g_fontEdit, FALSE);
            }
            if (oldF) DeleteObject(oldF);
        }
    }

    int padX  = S(9);
    int editH = S(18);
    HDWP hdwp = BeginDeferWindowPos((int)g_editPills.size());
    for (int i = 0; i < 7; i++) {
        RectF prc(SF(specs[i].x), SF(specs[i].y), SF(specs[i].w), SF(specs[i].h));
        g_editPills[(size_t)i].pillRc = prc;
        int ex = (int)lroundf(prc.X) + padX;
        int ew_px = (int)lroundf(prc.Width) - padX * 2;
        if (ew_px < 16) ew_px = 16;
        int ey = (int)lroundf(prc.Y) + ((int)lroundf(prc.Height) - editH) / 2 + 1;
        if (hdwp) {
            hdwp = DeferWindowPos(hdwp, g_editPills[(size_t)i].hwnd, NULL,
                                  ex, ey, ew_px, editH, SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            MoveWindow(g_editPills[(size_t)i].hwnd, ex, ey, ew_px, editH, FALSE);
        }
    }
    if (hdwp) EndDeferWindowPos(hdwp);
}

/* Create a borderless inset EDIT window seated seamlessly inside a GDI+ rounded pill */
static HWND make_pill_edit(HWND parent, int id, const wchar_t *txt,
                           int pillX, int pillY, int pillW, int pillH, DWORD extra = 0) {
    RectF prc(SF((float)pillX), SF((float)pillY), SF((float)pillW), SF((float)pillH));
    int padX = S(9);
    int editH = S(18);
    int editY = S(pillY) + (S(pillH) - editH) / 2 + 1;
    HWND hw = CreateWindowExW(0, L"EDIT", txt,
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | extra,
        S(pillX) + padX, editY, S(pillW) - padX * 2, editH,
        parent, (HMENU)(uintptr_t)id, g_hInst, NULL);
    SendMessageW(hw, WM_SETFONT, (WPARAM)g_fontEdit, TRUE);
    g_editPills.push_back({hw, prc});
    return hw;
}

static void create_controls(HWND hwnd) {
    g_editPills.clear();
    g_edtCh     = make_pill_edit(hwnd, IDC_EDT_CH,     L"16",          122, 178, 64,  28, ES_NUMBER | ES_CENTER);
    g_edtChFlow = make_pill_edit(hwnd, IDC_EDT_CHFLOW, L"8",           274, 178, 58,  28, ES_NUMBER | ES_CENTER);
    g_edtStream = make_pill_edit(hwnd, IDC_EDT_STREAM, L"AES67VSC",     86, 216, 128, 28);
    g_edtMcast  = make_pill_edit(hwnd, IDC_EDT_MCAST,  L"239.69.10.1", 318, 216, 124, 28);
    g_edtPort   = make_pill_edit(hwnd, IDC_EDT_PORT,   L"5004",        498, 216, 64,  28, ES_NUMBER | ES_CENTER);
    g_edtDomain = make_pill_edit(hwnd, IDC_EDT_DOMAIN, L"0",           634, 216, 48,  28, ES_NUMBER | ES_CENTER);
    g_edtBuf    = make_pill_edit(hwnd, IDC_EDT_BUF,    L"240",         472, 254, 74,  28, ES_NUMBER | ES_CENTER);
    layout_edit_controls();
    sync_edit_visibility();
}

static void toggle_pro_ui_mode(HWND hwnd) {
    close_dropdown_overlay();
    g_pro_mode = !g_pro_mode;
    save_ui_pref();
    sync_edit_visibility();

    if (!IsZoomed(hwnd) && !IsIconic(hwnd)) {
        RECT wr;
        GetWindowRect(hwnd, &wr);
        RECT cr;
        GetClientRect(hwnd, &cr);
        int curCW = cr.right - cr.left;
        if (curCW < 400) curCW = MulDiv(BASE_W, g_dpi, 96);
        int newCH = (int)lroundf((float)curCW * ((float)cur_base_h() / (float)BASE_W));
        RECT adj = { 0, 0, curCW, newCH };
        AdjustWindowRect(&adj, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE);
        SetWindowPos(hwnd, NULL, wr.left, wr.top,
                     adj.right - adj.left, adj.bottom - adj.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        RECT cr;
        GetClientRect(hwnd, &cr);
        update_main_ui_scale(cr.right - cr.left, cr.bottom - cr.top);
        layout_edit_controls();
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static void open_about_modal(HWND hwnd, bool open) {
    close_dropdown_overlay();
    g_about_open = open;
    sync_edit_visibility();
    InvalidateRect(hwnd, NULL, FALSE);
}

static void open_health_window(HWND hwnd) {
    close_dropdown_overlay();
    HICON hAppIco = LoadIconW(g_hInst, MAKEINTRESOURCEW(101));
    sys_health_show_window(g_hInst, g_dpi, hwnd, hAppIco ? hAppIco : g_iconLocked,
                           &g_healthRep, refresh_sys_health);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void add_tray_icon(HWND hwnd) {
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_iconIdle ? g_iconIdle : LoadIconW(NULL, IDI_APPLICATION);
    wcscpy(g_nid.szTip, L"AES67 虚拟声卡 Studio");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_trayAdded = true;
}

static void show_tray_menu(HWND hwnd) {
    HMENU hMenu = CreatePopupMenu();
    wchar_t abLbl[96];
    _snwprintf(abLbl, 96, L"关于 AES67 虚拟声卡 Studio (%ls · %ls)",
               STUDIO_VER_WSTR, g_is_installed_ed ? L"安装版" : L"便携版");
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_SHOW, L"打开 Studio 主面板");
    AppendMenuW(hMenu, MF_STRING | (g_pro_mode ? MF_CHECKED : 0), ID_TRAY_PRO_MODE, L"显示专业参数视图");
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_TOGGLE,
                aes67_engine_is_running(g_engine) ? L"停止 AES67 引擎" : L"启动 AES67 引擎");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.master_mute ? MF_CHECKED : 0), ID_TRAY_MUTE, L"总输出静音 (Mute)");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_DANTE, L"打开内置解码器路由矩阵 (免 DC)");
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_HEALTH, L"系统音频体检与一键调优");
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_WEB,   L"打开解码器 Web 后台");
    AppendMenuW(hMenu, MF_STRING | (g_autorun_on ? MF_CHECKED : 0), ID_TRAY_AUTORUN, L"开机自动启动");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_ABOUT, abLbl);
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_EXIT,  L"彻底退出程序");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(hMenu);
}

static void apply_and_restart_engine(HWND hwnd) {
    close_dropdown_overlay();
    g_tour_active = false;
    read_cfg_from_controls();
    aes67_config_save(&g_cfg);
    aes67_engine_set_test_tone(g_engine, -1, 0, -42.0f);
    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) {
        g_smoothDb[c] = -120.0f;
        g_peakHoldDb[c] = -120.0f;
    }
    aes67_engine_start(g_engine, &g_cfg);
    route_ui_trigger_bg_sync(true);
    update_tray_state();
    InvalidateRect(hwnd, NULL, FALSE);
}

static void handle_canvas_click(HWND hwnd, int id, RectF zoneRc) {
    if (id >= CDROP_NIC && id <= CDROP_VOL_MAX) {
        open_dropdown_overlay(id, zoneRc);
        return;
    }

    switch (id) {
    case CBTN_START_STOP:
        if (aes67_engine_is_running(g_engine)) {
            aes67_engine_stop(g_engine);
        } else {
            apply_and_restart_engine(hwnd);
        }
        update_tray_state();
        InvalidateRect(hwnd, NULL, FALSE);
        break;
    case CBTN_REG_ASIO:
        run_regsvr32_uac(false);
        break;
    case CBTN_UNREG_ASIO:
        run_regsvr32_uac(true);
        break;
    case CBTN_DANTE_CTRL:
        route_ui_show_window(hwnd);
        break;
    case CBTN_DECODER_WEB:
        open_decoder_web_ui();
        break;
    case CBTN_TOGGLE_PRO:
        toggle_pro_ui_mode(hwnd);
        return;
    case CBTN_ABOUT:
        open_about_modal(hwnd, true);
        return;
    case CBTN_ABOUT_CLOSE:
        open_about_modal(hwnd, false);
        return;
    case CBTN_ABOUT_GITHUB:
        ShellExecuteW(hwnd, L"open", L"https://github.com/sunweike/aes67-virtual-asio", NULL, NULL, SW_SHOWNORMAL);
        return;
    case CBTN_SYS_HEALTH:
        open_health_window(hwnd);
        return;
    case CBTN_REFRESH_NIC:
        refresh_nics();
        refresh_sys_health();
        break;
    case CBTN_APPLY:
        apply_and_restart_engine(hwnd);
        break;
    case CBTN_RESET_STATS:
        aes67_engine_reset_stats(g_engine);
        for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) g_peakHoldDb[c] = -120.0f;
        break;
    case CBTN_AUTO_TOUR:
        if (g_tour_active) {
            g_tour_active = false;
            aes67_engine_set_test_tone(g_engine, -1, g_sel_tone_type, get_selected_tone_db());
        } else if (aes67_engine_is_running(g_engine)) {
            g_tour_active = true;
            g_tour_ch = 0;
            g_tour_step_ms = GetTickCount64();
            aes67_engine_set_test_tone(g_engine, 0, g_sel_tone_type, get_selected_tone_db());
        }
        break;
    case CBTN_STOP_TONE:
        g_tour_active = false;
        aes67_engine_set_test_tone(g_engine, -1, g_sel_tone_type, get_selected_tone_db());
        break;
    case CBTN_VOL_MUTE: {
        Aes67Shm *shm = aes67_engine_shm(g_engine);
        apply_gui_preamp_change(g_cfg.master_vol_db, g_cfg.max_vol_db,
                                !g_cfg.master_mute, shm ? shm->master_dim : 0, true);
        break;
    }
    case CBTN_VOL_DIM: {
        Aes67Shm *shm = aes67_engine_shm(g_engine);
        int nextDim = (shm && shm->master_dim) ? 0 : 1;
        apply_gui_preamp_change(g_cfg.master_vol_db, g_cfg.max_vol_db,
                                g_cfg.master_mute, nextDim, false);
        break;
    }
    case CTOG_ANTICLIP:
        g_cfg.anticlip_enabled = !g_cfg.anticlip_enabled;
        aes67_config_save(&g_cfg);
        if (aes67_engine_shm(g_engine))
            aes67_engine_shm(g_engine)->anticlip_enabled = g_cfg.anticlip_enabled;
        break;
    case CTOG_MEDIA_KEYS:
        g_cfg.media_keys_enabled = !g_cfg.media_keys_enabled;
        update_media_key_hook();
        aes67_config_save(&g_cfg);
        break;
    case CTOG_AUTORUN:
        set_autorun_enabled(!g_autorun_on);
        break;
    case CTOG_AUTOENGINE:
        g_cfg.auto_start_engine = !g_cfg.auto_start_engine;
        aes67_config_save(&g_cfg);
        break;
    case CTOG_PINCORE:
        g_cfg.pin_tx_core = !g_cfg.pin_tx_core;
        aes67_config_save(&g_cfg);
        if (aes67_engine_is_running(g_engine)) apply_and_restart_engine(hwnd);
        break;
    case CTOG_DITHER:
        g_cfg.dither_enabled = !g_cfg.dither_enabled;
        aes67_config_save(&g_cfg);
        if (aes67_engine_shm(g_engine))
            aes67_engine_shm(g_engine)->dither_enabled = g_cfg.dither_enabled;
        break;
    case CTOG_SILENCE_GATE:
        g_cfg.silence_gate_enabled = !g_cfg.silence_gate_enabled;
        aes67_config_save(&g_cfg);
        if (aes67_engine_shm(g_engine))
            aes67_engine_shm(g_engine)->silence_gate_enabled = g_cfg.silence_gate_enabled;
        break;
    case CPRESET_2:
    case CPRESET_6:
    case CPRESET_8:
    case CPRESET_10:
    case CPRESET_12:
    case CPRESET_16:
    case CPRESET_24:
    case CPRESET_32:
    case CPRESET_64: {
        int ch = (id == CPRESET_2) ? 2 : (id == CPRESET_6) ? 6 :
                 (id == CPRESET_8) ? 8 : (id == CPRESET_10) ? 10 :
                 (id == CPRESET_12) ? 12 : (id == CPRESET_16) ? 16 :
                 (id == CPRESET_24) ? 24 : (id == CPRESET_32) ? 32 : 64;
        wchar_t tmp[16];
        _snwprintf(tmp, 16, L"%d", ch);
        SetWindowTextW(g_edtCh, tmp);
        apply_and_restart_engine(hwnd);
        break;
    }
    default:
        break;
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_msgShow && g_msgShow != 0) {
        if (aes67_engine_shm(g_engine)) aes67_engine_shm(g_engine)->ui_visible = 1;
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return 0;
    }
    if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated != 0) {
        /* Self-heal system tray icon automatically if Windows explorer.exe restarts */
        g_trayAdded = false;
        g_lastTrayState = -1;
        add_tray_icon(hwnd);
        update_tray_state();
        return 0;
    }

    switch (msg) {
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
            /* Auto-rejoin PTPv2/ConMon IGMP multicast, burst SAP & heal routes after Sleep/Hibernate */
            refresh_nics();
            aes67_engine_notify_power_resume(g_engine);
            route_ui_trigger_bg_sync(true);
            refresh_sys_health();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return TRUE;
    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        /* Blend Win11 titlebar & border seamlessly into our obsidian background (#0B0F17) */
        COLORREF capCol = RGB(11, 15, 23);
        COLORREF txtCol = RGB(226, 232, 240);
        COLORREF brdCol = RGB(34, 47, 68);
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &capCol, sizeof(capCol));
        DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR,    &txtCol, sizeof(txtCol));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR,  &brdCol, sizeof(brdCol));

        RECT crc;
        GetClientRect(hwnd, &crc);
        update_main_ui_scale(crc.right - crc.left, crc.bottom - crc.top);

        create_controls(hwnd);
        sync_controls_from_cfg();
        aes67_engine_set_preamp(g_engine, g_cfg.master_vol_db, g_cfg.max_vol_db, g_cfg.master_mute, 0);
        if (aes67_engine_shm(g_engine))
            aes67_engine_shm(g_engine)->anticlip_enabled = g_cfg.anticlip_enabled;
        if (g_cfg.api_enabled) {
            g_api_srv = aes67_api_start(g_engine, g_cfg.api_port);
        }
        update_media_key_hook();
        add_tray_icon(hwnd);
        route_ui_init(g_hInst, g_dpi, hwnd, g_engine, &g_cfg, g_iconLocked);
        if (g_cfg.auto_start_engine) {
            aes67_engine_start(g_engine, &g_cfg);
        }
        refresh_sys_health();
        route_ui_trigger_bg_sync(true);
        update_tray_state();
        SetTimer(hwnd, TIMER_UI_REFRESH, 50, NULL);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        int minH = g_pro_mode ? 585 : 410;
        RECT mr = {0, 0, MulDiv(680, g_dpi, 96), MulDiv(minH, g_dpi, 96)};
        AdjustWindowRect(&mr, WS_OVERLAPPEDWINDOW, FALSE);
        mmi->ptMinTrackSize.x = mr.right - mr.left;
        mmi->ptMinTrackSize.y = mr.bottom - mr.top;
        return 0;
    }

    case WM_DPICHANGED: {
        g_dpi = HIWORD(wParam);
        if (g_dpi < 96) g_dpi = 96;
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
            close_dropdown_overlay();
            int cw = LOWORD(lParam);
            int ch = HIWORD(lParam);
            update_main_ui_scale(cw, ch);
            layout_edit_controls();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, RGB(241, 245, 249));
        SetBkColor(hdc, RGB(22, 32, 50));
        return (LRESULT)g_brEditBg;
    }

    case WM_TIMER:
        if (wParam == TIMER_UI_REFRESH) {
            static int s_lastShieldCore = -2;
            Aes67Shm *curShm = aes67_engine_shm(g_engine);
            if (curShm && curShm->tx_core_id >= 1 && curShm->tx_core_id != s_lastShieldCore) {
                if (aes67_engine_shield_current_thread(g_engine))
                    s_lastShieldCore = curShm->tx_core_id;
            }
            if (g_tour_active) {
                if (!aes67_engine_is_running(g_engine)) {
                    g_tour_active = false;
                } else {
                    uint64_t now = GetTickCount64();
                    if (now - g_tour_step_ms >= 1350) {
                        g_tour_step_ms = now;
                        g_tour_ch++;
                        if (g_tour_ch >= g_cfg.num_channels) {
                            g_tour_active = false;
                            aes67_engine_set_test_tone(g_engine, -1, g_sel_tone_type, get_selected_tone_db());
                        } else {
                            aes67_engine_set_test_tone(g_engine, g_tour_ch, g_sel_tone_type, get_selected_tone_db());
                        }
                    }
                }
            }
            update_tray_state();
            route_ui_trigger_bg_sync(false);
            /* Sync live preamp volume/mute changes arriving from VisionMPV local HTTP API */
            {
                Aes67Shm *shm = aes67_engine_shm(g_engine);
                if (shm && shm->preamp_DirtySeq != g_lastPreampSeq) {
                    g_lastPreampSeq = shm->preamp_DirtySeq;
                    g_cfg.master_vol_db    = shm->master_vol_db;
                    g_cfg.max_vol_db       = shm->max_vol_db;
                    g_cfg.master_mute      = shm->master_mute;
                    g_cfg.anticlip_enabled = shm->anticlip_enabled;
                    g_sel_vol_max          = match_vol_max_index(g_cfg.max_vol_db);
                    g_volSavePending    = true;
                    g_volLastChangeMs   = GetTickCount64();
                }
                if (g_volSavePending && !g_draggingVol && (GetTickCount64() - g_volLastChangeMs) >= 1200) {
                    aes67_config_save(&g_cfg);
                    g_volSavePending = false;
                }
            }
            /* Auto-refresh cached NIC link speed/up state when decoder powers ON/OFF */
            {
                static uint64_t s_lastNicCheckMs = 0;
                uint64_t nowMs = GetTickCount64();
                if (g_openDropId == CWID_NONE && (nowMs - s_lastNicCheckMs) >= 2500) {
                    s_lastNicCheckMs = nowMs;
                    if (g_sel_nic >= 0 && g_sel_nic < g_nic_count) {
                        int curUp = aes67_nic_is_link_up(g_nics[g_sel_nic].if_index);
                        if (curUp != g_nics[g_sel_nic].is_up) {
                            refresh_nics();
                        }
                    }
                }
            }
            int visTier = compute_window_visibility_tier(hwnd);
            {
                Aes67Shm *shmVis = aes67_engine_shm(g_engine);
                if (shmVis) {
                    int anyUiVis = (visTier > 0 || sys_health_get_hwnd() != NULL || route_ui_get_hwnd() != NULL) ? 1 : 0;
                    shmVis->ui_visible = anyUiVis;
                }
            }
            if (visTier > 0) {
                g_uiTimerTick++;
                Aes67Shm *shm = aes67_engine_shm(g_engine);
                bool metersActive = g_tour_active || (shm && shm->test_tone_channel >= 0);
                if (!metersActive) {
                    int nch = g_cfg.num_channels;
                    if (nch > AES67VSC_MAX_CHANNELS) nch = AES67VSC_MAX_CHANNELS;
                    for (int c = 0; c < nch; c++) {
                        float rdb = shm ? shm->peak_db[c] : -120.0f;
                        if (rdb > -61.0f || g_smoothDb[c] > -61.0f || g_peakHoldDb[c] > -59.5f) {
                            metersActive = true;
                            break;
                        }
                    }
                }

                bool needPaint = false;
                if (visTier == 2) {
                    /* Active foreground: 20 FPS when meters moving, 2.2 FPS (450ms) when silent */
                    needPaint = metersActive ? true : ((g_uiTimerTick % 9) == 0);
                } else {
                    /* Background (partially visible behind another app): 5 FPS when moving, 1.2 FPS when silent */
                    needPaint = metersActive ? ((g_uiTimerTick % 4) == 0) : ((g_uiTimerTick % 16) == 0);
                }
                if (needPaint) {
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
        } else if (wParam == TIMER_AUTO_ROUTER) {
            KillTimer(hwnd, TIMER_AUTO_ROUTER);
            route_ui_show_window(hwnd);
        }
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        render_studio_ui(hdc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);

        if (g_draggingVol && g_volTrackRc.Width > 10.0f) {
            float t = (float)((mx - g_volTrackRc.X) / g_volTrackRc.Width);
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float db = aes67_vol_pct_to_db(t * 100.0f);
            Aes67Shm *shm = aes67_engine_shm(g_engine);
            apply_gui_preamp_change(db, g_cfg.max_vol_db, 0, shm ? shm->master_dim : 0, false);
            return 0;
        }

        if (g_openDropId != CWID_NONE) {
            int hovIdx = -1;
            if (g_openDropMenuRc.Contains(mx, my)) {
                int idx = (int)((my - (g_openDropMenuRc.Y + SF(4))) / g_openDropItemH);
                if (idx >= 0 && idx < (int)g_openDropItems.size()) hovIdx = idx;
            }
            if (hovIdx != g_openDropHoverIdx) {
                g_openDropHoverIdx = hovIdx;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        int newHov = CWID_NONE;
        for (size_t i = 0; i < g_hits.size(); i++) {
            if (g_hits[i].rc.Contains(mx, my)) {
                newHov = g_hits[i].id;
                break;
            }
        }
        int newMeter = -1;
        if (newHov == CWID_NONE) {
            for (size_t c = 0; c < g_meterRects.size(); c++) {
                if (g_meterRects[c].Contains(mx, my)) {
                    newMeter = (int)c;
                    break;
                }
            }
        }
        if (newHov != g_hoverId || newMeter != g_hoverMeter) {
            g_hoverId = newHov;
            g_hoverMeter = newMeter;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            if (g_openDropId != CWID_NONE && g_openDropHoverIdx >= 0) {
                SetCursor(LoadCursorW(NULL, IDC_HAND));
                return TRUE;
            }
            if (g_openDropId == CWID_NONE && (g_hoverId != CWID_NONE || g_hoverMeter >= 0)) {
                SetCursor(LoadCursorW(NULL, IDC_HAND));
                return TRUE;
            }
        }
        break;

    case WM_KEYDOWN: {
        if (wParam == VK_ESCAPE && g_about_open) {
            open_about_modal(hwnd, false);
            return 0;
        }
        if (wParam == VK_ESCAPE && g_openDropId != CWID_NONE) {
            close_dropdown_overlay();
            return 0;
        }
        /* Studio quick hotkeys when not typing inside a child EDIT box */
        HWND foc = GetFocus();
        bool inEdit = false;
        for (size_t i = 0; i < g_editPills.size(); i++) {
            if (g_editPills[i].hwnd == foc) { inEdit = true; break; }
        }
        if (!inEdit && !g_about_open) {
            Aes67Shm *shm = aes67_engine_shm(g_engine);
            int curDim = shm ? shm->master_dim : 0;
            if (wParam == 'M') {
                apply_gui_preamp_change(g_cfg.master_vol_db, g_cfg.max_vol_db, !g_cfg.master_mute, curDim, true);
                return 0;
            } else if (wParam == 'D') {
                apply_gui_preamp_change(g_cfg.master_vol_db, g_cfg.max_vol_db, g_cfg.master_mute, !curDim, false);
                return 0;
            } else if (wParam == VK_UP) {
                float next_db = (g_cfg.master_vol_db <= -78.0f) ? -60.0f : (g_cfg.master_vol_db + 1.5f);
                apply_gui_preamp_change(next_db, g_cfg.max_vol_db, 0, curDim, false);
                return 0;
            } else if (wParam == VK_DOWN) {
                apply_gui_preamp_change(g_cfg.master_vol_db - 1.5f, g_cfg.max_vol_db, g_cfg.master_mute, curDim, false);
                return 0;
            } else if (wParam == VK_F5) {
                open_health_window(hwnd);
                return 0;
            }
        }
        break;
    }

    case WM_LBUTTONDOWN: {
        REAL mx = (REAL)GET_X_LPARAM(lParam);
        REAL my = (REAL)GET_Y_LPARAM(lParam);

        /* Handle modal About card clicks first */
        if (g_about_open) {
            for (size_t i = 0; i < g_hits.size(); i++) {
                if (g_hits[i].rc.Contains(mx, my)) {
                    handle_canvas_click(hwnd, g_hits[i].id, g_hits[i].rc);
                    return 0;
                }
            }
            if (!g_aboutCardRc.Contains(mx, my)) {
                open_about_modal(hwnd, false);
            }
            return 0;
        }

        /* Handle open dropdown menu click first */
        if (g_openDropId != CWID_NONE) {
            if (g_openDropMenuRc.Contains(mx, my)) {
                int idx = (int)((my - (g_openDropMenuRc.Y + SF(4))) / g_openDropItemH);
                if (idx >= 0 && idx < (int)g_openDropItems.size()) {
                    commit_dropdown_selection(idx);
                    return 0;
                }
            }
            close_dropdown_overlay();
            return 0;
        }

        /* Focus borderless edit if user clicked anywhere inside its rounded pill (Pro Mode only) */
        if (g_pro_mode) {
            for (size_t i = 0; i < g_editPills.size(); i++) {
                if (g_editPills[i].pillRc.Contains(mx, my)) {
                    SetFocus(g_editPills[i].hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
            }
        }

        for (size_t i = 0; i < g_hits.size(); i++) {
            if (g_hits[i].rc.Contains(mx, my)) {
                if (g_hits[i].id == CSLIDER_MASTER_VOL && g_volTrackRc.Width > 10.0f) {
                    close_dropdown_overlay();
                    g_draggingVol = true;
                    SetCapture(hwnd);
                    float t = (float)((mx - g_volTrackRc.X) / g_volTrackRc.Width);
                    if (t < 0.0f) t = 0.0f;
                    if (t > 1.0f) t = 1.0f;
                    float db = aes67_vol_pct_to_db(t * 100.0f);
                    Aes67Shm *shm = aes67_engine_shm(g_engine);
                    apply_gui_preamp_change(db, g_cfg.max_vol_db, 0, shm ? shm->master_dim : 0, false);
                    return 0;
                }
                handle_canvas_click(hwnd, g_hits[i].id, g_hits[i].rc);
                return 0;
            }
        }

        for (size_t c = 0; c < g_meterRects.size(); c++) {
            if (g_meterRects[c].Contains(mx, my)) {
                Aes67Shm *shm = aes67_engine_shm(g_engine);
                if (shm && aes67_engine_is_running(g_engine)) {
                    g_tour_active = false;
                    int nextCh = (shm->test_tone_channel == (int)c) ? -1 : (int)c;
                    aes67_engine_set_test_tone(g_engine, nextCh,
                                               g_sel_tone_type,
                                               get_selected_tone_db());
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
        }

        SetFocus(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_LBUTTONUP:
        if (g_draggingVol) {
            g_draggingVol = false;
            ReleaseCapture();
            aes67_config_save(&g_cfg);
            g_volSavePending = false;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        break;

    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hwnd, &pt);
        if (g_preampCardRc.Contains((REAL)pt.x, (REAL)pt.y)) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            float step = (delta > 0) ? 1.5f : -1.5f;
            float next_db = (g_cfg.master_vol_db <= -78.0f && step > 0) ? -60.0f : (g_cfg.master_vol_db + step);
            Aes67Shm *shm = aes67_engine_shm(g_engine);
            apply_gui_preamp_change(next_db, g_cfg.max_vol_db,
                                    (step > 0) ? 0 : g_cfg.master_mute,
                                    shm ? shm->master_dim : 0, false);
            return 0;
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            if (code == EN_SETFOCUS && g_openDropId != CWID_NONE) close_dropdown_overlay();
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (id == ID_TRAY_SHOW) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        } else if (id == ID_TRAY_TOGGLE) {
            handle_canvas_click(hwnd, CBTN_START_STOP, RectF());
        } else if (id == ID_TRAY_MUTE) {
            handle_canvas_click(hwnd, CBTN_VOL_MUTE, RectF());
        } else if (id == ID_TRAY_DANTE) {
            route_ui_show_window(hwnd);
        } else if (id == ID_TRAY_WEB) {
            open_decoder_web_ui();
        } else if (id == ID_TRAY_AUTORUN) {
            set_autorun_enabled(!g_autorun_on);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (id == ID_TRAY_PRO_MODE) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
            toggle_pro_ui_mode(hwnd);
        } else if (id == ID_TRAY_HEALTH) {
            open_health_window(hwnd);
        } else if (id == ID_TRAY_ABOUT) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
            open_about_modal(hwnd, true);
        } else if (id == ID_TRAY_EXIT) {
            DestroyWindow(hwnd);
        }
        return 0;
    }

    case WM_TRAYICON:
        if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
            if (aes67_engine_shm(g_engine)) aes67_engine_shm(g_engine)->ui_visible = 1;
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
            route_ui_trigger_bg_sync(false);
        } else if (lParam == WM_RBUTTONUP) {
            show_tray_menu(hwnd);
        }
        return 0;

    case WM_CLOSE:
        close_dropdown_overlay();
        ShowWindow(hwnd, SW_HIDE);
        if (aes67_engine_shm(g_engine) && !sys_health_get_hwnd() && !route_ui_get_hwnd()) {
            aes67_engine_shm(g_engine)->ui_visible = 0;
        }
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_UI_REFRESH);
        if (g_mediaKeyHook) {
            UnhookWindowsHookEx(g_mediaKeyHook);
            g_mediaKeyHook = NULL;
        }
        if (g_api_srv) {
            aes67_api_stop(g_api_srv);
            g_api_srv = NULL;
        }
        if (g_volSavePending) {
            aes67_config_save(&g_cfg);
            g_volSavePending = false;
        }
        route_ui_shutdown();
        sys_health_shutdown_window();
        if (g_trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_trayAdded = false;
        }
        aes67_engine_stop(g_engine);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrev;
    g_hInst = hInst;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    if (lpCmdLine && wcsstr(lpCmdLine, L"--apply-sysopt")) {
        int rc = sys_health_apply_elevated_worker(lpCmdLine);
        WSACleanup();
        return rc;
    }

    if (lpCmdLine && (wcsstr(lpCmdLine, L"--route-bind") || wcsstr(lpCmdLine, L"--route-semantic") ||
                      wcsstr(lpCmdLine, L"--route-restore") || wcsstr(lpCmdLine, L"--set-hw-lat"))) {
        int route_mode = 0;
        if (wcsstr(lpCmdLine, L"--route-restore"))  route_mode = 1;
        if (wcsstr(lpCmdLine, L"--route-semantic")) route_mode = 2;
        int set_lat = 0;
        const wchar_t *lp = wcsstr(lpCmdLine, L"--set-hw-lat");
        if (lp) set_lat = _wtoi(lp + 12);
        aes67_config_load(&g_cfg);
        g_engine = aes67_engine_create();
        int rc = 1;
        if (g_engine && aes67_engine_start(g_engine, &g_cfg) == 0) {
            Sleep(1200);
            char rep[256] = {0};
            rc = (route_ui_cli_action(g_engine, &g_cfg, route_mode, set_lat, rep, sizeof(rep)) == 0) ? 0 : 2;
            FILE *fp = fopen("route_cli_result.txt", "wb");
            if (fp) { fprintf(fp, "%s\n", rep); fclose(fp); }
            aes67_engine_stop(g_engine);
        }
        aes67_engine_destroy(g_engine);
        WSACleanup();
        return rc;
    }

    if (lpCmdLine && wcsstr(lpCmdLine, L"--headless")) {
        int secs = 5;
        const wchar_t *p = wcsstr(lpCmdLine, L"--headless");
        if (p) {
            int v = _wtoi(p + 10);
            if (v > 0) secs = v;
        }
        aes67_config_load(&g_cfg);
        g_engine = aes67_engine_create();
        if (g_engine && aes67_engine_start(g_engine, &g_cfg) == 0) {
            Sleep((DWORD)secs * 1000);
            aes67_engine_stop(g_engine);
        }
        aes67_engine_destroy(g_engine);
        WSACleanup();
        return 0;
    }

    g_msgShow = RegisterWindowMessageW(AES67VSC_SHOW_MSG_NAME);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    HANDLE hMutex = NULL;
    if (!lpCmdLine || !wcsstr(lpCmdLine, L"--dump-ui-previews")) {
        hMutex = CreateMutexW(NULL, TRUE, L"Local\\AES67VSC_APP_MUTEX_V1");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (!lpCmdLine || !wcsstr(lpCmdLine, L"--minimized")) {
                PostMessageW(HWND_BROADCAST, g_msgShow, 0, 0);
            }
            if (hMutex) CloseHandle(hMutex);
            WSACleanup();
            return 0;
        }
    }

    GdiplusStartupInput gsi;
    GdiplusStartup(&g_gdiplusToken, &gsi, NULL);

    HDC screenDC = GetDC(NULL);
    g_dpi = GetDeviceCaps(screenDC, LOGPIXELSX);
    if (g_dpi < 96) g_dpi = 96;
    ReleaseDC(NULL, screenDC);
    g_uiScale = (float)g_dpi / 96.0f;

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    for (int c = 0; c < AES67VSC_MAX_CHANNELS; c++) {
        g_smoothDb[c] = -120.0f;
        g_peakHoldDb[c] = -120.0f;
        g_peakHoldTick[c] = 0;
    }

    detect_install_edition_and_ui_pref();
    aes67_config_load(&g_cfg);
    g_asio_registered = check_asio_registered();
    g_autorun_on = check_autorun_enabled();

    /* Lossless offscreen PNG UI preview dumper for automated pixel audit (zero desktop interruption) */
    if (lpCmdLine && wcsstr(lpCmdLine, L"--dump-ui-previews")) {
        auto saveBmpPng = [](HBITMAP hbmp, const wchar_t *outPath) {
            Bitmap b(hbmp, NULL);
            UINT num = 0, sz = 0;
            GetImageEncodersSize(&num, &sz);
            if (sz == 0) return;
            std::vector<uint8_t> buf(sz);
            ImageCodecInfo *pInfo = (ImageCodecInfo *)buf.data();
            GetImageEncoders(num, sz, pInfo);
            for (UINT i = 0; i < num; i++) {
                if (wcscmp(pInfo[i].MimeType, L"image/png") == 0) {
                    b.Save(outPath, &pInfo[i].Clsid, NULL);
                    break;
                }
            }
        };
        g_is_installed_ed = true;
        g_preview_mock = true;
        wcscpy(g_exe_dir, L"C:\\Program Files\\AES67 Virtual Soundcard Studio");
        refresh_nics();
        g_sel_vol_max = match_vol_max_index(g_cfg.max_vol_db);

        /* Create hidden owner window ONLY for Pro-mode child EDIT pill layout check */
        WNDCLASSW pwc = {};
        pwc.lpfnWndProc = DefWindowProcW;
        pwc.hInstance = hInst;
        pwc.lpszClassName = L"AES67PreviewScratch";
        RegisterClassW(&pwc);
        HWND hScratch = CreateWindowW(pwc.lpszClassName, L"", WS_POPUP, 0, 0, 940, 816, NULL, NULL, hInst, NULL);
        g_curEditFontH = -S(13);
        g_fontEdit = CreateFontW(g_curEditFontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        create_controls(hScratch);
        sync_controls_from_cfg();

        HDC sdc = GetDC(NULL);
        refresh_sys_health();
        auto dumpState = [&](bool pro, bool about, const wchar_t *fn) {
            g_pro_mode = pro;
            g_about_open = about;
            int w = MulDiv(BASE_W, g_dpi, 96);
            int h = MulDiv(cur_base_h(), g_dpi, 96);
            update_main_ui_scale(w, h);
            sync_edit_visibility();
            layout_edit_controls();
            HDC mdc = CreateCompatibleDC(sdc);
            HBITMAP hbm = CreateCompatibleBitmap(sdc, w, h);
            HGDIOBJ old = SelectObject(mdc, hbm);
            render_studio_ui(mdc, w, h);
            SelectObject(mdc, old);
            saveBmpPng(hbm, fn);
            DeleteObject(hbm);
            DeleteDC(mdc);
        };
        dumpState(false, false, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_simple.png");
        dumpState(false, true,  L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_about.png");
        dumpState(true,  false, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_pro.png");

        auto dumpHealthTab = [&](int tab, const wchar_t *fn) {
            s_hTab = tab;
            s_hScrollY = 0.0f;
            int hw = MulDiv(HEALTH_BASE_W, g_dpi, 96);
            int hh = MulDiv(HEALTH_BASE_H, g_dpi, 96);
            HDC mdc = CreateCompatibleDC(sdc);
            HBITMAP hbm = CreateCompatibleBitmap(sdc, hw, hh);
            HGDIOBJ old = SelectObject(mdc, hbm);
            sys_health_render_window(mdc, hw, hh, &g_healthRep);
            SelectObject(mdc, old);
            saveBmpPng(hbm, fn);
            DeleteObject(hbm);
            DeleteDC(mdc);
        };
        dumpHealthTab(1, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_health_power.png");
        dumpHealthTab(2, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_health_nic.png");
        dumpHealthTab(3, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_health_clock.png");
        dumpHealthTab(4, L"F:\\kaifa\\aes67-virtual-asio\\docs\\studio_health_dsp.png");
        sh_destroy_backbuffer();

        ReleaseDC(NULL, sdc);
        DestroyWindow(hScratch);
        if (g_fontEdit) DeleteObject(g_fontEdit);
        destroy_main_backbuffer();
        destroy_ui_fonts();
        GdiplusShutdown(g_gdiplusToken);
        WSACleanup();
        return 0;
    }

    g_engine = aes67_engine_create();
    if (!g_engine) {
        MessageBoxW(NULL, L"无法初始化共享内存引擎。", L"AES67 虚拟声卡", MB_ICONERROR);
        GdiplusShutdown(g_gdiplusToken);
        WSACleanup();
        return 2;
    }

    g_iconLocked = create_status_icon(Color(255, 16, 185, 129), Color(255, 52, 211, 153));
    g_iconWait   = create_status_icon(Color(255, 245, 158, 11), Color(255, 251, 191, 36));
    g_iconIdle   = create_status_icon(Color(255, 100, 116, 139), Color(255, 148, 163, 184));

    g_curEditFontH = -S(13);
    g_fontEdit = CreateFontW(g_curEditFontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    g_brEditBg = CreateSolidBrush(RGB(22, 32, 50));

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"AES67VirtualSoundcardMainWnd";
    wc.hbrBackground = NULL;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    HICON hAppIco = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hIcon = hAppIco ? hAppIco : (g_iconLocked ? g_iconLocked : LoadIconW(NULL, IDI_APPLICATION));
    RegisterClassW(&wc);

    RECT wr = {0, 0, MulDiv(BASE_W, g_dpi, 96), MulDiv(cur_base_h(), g_dpi, 96)};
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&wr, style, FALSE);

    wchar_t winTitle[96];
    _snwprintf(winTitle, 96, L"AES67 虚拟声卡 Studio %ls", STUDIO_VER_WSTR);
    g_hwnd = CreateWindowW(wc.lpszClassName, winTitle,
                           style, CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, hInst, NULL);

    bool start_min = (lpCmdLine && wcsstr(lpCmdLine, L"--minimized") != NULL) || g_cfg.start_minimized;
    if (aes67_engine_shm(g_engine)) aes67_engine_shm(g_engine)->ui_visible = start_min ? 0 : 1;
    ShowWindow(g_hwnd, start_min ? SW_HIDE : nCmdShow);
    UpdateWindow(g_hwnd);
    if (lpCmdLine && wcsstr(lpCmdLine, L"--open-router")) {
        SetTimer(g_hwnd, TIMER_AUTO_ROUTER, 900, NULL);
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    aes67_engine_destroy(g_engine);
    DeleteObject(g_fontEdit);
    DeleteObject(g_brEditBg);
    if (g_iconLocked) DestroyIcon(g_iconLocked);
    if (g_iconWait)   DestroyIcon(g_iconWait);
    if (g_iconIdle)   DestroyIcon(g_iconIdle);
    destroy_main_backbuffer();
    destroy_ui_fonts();
    GdiplusShutdown(g_gdiplusToken);
    if (hMutex) CloseHandle(hMutex);
    WSACleanup();
    return 0;
}
