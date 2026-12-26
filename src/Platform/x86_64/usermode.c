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
#include "Platform/x86_64/usermode.h"
#include <stddef.h>
#include <string.h>
#include "gdt.h"
#include "crash.h"
#include "CodeFragments.h"
#include "MemoryMgr/PhysicalPages.h"
#include "Platform/UserToolbox.h"
#include "System71StdLib.h"
#include "TimeManager/TimeBase.h"
#include "main.h"
#include "CodeFragmentManager/CFMDisk.h"
#include "Finder/finder_confirm.h"
#include "stdio.h"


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
enum { SYS_EXITTOSHELL = 0, SYS_DEBUGSTR = 1, SYS_TICKCOUNT = 2, SYS_SYSBEEP = 3, SYS_LZEXIT = 4, SYS_SYSTEMTASK = 5,
       SYS_NEWTHREAD = 6, SYS_THREADEXIT = 7, SYS_GETTHREAD = 8, SYS_YIELDANY = 9, SYS_THREADCTL = 10, SYS_COUNT = 11 };   /* the last five are the Thread Manager's */

static void serial_hex(uint64_t v) {
    char b[19] = "0x"; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789ABCDEF"[(v >> ((15 - i) * 4)) & 15]; b[18] = 0; serial_puts(b);
}

