/* font_suitcase.h - font suitcases: files of type 'FFIL' (creator 'DMOV').
 *
 * Opening one shows a window with the family's name and a sample at several sizes, drawn
 * with the family itself. The fonts live in the Toolbox ROM; the suitcase files in
 * System Folder:Fonts are how the user finds and opens them. */
#ifndef FONT_SUITCASE_H
#define FONT_SUITCASE_H
#include "SystemTypes.h"
#include <stdbool.h>
#include <stdint.h>

#define kFontSuitcaseType    0x4646494Cu   /* 'FFIL' */
#define kFontSuitcaseCreator 0x444D4F56u   /* 'DMOV' */

/* A suitcase opens as a Finder window whose contents are virtual: one 'tfil' item per style
 * the family has. Such a window's directory ID is kFontSuitcaseDirBase + the font ID. */
#define kFontSuitcaseDirBase 0x40000000u

/* Font ID for a family name ("System" = 0). False if there is no such family. */
bool FontSuitcase_FontID(const char* familyName, short* fontID);

typedef struct { char name[40]; unsigned styleMask; } FontSuitcaseEntry;   /* styleMask: 1 = bold, 2 = italic */

/* The styles a suitcase holds, as item names ("Liberation Mono", "Liberation Mono Bold", ...). */
int FontSuitcase_ListStyles(short fontID, FontSuitcaseEntry* out, int max);

/* Shows the sample window for a family ("Liberation Mono") or one of its styles
 * ("Liberation Mono Bold"). False if no such family. */
bool FontSuitcase_Open(const char* familyName);

/* Event hook for the suitcase windows; true if the event was theirs. */
Boolean FontSuitcase_HandleEvent(EventRecord* event);
#endif
