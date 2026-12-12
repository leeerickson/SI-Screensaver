/*
 * SI Screensaver Setup
 *
 * Installs SIScreensaver.scr (embedded as a resource) for the current user,
 * makes it the active screensaver and registers an uninstaller under
 * Settings > Apps. No admin rights needed.
 *
 *   "SI Screensaver Setup.exe"              install
 *   "SI Screensaver Setup.exe" /uninstall   remove (used by Settings > Apps)
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define CINTERFACE
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <objbase.h>
#include <stdio.h>
#include <wchar.h>

#define APP_NAME     L"SI Screensaver"
#define VERSION      L"2.4.1"
#define PUBLISHER    L"StreamingIdiot"
#define IDI_SETUP    100
#define IDR_SCR      200
#define UNINST_KEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SIScreensaver"
#define DESKTOP_KEY  L"Control Panel\\Desktop"
#define DEFAULT_TIMEOUT_SECS 600
#define RUN_KEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE    L"SI Screensaver Signage"

static wchar_t g_dir[MAX_PATH];     /* %LOCALAPPDATA%\SI Screensaver */
static wchar_t g_scr[MAX_PATH];     /* ...\SIScreensaver.scr */
static wchar_t g_uninst[MAX_PATH];  /* ...\Uninstall.exe */
static wchar_t g_exe[MAX_PATH];     /* ...\SI Screensaver.exe (same program) */
static wchar_t g_menu[MAX_PATH];    /* Start Menu\Programs\SI Screensaver */

static void init_paths(void)
{
    wchar_t base[MAX_PATH] = L"";
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base);
    swprintf(g_dir, MAX_PATH, L"%ls\\SI Screensaver", base);
    swprintf(g_scr, MAX_PATH, L"%ls\\SIScreensaver.scr", g_dir);
    swprintf(g_uninst, MAX_PATH, L"%ls\\Uninstall.exe", g_dir);
    swprintf(g_exe, MAX_PATH, L"%ls\\SI Screensaver.exe", g_dir);
    wchar_t programs[MAX_PATH] = L"";
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, programs);
    swprintf(g_menu, MAX_PATH, L"%ls\\SI Screensaver", programs);
}

/* Create a Start Menu shortcut to the screensaver with the given arguments. */
static void make_shortcut(const wchar_t *name, const wchar_t *args, const wchar_t *desc)
{
    IShellLinkW *link = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW, (void **)&link)))
        return;
    IShellLinkW_SetPath(link, g_exe);
    IShellLinkW_SetArguments(link, args);
    IShellLinkW_SetDescription(link, desc);
    IShellLinkW_SetIconLocation(link, g_scr, 0);
    IShellLinkW_SetWorkingDirectory(link, g_dir);
    IPersistFile *pf = NULL;
    if (SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&pf))) {
        wchar_t path[MAX_PATH];
        swprintf(path, MAX_PATH, L"%ls\\%ls.lnk", g_menu, name);
        IPersistFile_Save(pf, path, TRUE);
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(link);
}

static int msg(const wchar_t *text, UINT flags)
{
    return MessageBoxW(NULL, text, APP_NAME L" Setup", flags | MB_SETFOREGROUND);
}

