/* The first ring-3 program: a fragment run in its own address space, written against the classic Toolbox names.
 * user_main(mode):
 *   0 - say hello through DebugStr, read TickCount, and exit with status 7 (LZExit)
 *   1 - read kernel memory (higher half): must fault
 *   2 - read the kernel's low identity map: must fault
 *   3 - write to the read-only system page: must fault
 *   4 - pass the kernel a bad pointer: DebugStr must refuse it, not crash the kernel
 */
#include "SystemTypes.h"

extern void   ExitToShell(void);
extern void   LZExit(int status);
extern void   DebugStr(ConstStr255Param s);
extern UInt32 TickCount(void);

static const unsigned char hello[] = "\x18USER: hello from ring 3\n";

int user_main(long mode) {
    switch (mode) {
        case 0: { DebugStr((ConstStr255Param)hello); UInt32 t = TickCount(); (void)t; LZExit(7); }
        case 1: return (int)*(volatile long*)0xFFFFFFFF82000000ull;
        case 2: return (int)*(volatile long*)0x10000ull;
        case 3: *(volatile char*)0x8000000000ull = 1; return 0;
        case 4: DebugStr((ConstStr255Param)0xFFFFFFFF82000000ull); LZExit(9);
    }
    ExitToShell();
    return 0;
}
