/*
 * GetInfo.c - Get Info Window Implementation
 *
 * Displays file/folder information dialog similar to System 7.1 Get Info.
 * Shows name, kind, size, location, dates, type/creator codes.
 */

#include <stdlib.h>
#include "Finder/clipping.h"
#include <string.h>
#include <stdio.h>

#include "SystemTypes.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "FS/vfs.h"
#include "FS/hfs_types.h"
#include "Finder/FinderLogging.h"
#include "Finder/GetInfo.h"
#include "Posix/Accounts.h"
#include "EventManager/EventManager.h"
#include "LocaleManager/StringIDs.h"
#include "LocaleManager/LocaleManager.h"
#include "ProcessMgr/ProcessMgr.h"

/* Forward declarations */

#define kGetInfoRefCon 0x47494E46  /* 'GINF' */

/* Global Get Info window */
static WindowPtr sGetInfoWin = NULL;
static CatEntry sCurrentEntry = {0};
static Boolean sHasEntry = false;

/*
 * FormatFileSize - Format file size as human-readable string
 */
static void FormatFileSize(uint32_t bytes, char* out, size_t outSize) {
    if (bytes < 1024) {
        snprintf(out, outSize, "%u bytes", (unsigned int)bytes);
    } else if (bytes < 1024 * 1024) {
        snprintf(out, outSize, "%u KB", (unsigned int)(bytes / 1024));
    } else {
        snprintf(out, outSize, "%.1f MB", bytes / (1024.0 * 1024.0));
    }
}

/*
 * FormatMacDate - Format a Mac OS date (seconds since Jan 1, 1904) as a
 * human-readable string matching classic Finder style: "Mon, Jan 1, 1904, 12:00 AM"
 */
static void FormatMacDate(uint32_t macTime, char* out, size_t outSize) {
    if (macTime == 0) {
        snprintf(out, outSize, "-");
        return;
    }

    /* Mac epoch is Jan 1, 1904. Convert to year/month/day manually. */
    uint32_t secs = macTime;

    /* Extract time of day */
    uint32_t secsInDay = secs % 86400;
    uint32_t totalDays = secs / 86400;
    short hour = secsInDay / 3600;
    short minute = (secsInDay % 3600) / 60;

    /* AM/PM */
    const char* ampm = (hour < 12) ? "AM" : "PM";
    short hour12 = hour % 12;
    if (hour12 == 0) hour12 = 12;

    /* Calculate year/month/day from days since 1904-01-01 */
    short year = 1904;
    while (1) {
        short daysInYear = 365;
        if ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)
            daysInYear = 366;
        if (totalDays < (uint32_t)daysInYear) break;
        totalDays -= daysInYear;
        year++;
    }

    static const short daysInMonth[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    static const char* monthNames[] = {
        "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"
    };
    short month = 0;
    for (month = 0; month < 12; month++) {
        short dim = daysInMonth[month];
        if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
            dim = 29;
        if (totalDays < (uint32_t)dim) break;
        totalDays -= dim;
    }
    short day = totalDays + 1;

    snprintf(out, outSize, "%s %d, %d, %d:%02d %s",
             monthNames[month], day, year, hour12, minute, ampm);
}

/*
 * FormatOSType - Format OSType (4-char code) as string
 */
static void FormatOSType(uint32_t type, char* out) {
    out[0] = (type >> 24) & 0xFF;
    out[1] = (type >> 16) & 0xFF;
    out[2] = (type >> 8) & 0xFF;
    out[3] = type & 0xFF;
    out[4] = '\0';
}


/*
 * A label from the Get Info string list, as a C string.
 *
 * These were English literals compiled into the drawing code while the
 * translations sat unused in the resource - the same fault the Finder's menus
 * had. The list already carries every one of them.
 */
static const char* GetInfo_Label(SInt16 which)
{
    static Str255 buf;

    static char cstr[256];

    GetLocalizedString(buf, kSTRListFinderGetInfo, which);
    int len = buf[0];
    if (len > 255) len = 255;
    memcpy(cstr, &buf[1], len);
    cstr[len] = '\0';
    return cstr;
}


/*
 * GetInfo_CreateWindow - Create Get Info window
 */
