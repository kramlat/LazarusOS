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
/* the host test runs the loaded code, so fragment memory is executable (tests/cfm/host_alloc.c) */
#define CFM_ALLOC(n)  cfm_host_alloc(n)
#define CFM_FREE(p)   cfm_host_free(p)
#else
#include "MemoryMgr/MemoryManager.h"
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

typedef struct { uint8_t* base; uint64_t addr; uint32_t size; uint32_t defaultAddr; int kind; } Section;   /* base: where the loader writes; addr: the address the fragment sees (they differ when loading into another address space) */

typedef struct {
    Boolean       used;
    Boolean       builtin;
    char          name[64];
    int           regIndex;                 /* builtin: the registry entry */
    uint8_t*      loader;                    /* PEF: a private copy of the loader section (the caller may free its buffer) */
    uint32_t      loaderSize;
    Section       sections[MAX_SECTIONS];
    int           sectionCount;
    uint32_t      exportCount, exportSymOff, exportKeyOff, stringsOff;
    uint32_t      libCount, libOff;
    void*         mainAddr;
    Boolean       libResolved[MAX_LIBS];
    uint32_t      impSymOff, impSymCount, relocHdrOff, relocSectionCount, relocInstrOff;
    void*         initAddr;                  /* the init and term routines: plain function pointers (LO64) */
    void*         termAddr;
    Boolean       initialized;
    uint8_t*      region;                    /* the one block a fragment with link-time section addresses is placed in */
    uint64_t      regionAddr;
    Boolean       hasTarget;                 /* loaded into another address space through a CFMLoadTarget */
    CFMLoadTarget target;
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
    if (c->region) { if (!c->hasTarget) CFM_FREE(c->region); }
    else for (int i = 0; i < c->sectionCount; i++) if (c->sections[i].base && !c->hasTarget) CFM_FREE(c->sections[i].base);
    if (c->loader) CFM_FREE(c->loader);
    memset(c, 0, sizeof *c);
}

/* ---- PEF ----------------------------------------------------------------------------- */

#define PEF_HEADER 40
#define PEF_SECTION 28
#define LOADER_HEADER 56
#define LIB_ENTRY 24
#define EXPORT_ENTRY 10


/* ---- packed (pattern-initialized) data ------------------------------------------------ */

static int PkCount(const uint8_t** p, const uint8_t* end, uint32_t* out) {   /* the variable-length count: 7 bits a byte, high bit = more */
    uint32_t v = 0;
    for (int i = 0; i < 5; i++) {
        if (*p >= end) return 0;
        uint8_t b = *(*p)++;
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80)) { *out = v; return 1; }
    }
    return 0;
}

/* Unpack into out[outSize] (already zeroed). Returns 1 on success. The first count is the 5 bits of the opcode
 * byte, or, when those are zero, a variable-length count that follows. */
static int Unpack(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outSize) {
    const uint8_t* p = in; const uint8_t* end = in + inSize; uint32_t o = 0;
    while (p < end) {
        uint8_t b = *p++;
        unsigned op = b >> 5; uint32_t c1 = b & 0x1F;
        if (c1 == 0 && !PkCount(&p, end, &c1)) return 0;
        uint32_t c2 = 0, c3 = 0;
        if (op == 2 || op == 3 || op == 4) { if (!PkCount(&p, end, &c2)) return 0; }
        if (op == 3 || op == 4) { if (!PkCount(&p, end, &c3)) return 0; }
        switch (op) {
            case 0: if (o + c1 > outSize) return 0; o += c1; break;                              /* zero fill */
            case 1: if (o + c1 > outSize || p + c1 > end) return 0; memcpy(out + o, p, c1); p += c1; o += c1; break;   /* block copy */
            case 2: {                                                                            /* c1 bytes repeated c2+1 times */
                if (p + c1 > end || (uint64_t)o + (uint64_t)c1 * (c2 + 1) > outSize) return 0;
                for (uint32_t i = 0; i <= c2; i++) { memcpy(out + o, p, c1); o += c1; }
                p += c1; break;
            }
            case 3: case 4: {   /* common (c1 bytes, data or zeros), then c3 times {custom (c2 bytes), common} */
                const uint8_t* common = NULL;
                if (op == 3) { if (p + c1 > end) return 0; common = p; p += c1; }
                if ((uint64_t)o + c1 + (uint64_t)c3 * ((uint64_t)c2 + c1) > outSize) return 0;
                if (common) memcpy(out + o, common, c1);
                o += c1;
                for (uint32_t i = 0; i < c3; i++) {
                    if (p + c2 > end) return 0;
                    memcpy(out + o, p, c2); p += c2; o += c2;
                    if (common) memcpy(out + o, common, c1);
                    o += c1;
                }
                break;
            }
            default: return 0;
        }
    }
    return 1;
}

