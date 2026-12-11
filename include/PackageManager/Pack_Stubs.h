/* Declarations shared between Pack_Stubs and its users. */
#ifndef LAZARUS_PACK_STUBS_H
#define LAZARUS_PACK_STUBS_H

#include "SystemTypes.h"

extern OSErr Pack10_Dispatch(short selector, void* params); /* Edition Manager (stub) */
extern OSErr Pack12_Dispatch(short selector, void* params); /* Dictionary Manager (stub) */
extern OSErr Pack13_Dispatch(short selector, void* params); /* PPC Toolbox (stub) */
extern OSErr Pack14_Dispatch(short selector, void* params); /* Help Manager (stub) */
extern OSErr Pack15_Dispatch(short selector, void* params); /* Picture Utilities (stub) */
extern OSErr Pack8_Dispatch(short selector, void* params);  /* Apple Events (stub) */

#endif /* LAZARUS_PACK_STUBS_H */
