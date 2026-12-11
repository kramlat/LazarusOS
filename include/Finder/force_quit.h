/* Declarations shared between force_quit and its users. */
#ifndef LAZARUS_FORCE_QUIT_H
#define LAZARUS_FORCE_QUIT_H

#include "SystemTypes.h"

extern const char userhello_pef[], userhello_pef_end[];


/* Shared with other source files (formerly extern copies) */
extern void ForceQuit_Request(void);
extern void ForceQuit_Tick(void);

#endif /* LAZARUS_FORCE_QUIT_H */
