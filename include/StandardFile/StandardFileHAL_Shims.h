/* Declarations shared between StandardFileHAL_Shims and its users. */
#ifndef LAZARUS_STANDARDFILEHAL_SHIMS_H
#define LAZARUS_STANDARDFILEHAL_SHIMS_H

#include "SystemTypes.h"

extern short (*gListRowIconHook)(short row, const Rect* cell);


/* Shared with other source files (formerly extern copies) */
extern void StandardFile_ClearPutFormats(void);
extern short StandardFile_GetPutFormat(void);
extern void StandardFile_SetPutFormats(const char*, const char*, short);

#endif /* LAZARUS_STANDARDFILEHAL_SHIMS_H */
