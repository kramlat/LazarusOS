/*
 * MenuDefProcs.c - MBDF 0 and MDEF 0, the standard (zinc) menu definitions
 *
 * Colours are sampled from the supplied zinc mock-up. MBDF 0 paints through MenuBar_PaintBackground
 * (MenuBarSkin.c), which reads its rows from resources/appearance/zinc_menubar.png.
 */
#include "MenuManager/MenuDefProcs.h"
#include "MenuManager/MenuManager.h"
#include "ResourceMgr/ResourceMgr.h"

extern void serial_puts(const char* s);

#define kRecordVersion 1

#define kStandardBarHeight 20           /* the System 7 bar the zinc art is scaled onto */

static MBDFProc kMBDF0 = {
    0, kStandardBarHeight, MBDF0_PaintBar
};

static MDEFProc kMDEF0 = {
    0,
    0xFFD6D6D6u,                        /* face */
    0xFF9A9A9Au, 0xFFF2F2F2u,           /* separator: dark over light */
    0xFF434343u,                        /* shadow */
    0xFF7E43FFu,                        /* selection: purple, from the mock-up (a fixed choice for now) */
    3                                   /* shadow thickness */
};

static const MBDFProc* g_mbdf = &kMBDF0;
static const MDEFProc* g_mdef = &kMDEF0;

const MBDFProc* MBDF_Get(SInt16 id) { (void)id; return &kMBDF0; }   /* only ID 0 exists so far */
const MDEFProc* MDEF_Get(SInt16 id) { (void)id; return &kMDEF0; }

const MBDFProc* MBDF_Current(void) { return g_mbdf; }
const MDEFProc* MDEF_Current(void) { return g_mdef; }

void MenuDef_Select(SInt16 mbdfID, SInt16 mdefID) {
    g_mbdf = MBDF_Get(mbdfID);
    g_mdef = MDEF_Get(mdefID);
}

/* ---- the System file's records -------------------------------------------------------------------------------------
 * MBDF 0: int16 version, int16 bar height.  MDEF 0: int16 version, int16 shadow, five 0xAARRGGBB colours
 * (face, rule dark, rule light, shadow, selection). Big-endian; see scripts/mkmenudef.pl. */
static UInt16 be16(const unsigned char* p) { return (UInt16)((p[0] << 8) | p[1]); }
static UInt32 be32(const unsigned char* p) {
    return ((UInt32)p[0] << 24) | ((UInt32)p[1] << 16) | ((UInt32)p[2] << 8) | p[3];
}

int MenuDef_LoadFromSystem(void) {
    int taken = 0;

    Handle h = GetResource(FOURCC('M','B','D','F'), 0);
    if (h && *h && GetResourceSizeOnDisk(h) >= 4) {
        const unsigned char* d = (const unsigned char*)*h;
        SInt16 height = (SInt16)be16(d + 2);
        if (be16(d) == kRecordVersion && height >= 12 && height <= 64) {
            kMBDF0.height = height;
            taken++;
        } else {
            serial_puts("[MenuDef] MBDF 0 is not a valid record; built-in bar kept\n");
        }
    }

    h = GetResource(FOURCC('M','D','E','F'), 0);
    if (h && *h && GetResourceSizeOnDisk(h) >= 24) {
        const unsigned char* d = (const unsigned char*)*h;
        SInt16 thickness = (SInt16)be16(d + 2);
        if (be16(d) == kRecordVersion && thickness >= 0 && thickness <= 8) {
            kMDEF0.shadowSize = thickness;
            kMDEF0.face      = be32(d + 4);
            kMDEF0.ruleDark  = be32(d + 8);
            kMDEF0.ruleLight = be32(d + 12);
            kMDEF0.shadow    = be32(d + 16);
            kMDEF0.hilite    = be32(d + 20);
            taken++;
        } else {
            serial_puts("[MenuDef] MDEF 0 is not a valid record; built-in menu look kept\n");
        }
    }

    serial_puts(taken == 2 ? "[MenuDef] MBDF 0 and MDEF 0 loaded from the System file\n"
                           : "[MenuDef] using built-in menu definitions (System file records missing)\n");
    return taken;
}
