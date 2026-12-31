/*
 * SI Screensaver
 *
 * Shows web pages full screen in Google Chrome (kiosk mode), one playlist
 * per monitor. Monitors with nothing to show get the SI logo with the time,
 * date, weather and a message bouncing around the screen.
 *
 *   /s          run as a screensaver (Windows passes this)
 *   /signage    run as full-screen signage: keeps the display on and only
 *               closes with Ctrl+Shift+Q
 *   /c[:hwnd]   settings
 *   /p <hwnd>   preview inside Screen Saver Settings
 *
 * Settings live in %LOCALAPPDATA%\SI Screensaver\settings.ini. A shared
 * settings file (path or URL) can replace them on every PC.
 *
 * Each Chrome window is driven through Chrome's DevTools HTTP endpoints on
 * 127.0.0.1 (/json/list, /json/new, /json/activate, /json/close). That is
 * how pages rotate, reload without flashing, and recover from errors. A
 * DevTools Protocol WebSocket (WinHTTP) asks each page whether it has
 * loaded, failed, or stopped responding.
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <winhttp.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <wchar.h>
#include <math.h>

#define APP_NAME       L"SI Screensaver"
#define APP_VERSION    L"2.4.3"
#define BUILTIN_URL    L"https://www.dancersinc.com/signage-display/"
#define OLD_REG_KEY    L"Software\\SI Screensaver"
#define RUN_KEY        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE      L"SI Screensaver Signage"
#define IDI_APP        100
#define MAX_MONS       16
#define MAX_ITEMS      24
#define URL_LEN        2048
#define PL_LEN         8192
#define MOVE_THRESHOLD 12
#define PORT_BASE      39222
#define WM_APP_OVERLAY (WM_APP + 1)

enum { OV_HIDE = 0, OV_CLOCK = 1, OV_RECONNECT = 2 };
enum { EXIT_ANY = 0, EXIT_KEYBOARD = 1, EXIT_HOTKEY = 2 };

/* ------------------------------------------------------------------ */
/* Globals                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    RECT    rc;
    wchar_t dev[CCHDEVICENAME];
    BOOL    primary;
    int     width, height;
} Monitor;

typedef struct {
    wchar_t playlist[MAX_MONS][PL_LEN];   /* lines separated by \r\n */
    int     rotate_secs, reload_mins;
    BOOL    mute;
    int     time_fmt;                     /* 0 Windows, 1 12-hour, 2 24-hour */
    BOOL    show_secs, show_date;
    int     color, size;
    wchar_t city[128];
    BOOL    celsius;
    wchar_t message[256];
    wchar_t logo[MAX_PATH];
    int     exit_mode;
    BOOL    autostart;                    /* local only */
    wchar_t shared[URL_LEN];              /* local only */
} Config;

typedef struct {
    wchar_t url[URL_LEN];
    int     start, end;                   /* minutes after midnight, -1 = always */
    int     secs;                         /* 0 = use rotate_secs */
} Item;

static HINSTANCE g_inst;
static Monitor   g_mons[MAX_MONS];
static int       g_nmons;
static Config    g_cfg;
static wchar_t   g_dir[MAX_PATH], g_ini[MAX_PATH], g_shared_cache[MAX_PATH];

static CRITICAL_SECTION g_lock;           /* guards g_weather */
static wchar_t   g_weather[160];
static volatile LONG g_quit, g_restart;

static wchar_t   g_log[MAX_PATH];
static CRITICAL_SECTION g_loglock;

static void *g_logo_img;                  /* GDI+ image, custom logo */
static int   g_logo_w, g_logo_h;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void trim(wchar_t *s)
{
    wchar_t *p = s;
    while (iswspace(*p)) p++;
    memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    size_t n = wcslen(s);
    while (n && iswspace(s[n - 1])) s[--n] = 0;
}

static void normalize_url(wchar_t *s, DWORD cch)
{
    trim(s);
    if (!*s || wcsstr(s, L"://") || _wcsnicmp(s, L"about:", 6) == 0 ||
        _wcsnicmp(s, L"file:", 5) == 0) return;
    wchar_t tmp[URL_LEN];
    swprintf(tmp, URL_LEN, L"https://%ls", s);
    wcsncpy(s, tmp, cch - 1);
    s[cch - 1] = 0;
}

/* Thread-safe strtok for wide strings. */
static wchar_t *tok(wchar_t *s, const wchar_t *delim, wchar_t **ctx)
{
    if (s) *ctx = s;
    wchar_t *p = *ctx;
    if (!p) return NULL;
    p += wcsspn(p, delim);
    if (!*p) { *ctx = NULL; return NULL; }
    wchar_t *end = p + wcscspn(p, delim);
    if (*end) { *end = 0; *ctx = end + 1; } else *ctx = NULL;
    return p;
}

static const wchar_t *short_dev(const wchar_t *dev)
{
    const wchar_t *s = wcsrchr(dev, L'\\');
    return s ? s + 1 : dev;
}

static BOOL file_exists(const wchar_t *p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static void utf8_to_wide(const char *s, wchar_t *out, int n)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n)) out[0] = 0;
}

static void init_paths(void)
{
    wchar_t base[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base)))
        GetTempPathW(MAX_PATH, base);
    swprintf(g_dir, MAX_PATH, L"%ls\\SI Screensaver", base);
    CreateDirectoryW(g_dir, NULL);
    swprintf(g_ini, MAX_PATH, L"%ls\\settings.ini", g_dir);
    swprintf(g_shared_cache, MAX_PATH, L"%ls\\shared-settings.ini", g_dir);
    swprintf(g_log, MAX_PATH, L"%ls\\log.txt", g_dir);
}

/* Wide string -> UTF-8 for log lines (small per-thread ring of buffers). */
static const char *U(const wchar_t *w)
{
    static __thread char ring[4][1200];
    static __thread int ri;
    char *b = ring[ri++ & 3];
    if (!w || !WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof ring[0], NULL, NULL)) b[0] = 0;
    return b;
}

/* Append a line to %LOCALAPPDATA%\SI Screensaver\log.txt */
static void log_msg(const char *fmt, ...)
{
    char line[2048];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d.%03d  ", st.wYear,
                     st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - n - 3, fmt, ap);
    va_end(ap);
    strcat(line, "\r\n");
    EnterCriticalSection(&g_loglock);
    HANDLE f = CreateFileW(g_log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(f, line, (DWORD)strlen(line), &w, NULL);
        CloseHandle(f);
    }
    LeaveCriticalSection(&g_loglock);
}

static void log_start(const char *mode)
{
    wchar_t prev[MAX_PATH];
    swprintf(prev, MAX_PATH, L"%ls\\log-previous.txt", g_dir);
    MoveFileExW(g_log, prev, MOVEFILE_REPLACE_EXISTING);
    log_msg("SI Screensaver %s starting (%s)", U(APP_VERSION), mode);
}

/* ------------------------------------------------------------------ */
/* Monitors                                                            */
/* ------------------------------------------------------------------ */

static BOOL CALLBACK mon_cb(HMONITOR hm, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc; (void)r; (void)lp;
    if (g_nmons >= MAX_MONS) return FALSE;
    MONITORINFOEXW mi = { .cbSize = sizeof mi };
    if (!GetMonitorInfoW(hm, (MONITORINFO *)&mi)) return TRUE;
    Monitor *m = &g_mons[g_nmons++];
    m->rc = mi.rcMonitor;
    m->primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    wcsncpy(m->dev, mi.szDevice, CCHDEVICENAME - 1);
    DEVMODEW dm = { .dmSize = sizeof dm };
    if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
        m->width = dm.dmPelsWidth;
        m->height = dm.dmPelsHeight;
    } else {
        m->width = m->rc.right - m->rc.left;
        m->height = m->rc.bottom - m->rc.top;
    }
    return TRUE;
}

static int mon_cmp(const void *a, const void *b)
{
    const Monitor *x = a, *y = b;
    if (x->primary != y->primary) return x->primary ? -1 : 1;
    if (x->rc.left != y->rc.left) return x->rc.left < y->rc.left ? -1 : 1;
    return x->rc.top < y->rc.top ? -1 : (x->rc.top > y->rc.top);
}

static void enum_monitors(void)
{
    g_nmons = 0;
    EnumDisplayMonitors(NULL, NULL, mon_cb, 0);
    qsort(g_mons, g_nmons, sizeof(Monitor), mon_cmp);
}

/* ------------------------------------------------------------------ */
/* HTTP (WinHTTP)                                                      */
/* ------------------------------------------------------------------ */

/* Returns the HTTP status, or -1. *body (if given) gets a NUL-terminated
 * malloc'd buffer the caller frees. */
static int http_request(const wchar_t *url, const wchar_t *method, char **body,
                        DWORD timeout_ms)
{
    if (body) *body = NULL;
    const DWORD PLEN = URL_LEN * 4;
    wchar_t host[256];
    wchar_t *path = malloc(PLEN * sizeof(wchar_t));
    wchar_t *extra = malloc(PLEN * sizeof(wchar_t));
    URL_COMPONENTS uc = { .dwStructSize = sizeof uc };
    uc.lpszHostName = host;   uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;    uc.dwUrlPathLength = PLEN;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = PLEN;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) { free(path); free(extra); return -1; }
    wcsncat(path, extra, PLEN - wcslen(path) - 1);
    free(extra);

    BOOL local = wcscmp(host, L"127.0.0.1") == 0;
    HINTERNET s = WinHttpOpen(L"SI-Screensaver/" APP_VERSION,
                              local ? WINHTTP_ACCESS_TYPE_NO_PROXY
                                    : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s && !local)
        s = WinHttpOpen(L"SI-Screensaver/" APP_VERSION, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { free(path); return -1; }
    WinHttpSetTimeouts(s, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    int status = -1;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, method, path, NULL, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ?
                                         WINHTTP_FLAG_SECURE : 0) : NULL;
    free(path);
    if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD code = 0, sz = sizeof code;
        if (WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz,
                                WINHTTP_NO_HEADER_INDEX))
            status = (int)code;
        if (body) {
            size_t cap = 8192, len = 0;
            char *buf = malloc(cap);
            for (;;) {
                DWORD avail = 0, got = 0;
                if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                if (len + avail + 1 > cap) {
                    while (len + avail + 1 > cap) cap *= 2;
                    if (cap > (8u << 20)) break;
                    buf = realloc(buf, cap);
                }
                if (!WinHttpReadData(r, buf + len, avail, &got) || !got) break;
                len += got;
            }
            buf[len] = 0;
            *body = buf;
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return status;
}

static void url_encode(const wchar_t *in, wchar_t *out, size_t n)
{
    char *utf8 = malloc(URL_LEN * 4);
    if (!WideCharToMultiByte(CP_UTF8, 0, in, -1, utf8, URL_LEN * 4, NULL, NULL)) utf8[0] = 0;
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)utf8; *p && o + 4 < n; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            out[o++] = *p;
        } else {
            swprintf(out + o, 4, L"%%%02X", *p);
            o += 3;
        }
    }
    out[o] = 0;
    free(utf8);
}

/* Tiny JSON readers: good enough for Chrome's /json and Open-Meteo. */
static const char *json_find(const char *obj, const char *key)
{
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(obj, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static BOOL json_str(const char *obj, const char *key, char *out, size_t n)
{
    const char *p = json_find(obj, key);
    if (!p || *p != '"') return FALSE;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < n) {
        if (*p == '\\' && p[1]) p++;
        out[o++] = *p++;
    }
    out[o] = 0;
    return TRUE;
}

static BOOL json_num(const char *obj, const char *key, double *out)
{
    const char *p = json_find(obj, key);
    if (!p) return FALSE;
    char *end;
    double v = strtod(p, &end);
    if (end == p) return FALSE;
    *out = v;
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Settings (INI)                                                      */
/* ------------------------------------------------------------------ */

static void ini_create_unicode(const wchar_t *file)
{
    if (file_exists(file)) return;
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(f, "\xFF\xFE", 2, &w, NULL);   /* UTF-16 so Unicode URLs survive */
    CloseHandle(f);
}

static void ini_puti(const wchar_t *f, const wchar_t *sec, const wchar_t *key, int v)
{
    wchar_t b[32];
    swprintf(b, 32, L"%d", v);
    WritePrivateProfileStringW(sec, key, b, f);
}

static void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < MAX_MONS; i++) wcscpy(c->playlist[i], BUILTIN_URL);
    c->rotate_secs = 60;
    c->reload_mins = 60;
    c->show_date = TRUE;
    c->size = 1;
}