static void GetInfo_CreateWindow(void) {
    Rect bounds;
    unsigned char title[64];

    if (sGetInfoWin) {
        return;
    }

    /* Position window (smaller than About box) */
    bounds.top = 80;
    bounds.left = 100;
    bounds.bottom = bounds.top + 300;  /* Height: 300 pixels */
    bounds.right = bounds.left + 400;  /* Width: 400 pixels */

    /* A placeholder; GetInfo_SetTitle puts the real one on before it shows. */
    title[0] = 4;
    memcpy(&title[1], "Info", 4);

    sGetInfoWin = NewWindow(NULL, &bounds, title,
                           1,  /* visible */
                           0,  /* documentProc */
                           (WindowPtr)-1,
                           1,  /* Has close box */
                           kGetInfoRefCon);

    if (!sGetInfoWin) {
        FINDER_LOG_DEBUG("GetInfo: Failed to create window\n");
        return;
    }

    FINDER_LOG_DEBUG("GetInfo: Created window at 0x%08x\n", (unsigned int)P2UL(sGetInfoWin));
}

/*
 * GetInfo_Show - Show Get Info for a catalog entry
 */
static int sPage;   /* 0 General Information, 1 Security */

static void show_page(VRefNum vref, FileID fileID, int page) {
    CatEntry entry;

    FINDER_LOG_DEBUG("GetInfo: Show for fileID=%d vref=%d\n", (int)fileID, (int)vref);

    /* Fetch catalog entry from VFS */
    if (!VFS_GetByID(vref, fileID, &entry)) {
        FINDER_LOG_DEBUG("GetInfo: Failed to get catalog entry\n");
        return;
    }

    /* Store entry data */
    sPage = page;
    sCurrentEntry = entry;
    sHasEntry = true;

    /* Create window if needed */
    if (!sGetInfoWin) {
        GetInfo_CreateWindow();
    }

    if (!sGetInfoWin) {
        return;
    }

    /* System 7 titles this window "<name> Info". The window is created once
     * and reused for whatever is asked about next, so the title has to be set
     * here, where the entry changes, rather than where the window is made -
     * it read a bare "Info" for every file. */
    {
        Str255 winTitle;
        const char* suffix = page == 1 ? "Security" : GetInfo_Label(kStrInfoTitle);
        int nameLen = (int)strlen(sCurrentEntry.name);
        int sufLen = (int)strlen(suffix);

        if (nameLen > 255 - sufLen - 1) nameLen = 255 - sufLen - 1;
        memcpy(&winTitle[1], sCurrentEntry.name, nameLen);
        winTitle[1 + nameLen] = ' ';
        memcpy(&winTitle[2 + nameLen], suffix, sufLen);
        winTitle[0] = (unsigned char)(nameLen + 1 + sufLen);
        SetWTitle(sGetInfoWin, winTitle);
    }

    /* Bring to front */
    BringToFront(sGetInfoWin);
    SelectWindow(sGetInfoWin);

    /* Request update */
    PostEvent(updateEvt, (unsigned long)(uintptr_t)sGetInfoWin);

    FINDER_LOG_DEBUG("GetInfo: Window shown\n");
}

void GetInfo_Show(VRefNum vref, FileID fileID) { show_page(vref, fileID, 0); }
void GetInfo_ShowSecurity(VRefNum vref, FileID fileID) { show_page(vref, fileID, 1); }

/* One permission box: a square, crossed when the bit is set. Dimmed look: it cannot be changed until root can be elevated to. */
static void perm_box(short x, short y, bool on) {
    Rect r; SetRect(&r, x, y - 10, x + 12, y + 2);
    FrameRect(&r);
    if (on) { MoveTo(x + 2, y - 8); LineTo(x + 9, y - 1); MoveTo(x + 9, y - 8); LineTo(x + 2, y - 1); }
}

