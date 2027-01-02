#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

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
#ifndef COMPRESSION_FORMAT_LZNT1
#define COMPRESSION_FORMAT_LZNT1 0x0002
#endif

typedef LONG (NTAPI *PFN_RtlDecompressBuffer)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG);

#define APP_VERSION_STR   L"3.9.2"
#if defined(__aarch64__) || defined(_M_ARM64)
#define NATIVE_ASIO_DLL   L"aes67_asio_arm64.dll"
#else
#define NATIVE_ASIO_DLL   L"aes67_asio_x64.dll"
#endif
#define IDR_PAYLOAD_RES   201
#define IDC_EDT_INST_PATH 3001
#define WM_INSTALL_STEP   (WM_APP + 10)
#define WM_INSTALL_DONE   (WM_APP + 11)

enum SetupWidgetId {
    SWID_NONE = 0,
    SBTN_BROWSE,
    STOG_DESKTOP_LNK,
    STOG_AUTORUN,
    STOG_LAUNCH_NOW,
    SBTN_INSTALL,
    SBTN_FINISH_CLOSE
};

struct SHit { int id; RectF rc; };

static const int S_BASE_W = 580;
static const int S_BASE_H = 404;

static HINSTANCE g_hInst = NULL;
static HWND      g_hwnd = NULL;
static HWND      g_edtPath = NULL;
static HFONT     g_fontEdt = NULL;
static HBRUSH    g_brEdtBg = NULL;
static int       g_dpi = 96;
static float     g_sc = 1.0f;

static bool      g_optDesktop = true;
static bool      g_optAutorun = true;
static bool      g_optLaunch  = true;

static bool      g_installing = false;
static bool      g_installedOk = false;
static int       g_progressPct = 0;
static std::wstring g_statusTxt = L"准备就绪 · 一键安装并自动注册 64 位 ASIO 驱动（纯绿色、无后台广告捆绑）";
static wchar_t   g_targetDir[MAX_PATH] = L"C:\\Program Files\\AES67 Virtual Soundcard Studio";

static std::vector<SHit> g_hits;
static int               g_hoverId = SWID_NONE;
static RectF             g_pathPillRc;

static inline int SI(int px) { return (int)lroundf((float)px * g_sc); }
static inline REAL SF(float px) { return (REAL)(px * g_sc); }

static void add_rr(GraphicsPath &p, RectF r, REAL rad) {
    REAL d = rad * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

static void fill_rr(Graphics &g, RectF r, REAL rad, const Brush &br) {
    GraphicsPath p; add_rr(p, r, rad); g.FillPath(&br, &p);
}
static void draw_rr(Graphics &g, RectF r, REAL rad, const Pen &pen) {
    GraphicsPath p; add_rr(p, r, rad); g.DrawPath(&pen, &p);
}

static void ensure_dir_tree(const wchar_t *dir) {
    wchar_t tmp[MAX_PATH] = {0};
    wcsncpy(tmp, dir, MAX_PATH - 1);
    for (wchar_t *p = tmp + 3; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            wchar_t ch = *p;
            *p = L'\0';
            CreateDirectoryW(tmp, NULL);
            *p = ch;
        }
    }
    CreateDirectoryW(tmp, NULL);
}

