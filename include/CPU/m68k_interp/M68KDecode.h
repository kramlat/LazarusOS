/* Declarations shared between M68KDecode and its users. */
#ifndef LAZARUS_M68KDECODE_H
#define LAZARUS_M68KDECODE_H

#include "CPU/M68KOpcodes.h"
#include "SystemTypes.h"

extern UInt32 M68K_EA_ComputeAddress(M68KAddressSpace* as, UInt8 mode, UInt8 reg, M68KSize size);
extern UInt32 M68K_EA_Read(M68KAddressSpace* as, UInt8 mode, UInt8 reg, M68KSize size);
extern void M68K_EA_Write(M68KAddressSpace* as, UInt8 mode, UInt8 reg, M68KSize size, UInt32 value);
extern UInt16 M68K_Fetch16(M68KAddressSpace* as);
extern UInt32 M68K_Fetch32(M68KAddressSpace* as);
extern UInt16 M68K_Read16(M68KAddressSpace* as, UInt32 addr);
extern UInt32 M68K_Read32(M68KAddressSpace* as, UInt32 addr);
extern UInt8 M68K_Read8(M68KAddressSpace* as, UInt32 addr);

#endif /* LAZARUS_M68KDECODE_H */
