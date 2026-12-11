/* Declarations shared between M68KBackend and its users. */
#ifndef LAZARUS_M68KBACKEND_H
#define LAZARUS_M68KBACKEND_H

#include "SystemTypes.h"

extern void* M68K_GetPage(M68KAddressSpace* as, UInt32 addr, Boolean allocate);
extern void M68K_Write16(M68KAddressSpace* as, UInt32 addr, UInt16 value);
extern void M68K_Write32(M68KAddressSpace* as, UInt32 addr, UInt32 value);
extern void M68K_Write8(M68KAddressSpace* as, UInt32 addr, UInt8 value);

#endif /* LAZARUS_M68KBACKEND_H */
