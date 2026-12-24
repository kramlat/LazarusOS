/* Virtual File System Implementation */
#include "../../include/FS/vfs.h"
#include "rom/rom_main.h"
#include "../../include/FS/hfs_volume.h"
#include "../../include/FS/hfs_catalog.h"
#include "../../include/FS/hfs_file.h"
#include "../../include/FS/hfs_endian.h"
#include "../../include/MemoryMgr/MemoryManager.h"
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include "FS/FSLogging.h"
#include "FS/ostype_utils.h"
#include "FS/hfsplus.h"
#include "FS/vfs_ops.h"
#include "Platform/include/serial.h"
#include "Platform/include/storage.h"
#include "FS/vfs.h"
#include "FileManagerStubs.h"
#include "Finder/finder_alias.h"
#include "OSUtils/DateTime.h"
#include "FontManager/OutlineFont.h"
#include "FileManager.h"
#include "Finder/finder.h"
#include "OSUtils/OSUtils.h"

/* Serial debug output */

/* Volume buffer - allocated from heap */

/* Maximum mounted volumes */
#define VFS_MAX_VOLUMES 8

/* In-memory overlay for filesystem mutations */
#define VFS_MAX_OVERLAY 256

typedef struct {
    FileID  id;
    bool    active;         /* Slot in use */
    bool    deleted;        /* Entry was deleted */
    bool    created;        /* Entry was created (not from catalog) */
    bool    moved;          /* Parent directory changed */
    bool    renamed;        /* Name changed */
    DirID   newParent;      /* New parent dir if moved */
    CatEntry entry;         /* Full entry (for created entries, or modified state) */
    /* File data storage for overlay-created files */
    uint8_t* fileData;      /* Persisted file content */
    uint32_t fileDataSize;  /* Size of file content */
    uint8_t* rsrcData;      /* Persisted resource fork content (a file written in the overlay has two forks) */
    uint32_t rsrcDataSize;
} VFSOverlayEntry;

/* Mounted volume entry */
typedef struct {
    bool         mounted;
    VRefNum      vref;
    HFS_Volume   volume;
    HFS_Catalog  catalog;
    HPVol*       hp;            /* an HFS+ volume read from a disk (then volume/catalog above are unused) */
    uint32_t     openHead;      /* the first open folder, for a volume with no header of its own to keep it in */
    int          hpDrive;       /* the storage drive it is on */
    char         name[256];
    /* In-memory overlay for create/delete/move/rename */
    VFSOverlayEntry overlay[VFS_MAX_OVERLAY];
    int             overlayCount;
    FileID          nextCNID;      /* Next catalog node ID for new entries */
} VFSVolume;

/* VFS state */
static struct {
    bool                initialized;
    VFSVolume          volumes[VFS_MAX_VOLUMES];
    VRefNum             nextVRef;
    VFS_MountCallback  mountCallback[VFS_MAX_SUBSCRIBERS];
    VFS_ChangeCallback changeCallback[VFS_MAX_SUBSCRIBERS];
} g_vfs = { 0 };

/* Announce that a directory listing has changed; defined with the mutations. */
static void VFS_DirectoryChanged(VRefNum vref, DirID dir);

/* VFS file wrapper — supports both HFS-backed and overlay-backed files */
struct VFSFile {
    HFSFile* hfsFile;      /* HFS backing (NULL for overlay files) */
    VRefNum  vref;
    FileID   fileID;        /* For overlay files: ID to persist on close */
    /* In-memory data for overlay-created files */
    uint8_t* memData;       /* Malloc'd buffer (NULL if HFS-backed) */
    uint32_t memSize;       /* Current data size */
    uint32_t memCapacity;   /* Buffer capacity */
    uint32_t memPosition;   /* Read/write position */
    bool     rsrc;          /* an overlay file's resource fork (else its data fork) */
    HPVol*   hpVol;         /* HFS+ backing: the volume, and this file's catalog record */
    HPEntry* hpEntry;
    uint32_t hpPos;
    bool     dirty;         /* an HFS+ file written since it was opened: the buffer goes back to the disk on close */
};

/* Helper: Find volume by vref */
static VFSVolume* VFS_FindVolume(VRefNum vref) {
    for (int i = 0; i < VFS_MAX_VOLUMES; i++) {
        if (g_vfs.volumes[i].mounted && g_vfs.volumes[i].vref == vref) {
            return &g_vfs.volumes[i];
        }
    }
    return NULL;
}

/* Helper: Find overlay entry by ID */
static VFSOverlayEntry* VFS_FindOverlay(VFSVolume* vol, FileID id) {
    for (int i = 0; i < VFS_MAX_OVERLAY; i++) {
        if (vol->overlay[i].active && vol->overlay[i].id == id) {
            return &vol->overlay[i];
        }
    }
    return NULL;
}

/*
 * Helper: the current state of a catalog entry, with the overlay applied.
 *
 * The overlay holds the whole modified record, not a set of patches, so
 * anything it knows about is answered from there. VFS_GetByID already did
 * this; VFS_Enumerate applied only the deleted, moved and renamed flags and
 * copied the rest straight from the catalog, so a file whose size or
 * modification date had changed reported its original values to anything
 * listing a directory. Get Info said 218 bytes and the Finder's list view
 * said nothing, for the same file at the same moment.
 *
 * Returns false when the entry should not be listed at all.
 */
static bool VFS_ApplyOverlay(VFSVolume* vol, DirID dir,
                             const CatEntry* catalogEntry, CatEntry* out) {
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, catalogEntry->id);
    if (!oe) {
        *out = *catalogEntry;
        return true;
    }
    if (oe->deleted) return false;
    if (oe->moved && oe->newParent != dir) return false;

    *out = oe->entry;
    return true;
}

/* Helper: Allocate overlay entry */
static VFSOverlayEntry* VFS_AllocOverlay(VFSVolume* vol) {
    for (int i = 0; i < VFS_MAX_OVERLAY; i++) {
        if (!vol->overlay[i].active) {
            memset(&vol->overlay[i], 0, sizeof(VFSOverlayEntry));
            vol->overlay[i].active = true;
            vol->overlayCount++;
            return &vol->overlay[i];
        }
    }
    return NULL;
}


/*
 * VFS_FinishMount - the bookkeeping every mount does, in one place.
 *
 * The classic File Manager keeps its own volume registry, and nothing ever
 * filled it: VCB_Mount is a stub, so VCB_Find always failed and every classic
 * entry point that starts by resolving a volume returned nsvErr before doing
 * any work. That took out Make Alias, alias_manager.c and the Open and Save
 * dialogs' file lists, one at a time. Registering here means a volume the VFS
 * has mounted is a volume the whole system can see.
 */
static void VFS_FinishMount(VFSVolume* vol)
{

    FM_RegisterVFSVolume((SInt16)vol->vref, vol->name);
}


/* Helper: Find free volume slot */
static VFSVolume* VFS_AllocVolume(void) {
    for (int i = 0; i < VFS_MAX_VOLUMES; i++) {
        if (!g_vfs.volumes[i].mounted) {
            return &g_vfs.volumes[i];
        }
    }
    return NULL;
}


/* Boot-log line (serial_printf filters untagged messages out at the default log level). */
static void say(const char* fmt, ...) {
    char b[160];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    serial_puts(b);
}

/* ---- the HFS+ backend: a catalog record becomes a CatEntry, a fork is read through the driver ---- */

static void hp_to_cat(const HPEntry* h, CatEntry* c) {
    memset(c, 0, sizeof *c);
    strncpy(c->name, h->name, sizeof c->name - 1);
    c->id = h->id; c->parent = h->parent;
    c->modTime = h->modDate; c->createTime = h->createDate;
    c->ownerID = h->ownerID; c->groupID = h->groupID; c->mode = (uint16_t)h->mode;
    if (h->isFolder) {
        c->kind = kNodeDir;
        c->type = FOURCC('f','l','d','r'); c->creator = FOURCC('M','A','C','S');
        c->rectT = (int16_t)(h->finderInfo[0] >> 16); c->rectL = (int16_t)h->finderInfo[0];
        c->rectB = (int16_t)(h->finderInfo[1] >> 16); c->rectR = (int16_t)h->finderInfo[1];
        c->flags = (uint16_t)((((h->finderInfo[2] >> 16) & 0x4000) ? kFinderFlagHidden : 0) | (((h->finderInfo[2] >> 16) & 0x0800) ? kFinderFlagStationery : 0));     /* CatEntry.flags carries two: Finder-invisible and stationery */
        c->locV = (int16_t)h->finderInfo[2]; c->locH = (int16_t)(h->finderInfo[3] >> 16);
        c->viewMode = (int16_t)h->finderInfo[3];
        c->scrollV = (int16_t)(h->finderInfo[4] >> 16); c->scrollH = (int16_t)h->finderInfo[4];     /* ExtendedFolderInfo: scrollPosition, then the open chain */
        c->openChain = h->finderInfo[5];
    } else {
        c->kind = kNodeFile;
        c->type = h->type ? h->type : FOURCC('?','?','?','?');
        c->creator = h->creator ? h->creator : FOURCC('?','?','?','?');
        c->size = h->dataFork.logicalSize > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)h->dataFork.logicalSize;
        c->flags = (uint16_t)((((h->finderInfo[2] >> 16) & 0x4000) ? kFinderFlagHidden : 0) | (((h->finderInfo[2] >> 16) & 0x0800) ? kFinderFlagStationery : 0));
        c->locV = (int16_t)h->finderInfo[2]; c->locH = (int16_t)(h->finderInfo[3] >> 16);
    }
    OSTypeToString(c->type, c->type_str, sizeof c->type_str);
    OSTypeToString(c->creator, c->creator_str, sizeof c->creator_str);
}

typedef struct { CatEntry* out; int max, n; } HPListCtx;
static bool hp_list_cb(void* user, const HPEntry* e) {
    HPListCtx* c = user;
    if (c->n >= c->max) return false;
    hp_to_cat(e, &c->out[c->n++]);
    return true;
}

static bool be_enumerate(VFSVolume* vol, DirID dir, CatEntry* entries, int max, int* count) {
    if (vol->hp) {
        HPListCtx c = { entries, max, 0 };
        if (!HP_Enumerate(vol->hp, dir, hp_list_cb, &c)) return false;
        *count = c.n;
        return true;
    }
    return HFS_CatalogEnumerate(&vol->catalog, dir, entries, max, count);
}

static bool be_lookup(VFSVolume* vol, DirID dir, const char* name, CatEntry* entry) {
    if (vol->hp) {
        HPEntry h;
        if (!HP_LookupChild(vol->hp, dir, name, &h)) return false;
        hp_to_cat(&h, entry);
        return true;
    }
    return HFS_CatalogLookup(&vol->catalog, dir, name, entry);
}

