/* Shared by launcher.c (running ByOS, updates) and setup.c (installing, uninstalling, the firewall
 * helper). One program, ByOS.exe; see launcher.c for what each part does. */
#ifndef BYOS_WIN_H
#define BYOS_WIN_H
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdint.h>
#include <wchar.h>

#ifndef BYOS_VERSION
#define BYOS_VERSION L"dev"
#endif
#define TITLE L"ByOS"
#define MUTEX_NAME L"Local\\ByOSDesktop"
/* the installation (ByOS-Setup.exe): per user, in %LOCALAPPDATA%\Programs\ByOS */
#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ByOS"
#define FIREWALL_RULE L"ByOS - find HiBy players on this network"
#define BIG (4 * MAX_PATH)

extern HINSTANCE g_inst;
extern wchar_t g_self[MAX_PATH];   /* this program */
extern wchar_t g_base[MAX_PATH];   /* %LOCALAPPDATA%\ByOS Desktop: updates, server.log, the window's profile */
extern int g_quiet;                /* no window of our own at all (tests, --quiet) */

/* launcher.c */
void log_line(const wchar_t *fmt, ...);
void fail(const wchar_t *msg);
void message(const wchar_t *msg, UINT icon);
int exists(const wchar_t *p);
int is_dir(const wchar_t *p);
DWORD pump_wait(HANDLE h, DWORD ms);
int run_hidden(wchar_t *cmdline, const wchar_t *cwd);
void remove_tree(const wchar_t *dir);
uint64_t payload_offset(const wchar_t *self);
int extract_payload(const wchar_t *self, const wchar_t *zip_path);
int unzip_payload(const wchar_t *self, const wchar_t *zip_path, const wchar_t *dest);
int version_cmp(const wchar_t *a, const wchar_t *b);
int same_dir(const wchar_t *a, const wchar_t *b);
void dir_of(const wchar_t *file, wchar_t *out);
void splash_set(const wchar_t *text);
void splash_close(void);
HANDLE find_profile_browser(const wchar_t *prof, DWORD *pid);
int byos_running(void);

/* setup.c */
int installed_dir(wchar_t *dir, wchar_t *version);   /* 1 when ByOS is installed (and its ByOS.exe is there) */
int install_files(const wchar_t *self, const wchar_t *dir);
void write_uninstall_entry(const wchar_t *dir);
int setup_main(int quiet, int desktop, int firewall);
int uninstall_main(int quiet, int delete_data);
int firewall_helper(const wchar_t *what, const wchar_t *app_dir, int dry_run);
void cleanup_old_files(const wchar_t *dir);

#endif
