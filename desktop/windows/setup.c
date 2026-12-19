/* ByOS-Setup.exe: installs ByOS for this Windows user, updates the installation in place, and
 * uninstalls it; and the elevated firewall helper. Part of ByOS.exe (launcher.c).
 *
 * Installation (no administrator rights):
 *   %LOCALAPPDATA%\Programs\ByOS\    ByOS.exe (the launcher alone), app\, byos-cli.jar,
 *                                    runtime\node, runtime\java, platform-tools\, licenses\, LICENSE
 *   Start menu: ByOS.lnk (always), desktop: ByOS.lnk (when asked)
 *   HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\ByOS: the entry in Settings > Apps
 * The user's data stays where the portable ByOS keeps it: %APPDATA%\ByOS (byos-cli's pairings
 * and backups, the app's settings), %LOCALAPPDATA%\ByOS (dropped files) and
 * %LOCALAPPDATA%\ByOS Desktop (updates, server.log, the window's Edge profile). Uninstalling
 * removes it only when the user ticks "Also delete my ByOS data".
 *
 * The files are unpacked next to the installation (".new"), then each one is swapped in (the old
 * ones go to ".old" until the end), so an update that cannot replace a file in use puts everything
 * back. The program's paths never change with its version, so Windows Firewall's rule for its
 * java.exe stays valid across updates.
 *
 * The firewall helper ("ByOS.exe --firewall add|remove [--app-dir DIR]", run elevated: one UAC
 * prompt) runs exactly these, for the java.exe of that ByOS folder and nothing else:
 *   netsh advfirewall firewall delete rule name=all program="<java.exe>"      (rules Windows made
 *        for it, for example a Block rule left by answering Cancel to its "allow access" question)
 *   netsh advfirewall firewall add rule name="ByOS - find HiBy players on this network" dir=in
 *        action=allow program="<java.exe>" protocol=UDP profile=private remoteip=localsubnet ...
 * and "remove" only the first one. Why exactly this: desktop/lib/permissions.mjs.
 */
#define COBJMACROS
#include "byos_win.h"
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <shobjidl.h>
#include <stdio.h>

/* ---- texts (English, French, Spanish: the app's languages) ------------------------------------ */

enum {
    S_INSTALL_TITLE, S_UPDATE_TITLE, S_REINSTALL_TITLE, S_INSTALL_BODY, S_DESKTOP, S_FIREWALL, S_FIREWALL_HELP,
    S_INSTALL, S_UPDATE, S_REINSTALL, S_CANCEL, S_INSTALLING, S_INSTALLED, S_FW_DONE, S_FW_LATER, S_OPEN, S_CLOSE,
    S_RUNNING, S_NO_PAYLOAD, S_FAILED, S_UN_TITLE, S_UN_BODY, S_UN_DATA, S_UN_DATA_HELP, S_UN_FW, S_UNINSTALL,
    S_REMOVING, S_REMOVED, S_REMOVED_FW_LEFT, S_COUNT
};

