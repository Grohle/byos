/* ByOS.exe - the Windows program of ByOS for Windows.
 *
 * One program, three ways to have it:
 *  - ByOS-Setup.exe (the same file under another name, or ByOS.exe --install) installs ByOS for
 *    this Windows user into %LOCALAPPDATA%\Programs\ByOS: a Start menu shortcut, an entry in
 *    Settings > Apps with its uninstaller, and on request Windows Firewall's permission for Wi-Fi
 *    (setup.c). The installed ByOS.exe is this launcher alone: its files are next to it.
 *  - ByOS.exe (the release file, also what the app downloads to update itself) carries everything
 *    as a zip appended to itself, followed by a 16-byte trailer ("BYOSPAK1" + the zip's offset,
 *    little endian): the web app (app/), byos-cli.jar, Node.js (runtime/node), a trimmed Java
 *    runtime (runtime/java) and adb (platform-tools/). tools/package_desktop.py builds it.
 *    - When ByOS is installed, it updates the installation in place (a newer version, or any
 *      version the app downloaded into updates\) and starts the installed program; otherwise
 *      the installed program starts. An older ByOS.exe never undoes an installed update.
 *    - Otherwise it runs portable: the first start of a version unpacks the zip into
 *      %LOCALAPPDATA%\ByOS Desktop\<version> with Windows' own tar.exe; other versions' folders
 *      are removed afterwards.
 *
 * Running ByOS:
 *  1. One copy at a time (a mutex). A second start brings the open window to the front.
 *  2. The local server (node app\server.mjs) runs without a console window, in a job object: it
 *     and everything it starts (byos-cli, java, adb) end with the launcher. It writes how it
 *     starts and ends into %LOCALAPPDATA%\ByOS Desktop\server.log (appended), and so does this
 *     launcher: when and why it stops or restarts the server.
 *  3. The app opens in its own Microsoft Edge window (app mode, its own profile). The window is
 *     followed by its profile, not by the process the launcher started: Edge may hand the window
 *     to another of its processes (a second start with the same profile does so at once, and
 *     the first msedge.exe then exits), so "the process I started ended" is not "the window
 *     closed". In 0.10.0 it was, and the server was stopped under an open window, which then
 *     showed "Failed to fetch" for good (19-12, ByOS 0.10.0).
 *  4. A server that stops while the window is open is started again on the same address and
 *     session (port and token), so the page reconnects by itself (at most 5 times in 2 minutes).
 *  5. Updates of the app itself (desktop/lib/app-update.mjs, docs/APP_UPDATES.md): the server is
 *     told this version and %LOCALAPPDATA%\ByOS Desktop (--app-version, --app-home). It downloads a
 *     newer ByOS.exe only after checking its signed description, size and SHA-256, keeps it as
 *     updates\ByOS-<version>.exe and names it in updates\latest.txt. On "Restart to Update" the
 *     server writes updates\restart and ends; the launcher closes the window and starts the new
 *     program. Any older copy of the exe started later hands over to the newest one named there,
 *     and so does a newer copy when the user picked an older version (forward_to_chosen).
 *
 * Other modes: --uninstall (Settings > Apps), --firewall add|remove (the elevated helper: one fixed
 * rule, setup.c). Build: tools/wsl/zbuild_desktop_exe.sh (zig cc, x86_64-windows-gnu, GUI).
 */
#include "byos_win.h"
#include <shellapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdarg.h>

HINSTANCE g_inst;
wchar_t g_self[MAX_PATH];
wchar_t g_base[MAX_PATH];
int g_quiet;

static HWND splash;
static const wchar_t *splash_text = L"Opening ByOS\x2026";
static wchar_t g_log[MAX_PATH];

/* ---- the log: server.log, one line per event, appended (shared with the server) ---------------- */

void log_line(const wchar_t *fmt, ...)
{
    if (!g_log[0]) return;
    wchar_t msg[1024]; va_list ap; va_start(ap, fmt); _vsnwprintf(msg, 1023, fmt, ap); va_end(ap); msg[1023] = 0;
    SYSTEMTIME t; GetSystemTime(&t);
    wchar_t line[1200];
    swprintf(line, 1200, L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ [launcher %lu] %ls\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond, t.wMilliseconds, GetCurrentProcessId(), msg);
    char u[3600]; int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, u, sizeof u, 0, 0);
    if (n <= 1) return;
    HANDLE f = CreateFileW(g_log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w; WriteFile(f, u, (DWORD)(n - 1), &w, 0); CloseHandle(f);
}

/* keeps one older log: server.log is appended to, and moved to server.old.log past 2 MB */
static void log_rotate(void)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(g_log, GetFileExInfoStandard, &a) || (a.nFileSizeHigh == 0 && a.nFileSizeLow < 2u * 1024 * 1024)) return;
    wchar_t old[MAX_PATH]; swprintf(old, MAX_PATH, L"%ls\\server.old.log", g_base);
    MoveFileExW(g_log, old, MOVEFILE_REPLACE_EXISTING);
}

void message(const wchar_t *msg, UINT icon)
{
#ifdef BYOS_TEST_HOOKS
    if (GetEnvironmentVariableW(L"BYOS_TEST_QUIET", 0, 0)) g_quiet = 1;
#endif
    log_line(L"message: %ls", msg);
    if (!g_quiet) MessageBoxW(0, msg, TITLE, MB_OK | icon);
}

void fail(const wchar_t *msg)
{
    splash_close();
    message(msg, MB_ICONERROR);
    ExitProcess(1);
}

