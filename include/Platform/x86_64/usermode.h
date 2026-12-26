/* Declarations for functions defined in src/Platform/x86_64/usermode.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_USERMODE_H
#define INCLUDE_PLATFORM_X86_64_USERMODE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "Platform/UserToolbox.h"

#ifdef __cplusplus
extern "C" {
#endif

long syscall_dispatch(long* f);
void UserMode_ReportQuits(void);
void user_fault(uint64_t vector, uint64_t err, uint64_t rip);
void UserMode_Init(void);
void MemoryPool_Ensure(void);
void proc_first_run(void);
void Sched_Yield(void);
void Sched_YieldProcess(void);
int UserMode_ListProcs(char names[][16], int* pids, int max);
void UserMode_Kill(int pid);
const char* UserMode_NameOfToolbox(const UserToolbox* tb);
UserToolbox* UserMode_ToolboxOfProcessID(uint32_t pid);
int UserMode_InToolbox(void);
void Sched_Tick(void);
int Sched_ProcessCount(void);
uint32_t UserMode_Spawn(const void* pef, uint32_t len, long arg, const char* name);
int UserMode_RunFragment(const void* pef, uint32_t len, long arg);
uint32_t ProcessMgr_StartShell(const void* pef, uint32_t len, long arg, const char* name);
uint32_t ProcessMgr_StartShellEx(const void* pef, uint32_t len, long arg, const char* name, int oneShot);   /* oneShot (Login): ending without a fault is final, see ProcessMgr_ShellFinished */
bool ProcessMgr_ShellFinished(int* status);       /* the one-shot shell component has ended for good: its exit status, once */
void ProcessMgr_Supervise(void);
void ProcessMgr_StopShell(void);                  /* stop supervising the shell: it ends on purpose (Log Off) and is not to come back */
bool UserMode_Poll(uint32_t pid, int* status);   /* has that process ended? (its status is then set, and it is collected) */

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void enter_user(uint64_t entry, uint64_t user_rsp, uint64_t arg) __attribute__((noreturn));
extern void proc_trampoline(void);
extern void switch_context(uint64_t* old_rsp, uint64_t new_rsp);
extern void syscall_entry(void);
extern uint64_t syscall_kstack_top;

#endif /* INCLUDE_PLATFORM_X86_64_USERMODE_H */
