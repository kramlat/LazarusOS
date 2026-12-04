/*
 * CFM.c - the Code Fragment Manager, stage 1 (see include/CodeFragments.h)
 *
 * Reads a PEF container ('Joy!' 'peff', Apple's Preferred Executable Format, here carrying x86-64
 * code and architecture 'LO64') from memory: the
 * 40-byte container header, the 28-byte section headers, and the loader section - its header,
 * imported library and symbol tables, string table and export tables. Instantiates the code,
 * data and constant sections in memory, and answers symbol queries over the exports.
 */
#include "CodeFragments.h"
#include <string.h>

#ifdef CFM_HOST
#include <stdlib.h>
#define CFM_ALLOC(n)  calloc(1, (n))
#define CFM_FREE(p)   free(p)
#else
extern Ptr NewPtrClear(Size byteCount);
extern void DisposePtr(Ptr p);
#define CFM_ALLOC(n)  ((void*)NewPtrClear((Size)(n)))
#define CFM_FREE(p)   DisposePtr((Ptr)(p))
#endif

#define MAX_CONN     32
#define MAX_SECTIONS 16
#define MAX_LIBS     16
#define MAX_REGISTRY 16

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

typedef struct { const char* name; const CFMSymbol* syms; SInt32 count; } Registered;
static Registered gRegistry[MAX_REGISTRY];
static int gRegistryCount;

typedef struct { uint8_t* base; uint32_t size; int kind; } Section;

typedef struct {
    Boolean       used;
    Boolean       builtin;
    char          name[64];
    int           regIndex;                 /* builtin: the registry entry */
    const uint8_t* loader;                   /* PEF: the loader section inside the container */
    uint32_t      loaderSize;
    Section       sections[MAX_SECTIONS];
    int           sectionCount;
    uint32_t      exportCount, exportSymOff, exportKeyOff, stringsOff;
    uint32_t      libCount, libOff;
    void*         mainAddr;
    Boolean       libResolved[MAX_LIBS];
} Connection;
static Connection gConn[MAX_CONN];

OSErr CFM_RegisterLibrary(const char* libName, const CFMSymbol* symbols, SInt32 count) {
    if (!libName || !symbols || count < 0) return cfragFragmentUsageErr;
    for (int i = 0; i < gRegistryCount; i++) if (strcmp(gRegistry[i].name, libName) == 0) return cfragDupRegistrationErr;
    if (gRegistryCount >= MAX_REGISTRY) return cfragNoIDsErr;
    gRegistry[gRegistryCount].name = libName; gRegistry[gRegistryCount].syms = symbols; gRegistry[gRegistryCount].count = count;
    gRegistryCount++;
    return 0;
}

static int FindRegistered(const char* name) {
    for (int i = 0; i < gRegistryCount; i++) if (strcmp(gRegistry[i].name, name) == 0) return i;
    return -1;
}

static Connection* Conn(CFragConnectionID id) {
    if (id <= 0 || id > MAX_CONN || !gConn[id - 1].used) return NULL;
    return &gConn[id - 1];
}

static void SetMsg(char* msg, const char* text) {
    if (!msg) return;
    size_t n = strlen(text); if (n > 254) n = 254;
    msg[0] = (char)n; memcpy(msg + 1, text, n); msg[n + 1] = 0;   /* a Pascal string, also NUL-terminated */
}

static void FreeConn(Connection* c) {
    for (int i = 0; i < c->sectionCount; i++) if (c->sections[i].base) CFM_FREE(c->sections[i].base);
    memset(c, 0, sizeof *c);
}

/* ---- PEF ----------------------------------------------------------------------------- */

#define PEF_HEADER 40
#define PEF_SECTION 28
#define LOADER_HEADER 56
#define LIB_ENTRY 24
#define EXPORT_ENTRY 10

