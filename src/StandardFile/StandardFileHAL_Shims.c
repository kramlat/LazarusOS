#include "FS/vfs.h"
#include "DialogManager/DITLBuilder.h"
#include "MemoryMgr/MemoryManager.h"
/*
 * StandardFileHAL_Shims.c - Hardware Abstraction Layer for Standard File Package
 *
 * Adapts StandardFile.c to the System 7.1 reimplementation's existing managers
 * (DialogManager, WindowManager, ControlManager, FileManager).
 */

#include <string.h>
#include <stdio.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "StandardFile/StandardFile.h"
#include "StandardFile/StandardFileHAL.h"
#include "DialogManager/DialogManager.h"
#include "DialogManager/DialogItems.h"
#include "WindowManager/WindowManager.h"
#include "ControlManager/ControlManager.h"
#include "EventManager/EventManager.h"
#include "QuickDraw/QuickDraw.h"
#include "FileMgr/file_manager.h"
#include "DeskManager/DeskManager.h"
#include "ListManager/ListManager.h"
#include "ToolboxCompat.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include "Appearance/Appearance.h"
#include "FontManager/FontManager.h"
#include "QuickDrawConstants.h"
#include "MenuManager/MenuManager.h"
#include "MenuManager/menu_private.h"
extern void Icon_Draw16(const IconHandle* h, int x, int y);

/* Debug logging */
#ifdef SF_HAL_DEBUG
#define SF_HAL_LOG_DEBUG(fmt, ...) serial_logf(kLogModuleStandardFile, kLogLevelTrace, "[SF HAL] " fmt, ##__VA_ARGS__)
#else
#define SF_HAL_LOG_DEBUG(fmt, ...)
#endif

#define SF_HAL_LOG_INFO(fmt, ...)  serial_logf(kLogModuleStandardFile, kLogLevelInfo, "[SF HAL] " fmt, ##__VA_ARGS__)
#define SF_HAL_LOG_WARN(fmt, ...)  serial_logf(kLogModuleStandardFile, kLogLevelWarn, "[SF HAL] " fmt, ##__VA_ARGS__)

/* File list entry (for data storage) */
typedef struct {
    FSSpec spec;
    OSType fileType;
    Boolean isFolder;
} FileListEntry;

/* HAL state */
static Boolean gHALInitialized = false;

/* File list data (stored separately from visual list) */
static FileListEntry *gFileListArray = NULL;
static short gFileListCount = 0;
static short gFileListCapacity = 0;

/* Visual list control */
static ListHandle gFileListHandle = NULL;

/* Selection and navigation */
static short gSelectedIndex = -1;

/*
 * SF_SelectedRow - which row is selected, according to the list itself.
 *
 * gSelectedIndex is a second copy of a fact the List Manager already holds,
 * and it was only ever written on the path that handles a click inside the
 * list. Clicking a name highlighted it - the List Manager did that - while
 * gSelectedIndex stayed -1, so Open decided nothing was selected and the
 * dialog sat there. Ask the list; it is the one that knows.
 */
static short SF_SelectedRow(void)
{
    Cell cell;

    if (gFileListHandle) {
        extern void LResetSelect(ListHandle lh);
        /* LGetSelect walks from an iterator, so start it at the top. */
        LResetSelect(gFileListHandle);
        if (LGetSelect(gFileListHandle, &cell)) {
            return cell.v;
        }
        return -1;
    }
    return gSelectedIndex;
}
static short gCurrentVRefNum = 0;
static long gCurrentDirID = 0;
static Boolean gNavigationRequested = false;

/* The file list's box in each dialog, in local coordinates.
 *
 * One definition per dialog, used both to place the DITL item that draws the
 * border and to size the list inside it. These were written out three times
 * over - the Open DITL said (30,10,250,376), the Save DITL said
 * (50,10,220,376), and the list control said (30,10,280,440) for both - so
 * the list was the wrong size in one dialog and drawn clean over its own
 * frame in the other. The Save dialog's list really is shorter, to leave room
 * for the name field, so the box is a parameter rather than a constant.
 *
 * Rects are {top, left, bottom, right}. */
static const Rect kOpenListBox = {42, 40, 158, 260};
static Rect kSaveListBox = {42, 12, 132, 300};          /* shorter when the dialog carries a format group */
static const Rect kOpenPopupRect  = {8, 40, 30, 200};   /* the folder pop-up */
static const Rect kSavePopupRect  = {8, 98, 30, 232};
static const Rect kOpenVolumeRect = {40, 290, 58, 395};  /* drive icon and volume name */
static const Rect kSaveVolumeRect = {40, 322, 58, 435};

/* A Save dialog can carry a group of radio buttons under the name (MacPaint's "Document format:"): the caller sets the
 * labels before the dialog is made and reads the choice after it closes. */
#define SF_MAX_FORMATS 4
static char  gFmtHeading[48];
static char  gFmtLabel[SF_MAX_FORMATS][40];
static short gFmtCount = 0, gFmtSel = 0;
#define kFmtFirstItem 12                 /* items: 12 the heading, 13 on the radio buttons */
void StandardFile_SetPutFormats(const char* heading, const char* labels /* ';'-separated */, short selected) {
    gFmtCount = 0; gFmtSel = selected;
    snprintf(gFmtHeading, sizeof gFmtHeading, "%s", heading ? heading : "Document format:");
    while (labels && *labels && gFmtCount < SF_MAX_FORMATS) {
        int n = 0; while (labels[n] && labels[n] != ';') n++;
        if (n > 39) n = 39;
        memcpy(gFmtLabel[gFmtCount], labels, (size_t)n); gFmtLabel[gFmtCount][n] = 0; gFmtCount++;
        labels += n; while (*labels && *labels != ';') labels++; if (*labels == ';') labels++;
    }
}
short StandardFile_GetPutFormat(void) { return gFmtSel; }
void StandardFile_ClearPutFormats(void) { gFmtCount = 0; }

#define INITIAL_FILE_LIST_CAPACITY 100

