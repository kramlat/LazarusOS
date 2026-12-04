/*
 * usermode.c - ring 3: physical pages, per-process address spaces, the system calls, and running a fragment
 *
 * Address-space layout. Every process's PML4 shares the kernel's two halves: entry 0 (the identity map of the
 * low 4 GiB the kernel still uses for its heap, the framebuffer and device memory) and entry 511 (the higher-
 * half kernel and ROM). Neither has the user bit, so ring 3 cannot touch them. The process's own memory is in
 * PML4 entry 1 (0x80_0000_0000 up): a read-only "system page" of system-call stubs at its start, then the
 * fragment's sections, then the stack. Nothing is shared writably between processes.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "gdt.h"
#include "CodeFragments.h"
#include "MemoryMgr/PhysicalPages.h"

extern void serial_puts(const char* s);
extern uint32_t g_total_memory_kb;
extern uint32_t TickCount(void);
extern void syscall_entry(void);
extern int  user_enter(uint64_t entry, uint64_t user_rsp, uint64_t arg, uint64_t cr3);
extern void user_return(int status) __attribute__((noreturn));
extern uint64_t syscall_kstack_top;

#define USER_BASE   0x0000008000000000ull
#define USER_END    0x0000010000000000ull
#define PAGE        4096ull
#define F_P 1ull
#define F_W 2ull
#define F_U 4ull
#define F_NX (1ull << 63)                                        /* no-execute (only when the CPU has it: see g_nx) */
static uint64_t g_nx;                                           /* F_NX if EFER.NXE is on, else 0 */
static int g_smap;                                              /* CR4.SMAP is on: the kernel brackets its own reads of user memory with stac/clac */

/* The user side calls the system by its classic Toolbox names: a process links against "InterfaceLib" and its
 * source is the Mac OS source (TickCount, DebugStr, SysBeep, ExitToShell...), each name a stub in the system page. */
enum { SYS_EXITTOSHELL = 0, SYS_DEBUGSTR = 1, SYS_TICKCOUNT = 2, SYS_SYSBEEP = 3, SYS_LZEXIT = 4, SYS_COUNT = 5 };

static void serial_hex(uint64_t v) {
    char b[19] = "0x"; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789ABCDEF"[(v >> ((15 - i) * 4)) & 15]; b[18] = 0; serial_puts(b);
}

/* ---- address spaces ------------------------------------------------------------------------------- */
typedef struct { uint64_t pa; uint32_t pages; } PageRun;
typedef struct { uint64_t* pml4; uint64_t pml4_phys; uint64_t next_va; PageRun runs[96]; int nruns; } UserSpace;   /* runs: every page the process owns */
static uint64_t kernel_pml4_phys;
static UserSpace* g_cur;

/* pages for a process, remembered so that all of them go back when it ends */
static uint64_t as_pages(UserSpace* as, size_t pages) {
    if (as->nruns >= (int)(sizeof as->runs / sizeof as->runs[0])) return 0;
    uint64_t pa = PhysPages_Alloc(pages);
    if (pa) { as->runs[as->nruns].pa = pa; as->runs[as->nruns].pages = (uint32_t)pages; as->nruns++; }
    return pa;
}
static void as_free(UserSpace* as) {
    for (int i = 0; i < as->nruns; i++) PhysPages_Free(as->runs[i].pa, as->runs[i].pages);
    memset(as, 0, sizeof *as);
}

