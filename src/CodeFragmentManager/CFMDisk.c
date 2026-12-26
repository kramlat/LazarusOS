/*
 * CFMDisk.c - fragments from files: GetDiskFragment, and the System Folder:Extensions shared libraries
 *
 * A fragment file has the PEF container in its data fork and a 'cfrg' resource (ID 0) in its resource fork
 * saying which architecture it is (LO64) and where. GetDiskFragment reads the files through the VFS, which
 * reads them off the HFS+ volume the kernel mounts.
 */
#include "CodeFragments.h"
#include "StartupScreen/BootScreen.h"
#include "CodeFragmentManager/CFMDisk.h"
#include "FS/vfs.h"
#include "ToolboxROM_BootExt.h"
#include <string.h>
#include "Image/ImageMem.h"
#include "MemoryMgr/MemoryManager.h"
#include "System71StdLib.h"
#include "Toolbox/rom_client.h"
#include "StartupScreen/BootKeys.h"
#include "stdio.h"

/* boot diagnostics go straight to the serial port: serial_printf is filtered by the log level */
#define serial_printf(...) do { char _b[200]; snprintf(_b, sizeof _b, __VA_ARGS__); serial_puts(_b); } while (0)

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* Resource (type, id) of a classic resource fork, read on its own: the header and the map, then just that resource's bytes. A fork is
 * not read whole - an application's carries its icons and can run to megabytes, far more than is wanted in memory to find one resource.
 * The result is a Ptr the caller disposes; resNotFound (-192) when the fork has no such resource, fnfErr (-43) when there is no fork. */
static OSErr ReadResIn(VFSFile* f, uint32_t type, int id, uint8_t** out, uint32_t* size) {
    uint32_t fsz = VFS_GetFileSize(f), got = 0; uint8_t h[16];
    if (fsz < 30 || !VFS_ReadFile(f, h, 16, &got) || got != 16) return -192;
    uint32_t dataOff = be32(h), mapOff = be32(h + 4), dataLen = be32(h + 8), mapLen = be32(h + 12);
    if (mapLen < 30 || (uint64_t)mapOff + mapLen > fsz || (uint64_t)dataOff + dataLen > fsz) return -192;
    uint8_t* m = (uint8_t*)NewPtr(mapLen);
    if (!m) return cfragNoClientMemErr;
    if (!VFS_SeekFile(f, mapOff) || !VFS_ReadFile(f, m, mapLen, &got) || got != mapLen) { DisposePtr((Ptr)m); return -192; }
    uint32_t typeList = be16(m + 24), rel = 0; Boolean found = false;
    if (typeList + 2 <= mapLen) {
        uint32_t nTypes = (uint32_t)be16(m + typeList) + 1;
        for (uint32_t i = 0; i < nTypes && !found; i++) {
            const uint8_t* t = m + typeList + 2 + 8 * i;
            if ((uint64_t)typeList + 2 + 8 * (i + 1) > mapLen) break;
            if (be32(t) != type) continue;
            uint32_t count = (uint32_t)be16(t + 4) + 1, refOff = be16(t + 6);
            for (uint32_t j = 0; j < count; j++) {
                const uint8_t* r = m + typeList + refOff + 12 * j;
                if ((uint64_t)typeList + refOff + 12 * (j + 1) > mapLen) break;
                if ((int16_t)be16(r) != id) continue;
                rel = ((uint32_t)r[5] << 16 | r[6] << 8 | r[7]); found = true; break;
            }
        }
    }
    DisposePtr((Ptr)m);
    if (!found || (uint64_t)dataOff + rel + 4 > fsz) return -192;
    uint8_t lb[4];
    if (!VFS_SeekFile(f, dataOff + rel) || !VFS_ReadFile(f, lb, 4, &got) || got != 4) return -192;
    uint32_t len = be32(lb);
    if ((uint64_t)dataOff + rel + 4 + len > fsz) return -192;
    uint8_t* b = (uint8_t*)NewPtr(len ? len : 1);
    if (!b) return cfragNoClientMemErr;
    if (len && (!VFS_ReadFile(f, b, len, &got) || got != len)) { DisposePtr((Ptr)b); return -192; }
    *out = b; *size = len;
    return 0;
}
static OSErr ReadRes(VRefNum v, FileID id, uint32_t type, int rid, uint8_t** out, uint32_t* size) {
    VFSFile* f = VFS_OpenFile(v, id, true);
    if (!f) return -43;
    OSErr err = ReadResIn(f, type, rid, out, size);
    VFS_CloseFile(f);
    return err;
}