static void stop_running_app(void) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"AES67VirtualSoundcard.exe") == 0) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (hp) {
                    TerminateProcess(hp, 0);
                    WaitForSingleObject(hp, 2500);
                    CloseHandle(hp);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

static bool create_shell_shortcut(const wchar_t *lnkPath, const wchar_t *targetExe,
                                  const wchar_t *workDir, const wchar_t *desc) {
    IShellLinkW *psl = NULL;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, (void **)&psl);
    if (FAILED(hr) || !psl) return false;
    psl->SetPath(targetExe);
    psl->SetWorkingDirectory(workDir);
    psl->SetDescription(desc);
    psl->SetIconLocation(targetExe, 0);

    IPersistFile *ppf = NULL;
    hr = psl->QueryInterface(IID_IPersistFile, (void **)&ppf);
    bool ok = false;
    if (SUCCEEDED(hr) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnkPath, TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

static bool extract_embedded_payload(const wchar_t *destDir, std::wstring &errOut) {
    HRSRC hRes = FindResourceW(g_hInst, MAKEINTRESOURCEW(IDR_PAYLOAD_RES), RT_RCDATA);
    if (!hRes) { errOut = L"找不到内置安装包资源 (RCDATA)"; return false; }
    HGLOBAL hMem = LoadResource(g_hInst, hRes);
    DWORD resSz  = SizeofResource(g_hInst, hRes);
    const uint8_t *ptr = (const uint8_t *)LockResource(hMem);
    if (!ptr || resSz < 8) { errOut = L"内置安装包资源损坏"; return false; }

    uint32_t magic = 0, count = 0;
    memcpy(&magic, ptr, 4);
    memcpy(&count, ptr + 4, 4);
    if (magic != 0x50373641u || count == 0 || count > 64) {
        errOut = L"安装包校验头不匹配";
        return false;
    }

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto pDecomp = (PFN_RtlDecompressBuffer)(void *)GetProcAddress(ntdll, "RtlDecompressBuffer");
    if (!pDecomp) { errOut = L"系统解压接口不可用"; return false; }

    ensure_dir_tree(destDir);

    size_t off = 8;
    for (uint32_t i = 0; i < count; i++) {
        if (off + 4 > resSz) { errOut = L"资源流意外结束"; return false; }
        uint32_t nameLen = 0;
        memcpy(&nameLen, ptr + off, 4); off += 4;
        if (nameLen == 0 || nameLen > 240 || off + nameLen + 8 > resSz) {
            errOut = L"文件名记录异常";
            return false;
        }
        std::string relName((const char *)(ptr + off), nameLen);
        off += nameLen;

        uint32_t origSz = 0, compSz = 0;
        memcpy(&origSz, ptr + off, 4); off += 4;
        memcpy(&compSz, ptr + off, 4); off += 4;
        if (off + compSz > resSz) { errOut = L"压缩块越界"; return false; }

        std::vector<uint8_t> outBuf(origSz);
        if (origSz > 0) {
            if (compSz < origSz) {
                ULONG finalSz = 0;
                LONG st = pDecomp(COMPRESSION_FORMAT_LZNT1, outBuf.data(), (ULONG)origSz,
                                  (PUCHAR)(ptr + off), (ULONG)compSz, &finalSz);
                if (st != 0 || finalSz != origSz) {
                    errOut = L"LZNT1 数据块解压失败";
                    return false;
                }
            } else {
                memcpy(outBuf.data(), ptr + off, origSz);
            }
        }
        off += compSz;

        wchar_t wRel[MAX_PATH] = {0};
        MultiByteToWideChar(CP_UTF8, 0, relName.c_str(), -1, wRel, MAX_PATH);
        wchar_t fullPath[MAX_PATH] = {0};
        _snwprintf(fullPath, MAX_PATH, L"%ls\\%ls", destDir, wRel);

        FILE *fp = _wfopen(fullPath, L"wb");
        if (!fp) {
            /* Hot-replace locked in-use DLLs (e.g. when mpv/REAPER is currently open) via NTFS rename */
            wchar_t bakPath[MAX_PATH] = {0};
            _snwprintf(bakPath, MAX_PATH, L"%ls.old", fullPath);
            DeleteFileW(bakPath);
            if (MoveFileExW(fullPath, bakPath, MOVEFILE_REPLACE_EXISTING)) {
                MoveFileExW(bakPath, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
                fp = _wfopen(fullPath, L"wb");
            }
        }
        if (!fp) {
            errOut = std::wstring(L"无法写入文件（请检查是否被占用）: ") + fullPath;
            return false;
        }
        if (origSz > 0 && fwrite(outBuf.data(), 1, origSz, fp) != origSz) {
            fclose(fp);
            errOut = L"磁盘空间不足或写入中断";
            return false;
        }
        fclose(fp);
    }
    return true;
}

static bool perform_full_installation(const wchar_t *instDir, bool makeDesktop,
                                      bool makeAutorun, HWND notifyHwnd, std::wstring &errOut) {
    if (notifyHwnd) PostMessageW(notifyHwnd, WM_INSTALL_STEP, 15, (LPARAM)L"正在平滑停止运行中的旧版引擎...");
    stop_running_app();
    Sleep(200);

    if (notifyHwnd) PostMessageW(notifyHwnd, WM_INSTALL_STEP, 45, (LPARAM)L"正在解压核心程序与 64 位 ASIO 驱动到目标目录...");
    if (!extract_embedded_payload(instDir, errOut)) return false;

    if (notifyHwnd) PostMessageW(notifyHwnd, WM_INSTALL_STEP, 75, (LPARAM)L"正在向 Windows 注册 64/32 位 AES67 Virtual ASIO 驱动...");
    wchar_t dllPath[MAX_PATH] = {0};
    _snwprintf(dllPath, MAX_PATH, L"%ls\\%ls", instDir, NATIVE_ASIO_DLL);
    wchar_t regArgs[MAX_PATH + 32];
    _snwprintf(regArgs, MAX_PATH + 32, L"/s \"%ls\"", dllPath);

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpFile = L"regsvr32.exe";
    sei.lpParameters = regArgs;
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        errOut = L"调用 regsvr32 注册 ASIO 驱动失败";
        return false;
    }
    WaitForSingleObject(sei.hProcess, 5000);
    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);
    if (exitCode != 0) {
        errOut = L"ASIO 驱动注册返回非零状态码";
        return false;
    }

    /* Also register 32-bit WOW64 ASIO COM driver if bundled (for 32-bit Foobar2000 / DAWs) */
    wchar_t dll86Path[MAX_PATH] = {0};
    _snwprintf(dll86Path, MAX_PATH, L"%ls\\aes67_asio_x86.dll", instDir);
    if (GetFileAttributesW(dll86Path) != INVALID_FILE_ATTRIBUTES) {
        wchar_t winDir[MAX_PATH] = {0}, reg32Exe[MAX_PATH] = {0}, reg32Args[MAX_PATH + 32] = {0};
        if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
            _snwprintf(reg32Exe, MAX_PATH, L"%ls\\SysWOW64\\regsvr32.exe", winDir);
            if (GetFileAttributesW(reg32Exe) != INVALID_FILE_ATTRIBUTES) {
                _snwprintf(reg32Args, MAX_PATH + 32, L"/s \"%ls\"", dll86Path);
                SHELLEXECUTEINFOW s32 = {};
                s32.cbSize = sizeof(s32);
                s32.fMask = SEE_MASK_NOCLOSEPROCESS;
                s32.lpFile = reg32Exe;
                s32.lpParameters = reg32Args;
                s32.nShow = SW_HIDE;
                if (ShellExecuteExW(&s32) && s32.hProcess) {
                    WaitForSingleObject(s32.hProcess, 5000);
                    CloseHandle(s32.hProcess);
                }
            }
        }
    }

    if (notifyHwnd) PostMessageW(notifyHwnd, WM_INSTALL_STEP, 90, (LPARAM)L"正在创建快捷方式与系统应用卸载项...");
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    wchar_t mainExe[MAX_PATH] = {0};
    wchar_t uninstExe[MAX_PATH] = {0};
    _snwprintf(mainExe, MAX_PATH, L"%ls\\AES67VirtualSoundcard.exe", instDir);
    _snwprintf(uninstExe, MAX_PATH, L"%ls\\Uninstall.exe", instDir);

    /* Start Menu shortcuts */
    wchar_t progMenu[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_COMMON_PROGRAMS, NULL, 0, progMenu))) {
        wchar_t smDir[MAX_PATH] = {0};
        _snwprintf(smDir, MAX_PATH, L"%ls\\AES67 虚拟声卡 Studio", progMenu);
        CreateDirectoryW(smDir, NULL);
        wchar_t lnkApp[MAX_PATH] = {0}, lnkUn[MAX_PATH] = {0};
        _snwprintf(lnkApp, MAX_PATH, L"%ls\\AES67 虚拟声卡 Studio.lnk", smDir);
        _snwprintf(lnkUn,  MAX_PATH, L"%ls\\卸载 AES67 虚拟声卡 Studio.lnk", smDir);
        create_shell_shortcut(lnkApp, mainExe, instDir, L"AES67 虚拟声卡 Studio - 无损虚拟 ASIO 与内置解码器路由工作站");
        create_shell_shortcut(lnkUn, uninstExe, instDir, L"卸载 AES67 虚拟声卡 Studio");
    }

    /* Desktop shortcut */
    if (makeDesktop) {
        wchar_t desk[MAX_PATH] = {0};
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk))) {
            wchar_t dlnk[MAX_PATH] = {0};
            _snwprintf(dlnk, MAX_PATH, L"%ls\\AES67 虚拟声卡 Studio.lnk", desk);
            create_shell_shortcut(dlnk, mainExe, instDir, L"AES67 虚拟声卡 Studio");
        }
    }

    /* Boot Auto-Start */
    HKEY hkRun = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_WRITE, &hkRun) == ERROR_SUCCESS) {
        if (makeAutorun) {
            wchar_t runCmd[MAX_PATH + 32];
            _snwprintf(runCmd, MAX_PATH + 32, L"\"%ls\" --minimized", mainExe);
            RegSetValueExW(hkRun, L"AES67VirtualSoundcard", 0, REG_SZ,
                           (const BYTE *)runCmd, (DWORD)((wcslen(runCmd) + 1) * sizeof(wchar_t)));
        }
        RegCloseKey(hkRun);
    }

    /* Windows Settings -> Installed Apps Uninstall entry */
    HKEY hkUn = NULL;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\AES67VirtualSoundcardStudio",
                        0, NULL, 0, KEY_WRITE | KEY_WOW64_64KEY, NULL, &hkUn, NULL) == ERROR_SUCCESS) {
        auto setSz = [&](const wchar_t *name, const wchar_t *val) {
            RegSetValueExW(hkUn, name, 0, REG_SZ, (const BYTE *)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
        };
        wchar_t uCmd[MAX_PATH + 16];
        _snwprintf(uCmd, MAX_PATH + 16, L"\"%ls\"", uninstExe);
        setSz(L"DisplayName", L"AES67 虚拟声卡 Studio (64-bit ASIO & Dante Router)");
        setSz(L"DisplayVersion", APP_VERSION_STR);
        setSz(L"Publisher", L"AES67 Virtual Soundcard Open Source Studio");
        setSz(L"DisplayIcon", mainExe);
        setSz(L"InstallLocation", instDir);
        setSz(L"UninstallString", uCmd);
        DWORD dwOne = 1, dwSizeKB = 1520;
        RegSetValueExW(hkUn, L"NoModify", 0, REG_DWORD, (const BYTE *)&dwOne, 4);
        RegSetValueExW(hkUn, L"NoRepair", 0, REG_DWORD, (const BYTE *)&dwOne, 4);
        RegSetValueExW(hkUn, L"EstimatedSize", 0, REG_DWORD, (const BYTE *)&dwSizeKB, 4);
        RegCloseKey(hkUn);
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    CoUninitialize();
    return true;
}

static void launch_installed_app_deelevated(const wchar_t *instDir, bool minimized) {
    wchar_t mainExe[MAX_PATH] = {0};
    _snwprintf(mainExe, MAX_PATH, L"%ls\\AES67VirtualSoundcard.exe", instDir);
    if (minimized) {
        ShellExecuteW(NULL, L"open", mainExe, L"--minimized", instDir, SW_SHOWNORMAL);
    } else {
        /* Launch via explorer.exe so app runs under standard user desktop token */
        wchar_t arg[MAX_PATH + 8];
        _snwprintf(arg, MAX_PATH + 8, L"\"%ls\"", mainExe);
        ShellExecuteW(NULL, L"open", L"explorer.exe", arg, instDir, SW_SHOWNORMAL);
    }
}

static DWORD WINAPI install_worker_thread(LPVOID) {
    std::wstring err;
    bool ok = perform_full_installation(g_targetDir, g_optDesktop, g_optAutorun, g_hwnd, err);
    wchar_t *msgCopy = _wcsdup(ok ? L"✓ 安装与 ASIO 驱动注册已全部完成！桌面快捷方式已就绪" : err.c_str());
    PostMessageW(g_hwnd, WM_INSTALL_DONE, ok ? 1 : 0, (LPARAM)msgCopy);
    return 0;
}

static void browse_install_folder(HWND hwnd) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"选择 AES67 虚拟声卡 Studio 安装目录：";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t sel[MAX_PATH] = {0};
        if (SHGetPathFromIDListW(pidl, sel) && sel[0]) {
            size_t len = wcslen(sel);
            if (len > 0 && sel[len - 1] == L'\\') sel[len - 1] = L'\0';
            if (!wcsstr(sel, L"AES67")) {
                wchar_t full[MAX_PATH] = {0};
                _snwprintf(full, MAX_PATH, L"%ls\\AES67 Virtual Soundcard Studio", sel);
                SetWindowTextW(g_edtPath, full);
            } else {
                SetWindowTextW(g_edtPath, sel);
            }
        }
        CoTaskMemFree(pidl);
    }
}