static OSErr ParsePEF(Connection* c, const uint8_t* d, uint32_t n, char* msg) {
    if (n < PEF_HEADER || memcmp(d, "Joy!peff", 8) != 0) { SetMsg(msg, "not a PEF container"); return cfragFragmentFormatErr; }
    uint32_t arch = be32(d + 8);
    if (arch != kLO64CFragArch) { SetMsg(msg, "not an LO64 (x86-64) container"); return cfragArchitectureErr; }
    if (be32(d + 12) != 1) { SetMsg(msg, "unknown PEF version"); return cfragFragmentFormatErr; }
    unsigned sectionCount = be16(d + 32);
    if (sectionCount == 0 || sectionCount > MAX_SECTIONS || PEF_HEADER + sectionCount * PEF_SECTION > n) {
        SetMsg(msg, "bad section table"); return cfragFragmentCorruptErr;
    }
    c->sectionCount = (int)sectionCount;
    int loaderSection = -1;
    for (unsigned i = 0; i < sectionCount; i++) {
        const uint8_t* s = d + PEF_HEADER + i * PEF_SECTION;
        uint32_t totalSize = be32(s + 8), unpackedSize = be32(s + 12), packedSize = be32(s + 16), off = be32(s + 20);
        int kind = s[24];
        c->sections[i].kind = kind;
        if ((uint64_t)off + packedSize > n) { SetMsg(msg, "section beyond container"); return cfragFragmentCorruptErr; }
        if (kind == 4) { loaderSection = (int)i; c->loader = d + off; c->loaderSize = packedSize; continue; }
        if (kind == 5 || kind == 7 || kind == 8) continue;           /* debug, exception, traceback: not instantiated */
        if (kind == 2) { SetMsg(msg, "pattern-initialized data is not supported yet"); return cfragFragmentUsageErr; }
        if (kind != 0 && kind != 1 && kind != 3 && kind != 6) continue;
        if (totalSize == 0) continue;
        uint8_t* mem = CFM_ALLOC(totalSize);
        if (!mem) { SetMsg(msg, "out of memory"); return cfragNoClientMemErr; }
        uint32_t copy = unpackedSize < totalSize ? unpackedSize : totalSize;
        if (copy > packedSize) copy = packedSize;
        memcpy(mem, d + off, copy);
        c->sections[i].base = mem; c->sections[i].size = totalSize;
    }
    if (loaderSection < 0 || c->loaderSize < LOADER_HEADER) { SetMsg(msg, "no loader section"); return cfragFragmentCorruptErr; }

    /* loader header fields, by offset: 0 main section, 4 main offset, 8 init section, 12 init offset, 16 term
     * section, 20 term offset, 24 imported library count, 28 imported symbol count, 32 relocation section
     * count, 36 relocation instruction offset, 40 strings offset, 44 export hash offset, 48 hash table power,
     * 52 exported symbol count */
    const uint8_t* L = c->loader;
    uint32_t libCount = be32(L + 24), relocSections = be32(L + 32), stringsOff = be32(L + 40);
    uint32_t hashOff = be32(L + 44), hashTablePower = be32(L + 48), exportCount = be32(L + 52);
    if (relocSections != 0) { SetMsg(msg, "relocation is not supported yet"); return cfragFragmentUsageErr; }
    if (libCount > MAX_LIBS || hashTablePower > 16) { SetMsg(msg, "bad loader header"); return cfragFragmentCorruptErr; }
    uint32_t keyOff = hashOff + (1u << hashTablePower) * 4;
    uint32_t symOff = keyOff + exportCount * 4;
    if ((uint64_t)symOff + (uint64_t)exportCount * EXPORT_ENTRY > c->loaderSize ||
        (uint64_t)LOADER_HEADER + (uint64_t)libCount * LIB_ENTRY > c->loaderSize || stringsOff > c->loaderSize) {
        SetMsg(msg, "loader tables beyond the section"); return cfragFragmentCorruptErr;
    }
    c->exportCount = exportCount; c->exportKeyOff = keyOff; c->exportSymOff = symOff; c->stringsOff = stringsOff;
    c->libCount = libCount; c->libOff = LOADER_HEADER;

    /* the main symbol */
    int32_t mainSection = (int32_t)be32(L);
    if (mainSection >= 0 && mainSection < c->sectionCount && c->sections[mainSection].base)
        c->mainAddr = c->sections[mainSection].base + be32(L + 4);

    /* resolve the imports against the registered libraries: a library that is not there is unresolved */
    for (uint32_t i = 0; i < libCount; i++) {
        const uint8_t* e = L + LIB_ENTRY * i + LOADER_HEADER;
        uint32_t nameOff = be32(e);
        if (stringsOff + nameOff >= c->loaderSize) continue;
        c->libResolved[i] = FindRegistered((const char*)(L + stringsOff + nameOff)) >= 0;
    }
    return 0;
}

static const char* ExportName(const Connection* c, uint32_t i, uint32_t* len) {
    const uint8_t* L = c->loader;
    uint32_t key = be32(L + c->exportKeyOff + i * 4);
    const uint8_t* e = L + c->exportSymOff + i * EXPORT_ENTRY;
    uint32_t nameOff = be32(e) & 0x00FFFFFFu;
    *len = key >> 16;
    return (const char*)(L + c->stringsOff + nameOff);
}

