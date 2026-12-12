/* suitcase.h - what a suitcase window shows: the resources in a file's resource fork that are safe to add and remove while the
 * system is running. It is an allowlist: a type that is not named here is invisible and untouchable, so a new kind of system
 * resource is hidden until someone decides otherwise. Works on any resource fork, including the System file of an older Mac OS. */
#ifndef INCLUDE_FINDER_SUITCASE_H
#define INCLUDE_FINDER_SUITCASE_H

#include <stdbool.h>
#include <stdint.h>
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define kSuitcaseDirTag 0x50000000u        /* a suitcase window's directory ID: this tag | the file's ID (the Finder lists it as virtual items) */

typedef struct { uint32_t type; int16_t id; uint8_t attrs; char name[32]; } SuitcaseItem;   /* name: the resource's own, else "type id" */

/* True for the resource types a suitcase shows: sounds and keyboard layouts. Fonts are not here - they belong in FFIL suitcases.
 * Desk accessories (DRVR) are decided per resource by Suitcase_IsDeskAccessory. */
bool Suitcase_TypeIsSafe(uint32_t type);
/* A DRVR is a desk accessory - and so on the list - only if it is not protected, its name does not start with '.', and its ID is 12..31. */
bool Suitcase_IsDeskAccessory(int16_t id, uint8_t attrs, const char* name);

/* The safe resources of the file's resource fork, at most max; the number found (0 for a file with no resource fork). */
int Suitcase_List(VRefNum vref, FileID file, SuitcaseItem* out, int max);

#ifdef __cplusplus
}
#endif
#endif