static bool be_getbyid(VFSVolume* vol, FileID id, CatEntry* entry) {
    if (vol->hp) {
        HPEntry h;
        if (!HP_GetByID(vol->hp, id, &h)) return false;
        hp_to_cat(&h, entry);
        return true;
    }
    return HFS_CatalogGetByID(&vol->catalog, id, entry);
}

static bool be_has_catalog(const VFSVolume* vol) { return vol->hp || vol->catalog.bt.nodeBuffer; }

static bool backed(const VFSFile* f) { return f->hfsFile || f->hpEntry; }

static uint32_t bk_size(VFSFile* f) {
    if (f->hpEntry) {
        uint64_t n = (f->rsrc ? f->hpEntry->rsrcFork : f->hpEntry->dataFork).logicalSize;
        return n > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)n;
    }
    return HFS_FileGetSize(f->hfsFile);
}
static uint32_t bk_tell(VFSFile* f) { return f->hpEntry ? f->hpPos : HFS_FileTell(f->hfsFile); }
static bool bk_seek(VFSFile* f, uint32_t pos) {
    if (f->hpEntry) { f->hpPos = pos; return true; }
    return HFS_FileSeek(f->hfsFile, pos);
}
static bool bk_read(VFSFile* f, void* buf, uint32_t len, uint32_t* got) {
    if (f->hpEntry) {
        int64_t n = HP_ReadFork(f->hpVol, f->hpEntry, f->rsrc, f->hpPos, buf, len);
        if (n < 0) return false;
        f->hpPos += (uint32_t)n;
        if (got) *got = (uint32_t)n;
        return true;
    }
    return HFS_FileRead(f->hfsFile, buf, len, got);
}

/* A file on an HFS+ volume, opened for reading. */
static VFSFile* hp_open(VFSVolume* vol, VRefNum vref, const HPEntry* e, bool resourceFork) {
    if (e->isFolder) return NULL;
    VFSFile* f = (VFSFile*)NewPtr(sizeof(VFSFile));
    HPEntry* he = (HPEntry*)NewPtr(sizeof(HPEntry));
    if (!f || !he) { if (f) DisposePtr((Ptr)f); if (he) DisposePtr((Ptr)he); return NULL; }
    memset(f, 0, sizeof *f);
    *he = *e;
    f->hpVol = vol->hp; f->hpEntry = he; f->vref = vref; f->fileID = e->id; f->rsrc = resourceFork;
    return f;
}

bool VFS_Init(void) {
    if (g_vfs.initialized) {
        /* FS_LOG_DEBUG("VFS: Already initialized\n"); */
        return true;
    }

    memset(&g_vfs, 0, sizeof(g_vfs));
    g_vfs.nextVRef = 1;  /* Start VRefs at 1 */

    /* FS_LOG_DEBUG("VFS: Initialized\n"); */
    g_vfs.initialized = true;
    return true;
}

void VFS_SetMountCallback(VFS_MountCallback callback) {
    for (int i = 0; callback && i < VFS_MAX_SUBSCRIBERS; i++) {
        if (g_vfs.mountCallback[i] == callback) return;
        if (!g_vfs.mountCallback[i]) { g_vfs.mountCallback[i] = callback; return; }
    }
}

void VFS_Shutdown(void) {
    if (!g_vfs.initialized) return;

    /* Unmount all volumes */
    for (int i = 0; i < VFS_MAX_VOLUMES; i++) {
        if (g_vfs.volumes[i].mounted) {
            if (g_vfs.volumes[i].hp) { HP_Flush(g_vfs.volumes[i].hp); DisposePtr((Ptr)g_vfs.volumes[i].hp); g_vfs.volumes[i].hp = NULL; }
            else { HFS_CatalogClose(&g_vfs.volumes[i].catalog); HFS_VolumeUnmount(&g_vfs.volumes[i].volume); }
            g_vfs.volumes[i].mounted = false;
        }
    }

    g_vfs.initialized = false;
    /* FS_LOG_DEBUG("VFS: Shutdown complete\n"); */
}

bool VFS_MountBootVolume(const char* volName) {



    serial_puts("[VFS] MountBootVolume enter\n");
    uart_flush();

    if (!g_vfs.initialized) {
        serial_puts("[VFS] Mount failed: not initialized\n");
        return false;
    }

    /* Allocate volume slot */
    serial_puts("[VFS] AllocVolume\n");
    uart_flush();
    VFSVolume* vol = VFS_AllocVolume();
    if (!vol) {
        serial_puts("[VFS] Mount failed: no free volume slots\n");
        return false;
    }

    /* Allocate volume buffer from heap - try 1MB instead of 4MB */
    serial_puts("[VFS] NewPtr\n");
    uart_flush();
    uint64_t volumeSize = 1 * 1024 * 1024;  /* 1MB */
    void* volumeData = NewPtr(volumeSize);
    if (!volumeData) {
        serial_puts("[VFS] Mount failed: NewPtr returned NULL\n");
        return false;
    }

    /* Create blank HFS volume */
    serial_puts("[VFS] HFS_CreateBlankVolume\n");
    uart_flush();
    if (!HFS_CreateBlankVolume(volumeData, volumeSize, volName)) {
        serial_puts("[VFS] Mount failed: HFS_CreateBlankVolume failed\n");
        DisposePtr((Ptr)volumeData);
        return false;
    }

    /* Assign vref */
    vol->vref = g_vfs.nextVRef++;

    /* Mount the volume */
    serial_puts("[VFS] HFS_VolumeMountMemory\n");
    uart_flush();
    if (!HFS_VolumeMountMemory(&vol->volume, volumeData, volumeSize, vol->vref)) {
        serial_puts("[VFS] Mount failed: HFS_VolumeMountMemory failed\n");
        DisposePtr((Ptr)volumeData);
        return false;
    }

    /* Initialize catalog */
    serial_puts("[VFS] HFS_CatalogInit\n");
    uart_flush();
    if (!HFS_CatalogInit(&vol->catalog, &vol->volume)) {
        HFS_VolumeUnmount(&vol->volume);
        DisposePtr((Ptr)volumeData);
        serial_puts("[VFS] Mount failed: HFS_CatalogInit failed\n");
        return false;
    }

    /* Mark as mounted and initialize overlay */
    vol->mounted = true;
    memset(vol->overlay, 0, sizeof(vol->overlay));
    vol->openHead = 0;
    vol->overlayCount = 0;
    vol->nextCNID = 5000;  /* Start above typical HFS CNIDs */
    strncpy(vol->name, volName, sizeof(vol->name) - 1);
    vol->name[sizeof(vol->name) - 1] = '\0';
    VFS_FinishMount(vol);

    serial_puts("[VFS] Boot volume mounted successfully (1MB)\n");
    uart_flush();

    /* Notify mount callback */
    for (int cb = 0; cb < VFS_MAX_SUBSCRIBERS; cb++) if (g_vfs.mountCallback[cb]) {
        g_vfs.mountCallback[cb](vol->vref, volName);
    }

    return true;
}

/* Format an ATA disk with HFS filesystem - REQUIRES EXPLICIT CALL */
bool VFS_FormatATA(int ata_device_index, const char* volName) {


    if (!g_vfs.initialized) {
        FS_LOG_DEBUG("VFS: Not initialized\n");
        return false;
    }

    /* Initialize temporary block device */
    HFS_BlockDev bd;
    if (!HFS_BD_InitATA(&bd, ata_device_index, false)) {
        FS_LOG_DEBUG("VFS: Failed to initialize ATA block device for formatting\n");
        return false;
    }

    /* Format the volume */
    FS_LOG_DEBUG("VFS: Formatting ATA device %d as '%s'...\n", ata_device_index, volName);
    bool result = HFS_FormatVolume(&bd, volName);

    /* Close block device */
    HFS_BD_Close(&bd);

    if (result) {
        FS_LOG_DEBUG("VFS: ATA device %d formatted successfully\n", ata_device_index);
    } else {
        FS_LOG_DEBUG("VFS: Failed to format ATA device %d\n", ata_device_index);
    }

    return result;
}