/* ---- address spaces ------------------------------------------------------------------------------- */
typedef struct { uint64_t pa; uint32_t pages; } PageRun;
typedef struct { uint64_t* pml4; uint64_t pml4_phys; uint64_t next_va; PageRun runs[96]; int nruns; } UserSpace;   /* runs: every page the process owns */
static uint64_t kernel_pml4_phys;
static UserSpace* g_cur;        /* the running process's address space (NULL when the kernel itself is running) */
static void proc_exit(int status) __attribute__((noreturn));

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
/* More memory for the running process (a user library's heap grows with it): zeroed, read-write, no-execute; 0 if it cannot be had. */
uint64_t UserMode_AllocPages(size_t bytes) {
    if (!g_cur || !bytes || bytes > (64ull << 20)) return 0;
    uint64_t va = 0;
    return as_alloc(g_cur, bytes, &va, F_U | F_W | g_nx) ? va : 0;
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
static const char* cur_proc_name(void);
static void UserMode_NoteUnexpectedQuit(const char* name, uint64_t vector);
static void note_fault(uint64_t rip);
static long UserMode_NewThread(uint64_t entry, uint64_t arg, uint64_t stackBytes, int coop);
static long thread_current_id(void);
static long thread_ctl(long op, long id, long arg);
static void thread_exit(void) __attribute__((noreturn));
long syscall_dispatch(long* f) {
    long nr = f[0], a0 = f[1];
    switch (nr) {
        case SYS_EXITTOSHELL: proc_exit(0);                                   /* void ExitToShell(void) */
        case SYS_LZEXIT:      proc_exit((int)a0);                             /* void LZExit(int status): a Lazarus extension */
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
        case SYS_SYSTEMTASK:  { Sched_YieldProcess(); return 0; }   /* void SystemTask(void): give up the rest of the slice */
        case SYS_YIELDANY:    { Sched_YieldProcess(); return 0; }   /* YieldToAnyThread */
        case SYS_GETTHREAD:   return thread_current_id();                          /* GetCurrentThread */
        case SYS_NEWTHREAD:   return UserMode_NewThread((uint64_t)a0, (uint64_t)f[2], (uint64_t)f[3] & ~1ull, (int)(f[3] & 1));   /* LZNewThread(entry, arg, stackBytes | cooperative) */
        case SYS_THREADEXIT:  thread_exit();
        case SYS_THREADCTL:   return thread_ctl(a0, (long)f[2], (long)f[3]);   /* LZThreadCtl(op, id, arg) */   /* LZThreadExit: only this thread ends */
        case SYS_SYSBEEP:     return 0;                                         /* void SysBeep(short duration): not routed yet */
        default:
            if (nr >= UT_FIRST && nr < UT_COUNT) {                                  /* a Toolbox call, run on the kernel's QuickDraw / Window Manager */
                __asm__ volatile("sti");                                            /* it may track the mouse: the timer must tick */
                UserMode_SetInToolbox(1);
                long rc = UserToolbox_Call(UserMode_CurrentToolbox(), (int)nr, f);
                UserMode_SetInToolbox(0);
                __asm__ volatile("cli");
                return rc;
            }
            serial_puts("USER: call to a routine that does not exist - process ended\n");   /* an unimplemented trap: the application tried to run something the system does not have yet */
            UserMode_NoteUnexpectedQuit(cur_proc_name(), 0xFFFF);
            proc_exit(-1000 - 0xFFFF);
            return -38;
    }
}

/* A fault that ends an application is not fatal to the system, but the user is told: a modal dialog, "<name> has
 * unexpectedly quit" with what went wrong. The fault handler only records it; the main loop shows the dialog. The
 * self-test processes (named test, spin-*) fault on purpose and are not reported. */
static struct { char name[16]; const char* what; int id; } g_quits[4];
static volatile int g_quitN;
/* The self-test processes are named "test", "test-..." or "spin-...": what they do is meant to fail. */
static bool is_self_test(const char* name) {
    if (!name) return false;
    if (name[0] == 't' && name[1] == 'e' && name[2] == 's' && name[3] == 't' && (name[4] == 0 || name[4] == '-')) return true;
    return name[0] == 's' && name[1] == 'p' && name[2] == 'i' && name[3] == 'n' && name[4] == '-';
}
static void UserMode_NoteUnexpectedQuit(const char* name, uint64_t vector) {
    if (!name || is_self_test(name)) return;
    if (g_quitN >= 4) return;
    int i = g_quitN;
    for (int k = 0; k < 15 && name[k]; k++) { g_quits[i].name[k] = name[k]; g_quits[i].name[k + 1] = 0; }
    switch (vector) {
        case 0:  g_quits[i].what = "divide by zero"; g_quits[i].id = 4; break;
        case 6: case 7: g_quits[i].what = "illegal instruction"; g_quits[i].id = 3; break;
        case 12: g_quits[i].what = "stack overflow"; g_quits[i].id = 28; break;
        case 0xFFFF: g_quits[i].what = "unimplemented trap"; g_quits[i].id = 12; break;   /* a call to a routine that does not exist yet */
        case 13: g_quits[i].what = "privilege violation"; g_quits[i].id = 7; break;
        case 17: g_quits[i].what = "address error"; g_quits[i].id = 2; break;
        default: g_quits[i].what = "bus error"; g_quits[i].id = 1; break;
    }
    g_quitN = i + 1;
}
void UserMode_ReportQuits(void) {


    while (g_quitN > 0) {
        char msg[160];
        int i = 0;
        snprintf(msg, sizeof msg, "The application \"%s\" has unexpectedly quit. (%s, Error %d)", g_quits[i].name, g_quits[i].what, g_quits[i].id);
        for (int k = 1; k < g_quitN; k++) g_quits[k - 1] = g_quits[k];
        g_quitN--;
        (void)Finder_ErrorAlert(msg);
    }
}

/* ---- a fault that says the system itself is no longer sound -------------------------------------------------- */
#define PTE_ADDR 0x000FFFFFFFFFF000ull
static int as_owns(const UserSpace* as, uint64_t pa) {
    for (int i = 0; i < as->nruns; i++) if (pa >= as->runs[i].pa && pa < as->runs[i].pa + (uint64_t)as->runs[i].pages * PAGE) return 1;
    return 0;
}
/* What protected and long mode are meant to guarantee about a process, checked when it faults: its page tables hold only what
 * as_new / as_map put there. Ring 3 cannot write them, so a difference means the kernel's own memory was tainted (a stray write,
 * a mapping that exposes kernel pages), and the machine cannot be trusted to go on. NULL when all is as it should be. */
static const char* as_taint(const UserSpace* as) {
    const uint64_t* k = (const uint64_t*)(uintptr_t)kernel_pml4_phys;
    if (!(k[0] & F_P) || (k[0] & F_U) || !(k[511] & F_P) || (k[511] & F_U)) return "the kernel's halves of the page table are user-accessible";
    if (as->pml4[0] != k[0] || as->pml4[511] != k[511]) return "the process's kernel halves differ from the kernel's";
    for (unsigned i = 2; i < 511; i++) if (as->pml4[i] & F_P) return "a page table entry outside the user region";
    if (!(as->pml4[1] & F_P)) return NULL;
    if ((as->pml4[1] & 0x80) || !as_owns(as, as->pml4[1] & PTE_ADDR)) return "a user page table that is not the process's own";
    const uint64_t* l3 = (const uint64_t*)(uintptr_t)(as->pml4[1] & PTE_ADDR);
    for (unsigned i3 = 0; i3 < 512; i3++) {
        if (!(l3[i3] & F_P)) continue;
        if ((l3[i3] & 0x80) || !as_owns(as, l3[i3] & PTE_ADDR)) return "a user page table that is not the process's own";
        const uint64_t* l2 = (const uint64_t*)(uintptr_t)(l3[i3] & PTE_ADDR);
        for (unsigned i2 = 0; i2 < 512; i2++) {
            if (!(l2[i2] & F_P)) continue;
            if ((l2[i2] & 0x80) || !as_owns(as, l2[i2] & PTE_ADDR)) return "a user page table that is not the process's own";
            const uint64_t* l1 = (const uint64_t*)(uintptr_t)(l2[i2] & PTE_ADDR);
            for (unsigned i1 = 0; i1 < 512; i1++) {
                uint64_t e = l1[i1];
                if (!(e & F_P)) continue;
                if (!(e & F_U) || !as_owns(as, e & PTE_ADDR)) return "a user page that is not the process's own, or not user-level";
                if (g_nx && (e & F_W) && !(e & F_NX)) return "a page that is both writable and executable";
            }
        }
    }
    return NULL;
}
/* Faults a program cannot cause by itself - a double fault, a bad task segment, a machine check - or that leave its address space
 * unsound. */
static const char* user_fault_taint(uint64_t vector) {
    if (vector == 8) return "double fault: the CPU could not deliver an exception";
    if (vector == 10) return "invalid TSS";
    if (vector == 18) return "machine check";
    return g_cur ? as_taint(g_cur) : NULL;
}

/* a fault in ring 3 ends that process, not the system (idt.c calls this for a CS with RPL 3) - unless it taints the system */
void user_fault(uint64_t vector, uint64_t err, uint64_t rip) {
    uint64_t cr2 = 0; __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    const char* taint = user_fault_taint(vector);
    if (taint) {                                                       /* the same panic as a fault in the kernel */
        serial_puts("USER: tainted - "); serial_puts(taint); serial_puts("; vector "); serial_hex(vector); serial_puts(" rip "); serial_hex(rip); serial_puts("\n");
        SystemFault((uint32_t)vector, (uint32_t)rip);
    }
    serial_puts(is_self_test(cur_proc_name()) ? "USER: expected fail, vector " : "USER: fault, vector "); serial_hex(vector); serial_puts(" err "); serial_hex(err);
    serial_puts(" rip "); serial_hex(rip); if (vector == 14) { serial_puts(" cr2 "); serial_hex(cr2); }
    serial_puts(" - process killed\n");
    UserMode_NoteUnexpectedQuit(cur_proc_name(), vector);
    note_fault(rip);
    proc_exit(-1000 - (int)vector);
}

static inline void wrmsr_(uint32_t msr, uint64_t v) { __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
static inline uint64_t rdmsr_(uint32_t msr) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr)); return ((uint64_t)hi << 32) | lo; }
static uint8_t g_syscall_stack[16384] __attribute__((aligned(16)));