/* ---- relocation ------------------------------------------------------------------------
 * The PEF relocation instructions, with one change for LO64: a relocation "word" is 8 bytes (a
 * pointer), where the 32-bit format's is 4. Every instruction keeps its encoding and meaning; counts
 * of words, and the item sizes of the vector forms (TVector12 = 3 words, TVector8 and VTable8 = 2),
 * are in 8-byte words, and offsets (IncrPosition, SetPosition) stay in bytes. */
#define W 8u

static char gUnresolved[96];       /* the last import that could not be found, for the error message */
static OSErr ImportAddr(Connection* c, uint32_t index, uint64_t* out) {
    if (index >= c->impSymCount) return cfragFragmentCorruptErr;
    const uint8_t* L = c->loader;
    uint32_t sym = be32(L + c->impSymOff + index * 4);
    uint8_t flags = (uint8_t)(sym >> 24); uint32_t nameOff = sym & 0x00FFFFFFu;
    int weak = (flags & 0x80) != 0;
    if (c->stringsOff + nameOff >= c->loaderSize) return cfragFragmentCorruptErr;
    const char* name = (const char*)(L + c->stringsOff + nameOff);
    /* the owning library: the one whose symbol range holds this index */
    for (uint32_t i = 0; i < c->libCount; i++) {
        const uint8_t* e = L + c->libOff + LIB_ENTRY * i;
        uint32_t count = be32(e + 12), first = be32(e + 16);
        if (index < first || index >= first + count) continue;
        const char* lib = (const char*)(L + c->stringsOff + be32(e));
        void* addr = NULL; int found = 0;
        int r = FindRegistered(lib);
        if (c->hasTarget && c->target.syms && strcmp(lib, "InterfaceLib") == 0) {   /* a user fragment: its own system-call stubs */
            const CFMSymbol* ts = (const CFMSymbol*)c->target.syms;
            for (SInt32 k = 0; k < c->target.symCount; k++) if (strcmp(ts[k].name, name) == 0) { addr = ts[k].addr; found = 1; break; }
        } else if (c->hasTarget && r < 0) {                              /* a user fragment's other library: its instance in this address space, loaded on first use */
            int k;
            for (k = 0; k < MAX_CONN; k++) if (gConn[k].used && gConn[k].hasTarget && &gConn[k] != c && gConn[k].target.ctx == c->target.ctx && strcmp(gConn[k].name, lib) == 0) break;
            if (k == MAX_CONN && c->target.loadLibrary) {
                CFragConnectionID lid = 0;
                if (c->target.loadLibrary(&c->target, lib, &lid) == 0) k = (int)lid - 1;
            }
            if (k >= 0 && k < MAX_CONN && FindSymbol(k + 1, name, &addr, NULL) == 0) found = 1;
            if (!found && strcmp(lib, "CarbonLib") == 0 && c->target.syms) {         /* CarbonLib carries the classic calls too (NewWindow, TickCount...): what it does not define itself is the system's */
                const CFMSymbol* ts = (const CFMSymbol*)c->target.syms;
                for (SInt32 j = 0; j < c->target.symCount; j++) if (strcmp(ts[j].name, name) == 0) { addr = ts[j].addr; found = 1; break; }
            }
        } else if (r >= 0) {
            for (SInt32 k = 0; k < gRegistry[r].count; k++) if (strcmp(gRegistry[r].syms[k].name, name) == 0) { addr = gRegistry[r].syms[k].addr; found = 1; break; }
        } else {                                                        /* another loaded fragment of that name */
            for (int k = 0; k < MAX_CONN && !found; k++)
                if (gConn[k].used && !gConn[k].builtin && &gConn[k] != c && strcmp(gConn[k].name, lib) == 0 && FindSymbol(k + 1, name, &addr, NULL) == 0) found = 1;
        }
        if (found) { *out = (uint64_t)(uintptr_t)addr; return 0; }
        if (weak) { *out = 0; return 0; }
        { size_t n = strlen(lib); if (n > 40) n = 40; memcpy(gUnresolved, lib, n); gUnresolved[n] = ':'; strncpy(gUnresolved + n + 1, name, sizeof gUnresolved - n - 2); gUnresolved[sizeof gUnresolved - 1] = 0; }
        return cfragUnresolvedErr;
    }
    return cfragFragmentCorruptErr;
}

