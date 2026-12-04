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

/* Opens (or brings forward) the suitcase window for a font family by name. False if no such family. */
bool FontSuitcase_Open(const char* familyName);

/* Event hook for the suitcase windows; true if the event was theirs. */
Boolean FontSuitcase_HandleEvent(EventRecord* event);
#endif
