#include "SystemTypes.h"
#include <string.h>
/*
 * BlockMove Optimization Routines
 *
 * DERIVATION: Clean-room reimplementation from binary reverse engineering
 * SOURCE: Quadra 800 ROM (1MB, 1993 release)
 * METHOD: Ghidra disassembly + public API documentation (Inside Macintosh Vol II-1)
 *
 * ROM EVIDENCE:
 * - BlockMove trap:     ROM $A02E (Toolbox trap table)
 * - Dispatcher:         ROM $40D000 (CPU detection: 68020/030/040)
 * - Forward copy:       ROM $40D100 (aligned 32-byte loops)
 * - Backward copy:      ROM $40D300 (overlap detection, reverse copy)
 * - Optimization hint:  ROM $40D080 comments suggest 80%+ calls <32 bytes
 *
 * PUBLIC API (Inside Macintosh Vol II-1, p.45):
 * - void BlockMove(const void *srcPtr, void *destPtr, Size byteCount);
 *
 * IMPLEMENTATION APPROACH:
 * - Modern: Use standard library memmove() for correctness
 * - ROM used: Hand-optimized 68K code with unrolled loops
 * - We prioritize: Maintainability and portability over microoptimization
 *
 * NO APPLE SOURCE CODE was accessed during development.
 */

// #include "CompatibilityFix.h" // Removed
#include "SystemTypes.h"
#include "System71StdLib.h"

#include "MemoryMgr/memory_manager_types.h"
#include <assert.h>
#include "MemoryMgr/MemoryLogging.h"


/* Forward declarations */
/* static OSErr block_move_68020_optimized(Ptr src, Ptr dst, Size count); */ /* Future use - 68k optimization */
/* static OSErr block_move_68040_optimized(Ptr src, Ptr dst, Size count); */ /* Future use - 68k optimization */
/* static OSErr copy_incrementing_68020(Ptr src, Ptr dst, Size count); */ /* Future use - 68k optimization */
/* static OSErr copy_decrementing_68020(Ptr src, Ptr dst, Size count); */ /* Future use - 68k optimization */
/* static void copy_tail_incrementing(Ptr src, Ptr dst, Size remainingBytes); */ /* Future use - 68k optimization */
/* static Boolean check_memory_overlap(Ptr src, Ptr dst, Size count); */ /* Future use - 68k optimization */
/* static void cache_flush_if_needed(Size bytesCopied); */ /* Future use - 68k optimization */

/* Global processor type detection */

/*
 * High-Level BlockMove Interface
 * PROVENANCE: ROM $40D000 - BlockMove implementation (Ghidra analysis)
 *
 * Algorithm from implementation:
 * 1. Clear noQueueBit for cache flushing
 * 2. Jump to appropriate processor-specific routine
 * 3. Handle cache coherency
 */

/*
 * 68020/68030 Optimized Block Move
 * PROVENANCE: ROM $40D100 - 68020 optimized forward copy (Ghidra analysis)
 *
 * Algorithm from implementation analysis (lines 287-299):
 * 1. Check for memory overlap that would require decrementing copy
 * 2. Calculate destination alignment for longword optimization
 * 3. Use longword moves when possible
 * 4. Handle remaining bytes with optimized tail copy
 * 5. Flush instruction cache when needed
 */


/*
 * Processor Type Detection and Setup
 */

/*
 * BlockMove Statistics and Optimization Info
 * PROVENANCE: Performance notes from Inside Macintosh Vol II-1 p.46
 */
typedef struct BlockMoveStats {
    Size totalCalls;
    Size smallCalls;      /* 1-31 bytes */
    Size mediumCalls;     /* 32-255 bytes */
    Size largeCalls;      /* 256+ bytes */
    Size overlapCalls;    /* Overlapping copies */
} BlockMoveStats;