/* Forward declarations */
extern void SF_PopulateFileList(void);
static void StandardFile_HAL_NavigateToFolder(const FSSpec *folderSpec);
static OSErr StandardFile_HAL_CreateListControl(DialogPtr dialog, ListHandle *outList,
                                                const Rect *box);

/* ---- the file and folder icons in front of each row ---- */
extern short (*gListRowIconHook)(short row, const Rect* cell);
static short SF_RowIcon(short row, const Rect* cell) {
    if (row < 0 || row >= gFileListCount) return 0;
    const FileListEntry* e = &gFileListArray[row];
    char nm[64]; size_t n = e->spec.name[0]; if (n > 63) n = 63; memcpy(nm, e->spec.name + 1, n); nm[n] = 0;
    CatEntry ce; FileKind fk; memset(&fk, 0, sizeof fk);
    fk.isFolder = e->isFolder; fk.type = e->fileType; fk.vref = (int16_t)e->spec.vRefNum;
    if (VFS_Lookup(e->spec.vRefNum, e->spec.parID, nm, &ce)) { fk.type = ce.type; fk.creator = ce.creator; fk.fileID = (uint32_t)ce.id; }
    Icon_Init();
    IconHandle ih; memset(&ih, 0, sizeof ih);
    if (!Icon_ResolveForNode(&fk, &ih) || !ih.fam) ih.fam = e->isFolder ? IconSys_DefaultFolder() : IconSys_DefaultDoc();
    Icon_Draw16(&ih, cell->left + 2, cell->top);
    return 20;
}


/* The name shown at the right of the dialog: the volume whose files are listed. */
static const char* SF_VolumeName(void) {
    static char name[40];
    VolumeControlBlock vcb;
    VRefNum v = VFS_GetBootVRef();
    if (VFS_GetVolumeInfo(v, &vcb) && vcb.name[0]) { strncpy(name, vcb.name, sizeof name - 1); name[sizeof name - 1] = 0; }
    else strcpy(name, "Disk");
    return name;
}

/* ---- the folder pop-up and the drive name ----
 *
 * The pop-up at the top left shows the folder being listed and, pressed, drops the
 * path up to the volume; the volume name at the right has its drive icon beside it
 * and is cut short with "..." when it does not fit. Both are user items drawn here.
 * Where they are is kept in the file-scope Rects below; which folder is shown is
 * told by StandardFile_HAL_SetLocation, so there is one record of it, the caller's.
 */
static Rect  gPopupRect, gVolumeRect;
static short gLocVRef;
static long  gLocDirID = fsRtDirID;

/* Name and parent of a directory; the volume root answers with the volume's name. */
static Boolean SF_DirInfo(short vRef, long dirID, char* name, size_t cap, long* parent) {
    if (parent) *parent = 0;
    if (dirID == fsRtDirID) {
        strncpy(name, SF_VolumeName(), cap - 1); name[cap - 1] = 0;
        return true;
    }
    CInfoPBRec pb; Str255 nm;
    memset(&pb, 0, sizeof pb);
    nm[0] = 0;
    pb.ioNamePtr = nm;
    pb.ioVRefNum = vRef;
    pb.u.dirInfo.ioDrDirID = dirID;
    pb.u.hFileInfo.ioFDirIndex = -1;
    if (PBGetCatInfoSync(&pb) != noErr) return false;
    size_t n = nm[0]; if (n > cap - 1) n = cap - 1;
    memcpy(name, nm + 1, n); name[n] = 0;
    if (parent) *parent = pb.u.dirInfo.ioDrParID;
    return true;
}

/* Draw text cut to fit `avail` pixels, ending in "..." when it had to be shortened. */
static void SF_DrawFitted(const char* text, short avail) {
    char buf[96]; size_t n = strlen(text);
    if (n > sizeof buf - 4) n = sizeof buf - 4;
    memcpy(buf, text, n);
    if (TextWidth(buf, 0, (short)n) > avail) {
        while (n > 0 && TextWidth(buf, 0, (short)n) + TextWidth("...", 0, 3) > avail) n--;
        memcpy(buf + n, "...", 3); n += 3;
    }
    DrawText(buf, 0, (short)n);
}

static void SF_DrawFolderPopup(WindowPtr w, SInt16 item) {
    (void)item;
    GrafPtr save; GetPort(&save); SetPort((GrafPtr)w);
    Rect r = gPopupRect, inner = r;
    char name[64];
    if (!SF_DirInfo(gLocVRef, gLocDirID, name, sizeof name, NULL)) strcpy(name, "?");

    inner.right -= 1; inner.bottom -= 1;
    Appearance_PaintRectRGB(&inner, Appearance_BrushRGB(kThemeBrushListViewBackground));
    ForeColor(blackColor);
    PenNormal();
    FrameRect(&inner);
    MoveTo(r.left + 2, r.bottom - 1); LineTo(r.right - 1, r.bottom - 1); LineTo(r.right - 1, r.top + 2);   /* the pop-up's drop shadow */

    Icon_Init();
    IconHandle ih; memset(&ih, 0, sizeof ih);
    ih.fam = (gLocDirID == fsRtDirID) ? IconSys_HardDisk() : IconSys_DefaultFolder();
    Icon_Draw16(&ih, r.left + 4, r.top + (r.bottom - r.top - 16) / 2);

    MoveTo(r.left + 24, r.top + (r.bottom - r.top) / 2 + 4);
    SF_DrawFitted(name, (short)(r.right - r.left - 24 - 20));

    short tx = r.right - 16, ty = r.top + (r.bottom - r.top) / 2 - 2;   /* the little down-pointing triangle */
    for (short i = 0; i < 4; i++) { MoveTo(tx + i, ty + i); LineTo(tx + 8 - i, ty + i); }
    SetPort(save);
}

static void SF_DrawVolume(WindowPtr w, SInt16 item) {
    (void)item;
    GrafPtr save; GetPort(&save); SetPort((GrafPtr)w);
    Rect r = gVolumeRect;
    Icon_Init();
    IconHandle ih; memset(&ih, 0, sizeof ih);
    ih.fam = IconSys_HardDisk();
    Icon_Draw16(&ih, r.left, r.top);
    ForeColor(blackColor);
    MoveTo(r.left + 20, r.top + 12);
    SF_DrawFitted(SF_VolumeName(), (short)(r.right - r.left - 20));
    SetPort(save);
}