/* keeps the splash responsive while waiting for a process (or for ms milliseconds) */
DWORD pump_wait(HANDLE h, DWORD ms)
{
    DWORD t0 = GetTickCount();
    for (;;) {
        DWORD left = ms == INFINITE ? INFINITE : (GetTickCount() - t0 >= ms ? 0 : ms - (GetTickCount() - t0));
        DWORD r = MsgWaitForMultipleObjects(h ? 1 : 0, h ? &h : 0, FALSE, left, QS_ALLINPUT);
        if (h && r == WAIT_OBJECT_0) return r;
        if (r == WAIT_TIMEOUT || r == WAIT_FAILED) return r;
        MSG m;
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
}

static LRESULT CALLBACK splash_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(w, &ps);
        RECT r; GetClientRect(w, &r);
        HBRUSH bg = CreateSolidBrush(RGB(28, 28, 30)); FillRect(dc, &r, bg); DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        HFONT f = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HFONT old = SelectObject(dc, f);
        DrawTextW(dc, splash_text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old); DeleteObject(f);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

/* the small "Opening ByOS…" window, or a new text in it */
void splash_set(const wchar_t *text)
{
    if (text) splash_text = text;
    if (g_quiet) return;
    if (splash) { InvalidateRect(splash, 0, TRUE); pump_wait(0, 10); return; }
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = splash_proc; wc.hInstance = g_inst; wc.lpszClassName = L"ByOSSplash";
    wc.hCursor = LoadCursor(0, IDC_WAIT); wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    int w = 360, h = 110, sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    splash = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ByOSSplash", TITLE, WS_POPUP | WS_BORDER,
                             (sx - w) / 2, (sy - h) / 2, w, h, 0, 0, g_inst, 0);
    ShowWindow(splash, SW_SHOW); UpdateWindow(splash);
    pump_wait(0, 10);
}

void splash_close(void)
{
    if (splash) { DestroyWindow(splash); splash = 0; }
}

int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
int is_dir(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }

void dir_of(const wchar_t *file, wchar_t *out)
{
    wcsncpy(out, file, MAX_PATH - 1); out[MAX_PATH - 1] = 0;
    wchar_t *s = wcsrchr(out, L'\\');
    if (s) *s = 0;
}

/* the same folder, whatever the case or a trailing backslash */
int same_dir(const wchar_t *a, const wchar_t *b)
{
    wchar_t x[MAX_PATH], y[MAX_PATH];
    if (!GetFullPathNameW(a, MAX_PATH, x, 0) || !GetFullPathNameW(b, MAX_PATH, y, 0)) return 0;
    size_t n = wcslen(x), m = wcslen(y);
    while (n > 3 && x[n - 1] == L'\\') x[--n] = 0;
    while (m > 3 && y[m - 1] == L'\\') y[--m] = 0;
    return !_wcsicmp(x, y);
}

/* runs a command line hidden and waits; returns its exit code (or -1) */
int run_hidden(wchar_t *cmdline, const wchar_t *cwd)
{
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(0, cmdline, 0, 0, FALSE, CREATE_NO_WINDOW, 0, cwd, &si, &pi)) return -1;
    pump_wait(pi.hProcess, INFINITE);
    DWORD rc = 1; GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)rc;
}

void remove_tree(const wchar_t *dir)
{
    if (!exists(dir)) return;
    wchar_t sys[MAX_PATH], cmd[3 * MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, 3 * MAX_PATH, L"\"%ls\\cmd.exe\" /c rmdir /s /q \"%ls\"", sys, dir);
    run_hidden(cmd, 0);
}

/* where the zip appended to this exe starts (0: none, this is the installed launcher alone) */
uint64_t payload_offset(const wchar_t *self)
{
    HANDLE in = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
    if (in == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size; GetFileSizeEx(in, &size);
    unsigned char tr[16]; DWORD got = 0;
    LARGE_INTEGER pos; pos.QuadPart = size.QuadPart - 16;
    uint64_t off = 0;
    if (size.QuadPart >= 32 && SetFilePointerEx(in, pos, 0, FILE_BEGIN) && ReadFile(in, tr, 16, &got, 0) && got == 16 && !memcmp(tr, "BYOSPAK1", 8)) {
        for (int i = 7; i >= 0; i--) off = off << 8 | tr[8 + i];
        if (off >= (uint64_t)size.QuadPart - 16) off = 0;
    }
    CloseHandle(in);
    return off;
}

/* copies the zip appended to this exe into zip_path */
int extract_payload(const wchar_t *self, const wchar_t *zip_path)
{
    uint64_t off = payload_offset(self);
    if (!off) return 0;
    HANDLE in = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
    if (in == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size; GetFileSizeEx(in, &size);
    uint64_t len = (uint64_t)size.QuadPart - 16 - off;
    LARGE_INTEGER pos; pos.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(in, pos, 0, FILE_BEGIN)) { CloseHandle(in); return 0; }
    HANDLE out = CreateFileW(zip_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return 0; }
    static unsigned char buf[1 << 20];
    int ok = 1; DWORD got;
    while (len && ok) {
        DWORD want = len > sizeof buf ? (DWORD)sizeof buf : (DWORD)len, w = 0;
        if (!ReadFile(in, buf, want, &got, 0) || !got) { ok = 0; break; }
        if (!WriteFile(out, buf, got, &w, 0) || w != got) ok = 0;
        len -= got;
        pump_wait(0, 0);
    }
    CloseHandle(in); CloseHandle(out);
    return ok;
}

/* the appended zip, unpacked into dest (an existing, empty folder) with Windows' own tar.exe */
int unzip_payload(const wchar_t *self, const wchar_t *zip, const wchar_t *dest)
{
    wchar_t sys[MAX_PATH], cmd[4 * MAX_PATH];
    if (!extract_payload(self, zip)) { DeleteFileW(zip); return -1; }
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, 4 * MAX_PATH, L"\"%ls\\tar.exe\" -xf \"%ls\" -C \"%ls\"", sys, zip, dest);
    int rc = run_hidden(cmd, dest);
    DeleteFileW(zip);
    return rc == 0 ? 0 : -2;
}