static OSErr ReadWhole(VRefNum v, FileID id, Boolean rsrc, uint8_t** out, uint32_t* size) {
    VFSFile* f = VFS_OpenFile(v, id, rsrc);
    if (!f) return -43;
    uint32_t n = VFS_GetFileSize(f);
    uint8_t* b = (uint8_t*)NewPtr(n ? n : 1);
    if (!b) { VFS_CloseFile(f); return cfragNoClientMemErr; }
    uint32_t got = 0;
    if (n && (!VFS_ReadFile(f, b, n, &got) || got != n)) { VFS_CloseFile(f); DisposePtr((Ptr)b); return -36; }
    VFS_CloseFile(f);
    *out = b; *size = n;
    return 0;
}

static OSErr LoadAt(SInt16 vRef, SInt32 dirID, const char* name, UInt32 offset, UInt32 length, const char* fragName,
                    CFragLoadOptions options, CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    CatEntry e;
    VRefNum v = vRef ? (VRefNum)vRef : VFS_GetBootVRef();
    if (!VFS_Lookup(v, (DirID)dirID, name, &e) || e.kind == kNodeDir) return -43;     /* fnfErr */
    FileID id = e.id;

    uint8_t* data = NULL; uint32_t dsize = 0; OSErr err;
    if (offset == 0 && length == 0) {                                      /* the 'cfrg' says where the fragment is: the data fork, or a resource */
        err = CFM_ReadFragmentFile(v, id, &data, &dsize);
        if (err) { if (errMessage) errMessage[0] = 0; return err; }
        if (!fragName || !*fragName) fragName = NULL;
    } else {
        err = ReadWhole(v, id, false, &data, &dsize);
        if (err) return err;
    }
    if (offset > dsize) { DisposePtr((Ptr)data); return cfragFileSizeErr; }
    if (length == 0 || offset + length > dsize) length = dsize - offset;
    err = GetMemFragment(data + offset, length, fragName ? fragName : name, options, connID, mainAddr, errMessage);
    DisposePtr((Ptr)data);                                                 /* the manager keeps what it needs */
    return err;
}

OSErr GetDiskFragment(const FSSpec* spec, UInt32 offset, UInt32 length, const char* fragName, CFragLoadOptions options,
                      CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    if (!spec || !connID) return cfragFragmentUsageErr;
    char name[64]; unsigned n = (unsigned char)spec->name[0]; if (n > 63) n = 63;
    memcpy(name, spec->name + 1, n); name[n] = 0;
    return LoadAt(spec->vRefNum, spec->parID, name, offset, length, fragName, options, connID, mainAddr, errMessage);
}

OSErr CFM_LoadFile(SInt16 vRefNum, SInt32 dirID, const char* fileName, CFragLoadOptions options,
                   CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    if (!fileName || !connID) return cfragFragmentUsageErr;
    return LoadAt(vRefNum, dirID, fileName, 0, 0, fileName, options, connID, mainAddr, errMessage);
}

/* The code of an application or a library, for the Process Manager and the loader: its 'cfrg' (ID 0) names the LO64 container, in a resource of the resource fork (the data fork is
 * empty) or in the data fork; a file with no 'cfrg' is a bare container in the data fork. The buffer is a Ptr the caller keeps or disposes. */