bool VFS_MountATA(int ata_device_index, const char* volName, VRefNum* vref) {
    if (!g_vfs.initialized) {
        FS_LOG_DEBUG("VFS: Not initialized\n");
        return false;
    }

    /* Allocate volume slot */
    VFSVolume* vol = VFS_AllocVolume();
    if (!vol) {
        FS_LOG_DEBUG("VFS: No free volume slots\n");
        return false;
    }

    /* Assign vref */
    vol->vref = g_vfs.nextVRef++;

    /* Initialize block device from ATA */
    if (!HFS_BD_InitATA(&vol->volume.bd, ata_device_index, false)) {
        FS_LOG_DEBUG("VFS: Failed to initialize ATA block device\n");
        return false;
    }

    /* Check if disk is formatted by reading MDB */
    uint8_t mdbSector[512];

    if (!HFS_BD_ReadSector(&vol->volume.bd, HFS_MDB_SECTOR, mdbSector)) {
        FS_LOG_DEBUG("VFS: Failed to read MDB sector\n");
        HFS_BD_Close(&vol->volume.bd);
        return false;
    }

    /* Check HFS signature */
    uint16_t sig = be16_read(&mdbSector[0]);

    if (sig != HFS_SIGNATURE) {
        FS_LOG_DEBUG("VFS: ERROR - Disk is not formatted with HFS (signature: 0x%04x)\n", sig);
        FS_LOG_DEBUG("VFS: Use VFS_FormatATA() to format this disk first\n");
        HFS_BD_Close(&vol->volume.bd);
        return false;
    }

    /* Disk is formatted, proceed with mounting */
    FS_LOG_DEBUG("VFS: Found valid HFS signature, mounting...\n");

    /* Parse MDB into volume structure */
    HFS_MDB* mdb = &vol->volume.mdb;

    mdb->drSigWord    = be16_read(&mdbSector[0]);
    mdb->drCrDate     = be32_read(&mdbSector[4]);
    mdb->drLsMod      = be32_read(&mdbSector[8]);
    mdb->drAtrb       = be16_read(&mdbSector[12]);
    mdb->drNmFls      = be16_read(&mdbSector[14]);
    mdb->drVBMSt      = be16_read(&mdbSector[16]);
    mdb->drAllocPtr   = be16_read(&mdbSector[18]);
    mdb->drNmAlBlks   = be16_read(&mdbSector[20]);
    mdb->drAlBlkSiz   = be32_read(&mdbSector[22]);
    mdb->drClpSiz     = be32_read(&mdbSector[26]);
    mdb->drAlBlSt     = be16_read(&mdbSector[30]);
    mdb->drNxtCNID    = be32_read(&mdbSector[32]);
    mdb->drFreeBks    = be16_read(&mdbSector[36]);

    /* Volume name - Pascal string: first byte is length */
    memcpy(mdb->drVN, &mdbSector[38], 28);
    if ((unsigned char)mdb->drVN[0] > 27) {
        mdb->drVN[0] = 27;
    }

    /* Validate allocation block size - must be non-zero and power of 2 */
    if (mdb->drAlBlkSiz == 0 || mdb->drAlBlkSiz > 65536 ||
        (mdb->drAlBlkSiz & (mdb->drAlBlkSiz - 1)) != 0) {
        FS_LOG_DEBUG("VFS: Invalid allocation block size %u on ATA volume\n", mdb->drAlBlkSiz);
        return false;
    }

    /* Catalog file */
    mdb->drCTFlSize = be32_read(&mdbSector[142]);
    for (int i = 0; i < 3; i++) {
        mdb->drCTExtRec[i].startBlock = be16_read(&mdbSector[146 + i * 4]);
        mdb->drCTExtRec[i].blockCount = be16_read(&mdbSector[148 + i * 4]);
    }

    /* Extents file */
    mdb->drXTFlSize = be32_read(&mdbSector[126]);
    for (int i = 0; i < 3; i++) {
        mdb->drXTExtRec[i].startBlock = be16_read(&mdbSector[130 + i * 4]);
        mdb->drXTExtRec[i].blockCount = be16_read(&mdbSector[132 + i * 4]);
    }

    /* Cache volume parameters */
    vol->volume.alBlkSize = mdb->drAlBlkSiz;
    vol->volume.alBlSt = mdb->drAlBlSt;
    vol->volume.numAlBlks = mdb->drNmAlBlks;
    vol->volume.vbmStart = mdb->drVBMSt;
    vol->volume.catFileSize = mdb->drCTFlSize;
    memcpy(vol->volume.catExtents, mdb->drCTExtRec, sizeof(vol->volume.catExtents));
    vol->volume.extFileSize = mdb->drXTFlSize;
    memcpy(vol->volume.extExtents, mdb->drXTExtRec, sizeof(vol->volume.extExtents));
    vol->volume.nextCNID = mdb->drNxtCNID;
    vol->volume.rootDirID = 2;  /* HFS root is always 2 */

    /* Mark volume as mounted */
    vol->volume.vRefNum = vol->vref;
    vol->volume.mounted = true;

    /* Try to initialize catalog */
    if (!HFS_CatalogInit(&vol->catalog, &vol->volume)) {
        FS_LOG_DEBUG("VFS: Warning - Failed to initialize catalog for ATA volume\n");
        /* Continue anyway for empty formatted volumes */
    }

    /* Mark as mounted and initialize overlay */
    vol->mounted = true;
    memset(vol->overlay, 0, sizeof(vol->overlay));
    vol->openHead = 0;
    vol->overlayCount = 0;
    vol->nextCNID = 5000;
    strncpy(vol->name, volName, sizeof(vol->name) - 1);
    vol->name[sizeof(vol->name) - 1] = '\0';
    VFS_FinishMount(vol);

    FS_LOG_DEBUG("VFS: Mounted ATA volume '%s' as vRef %d\n", volName, vol->vref);

    /* Return vref */
    if (vref) {
        *vref = vol->vref;
    }

    /* Notify mount callback */
    for (int cb = 0; cb < VFS_MAX_SUBSCRIBERS; cb++) if (g_vfs.mountCallback[cb]) {
        g_vfs.mountCallback[cb](vol->vref, volName);
    }

    return true;
}

/* Format an SDHCI SD card with HFS filesystem - REQUIRES EXPLICIT CALL */
bool VFS_FormatSDHCI([[maybe_unused]] int drive_index, [[maybe_unused]] const char* volName) {


    if (!g_vfs.initialized) {
        FS_LOG_DEBUG("VFS: Not initialized\n");
        return false;
    }

    #ifdef __ARM__
    /* Initialize temporary block device */
    HFS_BlockDev bd;
    if (!HFS_BD_InitSDHCI(&bd, drive_index, false)) {
        FS_LOG_DEBUG("VFS: Failed to initialize SDHCI block device for formatting\n");
        return false;
    }

    /* Format the volume */
    FS_LOG_DEBUG("VFS: Formatting SDHCI drive %d as '%s'...\n", drive_index, volName);
    bool result = HFS_FormatVolume(&bd, volName);

    /* Close block device */
    HFS_BD_Close(&bd);

    if (result) {
        FS_LOG_DEBUG("VFS: SDHCI drive %d formatted successfully\n", drive_index);
    } else {
        FS_LOG_DEBUG("VFS: Failed to format SDHCI drive %d\n", drive_index);
    }

    return result;
    #else
    FS_LOG_DEBUG("VFS: SDHCI not supported on this platform\n");
    return false;
    #endif
}

bool VFS_MountSDHCI([[maybe_unused]] int drive_index, [[maybe_unused]] const char* volName, [[maybe_unused]] VRefNum* vref) {
    if (!g_vfs.initialized) {
        FS_LOG_DEBUG("VFS: Not initialized\n");
        return false;
    }

    #ifdef __ARM__
    /* Allocate volume slot */
    VFSVolume* vol = VFS_AllocVolume();
    if (!vol) {
        FS_LOG_DEBUG("VFS: No free volume slots\n");
        return false;
    }

    /* Assign vref */
    vol->vref = g_vfs.nextVRef++;

    /* Initialize block device from SDHCI */
    if (!HFS_BD_InitSDHCI(&vol->volume.bd, drive_index, false)) {
        FS_LOG_DEBUG("VFS: Failed to initialize SDHCI block device\n");
        return false;
    }

    /* Check if disk is formatted by reading MDB */
    uint8_t mdbSector[512];

    if (!HFS_BD_ReadSector(&vol->volume.bd, HFS_MDB_SECTOR, mdbSector)) {
        FS_LOG_DEBUG("VFS: Failed to read MDB sector from SDHCI\n");
        HFS_BD_Close(&vol->volume.bd);
        return false;
    }

    /* Check HFS signature */
    uint16_t sig = be16_read(&mdbSector[0]);

    if (sig != HFS_SIGNATURE) {
        FS_LOG_DEBUG("VFS: ERROR - SD card is not formatted with HFS (signature: 0x%04x)\n", sig);
        FS_LOG_DEBUG("VFS: Use VFS_FormatSDHCI() to format this SD card first\n");
        HFS_BD_Close(&vol->volume.bd);
        return false;
    }

    /* Disk is formatted, proceed with mounting */
    FS_LOG_DEBUG("VFS: Found valid HFS signature on SDHCI, mounting...\n");

    /* Parse MDB into volume structure */
    HFS_MDB* mdb = &vol->volume.mdb;

    mdb->drSigWord    = be16_read(&mdbSector[0]);
    mdb->drCrDate     = be32_read(&mdbSector[4]);
    mdb->drLsMod      = be32_read(&mdbSector[8]);
    mdb->drAtrb       = be16_read(&mdbSector[12]);
    mdb->drNmFls      = be16_read(&mdbSector[14]);
    mdb->drVBMSt      = be16_read(&mdbSector[16]);
    mdb->drAllocPtr   = be16_read(&mdbSector[18]);
    mdb->drNmAlBlks   = be16_read(&mdbSector[20]);
    mdb->drAlBlkSiz   = be32_read(&mdbSector[22]);
    mdb->drClpSiz     = be32_read(&mdbSector[26]);
    mdb->drAlBlSt     = be16_read(&mdbSector[30]);
    mdb->drNxtCNID    = be32_read(&mdbSector[32]);
    mdb->drFreeBks    = be16_read(&mdbSector[36]);

    /* Volume name - Pascal string: first byte is length */
    memcpy(mdb->drVN, &mdbSector[38], 28);
    if ((unsigned char)mdb->drVN[0] > 27) {
        mdb->drVN[0] = 27;
    }

    /* Validate allocation block size - must be non-zero and power of 2 */
    if (mdb->drAlBlkSiz == 0 || mdb->drAlBlkSiz > 65536 ||
        (mdb->drAlBlkSiz & (mdb->drAlBlkSiz - 1)) != 0) {
        FS_LOG_DEBUG("VFS: Invalid allocation block size %u on SDHCI volume\n", mdb->drAlBlkSiz);
        return false;
    }

    /* Catalog file */
    mdb->drCTFlSize = be32_read(&mdbSector[142]);
    for (int i = 0; i < 3; i++) {
        mdb->drCTExtRec[i].startBlock = be16_read(&mdbSector[146 + i * 4]);
        mdb->drCTExtRec[i].blockCount = be16_read(&mdbSector[148 + i * 4]);
    }

    /* Extents file */
    mdb->drXTFlSize = be32_read(&mdbSector[126]);
    for (int i = 0; i < 3; i++) {
        mdb->drXTExtRec[i].startBlock = be16_read(&mdbSector[130 + i * 4]);
        mdb->drXTExtRec[i].blockCount = be16_read(&mdbSector[132 + i * 4]);
    }

    /* Cache volume parameters */
    vol->volume.alBlkSize = mdb->drAlBlkSiz;
    vol->volume.alBlSt = mdb->drAlBlSt;
    vol->volume.numAlBlks = mdb->drNmAlBlks;
    vol->volume.vbmStart = mdb->drVBMSt;
    vol->volume.catFileSize = mdb->drCTFlSize;
    memcpy(vol->volume.catExtents, mdb->drCTExtRec, sizeof(vol->volume.catExtents));
    vol->volume.extFileSize = mdb->drXTFlSize;
    memcpy(vol->volume.extExtents, mdb->drXTExtRec, sizeof(vol->volume.extExtents));
    vol->volume.nextCNID = mdb->drNxtCNID;
    vol->volume.rootDirID = 2;  /* HFS root is always 2 */

    /* Mark volume as mounted */
    vol->volume.vRefNum = vol->vref;
    vol->volume.mounted = true;

    /* Try to initialize catalog */
    if (!HFS_CatalogInit(&vol->catalog, &vol->volume)) {
        FS_LOG_DEBUG("VFS: Warning - Failed to initialize catalog for SDHCI volume\n");
        /* Continue anyway for empty formatted volumes */
    }

    /* Mark as mounted and initialize overlay */
    vol->mounted = true;
    memset(vol->overlay, 0, sizeof(vol->overlay));
    vol->openHead = 0;
    vol->overlayCount = 0;
    vol->nextCNID = 5000;
    strncpy(vol->name, volName, sizeof(vol->name) - 1);
    vol->name[sizeof(vol->name) - 1] = '\0';
    VFS_FinishMount(vol);

    FS_LOG_DEBUG("VFS: Mounted SDHCI volume '%s' as vRef %d\n", volName, vol->vref);

    /* Return vref */
    if (vref) {
        *vref = vol->vref;
    }

    /* Notify mount callback */
    for (int cb = 0; cb < VFS_MAX_SUBSCRIBERS; cb++) if (g_vfs.mountCallback[cb]) {
        g_vfs.mountCallback[cb](vol->vref, volName);
    }

    return true;
    #else
    FS_LOG_DEBUG("VFS: SDHCI not supported on this platform\n");
    return false;
    #endif
}


