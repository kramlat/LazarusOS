/*
 * CFMDisk.c - fragments from files: GetDiskFragment, and the System Folder:Extensions shared libraries
 *
 * A fragment file has the PEF container in its data fork and a 'cfrg' resource (ID 0) in its resource fork
 * saying which architecture it is (LO64) and where. The loader hands the files of System Folder:Extensions to
 * the kernel (Multiboot2 tag 0x4C5A5204) because the kernel's file system is still in RAM; CFM_SeedBootExtensions
 * writes them into it, and from there GetDiskFragment reads them through the VFS like any file - so when the
 * kernel mounts the HFS+ volume itself, nothing here changes.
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
#include "stdio.h"

/* boot diagnostics go straight to the serial port: serial_printf is filtered by the log level */
#define serial_printf(...) do { char _b[200]; snprintf(_b, sizeof _b, __VA_ARGS__); serial_puts(_b); } while (0)

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* the data of resource (type, id) in a classic resource fork: its offset and length inside the fork */
static Boolean FindRes(const uint8_t* f, uint32_t size, uint32_t type, int id, uint32_t* off, uint32_t* len) {
    if (size < 30) return false;
    uint32_t dataOff = be32(f), mapOff = be32(f + 4), dataLen = be32(f + 8), mapLen = be32(f + 12);
    if ((uint64_t)mapOff + mapLen > size || (uint64_t)dataOff + dataLen > size || mapLen < 30) return false;
    const uint8_t* m = f + mapOff;
    uint32_t typeList = be16(m + 24);
    if (typeList + 2 > mapLen) return false;
    uint32_t nTypes = (uint32_t)be16(m + typeList) + 1;
    for (uint32_t i = 0; i < nTypes; i++) {
        const uint8_t* t = m + typeList + 2 + 8 * i;
        if ((uint64_t)typeList + 2 + 8 * (i + 1) > mapLen) return false;
        if (be32(t) != type) continue;
        uint32_t count = (uint32_t)be16(t + 4) + 1, refOff = be16(t + 6);
        for (uint32_t j = 0; j < count; j++) {
            const uint8_t* r = m + typeList + refOff + 12 * j;
            if ((uint64_t)typeList + refOff + 12 * (j + 1) > mapLen) return false;
            if ((int16_t)be16(r) != id) continue;
            uint32_t d = ((uint32_t)r[5] << 16 | r[6] << 8 | r[7]);
            if ((uint64_t)dataOff + d + 4 > size) return false;
            *len = be32(f + dataOff + d); *off = dataOff + d + 4;
            return (uint64_t)*off + *len <= size;
        }
    }
    return false;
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

    uint8_t* data = NULL; uint32_t dsize = 0;
    OSErr err = ReadWhole(v, id, false, &data, &dsize);
    if (err) return err;

    if (offset == 0 && length == 0) {                                      /* the 'cfrg' says where the fragment is */
        uint8_t* rf = NULL; uint32_t rsize = 0;
        if (ReadWhole(v, id, true, &rf, &rsize) == 0) {
            uint32_t co, cl; CFragMember m;
            if (FindRes(rf, rsize, 0x63667267u /* 'cfrg' */, 0, &co, &cl)) {
                err = CFM_FindCfrgMember(rf + co, cl, kLO64CFragArch, &m);
                if (err) { DisposePtr((Ptr)rf); DisposePtr((Ptr)data); if (errMessage) { errMessage[0] = 0; } return err; }
                if (m.where != kOnDiskFlat) { DisposePtr((Ptr)rf); DisposePtr((Ptr)data); return cfragFragmentUsageErr; }
                offset = m.offset; length = m.length;
                if (!fragName || !*fragName) fragName = NULL;
            }
            DisposePtr((Ptr)rf);
        }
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

/* ---- System Folder:Extensions ----------------------------------------------------------- */

static DirID ExtensionsDir(VRefNum* v);

/* A shared library for a ring-3 process: System Folder:Extensions:<libName>, the LO64 member of its 'cfrg', loaded into the process's own
 * address space through its load target. */
OSErr CFM_LoadUserLibrary(const CFMLoadTarget* target, const char* libName, CFragConnectionID* connID) {
    VRefNum v; DirID ext = ExtensionsDir(&v); CatEntry e;
    if (!ext || !VFS_Lookup(v, ext, libName, &e) || e.kind == kNodeDir) return cfragNoLibraryErr;
    uint8_t* data = NULL; uint32_t dsize = 0; OSErr err = ReadWhole(v, e.id, false, &data, &dsize); if (err) return err;
    uint32_t off = 0, len = dsize; uint8_t* rf = NULL; uint32_t rsize = 0;
    if (ReadWhole(v, e.id, true, &rf, &rsize) == 0) {
        uint32_t co, cl; CFragMember m;
        if (FindRes(rf, rsize, 0x63667267u /* 'cfrg' */, 0, &co, &cl)) {
            err = CFM_FindCfrgMember(rf + co, cl, kLO64CFragArch, &m);
            if (!err && m.where == kOnDiskFlat) { off = m.offset; len = m.length; } else if (!err) err = cfragFragmentUsageErr;
        }
        DisposePtr((Ptr)rf);
    }
    if (!err && (off > dsize || (len == 0 || off + len > dsize))) { if (off > dsize) err = cfragFileSizeErr; else len = dsize - off; }
    char msg[256] = "";
    if (!err) err = GetMemFragmentEx(data + off, len, libName, 0, target, connID, NULL, msg);
    DisposePtr((Ptr)data);
    return err;
}

static DirID ExtensionsDir(VRefNum* v) {
    *v = VFS_GetBootVRef();
    CatEntry sf, ex;
    if (!VFS_Lookup(*v, 2, "System Folder", &sf) || !VFS_Lookup(*v, sf.id, "Extensions", &ex)) return 0;
    return ex.id;
}

/* System Folder:Appearance:Desktop Pictures */
static DirID PicturesDir(VRefNum* v) {
    *v = VFS_GetBootVRef();
    CatEntry sf, ap, pd;
    if (!VFS_Lookup(*v, 2, "System Folder", &sf) || !VFS_Lookup(*v, sf.id, "Appearance", &ap) || !VFS_Lookup(*v, ap.id, "Desktop Pictures", &pd)) return 0;
    return pd.id;
}

static void WriteFork(VRefNum v, FileID id, Boolean rsrc, uint64_t addr, uint64_t size) {
    if (!size) return;
    VFSFile* f = VFS_OpenFile(v, id, rsrc);
    if (!f) return;
    uint32_t put = 0;
    VFS_WriteFile(f, (const void*)(uintptr_t)addr, (uint32_t)size, &put);
    VFS_CloseFile(f);
}

/* Where the loader's other hand-over folders go in the kernel's RAM volume (a stopgap until it mounts the HFS+ volume itself). */
static DirID HandedOverFolder(uint32_t folder) {
    VRefNum v = VFS_GetBootVRef(); CatEntry sf, e;
    if (folder == BOOT_FOLDER_APPLICATIONS) return VFS_Lookup(v, 2, "Applications", &e) ? e.id : 0;
    if (!VFS_Lookup(v, 2, "System Folder", &sf)) return 0;
    if (folder == BOOT_FOLDER_SYSTEM) return sf.id;
    if (folder == BOOT_FOLDER_APPLEMENU) return VFS_Lookup(v, sf.id, "Apple Menu Items", &e) ? e.id : 0;
    return 0;
}

void CFM_SeedBootExtensions(void) {
    for (uint32_t i = 0; i < g_boot_extension_count; i++)          /* the picture arena first: the decoders need it */
        if (g_boot_extensions[i].folder == BOOT_FOLDER_ARENA) Img_ArenaInit((void*)(uintptr_t)g_boot_extensions[i].data_addr, (size_t)g_boot_extensions[i].data_size);
    VRefNum v; DirID dir = ExtensionsDir(&v);
    serial_printf("CFM: %d boot libraries, Extensions folder %s\n", (int)g_boot_extension_count, dir ? "found" : "missing");
    if (!dir) return;
    for (uint32_t i = 0; i < g_boot_extension_count; i++) {
        const BootExtension* x = &g_boot_extensions[i];
        if (x->folder == BOOT_FOLDER_PICTURES) {
            /* A picture is also given a file, so the Standard File dialog and the Finder can see it; the wallpaper itself is read from the
             * loader's copy (WallpaperState.c). The heap is small, so only pictures up to 1 MB are copied. */
            VRefNum pv; DirID pd = PicturesDir(&pv); CatEntry pe; FileID pid = 0;
            if (pd && x->data_size <= (1u << 20)) {
                if (VFS_Lookup(pv, pd, x->name, &pe)) pid = pe.id;
                else if (!VFS_CreateFile(pv, pd, x->name, x->type, x->creator, &pid)) pid = 0;
                if (pid) WriteFork(pv, pid, false, x->data_addr, x->data_size);
            }
            continue;
        }
        DirID into = x->folder == BOOT_FOLDER_EXTENSIONS ? dir : HandedOverFolder(x->folder);
        if (!into) continue;                                                   /* the arena, and folders this kernel does not know */
        CatEntry e; FileID id = 0;
        if (VFS_Lookup(v, into, x->name, &e)) id = e.id;
        else if (!VFS_CreateFile(v, into, x->name, x->type, x->creator, &id)) continue;
        WriteFork(v, id, false, x->data_addr, x->data_size);
        WriteFork(v, id, true, x->rsrc_addr, x->rsrc_size);
        if (x->folder != BOOT_FOLDER_EXTENSIONS) serial_printf("CFM: %s placed in %s\n", x->name, x->folder == BOOT_FOLDER_APPLICATIONS ? "Applications" : x->folder == BOOT_FOLDER_APPLEMENU ? "Apple Menu Items" : "the System Folder");
    }
    {   /* the System file's own resource fork, so a program reads it through the file system like any other */
        uint32_t size = 0; const void* fork = rom_client_system_fork(&size);
        CatEntry sf, se;
        if (fork && size && VFS_Lookup(v, 2, "System Folder", &sf) && VFS_Lookup(v, sf.id, "System", &se)) WriteFork(v, se.id, true, (uint64_t)(uintptr_t)fork, size);
    }
}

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
}

/* The boot icon row (ShowInitIcon): each extension file in System Folder:Extensions that has a boot icon
 * puts it on the startup screen as the system loads. Under Extensions Off the caller skips this. */
#include "BootIcon_VirtioMonitors.h"


void CFM_ShowBootIcons(void) {
    VRefNum v; DirID dir = ExtensionsDir(&v);
    if (!dir) return;
    CatEntry e;
    if (VFS_Lookup(v, dir, "Virtio Monitors Extension", &e) && e.type == 0x494E4954u /* 'INIT' */)
        BootScreen_ShowInitIcon((const uint32_t*)kBootIconVirtioMonitors, 1);
}

/* Is the extension file `name` (of file type `type`) in System Folder:Extensions? The drivers that ship as INITs
 * (the Virtio Monitors Extension) run only when their file is there, as with any extension. */
int CFM_ExtensionPresent(const char* name, unsigned type) {
    VRefNum v; DirID dir = ExtensionsDir(&v);
    CatEntry e;
    return dir && VFS_Lookup(v, dir, name, &e) && e.type == type;
}
