/* ThreadManager.h - the classic Thread Manager API for ring-3 programs, over the system's threads (LZNewThread and friends). */
#ifndef THREADMANAGER_H
#define THREADMANAGER_H
typedef unsigned long ThreadID;
typedef short ThreadStyle;
typedef long (*ThreadEntryProcPtr)(long threadParam);
enum { kCooperativeThread = 1, kPreemptiveThread = 2 };
enum { kReadyThreadState = 0, kStoppedThreadState = 1, kRunningThreadState = 2 };
enum { kCurrentThreadID = 1, kNoThreadID = 0 };
enum { kThreadMgrErr_Param = -50, kThreadNotFoundErr = -24101, kNoMoreThreadsErr = -24102 };

extern long LZNewThread(void (*entry)(long), long arg, long stackAndCoop);
extern void LZThreadExit(void);
extern long LZThreadCtl(long op, long id, long arg);
extern long GetCurrentThread(void);
extern void YieldToAnyThread(void);

/* a thread's entry function returns a value the Thread Manager keeps for the creator to collect; here the thread simply ends */
typedef struct { ThreadEntryProcPtr fn; long param; } TMStart;
static TMStart g_tmStart[16]; static int g_tmNext;
static void tm_trampoline(long which) { TMStart* s = &g_tmStart[which]; s->fn(s->param); }

static inline short NewThread(ThreadStyle style, ThreadEntryProcPtr entry, long param, long stackSize, long options, void** threadResult, ThreadID* threadMade) {
    (void)options; (void)threadResult;
    int slot = g_tmNext++ % 16; g_tmStart[slot].fn = entry; g_tmStart[slot].param = param;
    long id = LZNewThread(tm_trampoline, slot, (stackSize > 0 ? stackSize & ~1L : 32768) | (style == kCooperativeThread ? 1 : 0));
    if (id <= 0) return kNoMoreThreadsErr;
    if (threadMade) *threadMade = (ThreadID)id;
    return 0;
}
static inline short DisposeThread(ThreadID t, void* threadResult, Boolean recycleThread) { (void)threadResult; (void)recycleThread; return LZThreadCtl(1, (long)t, 0) == 0 ? 0 : kThreadNotFoundErr; }
static inline short GetCurrentThreadID(ThreadID* t) { *t = (ThreadID)GetCurrentThread(); return 0; }
static inline short YieldToThread(ThreadID t) { (void)t; YieldToAnyThread(); return 0; }       /* the next ready thread runs; picking a particular one is a refinement */
static inline short SetThreadState(ThreadID t, short newState, ThreadID suggestedThread) {
    (void)suggestedThread;
    if (newState == kReadyThreadState) return LZThreadCtl(3, (long)t, 1) == 0 ? 0 : kThreadNotFoundErr;
    if (newState == kStoppedThreadState) return LZThreadCtl(3, (long)t, 0) == 0 ? 0 : kThreadNotFoundErr;
    return kThreadMgrErr_Param;
}
static inline short ThreadBeginCritical(void) { LZThreadCtl(2, 0, 1); return 0; }
static inline short ThreadEndCritical(void) { LZThreadCtl(2, 0, -1); return 0; }
#endif