/* portable: unpacks this version once; other versions' folders are removed */
static void ensure_unpacked(const wchar_t *self, const wchar_t *base, const wchar_t *appdir)
{
    wchar_t mark[MAX_PATH], tmp[MAX_PATH], zip[MAX_PATH];
    swprintf(mark, MAX_PATH, L"%ls\\installed.ok", appdir);
    if (exists(mark)) return;
    splash_set(L"Preparing ByOS (first start)\x2026");
    swprintf(tmp, MAX_PATH, L"%ls.unpacking", appdir);
    swprintf(zip, MAX_PATH, L"%ls\\payload.zip", base);
    remove_tree(tmp); remove_tree(appdir);
    if (!CreateDirectoryW(tmp, 0)) fail(L"Could not create the ByOS folder in your user profile.");
    int rc = unzip_payload(self, zip, tmp);
    if (rc == -1) fail(L"This copy of ByOS.exe is damaged. Please download it again.");
    if (rc != 0) fail(L"Could not unpack ByOS (Windows 10 version 1803 or newer is needed).");
    if (!MoveFileExW(tmp, appdir, 0)) fail(L"Could not finish unpacking ByOS.");
    HANDLE m = CreateFileW(mark, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (m != INVALID_HANDLE_VALUE) CloseHandle(m);
    log_line(L"unpacked ByOS %ls into %ls", BYOS_VERSION, appdir);
    /* older versions */
    wchar_t pat[MAX_PATH]; swprintf(pat, MAX_PATH, L"%ls\\*", base);
    WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            if (fd.cFileName[0] < L'0' || fd.cFileName[0] > L'9' || !wcscmp(fd.cFileName, BYOS_VERSION)) continue;
            wchar_t old[MAX_PATH]; swprintf(old, MAX_PATH, L"%ls\\%ls", base, fd.cFileName);
            remove_tree(old);
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
}

static int is_digit(wchar_t c) { return c >= L'0' && c <= L'9'; }

/* "1.2.3-beta.4": up to 4 numbers, and the beta number (-1: not a beta; "-beta" alone is beta.0) */
static void version_parse(const wchar_t *s, unsigned long n[4], long *beta)
{
    n[0] = n[1] = n[2] = n[3] = 0; *beta = -1;
    for (int i = 0; i < 4 && is_digit(*s); i++) {
        for (int d = 0; is_digit(*s); s++) if (d++ < 9) n[i] = n[i] * 10 + (unsigned long)(*s - L'0');
        if (*s == L'.' && is_digit(s[1])) s++; else break;
    }
    if (!wcsncmp(s, L"-beta", 5)) {
        *beta = 0; s += 5;
        if (*s == L'.') for (s++; is_digit(*s) && *beta < 100000; s++) *beta = *beta * 10 + (*s - L'0');
    }
}

/* "1.10.2" > "1.9.0"; "1.2.0-beta" < "1.2.0-beta.2" < "1.2.0" < "1.2.1-beta" (as app-update.mjs) */
int version_cmp(const wchar_t *a, const wchar_t *b)
{
    unsigned long x[4], y[4]; long bx, by;
    version_parse(a, x, &bx); version_parse(b, y, &by);
    for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
    if (bx == by) return 0;
    if (bx < 0) return 1;          /* a release is newer than its betas */
    if (by < 0) return -1;
    return bx > by ? 1 : -1;
}

/* "ByOS-1.2.3.exe", "ByOS-1.2.3-beta.exe", "ByOS-1.2.3-beta.2.exe": the version part, or 0 when
 * the name is anything else */
static const wchar_t *update_version(const wchar_t *name, wchar_t *ver, size_t cap)
{
    size_t n = wcslen(name);
    if (n < 14 || n > 48 || wcsncmp(name, L"ByOS-", 5) || _wcsicmp(name + n - 4, L".exe")) return 0;
    size_t vl = n - 9, dots = 0, nl = vl;
    if (vl + 1 > cap) return 0;
    const wchar_t *v = name + 5, *beta = 0;
    for (size_t i = 0; i + 5 <= vl; i++) if (!wcsncmp(v + i, L"-beta", 5)) { beta = v + i; nl = i; break; }
    if (beta) {   /* "-beta" or "-beta.N" (N: 1 to 4 digits) and nothing else */
        size_t rest = vl - nl - 5;
        if (rest == 1 || rest > 5 || (rest && beta[5] != L'.')) return 0;
        for (size_t i = 1; i < rest; i++) if (!is_digit(beta[5 + i])) return 0;
    }
    for (size_t i = 0; i < nl; i++) {
        wchar_t c = v[i];
        if (c == L'.') { if (!i || v[i - 1] == L'.') return 0; dots++; }
        else if (!is_digit(c)) return 0;
    }
    if (!nl || dots < 1 || dots > 3 || v[nl - 1] == L'.') return 0;
    wcsncpy(ver, v, vl); ver[vl] = 0;
    return ver;
}

/* updates\latest.txt: its first line (an exe name) and the "chosen X" version of its second line */
static int read_latest(const wchar_t *base, wchar_t *name, wchar_t *chosen)
{
    wchar_t latest[MAX_PATH], ver[64];
    swprintf(latest, MAX_PATH, L"%ls\\updates\\latest.txt", base);
    name[0] = chosen[0] = 0;
    FILE *f = _wfopen(latest, L"rb");
    if (!f) return 0;
    char line[160] = ""; size_t n = fread(line, 1, sizeof line - 1, f); fclose(f); line[n] = 0;
    char *e = strpbrk(line, "\r\n"), *second = 0;
    if (e) { *e++ = 0; while (*e == '\r' || *e == '\n') e++; second = e; }
    if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, name, 64)) { name[0] = 0; return 0; }
    if (second && !strncmp(second, "chosen ", 7)) {
        char *c = second + 7, *ce = strpbrk(c, "\r\n"); if (ce) *ce = 0;
        wchar_t probe[64];
        if (!MultiByteToWideChar(CP_UTF8, 0, c, -1, chosen, 40)) chosen[0] = 0;
        swprintf(probe, 64, L"ByOS-%ls.exe", chosen);   /* the same version rules as the file name */
        if (!update_version(probe, ver, 64)) chosen[0] = 0;
    }
    return update_version(name, ver, 64) != 0;
}