/* ---- mounting an HFS+ volume from a storage drive ---- */

static int vfs_hp_read(void* ctx, uint64_t off, void* buf, uint32_t len) {
    static uint8_t bounce[64 * 512];
    int drive = (int)(intptr_t)ctx;
    uint8_t* out = buf;
    while (len) {
        uint64_t lba = off / 512;
        uint32_t skip = (uint32_t)(off % 512);
        if (skip == 0 && len >= 512) {                          /* whole sectors straight into the caller's buffer */
            uint32_t secs = len / 512;
            if (hal_storage_read_blocks(drive, lba, secs, out) != noErr) return -1;
            out += (size_t)secs * 512; off += (uint64_t)secs * 512; len -= secs * 512;
            continue;
        }
        uint32_t n = 512 - skip; if (n > len) n = len;
        if (hal_storage_read_blocks(drive, lba, 1, bounce) != noErr) return -1;
        memcpy(out, bounce + skip, n);
        out += n; off += n; len -= n;
    }
    return 0;
}

static int vfs_hp_write(void* ctx, uint64_t off, const void* buf, uint32_t len) {
    static uint8_t bounce[512];
    int drive = (int)(intptr_t)ctx;
    const uint8_t* in = buf;
    while (len) {
        uint64_t lba = off / 512;
        uint32_t skip = (uint32_t)(off % 512);
        if (skip == 0 && len >= 512) {                          /* whole sectors straight from the caller's buffer */
            uint32_t secs = len / 512;
            if (hal_storage_write_blocks(drive, lba, secs, in) != noErr) return -1;
            in += (size_t)secs * 512; off += (uint64_t)secs * 512; len -= secs * 512;
            continue;
        }
        uint32_t n = 512 - skip; if (n > len) n = len;           /* a partial sector: read, patch, write back */
        if (hal_storage_read_blocks(drive, lba, 1, bounce) != noErr) return -1;
        memcpy(bounce + skip, in, n);
        if (hal_storage_write_blocks(drive, lba, 1, bounce) != noErr) return -1;
        in += n; off += n; len -= n;
    }
    return 0;
}

/* A change to an HFS+ volume: stamp the time it happens, then (afterwards) write the header back and tell whoever lists the folder. */
static HPVol* hp_begin(VFSVolume* vol) {
    uint32_t now = 0;
    GetDateTime(&now);
    if (now) vol->hp->now = now;
    return vol->hp;
}

static bool hp_end(VFSVolume* vol, int result, DirID changed) {
    if (result != HP_OK) return false;
    if (HP_Flush(vol->hp) != HP_OK) return false;
    VFS_DirectoryChanged(vol->vref, changed);
    return true;
}

/* Rewrites one Finder-info word set of an item on an HFS+ volume. */
static bool hp_edit_info(VFSVolume* vol, FileID id, void (*edit)(HPEntry*, const void*), const void* arg) {
    HPEntry e;
    if (!HP_GetByID(vol->hp, id, &e)) return false;
    edit(&e, arg);
    return hp_end(vol, HP_SetFinderInfo(hp_begin(vol), id, e.finderInfo), e.parent);
}

/* Finds an HFS+ volume on the drive - in a GPT partition, or filling the disk - and mounts it as a VFS volume. */
bool VFS_MountHFSPlus(int drive, const char* fallbackName, VRefNum* vrefOut) {
    if (!g_vfs.initialized) return false;
    VFSVolume* vol = VFS_AllocVolume();
    if (!vol) return false;
    HPVol* hp = (HPVol*)NewPtr(sizeof(HPVol));
    if (!hp) return false;

    bool ok = false;
    uint8_t hdr[512];
    if (hal_storage_read_blocks(drive, 1, 1, hdr) == noErr && memcmp(hdr, "EFI PART", 8) == 0) {
        uint64_t entLBA = 0; uint32_t count, size;
        memcpy(&entLBA, hdr + 72, 8); memcpy(&count, hdr + 80, 4); memcpy(&size, hdr + 84, 4);   /* GPT is little-endian */
        for (uint32_t i = 0; i < count && i < 128 && !ok && size >= 128; i++) {
            uint8_t ent[512];
            uint64_t byteOff = (uint64_t)i * size;
            if (hal_storage_read_blocks(drive, entLBA + byteOff / 512, 1, ent) != noErr) break;
            const uint8_t* e = ent + byteOff % 512;
            uint64_t first; memcpy(&first, e + 32, 8);
            bool used = false; for (int k = 0; k < 16; k++) if (e[k]) used = true;
            if (used && first && HP_MountRW(hp, vfs_hp_read, vfs_hp_write, (void*)(intptr_t)drive, first * 512)) ok = true;
        }
    } else {
        ok = HP_MountRW(hp, vfs_hp_read, vfs_hp_write, (void*)(intptr_t)drive, 0);
    }
    if (!ok) { DisposePtr((Ptr)hp); return false; }

    HPEntry root;
    char name[32];
    strncpy(name, fallbackName, sizeof name - 1); name[sizeof name - 1] = '\0';
    if (HP_GetByID(hp, HP_ROOT_FOLDER, &root) && root.name[0]) { strncpy(name, root.name, sizeof name - 1); name[sizeof name - 1] = '\0'; }

    memset(vol, 0, sizeof *vol);
    vol->hp = hp; vol->hpDrive = drive;
    vol->vref = g_vfs.nextVRef++;
    vol->nextCNID = hp->nextCatalogID;
    strncpy(vol->name, name, sizeof vol->name - 1);
    vol->mounted = true;
    VFS_FinishMount(vol);
    say("[VFS] HFS+ volume \"%s\" mounted from drive %d (%u blocks of %u bytes)\n", name, drive, hp->totalBlocks, hp->blockSize);
    for (int cb = 0; cb < VFS_MAX_SUBSCRIBERS; cb++) if (g_vfs.mountCallback[cb]) g_vfs.mountCallback[cb](vol->vref, name);
    if (vrefOut) *vrefOut = vol->vref;
    return true;
}

int VFS_HFSPlusDrive(VRefNum vref) {
    VFSVolume* vol = VFS_FindVolume(vref);
    return vol && vol->hp ? vol->hpDrive : -1;
}

bool VFS_Unmount(VRefNum vref) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol) {
        return false;
    }

    if (vol->hp) { HP_Flush(vol->hp); DisposePtr((Ptr)vol->hp); vol->hp = NULL; }
    else {
        HFS_CatalogClose(&vol->catalog);
        HFS_VolumeUnmount(&vol->volume);
    }

    /* Mark as unmounted */
    vol->mounted = false;

    FS_LOG_DEBUG("VFS: Unmounted volume vRef %d\n", vref);
    return true;
}

/*
 * VFS_PopulateSystemFolder - fill in the System Folder.
 *
 * The root of the boot volume is built by hand in HFS_CreateBlankVolume, as a
 * single catalog leaf node that is already close to full, so extra entries
 * cannot go there. They go in the volume's RAM overlay instead, which is what
 * VFS_CreateFolder and VFS_CreateFile write to.
 *
 * This replaces VFS_PopulateInitialFiles, which had sat here with no callers
 * since the on-disk bootstrap superseded it - and which could not simply be
 * revived, because it created Read Me, About This Mac, Sample Document and
 * Notes without checking whether they already existed, so calling it would have
 * duplicated every one of them.
 *
 * Contents follow a clean System 7.1 install. The Fonts folder is 7.1's
 * headline change; before it, fonts lived inside the System suitcase. Only
 * documented type codes are used - the Clipboard and Note Pad File are left out
 * rather than guess at theirs.
 */
