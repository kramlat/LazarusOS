/* suitcase_ops.h - moving resources between suitcases, and out of one into a new file in a folder.
 *
 * The System file the system is running from (the blessed one) is read and written through the Resource Manager, which owns its
 * fork; every other suitcase - another System file, a font, desk accessory or catch-all suitcase - is edited as a file (resfork_edit.h).
 * Resources taken out of the blessed System are moved; out of any other System file they are copied (it is not the one in use, so
 * it is only a suitcase). Everything that decides what may go where is Suitcase_Decide. */
#ifndef INCLUDE_FINDER_SUITCASE_OPS_H
#define INCLUDE_FINDER_SUITCASE_OPS_H

#include <stdbool.h>
#include "Finder/suitcase.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int accepted;                  /* put in as they were */
    int renumbered;                /* put in under a new ID because theirs was taken */
    int refused;
    const char* message;           /* why the first one was refused (static string), else NULL */
} SuitcaseReport;

/* Whether this file is the System file the system is running from. */
bool Suitcase_IsBlessed(VRefNum vref, FileID file);

/* Puts the chosen resources of one suitcase into another. move: take them out of the source afterwards (done only where allowed). */
int Suitcase_Transfer(VRefNum srcVref, FileID srcFile, SuitcaseDest srcDest, const SuitcaseItem* sel, int n,
                      VRefNum dstVref, FileID dstFile, SuitcaseDest dstDest, bool move, SuitcaseReport* report);

/* Takes the chosen resources out into new files in a folder: a 'suit' suitcase for sounds and the like, a 'dfil' one for desk accessories
 * (named for the resource, or "Suitcase" for several). Returns how many went out. */
int Suitcase_ExtractTo(VRefNum srcVref, FileID srcFile, SuitcaseDest srcDest, const SuitcaseItem* sel, int n,
                       VRefNum dstVref, DirID dstDir, bool move, SuitcaseReport* report);

/* Takes the chosen resources out of a suitcase (where that is allowed: trash). Returns how many went. */
int Suitcase_Remove(VRefNum vref, FileID file, SuitcaseDest dest, const SuitcaseItem* sel, int n);

#ifdef __cplusplus
}
#endif
#endif