static const wchar_t *TEXTS[3][S_COUNT] = {
    {   L"Install ByOS %ls", L"Update ByOS to %ls", L"Reinstall ByOS %ls",
        L"ByOS is installed for you only, in your user folder. No administrator rights are needed.\n\nFolder: %ls\n\n"
        L"A shortcut is added to the Start menu, and ByOS appears in Settings \x203a Apps, where you can uninstall it.",
        L"Add a shortcut on the desktop", L"Let ByOS find your HiBy over Wi-Fi",
        L"ByOS asks your network where your HiBy is, and the HiBy answers. Windows Firewall needs your permission to let those "
        L"answers in: one rule for ByOS's Java runtime, on private networks only. Windows asks you to confirm. You can also do "
        L"this later in About ByOS \x203a Permissions.",
        L"Install", L"Update", L"Reinstall", L"Cancel", L"Installing ByOS\x2026", L"ByOS %ls is installed.",
        L"ByOS may find your HiBy over Wi-Fi.", L"Wi-Fi was not allowed. You can allow it later in About ByOS \x203a Permissions.",
        L"Open ByOS", L"Close",
        L"ByOS is open. Close it, then try again.", L"This ByOS.exe is the installed program. To install ByOS, use ByOS-Setup.exe.",
        L"ByOS could not be installed: %ls",
        L"Uninstall ByOS", L"This removes ByOS from this PC: the program, its shortcuts and its entry in Settings \x203a Apps.",
        L"Also delete my ByOS data on this PC",
        L"Your pairings with the HiBy, ByOS's settings, the backups ByOS keeps in its own folder, and the app window's data. "
        L"Your music, a backup folder you chose yourself and your HiBy are not touched.",
        L"Windows will ask for permission to remove ByOS's firewall rule.", L"Uninstall", L"Removing ByOS\x2026",
        L"ByOS was removed from this PC.", L"ByOS was removed. Its firewall rule stays until you remove it in Windows Defender Firewall." },
    {   L"Installer ByOS %ls", L"Mettre \x00e0 jour ByOS vers %ls", L"R\x00e9installer ByOS %ls",
        L"ByOS est install\x00e9 pour vous seul, dans votre dossier utilisateur. Aucun droit d'administrateur n'est n\x00e9" L"cessaire.\n\n"
        L"Dossier : %ls\n\nUn raccourci est ajout\x00e9 au menu D\x00e9marrer, et ByOS appara\x00eet dans Param\x00e8tres \x203a Applications, "
        L"o\x00f9 vous pouvez le d\x00e9sinstaller.",
        L"Ajouter un raccourci sur le Bureau", L"Laisser ByOS trouver votre HiBy en Wi-Fi",
        L"ByOS demande \x00e0 votre r\x00e9seau o\x00f9 est votre HiBy, et le HiBy r\x00e9pond. Le pare-feu Windows a besoin de votre "
        L"autorisation pour laisser entrer ces r\x00e9ponses : une seule r\x00e8gle pour le runtime Java de ByOS, sur les r\x00e9seaux "
        L"priv\x00e9s uniquement. Windows vous demande de confirmer. Vous pouvez aussi le faire plus tard dans \x00c0 propos de ByOS \x203a Autorisations.",
        L"Installer", L"Mettre \x00e0 jour", L"R\x00e9installer", L"Annuler", L"Installation de ByOS\x2026", L"ByOS %ls est install\x00e9.",
        L"ByOS peut trouver votre HiBy en Wi-Fi.", L"Le Wi-Fi n'a pas \x00e9t\x00e9 autoris\x00e9. Vous pourrez l'autoriser dans \x00c0 propos de ByOS \x203a Autorisations.",
        L"Ouvrir ByOS", L"Fermer",
        L"ByOS est ouvert. Fermez-le, puis r\x00e9" L"essayez.", L"Ce ByOS.exe est le programme install\x00e9. Pour installer ByOS, utilisez ByOS-Setup.exe.",
        L"ByOS n'a pas pu \x00eatre install\x00e9 : %ls",
        L"D\x00e9sinstaller ByOS", L"ByOS sera retir\x00e9 de ce PC : le programme, ses raccourcis et son entr\x00e9" L"e dans Param\x00e8tres \x203a Applications.",
        L"Supprimer aussi mes donn\x00e9" L"es ByOS sur ce PC",
        L"Vos jumelages avec le HiBy, les r\x00e9glages de ByOS, les sauvegardes que ByOS garde dans son propre dossier et les donn\x00e9" L"es "
        L"de la fen\x00eatre de l'application. Votre musique, un dossier de sauvegarde choisi par vous et votre HiBy ne sont pas touch\x00e9s.",
        L"Windows demandera l'autorisation de retirer la r\x00e8gle de pare-feu de ByOS.", L"D\x00e9sinstaller", L"Suppression de ByOS\x2026",
        L"ByOS a \x00e9t\x00e9 retir\x00e9 de ce PC.", L"ByOS a \x00e9t\x00e9 retir\x00e9. Sa r\x00e8gle de pare-feu reste jusqu'\x00e0 ce que vous la retiriez dans le pare-feu Windows Defender." },
    {   L"Instalar ByOS %ls", L"Actualizar ByOS a %ls", L"Reinstalar ByOS %ls",
        L"ByOS se instala solo para ti, en tu carpeta de usuario. No hacen falta permisos de administrador.\n\nCarpeta: %ls\n\n"
        L"Se a\x00f1" L"ade un acceso directo al men\x00fa Inicio, y ByOS aparece en Configuraci\x00f3n \x203a Aplicaciones, donde puedes desinstalarlo.",
        L"A\x00f1" L"adir un acceso directo en el escritorio", L"Dejar que ByOS encuentre tu HiBy por Wi-Fi",
        L"ByOS pregunta a tu red d\x00f3nde est\x00e1 tu HiBy, y el HiBy responde. El Firewall de Windows necesita tu permiso para dejar "
        L"entrar esas respuestas: una sola regla para el Java de ByOS, solo en redes privadas. Windows te pide que lo confirmes. "
        L"Tambi\x00e9n puedes hacerlo m\x00e1s tarde en Acerca de ByOS \x203a Permisos.",
        L"Instalar", L"Actualizar", L"Reinstalar", L"Cancelar", L"Instalando ByOS\x2026", L"ByOS %ls est\x00e1 instalado.",
        L"ByOS ya puede encontrar tu HiBy por Wi-Fi.", L"No se ha permitido el Wi-Fi. Puedes permitirlo m\x00e1s tarde en Acerca de ByOS \x203a Permisos.",
        L"Abrir ByOS", L"Cerrar",
        L"ByOS est\x00e1 abierto. Ci\x00e9rralo y vuelve a intentarlo.", L"Este ByOS.exe es el programa instalado. Para instalar ByOS, usa ByOS-Setup.exe.",
        L"No se ha podido instalar ByOS: %ls",
        L"Desinstalar ByOS", L"Se quitar\x00e1 ByOS de este PC: el programa, sus accesos directos y su entrada en Configuraci\x00f3n \x203a Aplicaciones.",
        L"Borrar tambi\x00e9n mis datos de ByOS en este PC",
        L"Tus emparejamientos con el HiBy, los ajustes de ByOS, las copias de seguridad que ByOS guarda en su propia carpeta y los datos "
        L"de la ventana de la aplicaci\x00f3n. Tu m\x00fasica, una carpeta de copias que hayas elegido t\x00fa y tu HiBy no se tocan.",
        L"Windows pedir\x00e1 permiso para quitar la regla del firewall de ByOS.", L"Desinstalar", L"Quitando ByOS\x2026",
        L"ByOS se ha quitado de este PC.", L"ByOS se ha quitado. Su regla del firewall sigue hasta que la quites en Firewall de Windows Defender." },
};