static Boolean ExportAddr(const Connection* c, uint32_t i, void** addr, CFragSymbolClass* cls) {
    const uint8_t* e = c->loader + c->exportSymOff + i * EXPORT_ENTRY;
    uint32_t value = be32(e + 4);
    int16_t section = (int16_t)be16(e + 8);
    if (section < 0 || section >= c->sectionCount || !c->sections[section].base) return false;
    if (addr) *addr = c->sections[section].base + value;
    if (cls) *cls = (CFragSymbolClass)((be32(e) >> 24) & 0x0F);
    return true;
}

/* ---- the API ------------------------------------------------------------------------- */

static Connection* NewConn(CFragConnectionID* id) {
    for (int i = 0; i < MAX_CONN; i++) if (!gConn[i].used) { gConn[i].used = true; *id = i + 1; return &gConn[i]; }
    return NULL;
}

OSErr GetMemFragment(const void* memAddr, UInt32 length, const char* fragName, CFragLoadOptions options,
                     CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    (void)options;
    if (!memAddr || !connID) return cfragFragmentUsageErr;
    CFragConnectionID id = 0;
    Connection* c = NewConn(&id);
    if (!c) { SetMsg(errMessage, "too many connections"); return cfragNoIDsErr; }
    OSErr err = ParsePEF(c, (const uint8_t*)memAddr, length, errMessage);
    if (err) { FreeConn(c); return err; }
    if (fragName) { strncpy(c->name, fragName, sizeof c->name - 1); }
    *connID = id;
    if (mainAddr) *mainAddr = c->mainAddr;
    return 0;
}

OSErr GetSharedLibrary(const char* libName, CFragArchitecture archType, CFragLoadOptions options,
                       CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    (void)archType; (void)options;
    if (!libName || !connID) return cfragFragmentUsageErr;
    int r = FindRegistered(libName);
    if (r < 0) { SetMsg(errMessage, "library not found"); return cfragNoLibraryErr; }
    for (int i = 0; i < MAX_CONN; i++)                                   /* already connected: share it */
        if (gConn[i].used && gConn[i].builtin && gConn[i].regIndex == r) { *connID = i + 1; if (mainAddr) *mainAddr = NULL; return 0; }
    CFragConnectionID id = 0;
    Connection* c = NewConn(&id);
    if (!c) return cfragNoIDsErr;
    c->builtin = true; c->regIndex = r;
    strncpy(c->name, libName, sizeof c->name - 1);
    *connID = id;
    if (mainAddr) *mainAddr = NULL;
    return 0;
}

OSErr CloseConnection(CFragConnectionID* connID) {
    if (!connID) return cfragConnectionIDErr;
    Connection* c = Conn(*connID);
    if (!c) return cfragConnectionIDErr;
    FreeConn(c);
    *connID = kNoConnectionID;
    return 0;
}

OSErr CountSymbols(CFragConnectionID connID, SInt32* symCount) {
    Connection* c = Conn(connID);
    if (!c || !symCount) return cfragConnectionIDErr;
    *symCount = c->builtin ? gRegistry[c->regIndex].count : (SInt32)c->exportCount;
    return 0;
}

OSErr GetIndSymbol(CFragConnectionID connID, SInt32 index, char* symName, void** symAddr, CFragSymbolClass* symClass) {
    Connection* c = Conn(connID);
    if (!c) return cfragConnectionIDErr;
    if (c->builtin) {
        const Registered* r = &gRegistry[c->regIndex];
        if (index < 0 || index >= r->count) return cfragNoSymbolErr;
        if (symName) { size_t n = strlen(r->syms[index].name); if (n > 254) n = 254; symName[0] = (char)n; memcpy(symName + 1, r->syms[index].name, n); symName[n + 1] = 0; }
        if (symAddr) *symAddr = r->syms[index].addr;
        if (symClass) *symClass = r->syms[index].symClass;
        return 0;
    }
    if (index < 0 || (uint32_t)index >= c->exportCount) return cfragNoSymbolErr;
    uint32_t len; const char* nm = ExportName(c, (uint32_t)index, &len);
    if (symName) { if (len > 254) len = 254; symName[0] = (char)len; memcpy(symName + 1, nm, len); symName[len + 1] = 0; }
    return ExportAddr(c, (uint32_t)index, symAddr, symClass) ? 0 : cfragNoSectionErr;
}