typedef struct {
    Connection* c; uint8_t* base; uint32_t size;       /* the section being relocated */
    uint32_t addr;                                      /* relocAddress, as an offset into it */
    uint32_t importIndex; uint64_t sectC, sectD;
    const uint8_t* ins; uint32_t count;                 /* the instruction chunks (16-bit), as bytes */
    OSErr err;
} Rel;

static uint16_t Chunk(const Rel* r, uint32_t i) { return be16(r->ins + 2 * i); }

static void AddWord(Rel* r, uint64_t delta) {
    if (r->err) return;
    if ((uint64_t)r->addr + W > r->size) { r->err = cfragFragmentCorruptErr; return; }
    uint64_t v; memcpy(&v, r->base + r->addr, W); v += delta; memcpy(r->base + r->addr, &v, W);
    r->addr += W;
}
static void SkipWords(Rel* r, uint64_t n) { r->addr = (uint32_t)(r->addr + n * W); if (r->addr > r->size) r->err = cfragFragmentCorruptErr; }
static void ByImport(Rel* r, uint32_t index) {
    uint64_t a;
    if ((r->err = ImportAddr(r->c, index, &a))) return;
    AddWord(r, a); r->importIndex = index + 1;
}
static uint64_t SectionBase(Rel* r, uint32_t index) {
    if (index >= (uint32_t)r->c->sectionCount || !r->c->sections[index].base) { r->err = cfragNoSectionErr; return 0; }
    return r->c->sections[index].addr - r->c->sections[index].defaultAddr;   /* what a section-relative word is added to */
}

static void RunRel(Rel* r, uint32_t from, uint32_t to, int nested);