/* Read settings from an INI file. Monitors without their own section copy
 * Monitor 1. Returns FALSE if the file doesn't exist. */
static BOOL config_read(Config *c, const wchar_t *f, BOOL local_keys)
{
    if (!file_exists(f)) return FALSE;
    c->rotate_secs = GetPrivateProfileIntW(L"General", L"RotateSeconds", 60, f);
    c->reload_mins = GetPrivateProfileIntW(L"General", L"ReloadMinutes", 60, f);
    c->mute        = GetPrivateProfileIntW(L"General", L"Mute", 0, f);
    c->exit_mode   = GetPrivateProfileIntW(L"General", L"CloseOn", EXIT_ANY, f);
    c->time_fmt    = GetPrivateProfileIntW(L"Clock", L"TimeFormat", 0, f);
    c->show_secs   = GetPrivateProfileIntW(L"Clock", L"Seconds", 0, f);
    c->show_date   = GetPrivateProfileIntW(L"Clock", L"Date", 1, f);
    c->color       = GetPrivateProfileIntW(L"Clock", L"Color", 0, f);
    c->size        = GetPrivateProfileIntW(L"Clock", L"Size", 1, f);
    c->celsius     = GetPrivateProfileIntW(L"Clock", L"Celsius", 0, f);
    GetPrivateProfileStringW(L"Clock", L"WeatherCity", L"", c->city, 128, f);
    GetPrivateProfileStringW(L"Clock", L"Message", L"", c->message, 256, f);
    GetPrivateProfileStringW(L"Clock", L"Logo", L"", c->logo, MAX_PATH, f);
    if (local_keys) {
        c->autostart = GetPrivateProfileIntW(L"General", L"StartWithWindows", 0, f);
        GetPrivateProfileStringW(L"General", L"SharedSettings", L"", c->shared, URL_LEN, f);
    }
    if (c->rotate_secs < 5) c->rotate_secs = 5;
    if (c->reload_mins < 0) c->reload_mins = 0;

    BOOL has[MAX_MONS] = {0};
    for (int i = 0; i < MAX_MONS; i++) {
        wchar_t sec[32];
        swprintf(sec, 32, L"Monitor%d", i + 1);
        int n = GetPrivateProfileIntW(sec, L"Items", -1, f);
        if (n < 0) continue;
        has[i] = TRUE;
        c->playlist[i][0] = 0;
        for (int k = 0; k < n && k < MAX_ITEMS; k++) {
            wchar_t key[16], line[URL_LEN + 32];
            swprintf(key, 16, L"Item%d", k + 1);
            GetPrivateProfileStringW(sec, key, L"", line, URL_LEN + 32, f);
            if (!line[0]) continue;
            size_t len = wcslen(c->playlist[i]);
            if (len) wcsncat(c->playlist[i], L"\r\n", PL_LEN - len - 1);
            wcsncat(c->playlist[i], line, PL_LEN - wcslen(c->playlist[i]) - 1);
        }
    }
    for (int i = 1; i < MAX_MONS; i++)
        if (!has[i]) wcscpy(c->playlist[i], has[0] ? c->playlist[0] : BUILTIN_URL);
    return TRUE;
}

static BOOL config_write(const Config *c, const wchar_t *f, int nmons)
{
    ini_create_unicode(f);
    if (!file_exists(f)) return FALSE;
    WritePrivateProfileStringW(L"Info", L"App", APP_NAME L" " APP_VERSION, f);
    ini_puti(f, L"General", L"RotateSeconds", c->rotate_secs);
    ini_puti(f, L"General", L"ReloadMinutes", c->reload_mins);
    ini_puti(f, L"General", L"Mute", c->mute);
    ini_puti(f, L"General", L"CloseOn", c->exit_mode);
    ini_puti(f, L"General", L"StartWithWindows", c->autostart);
    WritePrivateProfileStringW(L"General", L"SharedSettings", c->shared, f);
    ini_puti(f, L"Clock", L"TimeFormat", c->time_fmt);
    ini_puti(f, L"Clock", L"Seconds", c->show_secs);
    ini_puti(f, L"Clock", L"Date", c->show_date);
    ini_puti(f, L"Clock", L"Color", c->color);
    ini_puti(f, L"Clock", L"Size", c->size);
    ini_puti(f, L"Clock", L"Celsius", c->celsius);
    WritePrivateProfileStringW(L"Clock", L"WeatherCity", c->city, f);
    WritePrivateProfileStringW(L"Clock", L"Message", c->message, f);
    WritePrivateProfileStringW(L"Clock", L"Logo", c->logo, f);

    wchar_t *copy = malloc(PL_LEN * sizeof(wchar_t));
    for (int i = 0; i < nmons; i++) {
        wchar_t sec[32];
        swprintf(sec, 32, L"Monitor%d", i + 1);
        WritePrivateProfileStringW(sec, NULL, NULL, f);    /* clear old items */
        wcscpy(copy, c->playlist[i]);
        int n = 0;
        wchar_t *ctx = NULL;
        for (wchar_t *line = tok(copy, L"\r\n", &ctx); line && n < MAX_ITEMS;
             line = tok(NULL, L"\r\n", &ctx)) {
            trim(line);
            if (!*line) continue;
            wchar_t key[16];
            swprintf(key, 16, L"Item%d", ++n);
            WritePrivateProfileStringW(sec, key, line, f);
        }
        ini_puti(f, sec, L"Items", n);
    }
    free(copy);
    WritePrivateProfileStringW(NULL, NULL, NULL, f);       /* flush */
    return TRUE;
}

/* Settings from version 2.0-2.2 lived in the registry, one URL per display. */
static void config_migrate_registry(Config *c)
{
    wchar_t def[URL_LEN];
    DWORD sz = sizeof def;
    BOOL have_def = RegGetValueW(HKEY_CURRENT_USER, OLD_REG_KEY, L"DefaultURL",
                                 RRF_RT_REG_SZ, NULL, def, &sz) == ERROR_SUCCESS;
    for (int i = 0; i < MAX_MONS; i++) {
        wchar_t name[64], url[URL_LEN];
        BOOL got = FALSE;
        if (i < g_nmons) {
            swprintf(name, 64, L"URL_%ls", short_dev(g_mons[i].dev));
            sz = sizeof url;
            got = RegGetValueW(HKEY_CURRENT_USER, OLD_REG_KEY, name, RRF_RT_REG_SZ,
                               NULL, url, &sz) == ERROR_SUCCESS;
        }
        if (got) wcscpy(c->playlist[i], url);
        else if (have_def) wcscpy(c->playlist[i], def);
    }
}

static void config_load_local(Config *c)
{
    config_defaults(c);
    if (!config_read(c, g_ini, TRUE)) config_migrate_registry(c);
}

/* Download or copy the shared settings file. Returns TRUE if `dest` now
 * holds a fresh copy. */
static BOOL fetch_shared(const wchar_t *src, const wchar_t *dest)
{
    if (!src[0]) return FALSE;
    if (_wcsnicmp(src, L"http://", 7) != 0 && _wcsnicmp(src, L"https://", 8) != 0)
        return CopyFileW(src, dest, FALSE);

    char *body = NULL;
    int st = http_request(src, L"GET", &body, 15000);
    BOOL ok = FALSE;
    if (st == 200 && body && strchr(body, '[')) {
        /* Web servers usually send UTF-8; store as UTF-16 for the INI API. */
        int wn = MultiByteToWideChar(CP_UTF8, 0, body, -1, NULL, 0);
        wchar_t *w = malloc((wn + 1) * sizeof(wchar_t));
        MultiByteToWideChar(CP_UTF8, 0, body, -1, w, wn);
        const wchar_t *start = (w[0] == 0xFEFF) ? w + 1 : w;
        HANDLE f = CreateFileW(dest, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD wr;
            WriteFile(f, "\xFF\xFE", 2, &wr, NULL);
            WriteFile(f, start, (DWORD)(wcslen(start) * sizeof(wchar_t)), &wr, NULL);
            CloseHandle(f);
            ok = TRUE;
        }
        free(w);
    }
    free(body);
    return ok;
}

/* The settings this run uses: local settings, replaced by the shared file
 * when one is configured (falling back to the last copy if it's offline). */
static void config_load_effective(Config *c)
{
    config_load_local(c);
    if (!c->shared[0]) return;
    wchar_t *shared = malloc(URL_LEN * sizeof(wchar_t));
    wcscpy(shared, c->shared);
    BOOL autostart = c->autostart;
    fetch_shared(shared, g_shared_cache);
    Config *s = malloc(sizeof(Config));
    config_defaults(s);
    if (config_read(s, g_shared_cache, FALSE)) {
        *c = *s;
        wcscpy(c->shared, shared);
        c->autostart = autostart;
    }
    free(s);
    free(shared);
}

static void apply_autostart(BOOL on)
{
    if (on) {
        wchar_t self[MAX_PATH], cmd[MAX_PATH + 32], exe[MAX_PATH];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        /* Prefer the installed .exe copy: a .scr may be run through the
         * screensaver association, which ignores "/signage". */
        swprintf(exe, MAX_PATH, L"%ls\\SI Screensaver.exe", g_dir);
        if (file_exists(exe)) wcscpy(self, exe);
        swprintf(cmd, MAX_PATH + 32, L"\"%ls\" /signage", self);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, REG_SZ, cmd,
                        (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE);
    }
}

/* ------------------------------------------------------------------ */
/* Playlists                                                           */
/* ------------------------------------------------------------------ */

/* Each line: [HH:MM-HH:MM] URL [seconds]   (# starts a comment) */
static int parse_playlist(const wchar_t *text, Item *items, int max)
{
    wchar_t *copy = malloc(PL_LEN * sizeof(wchar_t));
    wcsncpy(copy, text, PL_LEN - 1);
    copy[PL_LEN - 1] = 0;
    int n = 0;
    wchar_t *ctx = NULL;
    for (wchar_t *line = tok(copy, L"\r\n", &ctx); line && n < max;
         line = tok(NULL, L"\r\n", &ctx)) {
        trim(line);
        if (!*line || *line == L'#') continue;
        Item *it = &items[n];
        it->start = it->end = -1;
        it->secs = 0;
        int h1, m1, h2, m2, used = 0;
        if (swscanf(line, L"%d:%d-%d:%d%n", &h1, &m1, &h2, &m2, &used) == 4 && used > 0) {
            it->start = (h1 % 24) * 60 + m1 % 60;
            it->end = (h2 % 24) * 60 + m2 % 60;
            line += used;
            while (iswspace(*line)) line++;
        }
        wchar_t *sp = line;
        while (*sp && !iswspace(*sp)) sp++;
        if (*sp) {
            *sp++ = 0;
            int secs = 0;
            if (swscanf(sp, L"%d", &secs) == 1 && secs > 0) it->secs = secs < 5 ? 5 : secs;
        }
        wcsncpy(it->url, line, URL_LEN - 1);
        it->url[URL_LEN - 1] = 0;
        normalize_url(it->url, URL_LEN);
        if (it->url[0]) n++;
    }
    free(copy);
    return n;
}

static BOOL item_active(const Item *it, int now_min)
{
    if (it->start < 0 || it->start == it->end) return TRUE;
    if (it->start < it->end) return now_min >= it->start && now_min < it->end;
    return now_min >= it->start || now_min < it->end;      /* e.g. 17:00-09:00 */
}

static int minutes_now(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    return st.wHour * 60 + st.wMinute;
}

/* ------------------------------------------------------------------ */
/* GDI+ (custom logo images: PNG, JPG, BMP, GIF)                       */
/* ------------------------------------------------------------------ */

typedef struct { UINT32 ver; void *cb; BOOL no_thread; BOOL no_codecs; } GpStartupInput;
int WINAPI GdiplusStartup(ULONG_PTR *, const GpStartupInput *, void *);
int WINAPI GdipLoadImageFromFile(const WCHAR *, void **);
int WINAPI GdipGetImageWidth(void *, UINT *);
int WINAPI GdipGetImageHeight(void *, UINT *);
int WINAPI GdipCreateFromHDC(HDC, void **);
int WINAPI GdipSetInterpolationMode(void *, int);
int WINAPI GdipDrawImageRectI(void *, void *, int, int, int, int);
int WINAPI GdipDeleteGraphics(void *);

