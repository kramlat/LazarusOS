/* Accounts.h - who may use the machine: the kernel's reading of System Folder:Posix Files:etc (passwd, shadow). The Login program
 * asks the kernel (LZLogin) to check a name and password, so ring 3 never reads shadow. */
#ifndef POSIX_ACCOUNTS_H
#define POSIX_ACCOUNTS_H
#include <stdbool.h>

bool        Accounts_LoginRequired(void);                          /* a root password, or a user besides root who may log in */
bool        Accounts_StartLogin(void);                             /* starts System Folder:Login; false if it cannot run (then the Finder may start) */
bool        Accounts_LoginDone(void);                              /* from the main loop: true once someone has logged in (Login is started again if it ended without) */
void        Accounts_RequestLogOff(void);                          /* Special > Log Off: the main loop ends the session */
bool        Accounts_TakeLogOff(void);                             /* true once per request */
void        Accounts_EndSession(void);                             /* the session user is root again */
bool        Accounts_NameOf(bool group, unsigned id, char* out, unsigned size);   /* a user (passwd) or group (group file) name for its number; false if none */
int         Accounts_Login(const char* name, const char* password);   /* 0 and the session's user is set; -1 */
const char* Accounts_CurrentUser(void);                            /* "root" until someone has logged in */
int         Accounts_CurrentUID(void);

#endif