bool VFS_PopulateSystemFolder(void) {
    VFSVolume* vol = VFS_FindVolume(1);
    if (!vol || !vol->mounted) {
        FS_LOG_DEBUG("VFS: Cannot populate System Folder - boot volume not mounted\n");
        return false;
    }

    VRefNum vref = vol->vref;
    CatEntry sysEntry;
    if (!VFS_Lookup(vref, 2, "System Folder", &sysEntry)) {
        FS_LOG_DEBUG("VFS: System Folder not found on boot volume\n");
        return false;
    }
    DirID systemID = sysEntry.id;

    static const char* kSystemFolders[] = {
        "Apple Menu Items",
        "Control Panels",
        "Control Strip Modules",
        "Extensions",
        "Fonts",
        "Preferences",
        "PrintMonitor Documents",
        "Shutdown Items",
        "Startup Items",
        /* indexes above are used by name below; the rest are only created */
        "Application Support",
        "ColorSync Profiles",
        "Contextual Menu Items",
        "Favorites",
        "Help",
        "Internet Search Sites",
        "Language and Region Support",
        "Launcher Items",
        "Scripting Additions",
        "Scripts",
        "Text Encodings",
    };
    DirID controlPanelsID = 0, fontsID = 0, stripModulesID = 0, appleItemsID = 0;

    for (unsigned i = 0; i < sizeof(kSystemFolders) / sizeof(kSystemFolders[0]); i++) {
        CatEntry existing;
        DirID madeID = 0;
        if (VFS_Lookup(vref, systemID, kSystemFolders[i], &existing)) {
            madeID = existing.id;
        } else if (!VFS_CreateFolder(vref, systemID, kSystemFolders[i], &madeID)) {
            FS_LOG_DEBUG("VFS: Failed to create System Folder/%s\n", kSystemFolders[i]);
            madeID = 0;
        }
        if (i == 0) appleItemsID = madeID;      /* "Apple Menu Items" */
        if (i == 1) controlPanelsID = madeID;   /* "Control Panels" */
        if (i == 2) stripModulesID = madeID;    /* "Control Strip Modules" */
        if (i == 4) fontsID = madeID;           /* "Fonts" */
    }

    /* "Appearance" (the Appearance Manager's folder): theme files, wallpaper pictures, sound sets */
    {
        CatEntry existing;
        DirID appID = 0, prefsID = 0;
        if (VFS_Lookup(vref, systemID, "Appearance", &existing)) appID = existing.id;
        else VFS_CreateFolder(vref, systemID, "Appearance", &appID);
        if (appID) {
            static const char* kSub[] = { "Theme Files", "Desktop Pictures", "Sound Sets" };
            for (unsigned i = 0; i < 3; i++) {
                DirID subID = 0;
                if (!VFS_Lookup(vref, appID, kSub[i], &existing)) VFS_CreateFolder(vref, appID, kSub[i], &subID);
            }
        }
        /* the Appearance Manager's preferences: 'pref' / 'appr' */
        if (VFS_Lookup(vref, systemID, "Preferences", &existing)) {
            prefsID = existing.id;
            FileID madeID = 0;
            if (!VFS_Lookup(vref, prefsID, "Appearance Preferences", &existing))
                VFS_CreateFile(vref, prefsID, "Appearance Preferences", FOURCC('p','r','e','f'), FOURCC('a','p','p','r'), &madeID);
            if (!VFS_Lookup(vref, prefsID, "Monitors & Sound Preferences", &existing))
                VFS_CreateFile(vref, prefsID, "Monitors & Sound Preferences", FOURCC('a','l','p','f'), FOURCC('a','l','a','v'), &madeID);
        }
    }

    /* 'zsys'/'MACS' and 'FNDR'/'MACS' are the real type and creator pairs. */
    {
        CatEntry existing;
        FileID madeID = 0;
        if (!VFS_Lookup(vref, systemID, "System", &existing)) {
            VFS_CreateFile(vref, systemID, "System", FOURCC('z','s','y','s'), FOURCC('M','A','C','S'), &madeID);
        }
        if (!VFS_Lookup(vref, systemID, "Finder", &existing)) {
            VFS_CreateFile(vref, systemID, "Finder", FOURCC('F','N','D','R'), FOURCC('M','A','C','S'), &madeID);
        }
    }

    /* The applications: real files in the Applications folder, SimpleText carrying its icons and bundle in its resource fork. */
    {
        CatEntry apps;
        if (VFS_Lookup(vref, 2, "Applications", &apps)) {


#ifdef SEED_HELLO
            {   /* the launcher's proof: a ring-3 application whose data fork is its fragment */

                CatEntry existing;
                FileID hid = 0;
                if (!VFS_Lookup(vref, apps.id, "HelloWin", &existing) && VFS_CreateFile(vref, apps.id, "HelloWin", FOURCC('A','P','P','L'), FOURCC('H','E','L','O'), &hid)) {
                    VFSFile* hf = VFS_OpenFile(vref, hid, false);
                    if (hf) { uint32_t put = 0; VFS_WriteFile(hf, hellowin_pef, (uint32_t)(hellowin_pef_end - hellowin_pef), &put); VFS_CloseFile(hf); }
                }
            }
#endif
        }
    }

    /* ... and aliases to the applications, so they are one Apple-menu choice away. */
    if (appleItemsID) {
        CatEntry apps, existing, target;

        if (VFS_Lookup(vref, 2, "Applications", &apps)) {
            static const char* kApps[] = { "SimpleText", "MacPaint" };
            for (size_t i = 0; i < sizeof kApps / sizeof kApps[0]; i++) {
                if (!VFS_Lookup(vref, appleItemsID, kApps[i], &existing) && VFS_Lookup(vref, apps.id, kApps[i], &target)) {
                    FileID aliasID = 0;
                    Finder_CreateAliasFileTo(vref, appleItemsID, kApps[i], vref, &target, &aliasID);
                }
            }
        }
    }

    /* The Apple menu lists this folder: an alias to the Control Panels folder is in it, as in System 7. */
    if (appleItemsID && controlPanelsID) {
        CatEntry existing, target;

        if (!VFS_Lookup(vref, appleItemsID, "Control Panels", &existing) && VFS_Lookup(vref, systemID, "Control Panels", &target)) {
            FileID aliasID = 0;
            Finder_CreateAliasFileTo(vref, appleItemsID, "Control Panels", vref, &target, &aliasID);
        }
    }

    /* The Control Strip's modules: 'sdev' files, one per built-in module (bound to their code by name). */
    if (stripModulesID) {
        static const char* kModules[] = { "Control Panels", "Monitor Resolution", "Display", "Sound Volume" };
        for (unsigned i = 0; i < sizeof kModules / sizeof kModules[0]; i++) {
            CatEntry existing; FileID madeID = 0;
            if (!VFS_Lookup(vref, stripModulesID, kModules[i], &existing))
                VFS_CreateFile(vref, stripModulesID, kModules[i], FOURCC('s','d','e','v'), FOURCC('L','Z','R','S'), &madeID);
        }
    }

    /* One font suitcase per family the Toolbox ROM carries: type 'FFIL', creator 'DMOV'.
     * Opening one shows the family (see Finder/font_suitcase.h). */
    if (fontsID) {


        CatEntry existing; FileID madeID = 0;
        if (!VFS_Lookup(vref, fontsID, "System", &existing)) {
            VFS_CreateFile(vref, fontsID, "System", FOURCC('F','F','I','L'), FOURCC('D','M','O','V'), &madeID);
        }
        for (short i = 0; i < OF_FamilyCount(); i++) {
            const OutlineFamilyInfo* f = OF_FamilyAt(i);
            if (f && !VFS_Lookup(vref, fontsID, f->name, &existing)) {
                VFS_CreateFile(vref, fontsID, f->name, FOURCC('F','F','I','L'), FOURCC('D','M','O','V'), &madeID);
            }
        }
    }

    /* The control panels this build actually implements, so the folder shows
     * what the Control Panels menu can really open. */
    if (controlPanelsID) {
        static const char* kControlPanels[] = {
            "Appearance",
            "Monitors & Sound",
        };
        for (unsigned i = 0; i < sizeof(kControlPanels) / sizeof(kControlPanels[0]); i++) {
            CatEntry existing;
            FileID madeID = 0;
            /* Desktop Patterns is an APPC: an application carrying CDEV resources that
             * the system treats as a control panel at boot (see CdevRegistry.h). */
            uint32_t panelType = (strcmp(kControlPanels[i], "Appearance") == 0 || strcmp(kControlPanels[i], "Monitors & Sound") == 0) ? FOURCC('A','P','P','C') : FOURCC('c','d','e','v');
            uint32_t panelCreator = strcmp(kControlPanels[i], "Monitors & Sound") == 0 ? FOURCC('a','l','a','v') : (panelType == FOURCC('A','P','P','C')) ? FOURCC('a','p','c','p') : FOURCC('M','A','C','S');
            if (!VFS_Lookup(vref, controlPanelsID, kControlPanels[i], &existing)) {
                VFS_CreateFile(vref, controlPanelsID, kControlPanels[i],
                               panelType, panelCreator, &madeID);
            } else if (existing.type != panelType) {
                VFS_SetCatEntryInfo(vref, existing.id, panelType, existing.creator, existing.flags);
            }
        }
    }

    /* The administrator's folders are the disk's own: Users:root's Desktop Folder and Trash are aliases to the ones at the disk's
     * root (both invisible, like every user's), its Preferences an alias to the System Folder's. Made once; an image that still
     * has a real folder of that name keeps it. */
    {
        CatEntry users, root, sysPrefs;
        if (VFS_Lookup(vref, 2, "Users", &users) && VFS_Lookup(vref, users.id, "root", &root) && root.kind == kNodeDir) {
            DirID deskID = 0, trashID = 0;
            VFS_EnsureDesktopFolder(vref, &deskID);
            VFS_EnsureHiddenFolder(vref, "Trash", &trashID);
            bool havePrefs = VFS_Lookup(vref, systemID, "Preferences", &sysPrefs);
            const struct { const char* name; FileID target; bool hide; } kRootAliases[] = {
                { "Desktop Folder", deskID, true }, { "Trash", trashID, true }, { "Preferences", havePrefs ? sysPrefs.id : 0, false },
            };
            for (unsigned i = 0; i < sizeof kRootAliases / sizeof kRootAliases[0]; i++) {
                CatEntry existing, target; FileID aliasID = 0;
                if (!kRootAliases[i].target || VFS_Lookup(vref, root.id, kRootAliases[i].name, &existing)) continue;
                if (!VFS_GetByID(vref, kRootAliases[i].target, &target)) continue;
                if (!Finder_CreateAliasFileTo(vref, root.id, kRootAliases[i].name, vref, &target, &aliasID)) continue;
                CatEntry made;
                if (kRootAliases[i].hide && VFS_GetByID(vref, aliasID, &made))
                    VFS_SetCatEntryInfo(vref, aliasID, made.type, made.creator, (uint16_t)(made.flags | kFinderFlagHidden));
            }
        }
    }

    FS_LOG_DEBUG("VFS: System Folder populated\n");
    return true;
}

bool VFS_GetVolumeInfo(VRefNum vref, VolumeControlBlock* vcb) {
    if (!g_vfs.initialized || !vcb) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) {
        return false;
    }

    if (vol->hp) {
        memset(vcb, 0, sizeof *vcb);
        strncpy(vcb->name, vol->name, sizeof vcb->name - 1);
        vcb->vRefNum = vol->vref;
        vcb->totalBytes = (uint64_t)vol->hp->totalBlocks * vol->hp->blockSize;
        vcb->freeBytes = (uint64_t)vol->hp->freeBlocks * vol->hp->blockSize;
        vcb->rootID = HP_ROOT_FOLDER;
        vcb->mounted = true;
        return true;
    }
    return HFS_GetVolumeInfo(&vol->volume, vcb);
}

bool VFS_SetVolumeName(VRefNum vref, const char* newName) {
    if (!g_vfs.initialized || !newName || !*newName || strlen(newName) > 27 || strchr(newName, ':')) return false;
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (vol->hp) {
        if (!hp_end(vol, HP_Move(hp_begin(vol), HP_ROOT_FOLDER, HP_ROOT_PARENT, newName), HP_ROOT_FOLDER)) return false;
        strncpy(vol->name, newName, sizeof vol->name - 1); vol->name[sizeof vol->name - 1] = '\0';
        return true;
    }
    char* dst = vol->volume.volName;
    size_t cap = sizeof vol->volume.volName;
    strncpy(dst, newName, cap - 1);
    dst[cap - 1] = '\0';
    VFS_DirectoryChanged(vref, 2);
    return true;
}

VRefNum VFS_GetBootVRef(void) {
    /* Boot volume is always vRef 1 */
    return 1;
}

