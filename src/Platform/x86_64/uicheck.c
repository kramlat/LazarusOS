/* uicheck.c - the check for a system nobody can use (see uicheck.h). */
#include "uicheck.h"
#include "crash.h"
#include "Platform/include/input.h"
#include "TimeManager/TimeBase.h"
#include <stdint.h>

#define UICHECK_GRACE_TICKS 600      /* 10 s of waiting with no input device before it is a lost cause */
#define UICHECK_GAP_TICKS 120        /* a pause this long between calls is the end of one wait and the start of another */

void UICheck_Waiting(void) {
    static uint32_t since, last;
    Watchdog_Pet();
    uint32_t now = TickCount();
    if (now - last > UICHECK_GAP_TICKS) since = now;
    last = now;
    if (hal_input_available()) { since = now; return; }
    if (now - since >= UICHECK_GRACE_TICKS)
        SystemFaultMessage(0xFFFFFFFFu, "No keyboard or mouse is available.\nThis system cannot be used.\nPlease check your hardware.");
}