static void draw_security(WindowPtr w) {
    char buf[96], nm[40];
    short y = 40;
    const char* kind = sCurrentEntry.kind == kNodeDir ? "folder" : "file";
    MoveTo(20, y); snprintf(buf, sizeof buf, "Name: %s (%s)", sCurrentEntry.name, kind); DrawText(buf, 0, (short)strlen(buf)); y += 22;
    if (!Accounts_NameOf(false, sCurrentEntry.ownerID, nm, sizeof nm)) snprintf(nm, sizeof nm, sCurrentEntry.ownerID ? "uid %u" : "unknown", (unsigned)sCurrentEntry.ownerID);
    MoveTo(20, y); snprintf(buf, sizeof buf, "Owner: %s", nm); DrawText(buf, 0, (short)strlen(buf)); y += 18;
    if (!Accounts_NameOf(true, sCurrentEntry.groupID, nm, sizeof nm)) snprintf(nm, sizeof nm, sCurrentEntry.groupID ? "gid %u" : "unknown", (unsigned)sCurrentEntry.groupID);
    MoveTo(20, y); snprintf(buf, sizeof buf, "Group: %s", nm); DrawText(buf, 0, (short)strlen(buf)); y += 26;

    static const char* const who[3] = { "Owner", "Group", "Others" };
    static const char* const what[3] = { "Read", "Write", "Execute" };
    MoveTo(20, y); DrawText("Permissions", 0, 11);
    for (int c = 0; c < 3; c++) { MoveTo((short)(120 + c * 70), y); DrawText(what[c], 0, (short)strlen(what[c])); }
    y += 6; MoveTo(20, y); LineTo(w->port.portRect.right - 20, y); y += 18;
    for (int r = 0; r < 3; r++) {
        MoveTo(20, y); DrawText(who[r], 0, (short)strlen(who[r]));
        for (int c = 0; c < 3; c++) perm_box((short)(120 + c * 70), y, (sCurrentEntry.mode >> (8 - r * 3 - c)) & 1);
        y += 20;
    }
    y += 8;
    {   /* rwxr-xr-x and the octal number, as ls and chmod show them */
        char s[10]; for (int i = 0; i < 9; i++) s[i] = (sCurrentEntry.mode >> (8 - i)) & 1 ? "rwxrwxrwx"[i] : '-'; s[9] = 0;
        MoveTo(20, y); snprintf(buf, sizeof buf, "Mode: %s (%03o)", s, (unsigned)(sCurrentEntry.mode & 0777)); DrawText(buf, 0, (short)strlen(buf)); y += 24;
    }
    MoveTo(20, y); DrawText("Changing owner, group or permissions needs root.", 0, 49);
}

/*
 * GetInfo_CloseIf - Close Get Info window if it matches
 */
Boolean GetInfo_CloseIf(WindowPtr w) {
    if (!w || w != sGetInfoWin) {
        return false;
    }

    FINDER_LOG_DEBUG("GetInfo: Closing window\n");
    DisposeWindow(sGetInfoWin);
    sGetInfoWin = NULL;
    sHasEntry = false;
    return true;
}

/*
 * GetInfo_HandleUpdate - Redraw Get Info window contents
 */
