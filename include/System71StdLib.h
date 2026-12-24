/* System71StdLib.h - DEPRECATED. Everything that was declared here now lives in the header that owns it; this file only includes them,
 * so the code that still includes it keeps building. Include the one you need instead:
 *
 *   <string.h> <stdlib.h> <stdio.h> <ctype.h>   the C library (asprintf, vasprintf and gets are in stdio.h) (the kernel's own: System71StdLib.c; ring-3 programs use POSIXLib)
 *   "PosixCompat.h"                              the POSIX calls, until the code that wants them has moved to POSIXLib
 *   "SystemLog.h"                                log levels, modules, serial_logf
 *   "Platform/Serial.h"                          the serial console
 *   "TextUtils.h", "ToolUtils.h"                 Carbon's: Pascal strings and PSTR; HiWord, LoWord, LongMul, BlockMoveData (ring-3: CarbonLib)
 *   "Platform/KernelUtils.h"                     SwapInt16/32, min/max/clamp, P2UL, udiv64
 *   "Platform/Runtime.h"                         __stack_chk_fail
 *
 * New code must not include this file. It goes when the last includer has moved (scripts/lint.pl counts them). */
#ifndef SYSTEM71_STDLIB_H
#define SYSTEM71_STDLIB_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "SystemTypes.h"
#include "PosixCompat.h"
#include "SystemLog.h"
#include "Platform/Serial.h"
#include "TextUtils.h"
#include "ToolUtils.h"
#include "Platform/KernelUtils.h"
#include "Platform/Runtime.h"

#endif /* SYSTEM71_STDLIB_H */
