/* app_list.h - the applications that are running, for the Application menu (the task menu at the right of
 * the menu bar) and its label.
 *
 * Every APPL application and every APPC (an application carrying CDEV resources) that is open is a
 * separate process here and gets an entry; a plain cdev control panel does not. The Finder is always
 * running. An entry is shown only while its isOpen() is true, so apps come and go as they open and close. */
#ifndef APP_LIST_H
#define APP_LIST_H
#include "SystemTypes.h"
#include <stdint.h>

typedef struct AppListEntry {
    const char* name;                       /* shown in the menu */
    uint32_t    type;                       /* 'APPL' or 'APPC' */
    Boolean   (*isOpen)(void);              /* running right now? (NULL: always) */
    Boolean   (*ownsWindow)(WindowPtr w);   /* does this window belong to it? (NULL: none) */
    void      (*activate)(void);            /* bring it to the front */
    const void* ctx;                        /* a ring-3 application's process (activate runs with AppList_Context() set) */
} AppListEntry;

void AppList_Register(const AppListEntry* entry);          /* the table keeps the pointer: pass static data */
void AppList_Init(void);                                    /* registers the Finder and the built-in applications */
void AppList_UpdateMenu(void);                              /* rebuild the Application menu's items from what is open */
int  AppList_Running(const char** names, int max);          /* names of the running applications; returns the count */
void AppList_Choose(short item);                            /* a choice made in the Application menu */
const void* AppList_Context(void);                          /* inside activate(): the entry's ctx */
Boolean AppList_AppFile(const char* name, short* vref, long* fileID, unsigned long* creator);   /* the file a running ring-3 application was started from */
const char* AppList_FrontmostName(void);                    /* the application that owns the front window */
void AppList_Tick(void);                                    /* main loop: keep the menu bar's application name current */
Boolean AppList_ForceQuit(const char* name);                  /* Force Quit for a kernel application: close its windows */
#endif