/* The ByOS Desktop that the app downloaded and checked (its signature, size and SHA-256:
 * desktop/lib/app-update.mjs) is named in updates\latest.txt, first line. It is started instead
 * of this program (which then ends) when it is not this version and either
 *  - it is newer: an older copy started by hand does not undo an update, or
 *  - the user picked it in the app's version list although it is older: the second line is then
 *    "chosen X", X the version that was running, and every copy up to X hands over to it. A newer
 *    program started by hand runs (and its app removes latest.txt: the choice is over).
 * Returns 1 when it started. */
static int forward_to_chosen(const wchar_t *base, const wchar_t *self, HANDLE *mutex)
{
    wchar_t name[64], ver[64], chosen[64], exe[MAX_PATH], full_self[MAX_PATH], full_exe[MAX_PATH];
    if (!read_latest(base, name, chosen)) return 0;
    update_version(name, ver, 64);
    int cmp = version_cmp(ver, BYOS_VERSION);
    if (cmp == 0 || (cmp < 0 && !(chosen[0] && version_cmp(BYOS_VERSION, chosen) <= 0))) return 0;
    swprintf(exe, MAX_PATH, L"%ls\\updates\\%ls", base, name);
    if (!exists(exe)) return 0;
    GetFullPathNameW(self, MAX_PATH, full_self, 0); GetFullPathNameW(exe, MAX_PATH, full_exe, 0);
    if (!_wcsicmp(full_self, full_exe)) return 0;
    wchar_t cmd[MAX_PATH + 4], dir[MAX_PATH];
    swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", full_exe);
    swprintf(dir, MAX_PATH, L"%ls\\updates", base);
    /* the newer program takes the single-instance mutex: this one lets it go first */
    if (*mutex) { ReleaseMutex(*mutex); CloseHandle(*mutex); *mutex = 0; }
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(0, cmd, 0, 0, FALSE, 0, 0, dir, &si, &pi)) {
        *mutex = CreateMutexW(0, TRUE, MUTEX_NAME);
        return 0;
    }
    log_line(L"handing over to %ls (ByOS %ls)", name, ver);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return 1;
}

/* installed: an update this program was made from (updates\ByOS-<this version>.exe, named in
 * latest.txt) has done its work; its 90 MB go */
static void drop_applied_update(const wchar_t *base)
{
    wchar_t name[64], chosen[64], ver[64], p[MAX_PATH];
    if (!read_latest(base, name, chosen) || !update_version(name, ver, 64) || version_cmp(ver, BYOS_VERSION) != 0) return;
    swprintf(p, MAX_PATH, L"%ls\\updates\\%ls", base, name);
    DeleteFileW(p);
    swprintf(p, MAX_PATH, L"%ls\\updates\\latest.txt", base);
    DeleteFileW(p);
}

/* ---- Edge's window, found by its profile ----------------------------------------------------- */

typedef LONG (NTAPI *nt_query_fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } ustr_t;

/* a process' command line (Windows 8.1 and newer) */
static int process_cmdline(HANDLE h, wchar_t *out, size_t cap)
{
    static nt_query_fn q;
    if (!q) q = (nt_query_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!q) return 0;
    ULONG len = 0;
    static unsigned char buf[65536];
    if (q(h, 60 /* ProcessCommandLineInformation */, buf, sizeof buf, &len) < 0) return 0;
    ustr_t *u = (ustr_t *)buf;
    size_t n = u->Length / 2;
    if (n >= cap) n = cap - 1;
    memcpy(out, u->Buffer, n * sizeof(wchar_t)); out[n] = 0;
    return 1;
}

static int contains_ci(const wchar_t *hay, const wchar_t *needle)
{
    size_t n = wcslen(needle);
    for (; *hay; hay++) if (!_wcsnicmp(hay, needle, n)) return 1;
    return 0;
}

/* Edge's browser process (not a renderer or helper) that has the app window's profile open:
 * the one the launcher started, or the one Edge handed the window to. 0: none. */
