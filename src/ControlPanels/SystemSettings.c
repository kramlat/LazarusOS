/* SystemSettings.c - the control panels' settings and their preferences files: 'CPST', version 1, the panel's number, then one
 * 16-bit value per setting. A setting is applied by whoever reads it (SystemSettings_Peek in an interrupt, SystemSettings_Get elsewhere). */
#include <string.h>
#include "ControlPanels/SystemSettings.h"
#include "ControlPanels/GeneralControls.h"
#include "FileManager_Internal.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"

#define kMagic 0x43505354u        /* 'CPST' */
#define kMaxSettings 12

typedef struct { short def, min, max; } Def;
typedef struct { const char* file; uint32_t creator; int count; Def s[kMaxSettings]; Boolean loaded; short val[kMaxSettings]; } Panel;

static Panel g_panel[kPanelCount] = {
    [kPanelGeneral] = { "General Controls", 0x6D697363u /* misc */, 5, {
        { 3, 0, 3 },                              /* menu blinking */
        { 30, kGCCaretFast, kGCCaretSlow },       /* insertion point interval */
        { kGCDocApp, kGCDocApp, kGCDocDocuments },
        { 1, 0, 1 },                              /* show desktop in background */
        { 0, 0, 1 } } },                          /* check disk */
    [kPanelMouse] = { "Mouse", 0x6D6F7573u /* mous */, 3, {
        { 5, 1, 10 }, { 0, 0, 1 }, { 0, 0, 1 } } },
    [kPanelKeyboard] = { "Keyboard", 0x6B796370u /* kycp */, 2, {
        { 3, 1, 4 }, { 3, 0, 4 } } },
    [kPanelDateTime] = { "Date & Time", 0x6474636Fu /* dtco */, 9, {
        { 1, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 },
        { 0, -32000, 32000 }, { 0, -1440, 1440 }, { 0, -59, 59 },
        { 0, -48, 56 }, { 0, 0, 1 } } },
};

static Boolean find(long key, Panel** p, int* i) {
    long pn = key >> 8, n = (key & 255) - 1;
    if (pn < 0 || pn >= kPanelCount || n < 0 || n >= g_panel[pn].count) return false;
    *p = &g_panel[pn]; *i = (int)n;
    return true;
}

static Boolean prefs_dir(VRefNum v, DirID* dir) {
    CatEntry sys, pr;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Preferences", &pr) || pr.kind != kNodeDir) return false;
    *dir = pr.id;
    return true;
}

static void load(Panel* p, int pn) {
    if (p->loaded) return;
    for (int i = 0; i < p->count; i++) p->val[i] = p->s[i].def;
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f;
    if (!prefs_dir(v, &pd)) return;                                  /* the volume is not up yet: try again later */
    p->loaded = true;
    if (VFS_Lookup(v, pd, p->file, &f)) {
        VFSFile* h = VFS_OpenFile(v, f.id, false);
        if (h) {
            uint8_t b[6 + kMaxSettings * 2]; uint32_t got = 0;
            if (VFS_ReadFile(h, b, sizeof b, &got) && got >= (uint32_t)(6 + p->count * 2)
                && ((uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]) == kMagic && b[4] == 1 && b[5] == pn) {
                for (int i = 0; i < p->count; i++) {
                    short x = (short)(b[6 + i * 2] << 8 | b[7 + i * 2]);
                    p->val[i] = x < p->s[i].min ? p->s[i].min : x > p->s[i].max ? p->s[i].max : x;
                }
            }
            VFS_CloseFile(h);
        }
    }
}

static void save(Panel* p, int pn) {
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f; FileID id = 0;
    if (!prefs_dir(v, &pd)) return;
    if (VFS_Lookup(v, pd, p->file, &f)) id = f.id;
    else if (!VFS_CreateFile(v, pd, p->file, FOURCC('p','r','e','f'), p->creator, &id)) return;
    VFSFile* h = VFS_OpenFile(v, id, false);
    if (!h) return;
    uint8_t b[6 + kMaxSettings * 2] = { kMagic >> 24, (kMagic >> 16) & 255, (kMagic >> 8) & 255, kMagic & 255, 1, (uint8_t)pn };
    for (int i = 0; i < p->count; i++) { b[6 + i * 2] = (uint8_t)((unsigned short)p->val[i] >> 8); b[7 + i * 2] = (uint8_t)p->val[i]; }
    uint32_t put = 0;
    VFS_WriteFile(h, b, (uint32_t)(6 + p->count * 2), &put);
    VFS_SetFileSize(h, (uint32_t)(6 + p->count * 2));
    VFS_CloseFile(h);
}

long SystemSettings_Get(long key) {
    Panel* p; int i;
    if (!find(key, &p, &i)) return -1;
    load(p, (int)(key >> 8));
    return p->val[i];
}

long SystemSettings_Set(long key, long value) {
    Panel* p; int i;
    if (!find(key, &p, &i)) return -1;
    load(p, (int)(key >> 8));
    p->val[i] = (short)(value < p->s[i].min ? p->s[i].min : value > p->s[i].max ? p->s[i].max : value);
    save(p, (int)(key >> 8));
    return p->val[i];
}

void SystemSettings_Apply(void) {
    for (int pn = 0; pn < kPanelCount; pn++) load(&g_panel[pn], pn);
}

long SystemSettings_Peek(long key) {
    Panel* p; int i;
    if (!find(key, &p, &i)) return -1;
    return p->loaded ? p->val[i] : p->s[i].def;
}

/* The offset from the hardware clock, in seconds. */
static long clock_offset(void) {
    return SystemSettings_Peek(kClockOffsetDays) * 86400L + SystemSettings_Peek(kClockOffsetMinutes) * 60L + SystemSettings_Peek(kClockOffsetSeconds);
}

UInt32 SystemClock_Now(void) {
    long off = clock_offset();
    UInt32 hw = DateTime_Current();
    return off < 0 && (UInt32)-off > hw ? 0 : hw + (UInt32)off;
}

void SystemClock_Set(UInt32 secs) {
    long off = (long)((int64_t)secs - (int64_t)DateTime_Current());
    SystemSettings_Set(kClockOffsetDays, off / 86400);
    off %= 86400;
    SystemSettings_Set(kClockOffsetMinutes, off / 60);
    SystemSettings_Set(kClockOffsetSeconds, off % 60);
}