static void set_str(HKEY root, const wchar_t *key, const wchar_t *name, const wchar_t *val)
{
    RegSetKeyValueW(root, key, name, REG_SZ, val,
                    (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
}

static void set_dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD val)
{
    RegSetKeyValueW(root, key, name, REG_DWORD, &val, sizeof val);
}

static BOOL write_embedded_scr(void)
{
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(IDR_SCR), (LPCWSTR)RT_RCDATA);
    if (!res) return FALSE;
    DWORD size = SizeofResource(NULL, res);
    const void *data = LockResource(LoadResource(NULL, res));
    if (!data || !size) return FALSE;

    /* If the screensaver is running right now the file is locked. */
    for (int attempt = 0; attempt < 2; attempt++) {
        HANDLE f = CreateFileW(g_scr, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            BOOL ok = WriteFile(f, data, size, &written, NULL) && written == size;
            CloseHandle(f);
            return ok;
        }
        if (attempt == 0 &&
            msg(L"SI Screensaver is in use. Close it and click Retry.",
                MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
            return FALSE;
    }
    return FALSE;
}

static int install(void)
{
    if (msg(L"Install " APP_NAME L" " VERSION L" and make it your screensaver?\n\n"
            L"Google Chrome must be installed on this computer.",
            MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        return 0;

    CreateDirectoryW(g_dir, NULL);
    if (!write_embedded_scr()) {
        msg(L"Could not copy the screensaver file. Setup was not completed.",
            MB_OK | MB_ICONERROR);
        return 1;
    }

    /* Keep a copy of this program as the uninstaller. */
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (_wcsicmp(self, g_uninst) != 0) CopyFileW(self, g_uninst, FALSE);

    /* Make it the active screensaver. Keep the user's wait time if set. */
    set_str(HKEY_CURRENT_USER, DESKTOP_KEY, L"SCRNSAVE.EXE", g_scr);
    UINT timeout = 0;
    SystemParametersInfoW(SPI_GETSCREENSAVETIMEOUT, 0, &timeout, 0);
    if (timeout == 0) timeout = DEFAULT_TIMEOUT_SECS;
    SystemParametersInfoW(SPI_SETSCREENSAVETIMEOUT, timeout, NULL,
                          SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, TRUE, NULL,
                          SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);

    /* An .exe copy for shortcuts and start-up: Windows may run a .scr through
     * its screensaver association, which ignores extra arguments. */
    CopyFileW(g_scr, g_exe, FALSE);

    /* Start Menu shortcuts. */
    CoInitialize(NULL);
    CreateDirectoryW(g_menu, NULL);
    make_shortcut(L"SI Screensaver Settings", L"/c", L"Choose the pages and clock options");
    make_shortcut(L"SI Signage (full screen)", L"/signage",
                  L"Show the signage now. Press Ctrl+Shift+Q to close.");
    CoUninitialize();

    /* Settings > Apps entry. */
    wchar_t uninst_cmd[MAX_PATH + 32], icon[MAX_PATH + 4];
    swprintf(uninst_cmd, MAX_PATH + 32, L"\"%ls\" /uninstall", g_uninst);
    swprintf(icon, MAX_PATH + 4, L"%ls,0", g_scr);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"DisplayName", APP_NAME);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"DisplayVersion", VERSION);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"Publisher", PUBLISHER);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"DisplayIcon", icon);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"InstallLocation", g_dir);
    set_str(HKEY_CURRENT_USER, UNINST_KEY, L"UninstallString", uninst_cmd);
    set_dword(HKEY_CURRENT_USER, UNINST_KEY, L"NoModify", 1);
    set_dword(HKEY_CURRENT_USER, UNINST_KEY, L"NoRepair", 1);
    set_dword(HKEY_CURRENT_USER, UNINST_KEY, L"EstimatedSize", 200);

    if (msg(APP_NAME L" is installed.\n\n"
            L"Open the settings now to choose the web page for each monitor?",
            MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        ShellExecuteW(NULL, NULL, g_exe, L"/c", g_dir, SW_SHOWNORMAL);
    } else {
        ShellExecuteW(NULL, NULL, L"control.exe", L"desk.cpl,,@screensaver",
                      NULL, SW_SHOWNORMAL);
    }
    return 0;
}

static void delete_tree(const wchar_t *dir)
{
    wchar_t from[MAX_PATH + 2] = {0};          /* double-NUL terminated */
    wcsncpy(from, dir, MAX_PATH);
    SHFILEOPSTRUCTW op = {0};
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

static int uninstall(BOOL from_temp)
{
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);

    /* A program can't delete its own folder while running from it, so run
     * the uninstall from a copy in %TEMP%. */
    if (!from_temp) {
        if (msg(L"Remove " APP_NAME L" and its settings from this computer?",
                MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
            return 0;
        wchar_t tmp[MAX_PATH], copy[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        swprintf(copy, MAX_PATH, L"%lsSIScreensaver-uninstall.exe", tmp);
        if (CopyFileW(self, copy, FALSE)) {
            STARTUPINFOW si = { .cb = sizeof si };
            PROCESS_INFORMATION pi;
            wchar_t cmd[MAX_PATH * 2];
            swprintf(cmd, MAX_PATH * 2, L"\"%ls\" /uninstall-temp", copy);
            if (CreateProcessW(copy, cmd, NULL, NULL, FALSE, 0, NULL, tmp, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return 0;
            }
        }
        /* Fall through and do what we can from here. */
    } else {
        Sleep(800);   /* let the original process exit */
    }

    /* Stop using it as the screensaver if it is the current one. */
    wchar_t cur[MAX_PATH] = L"";
    DWORD size = sizeof cur;
    if (RegGetValueW(HKEY_CURRENT_USER, DESKTOP_KEY, L"SCRNSAVE.EXE", RRF_RT_REG_SZ,
                     NULL, cur, &size) == ERROR_SUCCESS && _wcsicmp(cur, g_scr) == 0) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, DESKTOP_KEY, L"SCRNSAVE.EXE");
        SystemParametersInfoW(SPI_SETSCREENSAVEACTIVE, FALSE, NULL,
                              SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\SI Screensaver");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE);
    delete_tree(g_menu);
    RegDeleteTreeW(HKEY_CURRENT_USER, UNINST_KEY);
    delete_tree(g_dir);

    msg(APP_NAME L" has been removed.", MB_OK | MB_ICONINFORMATION);

    if (from_temp) {
        /* Delete this temporary copy once we've exited. */
        wchar_t cmd[MAX_PATH * 2];
        swprintf(cmd, MAX_PATH * 2,
                 L"cmd.exe /c ping 127.0.0.1 -n 3 >nul & del /f /q \"%ls\"", self);
        STARTUPINFOW si = { .cb = sizeof si, .dwFlags = STARTF_USESHOWWINDOW,
                            .wShowWindow = SW_HIDE };
        PROCESS_INFORMATION pi;
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                           NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show)
{
    (void)inst; (void)prev; (void)show;
    init_paths();
    if (wcsstr(args, L"/uninstall-temp")) return uninstall(TRUE);
    if (wcsstr(args, L"/uninstall") || wcsstr(args, L"-uninstall")) return uninstall(FALSE);
    return install();
}