HANDLE find_profile_browser(const wchar_t *prof, DWORD *pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    wchar_t q1[MAX_PATH + 32], q2[MAX_PATH + 32];
    swprintf(q1, MAX_PATH + 32, L"--user-data-dir=\"%ls\"", prof);
    swprintf(q2, MAX_PATH + 32, L"--user-data-dir=%ls ", prof);
    static wchar_t cl[32768];
    PROCESSENTRY32W pe = { sizeof pe };
    HANDLE found = 0;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, L"msedge.exe")) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
        if (!h) continue;
        if (process_cmdline(h, cl, 32768) && !contains_ci(cl, L" --type=") && (contains_ci(cl, q1) || contains_ci(cl, q2))
            && WaitForSingleObject(h, 0) == WAIT_TIMEOUT) {
            found = h; if (pid) *pid = pe.th32ProcessID;
        } else CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

typedef struct { DWORD pid; int count; int focus; } win_walk_t;

static BOOL CALLBACK walk_window(HWND w, LPARAM lp)
{
    win_walk_t *ww = (win_walk_t *)lp;
    DWORD p = 0; GetWindowThreadProcessId(w, &p);
    if (p != ww->pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER) || !GetWindowTextLengthW(w)) return TRUE;
    wchar_t cls[64]; GetClassNameW(w, cls, 64);
    if (wcsncmp(cls, L"Chrome_WidgetWin_", 17)) return TRUE;
    ww->count++;
    if (ww->focus) {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        return FALSE;
    }
    PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}

/* closes the app's windows (that browser process then ends); up to ms for it to end, then it is ended */
static void close_browser(HANDLE browser, DWORD pid, DWORD ms)
{
    win_walk_t ww = { pid, 0, 0 };
    EnumWindows(walk_window, (LPARAM)&ww);
    if (WaitForSingleObject(browser, ms) != WAIT_OBJECT_0) TerminateProcess(browser, 0);
}

/* a second start: the open window comes to the front (the first copy may still be opening it).
   Returns 0 when the other copy ended meanwhile (its window had just been closed): this one has
   the mutex now and starts ByOS. */
static int focus_existing(const wchar_t *prof, HANDLE once)
{
    for (int i = 0; i < 60; i++) {
        DWORD w = WaitForSingleObject(once, 0);
        if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) { log_line(L"a second start: the other copy has just ended, ByOS starts"); return 0; }
        DWORD pid = 0; HANDLE b = find_profile_browser(prof, &pid);
        if (b) {
            CloseHandle(b);
            win_walk_t ww = { pid, 0, 1 };
            EnumWindows(walk_window, (LPARAM)&ww);
            if (ww.count) { log_line(L"a second start: the open ByOS window was brought to the front"); return 1; }
        }
        Sleep(100);
    }
    log_line(L"a second start: ByOS is already open, its window was not found");
    message(L"ByOS is already open.", MB_ICONINFORMATION);
    return 1;
}

int byos_running(void)
{
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, MUTEX_NAME);
    if (!m) return 0;
    CloseHandle(m);
    return 1;
}

