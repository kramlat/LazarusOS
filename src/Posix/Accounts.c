/*
 * Accounts.c - the kernel's side of the account files: System Folder:Posix Files:etc:passwd and shadow (group and gshadow sit beside
 * them for the programs that read them through POSIXLib). The files are TEXT, one account per line, as on any POSIX system.
 */
#include "Posix/Accounts.h"
#include "Posix/pwdb.h"
#include "Posix/LoginMenus.h"
#include "FS/vfs.h"
#include "MemoryMgr/MemoryManager.h"
#include "CodeFragmentManager/CFMDisk.h"
#include "Platform/x86_64/usermode.h"
#include "Finder/shutdown_check.h"
#include "Image/Wallpaper.h"
#include "SystemLog.h"
#include "Platform/Serial.h"
#include <string.h>
#include <stdio.h>

static char g_user[32] = "root";
static int  g_uid = 0;

/* One of the files of Posix Files:etc, read whole: a Ptr the caller disposes, or NULL. */
static char* ReadEtc(const char* name, uint32_t* size) {
    VRefNum v = VFS_GetBootVRef(); CatEntry d, e;
    if (!VFS_Lookup(v, 2, "System Folder", &d) || !VFS_Lookup(v, d.id, "Posix Files", &d) || !VFS_Lookup(v, d.id, "etc", &d) ||
        !VFS_Lookup(v, d.id, name, &e) || e.kind == kNodeDir) return NULL;
    VFSFile* f = VFS_OpenFile(v, e.id, false);
    if (!f) return NULL;
    uint32_t n = VFS_GetFileSize(f), got = 0;
    if (n > 65536) n = 65536;
    char* b = (char*)NewPtr(n + 1);
    if (b && (!VFS_ReadFile(f, b, n, &got))) { DisposePtr((Ptr)b); b = NULL; }
    VFS_CloseFile(f);
    if (b) { b[got] = 0; *size = got; }
    return b;
}

static bool CanLogIn(const char* shell) {
    size_t n = strlen(shell);
    return !(n >= 7 && strcmp(shell + n - 7, "nologin") == 0) && !(n >= 5 && strcmp(shell + n - 5, "false") == 0);
}

bool Accounts_LoginRequired(void) {
    uint32_t n = 0; bool need = false;
    char* sh = ReadEtc("shadow", &n);
    if (sh) {
        char line[kPwLineMax]; char* f[kPwFields];
        if (Pw_FindLine(sh, n, "root", line) && Pw_Split(line, f) >= 2 && f[1][0] == '$') need = true;
        DisposePtr((Ptr)sh);
    }
    char* pw = ReadEtc("passwd", &n);
    if (pw) {
        const char* cur = pw; char line[kPwLineMax]; char* f[kPwFields];
        while (!need && Pw_NextLine(&cur, pw + n, line))
            if (Pw_Split(line, f) >= 7 && strcmp(f[0], "root") != 0 && CanLogIn(f[6])) need = true;
        DisposePtr((Ptr)pw);
    }
    return need;
}

int Accounts_Login(const char* name, const char* password) {
    uint32_t pn = 0, sn = 0; int result = -1;
    if (!name || !*name || !password || strlen(name) > 31) return -1;
    char* pw = ReadEtc("passwd", &pn);
    char* sh = ReadEtc("shadow", &sn);
    char pl[kPwLineMax], sl[kPwLineMax]; char* pf[kPwFields]; char* sf[kPwFields];
    if (pw && sh && Pw_FindLine(pw, pn, name, pl) && Pw_Split(pl, pf) >= 7 && CanLogIn(pf[6]) &&
        Pw_FindLine(sh, sn, name, sl) && Pw_Split(sl, sf) >= 2 && Pw_Verify(sf[1], password)) {
        int uid = 0; for (const char* p = pf[2]; *p >= '0' && *p <= '9'; p++) uid = uid * 10 + (*p - '0');
        strcpy(g_user, name); g_uid = uid; result = 0;
    }
    if (pw) DisposePtr((Ptr)pw);
    if (sh) DisposePtr((Ptr)sh);
    return result;
}