void UserMode_Init(void) {
    __asm__ volatile("mov %%cr3, %0" : "=r"(kernel_pml4_phys));
    syscall_kstack_top = (uint64_t)(uintptr_t)&g_syscall_stack[sizeof g_syscall_stack];
    wrmsr_(0xC0000080, rdmsr_(0xC0000080) | 1);                           /* EFER.SCE: SYSCALL/SYSRET */
    wrmsr_(0xC0000081, (0x13ull << 48) | (0x08ull << 32));               /* STAR: sysret base 0x13 (cs 0x23, ss 0x1B), syscall cs 0x08: the ring-3 RPL must be in this field, as a real CPU (and KVM) takes SS from it as it is; QEMU's emulation adds it */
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
static void pm_setup(void);
void MemoryPool_Ensure(void) { pm_setup(); }       /* the page pool, for whoever needs it first (live window drags, processes) */

static void pm_setup(void) {
    if (PhysPages_IsReady()) return;
    uint64_t have = (uint64_t)g_total_memory_kb * 1024;
    if (have >= 0x50000000ull) PhysPages_Init(0x10000000ull, 0x20000000ull);       /* 512 MiB: room for a 4K (even 8K) desktop surface */
    else if (have >= 0x30000000ull) PhysPages_Init(0x10000000ull, 0x8000000ull);   /* 128 MiB: room for the extended-desktop surface */
    else if (have >= 0x20000000ull) PhysPages_Init(0x10000000ull, 0x4000000ull);
    else serial_puts("USER: not enough RAM for user mode\n");
}

/* the system page: one stub per call, `mov eax, n; syscall; ret`, read-only and executable for the process */
/* a user fragment imports these from "InterfaceLib"; the kernel keeps its own InterfaceLib under another registry name, so
 * each fragment gets the table for the space it loads into (see UserMode_RunFragment). */
static const char* const kSysNames[SYS_COUNT] = { "ExitToShell", "DebugStr", "TickCount", "SysBeep", "LZExit", "SystemTask", "LZNewThread", "LZThreadExit", "GetCurrentThread", "YieldToAnyThread", "LZThreadCtl" };
static CFMSymbol g_sysSyms[SYS_COUNT + UT_COUNT - UT_FIRST];

static int map_system_page(UserSpace* as) {
    uint64_t pa = as_pages(as, 1); if (!pa) return 0;
    uint8_t* p = (uint8_t*)(uintptr_t)pa;
    for (int i = 0; i < SYS_COUNT; i++) {
        uint8_t* s = p + i * 8;
        s[0] = 0xB8; s[1] = (uint8_t)i; s[2] = s[3] = s[4] = 0; s[5] = 0x0F; s[6] = 0x05; s[7] = 0xC3;
    }
    {   /* where user_main returns to: ExitToShell(). A process whose main simply returns ends cleanly. */
        uint8_t* e = p + 0x100;
        e[0] = 0xB8; e[1] = SYS_EXITTOSHELL; e[2] = e[3] = e[4] = 0; e[5] = 0x0F; e[6] = 0x05; e[7] = 0xEB; e[8] = 0xFE;
    }
    {   /* where a thread's entry function returns to: the thread ends */
        uint8_t* e = p + 0x110;
        e[0] = 0xB8; e[1] = SYS_THREADEXIT; e[2] = e[3] = e[4] = 0; e[5] = 0x0F; e[6] = 0x05; e[7] = 0xEB; e[8] = 0xFE;
    }
    for (int k = 0; k < UT_COUNT - UT_FIRST; k++) {                     /* Toolbox stubs: mov r10, rcx; mov eax, n; syscall; ret (the 4th argument moves to r10) */
        uint8_t* s = p + 0x200 + k * 16;
        s[0] = 0x49; s[1] = 0x89; s[2] = 0xCA;
        s[3] = 0xB8; s[4] = (uint8_t)(UT_FIRST + k); s[5] = s[6] = s[7] = 0;
        s[8] = 0x0F; s[9] = 0x05; s[10] = 0xC3;
    }
    if (!as_map(as, USER_BASE, pa, F_U)) return 0;                       /* user, present, NOT writable */
    as->next_va = USER_BASE + PAGE;
    for (int i = 0; i < SYS_COUNT; i++) { g_sysSyms[i].name = kSysNames[i]; g_sysSyms[i].addr = (void*)(uintptr_t)(USER_BASE + i * 8); g_sysSyms[i].symClass = kCodeCFragSymbol; }
    for (int k = 0; k < UT_COUNT - UT_FIRST; k++) { g_sysSyms[SYS_COUNT + k].name = kUserToolboxNames[k]; g_sysSyms[SYS_COUNT + k].addr = (void*)(uintptr_t)(USER_BASE + 0x200 + k * 16); g_sysSyms[SYS_COUNT + k].symClass = kCodeCFragSymbol; }
    return 1;
}

/* ---- processes and the scheduler ------------------------------------------------------------------ */
/*
 * Each user process has its own address space and its own kernel stack. The kernel (the Toolbox, the Finder,
 * the event loop) is process 0 and is cooperative: it hands the CPU over in Proc_Yield. A ring-3 process is
 * preempted by the timer after a few ticks, or gives the CPU up with SystemTask, or ends with ExitToShell /
 * LZExit / a fault. Scheduling is round robin over the processes that are ready; nothing preempts the kernel.
 */
enum { P_FREE = 0, P_READY, P_RUNNING, P_ZOMBIE, P_STOPPED };   /* P_STOPPED: a thread put to sleep with SetThreadState */
#define MAX_PROCS 16
#define KSTACK_PAGES 4
#define SLICE_TICKS 3
typedef struct Proc {
    struct Proc* owner;             /* a thread: the process whose address space, Toolbox state and name it shares (NULL for a process) */
    int      crit;                  /* ThreadBeginCritical nesting: no preemption while it is above zero */
    int      coop;                  /* a cooperative thread: the timer does not take the CPU from it, only its own yield does */
    uint64_t krsp;                  /* the saved kernel stack pointer while it is not running */
    uint64_t kstack_pa, kstack_top;
    int      state, status;
    uint32_t pid;
    int      user;                  /* 0 = the kernel itself */
    UserSpace as;
    CFragConnectionID conn;
    uint64_t entry, user_rsp, arg;
    char     name[16];
    int      faulted; uint64_t faultRip;   /* it ended by a fault (the status carries the vector), at this address */
    int      inToolbox;             /* inside a Toolbox call: the Toolbox is not reentrant, so the timer must not switch away from here */
    UserToolbox tb;                 /* its windows and events: the Toolbox as a ring-3 process uses it */
} Proc;
static Proc g_procs[MAX_PROCS + 1] = { [0] = { .state = P_RUNNING, .name = "kernel" } };     /* [0] is the kernel */
static Proc* g_curp = &g_procs[0];
#define OWN(p) ((p)->owner ? (p)->owner : (p))      /* the process a thread belongs to */
static uint32_t g_next_pid = 1;
static int g_slice;

/* The shell: the process of type FNDR / creator MACS (the Finder), or whatever stands in its place (At Ease ...). The
 * Process Manager keeps one running: when it exits or faults it is started again, unless it dies too fast too often. */
#define SHELL_DEATHS 5                 /* this many deaths ... */
#define SHELL_WINDOW 600               /* ... within this many ticks (10 s) is a crash loop: stop restarting */
#define SHELL_SAME_FAULTS 5            /* the same fault (vector and address) this many times in a row ends the restarting too */
#define SHELL_START_FAILS 5            /* so do this many starts in a row that do not get as far as running */
static struct {
    const void* pef; uint32_t len; long arg; char name[16];
    uint32_t pid; int restarts; int dead, gaveUp;
    uint32_t deathTick[SHELL_DEATHS]; int nd;
    int lastFaulted; int lastStatus; uint64_t lastRip;     /* how the shell that just ended ended */
    int sameN; int sigStatus; uint64_t sigRip;             /* the fault it keeps ending with, and how many times in a row */
    int startFails, retry;                                 /* starts that failed in a row; the next try is one of those, not a death */
    int oneShot, finished, finishedStatus;                 /* Login: ending without a fault is final, and is reported, not restarted */
} g_shell;
static void note_fault(uint64_t rip) { Proc* o = OWN(g_curp); o->faulted = 1; o->faultRip = rip; }

static void reap(void) {
    for (int i = 1; i <= MAX_PROCS; i++) {                          /* threads first: they only own a kernel stack */
        Proc* p = &g_procs[i];
        if (p->state != P_ZOMBIE || p == g_curp || !p->owner) continue;
        PhysPages_Free(p->kstack_pa, KSTACK_PAGES);
        p->state = P_FREE; p->owner = NULL;
    }
    for (int i = 1; i <= MAX_PROCS; i++) {
        Proc* p = &g_procs[i];
        if (p->state != P_ZOMBIE || p == g_curp || p->owner) continue;
        int busy = 0;                                               /* its threads must be gone before its address space is */
        for (int k = 1; k <= MAX_PROCS; k++) if (g_procs[k].owner == p && g_procs[k].state != P_FREE) busy = 1;
        if (busy) continue;
        char b[96]; int n = 0;
        const char* h = "USER: process "; while (*h) b[n++] = *h++;
        b[n++] = (char)('0' + p->pid % 10); b[n++] = ' '; b[n++] = '('; for (const char* q = p->name; *q && n < 60; q++) b[n++] = *q; b[n++] = ')'; b[n] = 0;
        serial_puts(b); serial_puts(" ended, status "); serial_hex((uint64_t)(int64_t)p->status); serial_puts("\n");
        if (g_shell.pid && p->pid == g_shell.pid) {                                          /* the shell went: the supervisor will start it again */
            g_shell.dead = 1; g_shell.pid = 0;
            g_shell.lastFaulted = p->faulted; g_shell.lastStatus = p->status; g_shell.lastRip = p->faultRip;
        }
        UserToolbox_ProcessExit(&p->tb);                                      /* its windows go with it */
        CloseConnection(&p->conn); CFM_CloseTarget(&p->as);
        as_free(&p->as);
        PhysPages_Free(p->kstack_pa, KSTACK_PAGES);
        p->state = P_FREE;
    }
}

static void schedule(void) {
    Proc* prev = g_curp; Proc* next = NULL;
    int start = (int)(prev - g_procs);
    for (int k = 1; k <= MAX_PROCS + 1; k++) {                      /* round robin, starting after the running one */
        Proc* c = &g_procs[(start + k) % (MAX_PROCS + 1)];
        if (c->state == P_READY) { next = c; break; }
    }
    if (!next || next == prev) { if (prev->state == P_READY) prev->state = P_RUNNING; return; }
    if (prev->state == P_RUNNING) prev->state = P_READY;
    next->state = P_RUNNING;
    g_curp = next; g_slice = 0;
    if (next->user) {
        tss_set_rsp0(next->kstack_top);                             /* interrupts and faults from its ring 3 land on its own stack */
        syscall_kstack_top = next->kstack_top;
        g_cur = &OWN(next)->as;
        __asm__ volatile("mov %0, %%cr3" : : "r"(OWN(next)->as.pml4_phys) : "memory");
    } else {
        g_cur = NULL;
        __asm__ volatile("mov %0, %%cr3" : : "r"(kernel_pml4_phys) : "memory");
    }
    switch_context(&prev->krsp, next->krsp);
    reap();                                                         /* resumed: whoever ended meanwhile can be cleaned up */
}

static void proc_exit(int status) {                                 /* the process ends, and every thread with it */
    Proc* o = OWN(g_curp);
    o->status = status; o->state = P_ZOMBIE;
    for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].owner == o && g_procs[i].state != P_FREE) { g_procs[i].status = status; g_procs[i].state = P_ZOMBIE; }
    g_curp->state = P_ZOMBIE;
    schedule();
    for (;;) __asm__ volatile("hlt");                               /* not reached: the kernel is always ready */
}