static int find_edge(wchar_t *out)
{
    const wchar_t *vars[] = { L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA" };
    for (int i = 0; i < 3; i++) {
        wchar_t root[MAX_PATH];
        if (!GetEnvironmentVariableW(vars[i], root, MAX_PATH)) continue;
        swprintf(out, MAX_PATH, L"%ls\\Microsoft\\Edge\\Application\\msedge.exe", root);
        if (exists(out)) return 1;
    }
    return 0;
}

/* ---- the server ------------------------------------------------------------------------------ */

typedef struct {
    HANDLE job, proc;
    DWORD pid;
    int port;
    char token[160];
    char url[600];
} server_t;

static wchar_t s_appdir[MAX_PATH], s_urlf[MAX_PATH], s_mode[16];

/* "http://127.0.0.1:PORT/?t=TOKEN": the port and the token */
static int parse_url(const char *url, int *port, char *token, size_t cap)
{
    const char *p = strstr(url, "127.0.0.1:"), *t = strstr(url, "?t=");
    if (!p || !t) return 0;
    *port = atoi(p + 10);
    size_t n = strlen(t + 3);
    if (*port <= 0 || *port > 65535 || n < 32 || n >= cap) return 0;
    memcpy(token, t + 3, n + 1);
    return 1;
}

/* Starts the server in a job of its own and waits for its address (url.txt). port 0: any free
 * port and a new session; otherwise that port and the session in token (the same address as
 * before, so the open window carries on). Returns 0, or the server's exit code when it ended
 * at start (76: the port is taken), or -1. */
static int start_server(server_t *s, int port, const char *token)
{
    wchar_t node[MAX_PATH], java[MAX_PATH], cmd[10 * MAX_PATH], portarg[32] = L"";
    swprintf(node, MAX_PATH, L"%ls\\runtime\\node\\node.exe", s_appdir);
    swprintf(java, MAX_PATH, L"%ls\\runtime\\java", s_appdir);
    SetEnvironmentVariableW(L"JAVA_HOME", java);
    if (port) swprintf(portarg, 32, L" --port %d", port);
    DeleteFileW(s_urlf);
    /* --app-version and --app-home: the app checks for its own updates and keeps them in
       <base>\updates (desktop/lib/app-update.mjs); --log: it writes how it starts and ends there;
       --launcher and --app-dir: About > Permissions runs this program's firewall helper */
    swprintf(cmd, 10 * MAX_PATH,
             L"\"%ls\" \"%ls\\app\\server.mjs\" --cli \"%ls\\byos-cli.jar\" --adb \"%ls\\platform-tools\\adb.exe\" --url-file \"%ls\""
             L" --app-version %ls --app-home \"%ls\" --log \"%ls\" --launcher \"%ls\" --app-dir \"%ls\" --install-mode %ls%ls",
             node, s_appdir, s_appdir, s_appdir, s_urlf, BYOS_VERSION, g_base, g_log, g_self, s_appdir, s_mode, portarg);
    wchar_t wtok[160] = L"";
    if (port && token[0]) MultiByteToWideChar(CP_UTF8, 0, token, -1, wtok, 160);
    SetEnvironmentVariableW(L"BYOS_SERVER_TOKEN", wtok[0] ? wtok : 0);

    SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };
    HANDLE log = CreateFileW(g_log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa, OPEN_ALWAYS, 0, 0);
    s->job = CreateJobObjectW(0, 0);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl = { 0 };
    jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (s->job) SetInformationJobObject(s->job, JobObjectExtendedLimitInformation, &jl, sizeof jl);
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = 0; si.hStdOutput = log; si.hStdError = log;
    BOOL ok = CreateProcessW(0, cmd, 0, 0, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, 0, s_appdir, &si, &pi);
    SetEnvironmentVariableW(L"BYOS_SERVER_TOKEN", 0);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) { log_line(L"could not start the server (error %lu)", GetLastError()); return -1; }
    if (s->job) AssignProcessToJobObject(s->job, pi.hProcess);
    ResumeThread(pi.hThread); CloseHandle(pi.hThread);
    s->proc = pi.hProcess; s->pid = pi.dwProcessId;
    log_line(L"started the server, process %lu%ls", s->pid, port ? L", on the same address as before" : L"");
    /* its private address (with the access token) */
    char url[600] = "";
    for (int i = 0; i < 300 && !url[0]; i++) {
        if (pump_wait(s->proc, 100) == WAIT_OBJECT_0) {
            DWORD code = 1; GetExitCodeProcess(s->proc, &code);
            log_line(L"the server stopped at start (exit code %lu)", code);
            return code ? (int)code : -1;
        }
        FILE *f = _wfopen(s_urlf, L"rb");
        if (f) { size_t n = fread(url, 1, sizeof url - 1, f); fclose(f); url[n] = 0; char *e = strpbrk(url, "\r\n"); if (e) *e = 0; else url[0] = 0; }
    }
    if (!url[0]) { log_line(L"the server did not give its address within 30 s: stopping it"); return -1; }
    strcpy(s->url, url);
    if (!parse_url(url, &s->port, s->token, sizeof s->token)) { log_line(L"the server's address is not readable"); return -1; }
    return 0;
}

static void stop_server(server_t *s, const wchar_t *why)
{
    if (!s->proc) return;
    log_line(L"stopping the server (process %lu): %ls", s->pid, why);
    if (s->job) { TerminateJobObject(s->job, 0); CloseHandle(s->job); }
    else TerminateProcess(s->proc, 0);
    CloseHandle(s->proc);
    s->proc = s->job = 0;
}

/* the app's window: Edge in app mode with its own profile (base\window); 0 when there is no Edge */
static HANDLE open_window(const char *url, const wchar_t *prof, DWORD *pid)
{
    wchar_t edge[MAX_PATH], wurl[600], ecmd[5 * MAX_PATH], extra[512] = L"";
    if (!find_edge(edge)) return 0;
#ifdef BYOS_TEST_HOOKS
    GetEnvironmentVariableW(L"BYOS_TEST_EDGE_ARGS", extra, 512);   /* tests: --headless=new, no window on the desktop */
    wchar_t relay[MAX_PATH];   /* tests: a program that starts Edge and ends, as Edge does when it hands a window over */
    if (GetEnvironmentVariableW(L"BYOS_TEST_EDGE_EXE", relay, MAX_PATH)) wcscpy(edge, relay);
#endif
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 600);
    /* The window's profile stays private (checked on Edge 159 with a network log, 19-12):
         --disable-sync                       no sync service at all: nothing of this profile (history,
                                              the 127.0.0.1 addresses, settings) goes to Microsoft's
                                              sync servers, even when the profile has an account
                                              that had sync on (0.10.0's window signed in and synced)
         --disable-features=msImplicitSignin  a new profile is not signed in with the Windows
                                              account; an existing account is left as it is
                           AutofillServerCommunication   the page's form signatures are not
                                              sent to Edge's autofill service
       Only flags of this Edge process: the user's own Edge profiles are not touched. */
    swprintf(ecmd, 5 * MAX_PATH,
             L"\"%ls\" --app=%ls --user-data-dir=\"%ls\" --window-size=1180,760 --no-first-run --no-default-browser-check"
             L" --disable-sync --disable-features=msImplicitSignin,AutofillServerCommunication %ls",
             edge, wurl, prof, extra);
    STARTUPINFOW es = { sizeof es }; PROCESS_INFORMATION ep;
    if (!CreateProcessW(0, ecmd, 0, 0, FALSE, 0, 0, 0, &es, &ep)) return 0;
    CloseHandle(ep.hThread);
    *pid = ep.dwProcessId;
    log_line(L"opened the window (Edge process %lu)", ep.dwProcessId);
    return ep.hProcess;
}

