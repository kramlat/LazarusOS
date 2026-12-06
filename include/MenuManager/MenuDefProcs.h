/*
 * MenuDefProcs.h - LazarusOS's own menu definitions: MBDF (menu bar) and MDEF (pull-down menu)
 *
 * The classic Menu Manager asks a definition procedure to draw its menus: the MBDF the bar, the MDEF each
 * pull-down. Mac OS 8.5 folded the Appearance Manager's versions into the System itself, and so do we - there is
 * no separate extension, only one set whose resource IDs are the System's own (MBDF 0, MDEF 0).
 *
 * These are original, native definitions drawn from the supplied "zinc" art (resources/appearance/zinc_menubar.png
 * and app_menu_mockup.png); none of Apple's code is used. A definition is a small table - what it looks like and
 * how it paints - and the managers draw through whichever one is current, so a different look is a different
 * table, not a change to the managers.
 */
#ifndef MENU_DEF_PROCS_H
#define MENU_DEF_PROCS_H

#include "SystemTypes.h"

/* MBDF: the menu bar's definition. */
typedef struct MBDFProc {
    SInt16 id;                              /* MBDF resource ID this stands for */
    SInt16 height;                          /* bar height in pixels */
    void (*paintBar)(const Rect* r);        /* paint the part of `r` lying on the bar */
} MBDFProc;

/* MDEF: a pull-down menu's definition - its palette and metrics. */
typedef struct MDEFProc {
    SInt16 id;                              /* MDEF resource ID this stands for */
    UInt32 face;                            /* menu face (0xAARRGGBB) */
    UInt32 ruleDark, ruleLight;             /* the two tones of a separator line */
    UInt32 shadow;                          /* drop shadow down the right and bottom */
    UInt32 hilite;                          /* chosen-item background */
    SInt16 shadowSize;                      /* drop shadow thickness in pixels */
} MDEFProc;

/* MBDF 0's paint routine (MenuBarSkin.c); other code paints the bar through MenuBar_PaintBackground. */
void MBDF0_PaintBar(const Rect* r);

/* The definition for a resource ID. Unknown IDs get the standard one (ID 0), as a missing defproc would. */
const MBDFProc* MBDF_Get(SInt16 id);
const MDEFProc* MDEF_Get(SInt16 id);

/* The definitions the Menu Manager is drawing with (ID 0 until something selects another). */
const MBDFProc* MBDF_Current(void);
const MDEFProc* MDEF_Current(void);
void MenuDef_Select(SInt16 mbdfID, SInt16 mdefID);

/* Read MBDF 0 and MDEF 0 from the System file (needs the Resource Manager). A missing or malformed record leaves
 * the built-in value for that definition. Returns how many of the two were taken from the file (0-2). */
int MenuDef_LoadFromSystem(void);

#endif /* MENU_DEF_PROCS_H */