OSErr CFM_ReadFragmentFile(VRefNum v, FileID id, uint8_t** out, uint32_t* size) {
    uint8_t* cf = NULL; uint32_t cl = 0; CFragMember m = {0}; Boolean haveMember = false;
    if (ReadRes(v, id, 0x63667267u /* 'cfrg' */, 0, &cf, &cl) == 0) {
        OSErr err = CFM_FindCfrgMember(cf, cl, kLO64CFragArch, &m);
        DisposePtr((Ptr)cf);
        if (err) return err;
        haveMember = true;
    }
    if (haveMember && m.where == kOnDiskSegmented) {                          /* the container is a resource: offset and length are inside it */
        uint8_t* seg = NULL; uint32_t rl = 0;
        OSErr err = ReadRes(v, id, m.segType, m.segID, &seg, &rl);
        if (err) return cfragFragmentUsageErr;
        if (m.offset > rl) { DisposePtr((Ptr)seg); return cfragFragmentUsageErr; }
        uint32_t n = (m.length == 0 || m.offset + m.length > rl) ? rl - m.offset : m.length;
        if (m.offset == 0 && n == rl) { *out = seg; *size = n; return 0; }
        uint8_t* b = (uint8_t*)NewPtr(n ? n : 1);
        if (b) { memcpy(b, seg + m.offset, n); *out = b; *size = n; err = 0; } else err = cfragNoClientMemErr;
        DisposePtr((Ptr)seg);
        return err;
    }
    if (haveMember && m.where != kOnDiskFlat) return cfragFragmentUsageErr;
    uint8_t* data = NULL; uint32_t dsize = 0; OSErr err = ReadWhole(v, id, false, &data, &dsize);
    if (err) return err;
    uint32_t off = haveMember ? m.offset : 0, len = haveMember ? m.length : dsize;
    if (off > dsize) { DisposePtr((Ptr)data); return cfragFileSizeErr; }
    if (len == 0 || off + len > dsize) len = dsize - off;
    if (off == 0 && len == dsize) { *out = data; *size = dsize; return 0; }
    uint8_t* b = (uint8_t*)NewPtr(len ? len : 1);
    if (!b) { DisposePtr((Ptr)data); return cfragNoClientMemErr; }
    memcpy(b, data + off, len); DisposePtr((Ptr)data); *out = b; *size = len;
    return 0;
}

/* ---- System Folder:Extensions ----------------------------------------------------------- */

static DirID ExtensionsDir(VRefNum* v);

/* A shared library for a ring-3 process: System Folder:Extensions:<libName>, the LO64 member of its 'cfrg', loaded into the process's own
 * address space through its load target. */
OSErr CFM_LoadUserLibrary(const CFMLoadTarget* target, const char* libName, CFragConnectionID* connID) {
    VRefNum v; DirID ext = ExtensionsDir(&v); CatEntry e;
    if (!ext || !VFS_Lookup(v, ext, libName, &e) || e.kind == kNodeDir) return cfragNoLibraryErr;
    uint8_t* data = NULL; uint32_t dsize = 0; OSErr err = CFM_ReadFragmentFile(v, e.id, &data, &dsize); if (err) return err;     /* its 'cfrg' says where: the data fork, or a resource */
    char msg[256] = "";
    err = GetMemFragmentEx(data, dsize, libName, 0, target, connID, NULL, msg);
    DisposePtr((Ptr)data);
    return err;
}

static DirID ExtensionsDir(VRefNum* v) {
    *v = VFS_GetBootVRef();
    CatEntry sf, ex;
    if (!VFS_Lookup(*v, 2, "System Folder", &sf) || !VFS_Lookup(*v, sf.id, "Extensions", &ex)) return 0;
    return ex.id;
}

/* The memory the loader set aside for the picture decoders (the heap is small). */
void CFM_InitImageArena(void) {
    for (uint32_t i = 0; i < g_boot_extension_count; i++)
        if (g_boot_extensions[i].folder == BOOT_FOLDER_ARENA) Img_ArenaInit((void*)(uintptr_t)g_boot_extensions[i].data_addr, (size_t)g_boot_extensions[i].data_size);
}

static void LoadCodeINITs(VRefNum v, DirID dir, const CatEntry* ents, int n);

void CFM_LoadExtensions(void) {
    VRefNum v; DirID dir = ExtensionsDir(&v);
    if (!dir) return;
    static CatEntry ents[32]; int n = 0;
    if (!VFS_Enumerate(v, dir, ents, 32, &n)) return;
    for (int i = 0; i < n; i++) {
        if (ents[i].type != 0x73686C62u /* 'shlb' */) continue;
        CFragConnectionID id = 0; char msg[256] = ""; void* mainAddr = NULL;
        OSErr err = CFM_LoadFile((SInt16)v, (SInt32)dir, ents[i].name, 0, &id, &mainAddr, msg);
        if (err) { serial_printf("CFM: %s: error %d (%s)\n", ents[i].name, (int)err, msg + 1); continue; }
        SInt32 count = 0; CountSymbols(id, &count);
        serial_printf("CFM: %s connected, %d exports\n", ents[i].name, (int)count);
    }
    if (!BootKeys_ExtensionsOff()) LoadCodeINITs(v, dir, ents, n);
}