void proc_first_run(void) {
    reap();
    enter_user(g_curp->entry, g_curp->user_rsp, g_curp->arg);
}

/* the kernel's side: Proc_Yield (the Process Manager) calls this from the main loop */
void Sched_Yield(void) {
    if (g_curp != &g_procs[0]) return;
    reap();
    __asm__ volatile("cli");
    schedule();
    __asm__ volatile("sti");
}
/* a process gives up the rest of its slice (SystemTask) */
void Sched_YieldProcess(void) { schedule(); }

static const char* cur_proc_name(void) { return g_curp ? OWN(g_curp)->name : 0; }

/* Force Quit: the running ring-3 processes, and ending one. Ending is done from the kernel side, where nothing of the
 * victim is running: it is made a zombie and reaped like any process that exited, and its windows go with it. */
int UserMode_ListProcs(char names[][16], int* pids, int max) {
    int k = 0;
    for (int i = 1; i <= MAX_PROCS && k < max; i++) {
        Proc* p = &g_procs[i];
        if (!p->user || p->owner || (p->state != P_READY && p->state != P_RUNNING)) continue;
        for (int c = 0; c < 16; c++) names[k][c] = p->name[c];
        pids[k++] = (int)p->pid;
    }
    return k;
}
void UserMode_Kill(int pid) {
    if (g_curp != &g_procs[0]) return;
    for (int i = 1; i <= MAX_PROCS; i++) {
        Proc* p = &g_procs[i];
        if (p->user && !p->owner && p->pid == (uint32_t)pid && (p->state == P_READY || p->state == P_RUNNING)) {
            p->status = -9; p->state = P_ZOMBIE;
            for (int k = 1; k <= MAX_PROCS; k++) if (g_procs[k].owner == p && g_procs[k].state != P_FREE) { g_procs[k].status = -9; g_procs[k].state = P_ZOMBIE; }
        }
    }
    reap();
}

