/* ToolUtils.h - Carbon's ToolUtils.h: HiWord, LoWord, LongMul, and Memory.h's BlockMoveData. Ring-3 programs get the calls from CarbonLib.
 * (Moved out of System71StdLib.h.) */
#ifndef TOOLUTILS_H
#define TOOLUTILS_H
#include <stdint.h>
#include "SystemTypes.h"

#ifndef HiWord
SInt16 HiWord(SInt32 x);
#endif
#ifndef LoWord
SInt16 LoWord(SInt32 x);
#endif
void LongMul(SInt32 a, SInt32 b, wide* result);
void BlockMoveData(const void* srcPtr, void* destPtr, Size byteCount);

#endif /* TOOLUTILS_H */