/* Hook the two user items up once the dialog exists. */
static void SF_InstallItems(DialogPtr dialog, const Rect* popup, const Rect* volume) {
    gPopupRect = *popup; gVolumeRect = *volume;
    SetDialogItem(dialog, 8, userItem, (Handle)SF_DrawFolderPopup, &gPopupRect);
    SetDialogItem(dialog, 4, userItem + itemDisable, (Handle)SF_DrawVolume, &gVolumeRect);
}

void StandardFile_HAL_SetLocation(DialogPtr dialog, short vRefNum, long dirID) {
    gLocVRef = vRefNum; gLocDirID = dirID;
    if (dialog) InvalDialogItem(dialog, 8);
}

/*
 * StandardFile_HAL_CreateListControl - Create list control in dialog
 */
static OSErr StandardFile_HAL_CreateListControl(DialogPtr dialog, ListHandle *outList,
                                                const Rect *box) {
    if (!dialog || !outList) {
        return paramErr;
    }

    /* Inset by one so the box's own border survives the list's erase. */
    Rect listBounds = {(short)(box->top + 1), (short)(box->left + 1),
                       (short)(box->bottom - 1), (short)(box->right - 1)};
    Rect cellSize = {0, 0, 16, (short)(box->right - box->left - 2)};  /* Row height 16 */

    ListParams params = {
        .viewRect = listBounds,
        .cellSizeRect = cellSize,
        .window = (WindowPtr)dialog,
        .hasVScroll = true,
        .hasHScroll = false,
        .selMode = lsSingleSel,
        .refCon = 0
    };

    *outList = LNew(&params);
    if (*outList == NULL) {
        SF_HAL_LOG_WARN("StandardFile HAL: Failed to create list control\n");
        return memFullErr;
    }

    SF_HAL_LOG_DEBUG("StandardFile HAL: Created list control\n");
    return noErr;
}

/*
 * StandardFile_HAL_Init - Initialize HAL subsystem
 */
OSErr StandardFile_HAL_Init(void) {
    if (!gHALInitialized) {
        SF_HAL_LOG_DEBUG("StandardFile HAL: Initializing\n");

        /* Allocate file list array with overflow protection */
        gFileListCapacity = INITIAL_FILE_LIST_CAPACITY;

        /* Check for integer overflow before allocation */
        if (gFileListCapacity > 0 && sizeof(FileListEntry) > SIZE_MAX / gFileListCapacity) {
            return memFullErr;  /* Would overflow */
        }

        gFileListArray = (FileListEntry*)NewPtr(gFileListCapacity * sizeof(FileListEntry));
        if (!gFileListArray) {
            gFileListCapacity = 0;
            return memFullErr;  /* Allocation failed */
        }

        gFileListCount = 0;
        gSelectedIndex = -1;
        gFileListHandle = NULL;

        gHALInitialized = true;
    }
    return noErr;
}

/*
 * BuildOpenDITL - Build a binary DITL (Dialog Item List) for the Open dialog.
 *
 * DITL binary format: 2-byte count-1, then per item:
 *   4 bytes placeholder, 8 bytes bounds (top/left/bottom/right as big-endian shorts),
 *   1 byte type, 1 byte data length, N bytes data.
 *
 * Items: 1=Open button, 2=Cancel button, 3-6=placeholder user items,
 *        7=file list user item, 11=prompt static text.
 */
static Handle BuildOpenDITL(ConstStr255Param prompt) {
    /*
     * Built through DITLBuilder rather than by hand.
     *
     * The prompt is caller-supplied, so its length is odd about half the time,
     * and an odd item without its pad byte throws off every item after it. The
     * prompt is last here so nothing followed it to be corrupted, but the
     * fallback text was its own bug: it declared a length of 13 for "Select a
     * file:", which is fourteen characters, so the colon was dropped.
     */
    DITLBuilder b;
    if (!DITL_Begin(&b, 512)) return NULL;

    /* Layout follows the System 7 Standard File Open dialog. */
    DITL_AddButton(&b, 146, 300, 166, 380, "Open");
    DITL_AddButton(&b, 118, 300, 138, 380, "Cancel");
    DITL_AddItem(&b, userItem + itemDisable, &(Rect){0, 0, 0, 0}, NULL);          /* 3 balloon help */
    DITL_AddItem(&b, userItem + itemDisable, &kOpenVolumeRect, NULL);               /* 4 volume name */
    DITL_AddButton(&b, 68, 300, 88, 380, "Eject");                                 /* 5 */
    DITL_AddButton(&b, 94, 300, 114, 380, "Desktop");                              /* 6 */
    DITL_AddItem(&b, userItem, &kOpenListBox, NULL);                               /* 7 file list */
    DITL_AddItem(&b, userItem, &kOpenPopupRect, NULL);                             /* 8 folder popup */
    DITL_AddItem(&b, userItem + itemDisable, &(Rect){0, 0, 0, 0}, NULL);          /* 9 divider */
    DITL_AddItem(&b, userItem + itemDisable, &(Rect){0, 0, 0, 0}, NULL);          /* 10 */
    if (prompt && prompt[0] > 0) {
        DITL_AddTextPascal(&b, 164, 12, 180, 280, prompt);
    } else {
        DITL_AddText(&b, 164, 12, 180, 280, "Select a file:");
    }

    Handle built = DITL_Finish(&b);
    if (!built) return NULL;
    return built;
}

/*
 * StandardFile_HAL_CreateOpenDialog - Create an open file dialog
 */