static void draw_sbtn(Graphics &g, Font &font, int id, RectF rc, const wchar_t *lbl,
                      Color bg, Color bgHov, Color brd, Color fg, REAL rad = 8.0f) {
    bool hov = (!g_installing && g_hoverId == id);
    SolidBrush br(hov ? bgHov : bg);
    fill_rr(g, rc, SF(rad), br);
    Pen pen(brd, 1.0f);
    draw_rr(g, rc, SF(rad), pen);

    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    SolidBrush tbr(fg);
    g.DrawString(lbl, -1, &font, rc, &sf, &tbr);
    g_hits.push_back({id, rc});
}

static void draw_stoggle(Graphics &g, Font &font, int id, REAL x, REAL y, bool checked,
                         const wchar_t *label, bool lockedOn = false) {
    REAL sw = SF(34.0f), sh = SF(19.0f);
    RectF r(x, y, sw, sh);
    bool hov = (!g_installing && !lockedOn && g_hoverId == id);
    Color trCol = checked
        ? (hov ? Color(255, 22, 201, 141) : Color(255, 16, 185, 129))
        : (hov ? Color(255, 55, 70, 96)   : Color(255, 34, 46, 66));
    SolidBrush brT(trCol);
    fill_rr(g, r, sh * 0.5f, brT);

    REAL kd = sh - SF(4.0f);
    REAL kx = checked ? (x + sw - kd - SF(2.0f)) : (x + SF(2.0f));
    SolidBrush brK(Color(255, 248, 250, 252));
    g.FillEllipse(&brK, kx, y + SF(2.0f), kd, kd);

    SolidBrush brTxt(checked ? Color(255, 236, 244, 255) : Color(255, 164, 178, 198));
    g.DrawString(label, -1, &font, PointF(x + sw + SF(9.0f), y + SF(0.5f)), &brTxt);
    if (!lockedOn) {
        g_hits.push_back({id, RectF(x, y - SF(2.0f), SF(480.0f), sh + SF(4.0f))});
    }
}

