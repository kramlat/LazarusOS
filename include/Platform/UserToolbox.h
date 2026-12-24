/*
 * UserToolbox.h - the Toolbox, as a ring-3 process sees it
 *
 * A user process calls the Toolbox by its classic names (NewWindow, PaintRect, GetNextEvent ...); each name is a stub in
 * its system page that enters the kernel with SYSCALL, where the call runs on the kernel's QuickDraw and Window Manager.
 * What a process holds is a token, never a kernel pointer: a WindowPtr in user code is an opaque number that only means
 * something in that process's own table, so a process can touch only its own windows and cannot read or write
 * kernel memory through one. Events for a process's windows are routed to its own queue.
 */
#ifndef USERTOOLBOX_H
#define USERTOOLBOX_H

#include "SystemTypes.h"

#define UT_MAX_WINDOWS 16
#define UT_QUEUE       32
#define UT_MAX_FILES   8
#define UT_MAX_MENUS   12
#define UT_MENU_BASE   0x2000          /* a menu token is UT_MENU_BASE + its slot */
#define UT_MAX_CONTROLS 24
#define UT_CTL_BASE    0x3000          /* a control token is UT_CTL_BASE + its slot */
#define UT_MAX_TES     4
#define UT_TE_BASE     0x4000          /* a TextEdit token is UT_TE_BASE + its slot */
#define UT_TOKEN_BASE  0x1000          /* a window token is UT_TOKEN_BASE + its slot (never a plausible kernel pointer) */

typedef struct UserToolbox {
    WindowPtr   win[UT_MAX_WINDOWS];   /* the windows this process owns (real pointers, kernel side only) */
    EventRecord q[UT_QUEUE];           /* events for them */
    int         head, tail;
    void*       files[UT_MAX_FILES];   /* open forks (VFSFile*, kernel side only); the refNum a process holds is index + 1 */
    MenuHandle  menu[UT_MAX_MENUS];
    short       menuID[UT_MAX_MENUS];  /* and their IDs */    /* the menus this process created (kernel side only) */
    void*       bar;                 /* this process's menu bar while another is showing (a MenuBarList, kernel side only) */
    int         hasBar;              /* it has installed menus of its own, so the bar is its to use when it is in front */
    ControlHandle ctl[UT_MAX_CONTROLS];  /* controls this process made, and the windows they sit in */
    WindowPtr   ctlWin[UT_MAX_CONTROLS];
    WindowPtr   port;                  /* the process's current port: one of its windows */
    int         watchFS;               /* it asked to hear about volumes mounting and folders changing (LZWatchFS): app4Evt, modifiers 1 mounted / 2 changed, where.v the volume, message the folder */
    int         isFinder;              /* it reports Finder state (LZFinderState), so the menus enable for its windows */
    short       finderView;            /* its front window's view: 0 icons, 1 list, 2 buttons */
    short       finderFlags;           /* 1 Undo available, 2 front window is the Trash, 4 the one selected item is an alias, 8 the list shows the permission columns */
    short       deskOwner;             /* it owns the desktop's icons: the kernel paints only the backdrop and asks it to draw them */
    void*       te[UT_MAX_TES];        /* TextEdit records this process made (TEHandle, kernel side only), and the windows they draw in */
    WindowPtr   teWin[UT_MAX_TES];
    short       appVRef;               /* the application file this process was started from (0 fileID: none), for its icon in the Application menu */
    long        appFileID;
    unsigned long appCreator;
    short       openVRef;              /* a document the Finder handed it to open (openName empty: none) */
    long        openDir;
    char        openName[64];
    short       finderSel;             /* how many items are selected in its front window, as it last said */
} UserToolbox;