static int run_app(void)
{
    wchar_t prof[MAX_PATH], restartf[MAX_PATH];
    swprintf(prof, MAX_PATH, L"%ls\\window", g_base);
    swprintf(restartf, MAX_PATH, L"%ls\\updates\\restart", g_base);
    HANDLE once = CreateMutexW(0, TRUE, MUTEX_NAME);
    if (once && GetLastError() == ERROR_ALREADY_EXISTS && focus_existing(prof, once)) return 0;
    log_rotate();

    /* which files run: the installation, or this exe's own (portable) */
    wchar_t selfdir[MAX_PATH], instdir[MAX_PATH], instver[64], upddir[MAX_PATH];
    dir_of(g_self, selfdir);
    swprintf(upddir, MAX_PATH, L"%ls\\updates", g_base);
    int payload = payload_offset(g_self) != 0;
    int installed = installed_dir(instdir, instver);
    log_line(L"ByOS %ls starts (%ls)", BYOS_VERSION, !payload ? L"installed" : installed ? L"a ByOS.exe next to an installation" : L"portable");
    if (payload && installed && !same_dir(selfdir, instdir)) {
        /* ByOS is installed: this ByOS.exe updates it (a newer one, or the one the app downloaded),
           else the installed program runs */
        if (same_dir(selfdir, upddir) || version_cmp(BYOS_VERSION, instver) > 0) {
            splash_set(L"Updating ByOS\x2026");
            log_line(L"updating the installed ByOS %ls to %ls in %ls", instver, BYOS_VERSION, instdir);
            if (!install_files(g_self, instdir)) fail(L"ByOS could not be updated: some of its files are in use. Restart the computer and try again.");
            write_uninstall_entry(instdir);
        } else log_line(L"ByOS %ls is installed: it runs instead of this ByOS.exe %ls", instver, BYOS_VERSION);
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        swprintf(exe, MAX_PATH, L"%ls\\ByOS.exe", instdir);
        swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
        ReleaseMutex(once); CloseHandle(once);
        STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
        if (!CreateProcessW(0, cmd, 0, 0, FALSE, 0, 0, instdir, &si, &pi)) fail(L"Could not start the installed ByOS.");
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        splash_close();
        return 0;
    }
    /* an older copy (for example the one first downloaded) hands over to the newer one the app
       downloaded, so the update is not undone by starting the old file again; and any copy up to
       the version that was running hands over to an older one the user chose in the app */
    if (forward_to_chosen(g_base, g_self, &once)) return 0;
    splash_set(0);                 /* until the app's window is there (the server needs a few seconds) */
    if (!payload) {
        wcscpy(s_appdir, selfdir);
        wcscpy(s_mode, L"installed");
        drop_applied_update(g_base);
        cleanup_old_files(selfdir);
    } else {
        swprintf(s_appdir, MAX_PATH, L"%ls\\%ls", g_base, BYOS_VERSION);
        wcscpy(s_mode, L"portable");
        ensure_unpacked(g_self, g_base, s_appdir);
    }
    swprintf(s_urlf, MAX_PATH, L"%ls\\url.txt", g_base);
    wchar_t node[MAX_PATH];
    swprintf(node, MAX_PATH, L"%ls\\runtime\\node\\node.exe", s_appdir);
    if (!exists(node)) {
        wchar_t mark[MAX_PATH]; swprintf(mark, MAX_PATH, L"%ls\\installed.ok", s_appdir); DeleteFileW(mark);
        fail(payload ? L"ByOS is incomplete. Start it again to unpack it again." : L"ByOS is incomplete. Install it again with ByOS-Setup.exe.");
    }
    DeleteFileW(restartf);

    /* a window of an earlier run whose launcher is gone (the 0.10.0 failure left one): it would
       take our window and show a dead address, so it is closed first */
    DWORD opid = 0; HANDLE orphan = find_profile_browser(prof, &opid);
    if (orphan) {
        log_line(L"an earlier ByOS window was still open without its program (Edge process %lu): closing it", opid);
        close_browser(orphan, opid, 5000);
        CloseHandle(orphan);
    }

    server_t srv = { 0 };
    int rc = start_server(&srv, 0, "");
    if (rc) {
        wchar_t m[MAX_PATH + 160];
        swprintf(m, MAX_PATH + 160, L"ByOS's server stopped at start. Details: %ls", g_log);
        if (srv.job) TerminateJobObject(srv.job, 1);
        fail(rc > 0 ? m : L"ByOS's server did not answer.");
    }

    DWORD bpid = 0;
    HANDLE browser = open_window(srv.url, prof, &bpid);
    if (!browser) {
        splash_close();
        wchar_t wurl[600]; MultiByteToWideChar(CP_UTF8, 0, srv.url, -1, wurl, 600);
        log_line(L"no Microsoft Edge: the app opens in the default browser");
        ShellExecuteW(0, L"open", wurl, 0, 0, SW_SHOWNORMAL);
        message(L"ByOS is open in your web browser.\n\nPress OK to close ByOS.", MB_ICONINFORMATION);
        stop_server(&srv, L"the message was closed");
        DeleteFileW(s_urlf);
        return 0;
    }
    WaitForInputIdle(browser, 8000); pump_wait(0, 600);   /* its window is up: the splash goes */
    splash_close();

    const wchar_t *why = L"the window was closed";
    int restarts = 0;
    DWORD window_start = GetTickCount();
    for (;;) {   /* until the window closes */
        HANDLE two[2] = { browser, srv.proc };
        DWORD r = MsgWaitForMultipleObjects(2, two, FALSE, INFINITE, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) {
            DWORD code = 0; GetExitCodeProcess(browser, &code);
            /* Edge may have handed the window to another of its processes: follow the profile */
            DWORD npid = 0; HANDLE nb = 0;
            for (int i = 0; i < 30 && !nb; i++) { nb = find_profile_browser(prof, &npid); if (!nb) pump_wait(0, 100); }
            CloseHandle(browser);
            if (nb) {
                log_line(L"Edge process %lu ended (code %lu) but the window lives on in Edge process %lu: ByOS keeps running", bpid, code, npid);
                browser = nb; bpid = npid;
                continue;
            }
            log_line(L"the window was closed (Edge process %lu ended, code %lu)", bpid, code);
            browser = 0;
            break;
        }
        if (r == WAIT_OBJECT_0 + 1) {
            DWORD code = 0; GetExitCodeProcess(srv.proc, &code);
            /* "Restart to Update": the server ended after it checked the new program again and
               named it in updates\latest.txt; the window closes and the new program starts */
            if (exists(restartf)) {
                log_line(L"the server ended for \"Restart to Update\" (exit code %lu)", code);
                DeleteFileW(restartf);
                close_browser(browser, bpid, 5000);
                CloseHandle(browser);
                stop_server(&srv, L"restart to update");
                DeleteFileW(s_urlf);
                forward_to_chosen(g_base, g_self, &once);
                return 0;
            }
            log_line(L"the server stopped by itself while the window is open (exit code %lu)", code);
            /* started again on the same address and session, at most 5 times in 2 minutes */
            if (GetTickCount() - window_start > 120000) { restarts = 0; window_start = GetTickCount(); }
            if (++restarts > 5) {
                why = L"it stopped 6 times in 2 minutes";
                wchar_t m[MAX_PATH + 200];
                swprintf(m, MAX_PATH + 200, L"ByOS's background program keeps stopping, so ByOS closes. Details: %ls", g_log);
                stop_server(&srv, why);
                close_browser(browser, bpid, 5000);
                CloseHandle(browser); browser = 0;
                message(m, MB_ICONERROR);
                break;
            }
            int port = srv.port; char token[160]; strcpy(token, srv.token);
            stop_server(&srv, L"it had stopped; starting it again");
            pump_wait(0, restarts > 1 ? 1000 : 200);
            rc = start_server(&srv, port, token);
            if (rc == 76) {   /* the address is taken: a new one, and the window moves to it */
                log_line(L"port %d is taken: the server starts on a new address and the window opens again", port);
                stop_server(&srv, L"port taken");
                rc = start_server(&srv, 0, "");
                if (!rc) {
                    close_browser(browser, bpid, 5000); CloseHandle(browser);
                    browser = open_window(srv.url, prof, &bpid);
                    if (!browser) { why = L"the window could not be opened again"; break; }
                }
            }
            if (rc) {
                why = L"it could not be started again";
                close_browser(browser, bpid, 5000);
                CloseHandle(browser); browser = 0;
                wchar_t m[MAX_PATH + 160];
                swprintf(m, MAX_PATH + 160, L"ByOS's background program stopped and could not start again. Details: %ls", g_log);
                message(m, MB_ICONERROR);
                break;
            }
            log_line(L"the server runs again (process %lu); the window reconnects", srv.pid);
            continue;
        }
        MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    if (browser) CloseHandle(browser);
    stop_server(&srv, why);
    DeleteFileW(s_urlf);
    return 0;
}

static int has_arg(int argc, wchar_t **argv, const wchar_t *a)
{
    for (int i = 1; i < argc; i++) if (!_wcsicmp(argv[i], a)) return 1;
    return 0;
}

static const wchar_t *arg_value(int argc, wchar_t **argv, const wchar_t *a)
{
    for (int i = 1; i + 1 < argc; i++) if (!_wcsicmp(argv[i], a)) return argv[i + 1];
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR args, int show)
{
    (void)prev; (void)args; (void)show;
    g_inst = inst;
    GetModuleFileNameW(0, g_self, MAX_PATH);
    wchar_t local[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) fail(L"LOCALAPPDATA is not set.");
    /* the folder keeps its old name: unpacked versions, downloaded updates, the log, the window */
    swprintf(g_base, MAX_PATH, L"%ls\\ByOS Desktop", local);
    CreateDirectoryW(g_base, 0);
    swprintf(g_log, MAX_PATH, L"%ls\\server.log", g_base);
#ifdef BYOS_TEST_HOOKS
    if (GetEnvironmentVariableW(L"BYOS_TEST_QUIET", 0, 0)) g_quiet = 1;
#endif

    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) argc = 0;
    if (has_arg(argc, argv, L"--quiet")) g_quiet = 1;
    const wchar_t *fw = arg_value(argc, argv, L"--firewall");
    if (fw) return firewall_helper(fw, arg_value(argc, argv, L"--app-dir"), has_arg(argc, argv, L"--dry-run"));
    if (has_arg(argc, argv, L"--uninstall")) return uninstall_main(g_quiet, has_arg(argc, argv, L"--delete-data"));
    /* ByOS-Setup.exe is this program with its files, under another name */
    const wchar_t *name = wcsrchr(g_self, L'\\'); name = name ? name + 1 : g_self;
    if (has_arg(argc, argv, L"--install") || !_wcsnicmp(name, L"ByOS-Setup", 10))
        return setup_main(g_quiet, has_arg(argc, argv, L"--desktop"), has_arg(argc, argv, L"--firewall-rule"));
    return run_app();
}