/* what the Toolbox bridge needs from here */
UserToolbox* UserMode_CurrentToolbox(void) { return g_curp->user ? &OWN(g_curp)->tb : NULL; }
const char* UserMode_NameOfToolbox(const UserToolbox* tb) {
    for (int i = 1; i <= MAX_PROCS; i++) if (&g_procs[i].tb == tb && g_procs[i].state != P_FREE) return g_procs[i].name;
    return NULL;
}
UserToolbox* UserMode_ToolboxOfProcessID(uint32_t pid) { for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].pid == pid && g_procs[i].user && g_procs[i].state != P_FREE) return &g_procs[i].tb; return NULL; }
UserToolbox* UserMode_ToolboxOfPid(int slot) { return (slot >= 1 && slot <= MAX_PROCS && g_procs[slot].user && !g_procs[slot].owner && g_procs[slot].state != P_FREE && g_procs[slot].state != P_ZOMBIE) ? &g_procs[slot].tb : NULL; }
int  UserMode_RangeOK(uint64_t va, uint64_t len) { return user_range_ok(va, len); }
void UserMode_UserAccess(int on) { if (g_smap) { if (on) __asm__ volatile("stac" ::: "memory"); else __asm__ volatile("clac" ::: "memory"); } }
void UserMode_YieldProcess(void) { Sched_YieldProcess(); }
int UserMode_InToolbox(void) { return g_curp && g_curp->inToolbox; }
void UserMode_SetInToolbox(int on) { g_curp->inToolbox = on; }
uint64_t UserMode_CurrentUserRsp(const long* frame) { return (uint64_t)frame[9]; }