static bool g_logOff;
void Accounts_RequestLogOff(void) { g_logOff = true; }
bool Accounts_TakeLogOff(void) { bool r = g_logOff; g_logOff = false; return r; }
void Accounts_EndSession(void) { strcpy(g_user, "root"); g_uid = 0; }

bool Accounts_NameOf(bool group, unsigned id, char* out, unsigned size) {
    uint32_t n = 0; bool found = false;
    char* t = ReadEtc(group ? "group" : "passwd", &n);
    if (!t) return false;
    const char* cur = t; char line[kPwLineMax]; char* f[kPwFields];
    while (!found && Pw_NextLine(&cur, t + n, line)) {
        if (Pw_Split(line, f) < 3) continue;
        unsigned v = 0; for (const char* p = f[2]; *p >= '0' && *p <= '9'; p++) v = v * 10 + (unsigned)(*p - '0');
        if (v == id && f[0][0]) { snprintf(out, size, "%s", f[0]); found = true; }
    }
    DisposePtr((Ptr)t);
    return found;
}

const char* Accounts_CurrentUser(void) { return g_user; }
int Accounts_CurrentUID(void) { return g_uid; }

/* Start System Folder:Login under the Process Manager, like the Finder: a fault starts it again, and the same fault five times or five
 * starts that fail end in the System Error dialog. False if there is no Login to start (the log says so; a machine locked out of its own
 * Login would be worse than one that is missing the program). The program's bytes stay until it is done. */
static uint8_t* g_loginCode;
static bool g_loginRunning, g_loginPassive;
static bool SpawnLogin(bool passive) {
    VRefNum v = VFS_GetBootVRef(); CatEntry d, e;
    if (!VFS_Lookup(v, 2, "System Folder", &d) || !VFS_Lookup(v, d.id, "Login", &e) || e.kind == kNodeDir) { serial_puts("LOGIN: System Folder:Login is missing; starting without it\n"); return false; }
    uint32_t size = 0;
    if (CFM_ReadFragmentFile(v, e.id, &g_loginCode, &size) != 0) { g_loginCode = NULL; serial_puts("LOGIN: cannot read Login; starting without it\n"); return false; }
    ProcessMgr_StartShellEx(g_loginCode, size, passive ? 1 : 0, "Login", 1);   /* arg 1: passive, it asks nobody and just ends */
    return true;
}

/* Login is always started. Passive (nothing to log in to: no password, no other user): it has no screen, so the wallpaper, the menus
 * and the desktop stay as they are, and it ends at once. */
bool Accounts_StartLogin(bool passive) {
    g_loginPassive = passive;
    if (!passive) {
        Wallpaper_Override("OOBE.jpg");                     /* the login screen has its own picture (if the file is there) */
        ShutdownCheck_BareDesktop();
        ShutdownCheck_Ask();                                    /* a shut down that was not proper: the dialog comes up over the login picture, before Login has a window */
        LoginMenus_Show();
    } else ShutdownCheck_Ask();
    g_loginRunning = SpawnLogin(passive);
    if (!g_loginRunning && !passive) { Wallpaper_EndOverride(); LoginMenus_Hide(); }
    return g_loginRunning;
}

bool Accounts_LoginPassive(void) { return g_loginPassive; }

bool Accounts_LoginDone(void) {
    if (!g_loginRunning) return true;
    int status;
    if (!ProcessMgr_ShellFinished(&status)) return false;
    g_loginRunning = false;
    DisposePtr((Ptr)g_loginCode); g_loginCode = NULL;
    if (!g_loginPassive) { Wallpaper_EndOverride(); LoginMenus_Hide(); }
    if (status >= 2) { serial_printf("LOGIN: Login cannot show its dialog (status %d); starting without it\n", status); return true; }
    if (g_loginPassive) { serial_puts("LOGIN: WARNING: no password is set; continuing without a login\n"); return true; }
    serial_puts("LOGIN: "); serial_puts(g_user); serial_puts(" logged in\n");
    return true;
}
