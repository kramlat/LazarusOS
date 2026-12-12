/* suitcase.h - what a suitcase holds, and what may be put into one.
 *
 * Every resource falls in one class, and every kind of suitcase takes some classes:
 *
 *   zsys / ZSYS  the System file (any version)   takes: other (sounds, keyboard layouts ...)    shows desk accessories it already has, to take out
 *   FFIL         a font suitcase                  takes: fonts
 *   dfil         a desk accessory suitcase        takes: desk accessories
 *   suit         the catch-all                    takes: other
 *
 * System-class resources (INIT, CODE, cfrg, protected drivers, DSAT, boot ...) are in no suitcase's list and can never be moved:
 * it is an allowlist, so a new kind of system resource is hidden until someone decides otherwise. One function, Suitcase_Decide,
 * answers "may this go there?" for the icon drop, the window drop and spring-loading alike. */
#ifndef INCLUDE_FINDER_SUITCASE_H
#define INCLUDE_FINDER_SUITCASE_H

#include <stdbool.h>
#include <stdint.h>
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define kSuitcaseDirTag 0x50000000u        /* a suitcase window's directory ID: this tag | the file's ID (the Finder lists it as virtual items) */

typedef enum { kClassSystem, kClassFont, kClassDA, kClassOther } SuitcaseClass;
typedef enum { kDestNone, kDestSystem, kDestFont, kDestDA, kDestSuit } SuitcaseDest;
typedef enum { kDropAccept, kDropRenumber, kDropRefuse } SuitcaseDecision;

typedef struct { uint32_t type; int16_t id; uint8_t attrs; char name[32]; } SuitcaseItem;   /* name: the resource's own, else "type id" */

/* The class of a resource. A DRVR is a desk accessory only if it is not protected, its name does not start with '.', and its ID is 12..31. */
SuitcaseClass Suitcase_ClassOf(uint32_t type, int16_t id, uint8_t attrs, const char* name);
/* The kind of suitcase a file of this type is (kDestNone for anything else). */
SuitcaseDest Suitcase_DestOfFileType(uint32_t fileType);
/* Whether a suitcase of this kind lists resources of this class (the System file lists the desk accessories it already has). */
bool Suitcase_Lists(SuitcaseDest dest, SuitcaseClass cls);

/* May a resource of this class go into this kind of suitcase? idTaken: the suitcase already has that type and ID. When refused,
 * *message says why and where it belongs (a string with static lifetime). */
SuitcaseDecision Suitcase_Decide(SuitcaseDest dest, SuitcaseClass cls, bool idTaken, const char** message);

/* The resources of the file's resource fork that a suitcase of this kind lists, at most max; the number found (0 for a file with no resource fork). */
int Suitcase_List(VRefNum vref, FileID file, SuitcaseDest dest, SuitcaseItem* out, int max);

#ifdef __cplusplus
}
#endif
#endif
