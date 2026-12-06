/*
 * MenuDefProcs.c - MBDF 0 and MDEF 0, the standard (zinc) menu definitions
 *
 * Colours are sampled from the supplied zinc mock-up. MBDF 0 paints through MenuBar_PaintBackground
 * (MenuBarSkin.c), which reads its rows from resources/appearance/zinc_menubar.png.
 */
#include "MenuManager/MenuDefProcs.h"
#include "MenuManager/MenuManager.h"

#define kStandardBarHeight 20           /* the System 7 bar the zinc art is scaled onto */

static const MBDFProc kMBDF0 = {
    0, kStandardBarHeight, MBDF0_PaintBar
};

static const MDEFProc kMDEF0 = {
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
