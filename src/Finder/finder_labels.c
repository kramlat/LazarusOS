/* finder_labels.c - label names and colours (see FinderLabels.h). */
#include "Finder/FinderLabels.h"
#include <string.h>
#include "SystemTypes.h"
#include "ResourceMgr/ResourceMgr.h"
#include "MemoryMgr/MemoryManager.h"
#include "ColorManager.h"

extern void serial_puts(const char* s);
extern void GetIndString(StringPtr theString, SInt16 strListID, SInt16 index);

static const uint32_t kDefaultColors[kFinderLabelCount] = {
    0x00000000u,                                   /* None */
    0xFFFF8000u,   /* Essential  orange */
    0xFFE01010u,   /* Hot        red */
    0xFFF0188Cu,   /* In Progress pink */
    0xFF10A8F0u,   /* Cool       cyan */
    0xFF1818D8u,   /* Personal   blue */
    0xFF107018u,   /* Project 1  green */
    0xFF6A3A10u,   /* Project 2  brown */
};
static const char* const kFallbackNames[kFinderLabelCount] = {
    "None", "Essential", "Hot", "In Progress", "Cool", "Personal", "Project 1", "Project 2"
};

static char g_defaultNames[kFinderLabelCount][kFinderLabelNameMax + 1];
static char g_names[kFinderLabelCount][kFinderLabelNameMax + 1];
static uint32_t g_colors[kFinderLabelCount];
static bool g_ready;
void FinderLabel_SyncToResources(void);
static void (*g_hook)(void);

static void ensure(void) {
    if (g_ready) return;
    for (int i = 0; i < kFinderLabelCount; i++) {
        strncpy(g_defaultNames[i], kFallbackNames[i], kFinderLabelNameMax);
        strcpy(g_names[i], g_defaultNames[i]);
        g_colors[i] = kDefaultColors[i];
    }
    g_ready = true;
}

void FinderLabel_InitDefaults(const char* const names[kFinderLabelCount]) {
    ensure();
    for (int i = 0; i < kFinderLabelCount; i++) {
        if (!names[i] || !names[i][0]) continue;
        int custom = strcmp(g_names[i], g_defaultNames[i]) != 0;     /* keep a name the user already changed */
        strncpy(g_defaultNames[i], names[i], kFinderLabelNameMax); g_defaultNames[i][kFinderLabelNameMax] = 0;
        if (!custom) strcpy(g_names[i], g_defaultNames[i]);
    }
}

const char* FinderLabel_Name(int l) { ensure(); return (l >= 0 && l < kFinderLabelCount) ? g_names[l] : ""; }
uint32_t FinderLabel_Color(int l) { ensure(); return (l >= 0 && l < kFinderLabelCount) ? g_colors[l] : 0; }
const char* FinderLabel_DefaultName(int l) { ensure(); return (l >= 0 && l < kFinderLabelCount) ? g_defaultNames[l] : ""; }
uint32_t FinderLabel_DefaultColor(int l) { return (l >= 0 && l < kFinderLabelCount) ? kDefaultColors[l] : 0; }

void FinderLabel_SetChangedHook(void (*hook)(void)) { g_hook = hook; }

void FinderLabel_Set(int l, const char* name, uint32_t argb) {
    ensure();
    if (l < 1 || l >= kFinderLabelCount) return;
    if (name) { strncpy(g_names[l], name, kFinderLabelNameMax); g_names[l][kFinderLabelNameMax] = 0; }
    if (argb) g_colors[l] = argb | 0xFF000000u;
    FinderLabel_SyncToResources();
    if (g_hook) g_hook();
}

void FinderLabel_ResetAll(void) {
    ensure();
    for (int i = 1; i < kFinderLabelCount; i++) { strcpy(g_names[i], g_defaultNames[i]); g_colors[i] = kDefaultColors[i]; }
    FinderLabel_SyncToResources();
    if (g_hook) g_hook();
}

/* ---- the System file's STR# / clut -16505 ---- */
#define kSTRListType 0x53545223u        /* 'STR#' */
#define kClutType    0x636C7574u        /* 'clut' */

void FinderLabel_LoadFromResources(void) {
    ensure();
    Handle clut = GetResource(kClutType, kFinderLabelsResID);
    int got = 0;
    for (int i = 1; i < kFinderLabelCount; i++) {
        Str255 ps; ps[0] = 0;
        GetIndString(ps, kFinderLabelsResID, (SInt16)i);
        if (ps[0]) { int n = ps[0] > kFinderLabelNameMax ? kFinderLabelNameMax : ps[0]; memcpy(g_names[i], &ps[1], (size_t)n); g_names[i][n] = 0; got++; }
        if (clut && GetHandleSize(clut) >= 8 + 8 * 7) {
            const uint8_t* e = (const uint8_t*)*clut + 8 + 8 * (i - 1);          /* ColorSpec: value, r, g, b (16-bit) */
            g_colors[i] = 0xFF000000u | (uint32_t)e[2] << 16 | (uint32_t)e[4] << 8 | e[6];
        }
    }
    serial_puts(got ? "[Labels] names and colours loaded from the System file (STR#/clut -16505)\n"
                    : "[Labels] no label resources in the System file; using defaults\n");
}

/* Rebuilds the two resources from the model so the System resource file always holds the current set. */
void FinderLabel_SyncToResources(void) {
    ensure();
    uint8_t buf[2 + 7 * (kFinderLabelNameMax + 1)]; size_t n = 0;
    buf[n++] = 0; buf[n++] = 7;
    for (int i = 1; i < kFinderLabelCount; i++) {
        size_t l = strlen(g_names[i]); buf[n++] = (uint8_t)l; memcpy(buf + n, g_names[i], l); n += l;
    }
    Handle h = GetResource(kSTRListType, kFinderLabelsResID);
    if (!h) { h = NewHandle((Size)n); if (!h) return; AddResource(h, kSTRListType, kFinderLabelsResID, (ConstStr255Param)"\0"); }
    else SetHandleSize(h, (Size)n);
    memcpy(*h, buf, n);
    ChangedResource(h);

    uint8_t clut[8 + 8 * 7];
    memset(clut, 0, sizeof clut); clut[6] = 0; clut[7] = 6;                        /* ctSize = entries - 1 */
    for (int i = 1; i < kFinderLabelCount; i++) {
        uint8_t* e = clut + 8 + 8 * (i - 1);
        e[1] = (uint8_t)(i - 1);
        e[2] = e[3] = (uint8_t)(g_colors[i] >> 16); e[4] = e[5] = (uint8_t)(g_colors[i] >> 8); e[6] = e[7] = (uint8_t)g_colors[i];
    }
    Handle c = GetResource(kClutType, kFinderLabelsResID);
    if (!c) { c = NewHandle((Size)sizeof clut); if (!c) return; AddResource(c, kClutType, kFinderLabelsResID, (ConstStr255Param)"\0"); }
    else SetHandleSize(c, (Size)sizeof clut);
    memcpy(*c, clut, sizeof clut);
    ChangedResource(c);
}