OSErr StandardFile_HAL_CreateOpenDialog(DialogPtr *outDialog, ConstStr255Param prompt) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: CreateOpenDialog prompt='%s'\n", prompt ? prompt : "(null)");

    /* Build the DITL (Dialog Item List) for the open dialog */
    Handle ditl = BuildOpenDITL(prompt);
    if (!ditl) {
        SF_HAL_LOG_WARN("StandardFile HAL: Failed to build Open DITL\n");
        return memFullErr;
    }

    /* Create a modal dialog with the item list */
    Rect bounds = {60, 60, 255, 465};
    static Str255 title;
    c2pstrcpy(title, "Open File");
    *outDialog = NewDialog(NULL, &bounds, title, true, dBoxProc,
                           (WindowPtr)-1, false, 0, ditl);

    if (*outDialog == NULL) {
        DisposeHandle(ditl);
        SF_HAL_LOG_WARN("StandardFile HAL: NewDialog returned NULL\n");
        return memFullErr;
    }

    SF_InstallItems(*outDialog, &kOpenPopupRect, &kOpenVolumeRect);

    /* Create list control in the dialog */
    OSErr err = StandardFile_HAL_CreateListControl(*outDialog, &gFileListHandle,
                                                  &kOpenListBox);
    if (err != noErr) {
        DisposeDialog(*outDialog);
        *outDialog = NULL;
        gFileListHandle = NULL;
        return err;
    }

    /* Clear file list data */
    gFileListCount = 0;
    gSelectedIndex = -1;

    return noErr;
}

/*
 * BuildSaveDITL - Build a binary DITL for the Save dialog.
 * Same structure as Open but item 1 is "Save" and item 10 is a text edit field
 * for the filename.
 */
static Handle BuildSaveDITL(ConstStr255Param prompt, ConstStr255Param defaultName) {
    /*
     * Built through DITLBuilder rather than by hand. The filename field is
     * pre-filled with a caller-supplied name, and the "Save as:" prompt comes
     * after it - so an odd-length name shifted the prompt's header by a byte
     * and it stopped being drawn.
     */
    DITLBuilder b;
    if (!DITL_Begin(&b, 1024)) return NULL;

    /* Layout follows the System 7 Standard File Save dialog; only the format group is ours. */
    DITL_AddButton(&b, 146, 325, 166, 405, "Save");
    DITL_AddButton(&b, 174, 325, 194, 405, "Cancel");
    DITL_AddItem(&b, userItem + itemDisable, &(Rect){0, 0, 0, 0}, NULL);          /* 3 balloon help */
    DITL_AddItem(&b, userItem + itemDisable, &kSaveVolumeRect, NULL);               /* 4 volume name */
    DITL_AddButton(&b, 68, 322, 88, 405, "Eject");                                 /* 5 */
    DITL_AddButton(&b, 94, 322, 114, 405, "Desktop");                              /* 6 */
    DITL_AddItem(&b, userItem, &kSaveListBox, NULL);                               /* 7 file list */
    DITL_AddItem(&b, userItem, &kSavePopupRect, NULL);                             /* 8 folder popup */
    DITL_AddItem(&b, userItem + itemDisable, &(Rect){0, 0, 0, 0}, NULL);          /* 9 divider */
    if (defaultName && defaultName[0] > 0) {
        DITL_AddItemPascal(&b, editText, &(Rect){168, 12, 188, 300}, defaultName);
    } else {
        DITL_AddEditText(&b, 168, 12, 188, 300, "Untitled");
    }
    if (prompt && prompt[0] > 0) {
        DITL_AddTextPascal(&b, 148, 12, 164, 300, prompt);
    } else {
        DITL_AddText(&b, 148, 12, 164, 300, "Save as:");
    }

    if (gFmtCount > 0) {                                        /* the format group, under the name field */
        DITL_AddText(&b, 200, 12, 216, 300, gFmtHeading);
        for (int i = 0; i < gFmtCount; i++)
            DITL_AddItem(&b, ctrlItem + radCtrl, &(Rect){222, (short)(12 + i * 130), 240, (short)(12 + i * 130 + 126)}, gFmtLabel[i]);
    }
    Handle built = DITL_Finish(&b);
    if (!built) return NULL;
    return built;
}

/*
 * StandardFile_HAL_CreateSaveDialog - Create a save file dialog
 */
OSErr StandardFile_HAL_CreateSaveDialog(DialogPtr *outDialog, ConstStr255Param prompt,
                                        ConstStr255Param defaultName) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: CreateSaveDialog prompt='%s' default='%s'\n",
           prompt ? prompt : "(null)", defaultName ? defaultName : "(null)");

    /* Build the DITL for the save dialog */
    Handle ditl = BuildSaveDITL(prompt, defaultName);
    if (!ditl) {
        SF_HAL_LOG_WARN("StandardFile HAL: Failed to build Save DITL\n");
        return memFullErr;
    }

    /* Create a modal dialog with the item list */
    Rect bounds = {60, 60, (short)(gFmtCount > 0 ? 316 : 264), 505};
    static Str255 title;
    c2pstrcpy(title, "Save File");
    *outDialog = NewDialog(NULL, &bounds, title, true, dBoxProc,
                           (WindowPtr)-1, false, 0, ditl);

    if (*outDialog == NULL) {
        DisposeHandle(ditl);
        SF_HAL_LOG_WARN("StandardFile HAL: NewDialog returned NULL for save\n");
        return memFullErr;
    }

    SF_InstallItems(*outDialog, &kSavePopupRect, &kSaveVolumeRect);

    /* Create list control in the dialog */
    OSErr err = StandardFile_HAL_CreateListControl(*outDialog, &gFileListHandle,
                                                  &kSaveListBox);
    if (err != noErr) {
        DisposeDialog(*outDialog);
        *outDialog = NULL;
        gFileListHandle = NULL;
        return err;
    }

    /* Clear file list data */
    gFileListCount = 0;
    gSelectedIndex = -1;

    for (short i = 0; i < gFmtCount; i++) {                       /* the chosen format's radio button is on */
        SetDialogItemRefCon(*outDialog, (SInt16)(kFmtFirstItem + 1 + i), i == gFmtSel ? 1 : 0);
    }
    return noErr;
}

/*
 * StandardFile_HAL_DisposeOpenDialog - Dispose of open dialog
 */
void StandardFile_HAL_DisposeOpenDialog(DialogPtr dialog) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: DisposeOpenDialog\n");

    /* Dispose list control */
    if (gFileListHandle) {
        LDispose(gFileListHandle);
        gFileListHandle = NULL;
    }

    if (dialog) {
        DisposeDialog(dialog);
    }
}

