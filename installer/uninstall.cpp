#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

static void stop_running_instances(void) {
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
                    WaitForSingleObject(hp, 2000);
                    CloseHandle(hp);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

static void delete_shortcut_dir(int csidl, const wchar_t *sub) {
    wchar_t base[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, csidl, NULL, 0, base))) return;
    wchar_t path[MAX_PATH] = {0};
    _snwprintf(path, MAX_PATH, L"%ls\\%ls", base, sub);

    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES) return;
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        wchar_t pat[MAX_PATH] = {0};
        _snwprintf(pat, MAX_PATH, L"%ls\\*", path);
        WIN32_FIND_DATAW fd;
        HANDLE hf = FindFirstFileW(pat, &fd);
        if (hf != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
                    wchar_t fp[MAX_PATH] = {0};
                    _snwprintf(fp, MAX_PATH, L"%ls\\%ls", path, fd.cFileName);
                    DeleteFileW(fp);
                }
            } while (FindNextFileW(hf, &fd));
            FindClose(hf);
        }
        RemoveDirectoryW(path);
    } else {
        DeleteFileW(path);
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR lpCmdLine, int) {
    bool silent = (lpCmdLine && (wcsstr(lpCmdLine, L"/S") || wcsstr(lpCmdLine, L"/s") || wcsstr(lpCmdLine, L"--silent")));

    if (!silent) {
        int ans = MessageBoxW(NULL,
            L"确定要卸载「AES67 虚拟声卡 Studio」并注销 ASIO 驱动吗？\n\n"
            L"（您在 %APPDATA% 中的解码器路由备份与个人配置将被安全保留）",
            L"卸载 AES67 虚拟声卡 Studio", MB_YESNO | MB_ICONQUESTION);
        if (ans != IDYES) return 0;
    }

    wchar_t selfExe[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, selfExe, MAX_PATH);
    wchar_t instDir[MAX_PATH] = {0};
    wcsncpy(instDir, selfExe, MAX_PATH - 1);
    wchar_t *slash = wcsrchr(instDir, L'\\');
    if (slash) *slash = L'\0';

    stop_running_instances();
    Sleep(200);

    /* Unregister 64-bit / ARM64 & optional 32-bit WOW64 ASIO COM drivers */
    const wchar_t *asioDlls[] = { L"aes67_asio_x64.dll", L"aes67_asio_arm64.dll" };
    for (size_t d = 0; d < 2; d++) {
        wchar_t dllPath[MAX_PATH] = {0};
        _snwprintf(dllPath, MAX_PATH, L"%ls\\%ls", instDir, asioDlls[d]);
        if (GetFileAttributesW(dllPath) != INVALID_FILE_ATTRIBUTES) {
            wchar_t args[MAX_PATH + 32];
            _snwprintf(args, MAX_PATH + 32, L"/u /s \"%ls\"", dllPath);
            SHELLEXECUTEINFOW sei = {};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpFile = L"regsvr32.exe";
            sei.lpParameters = args;
            sei.nShow = SW_HIDE;
            if (ShellExecuteExW(&sei) && sei.hProcess) {
                WaitForSingleObject(sei.hProcess, 4000);
                CloseHandle(sei.hProcess);
            }
        }
    }
    {
        wchar_t dll86[MAX_PATH] = {0}, winDir[MAX_PATH] = {0}, reg32[MAX_PATH] = {0};
        _snwprintf(dll86, MAX_PATH, L"%ls\\aes67_asio_x86.dll", instDir);
        if (GetFileAttributesW(dll86) != INVALID_FILE_ATTRIBUTES && GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
            _snwprintf(reg32, MAX_PATH, L"%ls\\SysWOW64\\regsvr32.exe", winDir);
            if (GetFileAttributesW(reg32) != INVALID_FILE_ATTRIBUTES) {
                wchar_t args[MAX_PATH + 32];
                _snwprintf(args, MAX_PATH + 32, L"/u /s \"%ls\"", dll86);
                SHELLEXECUTEINFOW s32 = {};
                s32.cbSize = sizeof(s32);
                s32.fMask = SEE_MASK_NOCLOSEPROCESS;
                s32.lpFile = reg32;
                s32.lpParameters = args;
                s32.nShow = SW_HIDE;
                if (ShellExecuteExW(&s32) && s32.hProcess) {
                    WaitForSingleObject(s32.hProcess, 4000);
                    CloseHandle(s32.hProcess);
                }
            }
        }
    }

    /* Clean autorun & Windows Uninstall registry entries */
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hk) == ERROR_SUCCESS) {
        RegDeleteValueW(hk, L"AES67VirtualSoundcard");
        RegCloseKey(hk);
    }
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE,
                    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\AES67VirtualSoundcardStudio",
                    KEY_WOW64_64KEY, 0);

    /* Remove Desktop & Start Menu shortcuts */
    delete_shortcut_dir(CSIDL_DESKTOPDIRECTORY, L"AES67 虚拟声卡 Studio.lnk");
    delete_shortcut_dir(CSIDL_COMMON_DESKTOPDIRECTORY, L"AES67 虚拟声卡 Studio.lnk");
    delete_shortcut_dir(CSIDL_COMMON_PROGRAMS, L"AES67 虚拟声卡 Studio");
    delete_shortcut_dir(CSIDL_PROGRAMS, L"AES67 虚拟声卡 Studio");

    /* Delete installed files */
    const wchar_t *files[] = {
        L"AES67VirtualSoundcard.exe",
        L"aes67_asio_x64.dll",
        L"aes67_asio_arm64.dll",
        L"aes67_asio_x86.dll",
        L"register_asio_admin.bat",
        L"unregister_asio_admin.bat",
        L"README.md",
        L"VISION_MPV_API.md",
        L"LICENSE"
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        wchar_t fp[MAX_PATH] = {0};
        _snwprintf(fp, MAX_PATH, L"%ls\\%ls", instDir, files[i]);
        DeleteFileW(fp);
    }

    if (!silent) {
        MessageBoxW(NULL, L"AES67 虚拟声卡 Studio 已成功卸载。", L"卸载完成", MB_ICONINFORMATION);
    }

    /* Self-delete Uninstall.exe and remove empty directory */
    wchar_t cmdArgs[MAX_PATH * 3];
    _snwprintf(cmdArgs, MAX_PATH * 3,
               L"/c ping 127.0.0.1 -n 2 >nul & del /f /q \"%ls\" & rmdir \"%ls\"",
               selfExe, instDir);
    ShellExecuteW(NULL, L"open", L"cmd.exe", cmdArgs, L"C:\\", SW_HIDE);
    return 0;
}