static void RunRel(Rel* r, uint32_t i, uint32_t to, int nested) {
    while (i < to && !r->err) {
        uint16_t w = Chunk(r, i);
        uint16_t w2 = (i + 1 < r->count) ? Chunk(r, i + 1) : 0;
        if ((w >> 14) == 0) {                                                    /* 00: RelocBySectDWithSkip */
            SkipWords(r, (w >> 6) & 0xFF);
            for (unsigned k = 0; k < (w & 0x3Fu); k++) AddWord(r, r->sectD);
            i++; continue;
        }
        unsigned op7 = w >> 9;
        if ((w >> 13) == 2) {                                                    /* 010: the run group */
            unsigned sub = (w >> 9) & 0xF; uint32_t run = (w & 0x1FFu) + 1;
            for (uint32_t k = 0; k < run && !r->err; k++) {
                switch (sub) {
                    case 0: AddWord(r, r->sectC); break;
                    case 1: AddWord(r, r->sectD); break;
                    case 2: { uint32_t at = r->addr; AddWord(r, r->sectC); AddWord(r, r->sectD); r->addr = at + 3 * W; if (r->addr > r->size) r->err = cfragFragmentCorruptErr; break; }
                    case 3: AddWord(r, r->sectC); AddWord(r, r->sectD); break;
                    case 4: AddWord(r, r->sectD); SkipWords(r, 1); break;
                    case 5: { uint64_t a; if ((r->err = ImportAddr(r->c, r->importIndex, &a))) break; AddWord(r, a); r->importIndex++; break; }
                    default: r->err = cfragFragmentCorruptErr; break;
                }
            }
            i++; continue;
        }
        if ((w >> 13) == 3) {                                                    /* 011: the small-index group */
            unsigned sub = (w >> 9) & 0xF; uint32_t idx = w & 0x1FFu;
            switch (sub) {
                case 0: ByImport(r, idx); break;
                case 1: r->sectC = SectionBase(r, idx); break;
                case 2: r->sectD = SectionBase(r, idx); break;
                case 3: AddWord(r, SectionBase(r, idx)); break;
                default: r->err = cfragFragmentCorruptErr; break;
            }
            i++; continue;
        }
        if ((w >> 12) == 8) { r->addr += (uint32_t)(w & 0xFFFu) + 1; if (r->addr > r->size) r->err = cfragFragmentCorruptErr; i++; continue; }   /* 1000: IncrPosition */
        if ((w >> 12) == 9) {                                                    /* 1001: SmRepeat (blocks back, repeats more) */
            uint32_t blocks = ((w >> 8) & 0xF) + 1, times = (w & 0xFFu) + 1;
            if (nested || blocks > i) { r->err = cfragFragmentCorruptErr; break; }
            for (uint32_t k = 0; k < times && !r->err; k++) RunRel(r, i - blocks, i, 1);
            i++; continue;
        }
        if ((w >> 10) == 0x28) { r->addr = ((uint32_t)(w & 0x3FFu) << 16) | w2; if (r->addr > r->size) r->err = cfragFragmentCorruptErr; i += 2; continue; }   /* 101000: SetPosition */
        if ((w >> 10) == 0x29) { ByImport(r, ((uint32_t)(w & 0x3FFu) << 16) | w2); i += 2; continue; }                                                   /* 101001: LgByImport */
        if ((w >> 10) == 0x2C) {                                                 /* 101100: LgRepeat */
            uint32_t blocks = ((w >> 6) & 0xF) + 1, times = ((uint32_t)(w & 0x3Fu) << 16) | w2;
            if (nested || blocks > i) { r->err = cfragFragmentCorruptErr; break; }
            for (uint32_t k = 0; k < times && !r->err; k++) RunRel(r, i - blocks, i, 1);
            i += 2; continue;
        }
        if ((w >> 10) == 0x2D) {                                                 /* 101101: LgSetOrBySection */
            unsigned sub = (w >> 6) & 0xF; uint32_t idx = ((uint32_t)(w & 0x3Fu) << 16) | w2;
            switch (sub) {
                case 0: AddWord(r, SectionBase(r, idx)); break;
                case 1: r->sectC = SectionBase(r, idx); break;
                case 2: r->sectD = SectionBase(r, idx); break;
                default: r->err = cfragFragmentCorruptErr; break;
            }
            i += 2; continue;
        }
        (void)op7;
        r->err = cfragFragmentCorruptErr;                                         /* undefined or third-party opcode */
    }
}