static UserSpace* as_new(UserSpace* as) {
    uint64_t p = as_pages(as, 1);
    if (!p) return NULL;
    as->pml4_phys = p; as->pml4 = (uint64_t*)(uintptr_t)p;
    uint64_t* k = (uint64_t*)(uintptr_t)kernel_pml4_phys;
    as->pml4[0] = k[0]; as->pml4[511] = k[511];                           /* the kernel's halves, supervisor-only */
    as->next_va = USER_BASE;
    return as;
}
static uint64_t* as_table(UserSpace* as, uint64_t* parent, unsigned idx) {
    if (!(parent[idx] & F_P)) { uint64_t t = as_pages(as, 1); if (!t) return NULL; parent[idx] = t | F_P | F_W | F_U; }
    return (uint64_t*)(uintptr_t)(parent[idx] & ~0xFFFull);
}
static int as_map(UserSpace* as, uint64_t va, uint64_t pa, uint64_t flags) {
    uint64_t* l3 = as_table(as, as->pml4, (va >> 39) & 511); if (!l3) return 0;
    uint64_t* l2 = as_table(as, l3, (va >> 30) & 511);       if (!l2) return 0;
    uint64_t* l1 = as_table(as, l2, (va >> 21) & 511);       if (!l1) return 0;
    l1[(va >> 12) & 511] = pa | flags | F_P;
    return 1;
}
/* memory for the process: contiguous pages, mapped at the next free user address (read-write) */
static void* as_alloc(UserSpace* as, size_t bytes, uint64_t* va, uint64_t flags) {
    size_t pages = (bytes + PAGE - 1) / PAGE; if (!pages) pages = 1;
    uint64_t pa = as_pages(as, pages);
    if (!pa) return NULL;
    uint64_t v = as->next_va;
    for (size_t i = 0; i < pages; i++) if (!as_map(as, v + i * PAGE, pa + i * PAGE, flags)) return NULL;
    as->next_va += pages * PAGE;
    *va = v;
    return (void*)(uintptr_t)pa;
}
/* a fragment's block starts read-write and no-execute; once it is relocated each section gets its real protection */
static void* cfm_user_alloc(void* ctx, size_t bytes, uint64_t* loadAddr) { return as_alloc((UserSpace*)ctx, bytes, loadAddr, F_U | F_W | g_nx); }
static void as_protect(UserSpace* as, uint64_t va, size_t bytes, uint64_t flags) {
    for (uint64_t a = va & ~(PAGE - 1); a < va + bytes; a += PAGE) {
        uint64_t* l3 = (uint64_t*)(uintptr_t)(as->pml4[(a >> 39) & 511] & ~0xFFFull);
        uint64_t* l2 = (uint64_t*)(uintptr_t)(l3[(a >> 30) & 511] & ~0xFFFull);
        uint64_t* l1 = (uint64_t*)(uintptr_t)(l2[(a >> 21) & 511] & ~0xFFFull);
        uint64_t e = l1[(a >> 12) & 511];
        l1[(a >> 12) & 511] = (e & 0x7FFFFFFFFFFFF000ull) | flags | F_P;
    }
}
static void cfm_user_protect(void* ctx, uint64_t va, size_t bytes, int kind) {
    switch (kind) {
        case 0:  as_protect((UserSpace*)ctx, va, bytes, F_U); break;                       /* code: read + execute */
        case 3:  as_protect((UserSpace*)ctx, va, bytes, F_U | g_nx); break;                /* constant data: read only */
        default: as_protect((UserSpace*)ctx, va, bytes, F_U | F_W | g_nx); break;          /* data: read + write */
    }
}

/* is [va, va+len) in the user region and mapped there with the user bit? (checked before the kernel touches it) */
static int user_range_ok(uint64_t va, uint64_t len) {
    if (!g_cur || va < USER_BASE || va + len > USER_END || va + len < va) return 0;
    for (uint64_t a = va & ~(PAGE - 1); a < va + len; a += PAGE) {
        uint64_t* l3 = (g_cur->pml4[(a >> 39) & 511] & F_P) ? (uint64_t*)(uintptr_t)(g_cur->pml4[(a >> 39) & 511] & ~0xFFFull) : NULL; if (!l3) return 0;
        uint64_t e3 = l3[(a >> 30) & 511]; if (!(e3 & F_P)) return 0;
        uint64_t e2 = ((uint64_t*)(uintptr_t)(e3 & ~0xFFFull))[(a >> 21) & 511]; if (!(e2 & F_P)) return 0;
        uint64_t e1 = ((uint64_t*)(uintptr_t)(e2 & ~0xFFFull))[(a >> 12) & 511]; if ((e1 & (F_P | F_U)) != (F_P | F_U)) return 0;
    }
    return 1;
}