bool VFS_Enumerate(VRefNum vref, DirID dir, CatEntry* entries, int maxEntries, int* count) {

    FS_LOG_DEBUG("VFS_Enumerate: ENTRY vref=%d dir=%d maxEntries=%d\n", (int)vref, (int)dir, maxEntries);

    if (!g_vfs.initialized || !entries || !count) {
        FS_LOG_DEBUG("VFS_Enumerate: Invalid params\n");
        return false;
    }

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) {
        FS_LOG_DEBUG("VFS_Enumerate: vref %d not found or not mounted\n", (int)vref);
        return false;
    }

    int n = 0;

    /* First: get catalog entries (if B-tree available) */
    if (be_has_catalog(vol)) {
        int catCount = 0;
        be_enumerate(vol, dir, entries, maxEntries, &catCount);

        /* Answer from the overlay wherever it has something to say. */
        for (int i = 0; i < catCount && n < maxEntries; i++) {
            CatEntry current;
            if (!VFS_ApplyOverlay(vol, dir, &entries[i], &current)) continue;
            entries[n] = current;
            n++;
        }
    }

    /* Second: add entries moved INTO this directory from elsewhere */
    for (int i = 0; i < VFS_MAX_OVERLAY && n < maxEntries; i++) {
        VFSOverlayEntry* oe = &vol->overlay[i];
        if (!oe->active || oe->deleted) continue;
        if (oe->moved && !oe->created && oe->newParent == dir) {
            /* Check it wasn't already in catalog results for this dir */
            bool alreadyListed = false;
            for (int j = 0; j < n; j++) {
                if (entries[j].id == oe->id) { alreadyListed = true; break; }
            }
            if (!alreadyListed) {
                entries[n++] = oe->entry;
            }
        }
    }

    /* Third: add overlay-created entries in this directory */
    for (int i = 0; i < VFS_MAX_OVERLAY && n < maxEntries; i++) {
        VFSOverlayEntry* oe = &vol->overlay[i];
        if (!oe->active || oe->deleted || !oe->created) continue;
        if (oe->entry.parent == dir) {
            entries[n++] = oe->entry;
        }
    }

    *count = n;
    FS_LOG_DEBUG("VFS_Enumerate: returned %d entries\n", n);
    return true;
}

bool VFS_Lookup(VRefNum vref, DirID dir, const char* name, CatEntry* entry) {
    if (!g_vfs.initialized || !name || !entry) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    /* Check overlay first — created entries and renamed entries */
    for (int i = 0; i < VFS_MAX_OVERLAY; i++) {
        VFSOverlayEntry* oe = &vol->overlay[i];
        if (!oe->active || oe->deleted) continue;

        DirID effectiveParent = oe->moved ? oe->newParent : oe->entry.parent;
        if (effectiveParent == dir && strcmp(oe->entry.name, name) == 0) {
            *entry = oe->entry;
            return true;
        }
    }

    /* Fall through to catalog */
    if (!be_lookup(vol, dir, name, entry)) return false;

    /* Check if catalog result was deleted or moved away */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, entry->id);
    if (oe) {
        if (oe->deleted) return false;
        if (oe->moved && oe->newParent != dir) return false;
        if (oe->renamed) {
            if (strcmp(oe->entry.name, name) != 0) return false;      /* renamed away: the catalog's old name no longer names it */
            strncpy(entry->name, oe->entry.name, 31);
            entry->name[31] = '\0';
        }
    }

    return true;
}

bool VFS_GetByID(VRefNum vref, FileID id, CatEntry* entry) {
    if (!g_vfs.initialized || !entry) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    CatEntry catalogEntry;
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) {
        if (oe->deleted) return false;
        *entry = oe->entry;
        return true;
    }

    if (!be_getbyid(vol, id, &catalogEntry)) return false;
    *entry = catalogEntry;
    return true;
}

VFSFile* VFS_OpenFile(VRefNum vref, FileID id, bool resourceFork) {
    if (!g_vfs.initialized) return NULL;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return NULL;

    /* Does the overlay hold this file's contents?
     *
     * This used to ask whether the file was *created* in the overlay, which
     * is a different question. A file that shipped in the catalog and was
     * then edited and saved has overlay data but was never "created", so it
     * fell through to the catalog and reopened with its original text - the
     * save had worked, and nothing ever read the result. What matters here is
     * where the current contents live, so that is what is asked. */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (resourceFork && oe && !oe->deleted && (oe->created || oe->rsrcData)) {
        /* The resource fork of a file held in the overlay: its own buffer, empty until written */
        VFSFile* vfsFile = (VFSFile*)NewPtr(sizeof(VFSFile));
        if (!vfsFile) return NULL;
        memset(vfsFile, 0, sizeof(VFSFile));
        vfsFile->vref = vref; vfsFile->fileID = id; vfsFile->rsrc = true;
        if (oe->rsrcData && oe->rsrcDataSize > 0) {
            uint32_t cap = (oe->rsrcDataSize + 4095) & ~4095u;
            vfsFile->memData = (uint8_t*)NewPtr(cap);
            if (!vfsFile->memData) { DisposePtr((Ptr)vfsFile); return NULL; }
            memcpy(vfsFile->memData, oe->rsrcData, oe->rsrcDataSize);
            vfsFile->memSize = oe->rsrcDataSize; vfsFile->memCapacity = cap;
        }
        return vfsFile;
    }
    if (!resourceFork && oe && !oe->deleted && (oe->created || oe->fileData)) {
        /* Overlay-backed file — use in-memory buffer */
        VFSFile* vfsFile = (VFSFile*)NewPtr(sizeof(VFSFile));
        if (!vfsFile) return NULL;
        memset(vfsFile, 0, sizeof(VFSFile));
        vfsFile->vref = vref;
        vfsFile->fileID = id;

        /* Load any previously persisted data */
        if (oe->fileData && oe->fileDataSize > 0) {
            uint32_t cap = (oe->fileDataSize + 4095) & ~4095u;
            vfsFile->memData = (uint8_t*)NewPtr(cap);
            if (!vfsFile->memData) {
                /* Allocation failed - cannot open file with existing data */
                DisposePtr((Ptr)vfsFile);
                return NULL;
            }
            memcpy(vfsFile->memData, oe->fileData, oe->fileDataSize);
            vfsFile->memSize = oe->fileDataSize;
            vfsFile->memCapacity = cap;
        }
        return vfsFile;
    }

    /* HFS+-backed file */
    if (vol->hp) {
        HPEntry he;
        if (!HP_GetByID(vol->hp, id, &he)) return NULL;
        return hp_open(vol, vref, &he, resourceFork);
    }

    /* HFS-backed file */
    HFSFile* hfsFile = HFS_FileOpen(&vol->catalog, id, resourceFork);
    if (!hfsFile) return NULL;

    VFSFile* vfsFile = (VFSFile*)NewPtr(sizeof(VFSFile));
    if (!vfsFile) {
        HFS_FileClose(hfsFile);
        return NULL;
    }
    memset(vfsFile, 0, sizeof(VFSFile));
    vfsFile->hfsFile = hfsFile;
    vfsFile->vref = vref;
    /* The file's identity, whatever is backing it. This was left at zero for
     * catalog-backed files, and VFS_CloseFile persists nothing without it -
     * so every write to a file that shipped with the volume was accepted,
     * buffered, and thrown away on close. */
    vfsFile->fileID = id;

    return vfsFile;
}

VFSFile* VFS_OpenByPath(VRefNum vref, const char* path, bool resourceFork) {
    if (!g_vfs.initialized || !path) return NULL;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) {
        return NULL;
    }

    if (vol->hp) {
        HPEntry he;
        if (!HP_LookupPath(vol->hp, path, &he)) return NULL;
        return hp_open(vol, vref, &he, resourceFork);
    }
    HFSFile* hfsFile = HFS_FileOpenByPath(&vol->catalog, path, resourceFork);
    if (!hfsFile) return NULL;

    VFSFile* vfsFile = (VFSFile*)NewPtr(sizeof(VFSFile));
    if (!vfsFile) {
        HFS_FileClose(hfsFile);
        return NULL;
    }

    vfsFile->hfsFile = hfsFile;
    vfsFile->vref = vref;

    return vfsFile;
}

void VFS_CloseFile(VFSFile* file) {
    if (!file) return;

    if (file->hfsFile) {
        HFS_FileClose(file->hfsFile);
    }
    if (file->hpEntry) {                                                /* only read: nothing to persist */
        DisposePtr((Ptr)file->hpEntry);
        DisposePtr((Ptr)file);
        return;
    }

    if (file->hpVol && file->memData) {                                 /* an HFS+ file that was opened, changed and is now closed: the buffer is the file */
        VFSVolume* hv = VFS_FindVolume(file->vref);
        if (hv && hv->hp == file->hpVol && file->dirty) {
            HPVol* hp = hp_begin(hv);
            int r = file->memSize ? HP_WriteFork(hp, file->fileID, file->rsrc, 0, file->memData, file->memSize) : HP_OK;
            if (r == HP_OK) r = HP_SetForkSize(hp, file->fileID, file->rsrc, file->memSize);
            HPEntry e;
            DirID parent = HP_GetByID(hp, file->fileID, &e) ? e.parent : HP_ROOT_FOLDER;
            if (!hp_end(hv, r, parent)) say("[VFS] HFS+ write of file %u failed (%d)\n", (unsigned)file->fileID, r);
        }
        DisposePtr((Ptr)file->memData);
        DisposePtr((Ptr)file);
        return;
    }

    /* A resource fork written in the overlay persists into its own buffer */
    if (file->rsrc && file->memData && file->memSize > 0 && file->fileID != 0) {
        VFSVolume* rv = VFS_FindVolume(file->vref);
        VFSOverlayEntry* roe = rv ? VFS_FindOverlay(rv, file->fileID) : NULL;
        if (roe) {
            if (roe->rsrcData) { DisposePtr((Ptr)roe->rsrcData); roe->rsrcData = NULL; roe->rsrcDataSize = 0; }
            roe->rsrcData = (uint8_t*)NewPtr(file->memSize);
            if (roe->rsrcData) { memcpy(roe->rsrcData, file->memData, file->memSize); roe->rsrcDataSize = file->memSize; }
        }
        DisposePtr((Ptr)file->memData);
        DisposePtr((Ptr)file);
        return;
    }

    /* Persist in-memory data to overlay entry on close */
    if (file->memData && file->memSize > 0 && file->fileID != 0) {
        VFSVolume* vol = VFS_FindVolume(file->vref);
        if (vol) {
            VFSOverlayEntry* oe = VFS_FindOverlay(vol, file->fileID);

            /* A file that came from the catalog has no overlay entry until
             * something changes it. Without one the write was dropped here in
             * silence: opening a document that shipped with the volume,
             * editing it and saving appeared to work and changed nothing.
             * Give it an entry now, seeded from the catalog so the rest of
             * the record survives. */
            if (!oe) {
                CatEntry existing;
                if (VFS_GetByID(file->vref, file->fileID, &existing)) {
                    oe = VFS_AllocOverlay(vol);
                    if (oe) {
                        oe->id = file->fileID;
                        oe->entry = existing;
                    }
                }
            }

            if (oe) {
                /* Free old persisted data */
                if (oe->fileData) {
                    DisposePtr((Ptr)oe->fileData);
                    oe->fileData = NULL;
                    oe->fileDataSize = 0;
                }
                /* Copy current buffer to overlay */
                oe->fileData = (uint8_t*)NewPtr(file->memSize);
                if (oe->fileData) {
                    memcpy(oe->fileData, file->memData, file->memSize);
                    oe->fileDataSize = file->memSize;
                    /* Update CatEntry size and modification time */
                    oe->entry.size = file->memSize;

                    uint32_t now = 0;
                    GetDateTime(&now);
                    if (now != 0) {
                        oe->entry.modTime = now;
                    }
                    /* The listing shows size and date, so a write changes it. */
                    VFS_DirectoryChanged(file->vref, oe->entry.parent);
                }
            }
        }
    }

    if (file->memData) {
        DisposePtr((Ptr)file->memData);
    }

    DisposePtr((Ptr)file);
}