static const wchar_t *T(int id)
{
    LANGID l = PRIMARYLANGID(GetUserDefaultUILanguage());
    return TEXTS[l == LANG_FRENCH ? 1 : l == LANG_SPANISH ? 2 : 0][id];
}

/* ---- the installation -------------------------------------------------------------------------- */

static void default_install_dir(wchar_t *dir)
{
    wchar_t local[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    swprintf(dir, MAX_PATH, L"%ls\\Programs\\ByOS", local);
}

static int reg_get(const wchar_t *name, wchar_t *out, DWORD cap_chars)
{
    DWORD size = cap_chars * sizeof(wchar_t);
    out[0] = 0;
    return RegGetValueW(HKEY_CURRENT_USER, UNINSTALL_KEY, name, RRF_RT_REG_SZ, 0, out, &size) == ERROR_SUCCESS && out[0];
}

int installed_dir(wchar_t *dir, wchar_t *version)
{
    wchar_t exe[MAX_PATH];
    if (!reg_get(L"InstallLocation", dir, MAX_PATH)) return 0;
    if (version && !reg_get(L"DisplayVersion", version, 64)) wcscpy(version, L"0");
    swprintf(exe, MAX_PATH, L"%ls\\ByOS.exe", dir);
    return exists(exe);
}

/* leftovers of an update that could not remove everything at once (a file was in use) */
void cleanup_old_files(const wchar_t *dir)
{
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\.old", dir); remove_tree(p);
    swprintf(p, MAX_PATH, L"%ls\\.new", dir); remove_tree(p);
}

/* the first n bytes of src (the launcher without its files) as dst */
static int copy_head(const wchar_t *src, const wchar_t *dst, uint64_t n)
{
    HANDLE in = CreateFileW(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
    if (in == INVALID_HANDLE_VALUE) return 0;
    HANDLE out = CreateFileW(dst, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return 0; }
    static unsigned char buf[1 << 16];
    int ok = 1;
    while (n && ok) {
        DWORD want = n > sizeof buf ? (DWORD)sizeof buf : (DWORD)n, got = 0, w = 0;
        if (!ReadFile(in, buf, want, &got, 0) || !got || !WriteFile(out, buf, got, &w, 0) || w != got) ok = 0;
        n -= got;
    }
    CloseHandle(in); CloseHandle(out);
    return ok;
}

/* moves a file or folder, a few seconds of retries (the old program may still be ending) */
static int move_retry(const wchar_t *from, const wchar_t *to)
{
    for (int i = 0; i < 50; i++) {
        if (MoveFileExW(from, to, 0)) return 1;
        pump_wait(0, 200);
    }
    log_line(L"could not move %ls (error %lu)", from, GetLastError());
    return 0;
}

/* Unpacks this program's files into dir: next to it first, then swapped in, all or nothing. */
int install_files(const wchar_t *self, const wchar_t *dir)
{
    wchar_t staging[MAX_PATH], old[MAX_PATH], zip[MAX_PATH], stub[MAX_PATH];
    uint64_t off = payload_offset(self);
    if (!off) return 0;
    SHCreateDirectoryExW(0, dir, 0);
    cleanup_old_files(dir);
    swprintf(staging, MAX_PATH, L"%ls\\.new", dir);
    swprintf(old, MAX_PATH, L"%ls\\.old", dir);
    swprintf(zip, MAX_PATH, L"%ls\\.payload.zip", dir);
    if (!CreateDirectoryW(staging, 0)) { log_line(L"cannot create %ls (error %lu)", staging, GetLastError()); return 0; }
    int rc = unzip_payload(self, zip, staging);
    if (rc) { log_line(L"cannot unpack the files (%d)", rc); remove_tree(staging); return 0; }
    swprintf(stub, MAX_PATH, L"%ls\\ByOS.exe", staging);
    if (!copy_head(self, stub, off)) { log_line(L"cannot write ByOS.exe"); remove_tree(staging); return 0; }
    CreateDirectoryW(old, 0);
    /* every top-level file and folder of the new set: the old one aside, the new one in place */
    wchar_t pat[MAX_PATH], names[64][64]; int n = 0, moved_old[64] = { 0 }, moved_new[64] = { 0 }, ok = 1;
    swprintf(pat, MAX_PATH, L"%ls\\*", staging);
    WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") || n >= 64 || wcslen(fd.cFileName) >= 64) continue;
            wcscpy(names[n++], fd.cFileName);
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    for (int i = 0; i < n && ok; i++) {
        wchar_t cur[MAX_PATH], aside[MAX_PATH], fresh[MAX_PATH];
        swprintf(cur, MAX_PATH, L"%ls\\%ls", dir, names[i]);
        swprintf(aside, MAX_PATH, L"%ls\\%ls", old, names[i]);
        swprintf(fresh, MAX_PATH, L"%ls\\%ls", staging, names[i]);
        if (exists(cur)) { if (!(ok = move_retry(cur, aside))) break; moved_old[i] = 1; }
        if (!(ok = move_retry(fresh, cur))) break;
        moved_new[i] = 1;
    }
    if (!ok) {   /* everything back as it was */
        for (int i = n - 1; i >= 0; i--) {
            wchar_t cur[MAX_PATH], aside[MAX_PATH], fresh[MAX_PATH];
            swprintf(cur, MAX_PATH, L"%ls\\%ls", dir, names[i]);
            swprintf(aside, MAX_PATH, L"%ls\\%ls", old, names[i]);
            swprintf(fresh, MAX_PATH, L"%ls\\%ls", staging, names[i]);
            if (moved_new[i]) MoveFileExW(cur, fresh, 0);
            if (moved_old[i]) MoveFileExW(aside, cur, 0);
        }
        remove_tree(staging);
        log_line(L"the update was undone: the earlier files are back");
        return 0;
    }
    remove_tree(staging);
    remove_tree(old);   /* if something there is still in use, the next start removes it */
    log_line(L"ByOS %ls installed in %ls", BYOS_VERSION, dir);
    return 1;
}

static uint64_t tree_size(const wchar_t *dir)
{
    wchar_t pat[MAX_PATH]; uint64_t sum = 0;
    swprintf(pat, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            wchar_t sub[MAX_PATH]; swprintf(sub, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
            sum += tree_size(sub);
        } else sum += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    return sum;
}

static void reg_str(HKEY k, const wchar_t *name, const wchar_t *v)
{
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)((wcslen(v) + 1) * sizeof(wchar_t)));
}

static void reg_dword(HKEY k, const wchar_t *name, DWORD v)
{
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
}

/* the entry in Settings > Apps (and Control Panel's Programs and Features) */
void write_uninstall_entry(const wchar_t *dir)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, UNINSTALL_KEY, 0, 0, 0, KEY_WRITE, 0, &k, 0) != ERROR_SUCCESS) return;
    wchar_t v[BIG];
    reg_str(k, L"DisplayName", L"ByOS");
    reg_str(k, L"DisplayVersion", BYOS_VERSION);
    reg_str(k, L"Publisher", L"ByOS project");
    reg_str(k, L"InstallLocation", dir);
    swprintf(v, BIG, L"%ls\\ByOS.exe,0", dir); reg_str(k, L"DisplayIcon", v);
    swprintf(v, BIG, L"\"%ls\\ByOS.exe\" --uninstall", dir); reg_str(k, L"UninstallString", v);
    swprintf(v, BIG, L"\"%ls\\ByOS.exe\" --uninstall --quiet", dir); reg_str(k, L"QuietUninstallString", v);
    reg_str(k, L"URLInfoAbout", L"https://github.com/Grohle/hibyos");
    SYSTEMTIME t; GetLocalTime(&t);
    swprintf(v, BIG, L"%04u%02u%02u", t.wYear, t.wMonth, t.wDay); reg_str(k, L"InstallDate", v);
    reg_dword(k, L"NoModify", 1);
    reg_dword(k, L"NoRepair", 1);
    reg_dword(k, L"EstimatedSize", (DWORD)(tree_size(dir) / 1024));
    RegCloseKey(k);
}