/* ---- the system calls ------------------------------------------------------------------------------ */
long syscall_dispatch(long* f) {
    long nr = f[0], a0 = f[1];
    switch (nr) {
        case SYS_EXITTOSHELL: user_return(0);                                   /* void ExitToShell(void) */
        case SYS_LZEXIT:      user_return((int)a0);                             /* void LZExit(int status): a Lazarus extension */
        case SYS_DEBUGSTR: {                                                    /* void DebugStr(ConstStr255Param s): a Pascal string */
            if (!user_range_ok((uint64_t)a0, 1)) return -14;                    /* EFAULT */
            if (g_smap) __asm__ volatile("stac" ::: "memory");
            unsigned n = *(const volatile uint8_t*)a0;
            if (g_smap) __asm__ volatile("clac" ::: "memory");
            if (!user_range_ok((uint64_t)a0 + 1, n ? n : 1)) return -14;
            char buf[257];
            if (g_smap) __asm__ volatile("stac" ::: "memory");                    /* the kernel reads user memory on purpose */
            memcpy(buf, (const void*)(a0 + 1), n); buf[n] = 0;
            if (g_smap) __asm__ volatile("clac" ::: "memory");
            serial_puts(buf);
            return 0;
        }
        case SYS_TICKCOUNT:   return (long)TickCount();                          /* UInt32 TickCount(void) */
        case SYS_SYSBEEP:     return 0;                                         /* void SysBeep(short duration): not routed yet */
        default:              return -38;                                       /* ENOSYS */
    }
}

/* a fault in ring 3 ends that process, not the system (idt.c calls this for a CS with RPL 3) */
void user_fault(uint64_t vector, uint64_t err, uint64_t rip) {
    uint64_t cr2 = 0; __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    serial_puts("USER: fault, vector "); serial_hex(vector); serial_puts(" err "); serial_hex(err);
    serial_puts(" rip "); serial_hex(rip); if (vector == 14) { serial_puts(" cr2 "); serial_hex(cr2); }
    serial_puts(" - process killed\n");
    user_return(-1000 - (int)vector);
}

static inline void wrmsr_(uint32_t msr, uint64_t v) { __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
static inline uint64_t rdmsr_(uint32_t msr) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr)); return ((uint64_t)hi << 32) | lo; }
static uint8_t g_syscall_stack[16384] __attribute__((aligned(16)));

void UserMode_Init(void) {
    __asm__ volatile("mov %%cr3, %0" : "=r"(kernel_pml4_phys));
    syscall_kstack_top = (uint64_t)(uintptr_t)&g_syscall_stack[sizeof g_syscall_stack];
    wrmsr_(0xC0000080, rdmsr_(0xC0000080) | 1);                           /* EFER.SCE: SYSCALL/SYSRET */
    wrmsr_(0xC0000081, (0x10ull << 48) | (0x08ull << 32));               /* STAR: sysret base 0x10 (cs 0x20, ss 0x18), syscall cs 0x08 */
    wrmsr_(0xC0000082, (uint64_t)(uintptr_t)syscall_entry);              /* LSTAR */
    wrmsr_(0xC0000084, 0x700);                                           /* SFMASK: clear TF, IF, DF on entry */

    /* CPU protections: NX (the no-execute page bit), SMEP (the kernel never executes user pages) and SMAP (it only
     * reads or writes them inside a stac/clac bracket), each if the CPU has it. */
    {
        uint32_t a, b, c, d;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u), "c"(0));
        int nx = 0;
        if (a >= 0x80000001u) { __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001u), "c"(0)); nx = (d >> 20) & 1; }
        if (nx) { wrmsr_(0xC0000080, rdmsr_(0xC0000080) | (1ull << 11)); g_nx = F_NX; }                 /* EFER.NXE */
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7u), "c"(0));
        uint64_t cr4; __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
        int smep = (b >> 7) & 1, smap = (b >> 20) & 1;
        if (smep) cr4 |= 1ull << 20;
        if (smap) { cr4 |= 1ull << 21; g_smap = 1; }
        __asm__ volatile("mov %0, %%cr4" : : "r"(cr4));
        serial_puts("USER: protections:"); serial_puts(nx ? " NX" : " (no NX)"); serial_puts(smep ? " SMEP" : " (no SMEP)"); serial_puts(smap ? " SMAP\n" : " (no SMAP)\n");
    }
}

