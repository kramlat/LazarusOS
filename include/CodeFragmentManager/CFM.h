/* Declarations shared between CFM and its users. */
#ifndef LAZARUS_CFM_H
#define LAZARUS_CFM_H

#include "SystemTypes.h"

extern int FindSymbol(int, const char*, void**, unsigned char*);
extern int GetSharedLibrary(const char*, unsigned, unsigned, int*, void**, char*);

#endif /* LAZARUS_CFM_H */