static void shortcut_path(int desktop, wchar_t *out)
{
    wchar_t folder[MAX_PATH] = L"";
    SHGetFolderPathW(0, desktop ? CSIDL_DESKTOPDIRECTORY : CSIDL_PROGRAMS, 0, 0, folder);
    swprintf(out, MAX_PATH, L"%ls\\ByOS.lnk", folder);
}

static int make_shortcut(const wchar_t *lnk, const wchar_t *target, const wchar_t *dir)
{
    IShellLinkW *sl = 0; IPersistFile *pf = 0; int ok = 0;
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
        IShellLinkW_SetPath(sl, target);
        IShellLinkW_SetWorkingDirectory(sl, dir);
        IShellLinkW_SetDescription(sl, L"ByOS for Windows: your HiBy, from this computer");
        IShellLinkW_SetIconLocation(sl, target, 0);
        if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
            ok = SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sl);
    }
    CoUninitialize();
    return ok;
}

/* ---- the firewall rule ----------------------------------------------------------------------- */

static int netsh(const wchar_t *args)
{
    wchar_t sys[MAX_PATH], cmd[BIG];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, BIG, L"\"%ls\\netsh.exe\" %ls", sys, args);
    return run_hidden(cmd, 0);
}

/* whether ByOS's rule is there (reading it needs no administrator rights) */
static int firewall_rule_exists(void)
{
    wchar_t a[BIG];
    swprintf(a, BIG, L"advfirewall firewall show rule name=\"%ls\"", FIREWALL_RULE);
    return netsh(a) == 0;
}