/* the timer fired while a process was in ring 3 */
void Sched_Tick(void) {
    if (g_curp == &g_procs[0] || g_curp->inToolbox || g_curp->coop || g_curp->crit) return;
    if (++g_slice >= SLICE_TICKS) schedule();
}
int Sched_ProcessCount(void) { int n = 0; for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].state != P_FREE) n++; return n; }

/* op 1: dispose thread id; 2: begin (arg +1) / end (arg -1) a critical section; 3: set thread id's state (arg 0 = stopped, 1 = ready) */
static long thread_ctl(long op, long id, long arg) {
    Proc* o = OWN(g_curp);
    if (op == 2) { g_curp->crit += (int)arg; if (g_curp->crit < 0) g_curp->crit = 0; return 0; }
    Proc* t = NULL;
    for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].owner == o && g_procs[i].pid == (uint32_t)id && g_procs[i].state != P_FREE && g_procs[i].state != P_ZOMBIE) t = &g_procs[i];
    if (!t) return -1;
    if (op == 1) { if (t == g_curp) thread_exit(); t->status = 0; t->state = P_ZOMBIE; return 0; }
    if (op == 3) {
        if (arg == 0 && t->state == P_READY) { t->state = P_STOPPED; return 0; }
        if (arg == 0 && t == g_curp) { t->state = P_STOPPED; schedule(); return 0; }     /* a thread may stop itself: it goes on when another makes it ready */
        if (arg == 1 && t->state == P_STOPPED) { t->state = P_READY; return 0; }
        return 0;
    }
    return -1;
}
static long thread_current_id(void) { return (long)g_curp->pid; }
static void thread_exit(void) { g_curp->status = 0; g_curp->state = P_ZOMBIE; schedule(); for (;;) __asm__ volatile("hlt"); }   /* LZThreadExit: only this thread ends */

/* The Thread Manager: a thread is another schedulable context inside a process - its own user stack and kernel stack, the
 * process's address space, windows and events. A preemptive thread is time-sliced like a process; a cooperative one runs
 * until it yields. Returns the thread's ID, or 0 if there is no room. */
static long UserMode_NewThread(uint64_t entry, uint64_t arg, uint64_t stackBytes, int coop) {
    Proc* o = OWN(g_curp);
    if (!o->user || !user_range_ok(entry, 1)) return 0;
    Proc* p = NULL;
    for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].state == P_FREE) { p = &g_procs[i]; break; }
    if (!p) return 0;
    if (stackBytes < 16 * 1024) stackBytes = 16 * 1024;
    if (stackBytes > 256 * 1024) stackBytes = 256 * 1024;
    size_t pages = (size_t)((stackBytes + PAGE - 1) / PAGE);
    memset(p, 0, sizeof *p);
    o->as.next_va += PAGE;                                           /* an unmapped guard page below the stack */
    uint64_t stack_va = 0;
    void* stack_pa = as_alloc(&o->as, pages * PAGE, &stack_va, F_U | F_W | g_nx);
    if (!stack_pa) return 0;
    *(uint64_t*)((uint8_t*)stack_pa + pages * PAGE - 8) = USER_BASE + 0x110;   /* returning from the entry function ends the thread */
    p->kstack_pa = PhysPages_Alloc(KSTACK_PAGES);
    if (!p->kstack_pa) return 0;
    p->kstack_top = p->kstack_pa + KSTACK_PAGES * PAGE;
    uint64_t* f = (uint64_t*)(uintptr_t)(p->kstack_top - 8 - 48);
    for (int i = 0; i < 6; i++) f[i] = 0;
    f[6] = (uint64_t)(uintptr_t)proc_trampoline;
    p->krsp = (uint64_t)(uintptr_t)f;
    p->entry = entry; p->user_rsp = stack_va + pages * PAGE - 8; p->arg = arg;
    p->pid = g_next_pid++; p->user = 1; p->owner = o; p->coop = coop ? 1 : 0;
    for (int n = 0; n < 16; n++) p->name[n] = o->name[n];
    p->state = P_READY;
    return (long)p->pid;
}