bool VFS_ReadFile(VFSFile* file, void* buffer, uint32_t length, uint32_t* bytesRead) {
    if (!file || !buffer) return false;

    /* In-memory file */
    if (file->memData) {
        uint32_t avail = (file->memPosition < file->memSize) ?
                          file->memSize - file->memPosition : 0;
        uint32_t toRead = (length < avail) ? length : avail;
        if (toRead > 0) {
            memcpy(buffer, file->memData + file->memPosition, toRead);
            file->memPosition += toRead;
        }
        if (bytesRead) *bytesRead = toRead;
        return true;
    }

    /* disk-backed file */
    if (!backed(file)) return false;
    return bk_read(file, buffer, length, bytesRead);
}

/* A file still backed by the HFS volume has no write path yet: copy it into the
 * overlay buffer first, so a write extends the existing contents instead of
 * replacing them with an empty buffer. */
static bool vfs_promote_to_memory(VFSFile* file) {
    if (file->memData || !backed(file)) return true;
    uint32_t size = bk_size(file), pos = bk_tell(file);
    uint32_t cap = ((size ? size : 1) + 4095) & ~4095u;
    uint8_t* buf = (uint8_t*)NewPtr(cap);
    if (!buf) return false;
    memset(buf, 0, cap);
    uint32_t got = 0;
    if (size && (!bk_seek(file, 0) || !bk_read(file, buf, size, &got))) { DisposePtr((Ptr)buf); return false; }
    file->memData = buf; file->memCapacity = cap; file->memSize = got; file->memPosition = pos > got ? got : pos;
    if (file->hpEntry) { DisposePtr((Ptr)file->hpEntry); file->hpEntry = NULL; }     /* from here the buffer is the file */
    return true;
}

bool VFS_WriteFile(VFSFile* file, const void* buffer, uint32_t length, uint32_t* bytesWritten) {
    if (!file || !buffer) return false;

    if (!vfs_promote_to_memory(file)) return false;

    /* Check for integer overflow in position + length */
    if (length > (uint32_t)0xFFFFFFFF - file->memPosition) return false;

    /* Ensure we have an in-memory buffer */
    uint32_t endPos = file->memPosition + length;

    if (endPos > file->memCapacity) {
        /* Grow buffer — round up to 4KB blocks (check for overflow in rounding) */
        if (endPos > (uint32_t)0xFFFFF000) return false;  /* Would overflow when rounding up */
        uint32_t newCap = (endPos + 4095) & ~4095u;
        uint8_t* newBuf = (uint8_t*)NewPtr(newCap);
        if (!newBuf) return false;
        memset(newBuf, 0, newCap);
        if (file->memData && file->memSize > 0) {
            memcpy(newBuf, file->memData, file->memSize);
            DisposePtr((Ptr)file->memData);
        }
        file->memData = newBuf;
        file->memCapacity = newCap;
    }

    memcpy(file->memData + file->memPosition, buffer, length);
    file->dirty = true;
    file->memPosition += length;
    if (file->memPosition > file->memSize) {
        file->memSize = file->memPosition;
    }

    if (bytesWritten) *bytesWritten = length;
    return true;
}

bool VFS_SeekFile(VFSFile* file, uint32_t position) {
    if (!file) return false;
    if (file->memData || !backed(file)) {
        file->memPosition = position;
        return true;
    }
    return bk_seek(file, position);
}

/* Cut a file (an overlay file's fork) to a length, or lengthen it with zeros. */
bool VFS_SetFileSize(VFSFile* file, uint32_t size) {
    if (!file || !vfs_promote_to_memory(file)) return false;
    if (size > file->memSize) {
        uint32_t keep = file->memPosition, put = 0; static const uint8_t z[256] = { 0 };
        file->memPosition = file->memSize;
        while (file->memSize < size) { uint32_t n = size - file->memSize; if (n > sizeof z) n = sizeof z; if (!VFS_WriteFile(file, z, n, &put) || !put) return false; }
        file->memPosition = keep; return true;
    }
    file->memSize = size; if (file->memPosition > size) file->memPosition = size;
    file->dirty = true;
    return true;
}

uint32_t VFS_GetFileSize(VFSFile* file) {
    if (!file) return 0;
    if (file->memData || !backed(file)) return file->memSize;
    return bk_size(file);
}

uint32_t VFS_GetFilePosition(VFSFile* file) {
    if (!file) return 0;
    if (file->memData || !backed(file)) return file->memPosition;
    return bk_tell(file);
}

/* Move entry to a new parent directory (overlay-based) */
bool VFS_MoveOverlay(VRefNum vref, FileID id, DirID newParent,
                     const char* newName, const CatEntry* current) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted || !current) return false;

    if (vol->hp) {
        HPEntry e;
        if (!HP_GetByID(vol->hp, id, &e)) return false;
        if (!hp_end(vol, HP_Move(hp_begin(vol), id, newParent, newName ? newName : e.name), e.parent)) return false;
        if ((uint32_t)newParent != e.parent) VFS_DirectoryChanged(vref, newParent);
        return true;
    }

    /* Check if already in overlay */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) {
        oe->moved = true;
        oe->newParent = newParent;
        oe->entry.parent = newParent;
        if (newName) {
            strncpy(oe->entry.name, newName, 31);
            oe->entry.name[31] = '\0';
            oe->renamed = true;
        }
        return true;
    }

    /* Create new overlay entry */
    oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    oe->id = id;
    oe->moved = true;
    oe->newParent = newParent;
    oe->entry = *current;
    oe->entry.parent = newParent;
    if (newName) {
        strncpy(oe->entry.name, newName, 31);
        oe->entry.name[31] = '\0';
        oe->renamed = true;
    }

    FS_LOG_DEBUG("VFS_MoveOverlay: Moved ID %u to parent %u\n", id, newParent);
    return true;
}


void VFS_SetChangeCallback(VFS_ChangeCallback callback) {
    for (int i = 0; callback && i < VFS_MAX_SUBSCRIBERS; i++) {
        if (g_vfs.changeCallback[i] == callback) return;
        if (!g_vfs.changeCallback[i]) { g_vfs.changeCallback[i] = callback; return; }
    }
}

/*
 * VFS_DirectoryChanged - announce that a directory's contents have changed.
 *
 * Anything showing a directory is showing a snapshot taken when it was opened.
 * The Finder refreshes its own windows after its own operations, but had no
 * way to hear about a change made anywhere else - saving a new document from
 * SimpleText left an open Finder window still listing what was there before.
 * Every mutation says so here, once, and whoever is displaying it decides what
 * to do about it.
 */
static void VFS_DirectoryChanged(VRefNum vref, DirID dir) {
    for (int cb = 0; cb < VFS_MAX_SUBSCRIBERS; cb++) if (g_vfs.changeCallback[cb]) {
        g_vfs.changeCallback[cb](vref, dir);
    }
}


/* Write operations */
bool VFS_CreateFolder(VRefNum vref, DirID parent, const char* name, DirID* newID) {
    FS_LOG_DEBUG("VFS_CreateFolder: Creating folder '%s' in parent %d\n", name, parent);

    if (!name || !newID) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    if (vol->hp) { uint32_t id = 0; if (!hp_end(vol, HP_CreateFolder(hp_begin(vol), parent, name, &id), parent)) return false; *newID = id; return true; }

    VFSOverlayEntry* oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    /* Get current time for timestamps */

    uint32_t now = 0;
    GetDateTime(&now);

    FileID id = vol->nextCNID++;
    oe->id = id;
    oe->created = true;
    strncpy(oe->entry.name, name, 31);
    oe->entry.name[31] = '\0';
    oe->entry.kind = kNodeDir;
    oe->entry.parent = parent;
    oe->entry.id = id;
    oe->entry.createTime = now;
    oe->entry.modTime = now;

    *newID = id;
    FS_LOG_DEBUG("VFS_CreateFolder: Created folder '%s' with ID %u\n", name, id);
    VFS_DirectoryChanged(vref, parent);
        return true;
}

bool VFS_CreateFile(VRefNum vref, DirID parent, const char* name,
                   uint32_t type, uint32_t creator, FileID* newID) {
    FS_LOG_DEBUG("VFS_CreateFile: Creating file '%s'\n", name);

    if (!name || !newID) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    if (vol->hp) { uint32_t id = 0; if (!hp_end(vol, HP_CreateFile(hp_begin(vol), parent, name, type, creator, &id), parent)) return false; *newID = id; return true; }

    VFSOverlayEntry* oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    /* Get current time for timestamps */

    uint32_t now = 0;
    GetDateTime(&now);

    FileID id = vol->nextCNID++;
    oe->id = id;
    oe->created = true;
    strncpy(oe->entry.name, name, 31);
    oe->entry.name[31] = '\0';
    oe->entry.kind = kNodeFile;
    oe->entry.type = type;
    oe->entry.creator = creator;
    OSTypeToString(type, oe->entry.type_str, sizeof oe->entry.type_str);
    OSTypeToString(creator, oe->entry.creator_str, sizeof oe->entry.creator_str);
    oe->entry.parent = parent;
    oe->entry.id = id;
    oe->entry.createTime = now;
    oe->entry.modTime = now;

    *newID = id;
    FS_LOG_DEBUG("VFS_CreateFile: Created file '%s' with ID %u\n", name, id);
    VFS_DirectoryChanged(vref, parent);
        return true;
}

