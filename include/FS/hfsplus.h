/* hfsplus.h - HFS+ ("Mac OS Extended") volume driver, written from Apple's public format description
 * (TN1150); no code from any other implementation.
 *
 * Freestanding: no libc, no allocation. The caller supplies block read (and, for a writable mount, write)
 * callbacks, so the same code serves the EFI loader (reading a partition through BlockIo) and the kernel.
 *
 * Writing: create/delete/rename/move files and folders, write and resize forks, set Finder info. Changes go
 * straight to the device (nodes and file data are written through); the volume header, with the counts and
 * the clean-unmount flag, is written by HP_Flush. There is no journal: the volume is marked unmounted-clean
 * only between a flush and the next change. Limits: a B-tree file can grow until its header node's map
 * record is full (about 30000 nodes of 4 KiB), and a fork can have up to HP_MAX_EXTENTS extents. */
#ifndef HFSPLUS_H
#define HFSPLUS_H
#include <stdint.h>
#include <stdbool.h>

#define HP_MAX_NODE      16384      /* largest B-tree node size accepted */
#define HP_NAME_MAX      256        /* UTF-8 bytes in a returned name (incl. NUL) */
#define HP_ROOT_PARENT   1          /* the parent of the root folder */
#define HP_ROOT_FOLDER   2          /* CNID of the root folder */

typedef struct { uint32_t start, count; } HPExtent;                 /* in allocation blocks */
typedef struct { uint64_t logicalSize; uint32_t totalBlocks; HPExtent ext[8]; } HPFork;

/* Reads len bytes at byteOffset from the start of the device/partition. Returns 0 on success. */
typedef int (*HPReadFn)(void* ctx, uint64_t byteOffset, void* buf, uint32_t len);
/* Writes len bytes at byteOffset. Returns 0 on success. */
typedef int (*HPWriteFn)(void* ctx, uint64_t byteOffset, const void* buf, uint32_t len);

typedef struct {
    HPFork   fork;
    uint32_t fileID;
    uint32_t nodeSize, rootNode, firstLeaf, lastLeaf, totalNodes, leafRecords, freeNodes;
    uint16_t depth;
    uint8_t  keyCompare;            /* 0xCF case folding, 0xBC binary (HFSX) */
} HPBTree;

typedef struct {
    HPReadFn read; HPWriteFn write; void* ctx; uint64_t base;      /* base: byte offset of the volume on the device; write is NULL for a read-only mount */
    uint32_t blockSize, totalBlocks, freeBlocks, nextCatalogID, nextAllocation, fileCount, folderCount, attributes;
    uint32_t now;                                /* seconds since 1904-01-01: stamped on what a change touches (the caller sets it) */
    bool     mutating;                           /* the volume header says "not cleanly unmounted" until HP_Flush */
    HPFork   alloc;                              /* the allocation file (the bitmap) */
    uint8_t  vh[512];                            /* the volume header as read; HP_Flush patches and rewrites it */
    uint32_t finderInfo[8];                      /* [0] = blessed System Folder CNID */
    bool     caseSensitive;                      /* HFSX */
    HPBTree  catalog, extents;
    uint8_t  node[HP_MAX_NODE];                  /* catalog node scratch */
    uint8_t  enode[HP_MAX_NODE];                 /* extents-overflow node scratch */
    uint8_t  wa[HP_MAX_NODE], wb[HP_MAX_NODE], wc[HP_MAX_NODE];   /* B-tree editing scratch */
    uint8_t  ik[540], kk[540];                   /* an index record and a key kept across a node split */
} HPVol;

#define HP_MAX_EXTENTS 256                       /* extents one fork may be split into */
#define HP_OK            0
#define HP_E_IO         -1
#define HP_E_EXISTS     -2
#define HP_E_NOTFOUND   -3
#define HP_E_NOSPACE    -4
#define HP_E_NOTEMPTY   -5
#define HP_E_INVAL      -6
#define HP_E_READONLY   -7

typedef struct {
    bool     isFolder;
    uint32_t id, parent;
    char     name[HP_NAME_MAX];                  /* UTF-8 */
    uint32_t type, creator;                      /* files: Finder type/creator codes */
    uint32_t valence;                            /* folders: item count */
    uint32_t createDate, modDate;                /* seconds since 1904-01-01 */
    uint32_t ownerID, groupID, mode;             /* BSD permissions (mode: file type bits and rwxrwxrwx; owner/group 0 = unknown) */
    uint32_t finderInfo[8];                      /* folders: 16 bytes FolderInfo + 16 ExtendedFolderInfo, as words */
    HPFork   dataFork, rsrcFork;
} HPEntry;

bool     HP_Mount(HPVol* vol, HPReadFn read, void* ctx, uint64_t baseOffset);
bool     HP_MountRW(HPVol* vol, HPReadFn read, HPWriteFn write, void* ctx, uint64_t baseOffset);   /* HP_Mount, with the write calls enabled */
uint32_t HP_BlessedFolderID(const HPVol* vol);   /* 0 if none */

bool HP_LookupChild(HPVol* vol, uint32_t parent, const char* utf8Name, HPEntry* out);
bool HP_LookupPath(HPVol* vol, const char* path, HPEntry* out);   /* "/System Folder/System" */
bool HP_GetByID(HPVol* vol, uint32_t id, HPEntry* out);           /* via the thread record */

/* Calls fn for each child of the folder; stop early by returning false. */
typedef bool (*HPEnumFn)(void* user, const HPEntry* e);
bool HP_Enumerate(HPVol* vol, uint32_t folderID, HPEnumFn fn, void* user);

/* Reads from the data (resource=false) or resource fork. Returns bytes read, or -1 on error. */
int64_t HP_ReadFork(HPVol* vol, const HPEntry* e, bool resource, uint64_t offset, void* buf, uint64_t len);

/* ---- writing (a volume mounted with HP_MountRW) ---- */
int HP_CreateFolder(HPVol* vol, uint32_t parent, const char* utf8Name, uint32_t* newID);
int HP_CreateFile(HPVol* vol, uint32_t parent, const char* utf8Name, uint32_t type, uint32_t creator, uint32_t* newID);
int HP_Delete(HPVol* vol, uint32_t id);                       /* a file (both forks are freed) or an empty folder */
int HP_Move(HPVol* vol, uint32_t id, uint32_t newParent, const char* utf8Name);   /* rename and/or move; the root folder can only be renamed (parent HP_ROOT_PARENT) */
int HP_WriteFork(HPVol* vol, uint32_t id, bool resource, uint64_t offset, const void* buf, uint64_t len);   /* grows the fork as needed */
int HP_SetForkSize(HPVol* vol, uint32_t id, bool resource, uint64_t size);                                   /* shorten (blocks freed) or lengthen (zeros) */
int HP_SetFinderInfo(HPVol* vol, uint32_t id, const uint32_t words[8]);                                      /* the 32 bytes of Finder info, as HPEntry.finderInfo */
int HP_SetDates(HPVol* vol, uint32_t id, uint32_t createDate, uint32_t modDate);
int HP_SetVolumeFinderWord(HPVol* vol, int index, uint32_t value);                                           /* one word of the volume header's Finder info (the caller flushes) */
int HP_Flush(HPVol* vol);                                     /* writes the volume header and its backup, marking the volume cleanly unmounted */

#endif