/*
 * StandardFile_HAL_DisposeSaveDialog - Dispose of save dialog
 */
void StandardFile_HAL_DisposeSaveDialog(DialogPtr dialog) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: DisposeSaveDialog\n");

    /* Dispose list control */
    if (gFileListHandle) {
        LDispose(gFileListHandle);
        gFileListHandle = NULL;
    }

    if (dialog) {
        DisposeDialog(dialog);
    }
}

/*
 * StandardFile_HAL_RunDialog - Run modal dialog and return item hit
 */
void StandardFile_HAL_RunDialog(DialogPtr dialog, short *itemHit) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: RunDialog - starting modal loop\n");

    if (!dialog || !itemHit || !gFileListHandle) {
        if (itemHit) *itemHit = sfItemCancelButton;
        return;
    }

    EventRecord event;
    Boolean done = false;
    DialogPtr whichDialog;
    short item;
    short listItem = 0;

    /* Show the dialog window */
    ShowWindow(dialog);
    for (short i = 0; i < gFmtCount; i++) {                       /* the chosen format's radio button is on (the controls exist once the window is up) */
        SetDialogItemRefCon(dialog, (SInt16)(kFmtFirstItem + 1 + i), i == gFmtSel ? 1 : 0);
    }
    if (gFmtCount > 0) { extern void DrawControls(WindowPtr); SetPort((GrafPtr)dialog); DrawControls((WindowPtr)dialog); }

    /* Modal event loop: this loop owns the pointer, so it draws it (without this the arrow
     * smears across the dialog as it moves) */
    extern void UpdateCursorDisplay(void);
    extern void CursorManager_ForceVisible(void);
    CursorManager_ForceVisible();
    gListRowIconHook = SF_RowIcon;
    while (!done) {
        UpdateCursorDisplay();
        if (GetNextEvent(everyEvent, &event)) {
            /* Return and Escape reach the default and Cancel buttons.
             *
             * This used to be done by a second event loop, in CustomGetFile
             * and CustomPutFile, which called WaitNextEvent before this one.
             * Two loops pulling from one event stream: anything that loop
             * fetched and did not recognise as a keystroke was dropped on the
             * floor, so clicks on Cancel and Open never reached here and the
             * dialog ignored its own buttons. This loop owns the stream now. */
            if (event.what == keyDown || event.what == autoKey) {
                SInt16 keyItem = 0;
                if (DM_HandleDialogKey((WindowPtr)dialog, &event, &keyItem)) {
                    *itemHit = keyItem;
                    done = true;
                    continue;
                }
                {   /* the Dialog Manager's own lookup finds no default button here: Return and Enter are Open/Save, Escape and Command-period are Cancel */
                    char kc = (char)(event.message & 0xFF);
                    if (kc == '\r' || kc == 0x03) { gSelectedIndex = SF_SelectedRow(); *itemHit = sfItemOpenButton; done = true; continue; }
                    if ((unsigned char)kc == 0x1B || ((event.modifiers & cmdKey) && kc == '.')) { *itemHit = sfItemCancelButton; done = true; continue; }
                }
            }

            if (IsDialogEvent(&event)) {
                if (DialogSelect(&event, &whichDialog, &item)) {
                    if (whichDialog == dialog) {
                        SF_HAL_LOG_DEBUG("StandardFile HAL: Dialog item hit: %d\n", item);
                        if (gFmtCount > 0 && item >= kFmtFirstItem + 1 && item <= kFmtFirstItem + gFmtCount) {   /* a format: it alone is on */
                            gFmtSel = (short)(item - kFmtFirstItem - 1);
                            for (short i = 0; i < gFmtCount; i++) {
                                SetDialogItemRefCon(dialog, (SInt16)(kFmtFirstItem + 1 + i), i == gFmtSel ? 1 : 0);
                                InvalDialogItem(dialog, (SInt16)(kFmtFirstItem + 1 + i));
                            }
                        }

                        /* Handle button clicks.
                         *
                         * The default button is reported and the loop exits;
                         * what it means is the caller's to decide, because
                         * only the caller knows which dialog this is.
                         * CustomGetFile already checks whether the selection
                         * is a folder and navigates into it, and CustomPutFile
                         * reads the name field - neither of which this loop
                         * can tell apart. It used to decide for them, and
                         * required a selected row in the list before it would
                         * report the button at all: a Save has no list
                         * selection, so clicking Save did nothing and the
                         * dialog sat there. */
                        if (item == sfItemOpenButton) {
                            gSelectedIndex = SF_SelectedRow();
                            *itemHit = sfItemOpenButton;
                            done = true;
                        } else if (item == sfItemCancelButton) {
                            /* Cancel button */
                            *itemHit = sfItemCancelButton;
                            done = true;
                        }
                        /* Handle other items like Eject, Desktop, etc. */
                    }
                }
            }

            {
                /* Update and key handling used to sit in an else branch of
                 * "is this a dialog event". Update events are dialog events,
                 * so they always took the other branch and the redraw written
                 * for them could never run - which is why the Open dialog's
                 * file list was populated, drawn once, and then wiped by the
                 * dialog's own repaint with nothing to put it back. The cases
                 * below already check which window an event names, so they
                 * run for every event. */

                /* Handle list control interactions */
                if (gFileListHandle && event.what == mouseDown) {
                    Point localPt = event.where;
                    WindowPtr eventWindow = NULL;
                    if (FindWindow(event.where, &eventWindow) == inContent) {
                        if (eventWindow == (WindowPtr)dialog) {
                            GlobalToLocal(&localPt);

                            /* Try to handle list click */
                            if (LClick(gFileListHandle, localPt, event.modifiers, &listItem)) {
                                gSelectedIndex = listItem - 1;  /* Convert to 0-indexed */
                                SF_HAL_LOG_DEBUG("StandardFile HAL: List item clicked: %d (selected %d)\n",
                                       listItem, gSelectedIndex);

                                /* Check for double-click */
                                if (LClick(gFileListHandle, localPt, event.modifiers, &listItem)) {
                                    /* Double-click detected */
                                    gSelectedIndex = SF_SelectedRow();
                            if (gSelectedIndex >= 0 && gSelectedIndex < gFileListCount) {
                                        if (gFileListArray[gSelectedIndex].isFolder) {
                                            /* Navigate into folder */
                                            SF_HAL_LOG_DEBUG("StandardFile HAL: Double-click navigating into folder\n");
                                            StandardFile_HAL_NavigateToFolder(&gFileListArray[gSelectedIndex].spec);
                                            *itemHit = sfItemOpenButton;
                                            done = true;
                                        } else {
                                            /* Double-click on file = Open */
                                            *itemHit = sfItemOpenButton;
                                            done = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                /* Handle other event types (update, activate, etc.) */
                switch (event.what) {
                    case updateEvt: {
                        /* Redraw list when window is updated */
                        if ((WindowPtr)dialog == (WindowPtr)(uintptr_t)event.message) {
                            if (gFileListHandle) {
                                LDraw(gFileListHandle);
                            }
                        }
                        break;
                    }

                    case keyDown:
                    case autoKey: {
                        char key = event.message & charCodeMask;
                        if (event.modifiers & cmdKey) {
                            /* Command-key shortcuts */
                            if (key == '.') {
                                /* Cmd-Period = Cancel */
                                *itemHit = sfItemCancelButton;
                                done = true;
                            }
                        } else {
                            /* Regular keys - forward to list */
                            switch (key) {
                                case 0x1E:  /* Up arrow key */
                                    /* Move selection up */
                                    if (gSelectedIndex > 0) {
                                        gSelectedIndex--;
                                        Cell cell = {0, gSelectedIndex};
                                        LSetSelect(gFileListHandle, true, cell);
                                        LDraw(gFileListHandle);
                                    }
                                    break;

                                case 0x1F:  /* Down arrow key */
                                    /* Move selection down */
                                    if (gFileListCount > 0 && gSelectedIndex < gFileListCount - 1) {
                                        gSelectedIndex++;
                                        Cell cell = {0, gSelectedIndex};
                                        LSetSelect(gFileListHandle, true, cell);
                                        LDraw(gFileListHandle);
                                    }
                                    break;

                                case '\r':
                                case 0x03:
                                    /* Return/Enter = Open */
                                    gSelectedIndex = SF_SelectedRow();
                            if (gSelectedIndex >= 0 && gSelectedIndex < gFileListCount) {
                                        if (gFileListArray[gSelectedIndex].isFolder) {
                                            StandardFile_HAL_NavigateToFolder(&gFileListArray[gSelectedIndex].spec);
                                            *itemHit = sfItemOpenButton;
                                        } else {
                                            *itemHit = sfItemOpenButton;
                                        }
                                        done = true;
                                    }
                                    break;

                                case 0x1B:
                                    /* Escape = Cancel */
                                    *itemHit = sfItemCancelButton;
                                    done = true;
                                    break;
                                default: break;
                            }
                        }
                        break;
                    }
                    default: break;
                }
            }
        }

        /* Yield to system */
        SystemTask();
    }

    gListRowIconHook = NULL;
    { extern void CursorManager_ForceVisible(void); CursorManager_ForceVisible(); }   /* whatever hid the pointer during the dialog must not outlive it */
    SF_HAL_LOG_DEBUG("StandardFile HAL: RunDialog exiting with item %d\n", *itemHit);
}

/*
 * StandardFile_HAL_ClearFileList - Clear the file list
 */
void StandardFile_HAL_ClearFileList([[maybe_unused]] DialogPtr dialog) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: ClearFileList\n");

    /* Clear list rows from ListHandle */
    if (gFileListHandle) {
        short rows = (*gFileListHandle)->dataBounds.bottom - (*gFileListHandle)->dataBounds.top;
        if (rows > 0) {
            LDelRow(gFileListHandle, rows, 0);
        }
    }

    /* Clear data */
    gFileListCount = 0;
    gSelectedIndex = -1;
}

/*
 * StandardFile_HAL_AddFileToList - Add a file to the list
 */
void StandardFile_HAL_AddFileToList([[maybe_unused]] DialogPtr dialog, const FSSpec *spec, OSType fileType) {
    if (!spec) return;

    /* Check if we need to expand the array */
    if (gFileListCount >= gFileListCapacity) {
        /* Check for integer overflow in doubling capacity */
        if ((size_t)(gFileListCapacity) > (SIZE_MAX / (2 * sizeof(FileListEntry)))) {   /* as size_t: a negative count is caught too */
            gFileListCapacity = 0;
            gFileListCount = 0;
            return;
        }

        Size oldSize = gFileListCapacity * sizeof(FileListEntry);
        gFileListCapacity *= 2;
        FileListEntry* newArray = (FileListEntry*)NewPtr(gFileListCapacity * sizeof(FileListEntry));
        if (!newArray) {
            gFileListCapacity = 0;
            gFileListCount = 0;
            return;
        }
        if (gFileListArray) {
            BlockMove(gFileListArray, newArray, oldSize);
            DisposePtr((Ptr)gFileListArray);
        }
        gFileListArray = newArray;
    }

    /* Determine if this is a folder by checking with File Manager */
    CInfoPBRec pb;
    memset(&pb, 0, sizeof(pb));
    pb.ioNamePtr = (StringPtr)(uintptr_t)spec->name;
    pb.ioVRefNum = spec->vRefNum;
    pb.u.dirInfo.ioDrDirID = spec->parID;
    pb.u.hFileInfo.ioFDirIndex = 0;

    Boolean isFolder = false;
    if (PBGetCatInfoSync(&pb) == noErr) {
        isFolder = (pb.u.hFileInfo.ioFlAttrib & 0x10) != 0;  /* 0x10 = directory bit */
    }

    /* Add to data array */
    gFileListArray[gFileListCount].spec = *spec;
    gFileListArray[gFileListCount].fileType = fileType;
    gFileListArray[gFileListCount].isFolder = isFolder;

    SF_HAL_LOG_DEBUG("StandardFile HAL: AddFileToList [%d] name='%.*s' type='%.4s' isFolder=%d\n",
           gFileListCount, spec->name[0], spec->name + 1,
           OSTypeToStr(fileType).s, isFolder);

    /* Add row to list display */
    if (gFileListHandle) {
        /* Add a new row at the end of the list */
        LAddRow(gFileListHandle, 1, gFileListCount);

        /* Build display string: "[folder] Name" or "Name (TYPE)" */
        Str255 displayStr;
        BlockMove(spec->name, displayStr, spec->name[0] + 1);        /* the row's icon says what it is */

        /* Set cell content */
        Cell cell = {0, gFileListCount};
        LSetCell(gFileListHandle, &displayStr[1], displayStr[0], cell);
    }

    gFileListCount++;
}

/*
 * StandardFile_HAL_UpdateFileList - Refresh the file list display
 */
void StandardFile_HAL_UpdateFileList([[maybe_unused]] DialogPtr dialog) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: UpdateFileList count=%d\n", gFileListCount);

    /* Redraw the list control */
    if (gFileListHandle) {
        LDraw(gFileListHandle);
    }
}

/*
 * StandardFile_HAL_SelectFile - Select a file in the list
 */
void StandardFile_HAL_SelectFile([[maybe_unused]] DialogPtr dialog, short index) {
    if (index >= 0 && index < gFileListCount) {
        gSelectedIndex = index;

        /* Update list selection */
        if (gFileListHandle) {
            Cell cell = {0, index};
            LSetSelect(gFileListHandle, true, cell);
        }

        SF_HAL_LOG_DEBUG("StandardFile HAL: SelectFile index=%d name='%.*s'\n",
               index, gFileListArray[index].spec.name[0], gFileListArray[index].spec.name + 1);
    } else {
        gSelectedIndex = -1;

        /* Clear selection */
        if (gFileListHandle) {
            Cell cell = {0, 0};
            LSetSelect(gFileListHandle, false, cell);
        }

        SF_HAL_LOG_DEBUG("StandardFile HAL: SelectFile index=%d (invalid, cleared)\n", index);
    }
}

/*
 * StandardFile_HAL_GetSelectedFile - Get the selected file index
 */
short StandardFile_HAL_GetSelectedFile([[maybe_unused]] DialogPtr dialog) {
    /* Ask the list rather than trusting the mirror. */
    gSelectedIndex = SF_SelectedRow();
    SF_HAL_LOG_DEBUG("StandardFile HAL: GetSelectedFile returning %d\n", gSelectedIndex);
    return gSelectedIndex;
}

/*
 * Get selected file spec
 */
const FSSpec* StandardFile_HAL_GetSelectedFileSpec(void) {
    gSelectedIndex = SF_SelectedRow();
                            if (gSelectedIndex >= 0 && gSelectedIndex < gFileListCount) {
        return &gFileListArray[gSelectedIndex].spec;
    }
    return NULL;
}

/*
 * StandardFile_HAL_SetSaveFileName - Set the save file name field
 */
void StandardFile_HAL_SetSaveFileName(DialogPtr dialog, ConstStr255Param name) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: SetSaveFileName name='%s'\n", name ? name : "(null)");
    if (!dialog || !name || name[0] == 0) return;

    /* Set text of the filename edit text item (item 7 by convention) */
    short itemType;
    Handle itemHandle;
    Rect itemBox;
    GetDialogItem(dialog, 7, &itemType, &itemHandle, &itemBox);

    if (itemHandle) {
        SetDialogItemText(itemHandle, (ConstStr255Param)name);
    }
}

/*
 * StandardFile_HAL_GetSaveFileName - Get the save file name from field
 */
void StandardFile_HAL_GetSaveFileName(DialogPtr dialog, Str255 name) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: GetSaveFileName\n");

    if (!name) return;

    /* Read the name out of the dialog's own text field.
     *
     * This used to return either the selected list item's name or the literal
     * "Untitled", and never looked at the field at all - so whatever was typed
     * showed on screen and was then thrown away, and every save through the
     * dialog used the default name. The field is where the name lives. */
    if (dialog) {
        short itemType = 0;
        Handle itemHandle = NULL;
        Rect itemRect;

        GetDialogItem(dialog, sfItemFileNameTextEdit, &itemType, &itemHandle, &itemRect);
        if (itemHandle) {
            GetDialogItemText(itemHandle, name);
            if (name[0] > 0) {
                return;
            }
        }
    }

    /* An empty field falls back to the selected file, then to the default,
     * so Save never comes back with nothing to write to. */
    gSelectedIndex = SF_SelectedRow();
    if (gSelectedIndex >= 0 && gSelectedIndex < gFileListCount) {
        BlockMove(gFileListArray[gSelectedIndex].spec.name, name,
                  gFileListArray[gSelectedIndex].spec.name[0] + 1);
    } else {
        const char *defaultName = "Untitled";
        int len = strlen(defaultName);
        name[0] = (unsigned char)len;
        memcpy(name + 1, defaultName, len);
    }
}

/*
 * StandardFile_HAL_ConfirmReplace - Ask user to confirm file replacement
 */
Boolean StandardFile_HAL_ConfirmReplace(ConstStr255Param fileName) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: ConfirmReplace file='%s'\n", fileName ? fileName : "(null)");

    /* Show confirmation alert: "Replace existing file?" */

    unsigned char msg[128];
    unsigned char empty[] = "\x00";
    int len = 0;
    const char *prefix = "Replace existing \xD2";
    while (*prefix && len < 100) msg[1 + len++] = *prefix++;
    if (fileName) {
        int nameLen = fileName[0];
        if (nameLen > 60) nameLen = 60;
        for (int i = 0; i < nameLen && len < 120; i++)
            msg[1 + len++] = fileName[1 + i];
    }
    msg[1 + len++] = '\xD3';
    msg[1 + len++] = '?';
    msg[0] = (unsigned char)len;

    ParamText(msg, empty, empty, empty);
    short result = CautionAlert(131, NULL);

    /* Button 1 = Replace, Button 2 = Cancel */
    return (result == 1);
}

/*
 * StandardFile_HAL_GetDefaultLocation - Get default save/open location
 */
static short gStartV; static long gStartDir; static Boolean gStartSet;
void StandardFile_SetStartFolder(short vRefNum, long dirID) { gStartV = vRefNum; gStartDir = dirID; gStartSet = true; }

OSErr StandardFile_HAL_GetDefaultLocation(short *vRefNum, long *dirID) {
    if (gStartSet) {                                   /* a caller asked for a folder: once */
        gStartSet = false;
        if (vRefNum) *vRefNum = gStartV;
        if (dirID) *dirID = gStartDir;
        return noErr;
    }
    SF_HAL_LOG_DEBUG("StandardFile HAL: GetDefaultLocation\n");
    /* Declared in FS/vfs.h as returning VRefNum, which is 32 bits wide. A
     * local extern here said short, cutting the top half off. The caller's
     * out parameter is a short, so the value still narrows - but it narrows
     * once, where it is visible, rather than silently at the call. */
    if (vRefNum) *vRefNum = (short)VFS_GetBootVRef();
    if (dirID) *dirID = 2;  /* Root directory */
    return noErr;
}

/*
 * StandardFile_HAL_EjectVolume - Eject the current volume
 */
OSErr StandardFile_HAL_EjectVolume([[maybe_unused]] short vRefNum) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: EjectVolume vRefNum=%d\n", vRefNum);
    /* Stub: not implemented */
    return noErr;
}