bool VFS_Rename(VRefNum vref, FileID id, const char* newName) {
    FS_LOG_DEBUG("VFS_Rename: Renaming file/folder %u to '%s'\n", id, newName);

    if (!newName || strlen(newName) == 0 || strlen(newName) > 31) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    if (vol->hp) {
        HPEntry e;
        if (!HP_GetByID(vol->hp, id, &e)) return false;
        if (!hp_end(vol, HP_Move(hp_begin(vol), id, id == HP_ROOT_FOLDER ? HP_ROOT_PARENT : e.parent, newName), e.parent)) return false;
        if (id == HP_ROOT_FOLDER) { strncpy(vol->name, newName, sizeof vol->name - 1); vol->name[sizeof vol->name - 1] = '\0'; }
        return true;
    }

    /* Check if already in overlay */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) {
        /* Update existing overlay entry */
        strncpy(oe->entry.name, newName, 31);
        oe->entry.name[31] = '\0';
        oe->renamed = true;
        {
            CatEntry changed;
            if (VFS_GetByID(vref, id, &changed)) {
                VFS_DirectoryChanged(vref, changed.parent);
            }
        }
        return true;
    }

    /* Create new overlay entry from catalog data */
    CatEntry catEntry;
    if (!be_getbyid(vol, id, &catEntry)) {
        return false;
    }

    oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    oe->id = id;
    oe->renamed = true;
    oe->entry = catEntry;
    strncpy(oe->entry.name, newName, 31);
    oe->entry.name[31] = '\0';

    FS_LOG_DEBUG("VFS_Rename: Successfully renamed ID %u to '%s'\n", id, newName);
    {
            CatEntry changed;
            if (VFS_GetByID(vref, id, &changed)) {
                VFS_DirectoryChanged(vref, changed.parent);
            }
        }
        return true;
}

bool VFS_Delete(VRefNum vref, FileID id) {
    FS_LOG_DEBUG("VFS_Delete: Deleting file/folder ID %u\n", id);

    /* Protect root and system folders */
    if (id <= 2) return false;

    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    if (vol->hp) {
        HPEntry e;
        if (!HP_GetByID(vol->hp, id, &e)) return false;
        return hp_end(vol, HP_Delete(hp_begin(vol), id), e.parent);
    }

    /* Check if it's an overlay-created entry */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) {
        if (oe->created) {
            /* Was created in overlay — free data and remove the slot */
            if (oe->fileData) {
                DisposePtr((Ptr)oe->fileData);
                oe->fileData = NULL;
            }
            if (oe->rsrcData) {
                DisposePtr((Ptr)oe->rsrcData);
                oe->rsrcData = NULL; oe->rsrcDataSize = 0;
            }
            oe->active = false;
            vol->overlayCount--;
        } else {
            /* Mark catalog entry as deleted */
            oe->deleted = true;
        }
        {
            CatEntry changed;
            if (VFS_GetByID(vref, id, &changed)) {
                VFS_DirectoryChanged(vref, changed.parent);
            }
        }
        return true;
    }

    /* Mark catalog entry as deleted via new overlay slot */
    oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    oe->id = id;
    oe->deleted = true;

    FS_LOG_DEBUG("VFS_Delete: Marked ID %u as deleted\n", id);
    {
            CatEntry changed;
            if (VFS_GetByID(vref, id, &changed)) {
                VFS_DirectoryChanged(vref, changed.parent);
            }
        }
        return true;
}

/* The overlay record for an item, made from its catalog record if it has none yet. */
typedef struct { int16_t h, v; } LocArg;
static void hp_edit_loc(HPEntry* e, const void* a) {
    const LocArg* l = a;
    e->finderInfo[2] = (e->finderInfo[2] & 0xFFFF0000u) | (uint16_t)l->v;
    e->finderInfo[3] = (e->finderInfo[3] & 0x0000FFFFu) | ((uint32_t)(uint16_t)l->h << 16);
}
typedef struct { int16_t t, l, b, r, mode; } WinArg;
static void hp_edit_win(HPEntry* e, const void* a) {
    const WinArg* w = a;
    e->finderInfo[0] = ((uint32_t)(uint16_t)w->t << 16) | (uint16_t)w->l;
    e->finderInfo[1] = ((uint32_t)(uint16_t)w->b << 16) | (uint16_t)w->r;
    e->finderInfo[3] = (e->finderInfo[3] & 0xFFFF0000u) | (uint16_t)w->mode;
}
typedef struct { int16_t v, h; } ScrollArg;
static void hp_edit_scroll(HPEntry* e, const void* a) {
    const ScrollArg* s = a;
    e->finderInfo[4] = ((uint32_t)(uint16_t)s->v << 16) | (uint16_t)s->h;
}
static void hp_edit_chain(HPEntry* e, const void* a) { e->finderInfo[5] = *(const uint32_t*)a; }
typedef struct { uint32_t type, creator; uint16_t flags; } InfoArg;
static void hp_edit_type(HPEntry* e, const void* a) {
    const InfoArg* i = a;
    if (!e->isFolder) { e->finderInfo[0] = i->type; e->finderInfo[1] = i->creator; }
    uint32_t fl = e->finderInfo[2] >> 16;
    fl = (i->flags & kFinderFlagHidden) ? fl | 0x4000u : fl & ~0x4000u;                      /* CatEntry.flags carries two bits: Finder-invisible */
    fl = (i->flags & kFinderFlagStationery) ? fl | 0x0800u : fl & ~0x0800u;                  /* and stationery pad */
    e->finderInfo[2] = (fl << 16) | (e->finderInfo[2] & 0xFFFFu);
}

static VFSOverlayEntry* VFS_OverlayFor(VFSVolume* vol, FileID id) {
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) return oe;
    CatEntry catEntry;
    if (!be_getbyid(vol, id, &catEntry)) {
        if (id != 2) return NULL;
        memset(&catEntry, 0, sizeof catEntry);              /* a volume's root has no record of its own: the disk's icon and window keep their place in this one */
        catEntry.kind = kNodeDir; catEntry.id = 2; catEntry.parent = 1;
        strncpy(catEntry.name, vol->name, sizeof catEntry.name - 1);
    }
    oe = VFS_AllocOverlay(vol);
    if (!oe) return NULL;
    oe->id = id;
    oe->entry = catEntry;
    return oe;
}

/* The Finder's spatial metadata (FInfo.fdLocation / DInfo.frLocation, DInfo.frRect and frView). They are changes to the
 * item's catalog record: they live with the item, not in any window's own state, so a folder keeps its icon positions and
 * its window's place across being closed and opened - and across restarts once the volume writes its catalog back. */
bool VFS_SetItemLocation(VRefNum vref, FileID id, int16_t h, int16_t v) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (vol->hp) { LocArg l = { h, v }; return hp_edit_info(vol, id, hp_edit_loc, &l); }
    VFSOverlayEntry* oe = VFS_OverlayFor(vol, id);
    if (!oe) return false;
    oe->entry.locH = h; oe->entry.locV = v;
    return true;
}

bool VFS_GetItemLocation(VRefNum vref, FileID id, int16_t* h, int16_t* v) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) { *h = oe->entry.locH; *v = oe->entry.locV; return true; }
    CatEntry ce; if (!be_getbyid(vol, id, &ce)) return false;
    *h = ce.locH; *v = ce.locV; return true;
}

bool VFS_SetFolderWindow(VRefNum vref, DirID id, int16_t top, int16_t left, int16_t bottom, int16_t right, int16_t viewMode) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (vol->hp) { WinArg w = { top, left, bottom, right, viewMode }; return hp_edit_info(vol, id, hp_edit_win, &w); }
    VFSOverlayEntry* oe = VFS_OverlayFor(vol, id);
    if (!oe) return false;
    oe->entry.rectT = top; oe->entry.rectL = left; oe->entry.rectB = bottom; oe->entry.rectR = right;
    oe->entry.viewMode = viewMode;
    return true;
}

/* A folder's DXInfo: where its window is scrolled to (frScroll), and the next open folder behind it (frOpenChain). */
bool VFS_SetFolderScroll(VRefNum vref, DirID id, int16_t v, int16_t h) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (vol->hp) { ScrollArg a = { v, h }; return hp_edit_info(vol, id, hp_edit_scroll, &a); }
    VFSOverlayEntry* oe = VFS_OverlayFor(vol, id);
    if (!oe) return false;
    oe->entry.scrollV = v; oe->entry.scrollH = h;
    return true;
}

bool VFS_SetOpenChain(VRefNum vref, DirID id, DirID next) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (vol->hp) { uint32_t n = next; return hp_edit_info(vol, id, hp_edit_chain, &n); }
    VFSOverlayEntry* oe = VFS_OverlayFor(vol, id);
    if (!oe) return false;
    oe->entry.openChain = next;
    return true;
}

/* The volume's own anchor of that chain: word 1 of the volume header's Finder info, the first open folder (0 = none). Volumes
 * that keep no header of their own (not HFS+) hold it in memory for the session. */
uint32_t VFS_GetOpenHead(VRefNum vref) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return 0;
    return vol->hp ? vol->hp->finderInfo[1] : vol->openHead;
}

bool VFS_SetOpenHead(VRefNum vref, DirID head) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;
    if (!vol->hp) { vol->openHead = head; return true; }
    if (HP_SetVolumeFinderWord(vol->hp, 1, head) != HP_OK) return false;
    return HP_Flush(vol->hp) == HP_OK;
}

bool VFS_SetCatEntryInfo(VRefNum vref, FileID id,
                         uint32_t type, uint32_t creator, uint16_t flags) {
    VFSVolume* vol = VFS_FindVolume(vref);
    if (!vol || !vol->mounted) return false;

    if (vol->hp) { InfoArg i = { type, creator, flags }; return hp_edit_info(vol, id, hp_edit_type, &i); }

    /* Check if already in overlay */
    VFSOverlayEntry* oe = VFS_FindOverlay(vol, id);
    if (oe) {
        oe->entry.type = type;
        oe->entry.creator = creator;
        OSTypeToString(type, oe->entry.type_str, sizeof oe->entry.type_str);
        OSTypeToString(creator, oe->entry.creator_str, sizeof oe->entry.creator_str);
        oe->entry.flags = flags;
        return true;
    }

    /* Create overlay entry from catalog */
    CatEntry catEntry;
    if (!be_getbyid(vol, id, &catEntry)) return false;

    oe = VFS_AllocOverlay(vol);
    if (!oe) return false;

    oe->id = id;
    oe->entry = catEntry;
    oe->entry.type = type;
    oe->entry.creator = creator;
    OSTypeToString(type, oe->entry.type_str, sizeof oe->entry.type_str);
    OSTypeToString(creator, oe->entry.creator_str, sizeof oe->entry.creator_str);
    oe->entry.flags = flags;
    return true;
}
/* The index'th mounted volume's vRefNum (0 is the first); false past the last. */
int VFS_VolumeAt(int index, VRefNum* vref) {
    int k = 0;
    for (int i = 0; i < VFS_MAX_VOLUMES; i++) {
        if (!g_vfs.volumes[i].mounted) continue;
        if (k++ == index) { if (vref) *vref = g_vfs.volumes[i].vref; return 1; }
    }
    return 0;
}
