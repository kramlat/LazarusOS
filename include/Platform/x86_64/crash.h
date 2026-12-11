/* Declarations shared between crash and its users. */
#ifndef LAZARUS_CRASH_H
#define LAZARUS_CRASH_H

#include "SystemTypes.h"

extern const LoaderServices *g_loader_services;


/* Shared with other source files (formerly extern copies) */
extern void SysError_SetDSAT(const void* data, uint32_t size);
extern void SysError_SystemUp(void);

#endif /* LAZARUS_CRASH_H */