static OSErr Relocate(Connection* c) {
    const uint8_t* L = c->loader;
    for (uint32_t h = 0; h < c->relocSectionCount; h++) {
        const uint8_t* hd = L + c->relocHdrOff + h * 12;
        if ((uint64_t)c->relocHdrOff + (h + 1) * 12 > c->loaderSize) return cfragFragmentCorruptErr;
        uint32_t sec = be16(hd), chunks = be32(hd + 4), first = be32(hd + 8);
        if (sec >= (uint32_t)c->sectionCount || !c->sections[sec].base) return cfragNoSectionErr;
        if ((uint64_t)c->relocInstrOff + first + (uint64_t)chunks * 2 > c->loaderSize) return cfragFragmentCorruptErr;
        Rel r; memset(&r, 0, sizeof r);
        r.c = c; r.base = c->sections[sec].base; r.size = c->sections[sec].size;
        r.ins = L + c->relocInstrOff + first; r.count = chunks;
        r.sectC = (c->sectionCount > 0 && c->sections[0].base) ? c->sections[0].addr - c->sections[0].defaultAddr : 0;
        r.sectD = (c->sectionCount > 1 && c->sections[1].base) ? c->sections[1].addr - c->sections[1].defaultAddr : 0;
        RunRel(&r, 0, chunks, 0);
        if (r.err) return r.err;
    }
    return 0;
}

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

    /* Sections with link-time addresses (defaultAddress) that do not overlap are placed as one contiguous block, each at
     * block + defaultAddress, so code that reaches its data relative to the instruction pointer keeps working and each
     * section can have its own page protection. Containers whose sections all say 0 get a block each, as before. */
    uint64_t spanEnd = 0; int contiguous = 0;
    {
        int nonzero = 0, overlap = 0;
        for (unsigned i = 0; i < sectionCount; i++) {
            const uint8_t* s = d + PEF_HEADER + i * PEF_SECTION; int k = s[24];
            if (k != 0 && k != 1 && k != 2 && k != 3 && k != 6) continue;
            uint32_t def = be32(s + 4), tot = be32(s + 8); if (!tot) continue;
            if (def) nonzero = 1;
            for (unsigned j = 0; j < i; j++) {
                const uint8_t* t = d + PEF_HEADER + j * PEF_SECTION; int kj = t[24];
                if (kj != 0 && kj != 1 && kj != 2 && kj != 3 && kj != 6) continue;
                uint32_t dj = be32(t + 4), tj = be32(t + 8); if (!tj) continue;
                if (def < dj + tj && dj < def + tot) overlap = 1;
            }
            if ((uint64_t)def + tot > spanEnd) spanEnd = (uint64_t)def + tot;
        }
        contiguous = nonzero && !overlap && spanEnd > 0 && spanEnd < 0x40000000u;
    }
    if (contiguous) {
        uint64_t loadAddr = 0;
        spanEnd = (spanEnd + 4095) & ~4095ull;
        uint8_t* block = c->hasTarget ? (uint8_t*)c->target.alloc(c->target.ctx, (size_t)spanEnd, &loadAddr) : (uint8_t*)CFM_ALLOC(spanEnd);
        if (block && !c->hasTarget) loadAddr = (uint64_t)(uintptr_t)block;
        if (!block) { SetMsg(msg, "out of memory"); return cfragNoClientMemErr; }
        c->region = block; c->regionAddr = loadAddr;
    }
    for (unsigned i = 0; i < sectionCount; i++) {
        const uint8_t* s = d + PEF_HEADER + i * PEF_SECTION; const uint8_t* s_ = s;
        uint32_t totalSize = be32(s + 8), unpackedSize = be32(s + 12), packedSize = be32(s + 16), off = be32(s + 20);
        int kind = s[24];
        c->sections[i].kind = kind;
        if ((uint64_t)off + packedSize > n) { SetMsg(msg, "section beyond container"); return cfragFragmentCorruptErr; }
        if (kind == 4) {
            loaderSection = (int)i; c->loaderSize = packedSize;
            c->loader = CFM_ALLOC(packedSize ? packedSize : 1);
            if (!c->loader) { SetMsg(msg, "out of memory"); return cfragNoClientMemErr; }
            memcpy(c->loader, d + off, packedSize);
            continue;
        }
        if (kind == 5 || kind == 7 || kind == 8) continue;           /* debug, exception, traceback: not instantiated */
        if (kind != 0 && kind != 1 && kind != 2 && kind != 3 && kind != 6) continue;
        if (totalSize == 0) continue;
        uint64_t loadAddr = 0; uint32_t defAddr = be32(s_ + 4);
        uint8_t* mem;
        if (contiguous) { mem = c->region + defAddr; loadAddr = c->regionAddr + defAddr; }
        else {
            mem = c->hasTarget ? (uint8_t*)c->target.alloc(c->target.ctx, totalSize, &loadAddr) : (uint8_t*)CFM_ALLOC(totalSize);
            if (mem && !c->hasTarget) loadAddr = (uint64_t)(uintptr_t)mem;
        }
        if (!mem) { SetMsg(msg, "out of memory"); return cfragNoClientMemErr; }
        if (kind == 2) {                                              /* packed data: unpack into the zeroed section */
            if (!Unpack(d + off, packedSize, mem, totalSize)) { if (!c->hasTarget && !contiguous) CFM_FREE(mem); SetMsg(msg, "bad packed data"); return cfragFragmentCorruptErr; }
        } else {
            uint32_t copy = unpackedSize < totalSize ? unpackedSize : totalSize;
            if (copy > packedSize) copy = packedSize;
            memcpy(mem, d + off, copy);
        }
        c->sections[i].base = mem; c->sections[i].addr = loadAddr; c->sections[i].size = totalSize; c->sections[i].defaultAddr = contiguous ? defAddr : 0;
    }
    if (loaderSection < 0 || c->loaderSize < LOADER_HEADER) { SetMsg(msg, "no loader section"); return cfragFragmentCorruptErr; }

    /* loader header fields, by offset: 0 main section, 4 main offset, 8 init section, 12 init offset, 16 term
     * section, 20 term offset, 24 imported library count, 28 imported symbol count, 32 relocation section
     * count, 36 relocation instruction offset, 40 strings offset, 44 export hash offset, 48 hash table power,
     * 52 exported symbol count */
    const uint8_t* L = c->loader;
    uint32_t libCount = be32(L + 24), relocSections = be32(L + 32), stringsOff = be32(L + 40);
    uint32_t hashOff = be32(L + 44), hashTablePower = be32(L + 48), exportCount = be32(L + 52);
    if (libCount > MAX_LIBS || hashTablePower > 16) { SetMsg(msg, "bad loader header"); return cfragFragmentCorruptErr; }
    uint32_t keyOff = hashOff + (1u << hashTablePower) * 4;
    uint32_t symOff = keyOff + exportCount * 4;
    if ((uint64_t)symOff + (uint64_t)exportCount * EXPORT_ENTRY > c->loaderSize ||
        (uint64_t)LOADER_HEADER + (uint64_t)libCount * LIB_ENTRY > c->loaderSize || stringsOff > c->loaderSize) {
        SetMsg(msg, "loader tables beyond the section"); return cfragFragmentCorruptErr;
    }
    c->exportCount = exportCount; c->exportKeyOff = keyOff; c->exportSymOff = symOff; c->stringsOff = stringsOff;
    c->libCount = libCount; c->libOff = LOADER_HEADER;
    uint32_t impCount = be32(L + 28);
    c->impSymOff = LOADER_HEADER + libCount * LIB_ENTRY; c->impSymCount = impCount;
    c->relocHdrOff = c->impSymOff + impCount * 4; c->relocSectionCount = relocSections; c->relocInstrOff = be32(L + 36);
    if ((uint64_t)c->relocHdrOff + (uint64_t)relocSections * 12 > c->loaderSize) { SetMsg(msg, "loader tables beyond the section"); return cfragFragmentCorruptErr; }

    /* the main symbol */
    int32_t mainSection = (int32_t)be32(L);
    if (mainSection >= 0 && mainSection < c->sectionCount && c->sections[mainSection].base)
        c->mainAddr = (void*)(uintptr_t)(c->sections[mainSection].addr + be32(L + 4));

    int32_t initSection = (int32_t)be32(L + 8), termSection = (int32_t)be32(L + 16);
    if (initSection >= 0 && initSection < c->sectionCount && c->sections[initSection].base) c->initAddr = (void*)(uintptr_t)(c->sections[initSection].addr + be32(L + 12));
    if (termSection >= 0 && termSection < c->sectionCount && c->sections[termSection].base) c->termAddr = (void*)(uintptr_t)(c->sections[termSection].addr + be32(L + 20));

    /* resolve the imports against the registered libraries: a library that is not there is unresolved */
    for (uint32_t i = 0; i < libCount; i++) {
        const uint8_t* e = L + LIB_ENTRY * i + LOADER_HEADER;
        uint32_t nameOff = be32(e);
        if (stringsOff + nameOff >= c->loaderSize) continue;
        c->libResolved[i] = FindRegistered((const char*)(L + stringsOff + nameOff)) >= 0;
    }
    OSErr rerr = Relocate(c);
    if (rerr) { SetMsg(msg, rerr == cfragUnresolvedErr ? gUnresolved : "relocation failed"); return rerr; }
    if (contiguous && c->hasTarget && c->target.protect)                       /* now the pages can take their final protection */
        for (int i = 0; i < c->sectionCount; i++)
            if (c->sections[i].base && c->sections[i].size)
                c->target.protect(c->target.ctx, c->sections[i].addr, c->sections[i].size, c->sections[i].kind);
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
    if (addr) *addr = (void*)(uintptr_t)(c->sections[section].addr + value);
    if (cls) *cls = (CFragSymbolClass)((be32(e) >> 24) & 0x0F);
    return true;
}