/* the user pages: 64 MiB at 256 MiB, above the kernel and the ROM. Decided on first use - the RAM size is not known when the CPU is set up. */
static void pm_setup(void) {
    if (PhysPages_IsReady()) return;
    uint64_t have = (uint64_t)g_total_memory_kb * 1024;
    if (have >= 0x20000000ull) PhysPages_Init(0x10000000ull, 0x4000000ull);
    else serial_puts("USER: not enough RAM for user mode\n");
}

/* the system page: one stub per call, `mov eax, n; syscall; ret`, read-only and executable for the process */
/* a user fragment imports these from "InterfaceLib"; the kernel keeps its own InterfaceLib under another registry name, so
 * each fragment gets the table for the space it loads into (see UserMode_RunFragment). */
static const char* const kSysNames[SYS_COUNT] = { "ExitToShell", "DebugStr", "TickCount", "SysBeep", "LZExit" };
static CFMSymbol g_sysSyms[SYS_COUNT];

static int map_system_page(UserSpace* as) {
    uint64_t pa = as_pages(as, 1); if (!pa) return 0;
    uint8_t* p = (uint8_t*)(uintptr_t)pa;
    for (int i = 0; i < SYS_COUNT; i++) {
        uint8_t* s = p + i * 8;
        s[0] = 0xB8; s[1] = (uint8_t)i; s[2] = s[3] = s[4] = 0; s[5] = 0x0F; s[6] = 0x05; s[7] = 0xC3;
    }
    if (!as_map(as, USER_BASE, pa, F_U)) return 0;                       /* user, present, NOT writable */
    as->next_va = USER_BASE + PAGE;
    for (int i = 0; i < SYS_COUNT; i++) { g_sysSyms[i].name = kSysNames[i]; g_sysSyms[i].addr = (void*)(uintptr_t)(USER_BASE + i * 8); g_sysSyms[i].symClass = kCodeCFragSymbol; }
    return 1;
}

/* Load a fragment (a PEF container in kernel memory) into a new address space and run its user_main(arg) in ring 3.
 * Returns what the process exited with (sys_exit's status), or -1000 - vector if it faulted, or -1 if it could not start. */
int UserMode_RunFragment(const void* pef, uint32_t len, long arg) {
    static UserSpace space;
    pm_setup();
    memset(&space, 0, sizeof space);
    size_t freeBefore = PhysPages_FreeCount();
    if (!as_new(&space) || !map_system_page(&space)) { as_free(&space); return -1; }
    g_cur = &space;

    CFMLoadTarget tgt = { cfm_user_alloc, &space, g_sysSyms, SYS_COUNT, cfm_user_protect };
    CFragConnectionID id = 0; char msg[256] = ""; void* main_ = NULL;
    if (GetMemFragmentEx(pef, len, "user", 0, &tgt, &id, &main_, msg) != 0) { serial_puts("USER: load failed: "); serial_puts(msg + 1); serial_puts("\n"); g_cur = NULL; as_free(&space); return -1; }
    void* entry = NULL;
    if (FindSymbol(id, "user_main", &entry, NULL) != 0) { serial_puts("USER: no user_main\n"); g_cur = NULL; CloseConnection(&id); as_free(&space); return -1; }

    uint64_t stack_va = 0;
    space.next_va += PAGE;                                               /* an unmapped guard page below the stack */
    if (!as_alloc(&space, 16 * PAGE, &stack_va, F_U | F_W | g_nx)) { g_cur = NULL; CloseConnection(&id); as_free(&space); return -1; }

    int status = user_enter((uint64_t)(uintptr_t)entry, stack_va + 16 * PAGE - 8, (uint64_t)arg, space.pml4_phys);
    g_cur = NULL;
    CloseConnection(&id);
    as_free(&space);                                                     /* every page the process had goes back to the pool */
    if (PhysPages_FreeCount() != freeBefore) serial_puts("USER: warning: pages leaked\n");
    return status;
}