/*
 * StandardFile_HAL_NavigateToDesktop - Navigate to Desktop folder
 */
OSErr StandardFile_HAL_NavigateToDesktop(short *vRefNum, long *dirID) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: NavigateToDesktop\n");
    if (vRefNum) *vRefNum = VFS_GetBootVRef();
    if (dirID) *dirID = 2;  /* Root directory (desktop level) */
    return noErr;
}

/* StandardFile_HAL_HandleDirPopup is now defined below after NavigateToFolder */

/*
 * StandardFile_HAL_GetNewFolderName - Prompt for new folder name
 */
Boolean StandardFile_HAL_GetNewFolderName(Str255 folderName) {
    SF_HAL_LOG_DEBUG("StandardFile HAL: GetNewFolderName\n");
    /* Stub: return default folder name */
    if (folderName) {
        const char *defaultName = "New Folder";
        int len = strlen(defaultName);
        folderName[0] = len;
        memcpy(folderName + 1, defaultName, len);
    }
    return true;
}

/* NOTE: File Manager functions (PBGetCatInfoSync, HGetFInfo, DirCreate)
 * are provided by FileManager.c, not the HAL */

/*
 * StandardFile_HAL_NavigateToFolder - Navigate to a folder
 * Called internally when user double-clicks a folder
 */
