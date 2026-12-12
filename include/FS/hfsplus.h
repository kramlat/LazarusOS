/* hfsplus.h - read-only HFS+ ("Mac OS Extended") volume driver, written from Apple's public
 * format description (TN1150); no code from any other implementation.
 *
 * Freestanding: no libc, no allocation. The caller supplies a block-read callback, so the same
 * code serves the EFI loader (reading a partition through BlockIo) and the kernel. */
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

typedef struct {
    HPFork   fork;
    uint32_t fileID;
    uint32_t nodeSize, rootNode, firstLeaf, lastLeaf, totalNodes;
    uint16_t depth;
    uint8_t  keyCompare;            /* 0xCF case folding, 0xBC binary (HFSX) */
} HPBTree;

typedef struct {
    HPReadFn read; void* ctx; uint64_t base;      /* base: byte offset of the volume on the device */
    uint32_t blockSize, totalBlocks, freeBlocks, nextCatalogID;
    uint32_t finderInfo[8];                      /* [0] = blessed System Folder CNID */
    bool     caseSensitive;                      /* HFSX */
    HPBTree  catalog, extents;
    uint8_t  node[HP_MAX_NODE];                  /* catalog node scratch */
    uint8_t  enode[HP_MAX_NODE];                 /* extents-overflow node scratch */
} HPVol;

typedef struct {
    bool     isFolder;
    uint32_t id, parent;
    char     name[HP_NAME_MAX];                  /* UTF-8 */
    uint32_t type, creator;                      /* files: Finder type/creator codes */
    uint32_t valence;                            /* folders: item count */
    uint32_t createDate, modDate;                /* seconds since 1904-01-01 */
    uint32_t finderInfo[8];                      /* folders: 16 bytes FolderInfo + 16 ExtendedFolderInfo, as words */
    HPFork   dataFork, rsrcFork;
} HPEntry;

bool     HP_Mount(HPVol* vol, HPReadFn read, void* ctx, uint64_t baseOffset);
uint32_t HP_BlessedFolderID(const HPVol* vol);   /* 0 if none */

bool HP_LookupChild(HPVol* vol, uint32_t parent, const char* utf8Name, HPEntry* out);
bool HP_LookupPath(HPVol* vol, const char* path, HPEntry* out);   /* "/System Folder/System" */
bool HP_GetByID(HPVol* vol, uint32_t id, HPEntry* out);           /* via the thread record */

/* Calls fn for each child of the folder; stop early by returning false. */
typedef bool (*HPEnumFn)(void* user, const HPEntry* e);
bool HP_Enumerate(HPVol* vol, uint32_t folderID, HPEnumFn fn, void* user);

/* Reads from the data (resource=false) or resource fork. Returns bytes read, or -1 on error. */
int64_t HP_ReadFork(HPVol* vol, const HPEntry* e, bool resource, uint64_t offset, void* buf, uint64_t len);

#endif