static void render_setup_ui(HDC dstDC, int cw, int ch) {
    HDC memDC = CreateCompatibleDC(dstDC);
    HBITMAP bmp = CreateCompatibleBitmap(dstDC, cw, ch);
    HBITMAP old = (HBITMAP)SelectObject(memDC, bmp);
    {
        Graphics g(memDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g_hits.clear();

        g.Clear(Color(255, 11, 15, 23));

        FontFamily ff(L"Microsoft YaHei UI");
        Font fTitle(&ff, SF(16.5f), FontStyleBold, UnitPixel);
        Font fSub(&ff,   SF(11.5f), FontStyleRegular, UnitPixel);
        Font fSec(&ff,   SF(12.2f), FontStyleBold, UnitPixel);
        Font fUI(&ff,    SF(12.2f), FontStyleRegular, UnitPixel);
        Font fBtn(&ff,   SF(13.5f), FontStyleBold, UnitPixel);
        Font fSmall(&ff, SF(11.0f), FontStyleRegular, UnitPixel);

        SolidBrush brCard(Color(255, 17, 23, 35));
        Pen        penCard(Color(255, 34, 47, 68), 1.0f);
        SolidBrush brMain(Color(255, 241, 245, 249));
        SolidBrush brMute(Color(255, 148, 163, 184));
        SolidBrush brCyan(Color(255, 56, 189, 248));
        SolidBrush brGreen(Color(255, 52, 211, 153));

        /* 1. Hero Banner Card */
        RectF rcHero(SF(16), SF(14), (REAL)cw - SF(32), SF(74));
        LinearGradientBrush hGrad(PointF(rcHero.X, rcHero.Y),
                                  PointF(rcHero.X + rcHero.Width, rcHero.Y + rcHero.Height),
                                  Color(255, 20, 31, 50), Color(255, 14, 21, 34));
        fill_rr(g, rcHero, SF(12), hGrad);
        draw_rr(g, rcHero, SF(12), penCard);

        /* Studio wave badge */
        RectF badge(SF(30), SF(28), SF(46), SF(46));
        LinearGradientBrush bGrad(PointF(badge.X, badge.Y), PointF(badge.X, badge.Y + badge.Height),
                                  Color(255, 16, 185, 129), Color(255, 14, 116, 144));
        fill_rr(g, badge, SF(11), bGrad);
        const float bh[5] = { 0.28f, 0.52f, 0.72f, 0.48f, 0.26f };
        SolidBrush brW(Color(255, 255, 255, 255));
        for (int i = 0; i < 5; i++) {
            REAL h = badge.Height * bh[i];
            REAL x = badge.X + SF(8.5f) + (REAL)i * SF(6.2f);
            REAL y = badge.Y + (badge.Height - h) * 0.5f;
            fill_rr(g, RectF(x, y, SF(3.8f), h), SF(1.9f), brW);
        }

        g.DrawString(L"AES67 虚拟声卡 Studio v3.8  ·  官方安装向导",
                     -1, &fTitle, PointF(SF(90), SF(25)), &brMain);
        g.DrawString(L"64 位无损虚拟 ASIO 驱动  ·  内置 Dante/AES67 路由中心  ·  32-bit 数字前级",
                     -1, &fSub, PointF(SF(90), SF(53)), &brCyan);

        /* 2. Options & Path Card */
        RectF rcOpt(SF(16), SF(98), (REAL)cw - SF(32), SF(208));
        fill_rr(g, rcOpt, SF(12), brCard);
        draw_rr(g, rcOpt, SF(12), penCard);

        g.DrawString(L"安装目标路径", -1, &fSec, PointF(SF(30), SF(111)), &brCyan);

        SolidBrush brEdt(Color(255, 22, 32, 50));
        Pen penEdt((GetFocus() == g_edtPath) ? Color(255, 56, 189, 248) : Color(255, 42, 58, 86), 1.2f);
        fill_rr(g, g_pathPillRc, SF(7), brEdt);
        draw_rr(g, g_pathPillRc, SF(7), penEdt);

        draw_sbtn(g, fUI, SBTN_BROWSE,
                  RectF((REAL)cw - SF(110), SF(134), SF(80), SF(30)),
                  L"浏览...", Color(255, 24, 34, 52), Color(255, 36, 51, 76),
                  Color(255, 48, 66, 94), Color(255, 226, 232, 240), 7.0f);

        draw_stoggle(g, fUI, SWID_NONE,        SF(30), SF(178), true,         L"自动向系统注册 64 位 AES67 Virtual ASIO 驱动 (必选)", true);
        draw_stoggle(g, fUI, STOG_DESKTOP_LNK, SF(30), SF(208), g_optDesktop, L"在桌面与开始菜单创建「AES67 虚拟声卡 Studio」快捷方式");
        draw_stoggle(g, fUI, STOG_AUTORUN,     SF(30), SF(238), g_optAutorun, L"开启开机自动后台静默启动 (解码器通电即自动秒锁流)");
        draw_stoggle(g, fUI, STOG_LAUNCH_NOW,  SF(30), SF(268), g_optLaunch,  L"安装完成后立即打开 AES67 虚拟声卡 Studio 主界面");

        /* 3. Progress Bar & Primary Action Button */
        RectF trRc(SF(20), SF(320), (REAL)cw - SF(40), SF(8));
        SolidBrush brTr(Color(255, 20, 29, 45));
        fill_rr(g, trRc, SF(4), brTr);
        if (g_progressPct > 0) {
            REAL fw = trRc.Width * ((REAL)g_progressPct / 100.0f);
            if (fw < SF(8)) fw = SF(8);
            LinearGradientBrush pGrad(PointF(trRc.X, trRc.Y), PointF(trRc.X + fw, trRc.Y),
                                      Color(255, 14, 165, 233), Color(255, 16, 185, 129));
            fill_rr(g, RectF(trRc.X, trRc.Y, fw, trRc.Height), SF(4), pGrad);
        }

        g.DrawString(g_statusTxt.c_str(), -1, &fSmall, PointF(SF(20), SF(334)),
                     g_installedOk ? &brGreen : &brMute);

        if (g_installedOk) {
            draw_sbtn(g, fBtn, SBTN_FINISH_CLOSE,
                      RectF((REAL)cw - SF(196), SF(354), SF(180), SF(38)),
                      L"✓ 完成并开始使用",
                      Color(255, 5, 150, 105), Color(255, 16, 185, 129),
                      Color(255, 52, 211, 153), Color(255, 255, 255, 255), 9.0f);
        } else {
            draw_sbtn(g, fBtn, SBTN_INSTALL,
                      RectF((REAL)cw - SF(196), SF(354), SF(180), SF(38)),
                      g_installing ? L"正在安装中..." : L"立即一键安装",
                      g_installing ? Color(255, 30, 58, 95) : Color(255, 2, 132, 199),
                      Color(255, 14, 165, 233),
                      Color(255, 56, 189, 248), Color(255, 255, 255, 255), 9.0f);
        }
    }
    BitBlt(dstDC, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, old);
    DeleteObject(bmp);
    DeleteObject(memDC);
}

static LRESULT CALLBACK setup_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        COLORREF cap = RGB(11, 15, 23), txt = RGB(226, 232, 240), brd = RGB(34, 47, 68);
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
        DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &txt, sizeof(txt));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &brd, sizeof(brd));

        RECT crc;
        GetClientRect(hwnd, &crc);
        int cw = crc.right - crc.left;
        g_pathPillRc = RectF(SF(30), SF(134), (REAL)cw - SF(148), SF(30));
        int padX = SI(9), eh = SI(19);
        int ey = (int)g_pathPillRc.Y + ((int)g_pathPillRc.Height - eh) / 2 + 1;
        g_edtPath = CreateWindowExW(0, L"EDIT", g_targetDir,
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            (int)g_pathPillRc.X + padX, ey, (int)g_pathPillRc.Width - padX * 2, eh,
            hwnd, (HMENU)IDC_EDT_INST_PATH, g_hInst, NULL);
        SendMessageW(g_edtPath, WM_SETFONT, (WPARAM)g_fontEdt, TRUE);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, RGB(241, 245, 249));
        SetBkColor(hdc, RGB(22, 32, 50));
        return (LRESULT)g_brEdtBg;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        render_setup_ui(hdc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        REAL mx = (REAL)GET_X_LPARAM(lParam), my = (REAL)GET_Y_LPARAM(lParam);
        int nh = SWID_NONE;
        for (size_t i = 0; i < g_hits.size(); i++) {
            if (g_hits[i].rc.Contains(mx, my)) { nh = g_hits[i].id; break; }
        }
        if (nh != g_hoverId) { g_hoverId = nh; InvalidateRect(hwnd, NULL, FALSE); }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_hoverId != SWID_NONE && !g_installing) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        if (g_installing) return 0;
        REAL mx = (REAL)GET_X_LPARAM(lParam), my = (REAL)GET_Y_LPARAM(lParam);
        if (g_pathPillRc.Contains(mx, my)) {
            SetFocus(g_edtPath);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        for (size_t i = 0; i < g_hits.size(); i++) {
            if (g_hits[i].rc.Contains(mx, my)) {
                int id = g_hits[i].id;
                if (id == SBTN_BROWSE) {
                    browse_install_folder(hwnd);
                } else if (id == STOG_DESKTOP_LNK) {
                    g_optDesktop = !g_optDesktop;
                } else if (id == STOG_AUTORUN) {
                    g_optAutorun = !g_optAutorun;
                } else if (id == STOG_LAUNCH_NOW) {
                    g_optLaunch = !g_optLaunch;
                } else if (id == SBTN_INSTALL) {
                    GetWindowTextW(g_edtPath, g_targetDir, MAX_PATH - 1);
                    if (wcslen(g_targetDir) < 4) {
                        MessageBoxW(hwnd, L"请输入有效的安装目录路径。", L"安装提示", MB_ICONWARNING);
                        return 0;
                    }
                    g_installing = true;
                    g_progressPct = 5;
                    EnableWindow(g_edtPath, FALSE);
                    HANDLE ht = CreateThread(NULL, 0, install_worker_thread, NULL, 0, NULL);
                    if (ht) CloseHandle(ht);
                } else if (id == SBTN_FINISH_CLOSE) {
                    if (g_optLaunch) launch_installed_app_deelevated(g_targetDir, false);
                    DestroyWindow(hwnd);
                    return 0;
                }
                SetFocus(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
        }
        SetFocus(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_INSTALL_STEP:
        g_progressPct = (int)wParam;
        if (lParam) g_statusTxt = (const wchar_t *)lParam;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_INSTALL_DONE: {
        g_installing = false;
        wchar_t *msgStr = (wchar_t *)lParam;
        if (wParam == 1) {
            g_installedOk = true;
            g_progressPct = 100;
            if (msgStr) g_statusTxt = msgStr;
        } else {
            g_progressPct = 0;
            EnableWindow(g_edtPath, TRUE);
            g_statusTxt = msgStr ? (std::wstring(L"⚠ ") + msgStr) : L"⚠ 安装失败";
            MessageBoxW(hwnd, g_statusTxt.c_str(), L"安装出错", MB_ICONERROR);
        }
        if (msgStr) free(msgStr);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    g_hInst = hInst;

    /* Support unattended silent installation: Setup.exe /S [--no-launch] */
    if (lpCmdLine && (wcsstr(lpCmdLine, L"/S") || wcsstr(lpCmdLine, L"/s") || wcsstr(lpCmdLine, L"--silent"))) {
        bool noLaunch = (wcsstr(lpCmdLine, L"--no-launch") != NULL);
        bool launchMin = (wcsstr(lpCmdLine, L"--launch-min") != NULL);
        std::wstring err;
        if (!perform_full_installation(g_targetDir, true, true, NULL, err))
            return 2;
        if (!noLaunch)
            launch_installed_app_deelevated(g_targetDir, launchMin);
        return 0;
    }

    GdiplusStartupInput gsi;
    ULONG_PTR tok = 0;
    GdiplusStartup(&tok, &gsi, NULL);

    HDC sdc = GetDC(NULL);
    g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
    if (g_dpi < 96) g_dpi = 96;
    ReleaseDC(NULL, sdc);
    g_sc = (float)g_dpi / 96.0f;

    g_fontEdt = CreateFontW(-SI(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                            0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
    g_brEdtBg = CreateSolidBrush(RGB(22, 32, 50));

    WNDCLASSW wc = {};
    wc.lpfnWndProc = setup_wnd_proc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"AES67StudioSetupWizardWnd";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    RegisterClassW(&wc);

    RECT wr = { 0, 0, SI(S_BASE_W), SI(S_BASE_H) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRect(&wr, style, FALSE);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;

    g_hwnd = CreateWindowExW(0, wc.lpszClassName,
                             L"AES67 虚拟声卡 Studio v3.9.2 安装程序",
                             style, sx, sy, ww, wh, NULL, NULL, hInst, NULL);
    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    DeleteObject(g_fontEdt);
    DeleteObject(g_brEdtBg);
    GdiplusShutdown(tok);
    return 0;
}