static void StandardFile_HAL_NavigateToFolder(const FSSpec *folderSpec) {
    if (!folderSpec) return;

    /* Get the dirID of this folder */
    CInfoPBRec pb;
    memset(&pb, 0, sizeof(pb));
    pb.ioNamePtr = (StringPtr)(uintptr_t)folderSpec->name;
    pb.ioVRefNum = folderSpec->vRefNum;
    pb.u.dirInfo.ioDrDirID = folderSpec->parID;
    pb.u.hFileInfo.ioFDirIndex = 0;

    if (PBGetCatInfoSync(&pb) == noErr) {
        if (pb.u.hFileInfo.ioFlAttrib & 0x10) {  /* It's a folder */
            gCurrentVRefNum = folderSpec->vRefNum;
            gCurrentDirID = pb.u.dirInfo.ioDrDirID;
            gNavigationRequested = true;
            SF_HAL_LOG_DEBUG("StandardFile HAL: Navigated to folder dirID=%ld\n", gCurrentDirID);
        }
    }
}

/*
 * StandardFile_HAL_HandleDirPopup - the folder pop-up: drop the path from the folder
 * being shown up to its volume and go to the one chosen.
 *
 * selectedDir is in and out: the caller passes the folder being shown and gets the
 * chosen one back; the return value is true when that is a different folder. Both
 * the volume and the folder come from the caller - one record of where the dialog is.
 */