/* ---- the API ------------------------------------------------------------------------- */

OSErr GetMemFragment(const void* memAddr, UInt32 length, const char* fragName, CFragLoadOptions options,
                     CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    return GetMemFragmentEx(memAddr, length, fragName, options, NULL, connID, mainAddr, errMessage);
}

static Connection* NewConn(CFragConnectionID* id) {
    for (int i = 0; i < MAX_CONN; i++) if (!gConn[i].used) { gConn[i].used = true; *id = i + 1; return &gConn[i]; }
    return NULL;
}

OSErr GetMemFragmentEx(const void* memAddr, UInt32 length, const char* fragName, CFragLoadOptions options, const CFMLoadTarget* target,
                       CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    (void)options;
    if (!memAddr || !connID) return cfragFragmentUsageErr;
    CFragConnectionID id = 0;
    Connection* c = NewConn(&id);
    if (!c) { SetMsg(errMessage, "too many connections"); return cfragNoIDsErr; }
    if (target) { c->hasTarget = true; c->target = *target; }
    OSErr err = ParsePEF(c, (const uint8_t*)memAddr, length, errMessage);
    if (err) { FreeConn(c); return err; }
    if (fragName) { strncpy(c->name, fragName, sizeof c->name - 1); }
    *connID = id;
    if (mainAddr) *mainAddr = c->mainAddr;
#ifndef CFM_HOST
    if (c->initAddr && !c->hasTarget) {                                  /* the init routine: OSErr init(const CFragInitBlock*) */
        CFragInitBlock blk; blk.connectionID = id; blk.libName = c->name;
        OSErr ierr = ((OSErr (*)(const CFragInitBlock*))c->initAddr)(&blk);
        if (ierr) { FreeConn(c); *connID = 0; SetMsg(errMessage, "init routine failed"); return cfragInitFunctionErr; }
        c->initialized = true;
    }
#endif
    return 0;
}