/* Load a fragment (a PEF container in kernel memory) into a new address space as a new ring-3 process, ready to run.
 * Returns its process ID, or 0 if it could not be created. */
uint32_t UserMode_Spawn(const void* pef, uint32_t len, long arg, const char* name) {
    pm_setup();
    if (!PhysPages_IsReady()) return 0;
    Proc* p = NULL;
    for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].state == P_FREE) { p = &g_procs[i]; break; }
    if (!p) return 0;
    memset(p, 0, sizeof *p);
    if (!as_new(&p->as) || !map_system_page(&p->as)) { as_free(&p->as); return 0; }

    CFMLoadTarget tgt = { cfm_user_alloc, &p->as, g_sysSyms, SYS_COUNT + UT_COUNT - UT_FIRST, cfm_user_protect, CFM_LoadUserLibrary };
    char msg[256] = ""; void* main_ = NULL;
    if (GetMemFragmentEx(pef, len, name, 0, &tgt, &p->conn, &main_, msg) != 0) { serial_puts("USER: load failed: "); serial_puts(msg + 1); serial_puts("\n"); CFM_CloseTarget(&p->as); as_free(&p->as); return 0; }
    void* entry = NULL;
    if (FindSymbol(p->conn, "user_main", &entry, NULL) != 0) { serial_puts("USER: no user_main\n"); CloseConnection(&p->conn); as_free(&p->as); return 0; }

    uint64_t stack_va = 0;
    p->as.next_va += PAGE;                                           /* an unmapped guard page below the stack */
    void* stack_pa = as_alloc(&p->as, 16 * PAGE, &stack_va, F_U | F_W | g_nx);
    if (!stack_pa) { CloseConnection(&p->conn); as_free(&p->as); return 0; }
    *(uint64_t*)((uint8_t*)stack_pa + 16 * PAGE - 8) = USER_BASE + 0x100;   /* user_main's return address */

    p->kstack_pa = PhysPages_Alloc(KSTACK_PAGES);
    if (!p->kstack_pa) { CloseConnection(&p->conn); as_free(&p->as); return 0; }
    p->kstack_top = p->kstack_pa + KSTACK_PAGES * PAGE;              /* the pool is identity mapped: its physical address works as a pointer */
    uint64_t* f = (uint64_t*)(uintptr_t)(p->kstack_top - 8 - 48);    /* six saved registers, then the return address */
    for (int i = 0; i < 6; i++) f[i] = 0;
    f[6] = (uint64_t)(uintptr_t)proc_trampoline;
    p->krsp = (uint64_t)(uintptr_t)f;

    p->entry = (uint64_t)(uintptr_t)entry; p->user_rsp = stack_va + 16 * PAGE - 8; p->arg = (uint64_t)arg;
    p->pid = g_next_pid++; p->user = 1;
    { size_t n = 0; while (name && name[n] && n < 15) { p->name[n] = name[n]; n++; } p->name[n] = 0; }
    p->state = P_READY;
    return p->pid;
}

/* Run a fragment to completion (the kernel waits, yielding so the process and everything else run) and return its status. */
int UserMode_RunFragment(const void* pef, uint32_t len, long arg) {
    uint32_t pid = UserMode_Spawn(pef, len, arg, "test");
    if (!pid) return -1;
    int slot = -1; for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].pid == pid) slot = i;
    for (;;) {
        Sched_Yield();
        if (g_procs[slot].pid != pid || g_procs[slot].state == P_FREE || g_procs[slot].state == P_ZOMBIE) break;
    }
    int status = g_procs[slot].status;                               /* the slot keeps its pid and status until it is reused */
    if (g_procs[slot].state == P_ZOMBIE) { __asm__ volatile("cli"); reap(); __asm__ volatile("sti"); }
    return status;
}

bool UserMode_Poll(uint32_t pid, int* status) {
    int slot = -1; for (int i = 1; i <= MAX_PROCS; i++) if (g_procs[i].pid == pid) slot = i;
    if (slot < 0) { *status = -1; return true; }
    if (g_procs[slot].state != P_FREE && g_procs[slot].state != P_ZOMBIE) return false;
    *status = g_procs[slot].status;
    if (g_procs[slot].state == P_ZOMBIE) { __asm__ volatile("cli"); reap(); __asm__ volatile("sti"); }
    return true;
}

/* Name the shell component and start it. It is started with arg + 1000 * (times it has been restarted), so it can tell. The program's
 * bytes must stay where they are while it is supervised. oneShot (Login): a program that ends without a fault - status 0, or 2 and up -
 * is not started again; ProcessMgr_ShellFinished says how it ended. The Finder is not one: it comes back whenever it ends. */