/* Extensions ('INIT') that carry code: a fragment in the data fork, its 'cfrg' in the resource fork (the others are files whose presence
 * switches on a driver the kernel has, see CFM_ExtensionPresent). Each is loaded into the system and started at its export InitMain,
 * which installs it - the Compositing Extension, say. One that fails to load or start is logged and left out. */
static void LoadCodeINITs(VRefNum v, DirID dir, const CatEntry* ents, int n) {
    for (int i = 0; i < n; i++) {
        if (ents[i].type != 0x494E4954u /* 'INIT' */) continue;
        uint8_t* cf = NULL; uint32_t cl = 0;
        if (ReadRes(v, ents[i].id, 0x63667267u /* 'cfrg' */, 0, &cf, &cl) != 0) continue;       /* no 'cfrg': nothing to load */
        DisposePtr((Ptr)cf);
        CFragConnectionID id = 0; char msg[256] = ""; void* entry = NULL;
        OSErr err = CFM_LoadFile((SInt16)v, (SInt32)dir, ents[i].name, 0, &id, NULL, msg);
        if (!err) err = FindSymbol(id, "InitMain", &entry, NULL);
        if (err || !entry) { serial_printf("CFM: %s: not started, error %d (%s)\n", ents[i].name, (int)err, msg + 1); continue; }
        err = ((OSErr (*)(void))entry)();
        serial_printf("CFM: %s started (InitMain returned %d)\n", ents[i].name, (int)err);
    }
}

/* The boot icon row (ShowInitIcon): each extension file in System Folder:Extensions that has a boot icon
 * puts it on the startup screen as the system loads. Under Extensions Off the caller skips this. */
#include "BootIcon_VirtioMonitors.h"
#include "gen/booticon_compositing.h"
#include "gen/booticon_quickdraw_vulkan.h"

void CFM_ShowBootIcons(void) {
    static const struct { const char* name; const unsigned int* icon; } kIcons[] = {    /* in the order they load, by name */
        { "Compositing Extension",      kBootIconCompositing },
        { "QuickDraw Vulkan Extension", kBootIconQuickDrawVulkan },
        { "Virtio Monitors Extension",  kBootIconVirtioMonitors },
    };
    VRefNum v; DirID dir = ExtensionsDir(&v);
    if (!dir) return;
    CatEntry e;
    for (unsigned i = 0; i < sizeof kIcons / sizeof kIcons[0]; i++)
        if (VFS_Lookup(v, dir, kIcons[i].name, &e) && e.type == 0x494E4954u /* 'INIT' */)
            BootScreen_ShowInitIcon((const uint32_t*)kIcons[i].icon, 1);
}

/* Is the extension file `name` (of file type `type`) in System Folder:Extensions? The drivers that ship as INITs
 * (the Virtio Monitors Extension) run only when their file is there, as with any extension. */
/* Did the loader see the extension file `name` (of file type `type`) in System Folder:Extensions? For the few the kernel must know of
 * before it has mounted the volume (BOOT_FOLDER_PRESENT). */
int CFM_ExtensionAtBoot(const char* name, unsigned type) {
    for (uint32_t i = 0; i < g_boot_extension_count; i++)
        if (g_boot_extensions[i].folder == BOOT_FOLDER_PRESENT && g_boot_extensions[i].type == type &&
            strncmp(g_boot_extensions[i].name, name, sizeof g_boot_extensions[i].name) == 0) return 1;
    return 0;
}

int CFM_ExtensionPresent(const char* name, unsigned type) {
    VRefNum v; DirID dir = ExtensionsDir(&v);
    CatEntry e;
    return dir && VFS_Lookup(v, dir, name, &e) && e.type == type;
}

/* A data file from a folder inside System Folder:Extensions (the Polaris driver's microcode, say), read whole. The caller disposes the Ptr. */
int CFM_ReadExtensionsFile(const char* folder, const char* name, uint8_t** data, uint32_t* size) {
    VRefNum v; DirID ext = ExtensionsDir(&v); CatEntry d, e;
    if (!ext || !VFS_Lookup(v, ext, folder, &d) || d.kind != kNodeDir || !VFS_Lookup(v, d.id, name, &e) || e.kind == kNodeDir) return -43;
    return ReadWhole(v, e.id, false, data, size);
}