static void load_logo(void)
{
    if (!g_cfg.logo[0] || !file_exists(g_cfg.logo)) return;
    static ULONG_PTR token;
    GpStartupInput in = { 1, NULL, FALSE, FALSE };
    if (GdiplusStartup(&token, &in, NULL) != 0) return;
    void *img = NULL;
    if (GdipLoadImageFromFile(g_cfg.logo, &img) != 0 || !img) return;
    UINT w = 0, h = 0;
    GdipGetImageWidth(img, &w);
    GdipGetImageHeight(img, &h);
    if (!w || !h) return;
    g_logo_img = img;
    g_logo_w = (int)w;
    g_logo_h = (int)h;
}

/* ------------------------------------------------------------------ */
/* Background thread: weather + shared settings refresh                */
/* ------------------------------------------------------------------ */

static const wchar_t *weather_text(int code)
{
    if (code == 0) return L"Clear";
    if (code == 1) return L"Mostly clear";
    if (code == 2) return L"Partly cloudy";
    if (code == 3) return L"Overcast";
    if (code == 45 || code == 48) return L"Fog";
    if (code >= 51 && code <= 57) return L"Drizzle";
    if (code >= 61 && code <= 67) return L"Rain";
    if (code >= 71 && code <= 77) return L"Snow";
    if (code >= 80 && code <= 82) return L"Showers";
    if (code >= 85 && code <= 86) return L"Snow showers";
    if (code >= 95) return L"Thunderstorms";
    return L"";
}

static void update_weather(void)
{
    static double lat, lon;
    static BOOL located;
    static wchar_t place[128];
    if (!located) {
        wchar_t enc[512], url[1024];
        url_encode(g_cfg.city, enc, 512);
        swprintf(url, 1024, L"https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&name=%ls", enc);
        char *b = NULL;
        if (http_request(url, L"GET", &b, 10000) == 200 && b &&
            json_num(b, "latitude", &lat) && json_num(b, "longitude", &lon)) {
            char name[128] = "";
            json_str(b, "name", name, sizeof name);
            utf8_to_wide(name, place, 128);
            located = TRUE;
        }
        free(b);
        if (!located) return;
    }
    wchar_t url[512];
    swprintf(url, 512, L"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             L"&current=temperature_2m,weather_code&temperature_unit=%ls",
             lat, lon, g_cfg.celsius ? L"celsius" : L"fahrenheit");
    char *b = NULL;
    if (http_request(url, L"GET", &b, 10000) == 200 && b) {
        const char *cur = strstr(b, "\"current\":");
        double t, code;
        if (cur && json_num(cur, "temperature_2m", &t) && json_num(cur, "weather_code", &code)) {
            wchar_t w[160];
            swprintf(w, 160, L"%d\x00B0%ls  %ls  \x00B7  %ls", (int)lround(t),
                     g_cfg.celsius ? L"C" : L"F", weather_text((int)code), place);
            EnterCriticalSection(&g_lock);
            wcscpy(g_weather, w);
            LeaveCriticalSection(&g_lock);
        }
    }
    free(b);
}

static BOOL files_differ(const wchar_t *a, const wchar_t *b)
{
    HANDLE fa = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE fb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BOOL differ = TRUE;
    if (fa != INVALID_HANDLE_VALUE && fb != INVALID_HANDLE_VALUE) {
        static char ba[4096], bb[4096];
        differ = FALSE;
        for (;;) {
            DWORD ra = 0, rb = 0;
            ReadFile(fa, ba, sizeof ba, &ra, NULL);
            ReadFile(fb, bb, sizeof bb, &rb, NULL);
            if (ra != rb || memcmp(ba, bb, ra)) { differ = TRUE; break; }
            if (!ra) break;
        }
    }
    if (fa != INVALID_HANDLE_VALUE) CloseHandle(fa);
    if (fb != INVALID_HANDLE_VALUE) CloseHandle(fb);
    return differ;
}

static DWORD WINAPI background_thread(LPVOID p)
{
    (void)p;
    DWORD last_weather = 0, last_shared = GetTickCount();
    BOOL first = TRUE;
    while (!g_quit) {
        DWORD now = GetTickCount();
        if (g_cfg.city[0] && (first || now - last_weather > 15 * 60 * 1000)) {
            update_weather();
            last_weather = now;
        }
        /* Every 10 minutes, check whether the shared settings changed. */
        if (g_cfg.shared[0] && now - last_shared > 10 * 60 * 1000) {
            last_shared = now;
            wchar_t tmp[MAX_PATH];
            swprintf(tmp, MAX_PATH, L"%ls\\shared-settings.new", g_dir);
            if (fetch_shared(g_cfg.shared, tmp) && files_differ(tmp, g_shared_cache))
                InterlockedExchange(&g_restart, 1);
            DeleteFileW(tmp);
        }
        first = FALSE;
        for (int i = 0; i < 10 && !g_quit; i++) Sleep(100);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Bouncing clock window                                               */
/* ------------------------------------------------------------------ */

#define CLOCK_TIMER 1

/* Clock colours: the spike-tape colours of Recital Show Player and the other studio tools. */
static const COLORREF ACCENTS[] = {
    RGB(232, 80, 138),  RGB(233, 236, 245), RGB(25, 167, 188),
    RGB(242, 194, 0),   RGB(69, 168, 82),
};
static const int SIZE_PCT[] = { 8, 12, 16 };

typedef struct {
    BOOL    fullscreen;
    int     status;                     /* OV_CLOCK or OV_RECONNECT */
    int     W, H;
    double  x, y, vx, vy;
    LARGE_INTEGER last, freq;
    HDC     card_dc;
    HBITMAP card_bmp, card_old;
    int     cw, ch, margin;
    RECT    prev;                       /* where the card was last drawn */
    wchar_t shown[1024];
    HFONT   f_time, f_small, f_status;
    HICON   icon;
    int     logo_h;
} Clock;

typedef struct { wchar_t text[300]; HFONT font; COLORREF color; } Line;

static int clock_lines(Clock *c, Line *ln)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = 0;
    const wchar_t *fmt = NULL;
    DWORD flags = 0;
    if (g_cfg.time_fmt == 1) fmt = g_cfg.show_secs ? L"h:mm:ss tt" : L"h:mm tt";
    else if (g_cfg.time_fmt == 2) fmt = g_cfg.show_secs ? L"HH:mm:ss" : L"HH:mm";
    else flags = g_cfg.show_secs ? 0 : TIME_NOSECONDS;
    if (!GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, flags, &st, fmt, ln[n].text, 300))
        swprintf(ln[n].text, 300, L"%02d:%02d", st.wHour, st.wMinute);
    ln[n].font = c->f_time;
    ln[n++].color = RGB(255, 255, 255);

    COLORREF accent = ACCENTS[(unsigned)g_cfg.color % 5];
    if (g_cfg.show_date) {
        if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &st, NULL,
                             ln[n].text, 300, NULL))
            swprintf(ln[n].text, 300, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
        ln[n].font = c->f_small;
        ln[n++].color = accent;
    }
    EnterCriticalSection(&g_lock);
    if (g_weather[0]) {
        wcscpy(ln[n].text, g_weather);
        ln[n].font = c->f_small;
        ln[n++].color = RGB(210, 210, 210);
    }
    LeaveCriticalSection(&g_lock);
    if (g_cfg.message[0]) {
        wcsncpy(ln[n].text, g_cfg.message, 299);
        ln[n].text[299] = 0;
        ln[n].font = c->f_small;
        ln[n++].color = RGB(255, 255, 255);
    }
    if (c->status == OV_RECONNECT) {
        wcscpy(ln[n].text, L"Reconnecting\x2026");
        ln[n].font = c->f_status;
        ln[n++].color = accent;
    }
    return n;
}

static void clock_release_card(Clock *c)
{
    if (!c->card_dc) return;
    SelectObject(c->card_dc, c->card_old);
    DeleteObject(c->card_bmp);
    DeleteDC(c->card_dc);
    c->card_dc = NULL;
}

