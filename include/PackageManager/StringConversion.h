/* Declarations shared between StringConversion and its users. */
#ifndef LAZARUS_STRINGCONVERSION_H
#define LAZARUS_STRINGCONVERSION_H

#include "SystemTypes.h"

extern void NumToString(SInt32 theNum, char *theString);
extern void StringToNum(const char *theString, SInt32 *theNum);

#endif /* LAZARUS_STRINGCONVERSION_H */