Boolean GetInfo_HandleUpdate(WindowPtr w) {
    GrafPtr savedPort;
    Rect contentRect;
    char buf[256];
    short y;

    if (!w || w != sGetInfoWin || !sHasEntry) {
        return false;
    }

    FINDER_LOG_DEBUG("GetInfo: HandleUpdate called\n");

    /* Save current port and set to our window */
    GetPort(&savedPort);
    SetPort((GrafPtr)w);

    /* Get content rect */
    contentRect = w->port.portRect;
    contentRect.top = 20;  /* Skip title bar */

    /* Clear background */
    EraseRect(&contentRect);

    if (sPage == 1) { draw_security(w); SetPort(savedPort); return true; }

    /* Draw information */
    y = contentRect.top + 20;

    /* Name */
    MoveTo(20, y);
    snprintf(buf, sizeof(buf), "Name: %s", sCurrentEntry.name);
    DrawText(buf, 0, strlen(buf));
    y += 20;

    /* Kind — use type code for more specific descriptions */
    {
        const char* kindStr = "document";
        char clipKind[32];
        if (sCurrentEntry.kind == kNodeDir) {
            kindStr = "folder";
        } else if (Clipping_KindName(sCurrentEntry.type, clipKind, sizeof clipKind)) {
            kindStr = clipKind;
        } else {
            switch (sCurrentEntry.type) {
                case 0x4150504C: kindStr = "application"; break;
                case 0x54455854: kindStr = "text document"; break;
                case 0x50494354: kindStr = "picture"; break;
                case 0x41494646: kindStr = "AIFF sound"; break;
                case 0x4D6F6F56: kindStr = "QuickTime movie"; break;
                case 0x63646576: kindStr = "control panel"; break;
                case 0x494E4954: kindStr = "extension"; break;
                case 0x736E6420: kindStr = "sound"; break;
                case 0x464F4E54: kindStr = "font"; break;
                case 0x73756974: kindStr = "suitcase"; break;
                case 0x616C6973: kindStr = "alias"; break;
                default: break;
            }
        }
        MoveTo(20, y);
        snprintf(buf, sizeof(buf), "%s %s", GetInfo_Label(kStrInfoKind), kindStr);
        DrawText(buf, 0, strlen(buf));
    }
    y += 20;

    /* Size (for files) or Contents (for folders) */
    if (sCurrentEntry.kind == kNodeFile) {
        MoveTo(20, y);
        char sizeStr[64];
        FormatFileSize(sCurrentEntry.size, sizeStr, sizeof(sizeStr));
        snprintf(buf, sizeof(buf), "%s %s", GetInfo_Label(kStrInfoSize), sizeStr);
        DrawText(buf, 0, strlen(buf));
        y += 20;

        MoveTo(20, y);
        snprintf(buf, sizeof(buf), "     (%u bytes)", (unsigned int)sCurrentEntry.size);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    } else if (sCurrentEntry.kind == kNodeDir) {
        /* For folders, show item count */

        CatEntry countEntries[128];
        int folderItemCount = 0;
        VFS_Enumerate(VFS_GetBootVRef(), sCurrentEntry.id, countEntries, 128, &folderItemCount);

        MoveTo(20, y);
        if (folderItemCount == 1) {
            snprintf(buf, sizeof(buf), "Contains: 1 item");
        } else {
            snprintf(buf, sizeof(buf), "Contains: %d items", folderItemCount);
        }
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Where - the volume the item is actually on, rather than the boot
     * volume's name spelled out in the code. */
    {
        VolumeControlBlock vcb;
        const char* volName = "";

        if (VFS_GetVolumeInfo(VFS_GetBootVRef(), &vcb)) {
            volName = vcb.name;
        }
        MoveTo(20, y);
        snprintf(buf, sizeof(buf), "%s %s", GetInfo_Label(kStrInfoWhere), volName);
        DrawText(buf, 0, strlen(buf));
    }
    y += 20;

    /* Separator line */
    y += 4;
    MoveTo(20, y);
    LineTo(contentRect.right - 20, y);
    y += 10;

    /* Created date */
    if (sCurrentEntry.createTime != 0) {
        MoveTo(20, y);
        char dateStr[64];
        FormatMacDate(sCurrentEntry.createTime, dateStr, sizeof(dateStr));
        snprintf(buf, sizeof(buf), "%s %s", GetInfo_Label(kStrInfoCreated), dateStr);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Modified date */
    if (sCurrentEntry.modTime != 0) {
        MoveTo(20, y);
        char dateStr[64];
        FormatMacDate(sCurrentEntry.modTime, dateStr, sizeof(dateStr));
        snprintf(buf, sizeof(buf), "%s %s", GetInfo_Label(kStrInfoModified), dateStr);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Separator line */
    y += 4;
    MoveTo(20, y);
    LineTo(contentRect.right - 20, y);
    y += 10;

    /* Type (for files) */
    if (sCurrentEntry.kind == kNodeFile && sCurrentEntry.type != 0) {
        MoveTo(20, y);
        char typeStr[8];
        FormatOSType(sCurrentEntry.type, typeStr);
        snprintf(buf, sizeof(buf), "Type: %s", typeStr);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Creator (for files) */
    if (sCurrentEntry.kind == kNodeFile && sCurrentEntry.creator != 0) {
        MoveTo(20, y);
        char creatorStr[8];
        FormatOSType(sCurrentEntry.creator, creatorStr);
        snprintf(buf, sizeof(buf), "Creator: %s", creatorStr);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Locked status — shown as checkbox indicator */
    if (y + 20 < contentRect.bottom) {
        MoveTo(20, y);
        Boolean isLocked = (sCurrentEntry.flags & 0x01) != 0;  /* Bit 0 = locked */
        snprintf(buf, sizeof(buf), "Locked: %s", isLocked ? "\xC3 Yes" : "\xA0 No");
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* File ID */
    if (y + 20 < contentRect.bottom) {
        y += 4;
        MoveTo(20, y);
        LineTo(contentRect.right - 20, y);
        y += 10;
        MoveTo(20, y);
        snprintf(buf, sizeof(buf), "File ID: %u", (unsigned int)sCurrentEntry.id);
        DrawText(buf, 0, strlen(buf));
        y += 20;
    }

    /* Restore previous port */
    SetPort(savedPort);

    FINDER_LOG_DEBUG("GetInfo: Update complete\n");
    return true;
}

/*
 * GetInfo_IsInfoWindow - Check if window is the Get Info window
 */
Boolean GetInfo_IsInfoWindow(WindowPtr w) {
    return (w && w == sGetInfoWin);
}