static void clock_render(Clock *c, Line *ln, int n)
{
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    SIZE sz[8];
    int textw = 0, texth = 0;
    for (int i = 0; i < n; i++) {
        SelectObject(dc, ln[i].font);
        GetTextExtentPoint32W(dc, ln[i].text, (int)wcslen(ln[i].text), &sz[i]);
        if (sz[i].cx > textw) textw = sz[i].cx;
        texth += sz[i].cy;
    }
    int logo_h = c->logo_h;
    int logo_w = g_logo_img ? logo_h * g_logo_w / g_logo_h : logo_h;
    int max_logo_w = c->W / 3;
    if (logo_w > max_logo_w) { logo_h = logo_h * max_logo_w / logo_w; logo_w = max_logo_w; }
    int gap = c->logo_h / 5;
    int bodyw = logo_w + gap + textw;
    int bodyh = logo_h > texth ? logo_h : texth;

    clock_release_card(c);
    c->cw = bodyw + 2 * c->margin;
    c->ch = bodyh + 2 * c->margin;
    c->card_dc = dc;
    c->card_bmp = CreateCompatibleBitmap(screen, c->cw, c->ch);
    c->card_old = SelectObject(dc, c->card_bmp);
    ReleaseDC(NULL, screen);

    RECT all = { 0, 0, c->cw, c->ch };
    FillRect(dc, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
    int ox = c->margin, oy = c->margin, ly = oy + (bodyh - logo_h) / 2;
    if (g_logo_img) {
        void *g = NULL;
        if (GdipCreateFromHDC(dc, &g) == 0) {
            GdipSetInterpolationMode(g, 7 /* HighQualityBicubic */);
            GdipDrawImageRectI(g, g_logo_img, ox, ly, logo_w, logo_h);
            GdipDeleteGraphics(g);
        }
    } else {
        DrawIconEx(dc, ox, ly, c->icon, logo_w, logo_h, 0, NULL, DI_NORMAL);
    }
    SetBkMode(dc, TRANSPARENT);
    int tx = ox + logo_w + gap, ty = oy + (bodyh - texth) / 2;
    for (int i = 0; i < n; i++) {
        SelectObject(dc, ln[i].font);
        SetTextColor(dc, ln[i].color);
        TextOutW(dc, tx, ty, ln[i].text, (int)wcslen(ln[i].text));
        ty += sz[i].cy;
    }
}

static void clock_free(Clock *c)
{
    clock_release_card(c);
    if (c->f_time) DeleteObject(c->f_time);
    if (c->f_small) DeleteObject(c->f_small);
    if (c->f_status) DeleteObject(c->f_status);
    if (c->icon) DestroyIcon(c->icon);
    free(c);
}

static void clock_setup(Clock *c, int W, int H)
{
    c->W = W; c->H = H;
    int base = H < W ? H : W;
    int tpx = base * SIZE_PCT[(unsigned)g_cfg.size % 3] / 100;  if (tpx < 8) tpx = 8;
    int spx = tpx / 3;                                         if (spx < 5) spx = 5;
    if (c->f_time) DeleteObject(c->f_time);
    if (c->f_small) DeleteObject(c->f_small);
    if (c->f_status) DeleteObject(c->f_status);
    if (c->icon) DestroyIcon(c->icon);
    c->f_time = CreateFontW(-tpx, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                            CLEARTYPE_QUALITY, 0, L"Segoe UI");
    c->f_small = CreateFontW(-spx, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                             CLEARTYPE_QUALITY, 0, L"Segoe UI");
    c->f_status = CreateFontW(-spx, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    c->logo_h = tpx * 3 / 2;
    int isz = c->logo_h > 256 ? 256 : c->logo_h;
    c->icon = LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, isz, isz, 0);
    double speed = base / 6.0;
    if (speed < 8) speed = 8;
    c->vx = (c->vx < 0 ? -1 : 1) * speed;
    c->vy = (c->vy < 0 ? -1 : 1) * speed * 0.75;
    c->margin = (int)(speed * 0.1) + 4;
    c->shown[0] = 0;
}

static void clock_frame(HWND h, Clock *c)
{
    Line ln[8];
    int n = clock_lines(c, ln);
    wchar_t key[1024] = L"";
    for (int i = 0; i < n; i++) {
        wcsncat(key, ln[i].text, 1023 - wcslen(key));
        wcsncat(key, L"|", 1023 - wcslen(key));
    }
    HDC dc = GetDC(h);
    if (wcscmp(key, c->shown) != 0) {
        clock_render(c, ln, n);
        wcscpy(c->shown, key);
        FillRect(dc, &c->prev, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double dt = (double)(now.QuadPart - c->last.QuadPart) / (double)c->freq.QuadPart;
    c->last = now;
    if (dt > 0.1) dt = 0.1;

    int bw = c->cw - 2 * c->margin, bh = c->ch - 2 * c->margin;
    c->x += c->vx * dt;
    c->y += c->vy * dt;
    if (c->x < 0)          { c->x = 0;          c->vx =  fabs(c->vx); }
    if (c->x > c->W - bw)  { c->x = c->W - bw;  c->vx = -fabs(c->vx); }
    if (c->y < 0)          { c->y = 0;          c->vy =  fabs(c->vy); }
    if (c->y > c->H - bh)  { c->y = c->H - bh;  c->vy = -fabs(c->vy); }
    if (bw > c->W) c->x = (c->W - bw) / 2.0;
    if (bh > c->H) c->y = (c->H - bh) / 2.0;

    int px = (int)c->x - c->margin, py = (int)c->y - c->margin;
    BitBlt(dc, px, py, c->cw, c->ch, c->card_dc, 0, 0, SRCCOPY);
    SetRect(&c->prev, px, py, px + c->cw, py + c->ch);
    ReleaseDC(h, dc);
}

static LRESULT CALLBACK clock_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    Clock *c = (Clock *)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        c = calloc(1, sizeof *c);
        c->fullscreen = cs->lpCreateParams != NULL;
        c->status = OV_CLOCK;
        QueryPerformanceFrequency(&c->freq);
        QueryPerformanceCounter(&c->last);
        srand(GetTickCount() ^ (DWORD)(UINT_PTR)h);
        c->vx = (rand() & 1) ? 1 : -1;
        c->vy = (rand() & 1) ? 1 : -1;
        clock_setup(c, cs->cx, cs->cy);
        c->x = rand() % (cs->cx / 2 + 1);
        c->y = rand() % (cs->cy / 2 + 1);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)c);
        SetTimer(h, CLOCK_TIMER, 15, NULL);
        return 0;
    }
    case WM_SIZE:
        if (c && LOWORD(lp) && HIWORD(lp)) clock_setup(c, LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_TIMER:
        if (c && IsWindowVisible(h)) clock_frame(h, c);
        return 0;
    case WM_APP_OVERLAY:
        if (!c) return 0;
        if (wp == OV_HIDE) {
            ShowWindow(h, SW_HIDE);
        } else {
            c->status = (int)wp;
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        if (c && c->card_dc) {
            HDC dc = GetDC(h);
            BitBlt(dc, c->prev.left, c->prev.top, c->cw, c->ch, c->card_dc, 0, 0, SRCCOPY);
            ReleaseDC(h, dc);
        }
        return 0;
    }
    case WM_SETCURSOR:
        if (c && c->fullscreen) { SetCursor(NULL); return TRUE; }
        break;
    case WM_DESTROY:
        KillTimer(h, CLOCK_TIMER);
        if (c) { clock_free(c); SetWindowLongPtrW(h, GWLP_USERDATA, 0); }
        if (GetWindowLongPtrW(h, GWL_STYLE) & WS_CHILD) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void register_clock_class(void)
{
    WNDCLASSW wc = { .lpfnWndProc = clock_proc, .hInstance = g_inst,
                     .lpszClassName = L"SIClock",
                     .hCursor = LoadCursor(NULL, IDC_ARROW) };
    RegisterClassW(&wc);
}

/* ------------------------------------------------------------------ */
/* Preview in Screen Saver Settings                                    */
/* ------------------------------------------------------------------ */

static int show_preview(HWND parent)
{
    if (!IsWindow(parent)) return 0;
    register_clock_class();
    RECT r;
    GetClientRect(parent, &r);
    CreateWindowExW(0, L"SIClock", L"", WS_CHILD | WS_VISIBLE,
                    0, 0, r.right, r.bottom, parent, NULL, g_inst, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* "Identify monitors"                                                 */
/* ------------------------------------------------------------------ */

static HFONT big_font(int px)
{
    return CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                       CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

static LRESULT CALLBACK ident_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH bg = CreateSolidBrush(RGB(22, 26, 37));   /* Show Player panel colour */
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        wchar_t txt[8];
        swprintf(txt, 8, L"%d", (int)GetWindowLongPtrW(h, GWLP_USERDATA));
        HFONT f = big_font((r.bottom - r.top) * 7 / 10);
        HGDIOBJ old = SelectObject(dc, f);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(233, 236, 245));
        DrawTextW(dc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        DeleteObject(f);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
    case WM_LBUTTONDOWN:
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void identify_monitors(void)
{
    static BOOL reg;
    if (!reg) {
        WNDCLASSW wc = { .lpfnWndProc = ident_proc, .hInstance = g_inst,
                         .lpszClassName = L"SIIdentify",
                         .hCursor = LoadCursor(NULL, IDC_ARROW) };
        RegisterClassW(&wc);
        reg = TRUE;
    }
    for (int i = 0; i < g_nmons; i++) {
        RECT *r = &g_mons[i].rc;
        int sz = (r->bottom - r->top) / 4;
        HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"SIIdentify", L"",
                                 WS_POPUP | WS_BORDER, r->left + 40, r->top + 40, sz, sz,
                                 NULL, NULL, g_inst, NULL);
        SetWindowLongPtrW(h, GWLP_USERDATA, i + 1);
        ShowWindow(h, SW_SHOWNOACTIVATE);
        SetTimer(h, 1, 3000, NULL);
    }
}

/* ------------------------------------------------------------------ */
/* Settings window                                                     */
/* ------------------------------------------------------------------ */

enum {
    ID_OK = 1, ID_CANCEL = 2, ID_IDENTIFY = 10, ID_COPYALL, ID_RESET,
    ID_ROTATE = 30, ID_RELOAD, ID_MUTE, ID_TIMEFMT, ID_SECS, ID_DATE, ID_COLOR,
    ID_SIZE, ID_CITY, ID_UNITS, ID_MSG, ID_LOGO, ID_BROWSE, ID_EXIT, ID_AUTOSTART,
    ID_SHARED, ID_EXPORT, ID_VIEWLOG, ID_EDIT0 = 100,
};

static HWND  g_set, g_edits[MAX_MONS];
static HFONT g_font, g_bold;
static BOOL  g_done;

static HWND ctl(int id) { return GetDlgItem(g_set, id); }

static int get_int(int id, int def)
{
    wchar_t b[32];
    GetWindowTextW(ctl(id), b, 32);
    return b[0] ? _wtoi(b) : def;
}

static void set_int(int id, int v)
{
    wchar_t b[32];
    swprintf(b, 32, L"%d", v);
    SetWindowTextW(ctl(id), b);
}

static BOOL get_check(int id) { return SendMessageW(ctl(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void set_check(int id, BOOL on) { SendMessageW(ctl(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }
static int  get_combo(int id) { int v = (int)SendMessageW(ctl(id), CB_GETCURSEL, 0, 0); return v < 0 ? 0 : v; }
static void set_combo(int id, int v) { SendMessageW(ctl(id), CB_SETCURSEL, v, 0); }

static void form_to_config(Config *c)
{
    for (int i = 0; i < g_nmons; i++) GetWindowTextW(g_edits[i], c->playlist[i], PL_LEN);
    c->rotate_secs = get_int(ID_ROTATE, 60);
    if (c->rotate_secs < 5) c->rotate_secs = 5;
    c->reload_mins = get_int(ID_RELOAD, 0);
    if (c->reload_mins < 0) c->reload_mins = 0;
    c->mute = get_check(ID_MUTE);
    c->time_fmt = get_combo(ID_TIMEFMT);
    c->show_secs = get_check(ID_SECS);
    c->show_date = get_check(ID_DATE);
    c->color = get_combo(ID_COLOR);
    c->size = get_combo(ID_SIZE);
    GetWindowTextW(ctl(ID_CITY), c->city, 128);      trim(c->city);
    c->celsius = get_combo(ID_UNITS) == 1;
    GetWindowTextW(ctl(ID_MSG), c->message, 256);    trim(c->message);
    GetWindowTextW(ctl(ID_LOGO), c->logo, MAX_PATH); trim(c->logo);
    c->exit_mode = get_combo(ID_EXIT);
    c->autostart = get_check(ID_AUTOSTART);
    GetWindowTextW(ctl(ID_SHARED), c->shared, URL_LEN); trim(c->shared);
}

static void config_to_form(const Config *c)
{
    for (int i = 0; i < g_nmons; i++) SetWindowTextW(g_edits[i], c->playlist[i]);
    set_int(ID_ROTATE, c->rotate_secs);
    set_int(ID_RELOAD, c->reload_mins);
    set_check(ID_MUTE, c->mute);
    set_combo(ID_TIMEFMT, c->time_fmt);
    set_check(ID_SECS, c->show_secs);
    set_check(ID_DATE, c->show_date);
    set_combo(ID_COLOR, c->color);
    set_combo(ID_SIZE, c->size);
    SetWindowTextW(ctl(ID_CITY), c->city);
    set_combo(ID_UNITS, c->celsius ? 1 : 0);
    SetWindowTextW(ctl(ID_MSG), c->message);
    SetWindowTextW(ctl(ID_LOGO), c->logo);
    set_combo(ID_EXIT, c->exit_mode);
    set_check(ID_AUTOSTART, c->autostart);
    SetWindowTextW(ctl(ID_SHARED), c->shared);
}

static void browse_logo(void)
{
    wchar_t file[MAX_PATH] = L"";
    GetWindowTextW(ctl(ID_LOGO), file, MAX_PATH);
    OPENFILENAMEW ofn = { .lStructSize = sizeof ofn, .hwndOwner = g_set,
        .lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All files\0*.*\0",
        .lpstrFile = file, .nMaxFile = MAX_PATH,
        .lpstrTitle = L"Choose a logo image",
        .Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY };
    if (GetOpenFileNameW(&ofn)) SetWindowTextW(ctl(ID_LOGO), file);
}

static void export_settings(void)
{
    wchar_t file[MAX_PATH] = L"SI Screensaver settings.ini";
    OPENFILENAMEW ofn = { .lStructSize = sizeof ofn, .hwndOwner = g_set,
        .lpstrFilter = L"Settings file (*.ini)\0*.ini\0",
        .lpstrFile = file, .nMaxFile = MAX_PATH, .lpstrDefExt = L"ini",
        .lpstrTitle = L"Export settings for other PCs",
        .Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY };
    if (!GetSaveFileNameW(&ofn)) return;
    Config *c = malloc(sizeof(Config));
    config_load_local(c);
    form_to_config(c);
    c->shared[0] = 0;          /* other PCs shouldn't point at themselves */
    c->autostart = FALSE;
    DeleteFileW(file);
    if (config_write(c, file, g_nmons))
        MessageBoxW(g_set, L"Settings exported.\n\nPut this file on a network folder or "
                    L"website, then enter its location under \"Shared settings\" on each PC.",
                    APP_NAME, MB_OK | MB_ICONINFORMATION);
    else
        MessageBoxW(g_set, L"Could not save the file.", APP_NAME, MB_OK | MB_ICONERROR);
    free(c);
}

static LRESULT CALLBACK settings_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_OK: {
            Config *c = malloc(sizeof(Config));
            config_load_local(c);
            form_to_config(c);
            BOOL ok = config_write(c, g_ini, g_nmons);
            if (ok) apply_autostart(c->autostart);
            free(c);
            if (!ok) {
                MessageBoxW(h, L"Could not save settings.", APP_NAME, MB_OK | MB_ICONERROR);
                return 0;
            }
            DestroyWindow(h);
            return 0;
        }
        case ID_CANCEL:
            DestroyWindow(h);
            return 0;
        case ID_IDENTIFY:
            identify_monitors();
            return 0;
        case ID_COPYALL: {
            wchar_t *buf = malloc(PL_LEN * sizeof(wchar_t));
            GetWindowTextW(g_edits[0], buf, PL_LEN);
            for (int i = 1; i < g_nmons; i++) SetWindowTextW(g_edits[i], buf);
            free(buf);
            return 0;
        }
        case ID_RESET:
            for (int i = 0; i < g_nmons; i++) SetWindowTextW(g_edits[i], BUILTIN_URL);
            return 0;
        case ID_BROWSE:
            browse_logo();
            return 0;
        case ID_EXPORT:
            export_settings();
            return 0;
        case ID_VIEWLOG:
            if (file_exists(g_log))
                ShellExecuteW(h, NULL, L"notepad.exe", g_log, NULL, SW_SHOWNORMAL);
            else
                MessageBoxW(h, L"There's no log yet. It's written each time the screensaver runs.",
                            APP_NAME, MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        break;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        if ((HWND)lp && GetWindowLongPtrW((HWND)lp, GWLP_USERDATA) == 1)
            SetTextColor((HDC)wp, GetSysColor(COLOR_GRAYTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_done = TRUE;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HWND add(const wchar_t *cls, const wchar_t *text, DWORD style, DWORD ex,
                int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             g_set, (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

static void label(const wchar_t *t, int x, int y, int w)
{
    add(L"STATIC", t, SS_LEFT, 0, x, y + 4, w, 20, -1, g_font);
}

static void hint(const wchar_t *t, int x, int y, int w, int h)
{
    HWND s = add(L"STATIC", t, SS_LEFT, 0, x, y, w, h, -1, g_font);
    SetWindowLongPtrW(s, GWLP_USERDATA, 1);   /* drawn grey */
}

static void edit(int id, int x, int y, int w)
{
    add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, x, y, w, 24, id, g_font);
}

static void check(int id, const wchar_t *t, int x, int y, int w)
{
    add(L"BUTTON", t, WS_TABSTOP | BS_AUTOCHECKBOX, 0, x, y + 2, w, 20, id, g_font);
}

static void combo(int id, int x, int y, int w, const wchar_t *const *items)
{
    HWND c = add(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0,
                 x, y, w, 200, id, g_font);
    for (; *items; items++) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)*items);
}

static void group(const wchar_t *t, int x, int y, int w, int h)
{
    add(L"BUTTON", t, BS_GROUPBOX, 0, x, y, w, h, -1, g_bold);
}

static int show_settings(HWND owner)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    enum_monitors();

    NONCLIENTMETRICSW ncm = { .cbSize = sizeof ncm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_SEMIBOLD;
    g_bold = CreateFontIndirectW(&lf);
    lf.lfHeight = lf.lfHeight * 16 / 10;
    HFONT title_font = CreateFontIndirectW(&lf);

    WNDCLASSW wc = {
        .lpfnWndProc = settings_proc, .hInstance = g_inst,
        .lpszClassName = L"SISettings",
        .hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP)),
        .hCursor = LoadCursor(NULL, IDC_ARROW),
        .hbrBackground = GetSysColorBrush(COLOR_WINDOW),
    };
    RegisterClassW(&wc);

    const int W = 780, P = 16, IW = W - 2 * P;
    int eh = g_nmons <= 2 ? 64 : (g_nmons <= 4 ? 46 : 30);
    int monh = g_nmons * (22 + eh + 8);
    int clientH = 98 + monh + 66 + 170 + 128 + 48;
    RECT wr = { 0, 0, W, clientH };
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&wr, style, FALSE);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int wy = wa.top + (wa.bottom - wa.top - wh) / 2;
    if (wy < wa.top) wy = wa.top;

    g_set = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"SISettings",
                            APP_NAME L" Settings", style,
                            wa.left + (wa.right - wa.left - ww) / 2, wy, ww, wh,
                            owner, NULL, g_inst, NULL);

    add(L"STATIC", APP_NAME, 0, 0, P, 10, 300, 32, -1, title_font);
    hint(L"Version " APP_VERSION, W - P - 100, 18, 100, 20);
    add(L"STATIC", L"Pages for each monitor: one web address per line. "
        L"Several lines take turns. Leave empty to show the clock.",
        0, 0, P, 46, IW, 20, -1, g_font);
    hint(L"Optional: a time range before the address, and seconds after it.   "
         L"Example:   09:00-17:00 https://example.com/day 30", P, 66, IW, 20);

    int y = 94;
    for (int i = 0; i < g_nmons; i++) {
        Monitor *m = &g_mons[i];
        wchar_t lab[160];
        swprintf(lab, 160, L"Monitor %d%ls   \x2013   %d \x00D7 %d   (%ls)",
                 i + 1, m->primary ? L" (main)" : L"", m->width, m->height, short_dev(m->dev));
        add(L"STATIC", lab, 0, 0, P, y, IW, 20, -1, g_bold);
        g_edits[i] = add(L"EDIT", L"", WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL |
                         ES_WANTRETURN | WS_VSCROLL, WS_EX_CLIENTEDGE,
                         P, y + 22, IW, eh, ID_EDIT0 + i, g_font);
        y += 22 + eh + 8;
    }

    /* Pages */
    y += 2;
    group(L"Pages", P, y, IW, 58);
    int gy = y + 22, x = P + 14;
    label(L"Show each page for", x, gy, 128);
    edit(ID_ROTATE, x + 128, gy, 48);
    label(L"seconds", x + 182, gy, 60);
    x += 262;
    label(L"Reload pages every", x, gy, 124);
    edit(ID_RELOAD, x + 124, gy, 48);
    label(L"minutes (0 = never)", x + 178, gy, 130);
    check(ID_MUTE, L"Mute sound", P + IW - 120, gy, 104);
    y += 66;

    /* Clock */
    group(L"Clock screen (monitors with no page)", P, y, IW, 162);
    gy = y + 22; x = P + 14;
    static const wchar_t *const tf[] = { L"Windows setting", L"12-hour", L"24-hour", NULL };
    static const wchar_t *const cols[] = { L"Pink", L"White", L"Cyan", L"Gold", L"Green", NULL };
    static const wchar_t *const sizes[] = { L"Small", L"Medium", L"Large", NULL };
    static const wchar_t *const units[] = { L"\x00B0" L"F", L"\x00B0" L"C", NULL };
    label(L"Time", x, gy, 40);          combo(ID_TIMEFMT, x + 40, gy, 130, tf);
    check(ID_SECS, L"Seconds", x + 182, gy, 80);
    check(ID_DATE, L"Date", x + 266, gy, 60);
    label(L"Colour", x + 340, gy, 48);  combo(ID_COLOR, x + 390, gy, 90, cols);
    label(L"Size", x + 496, gy, 34);    combo(ID_SIZE, x + 532, gy, 90, sizes);
    gy += 34;
    label(L"Weather for", x, gy, 80);   edit(ID_CITY, x + 80, gy, 240);
    combo(ID_UNITS, x + 328, gy, 60, units);
    hint(L"City name, e.g. Portland. Leave empty for no weather.", x + 398, gy + 4, 340, 20);
    gy += 34;
    label(L"Message", x, gy, 80);       edit(ID_MSG, x + 80, gy, IW - 108);
    gy += 34;
    label(L"Logo image", x, gy, 80);    edit(ID_LOGO, x + 80, gy, 420);
    add(L"BUTTON", L"Browse\x2026", WS_TABSTOP, 0, x + 508, gy - 1, 80, 26, ID_BROWSE, g_font);
    hint(L"Empty = SI logo", x + 598, gy + 4, 140, 20);
    y += 170;

    /* Behaviour */
    group(L"Behaviour", P, y, IW, 120);
    gy = y + 22; x = P + 14;
    static const wchar_t *const ex[] = { L"The mouse moves or a key is pressed",
                                         L"A key is pressed (ignore the mouse)",
                                         L"Ctrl+Shift+Q is pressed", NULL };
    label(L"Close when", x, gy, 80);    combo(ID_EXIT, x + 80, gy, 260, ex);
    check(ID_AUTOSTART, L"Start as full-screen signage when Windows starts",
          x + 360, gy, IW - 374);
    gy += 34;
    label(L"Shared settings", x, gy, 100);
    edit(ID_SHARED, x + 100, gy, 490);
    add(L"BUTTON", L"Export\x2026", WS_TABSTOP, 0, x + 598, gy - 1, 120, 26, ID_EXPORT, g_font);
    gy += 30;
    hint(L"Optional: path, network path or web address of a settings file made with Export. "
         L"When set, this PC uses that file instead of the settings above.", x, gy, IW - 28, 34);
    y += 128;

    /* Buttons */
    y += 6;
    int bx = P;
    add(L"BUTTON", L"Identify monitors", WS_TABSTOP, 0, bx, y, 130, 30, ID_IDENTIFY, g_font);
    bx += 138;
    if (g_nmons > 1) {
        add(L"BUTTON", L"Copy Monitor 1 to all", WS_TABSTOP, 0, bx, y, 150, 30, ID_COPYALL, g_font);
        bx += 158;
    }
    add(L"BUTTON", L"Reset pages", WS_TABSTOP, 0, bx, y, 100, 30, ID_RESET, g_font);
    bx += 108;
    add(L"BUTTON", L"View log", WS_TABSTOP, 0, bx, y, 80, 30, ID_VIEWLOG, g_font);
    add(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, W - P - 180, y, 85, 30, ID_OK, g_font);
    add(L"BUTTON", L"Cancel", WS_TABSTOP, 0, W - P - 85, y, 85, 30, ID_CANCEL, g_font);

    Config *c = malloc(sizeof(Config));
    config_load_local(c);
    config_to_form(c);
    free(c);

    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(g_set, SW_SHOW);
    SetForegroundWindow(g_set);
    if (g_nmons) SetFocus(g_edits[0]);

    MSG msg;
    while (!g_done && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && GetAncestor(msg.hwnd, GA_ROOT) == g_set) {
            HWND f = GetFocus();
            BOOL multiline = f && GetDlgCtrlID(f) >= ID_EDIT0;
            wchar_t cls[16] = L"";
            if (f) GetClassNameW(f, cls, 16);
            BOOL is_button = _wcsicmp(cls, L"Button") == 0;
            if (msg.wParam == VK_RETURN && !multiline && !is_button) {
                SendMessageW(g_set, WM_COMMAND, ID_OK, 0);
                continue;
            }
            if (msg.wParam == VK_ESCAPE) { SendMessageW(g_set, WM_COMMAND, ID_CANCEL, 0); continue; }
            /* Ctrl+A selects all in edit boxes */
            if (msg.wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000) &&
                _wcsicmp(cls, L"Edit") == 0) {
                SendMessageW(f, EM_SETSEL, 0, -1);
                continue;
            }
        }
        if (IsDialogMessageW(g_set, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (owner) { EnableWindow(owner, TRUE); SetForegroundWindow(owner); }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Chrome control (DevTools HTTP endpoints on 127.0.0.1)               */
/* ------------------------------------------------------------------ */

typedef struct { char id[64]; char url[URL_LEN]; char title[256]; } Tab;

static int cdp(int port, const wchar_t *path, const wchar_t *method, char **body)
{
    size_t n = wcslen(path) + 64;
    wchar_t *u = malloc(n * sizeof(wchar_t));
    swprintf(u, n, L"http://127.0.0.1:%d%ls", port, path);
    int st = http_request(u, method, body, 4000);
    free(u);
    return st;
}

/* List page tabs. Walks the JSON array object by object (strings aware). */
static int cdp_tabs(int port, Tab *tabs, int max)
{
    char *b = NULL;
    if (cdp(port, L"/json/list", L"GET", &b) != 200 || !b) { free(b); return -1; }
    int n = 0, depth = 0;
    BOOL in_str = FALSE;
    char *obj = NULL;
    for (char *p = b; *p && n < max; p++) {
        if (in_str) {
            if (*p == '\\' && p[1]) p++;
            else if (*p == '"') in_str = FALSE;
            continue;
        }
        if (*p == '"') in_str = TRUE;
        else if (*p == '{') { if (++depth == 1) obj = p; }
        else if (*p == '}' && depth > 0 && --depth == 0 && obj) {
            char save = p[1];
            p[1] = 0;
            char type[32] = "";
            json_str(obj, "type", type, sizeof type);
            if (strcmp(type, "page") == 0) {
                json_str(obj, "id", tabs[n].id, sizeof tabs[n].id);
                json_str(obj, "url", tabs[n].url, sizeof tabs[n].url);
                tabs[n].title[0] = 0;
                json_str(obj, "title", tabs[n].title, sizeof tabs[n].title);
                /* Ignore Chrome's own internal pages. */
                if (strncmp(tabs[n].url, "chrome-extension://", 19) != 0 &&
                    strncmp(tabs[n].url, "devtools://", 11) != 0)
                    n++;
            }
            p[1] = save;
            obj = NULL;
        }
    }
    free(b);
    return n;
}

static void cdp_tab_cmd(int port, const char *what, const char *id)
{
    wchar_t path[160];
    swprintf(path, 160, L"/json/%hs/%hs", what, id);
    char *b = NULL;
    cdp(port, path, L"GET", &b);
    free(b);
}

static BOOL sleep_unless_quit(DWORD ms, volatile LONG *stop)
{
    for (DWORD t = 0; t < ms; t += 100) {
        if (g_quit || *stop) return FALSE;
        Sleep(100);
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Chrome DevTools Protocol over WebSocket                             */
/* ------------------------------------------------------------------ */
/* The /json endpoints above open, switch and close tabs. To look inside a
 * tab (has it finished loading? is it Chrome's error page? is it frozen or
 * crashed?) we speak the DevTools Protocol to it over a WebSocket, the same
 * protocol libraries such as chrome-remote-interface use. Windows' own
 * WinHTTP does the WebSocket part, so no extra code or DLL is needed.
 * One short connection per question keeps it simple and survives Chrome
 * restarts. If the WebSocket can't be used, callers fall back to the old
 * behaviour. */

typedef struct {
    HINTERNET     s, c, ws;
    HANDLE        timer;
    volatile LONG closed;
    int           next_id;
} Cdp;

static void ws_close_handles(Cdp *k)
{
    if (InterlockedExchange(&k->closed, 1)) return;
    if (k->ws) WinHttpCloseHandle(k->ws);
    if (k->c) WinHttpCloseHandle(k->c);
    if (k->s) WinHttpCloseHandle(k->s);
}

/* Safety net: WinHTTP's WebSocket receive may not honour timeouts on every
 * Windows version, so a timer closes the connection, which ends any
 * receive still waiting. */
static VOID CALLBACK ws_watchdog(PVOID p, BOOLEAN fired)
{
    (void)fired;
    ws_close_handles((Cdp *)p);
}

static void cdp_ws_close(Cdp *k)
{
    if (k->timer) {
        DeleteTimerQueueTimer(NULL, k->timer, INVALID_HANDLE_VALUE); /* waits for callback */
        k->timer = NULL;
    }
    if (!k->closed && k->ws)
        WinHttpWebSocketClose(k->ws, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, NULL, 0);
    ws_close_handles(k);
}

/* Connect to one tab. `max_ms` bounds the whole conversation. */
static BOOL cdp_ws_open(Cdp *k, int port, const char *tab_id, DWORD max_ms)
{
    memset(k, 0, sizeof *k);
    k->next_id = 1;
    DWORD to = 5000;
    k->s = WinHttpOpen(L"SI-Screensaver/" APP_VERSION, WINHTTP_ACCESS_TYPE_NO_PROXY,
                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!k->s) { k->closed = 1; return FALSE; }
    WinHttpSetTimeouts(k->s, to, to, to, to);
    k->c = WinHttpConnect(k->s, L"127.0.0.1", (INTERNET_PORT)port, 0);
    wchar_t path[128];
    swprintf(path, 128, L"/devtools/page/%hs", tab_id);
    HINTERNET r = k->c ? WinHttpOpenRequest(k->c, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : NULL;
    BOOL ok = r && WinHttpSetOption(r, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, NULL, 0) &&
              WinHttpSetOption(r, WINHTTP_OPTION_RECEIVE_TIMEOUT, &to, sizeof to) &&
              WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(r, NULL);
    if (ok) {
        DWORD code = 0, sz = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
        ok = code == 101 && (k->ws = WinHttpWebSocketCompleteUpgrade(r, 0)) != NULL;
    }
    if (r) WinHttpCloseHandle(r);
    if (!ok) { ws_close_handles(k); return FALSE; }
    WinHttpSetOption(k->ws, WINHTTP_OPTION_RECEIVE_TIMEOUT, &to, sizeof to);
    if (!CreateTimerQueueTimer(&k->timer, NULL, ws_watchdog, k, max_ms, 0,
                               WT_EXECUTEONLYONCE))
        k->timer = NULL;
    return TRUE;
}

/* Send one command and wait for its answer (events are skipped; we enable
 * no domains, so there shouldn't be any). Returns a malloc'd JSON reply the
 * caller frees, or NULL on timeout or a broken connection. */
static char *cdp_ws_call(Cdp *k, const char *method, const char *params)
{
    if (k->closed) return NULL;
    int id = k->next_id++;
    size_t n = strlen(method) + strlen(params) + 64;
    char *msg = malloc(n);
    int len = snprintf(msg, n, "{\"id\":%d,\"method\":\"%s\",\"params\":%s}", id, method, params);
    DWORD e = WinHttpWebSocketSend(k->ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, msg, len);
    free(msg);
    if (e != NO_ERROR) return NULL;

    size_t cap = 16384, got = 0;
    char *buf = malloc(cap);
    for (;;) {
        if (cap - got < 4096) {
            if (cap >= (16u << 20)) { free(buf); return NULL; }
            cap *= 2;
            buf = realloc(buf, cap);
        }
        DWORD rd = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
        if (k->closed ||
            WinHttpWebSocketReceive(k->ws, buf + got, (DWORD)(cap - got - 1), &rd, &type) != NO_ERROR ||
            type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            free(buf);
            return NULL;
        }
        got += rd;
        if (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ||
            type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE)
            continue;
        buf[got] = 0;
        double rid;
        /* Replies start with their id; events start with "method". */
        if (strncmp(buf, "{\"id\":", 6) == 0 && json_num(buf, "id", &rid) && (int)rid == id)
            return buf;
        got = 0;
    }
}

/* Ask the page for document.readyState and its real address. Chrome's
 * error page reports chrome-error://, unlike /json/list, which keeps
 * showing the address that failed. */
typedef enum { PAGE_UNKNOWN, PAGE_LOADING, PAGE_READY, PAGE_ERROR, PAGE_HUNG } PageState;

static PageState cdp_page_state_k(Cdp *k)
{
    char *r = cdp_ws_call(k, "Runtime.evaluate",
        "{\"expression\":\"document.readyState+' '+location.href\",\"returnByValue\":true,"
        "\"timeout\":4000}");
    if (!r) return PAGE_HUNG;          /* connected, but the page didn't answer */
    /* An answer without a value: usually no document yet (still starting
     * to load); a crashed tab says so in the error. */
    PageState st = strstr(r, "rash") ? PAGE_HUNG : PAGE_LOADING;
    const char *res = strstr(r, "\"result\"");
    char val[512] = "";
    if (res && json_str(res, "value", val, sizeof val)) {
        const char *href = strchr(val, ' ');
        href = href ? href + 1 : "";
        if (strncmp(href, "chrome-error:", 13) == 0) st = PAGE_ERROR;
        /* A new tab is an empty about:blank ("complete") until the real
         * page starts arriving. */
        else if (strncmp(href, "about:blank", 11) == 0) st = PAGE_LOADING;
        else if (strncmp(val, "complete ", 9) == 0) st = PAGE_READY;
        else st = PAGE_LOADING;
    }
    free(r);
    return st;
}

static PageState cdp_page_state(int port, const char *tab_id)
{
    Cdp k;
    if (!cdp_ws_open(&k, port, tab_id, 12000)) return PAGE_UNKNOWN;
    PageState st = cdp_page_state_k(&k);
    cdp_ws_close(&k);
    return st;
}

/* Wait until a background tab has finished loading (or failed), up to
 * max_ms. Returns PAGE_UNKNOWN if the WebSocket can't be used. */
static PageState cdp_wait_loaded(int port, const char *tab_id, DWORD max_ms, volatile LONG *stop)
{
    Cdp k;
    if (!cdp_ws_open(&k, port, tab_id, max_ms + 10000)) return PAGE_UNKNOWN;
    DWORD t0 = GetTickCount();
    PageState st = PAGE_LOADING;
    int hung = 0;
    while (!g_quit && !*stop && GetTickCount() - t0 < max_ms) {
        st = cdp_page_state_k(&k);
        if (st == PAGE_READY || st == PAGE_ERROR) break;
        if (st == PAGE_HUNG && ++hung >= 2) break;
        if (st != PAGE_HUNG) hung = 0;
        Sleep(250);
    }
    cdp_ws_close(&k);
    return st;
}

/* Load `url` in a new tab behind the current one, wait until it has
 * finished loading, then switch to it and close the old tabs. No white
 * flash. If the page fails to load, the new tab is closed and the old page
 * stays. Without the WebSocket it waits a fixed 6 seconds, as before. */
enum { SHOW_OK, SHOW_NO_CONTROL, SHOW_FAILED };

static int cdp_show(int port, const wchar_t *url, volatile LONG *stop)
{
    Tab *old = malloc(sizeof(Tab) * 8);
    int nold = cdp_tabs(port, old, 8);
    if (nold < 0) { free(old); return SHOW_NO_CONTROL; }

    wchar_t *enc = malloc(URL_LEN * 4 * sizeof(wchar_t));
    wchar_t *path = malloc((URL_LEN * 4 + 16) * sizeof(wchar_t));
    url_encode(url, enc, URL_LEN * 4);
    swprintf(path, URL_LEN * 4 + 16, L"/json/new?%ls", enc);
    char *b = NULL;
    int st = cdp(port, path, L"PUT", &b);
    if (st != 200) { free(b); b = NULL; st = cdp(port, path, L"GET", &b); }
    free(enc);
    free(path);
    char newid[64] = "";
    if (st != 200 || !b || !json_str(b, "id", newid, sizeof newid)) {
        log_msg("port %d: opening %s failed (HTTP %d)", port, U(url), st);
        free(b);
        free(old);
        return SHOW_NO_CONTROL;
    }
    log_msg("port %d: loading %s", port, U(url));
    free(b);

    if (nold > 0) cdp_tab_cmd(port, "activate", old[0].id);
    DWORD t0 = GetTickCount();
    PageState ps = cdp_wait_loaded(port, newid, 30000, stop);
    if (ps == PAGE_UNKNOWN) {
        sleep_unless_quit(6000, stop);
    } else {
        DWORD took = GetTickCount() - t0;
        if (ps == PAGE_ERROR) {
            log_msg("port %d: %s failed to load", port, U(url));
            cdp_tab_cmd(port, "close", newid);
            free(old);
            return SHOW_FAILED;
        }
        if (ps == PAGE_READY)
            log_msg("port %d: loaded in %.1f s", port, took / 1000.0);
        else
            log_msg("port %d: still loading after %.0f s, showing it anyway", port, took / 1000.0);
        /* Give scripts, web fonts and images a moment to draw. */
        if (ps == PAGE_READY) sleep_unless_quit(1000, stop);
    }
    cdp_tab_cmd(port, "activate", newid);
    Sleep(300);
    for (int i = 0; i < nold; i++)
        if (strcmp(old[i].id, newid) != 0) cdp_tab_cmd(port, "close", old[i].id);
    free(old);
    return SHOW_OK;
}

static BOOL site_reachable(const wchar_t *url)
{
    if (_wcsnicmp(url, L"http", 4) != 0) return TRUE;
    int st = http_request(url, L"GET", NULL, 10000);
    return st > 0 && st < 500;
}

/* ------------------------------------------------------------------ */
/* Running                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    int     idx, port;
    BOOL    uses_chrome;
    Item   *items;
    int     nitems;
    HWND    overlay;
    HANDLE  job, thread, proc;
    DWORD   pid;
    volatile DWORD launch_tick;
    DWORD   next_launch;              /* back-off after quick exits */
    int     quick_exits;
    wchar_t profile[MAX_PATH];
    HWND    placed;
    int     fixes;
    volatile LONG ov;
    volatile LONG stop;
} Display;

static Display g_disp[MAX_MONS];
static wchar_t g_chrome[MAX_PATH];

static BOOL query_app_path(HKEY root, wchar_t *out, DWORD cch)
{
    DWORD size = cch * sizeof(wchar_t);
    if (RegGetValueW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe",
                     NULL, RRF_RT_REG_SZ, NULL, out, &size) == ERROR_SUCCESS)
        return file_exists(out);
    return FALSE;
}

static BOOL find_chrome(wchar_t *out, DWORD cch)
{
    if (query_app_path(HKEY_LOCAL_MACHINE, out, cch)) return TRUE;
    if (query_app_path(HKEY_CURRENT_USER, out, cch)) return TRUE;
    const wchar_t *candidates[] = {
        L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe",
        L"%ProgramFiles(x86)%\\Google\\Chrome\\Application\\chrome.exe",
        L"%LocalAppData%\\Google\\Chrome\\Application\\chrome.exe",
    };
    for (int i = 0; i < 3; i++)
        if (ExpandEnvironmentStringsW(candidates[i], out, cch) && file_exists(out))
            return TRUE;
    return FALSE;
}

static void set_overlay(Display *d, int state)
{
    if (InterlockedExchange(&d->ov, state) == state) return;
    PostMessageW(d->overlay, WM_APP_OVERLAY, state, 0);
}

static int first_active(const Display *d)
{
    int now = minutes_now();
    for (int k = 0; k < d->nitems; k++)
        if (item_active(&d->items[k], now)) return k;
    return -1;
}

/* Close any Chrome still running with this monitor's profile (left over from
 * an earlier run). Otherwise a new Chrome just hands its window to the old
 * one and exits, and the old one has no control port. */
typedef LONG (NTAPI *NtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } CmdLine;   /* UNICODE_STRING */

static int kill_stale_chrome(const wchar_t *profile)
{
    NtQIP query = (NtQIP)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
                                               "NtQueryInformationProcess");
    if (!query) return 0;
    wchar_t want[MAX_PATH];
    wcsncpy(want, profile, MAX_PATH - 1);
    want[MAX_PATH - 1] = 0;
    _wcslwr(want);
    size_t wl = wcslen(want);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = { .dwSize = sizeof pe };
    int killed = 0;
    const ULONG BUF = 65536;
    BYTE *buf = malloc(BUF);
    wchar_t *cmd = malloc(BUF);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"chrome.exe") != 0) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                               FALSE, pe.th32ProcessID);
        if (!h) continue;
        ULONG len = 0;
        if (query(h, 60 /* ProcessCommandLineInformation */, buf, BUF, &len) == 0) {
            CmdLine *us = (CmdLine *)buf;
            size_t n = us->Length / sizeof(wchar_t);
            if (n >= BUF / sizeof(wchar_t)) n = BUF / sizeof(wchar_t) - 1;
            memcpy(cmd, us->Buffer, n * sizeof(wchar_t));
            cmd[n] = 0;
            _wcslwr(cmd);
            /* match the whole path, so DISPLAY1 doesn't match DISPLAY10 */
            for (wchar_t *p = wcsstr(cmd, want); p; p = wcsstr(p + 1, want)) {
                wchar_t after = p[wl];
                if (after == L'"' || after == L' ' || after == 0) {
                    if (TerminateProcess(h, 0)) killed++;
                    break;
                }
            }
        }
        CloseHandle(h);
    }
    free(buf);
    free(cmd);
    CloseHandle(snap);
    if (killed) Sleep(1500);   /* let Chrome release the profile */
    return killed;
}

static BOOL launch_chrome(Display *d)
{
    Monitor *m = &g_mons[d->idx];
    if (d->job) { TerminateJobObject(d->job, 0); CloseHandle(d->job); d->job = NULL; }
    if (d->proc) { TerminateProcess(d->proc, 0); CloseHandle(d->proc); d->proc = NULL; }

    swprintf(d->profile, MAX_PATH, L"%ls\\Chrome-%ls", g_dir, short_dev(m->dev));
    CreateDirectoryW(d->profile, NULL);
    int killed = kill_stale_chrome(d->profile);
    if (killed) log_msg("monitor %d: closed %d leftover Chrome process(es)", d->idx + 1, killed);

    d->job = CreateJobObjectW(NULL, NULL);
    if (d->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(d->job, JobObjectExtendedLimitInformation, &li, sizeof li);
    }

    int k = first_active(d);
    const wchar_t *start = k >= 0 ? d->items[k].url : L"about:blank";
    int w = m->rc.right - m->rc.left, h = m->rc.bottom - m->rc.top;
    size_t n = URL_LEN + 2048;
    wchar_t *cmd = malloc(n * sizeof(wchar_t));
    swprintf(cmd, n,
        L"\"%ls\" --kiosk --user-data-dir=\"%ls\" --remote-debugging-port=%d "
        L"--remote-allow-origins=http://127.0.0.1 "
        L"--window-position=%ld,%ld --window-size=%d,%d %ls"
        L"--no-first-run --no-default-browser-check --noerrdialogs "
        L"--disable-session-crashed-bubble --hide-crash-restore-bubble "
        L"--disable-infobars --disable-translate --disable-features=Translate,TranslateUI "
        L"--overscroll-history-navigation=0 --disable-pinch "
        L"--autoplay-policy=no-user-gesture-required \"%ls\"",
        g_chrome, d->profile, d->port, m->rc.left, m->rc.top, w, h,
        g_cfg.mute ? L"--mute-audio " : L"", start);

    STARTUPINFOW si = { .cb = sizeof si };
    PROCESS_INFORMATION pi = {0};
    /* Try to leave any job we were started in, so ours can own Chrome. */
    BOOL ok = CreateProcessW(g_chrome, cmd, NULL, NULL, FALSE,
                             CREATE_SUSPENDED | CREATE_BREAKAWAY_FROM_JOB,
                             NULL, NULL, &si, &pi);
    if (!ok)
        ok = CreateProcessW(g_chrome, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED,
                            NULL, NULL, &si, &pi);
    d->launch_tick = GetTickCount();
    d->placed = NULL;
    d->fixes = 0;
    if (!ok) {
        log_msg("monitor %d: could not start Chrome (error %lu): %s", d->idx + 1,
             GetLastError(), U(cmd));
        free(cmd);
        return FALSE;
    }
    BOOL in_job = d->job && AssignProcessToJobObject(d->job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    d->proc = pi.hProcess;
    d->pid = pi.dwProcessId;
    log_msg("monitor %d: started Chrome pid %lu on port %d (job %s), first page %s",
         d->idx + 1, d->pid, d->port, in_job ? "ok" : "not available", U(start));
    free(cmd);
    return TRUE;
}

static BOOL chrome_alive(Display *d)
{
    return d->proc && WaitForSingleObject(d->proc, 0) == WAIT_TIMEOUT;
}

/* Close everything this monitor's Chrome started. */
static void stop_chrome(Display *d)
{
    if (d->job) { TerminateJobObject(d->job, 0); CloseHandle(d->job); d->job = NULL; }
    if (d->proc) { TerminateProcess(d->proc, 0); CloseHandle(d->proc); d->proc = NULL; }
    if (d->profile[0]) kill_stale_chrome(d->profile);
}

/* "https://www.example.com:8080/x" -> "www.example.com" */
static void url_host(const char *url, char *out, size_t n)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t o = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && o + 1 < n) out[o++] = *p++;
    out[o] = 0;
}

/* Did this tab fail to load? `state` is what the page itself reported over
 * the WebSocket; that is definite. Without it, fall back to a guess: Chrome's
 * error page keeps the page's address but its title becomes the bare host
 * name. A page that really has no title at the site root looks the same, so
 * confirm the site is unreachable. */
static BOOL tab_failed(const Tab *t, PageState state, const wchar_t *item_url,
                       DWORD *last_check, BOOL *last_result)
{
    if (strncmp(t->url, "chrome-error://", 15) == 0) return TRUE;
    if (state == PAGE_ERROR) return TRUE;
    if (state == PAGE_READY || state == PAGE_LOADING) return FALSE;
    char host[256];
    url_host(t->url, host, sizeof host);
    if (!host[0] || _stricmp(host, t->title) != 0) return FALSE;
    DWORD now = GetTickCount();
    if (*last_check && now - *last_check < 30000) return *last_result;
    *last_check = now;
    *last_result = !site_reachable(item_url);
    return *last_result;
}

/* One thread per Chrome monitor: rotation, schedules, reloads, recovery. */
/* The page after `k` in the list of pages scheduled now, going round. */
static int next_active(const int *active, int na, int k)
{
    for (int a = 0; a < na; a++)
        if (active[a] > k) return active[a];
    return active[0];
}

static DWORD WINAPI display_thread(LPVOID p)
{
    Display *d = p;
    int cur = -1, last_nt = -99;
    int tried = -1;        /* last page that failed to load: go on after it */
    BOOL adopt = TRUE;     /* the page Chrome started with is active[0] */
    DWORD shown_at = 0, loaded_at = 0, last_retry = 0, seen_launch = d->launch_tick;
    DWORD fail_check = 0, health_at = 0, hold_until = 0;
    BOOL fail_result = FALSE, offline = FALSE, load_failed = FALSE;
    PageState health = PAGE_UNKNOWN;
    char health_id[64] = "";
    int hung = 0;
    BOOL ws_noted = FALSE;

    while (!g_quit && !d->stop) {
        if (!sleep_unless_quit(1000, &d->stop)) break;
        DWORD now = GetTickCount();
        int nowmin = minutes_now();

        if (d->launch_tick != seen_launch) {      /* Chrome was restarted */
            seen_launch = d->launch_tick;
            cur = tried = -1;
            adopt = TRUE;
            offline = FALSE;
            load_failed = FALSE;
            fail_check = 0;
            health_id[0] = 0;
            hung = 0;
        }

        int active[MAX_ITEMS], na = 0;
        for (int k = 0; k < d->nitems; k++)
            if (item_active(&d->items[k], nowmin)) active[na++] = k;
        if (na == 0) {                            /* nothing scheduled now */
            set_overlay(d, OV_CLOCK);
            cur = tried = -1;
            adopt = FALSE;                        /* what's behind is an old page */
            continue;
        }

        Tab tabs[8];
        int nt = cdp_tabs(d->port, tabs, 8);
        if (nt != last_nt) {
            if (nt < 0) log_msg("monitor %d: Chrome control port %d not answering", d->idx + 1, d->port);
            else log_msg("monitor %d: %d tab(s); showing %s \"%s\"", d->idx + 1, nt,
                      nt ? tabs[0].url : "-", nt ? tabs[0].title : "");
            last_nt = nt;
        }
        if (nt < 0) {
            /* Can't control Chrome (starting up, or blocked by policy):
             * after 10 s just let it show its first page. */
            if (now - d->launch_tick > 10000) set_overlay(d, OV_HIDE);
            continue;
        }

        BOOL cur_active = FALSE;
        for (int a = 0; a < na; a++)
            if (active[a] == cur) cur_active = TRUE;
        int want = cur_active ? cur : tried >= 0 ? next_active(active, na, tried) : active[0];

        Tab *t = nt > 0 ? &tabs[0] : NULL;
        BOOL blank = !t || !t->url[0] || strcmp(t->url, "about:blank") == 0;

        /* Ask the page how it is doing every 10 seconds (every second while
         * it's still loading), and straight away when a different tab is
         * showing. */
        if (t && !blank && (strcmp(health_id, t->id) != 0 ||
                            now - health_at >= (health == PAGE_LOADING ? 1000u : 10000u))) {
            if (strcmp(health_id, t->id) != 0) hung = 0;
            health = cdp_page_state(d->port, t->id);
            health_at = GetTickCount();
            snprintf(health_id, sizeof health_id, "%s", t->id);
            hung = health == PAGE_HUNG ? hung + 1 : 0;
            if (health == PAGE_UNKNOWN && !ws_noted) {
                ws_noted = TRUE;
                log_msg("monitor %d: can't look inside pages (DevTools WebSocket not "
                        "answering); using basic control", d->idx + 1);
            }
        }
        PageState state = (t && strcmp(health_id, t->id) == 0) ? health : PAGE_UNKNOWN;

        /* Frozen or crashed page ("Aw, Snap!"): load it again in a fresh tab
         * once it has failed to answer twice in a row (about 20 seconds). */
        if (t && !blank && hung >= 2) {
            log_msg("monitor %d: page not responding, reloading: %s", d->idx + 1, t->url);
            hung = 0;
            health_id[0] = 0;
            if (cdp_show(d->port, d->items[want].url, &d->stop) == SHOW_OK) {
                loaded_at = GetTickCount();
                /* Keep its turn going, so a page that always freezes still
                 * makes way for the next one. */
                if (cur < 0) { cur = want; shown_at = loaded_at; }
            }
            continue;
        }

        /* Page failed (no internet, site down): clock with "Reconnecting..."
         * and try again every 15 seconds, going through the other pages too
         * so one dead page doesn't hold them up. */
        if (t && !blank && tab_failed(t, state, d->items[want].url, &fail_check, &fail_result)) {
            if (!offline) {
                offline = TRUE;
                last_retry = na > 1 ? now - 15000 : now;
                log_msg("monitor %d: page failed to load: %s", d->idx + 1, t->url);
            }
            set_overlay(d, OV_RECONNECT);
            if (now - last_retry >= 15000) {
                last_retry = now;
                fail_check = 0;
                int k = next_active(active, na, tried >= 0 ? tried : cur_active ? cur : active[0]);
                int r = cdp_show(d->port, d->items[k].url, &d->stop);
                if (r == SHOW_OK) { cur = k; tried = -1; }
                else if (r == SHOW_FAILED) tried = k;
            }
            continue;
        }
        if (offline) {
            offline = FALSE;
            log_msg("monitor %d: page is back", d->idx + 1);
            shown_at = loaded_at = now;
        }

        /* Chrome is already showing a page (its start page): adopt it. */
        if (cur < 0 && !blank && adopt) {
            cur = want = active[0];
            cur_active = TRUE;
            shown_at = loaded_at = now;
        }

        BOOL load = FALSE;
        if (blank || !cur_active) {
            load = TRUE;
        } else if (na > 1) {
            int secs = d->items[cur].secs ? d->items[cur].secs : g_cfg.rotate_secs;
            if (now - shown_at >= (DWORD)secs * 1000) {
                want = next_active(active, na, tried >= 0 ? tried : cur);
                if (want == cur) want = next_active(active, na, cur);
                load = TRUE;
            }
        }
        if (!load && g_cfg.reload_mins > 0 &&
            now - loaded_at >= (DWORD)g_cfg.reload_mins * 60000)
            load = TRUE;

        if (!load) load_failed = FALSE;

        /* A page that failed to load with nothing usable behind it waits
         * 15 seconds before the next try, showing "Reconnecting...". */
        if (load && load_failed && (LONG)(now - hold_until) < 0) {
            set_overlay(d, OV_RECONNECT);
            continue;
        }

        if (load) {
            int r = cdp_show(d->port, d->items[want].url, &d->stop);
            if (r == SHOW_OK) {
                cur = want;
                tried = -1;
                shown_at = loaded_at = GetTickCount();
                blank = FALSE;
                if (load_failed) log_msg("monitor %d: page is back", d->idx + 1);
                load_failed = FALSE;
            } else if (r == SHOW_FAILED) {
                if (blank || !cur_active) {
                    /* Nothing good to fall back on. */
                    if (!load_failed)
                        log_msg("monitor %d: page failed to load: %s", d->idx + 1,
                                U(d->items[want].url));
                    load_failed = TRUE;
                    tried = want;
                    /* Try the other pages first, then wait. */
                    hold_until = GetTickCount();
                    if (next_active(active, na, want) == active[0]) hold_until += 15000;
                    set_overlay(d, OV_RECONNECT);
                    continue;
                }
                /* The current page is fine: keep it. A failed reload waits
                 * for the next one. A failed next page is skipped: go
                 * straight on to the one after it, unless that brings us
                 * back to the current page, which then gets another turn. */
                if (want == cur) {
                    loaded_at = GetTickCount();
                } else {
                    tried = want;
                    if (next_active(active, na, want) == cur) shown_at = GetTickCount();
                }
            }
        }
        set_overlay(d, blank ? OV_CLOCK : OV_HIDE);
    }
    return 0;
}

typedef struct { DWORD pid; HWND found; } FindWin;

static BOOL CALLBACK find_win_cb(HWND h, LPARAM lp)
{
    FindWin *f = (FindWin *)lp;
    DWORD pid;
    GetWindowThreadProcessId(h, &pid);
    if (pid != f->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    if (wcsncmp(cls, L"Chrome_WidgetWin_", 17) != 0) return TRUE;
    RECT r;
    GetWindowRect(h, &r);
    if (r.right - r.left < 200 || r.bottom - r.top < 200) return TRUE;
    f->found = h;
    return FALSE;
}

static BOOL any_key_down(BOOL include_mouse)
{
    for (int vk = 1; vk < 255; vk++) {
        if (!include_mouse && (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
                               vk == VK_XBUTTON1 || vk == VK_XBUTTON2))
            continue;
        if (GetAsyncKeyState(vk) & 0x8000) return TRUE;
    }
    return FALSE;
}

static BOOL hotkey_down(void)
{
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) &&
           (GetAsyncKeyState('Q') & 0x8000);
}

static void pump_messages(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static void wait_a_moment(void)
{
    MsgWaitForMultipleObjects(0, NULL, FALSE, 15, QS_ALLINPUT);
}

static int run_screensaver(BOOL signage, const wchar_t *args)
{
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\SIScreensaver");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    log_start(signage ? "signage" : "screensaver");

    typedef BOOL (WINAPI *SetCtx)(HANDLE);
    SetCtx set_ctx = (SetCtx)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                   "SetProcessDpiAwarenessContext");
    if (!set_ctx || !set_ctx((HANDLE)-4 /* PER_MONITOR_AWARE_V2 */))
        SetProcessDPIAware();

    enum_monitors();
    config_load_effective(&g_cfg);
    load_logo();
    int exit_mode = signage ? EXIT_HOTKEY : g_cfg.exit_mode;
    if (signage)
        SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);

    BOOL have_chrome = find_chrome(g_chrome, MAX_PATH);
    log_msg("Chrome: %s", have_chrome ? U(g_chrome) : "NOT FOUND - showing the clock everywhere");
    log_msg("settings: %s%s, close on %d, rotate %ds, reload %dmin", U(g_ini),
         g_cfg.shared[0] ? " (shared file in use)" : "", exit_mode, g_cfg.rotate_secs,
         g_cfg.reload_mins);
    register_clock_class();
    timeBeginPeriod(1);

    if (g_nmons)
        SetCursorPos(g_mons[0].rc.right - 1, g_mons[0].rc.bottom - 1);
    AllowSetForegroundWindow(ASFW_ANY);

    /* A clock window on every monitor. It stays up where there's no page,
     * and covers Chrome while it starts or when a page fails. */
    for (int i = 0; i < g_nmons; i++) {
        Display *d = &g_disp[i];
        Monitor *m = &g_mons[i];
        d->idx = i;
        d->port = PORT_BASE + i;
        d->items = calloc(MAX_ITEMS, sizeof(Item));
        d->nitems = parse_playlist(g_cfg.playlist[i], d->items, MAX_ITEMS);
        d->uses_chrome = have_chrome && d->nitems > 0;
        log_msg("monitor %d (%s, %ldx%ld at %ld,%ld): %d page(s)%s", i + 1, U(short_dev(m->dev)),
             m->rc.right - m->rc.left, m->rc.bottom - m->rc.top, m->rc.left, m->rc.top,
             d->nitems, d->nitems ? "" : " - clock");
        for (int k = 0; k < d->nitems; k++)
            log_msg("    page %d: %s", k + 1, U(d->items[k].url));
        d->ov = OV_CLOCK;
        d->overlay = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"SIClock", L"",
                                     WS_POPUP | WS_VISIBLE, m->rc.left, m->rc.top,
                                     m->rc.right - m->rc.left, m->rc.bottom - m->rc.top,
                                     NULL, NULL, g_inst, (LPVOID)1);
    }
    for (int i = 0; i < g_nmons; i++) {
        Display *d = &g_disp[i];
        if (!d->uses_chrome) continue;
        if (!launch_chrome(d)) { d->uses_chrome = FALSE; continue; }
        d->thread = CreateThread(NULL, 0, display_thread, d, 0, NULL);
    }
    HANDLE bg = CreateThread(NULL, 0, background_thread, NULL, 0, NULL);

    DWORD start_tick = GetTickCount();
    while (GetTickCount() - start_tick < 1500) { pump_messages(); wait_a_moment(); }
    while (any_key_down(TRUE)) { pump_messages(); wait_a_moment(); }
    POINT start;
    GetCursorPos(&start);
    DWORD last_check = 0;

    for (;;) {
        pump_messages();
        wait_a_moment();
        DWORD now = GetTickCount();

        if (now - last_check >= 100) {
            last_check = now;
            for (int i = 0; i < g_nmons; i++) {
                Display *d = &g_disp[i];
                if (!d->uses_chrome) continue;

                /* Chrome crashed or was closed: start it again, waiting
                 * longer each time if it keeps exiting right away. */
                if (!chrome_alive(d)) {
                    if (!d->next_launch) {
                        DWORD lived = now - d->launch_tick;
                        DWORD code = 0;
                        if (d->proc) GetExitCodeProcess(d->proc, &code);
                        d->quick_exits = lived < 15000 ? d->quick_exits + 1 : 0;
                        DWORD wait = d->quick_exits ? 5000u << (d->quick_exits > 4 ? 4 : d->quick_exits - 1) : 2000;
                        if (wait > 60000) wait = 60000;
                        log_msg("monitor %d: Chrome exited (code %lu) after %lu ms; restarting in %lu ms",
                             i + 1, code, lived, wait);
                        d->next_launch = now + wait;
                        InterlockedExchange(&d->ov, OV_CLOCK);
                        PostMessageW(d->overlay, WM_APP_OVERLAY, OV_CLOCK, 0);
                    } else if ((LONG)(now - d->next_launch) >= 0) {
                        d->next_launch = 0;
                        launch_chrome(d);
                    }
                    continue;
                }
                /* For 20 s after a launch, keep the window on its monitor
                 * and in front (but under the clock while that's showing). */
                if (now - d->launch_tick < 20000) {
                    FindWin f = { d->pid, NULL };
                    EnumWindows(find_win_cb, (LPARAM)&f);
                    if (!f.found) continue;
                    Monitor *m = &g_mons[i];
                    RECT r;
                    GetWindowRect(f.found, &r);
                    BOOL right = EqualRect(&r, &m->rc);
                    if ((!right && d->fixes < 3) || d->placed != f.found) {
                        d->fixes++;
                        SetWindowPos(f.found, HWND_TOPMOST, m->rc.left, m->rc.top,
                                     m->rc.right - m->rc.left, m->rc.bottom - m->rc.top,
                                     SWP_SHOWWINDOW | SWP_NOACTIVATE);
                        if (IsWindowVisible(d->overlay))
                            SetWindowPos(d->overlay, HWND_TOPMOST, 0, 0, 0, 0,
                                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                    d->placed = f.found;
                }
            }
        }

        if (g_restart) break;
        if (hotkey_down()) break;
        if (exit_mode == EXIT_HOTKEY) continue;
        if (any_key_down(exit_mode == EXIT_ANY)) break;
        if (exit_mode == EXIT_ANY) {
            POINT p;
            if (GetCursorPos(&p) &&
                (abs(p.x - start.x) > MOVE_THRESHOLD || abs(p.y - start.y) > MOVE_THRESHOLD))
                break;
        }
    }

    InterlockedExchange(&g_quit, 1);
    for (int i = 0; i < g_nmons; i++) {
        Display *d = &g_disp[i];
        d->stop = 1;
        stop_chrome(d);
    }
    for (int i = 0; i < g_nmons; i++) {
        if (g_disp[i].thread) WaitForSingleObject(g_disp[i].thread, 3000);
        if (g_disp[i].overlay) DestroyWindow(g_disp[i].overlay);
    }
    if (bg) WaitForSingleObject(bg, 3000);
    timeEndPeriod(1);
    SetThreadExecutionState(ES_CONTINUOUS);
    log_msg("stopped%s", g_restart ? " (shared settings changed, restarting)" : "");
    if (mutex) CloseHandle(mutex);

    /* Shared settings changed: start again with the new ones. */
    if (g_restart) {
        wchar_t self[MAX_PATH], cmd[MAX_PATH + 64];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        swprintf(cmd, MAX_PATH + 64, L"\"%ls\" %ls", self, args);
        STARTUPINFOW si = { .cb = sizeof si };
        PROCESS_INFORMATION pi;
        if (CreateProcessW(self, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show)
{
    (void)prev; (void)show;
    g_inst = inst;
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_loglock);
    init_paths();

    wchar_t *a = args;
    while (*a == L' ' || *a == L'\t' || *a == L'"') a++;
    if (*a == L'/' || *a == L'-') a++;
    if (_wcsnicmp(a, L"signage", 7) == 0) return run_screensaver(TRUE, L"/signage");

    wchar_t opt = towlower(*a);
    if (opt) a++;
    while (*a == L':' || *a == L' ') a++;
    HWND hwnd_arg = (HWND)(INT_PTR)_wcstoui64(a, NULL, 10);

    switch (opt) {
    case L'p':
        enum_monitors();
        config_load_local(&g_cfg);
        load_logo();
        return show_preview(hwnd_arg);
    case L'c':
        return show_settings(IsWindow(hwnd_arg) ? hwnd_arg : NULL);
    case L's':
        return run_screensaver(FALSE, L"/s");
    case 0:
        return show_settings(NULL);
    default:
        return 0;
    }
}
