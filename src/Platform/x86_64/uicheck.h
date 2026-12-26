/* uicheck.h - is anyone able to answer the system? */
#ifndef PLATFORM_X86_64_UICHECK_H
#define PLATFORM_X86_64_UICHECK_H

/* Call it on every pass of anything that waits for the user - a modal alert, the login screen - instead of leaving the wait to the
 * freeze watchdog. Waiting for a person is not a hang, so it pets the watchdog; but with no keyboard and no pointer to answer with
 * (after UICHECK_GRACE_TICKS, so USB devices can show up) the machine cannot be used, and it ends in the System Error dialog at once. */
void UICheck_Waiting(void);

#endif
