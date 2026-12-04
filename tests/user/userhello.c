/* The first ring-3 program: a fragment run in its own address space, written against the classic Toolbox names.
 * user_main(mode):
 *   0 - say hello through DebugStr, read TickCount, and exit with status 7 (LZExit)
 *   1 - read kernel memory (higher half): must fault
 *   2 - read the kernel's low identity map: must fault
 *   3 - write to the read-only system page: must fault
 *   4 - pass the kernel a bad pointer: DebugStr must refuse it, not crash the kernel
 *   5 - run code from the stack (no-execute): must fault
 *   6 - write into the program's own code (read-only): must fault
 *   7 - write into constant data (read-only): must fault
 *   8 - write to the stack and data, then exit 3: ordinary writes must work
 *   100+n - a spinner: busy-waits on TickCount (never yielding) and prints the letter A+n, three times, then exits
 */
#include "SystemTypes.h"

extern void   ExitToShell(void);
extern void   LZExit(int status);
extern void   DebugStr(ConstStr255Param s);
extern UInt32 TickCount(void);

static int counter;                                  /* .bss */
static int table[4] = { 1, 2, 3, 4 };                /* .data */
static const unsigned char hello[] = "\x18USER: hello from ring 3\n";

static int spinner(long n) {
    unsigned char msg[3] = { 2, (unsigned char)('A' + n), '\n' };
    for (int round = 0; round < 3; round++) {
        UInt32 t0 = TickCount();
        while (TickCount() - t0 < 12) { }                /* a busy wait: only the timer can take the CPU from this */
        DebugStr((ConstStr255Param)msg);
    }
    return 0;
}

int user_main(long mode) {
    if (mode >= 100) return spinner(mode - 100);
    switch (mode) {
        case 0: { DebugStr((ConstStr255Param)hello); UInt32 t = TickCount(); (void)t; LZExit(7); }
        case 1: return (int)*(volatile long*)0xFFFFFFFF82000000ull;
        case 2: return (int)*(volatile long*)0x10000ull;
        case 3: *(volatile char*)0x8000000000ull = 1; return 0;
        case 4: DebugStr((ConstStr255Param)0xFFFFFFFF82000000ull); LZExit(9);
        case 5: { volatile unsigned char code[1] = { 0xC3 }; ((void (*)(void))code)(); return 0; }
        case 6: *(volatile unsigned char*)user_main = 0x90; return 0;
        case 7: *(volatile unsigned char*)hello = 0x90; return 0;
        case 8: { volatile int local[64]; for (int i = 0; i < 64; i++) local[i] = i; counter += local[63]; table[2] += counter; LZExit(table[2] - 63); }
    }
    ExitToShell();
    return 0;
}
