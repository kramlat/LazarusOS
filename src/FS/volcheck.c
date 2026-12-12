/* volcheck.c - see FS/volcheck.h. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "FS/volcheck.h"
#include "FS/vfs_ops.h"

enum { kListMax = 1024, kStackMax = 2048, kIdBits = 1 << 20, kChunk = 4096 };

static struct {
    bool running; VRefNum vref;
    DirID stack[kStackMax]; int sp;                 /* folders still to look at */
    CatEntry list[kListMax]; int listCount, listAt; DirID listDir;   /* the folder being looked at, and how far */
    uint8_t seenId[kIdBits / 8];                    /* catalog IDs met so far */
    char lines[kVolCheckLines][kVolCheckLineMax]; int nLines;
    int problems; uint32_t folders, files; uint64_t bytes;
    bool stackFull;
} g;

static void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* fmt, ...) {
    if (g.nLines >= kVolCheckLines) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(g.lines[g.nLines++], kVolCheckLineMax, fmt, ap);
    va_end(ap);
}

static void problem(const char* what, const char* name) {
    g.problems++;
    say("%s%s", what, name);
}

bool VolCheck_Begin(VRefNum vref) {
    VolumeControlBlock vcb;
    if (g.running || !VFS_GetVolumeInfo(vref, &vcb)) return false;
    memset(&g, 0, sizeof g);
    g.vref = vref; g.running = true;
    g.stack[g.sp++] = 2;                            /* the root */
    g.seenId[0] = 0;
    say("Checking the volume \"%s\".", vcb.name);
    return true;
}

/* Reads a fork from start to end; false if it cannot be read as far as it says it goes. */
static bool read_fork(FileID id, bool resource, uint64_t* total) {
    static uint8_t buf[kChunk];
    VFSFile* f = VFS_OpenFile(g.vref, id, resource);
    if (!f) return !resource ? false : true;        /* no resource fork is no fault */
    uint32_t size = VFS_GetFileSize(f), done = 0;
    bool ok = true;
    while (done < size) {
        uint32_t want = size - done < kChunk ? size - done : kChunk, got = 0;
        if (!VFS_ReadFile(f, buf, want, &got) || got != want) { ok = false; break; }
        done += got;
    }
    VFS_CloseFile(f);
    *total += done;
    return ok;
}

static void check_entry(const CatEntry* e) {
    if (e->name[0] == 0) problem("An item has no name.", "");
    else if (strchr(e->name, ':')) problem("A name contains a colon: ", e->name);
    if (e->parent != g.listDir) problem("The folder an item says it is in is not the one it is listed in: ", e->name);
    if (e->id < kIdBits) {
        if (g.seenId[e->id >> 3] & (1u << (e->id & 7))) problem("Two items have the same ID: ", e->name);
        g.seenId[e->id >> 3] |= (uint8_t)(1u << (e->id & 7));
    }
    for (int i = 0; i < g.listAt - 1; i++)
        if (strcmp(g.list[i].name, e->name) == 0) { problem("Two items in one folder have the same name: ", e->name); break; }
    if (e->kind == kNodeDir) {
        g.folders++;
        if (g.sp < kStackMax) g.stack[g.sp++] = (DirID)e->id; else g.stackFull = true;
    } else {
        g.files++;
        uint64_t n = 0;
        if (!read_fork(e->id, false, &n)) problem("The data fork cannot be read to its end: ", e->name);
        else if (n != e->size) problem("The data fork's size is not what the catalog says: ", e->name);
        if (!read_fork(e->id, true, &n)) problem("The resource fork cannot be read to its end: ", e->name);
        g.bytes += n;
    }
}

bool VolCheck_Step(void) {
    if (!g.running) return false;
    if (g.listAt >= g.listCount) {                  /* on to the next folder */
        if (g.sp == 0) {
            if (g.stackFull) problem("There are too many folders to check them all.", "");
            say("Looked at %u folders and %u files, %u KB read.", (unsigned)g.folders, (unsigned)g.files, (unsigned)(g.bytes / 1024));
            if (g.problems) say("%d problem(s) found.", g.problems);
            else say("The volume appears to be OK.");
            g.running = false;
            return false;
        }
        g.listDir = g.stack[--g.sp];
        g.listCount = 0; g.listAt = 0;
        if (!VFS_Enumerate(g.vref, g.listDir, g.list, kListMax, &g.listCount)) { problem("A folder cannot be listed.", ""); g.listCount = 0; }
        else if (g.listCount >= kListMax) say("A folder holds more items than can be checked at once.");
        return true;
    }
    check_entry(&g.list[g.listAt++]);
    return true;
}

int VolCheck_Lines(void) { return g.nLines; }
int VolCheck_Line(int i, char* out, int max) {
    if (i < 0 || i >= g.nLines || max <= 0) return -1;
    size_t n = strlen(g.lines[i]); if (n > (size_t)max - 1) n = (size_t)max - 1;
    memcpy(out, g.lines[i], n); out[n] = 0;
    return (int)n;
}
int VolCheck_Problems(void) { return g.problems; }
uint32_t VolCheck_Visited(void) { return g.folders + g.files; }