static void out_line(const wchar_t *s)
{
    log_line(L"%ls", s);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    char u[BIG * 3]; int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, u, sizeof u - 2, 0, 0);
    if (n <= 1) return;
    u[n - 1] = '\r'; u[n] = '\n';
    DWORD w; WriteFile(h, u, (DWORD)n + 1, &w, 0);
}

/* "ByOS.exe --firewall add|remove [--app-dir DIR] [--dry-run]". Elevated, it changes only the rules of
 * the java.exe of one ByOS folder (this program's own, or DIR when it is a ByOS folder). */
int firewall_helper(const wchar_t *what, const wchar_t *app_dir, int dry)
{
    wchar_t dir[MAX_PATH], java[MAX_PATH], server[MAX_PATH], cmd1[BIG], cmd2[BIG];
    if (app_dir && *app_dir) { if (!GetFullPathNameW(app_dir, MAX_PATH, dir, 0)) return 2; }
    else dir_of(g_self, dir);
    size_t n = wcslen(dir);
    while (n > 3 && dir[n - 1] == L'\\') dir[--n] = 0;
    swprintf(java, MAX_PATH, L"%ls\\runtime\\java\\bin\\java.exe", dir);
    swprintf(server, MAX_PATH, L"%ls\\app\\server.mjs", dir);
    if (!exists(java) || !exists(server) || wcschr(java, L'"')) { log_line(L"firewall helper: %ls is not a ByOS folder", dir); return 2; }
    swprintf(cmd1, BIG, L"advfirewall firewall delete rule name=all program=\"%ls\"", java);
    swprintf(cmd2, BIG, L"advfirewall firewall add rule name=\"%ls\" dir=in action=allow program=\"%ls\" protocol=UDP profile=private "
             L"remoteip=localsubnet enable=yes description=\"Lets ByOS hear HiBy players answer on your private network. Made by ByOS; "
             L"removed when ByOS is uninstalled.\"", FIREWALL_RULE, java);
    int add = !_wcsicmp(what, L"add");
    if (!add && _wcsicmp(what, L"remove")) return 2;
    if (dry) {
        wchar_t l[BIG + 16];
        swprintf(l, BIG + 16, L"netsh %ls", cmd1); out_line(l);
        if (add) { swprintf(l, BIG + 16, L"netsh %ls", cmd2); out_line(l); }
        return 0;
    }
    log_line(L"firewall helper: %ls the rule for %ls", add ? L"adding" : L"removing", java);
    netsh(cmd1);   /* 1 when there was no rule: not an error */
    if (!add) return 0;
    int rc = netsh(cmd2);
    log_line(L"firewall helper: netsh answered %d", rc);
    return rc;
}

/* the helper with Windows' permission prompt (UAC): its exit code, 1223 when the user said no */
static int run_elevated(const wchar_t *exe, const wchar_t *params, HWND owner)
{
    SHELLEXECUTEINFOW e = { sizeof e };
    e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; e.hwnd = owner; e.lpVerb = L"runas";
    e.lpFile = exe; e.lpParameters = params; e.nShow = SW_HIDE;
    if (!ShellExecuteExW(&e)) return GetLastError() == ERROR_CANCELLED ? 1223 : -1;
    if (!e.hProcess) return -1;
    pump_wait(e.hProcess, INFINITE);
    DWORD rc = 1; GetExitCodeProcess(e.hProcess, &rc); CloseHandle(e.hProcess);
    return (int)rc;
}

/* ---- the setup and uninstall windows ---------------------------------------------------------- */

enum { ID_OK = 101, ID_CANCEL, ID_DESKTOP, ID_FIREWALL, ID_DATA };