uint32_t ProcessMgr_StartShellEx(const void* pef, uint32_t len, long arg, const char* name, int oneShot) {
    g_shell.pef = pef; g_shell.len = len; g_shell.arg = arg; g_shell.restarts = 0; g_shell.nd = 0; g_shell.dead = 0; g_shell.gaveUp = 0; g_shell.sameN = 0;
    size_t n = 0; while (name && name[n] && n < 15) { g_shell.name[n] = name[n]; n++; } g_shell.name[n] = 0;
    g_shell.startFails = 0; g_shell.retry = 0; g_shell.oneShot = oneShot; g_shell.finished = 0; g_shell.lastFaulted = 0;
    g_shell.pid = UserMode_Spawn(pef, len, arg, g_shell.name);
    if (!g_shell.pid) { g_shell.startFails = 1; g_shell.retry = 1; g_shell.dead = 1; }      /* the supervisor tries again, up to SHELL_START_FAILS in all */
    return g_shell.pid;
}
uint32_t ProcessMgr_StartShell(const void* pef, uint32_t len, long arg, const char* name) { return ProcessMgr_StartShellEx(pef, len, arg, name, 0); }

/* Has the one-shot shell component ended for good? Then its exit status (once; after this the supervisor has nothing left to watch). */
bool ProcessMgr_ShellFinished(int* status) {
    if (!g_shell.finished) return false;
    g_shell.finished = 0; if (status) *status = g_shell.finishedStatus;
    return true;
}

/* Stop supervising the shell (a Log Off ends it on purpose: it is not to come back by itself). */
void ProcessMgr_StopShell(void) { g_shell.pef = NULL; g_shell.pid = 0; g_shell.dead = 0; }

/* The shell keeps ending the same way, too fast, or will not start: starting it again would only repeat that. The System Error
 * dialog says so, with the fault that ended it (none, for a start that failed). */
static void shell_give_up(int failedToStart) {
    g_shell.gaveUp = 1;
    serial_puts(failedToStart ? "PROCMGR: the shell will not start; giving up\n" : "PROCMGR: the shell keeps dying; not restarting it\n");
    uint32_t vec = 0xFFFFFFFFu;
    if (!failedToStart && g_shell.lastFaulted && g_shell.lastStatus <= -1000 && g_shell.lastStatus > -1000 - 0x10000) vec = (uint32_t)(-1000 - g_shell.lastStatus);
    SystemFaultMessage(vec, failedToStart ? "A critical shell component\nfailed to start too many times.\nPlease check your installation."
                                          : "A critical shell component\nunexpectedly quit too many times.\nPlease check your installation.");
}

/* Called from the kernel's own loop: if the shell is gone, bring it back (with a guard against a crash loop). */
void ProcessMgr_Supervise(void) {
    if (!g_shell.pef || g_shell.gaveUp) return;
    __asm__ volatile("cli"); reap(); __asm__ volatile("sti");          /* collect anything that has ended, including the shell */
    if (!g_shell.dead) return;
    g_shell.dead = 0;
    if (!g_shell.retry) {                                               /* it ended (a retry after a start that failed is not another death) */
        if (g_shell.oneShot && !g_shell.lastFaulted && (g_shell.lastStatus == 0 || g_shell.lastStatus >= 2)) {   /* it is done: not a crash */
            g_shell.finished = 1; g_shell.finishedStatus = g_shell.lastStatus; g_shell.pef = NULL;
            return;
        }
        uint32_t now = TickCount();
        if (g_shell.lastFaulted) {                                      /* the same fault again, or a different one that starts the count over */
            if (g_shell.sameN && g_shell.sigStatus == g_shell.lastStatus && g_shell.sigRip == g_shell.lastRip) g_shell.sameN++;
            else { g_shell.sigStatus = g_shell.lastStatus; g_shell.sigRip = g_shell.lastRip; g_shell.sameN = 1; }
        } else g_shell.sameN = 0;
        if (g_shell.sameN >= SHELL_SAME_FAULTS) shell_give_up(0);
        if (g_shell.nd == SHELL_DEATHS) { for (int i = 1; i < SHELL_DEATHS; i++) g_shell.deathTick[i - 1] = g_shell.deathTick[i]; g_shell.nd--; }
        g_shell.deathTick[g_shell.nd++] = now;
        if (g_shell.nd == SHELL_DEATHS && now - g_shell.deathTick[0] < SHELL_WINDOW) shell_give_up(0);
        g_shell.restarts++;
        serial_puts("PROCMGR: the shell ended; starting it again\n");
    }
    g_shell.pid = UserMode_Spawn(g_shell.pef, g_shell.len, g_shell.arg + 1000L * g_shell.restarts, g_shell.name);
    if (g_shell.pid) { g_shell.startFails = 0; g_shell.retry = 0; return; }
    g_shell.retry = 1; g_shell.dead = 1;                                /* out of slots or memory, or the program will not load: try again */
    if (++g_shell.startFails >= SHELL_START_FAILS) shell_give_up(1);
}
