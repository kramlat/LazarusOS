/* desktop_db.h - the Desktop Database: (creator, file type) -> icon family, filled from files' own BNDL/FREF resources */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "Finder/Icon/icon_types.h"

bool DT_Lookup(uint32_t creator, uint32_t type, const IconFamily** out);                 /* the icon the database holds for this pair */
bool DT_Register(int16_t vref, uint32_t fileID, uint32_t type, uint32_t creator);        /* read a file's bundle into the database (once per pair) */
bool DT_CanCarryBundle(uint32_t type);                                                   /* APPL, INIT, APPC, cdev, appe, GBLY */
void DT_Purge(void);
bool DT_RegisterDocument(uint32_t type, uint32_t creator);                               /* a document type's icon, from its application's bundle */
void DT_Rebuild(int16_t vref);                                                           /* purge, then crawl the volume (0 = the boot volume) */
bool DT_FindApplication(uint32_t creator, int16_t* vref, uint32_t* fileID);                 /* the application the database holds for a creator code (never one in the Trash) */