OSErr GetSharedLibrary(const char* libName, CFragArchitecture archType, CFragLoadOptions options,
                       CFragConnectionID* connID, void** mainAddr, char* errMessage) {
    (void)archType; (void)options;
    if (!libName || !connID) return cfragFragmentUsageErr;
    int r = FindRegistered(libName);
    if (r < 0) {                                                         /* a fragment loaded from a file, by its name */
        for (int i = 0; i < MAX_CONN; i++)
            if (gConn[i].used && !gConn[i].builtin && strcmp(gConn[i].name, libName) == 0) { *connID = i + 1; if (mainAddr) *mainAddr = gConn[i].mainAddr; return 0; }
        SetMsg(errMessage, "library not found"); return cfragNoLibraryErr;
    }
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

void CFM_CloseTarget(void* ctx) {
    for (int i = 0; i < MAX_CONN; i++) if (gConn[i].used && gConn[i].hasTarget && gConn[i].target.ctx == ctx) FreeConn(&gConn[i]);
}

OSErr CloseConnection(CFragConnectionID* connID) {
    if (!connID) return cfragConnectionIDErr;
    Connection* c = Conn(*connID);
    if (!c) return cfragConnectionIDErr;
#ifndef CFM_HOST
    if (c->initialized && c->termAddr) ((void (*)(void))c->termAddr)();
#endif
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
    out->segType = be32(m + 32); out->segID = (SInt16)be16(m + 36);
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