typedef struct {
    int uninstall, step;            /* step 0: asking, 1: working, 2: done */
    HWND wnd, title, body, cb1, help1, cb2, help2, status, ok, cancel;
    HFONT font, bold, small;
    int scale;
    wchar_t dir[MAX_PATH], oldver[64];
    int installed, fw_exists, result, self_cleanup;
} ui_t;

static ui_t U;

static int S(int v) { return MulDiv(v, U.scale, 96); }

static HWND add_ctl(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id, HFONT f)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), U.wnd, (HMENU)(INT_PTR)id, g_inst, 0);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

static void ui_set(HWND c, const wchar_t *t) { if (c) SetWindowTextW(c, t); }

static int do_install(int desktop, int firewall, HWND owner);
static int do_uninstall(int delete_data, HWND owner);

static LRESULT CALLBACK ui_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp; HWND c = (HWND)lp;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        SetTextColor(dc, (c == U.help1 || c == U.help2) ? GetSysColor(COLOR_GRAYTEXT) : GetSysColor(COLOR_WINDOWTEXT));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDOK) id = ID_OK;          /* Enter and Esc (IsDialogMessage) */
        if (id == IDCANCEL) id = U.step == 1 ? 0 : ID_CANCEL;
        if (id == ID_CANCEL) { DestroyWindow(w); return 0; }
        if (id != ID_OK) break;
        if (U.step == 2) {   /* done: Open ByOS (install) or Close */
            if (!U.uninstall && U.result == 0) {
                wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
                swprintf(exe, MAX_PATH, L"%ls\\ByOS.exe", U.dir); swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
                STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
                if (CreateProcessW(0, cmd, 0, 0, FALSE, 0, 0, U.dir, &si, &pi)) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
            }
            DestroyWindow(w);
            return 0;
        }
        if (U.step != 0) return 0;
        if (byos_running()) { MessageBoxW(w, T(S_RUNNING), TITLE, MB_OK | MB_ICONINFORMATION); return 0; }
        U.step = 1;
        int c1 = U.cb1 && SendMessageW(U.cb1, BM_GETCHECK, 0, 0) == BST_CHECKED;
        int c2 = U.cb2 && SendMessageW(U.cb2, BM_GETCHECK, 0, 0) == BST_CHECKED;
        EnableWindow(U.ok, FALSE); EnableWindow(U.cancel, FALSE);
        if (U.cb1) EnableWindow(U.cb1, FALSE);
        if (U.cb2) EnableWindow(U.cb2, FALSE);
        ui_set(U.status, T(U.uninstall ? S_REMOVING : S_INSTALLING));
        U.result = U.uninstall ? do_uninstall(c1, w) : do_install(c1, c2, w);
        U.step = 2;
        if (U.uninstall || U.result) {
            ShowWindow(U.cancel, SW_HIDE);
            ui_set(U.ok, T(S_CLOSE));
        } else {
            ui_set(U.ok, T(S_OPEN));
            ui_set(U.cancel, T(S_CLOSE));
            EnableWindow(U.cancel, TRUE);
        }
        EnableWindow(U.ok, TRUE);
        return 0;
    }
    case WM_CLOSE:
        if (U.step == 1) return 0;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static void ui_run(void)
{
    HDC dc = GetDC(0); U.scale = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(0, dc);
    if (U.scale < 96) U.scale = 96;
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = ui_proc; wc.hInstance = g_inst; wc.lpszClassName = L"ByOSSetup";
    wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    RegisterClassW(&wc);
    NONCLIENTMETRICSW ncm = { sizeof ncm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfHeight = -MulDiv(9, U.scale, 72); U.font = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(8, U.scale, 72); U.small = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(13, U.scale, 72); lf.lfWeight = FW_SEMIBOLD; U.bold = CreateFontIndirectW(&lf);
    int W = 540, H = 470;
    RECT r = { 0, 0, S(W), S(H) };
    AdjustWindowRect(&r, WS_CAPTION | WS_SYSMENU, FALSE);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    U.wnd = CreateWindowExW(0, L"ByOSSetup", TITLE, WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                            (GetSystemMetrics(SM_CXSCREEN) - ww) / 2, (GetSystemMetrics(SM_CYSCREEN) - wh) / 2, ww, wh, 0, 0, g_inst, 0);
    wchar_t t[BIG];
    if (U.uninstall) {
        U.title = add_ctl(L"STATIC", T(S_UN_TITLE), 0, 24, 20, W - 48, 30, 0, U.bold);
        U.body = add_ctl(L"STATIC", T(S_UN_BODY), 0, 24, 62, W - 48, 50, 0, U.font);
        U.cb1 = add_ctl(L"BUTTON", T(S_UN_DATA), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 124, W - 48, 24, ID_DATA, U.font);
        U.help1 = add_ctl(L"STATIC", T(S_UN_DATA_HELP), 0, 44, 150, W - 68, 70, 0, U.small);
        if (U.fw_exists) U.help2 = add_ctl(L"STATIC", T(S_UN_FW), 0, 24, 232, W - 48, 40, 0, U.font);
    } else {
        int cmp = U.installed ? version_cmp(BYOS_VERSION, U.oldver) : 1;
        swprintf(t, BIG, T(!U.installed ? S_INSTALL_TITLE : cmp > 0 ? S_UPDATE_TITLE : S_REINSTALL_TITLE), BYOS_VERSION);
        U.title = add_ctl(L"STATIC", t, 0, 24, 20, W - 48, 30, 0, U.bold);
        swprintf(t, BIG, T(S_INSTALL_BODY), U.dir);
        U.body = add_ctl(L"STATIC", t, 0, 24, 62, W - 48, 128, 0, U.font);
        wchar_t lnk[MAX_PATH]; shortcut_path(1, lnk);
        U.cb1 = add_ctl(L"BUTTON", T(S_DESKTOP), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 196, W - 48, 24, ID_DESKTOP, U.font);
        if (U.installed && exists(lnk)) SendMessageW(U.cb1, BM_SETCHECK, BST_CHECKED, 0);
        if (!U.fw_exists) {
            U.cb2 = add_ctl(L"BUTTON", T(S_FIREWALL), BS_AUTOCHECKBOX | WS_TABSTOP, 24, 228, W - 48, 24, ID_FIREWALL, U.font);
            SendMessageW(U.cb2, BM_SETCHECK, BST_CHECKED, 0);
            U.help2 = add_ctl(L"STATIC", T(S_FIREWALL_HELP), 0, 44, 254, W - 68, 96, 0, U.small);
        }
        swprintf(t, BIG, L"%ls", T(!U.installed ? S_INSTALL : cmp > 0 ? S_UPDATE : S_REINSTALL));
    }
    U.status = add_ctl(L"STATIC", L"", 0, 24, 360, W - 48, 50, 0, U.font);
    U.cancel = add_ctl(L"BUTTON", T(S_CANCEL), BS_PUSHBUTTON | WS_TABSTOP, W - 24 - 110 - 10 - 110, H - 46, 110, 30, ID_CANCEL, U.font);
    U.ok = add_ctl(L"BUTTON", U.uninstall ? T(S_UNINSTALL) : t, BS_DEFPUSHBUTTON | WS_TABSTOP, W - 24 - 110, H - 46, 110, 30, ID_OK, U.font);
    ShowWindow(U.wnd, SW_SHOWNORMAL); UpdateWindow(U.wnd);
    SetForegroundWindow(U.wnd);
    SetFocus(U.ok);
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) {
        if (!IsDialogMessageW(U.wnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    DeleteObject(U.font); DeleteObject(U.bold); DeleteObject(U.small);
}

/* ---- install ---------------------------------------------------------------------------------- */

static int do_install(int desktop, int firewall, HWND owner)
{
    wchar_t exe[MAX_PATH], lnk[MAX_PATH], t[BIG];
    log_line(L"setup: installing ByOS %ls into %ls (desktop shortcut %ls, Wi-Fi permission %ls)", BYOS_VERSION, U.dir,
         desktop ? L"yes" : L"no", firewall ? L"asked" : L"not asked");
    if (!install_files(g_self, U.dir)) {
        swprintf(t, BIG, T(S_FAILED), L"its files could not be written (see server.log).");
        ui_set(U.status, t);
        if (!owner) message(t, MB_ICONERROR);
        return 1;
    }
    write_uninstall_entry(U.dir);
    swprintf(exe, MAX_PATH, L"%ls\\ByOS.exe", U.dir);
    shortcut_path(0, lnk);
    if (!make_shortcut(lnk, exe, U.dir)) log_line(L"setup: the Start menu shortcut could not be made");
    shortcut_path(1, lnk);
    if (desktop) make_shortcut(lnk, exe, U.dir);
    else DeleteFileW(lnk);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, 0, 0);
    swprintf(t, BIG, T(S_INSTALLED), BYOS_VERSION);
    if (firewall) {
        int rc = run_elevated(exe, L"--firewall add", owner);
        log_line(L"setup: the firewall helper answered %d", rc);
        wcscat(t, L"\n"); wcscat(t, T(rc == 0 ? S_FW_DONE : S_FW_LATER));
    }
    ui_set(U.status, t);
    return 0;
}

int setup_main(int quiet, int desktop, int firewall)
{
    U.uninstall = 0;
    if (!payload_offset(g_self)) { message(T(S_NO_PAYLOAD), MB_ICONINFORMATION); return 2; }
    U.installed = installed_dir(U.dir, U.oldver);
    if (!U.installed) default_install_dir(U.dir);
    if (quiet) {
        if (byos_running()) { log_line(L"setup: ByOS is open"); return 3; }
        return do_install(desktop, firewall, 0);
    }
    U.fw_exists = firewall_rule_exists();
    ui_run();
    return U.result;
}

/* ---- uninstall -------------------------------------------------------------------------------- */

/* program files ByOS keeps outside the installation: portable copies' folders, downloaded updates */
static void remove_program_caches(void)
{
    wchar_t pat[MAX_PATH], p[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%ls\\*", g_base);
    WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] < L'0' || fd.cFileName[0] > L'9') continue;
            swprintf(p, MAX_PATH, L"%ls\\%ls", g_base, fd.cFileName);
            remove_tree(p);
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    swprintf(pat, MAX_PATH, L"%ls\\updates\\ByOS-*.exe*", g_base);
    fh = FindFirstFileW(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do { swprintf(p, MAX_PATH, L"%ls\\updates\\%ls", g_base, fd.cFileName); DeleteFileW(p); } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    const wchar_t *files[] = { L"updates\\latest.txt", L"updates\\restart", L"url.txt", L"payload.zip" };
    for (int i = 0; i < 4; i++) { swprintf(p, MAX_PATH, L"%ls\\%ls", g_base, files[i]); DeleteFileW(p); }
}

static int do_uninstall(int delete_data, HWND owner)
{
    wchar_t lnk[MAX_PATH], exe[MAX_PATH], p[MAX_PATH];
    log_line(L"uninstall: removing ByOS %ls from %ls%ls", BYOS_VERSION, U.dir, delete_data ? L", and the user's ByOS data" : L"");
    int fw_left = 0;
    if (firewall_rule_exists()) {
        wchar_t params[BIG];
        swprintf(params, BIG, L"--firewall remove --app-dir \"%ls\"", U.dir);
        swprintf(exe, MAX_PATH, L"%ls\\ByOS.exe", U.dir);
        int rc = run_elevated(exists(exe) ? exe : g_self, params, owner);
        log_line(L"uninstall: the firewall helper answered %d", rc);
        fw_left = rc != 0;
    }
    shortcut_path(0, lnk); DeleteFileW(lnk);
    shortcut_path(1, lnk); DeleteFileW(lnk);
    RegDeleteKeyW(HKEY_CURRENT_USER, UNINSTALL_KEY);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, 0, 0);
    remove_program_caches();
    if (delete_data) {
        wchar_t appdata[MAX_PATH] = L"", local[MAX_PATH] = L"";
        GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
        GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
        log_line(L"uninstall: deleting %ls, %ls\\ByOS and %ls\\ByOS", g_base, appdata, local);
        wchar_t keep[MAX_PATH]; wcscpy(keep, g_base);
        if (appdata[0]) { swprintf(p, MAX_PATH, L"%ls\\ByOS", appdata); remove_tree(p); }
        if (local[0]) { swprintf(p, MAX_PATH, L"%ls\\ByOS", local); remove_tree(p); }
        /* the log goes with the data: nothing more is written there */
        log_line(L"uninstall: done");
        g_base[0] = 0;
        remove_tree(keep);
    } else log_line(L"uninstall: done; the user's data stays");
    /* this program's own folder goes once it has ended (uninstall_main); another one at once */
    dir_of(g_self, p);
    if (same_dir(U.dir, p)) U.self_cleanup = 1;
    else remove_tree(U.dir);
    ui_set(U.status, T(fw_left ? S_REMOVED_FW_LEFT : S_REMOVED));
    return 0;
}

/* a hidden cmd.exe removes the installation folder, this program included, as soon as it has
   ended (it tries every second for a minute) */
static void remove_self_later(void)
{
    wchar_t sys[MAX_PATH], cmd[BIG];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, BIG, L"\"%ls\\cmd.exe\" /d /c for /l %%i in (1,1,60) do (ping -n 2 127.0.0.1 >nul & rmdir /s /q \"%ls\" 2>nul & if not exist \"%ls\" exit /b 0)",
             sys, U.dir, U.dir);
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (CreateProcessW(0, cmd, 0, 0, FALSE, CREATE_NO_WINDOW, 0, sys, &si, &pi)) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
}

int uninstall_main(int quiet, int delete_data)
{
    U.uninstall = 1;
    if (!installed_dir(U.dir, U.oldver)) dir_of(g_self, U.dir);
    if (byos_running()) {
        if (!quiet) message(T(S_RUNNING), MB_ICONINFORMATION);
        log_line(L"uninstall: ByOS is open");
        return 3;
    }
    if (quiet) U.result = do_uninstall(delete_data, 0);
    else {
        U.fw_exists = firewall_rule_exists();
        ui_run();
    }
    if (U.self_cleanup) remove_self_later();
    return U.result;
}