OSErr FindSymbol(CFragConnectionID connID, const char* symName, void** symAddr, CFragSymbolClass* symClass) {
    Connection* c = Conn(connID);
    if (!c || !symName) return cfragConnectionIDErr;
    size_t want = strlen(symName);
    if (c->builtin) {
        const Registered* r = &gRegistry[c->regIndex];
        for (SInt32 i = 0; i < r->count; i++)
            if (strcmp(r->syms[i].name, symName) == 0) { if (symAddr) *symAddr = r->syms[i].addr; if (symClass) *symClass = r->syms[i].symClass; return 0; }
        return cfragNoSymbolErr;
    }
    for (uint32_t i = 0; i < c->exportCount; i++) {
        uint32_t len; const char* nm = ExportName(c, i, &len);
        if (len == want && memcmp(nm, symName, len) == 0) return ExportAddr(c, i, symAddr, symClass) ? 0 : cfragNoSectionErr;
    }
    return cfragNoSymbolErr;
}

SInt32 CFM_ImportedLibraryCount(CFragConnectionID connID) { Connection* c = Conn(connID); return c && !c->builtin ? (SInt32)c->libCount : 0; }

OSErr CFM_GetImportedLibrary(CFragConnectionID connID, SInt32 index, char* name, SInt32* symbolCount, Boolean* resolved) {
    Connection* c = Conn(connID);
    if (!c || c->builtin || index < 0 || (uint32_t)index >= c->libCount) return cfragConnectionIDErr;
    const uint8_t* e = c->loader + c->libOff + LIB_ENTRY * (uint32_t)index;
    uint32_t nameOff = be32(e);
    if (name) { strncpy(name, (const char*)(c->loader + c->stringsOff + nameOff), 63); name[63] = 0; }
    if (symbolCount) *symbolCount = (SInt32)be32(e + 12);
    if (resolved) *resolved = c->libResolved[index];
    return 0;
}

/* ---- the 'cfrg' resource -------------------------------------------------------------- */

#define CFRG_HEADER 30      /* seven reserved/version longs (28 bytes) and the member count (u16) */
#define CFRG_MEMBER 42      /* the fixed part of a member; the Pascal name follows, the whole padded to 4 */

static const uint8_t* CfrgMember(const uint8_t* d, uint32_t size, int32_t index, uint32_t* memberSize) {
    if (!d || size < CFRG_HEADER || be32(d + 8) != 1) return NULL;        /* version 1 */
    uint32_t count = be16(d + 28), off = CFRG_HEADER;
    if (index < 0 || (uint32_t)index >= count) return NULL;
    for (int32_t i = 0;; i++) {
        if (off + CFRG_MEMBER > size) return NULL;
        uint32_t msize = be16(d + off + 40);
        if (msize < CFRG_MEMBER + 1 || off + msize > size) return NULL;
        if (i == index) { *memberSize = msize; return d + off; }
        off += msize;
    }
}

SInt32 CFM_CountCfrgMembers(const void* cfrg, UInt32 size) {
    const uint8_t* d = (const uint8_t*)cfrg;
    if (!d || size < CFRG_HEADER || be32(d + 8) != 1) return -1;
    uint32_t count = be16(d + 28);
    if (count == 0) return 0;
    uint32_t msize; return CfrgMember(d, size, (int32_t)count - 1, &msize) ? (SInt32)count : -1;   /* all members must fit */
}

OSErr CFM_GetCfrgMember(const void* cfrg, UInt32 size, SInt32 index, CFragMember* out) {
    uint32_t msize;
    const uint8_t* m = CfrgMember((const uint8_t*)cfrg, size, index, &msize);
    if (!m || !out) return cfragFragmentCorruptErr;
    out->arch = be32(m); out->updateLevel = m[7]; out->currentVersion = be32(m + 8); out->oldDefVersion = be32(m + 12);
    out->usage = m[22]; out->where = m[23]; out->offset = be32(m + 24); out->length = be32(m + 28);
    uint32_t n = m[CFRG_MEMBER];
    if (CFRG_MEMBER + 1 + n > msize) return cfragFragmentCorruptErr;
    if (n > 63) n = 63;
    memcpy(out->name, m + CFRG_MEMBER + 1, n); out->name[n] = 0;
    return 0;
}

OSErr CFM_FindCfrgMember(const void* cfrg, UInt32 size, CFragArchitecture arch, CFragMember* out) {
    SInt32 n = CFM_CountCfrgMembers(cfrg, size);
    if (n < 0) return cfragFragmentCorruptErr;
    for (SInt32 i = 0; i < n; i++) {
        CFragMember m;
        if (CFM_GetCfrgMember(cfrg, size, i, &m) == 0 && m.arch == arch) { if (out) *out = m; return 0; }
    }
    return cfragArchitectureErr;
}