enum { kMaxPathMenu = 16, kPathMenuID = 32100 };

Boolean StandardFile_HAL_HandleDirPopup(DialogPtr dialog, short vRefNum,
                                        long *selectedDir) {
    long dirs[kMaxPathMenu];
    char names[kMaxPathMenu][64];
    short count = 0;

    if (!dialog || !selectedDir) return false;

    /* the folder itself, then each parent in turn, up to the volume root */
    long dir = *selectedDir;
    while (count < kMaxPathMenu) {
        long parent = 0;
        if (!SF_DirInfo(vRefNum, dir, names[count], sizeof names[count], &parent)) break;
        dirs[count++] = dir;
        if (dir == fsRtDirID || parent == 0 || parent == dir) break;
        dir = parent;
    }
    if (count < 2) return false;                                  /* already at the top: nothing to choose */

    MenuHandle menu = NewMenu(kPathMenuID, (ConstStr255Param)"\1p");
    if (!menu) return false;
    for (short i = 0; i < count; i++) {
        AppendMenu(menu, (ConstStr255Param)"\1x");                                  /* the name goes in as text, so characters like ; and ( stay literal */
        Str255 pn; size_t n = strlen(names[i]);
        pn[0] = (unsigned char)n; memcpy(pn + 1, names[i], n);
        SetMenuItemText(menu, (short)(i + 1), pn);
    }
    InsertMenu(menu, -1);

    GrafPtr save; GetPort(&save); SetPort((GrafPtr)dialog);
    Point at; at.v = gPopupRect.top; at.h = gPopupRect.left;
    LocalToGlobal(&at);
    long choice = TrackMenu(kPathMenuID, &at);
    SetPort(save);

    DeleteMenu(kPathMenuID);
    DisposeMenu(menu);

    short picked = (short)(choice & 0xFFFF);
    if (picked < 2 || picked > count) return false;               /* none, or the folder already shown */
    *selectedDir = dirs[picked - 1];
    return true;
}