/* the Toolbox call numbers (in the system call table after the basic ones) */
enum {
    UT_FIRST = 16,
    UT_NEWWINDOW = 16, UT_DISPOSEWINDOW, UT_SHOWWINDOW, UT_SELECTWINDOW, UT_SETPORT,
    UT_ERASERECT, UT_PAINTRECT, UT_FRAMERECT, UT_MOVETO, UT_LINETO, UT_DRAWSTRING,
    UT_BEGINUPDATE, UT_ENDUPDATE, UT_GETNEXTEVENT, UT_WAITNEXTEVENT, UT_FINDWINDOW, UT_DRAGWINDOW, UT_TRACKGOAWAY,
    UT_GETBOOTVREF, UT_PBGETCATINFO, UT_HOPENDF, UT_HOPENRF, UT_FSREAD, UT_FSCLOSE,
    UT_PBSETCATINFO, UT_HCREATE, UT_DIRCREATE, UT_HDELETE, UT_HRENAME, UT_CATMOVE,
    UT_NEWMENU, UT_DISPOSEMENU, UT_APPENDMENU, UT_INSERTMENU, UT_DELETEMENU, UT_DRAWMENUBAR, UT_HILITEMENU, UT_MENUSELECT, UT_MENUKEY,
    UT_ENABLEITEM, UT_DISABLEITEM, UT_CHECKITEM, UT_SETITEMMARK, UT_COUNTMITEMS, UT_SETMENUITEMTEXT, UT_GETMENUITEMTEXT,   /* menus */
    UT_GETMOUSE, UT_BUTTON, UT_STILLDOWN, UT_INITCURSOR, UT_HIDECURSOR, UT_SHOWCURSOR, UT_SETCURSOR,   /* mouse and cursor */
    UT_NEWCONTROL, UT_DISPOSECONTROL, UT_DRAWCONTROLS, UT_SHOWCONTROL, UT_HIDECONTROL, UT_HILITECONTROL,
    UT_SETCONTROLVALUE, UT_GETCONTROLVALUE, UT_SETCONTROLMAXIMUM, UT_GETCONTROLMAXIMUM, UT_SETCONTROLTITLE, UT_TRACKCONTROL, UT_FINDCONTROL,   /* controls */
    UT_FRONTWINDOW, UT_INVALRECT, UT_VALIDRECT, UT_GETKEYS, UT_GLOBALTOLOCAL, UT_LOCALTOGLOBAL, UT_SETWTITLE, UT_MOVEWINDOW, UT_SIZEWINDOW,
    UT_GROWWINDOW, UT_DRAWGROWICON, UT_HIDEWINDOW, UT_EVENTAVAIL, UT_FLUSHEVENTS,   /* windows and events, the rest */
    UT_TEXTFONT, UT_TEXTSIZE, UT_TEXTFACE, UT_PENSIZE, UT_PENNORMAL, UT_INVERTRECT, UT_PLOTFILEICON, UT_GETVOLNAME, UT_GETPORTRECT, UT_SETPAGESIZE, UT_OPENFILE, UT_FOLDERHEADER, UT_WALLPAPER, UT_TRACKBOX, UT_ZOOMWINDOW, UT_SHADEWINDOW, UT_WINFOLDER, UT_SETSTDSIZE, UT_FINDERSTATE, UT_LISTBOX, UT_DISCLOSURE, UT_SMALLICON, UT_KIND, UT_SHADEPREF, UT_GETINFO, UT_SCREENSIZE, UT_TABLOOK, UT_WINPOS, UT_CONTEXTMENU, UT_FILEOP, UT_DRAG, UT_SCRAP, UT_FSWRITE, UT_GETEOF, UT_SETFPOS, UT_GETFPOS, UT_SETEOF, UT_STRINGWIDTH, UT_DESKHIT, UT_DESKOWN, UT_DESKBEGIN, UT_DESKEND, UT_PLOTDESK, UT_DESKVOL, UT_DESKSEL, UT_DESKCLIP, UT_DESKINVAL, UT_DESKGHOST,   /* drawing state */
    /* the File Manager */
    UT_TENEW, UT_TEDISPOSE, UT_TESETTEXT, UT_TEGETTEXT, UT_TEKEY, UT_TECLICK, UT_TEUPDATE, UT_TEACTIVATE, UT_TEDEACTIVATE, UT_TEIDLE,
    UT_TESETSELECT, UT_TEGETSELECT, UT_TECUT, UT_TECOPY, UT_TEPASTE, UT_TEDELETE, UT_TEINSERT, UT_TECALTEXT, UT_TESCROLL, UT_TESELVIEW,
    UT_TEGETOFFSET, UT_TEGETPOINT, UT_TESETRECTS, UT_TEINFO,                                 /* TextEdit */
    UT_STDGETFILE, UT_STDPUTFILE, UT_TESETSTYLE, UT_CONFIRM3, UT_GETOPENDOC, UT_COPYBITS1, UT_STDPUTFORMAT, UT_DRAWPICT, UT_SYSFOLDER, UT_PICTPIXELS, UT_DRAWPIXELS, UT_APPFILE, UT_CONFIRM,                                                              /* Standard File (modal: the kernel runs the dialog inside the call; other processes wait) */
    UT_FSMAKESPEC, UT_FSPCREATE, UT_FSPDELETE, UT_FSPCATMOVE, UT_FSPOPENDF, UT_FSPOPENRF, UT_PBHGETVINFO, UT_COPYITEM, UT_DELETETREE, UT_UNIQUENAME, UT_UNMOUNTVOL, UT_FINDFOLDER, UT_WATCHFS, UT_ALLOCPAGES,   /* the File Manager's FSSpec calls and volume info, on the same volume layer as the HFS-style ones above */
    UT_ITEMPERMS, UT_LABELNAME, UT_SETTING, UT_LABELEDIT, UT_FILLRGB, UT_GETCOLOR, UT_CLOCK, UT_VOLCHECK, UT_THEMEFRAME, UT_FONTLIST, UT_APPLEMENU, UT_PLAYSND, UT_CLIPDRAG, UT_GETDROP, UT_LOGIN, UT_TEXTRGB,   /* what the list view's Permissions and Label columns show */
    UT_COUNT
};
void UserToolbox_SyncMenuBar(void);   /* the menu bar follows the front window's application */
extern const char* const kUserToolboxNames[UT_COUNT - UT_FIRST];

long UserToolbox_Call(UserToolbox* tb, int nr, long* frame);          /* the system call dispatcher's entry */
Boolean UserToolbox_RouteEvent(EventRecord* e);                       /* the kernel's event dispatcher offers an event first */
void UserToolbox_ProcessExit(UserToolbox* tb);                        /* a process ended: its windows go */

/* what the bridge needs from the process layer (Platform/x86_64/usermode.c) */
UserToolbox* UserMode_CurrentToolbox(void);
UserToolbox* UserMode_ToolboxOfPid(int index);                        /* by process slot, 1..; NULL if none */
int  UserMode_RangeOK(uint64_t va, uint64_t len);
void UserMode_UserAccess(int on);                                     /* stac / clac around the kernel's own reads of user memory */
void UserMode_YieldProcess(void);
void UserMode_SetInToolbox(int on);                                   /* no timer preemption while inside a Toolbox call */
uint64_t UserMode_AllocPages(size_t bytes);                           /* more zeroed read-write memory for the running process: its address, or 0 */
uint64_t UserMode_CurrentUserRsp(const long* frame);                  /* the user stack pointer saved in a call frame */

#endif
