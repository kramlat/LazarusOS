/* Host test for the Code Fragment Manager: loads tests/cfm's generated PEF and checks the API. */
#include <stdio.h>
#define CFM_HOST 1
#include "../../src/CodeFragmentManager/CFM.c"
#include <stdio.h>

static int fails;
int test_host_twice(int x) { return x * 2; }
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint8_t buf[4096]; size_t n = fread(buf, 1, sizeof buf, f); fclose(f);

    CFragConnectionID id = 0; void* mainAddr = (void*)1; char msg[256] = "";
    CHECK(GetMemFragment(buf, (UInt32)n, "test", 0, &id, &mainAddr, msg) == 0);
    CHECK(id > 0);

    SInt32 count = 0; CHECK(CountSymbols(id, &count) == 0 && count == 2);
    void* a = NULL; CFragSymbolClass cls = 9;
    CHECK(FindSymbol(id, "add", &a, &cls) == 0 && a != NULL && cls == kCodeCFragSymbol);
    CHECK(be32((uint8_t*)a) == 0x488D0437u);                         /* the exported address holds the section's bytes */
    void* s = NULL; CHECK(FindSymbol(id, "sub", &s, NULL) == 0 && (uint8_t*)s == (uint8_t*)a + 8);
    CHECK(FindSymbol(id, "mul", &a, NULL) == cfragNoSymbolErr);
    char name[256]; CHECK(GetIndSymbol(id, 1, name, NULL, NULL) == 0 && name[0] == 3 && memcmp(name + 1, "sub", 3) == 0);
    CHECK(GetIndSymbol(id, 2, name, NULL, NULL) == cfragNoSymbolErr);

    CHECK(CFM_ImportedLibraryCount(id) == 1);
    char lib[64]; Boolean res = true; SInt32 sc = -1;
    CHECK(CFM_GetImportedLibrary(id, 0, lib, &sc, &res) == 0 && strcmp(lib, "InterfaceLib") == 0 && !res);

    /* a registered library resolves the import, and is itself a connection */
    static int dummy;
    static const CFMSymbol syms[] = { { "SysBeep", &dummy, kTVectorCFragSymbol } };
    CHECK(CFM_RegisterLibrary("InterfaceLib", syms, 1) == 0);
    CHECK(CFM_RegisterLibrary("InterfaceLib", syms, 1) == cfragDupRegistrationErr);
    CFragConnectionID id2 = 0, lc = 0;
    CHECK(GetMemFragment(buf, (UInt32)n, "again", 0, &id2, NULL, msg) == 0);
    CHECK(CFM_GetImportedLibrary(id2, 0, lib, &sc, &res) == 0 && res);
    CHECK(GetSharedLibrary("InterfaceLib", kPowerPCCFragArch, 0, &lc, NULL, msg) == 0);
    void* b = NULL; CHECK(FindSymbol(lc, "SysBeep", &b, &cls) == 0 && b == &dummy && cls == kTVectorCFragSymbol);
    CHECK(GetSharedLibrary("NoSuchLib", kPowerPCCFragArch, 0, &lc, NULL, msg) == cfragNoLibraryErr);

    CHECK(CloseConnection(&id) == 0 && id == kNoConnectionID);
    CHECK(CloseConnection(&id) == cfragConnectionIDErr);

    /* damage: wrong tag, wrong architecture, truncated, relocations present */
    static uint8_t bad[4096]; CFragConnectionID x = 0;
    memcpy(bad, buf, n); bad[0] = 'X';
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) == cfragFragmentFormatErr);
    memcpy(bad, buf, n); memcpy(bad + 8, "pwpc", 4);
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) == cfragArchitectureErr);   /* a PowerPC container is refused */
    CHECK(GetMemFragment(buf, 30, "bad", 0, &x, NULL, msg) == cfragFragmentFormatErr);
    memcpy(bad, buf, n); bad[96 + 16 + 32 + 3] = 1;                     /* loader: relocation section count = 1, but no header room */
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) != 0);   /* a relocation header that is not there fails the load */

    /* a 'cfrg' resource with a 'pwpc' member and an 'LO64' one */
    {
        uint8_t r[256]; memset(r, 0, sizeof r);
        r[11] = 1; r[29] = 2;                                           /* version 1, two members */
        uint32_t off = 30;
        const char* names[2] = { "PowerPC", "Lazarus" }; uint32_t archs[2] = { kPowerPCCFragArch, kLO64CFragArch };
        for (int i = 0; i < 2; i++) {
            uint8_t* m = r + off; uint32_t nl = (uint32_t)strlen(names[i]); uint32_t sz = (42 + 1 + nl + 3) & ~3u;
            m[0] = archs[i] >> 24; m[1] = archs[i] >> 16; m[2] = archs[i] >> 8; m[3] = archs[i];
            m[7] = 1; m[22] = kIsLib; m[23] = kOnDiskFlat; m[26] = 0x10 * (i + 1); m[31] = 0x40;   /* offset 0x1000 / 0x2000, length 0x40 */
            m[40] = sz >> 8; m[41] = sz; m[42] = (uint8_t)nl; memcpy(m + 43, names[i], nl);
            off += sz;
        }
        CHECK(CFM_CountCfrgMembers(r, off) == 2);
        CFragMember m;
        CHECK(CFM_FindCfrgMember(r, off, kLO64CFragArch, &m) == 0 && strcmp(m.name, "Lazarus") == 0 && m.offset == 0x2000 && m.length == 0x40 && m.where == kOnDiskFlat);
        CHECK(CFM_FindCfrgMember(r, off, kMotorola68KCFragArch, &m) == cfragArchitectureErr);
        CHECK(CFM_CountCfrgMembers(r, off - 4) == -1);                  /* truncated */
    }

    /* relocation, packed data and imports (tests/cfm/mkpef2.pl) */
    if (argc >= 4) {
        static uint8_t b2[4096]; FILE* g = fopen(argv[2], "rb"); size_t n2 = g ? fread(b2, 1, sizeof b2, g) : 0; if (g) fclose(g);
        static uint8_t b3[4096]; g = fopen(argv[3], "rb"); size_t n3 = g ? fread(b3, 1, sizeof b3, g) : 0; if (g) fclose(g);
        static int alphaV, betaV;
        static const CFMSymbol tl[] = { { "alpha", &alphaV, kCodeCFragSymbol }, { "beta", &betaV, kCodeCFragSymbol } };
        CHECK(CFM_RegisterLibrary("TestLib", tl, 2) == 0);

        CFragConnectionID c2 = 0;
        CHECK(GetMemFragment(b2, (UInt32)n2, "reloc", 0, &c2, NULL, msg) == 0);
        void *code = NULL, *data = NULL, *pk = NULL;
        CHECK(FindSymbol(c2, "code", &code, NULL) == 0 && FindSymbol(c2, "data", &data, NULL) == 0 && FindSymbol(c2, "packed", &pk, NULL) == 0);
        uint64_t* w = (uint64_t*)data; uint64_t C = (uint64_t)(uintptr_t)code, D = (uint64_t)(uintptr_t)data;
        CHECK(w[0] == 8 + C);                      /* BySectC */
        CHECK(w[1] == 0x10 + D);                   /* BySectD */
        CHECK(w[2] == (uint64_t)(uintptr_t)&alphaV);   /* SmByImport */
        CHECK(w[3] == (uint64_t)(uintptr_t)&betaV);    /* ImportRun, first */
        CHECK(w[4] == 0);                          /* ImportRun, a weak import that is not there */
        CHECK(w[5] == 0x20 + C && w[6] == 0x30 + D);   /* TVector8 */
        CHECK(w[7] == 0);                          /* IncrPosition skipped it */
        CHECK(w[8] == (uint64_t)(uintptr_t)pk);    /* SmBySection */
        CHECK(w[9] == D && w[10] == D && w[11] == D);  /* BySectD, then SmRepeat twice more */
        CHECK(w[12] == 0 && w[13] == D && w[14] == D && w[15] == 0);   /* SetPosition, then BySectDWithSkip */
        static const uint8_t want[25] = { 0,0,0, 'A','B','C','D', 'x','y','x','y','x','y', 'Z','a','b','Z','c','d','Z', 0,'p',0,'q',0 };
        CHECK(memcmp(pk, want, 25) == 0);          /* zero, block, repeat, repeat-block, repeat-zero */
        CHECK(((uint8_t*)pk)[25] == 0 && ((uint8_t*)pk)[31] == 0);   /* the rest of the section stays zero */
        CFM_ImportedLibraryCount(c2);
        CHECK(CloseConnection(&c2) == 0);

        CFragConnectionID c3 = 0;                  /* a strong import that is not there fails the load */
        CHECK(GetMemFragment(b3, (UInt32)n3, "strong", 0, &c3, NULL, msg) == cfragUnresolvedErr && c3 == 0);
    }

    /* a real library: C compiled to a shared object, converted by elf2pef.pl, loaded and run (argv[4]) */
    if (argc >= 5) {
        static uint8_t b4[65536]; FILE* g = fopen(argv[4], "rb"); size_t n4 = g ? fread(b4, 1, sizeof b4, g) : 0; if (g) fclose(g);
        static int hostValue = 4242;
        static int (*const hostTwice)(int) = NULL; (void)hostTwice;
        extern int test_host_twice(int);
        static const CFMSymbol hl[] = { { "host_twice", (void*)test_host_twice, kCodeCFragSymbol }, { "host_value", &hostValue, kDataCFragSymbol } };
        CHECK(CFM_RegisterLibrary("HostLib", hl, 2) == 0);
        CFragConnectionID sl = 0;
        CHECK(GetMemFragment(b4, (UInt32)n4, "SampleLib", 0, &sl, NULL, msg) == 0);
        int (*add)(int, int) = NULL; int (*call)(int, int) = NULL; int (*cnt)(void) = NULL; int (*hv)(void) = NULL;
        CHECK(FindSymbol(sl, "sample_add", (void**)&add, NULL) == 0 && FindSymbol(sl, "sample_call", (void**)&call, NULL) == 0);
        CHECK(FindSymbol(sl, "sample_count", (void**)&cnt, NULL) == 0 && FindSymbol(sl, "sample_host_value", (void**)&hv, NULL) == 0);
        if (add && call && cnt && hv) {
            CHECK(add(2, 40) == 42);
            CHECK(call(0, 5) == 6);                 /* through a RELATIVE-relocated pointer in the data */
            CHECK(call(1, 5) == 10);                /* through an imported function */
            CHECK(cnt() == 1 && cnt() == 2);        /* .bss */
            CHECK(hv() == 4242);                    /* an imported data symbol */
        }
        CHECK(CloseConnection(&sl) == 0);
    }

    /* a fat PEF64 file (scripts/mkfatpef.pl): the same library for three CPUs in one data fork, a 'cfrg' member each (argv[5], argv[6]) */
    if (argc >= 7) {
        static uint8_t fork[65536 * 4], cf[512];
        FILE* g = fopen(argv[5], "rb"); size_t nf = g ? fread(fork, 1, sizeof fork, g) : 0; if (g) fclose(g);
        g = fopen(argv[6], "rb"); size_t nc = g ? fread(cf, 1, sizeof cf, g) : 0; if (g) fclose(g);
        CHECK(CFM_CountCfrgMembers(cf, (UInt32)nc) == 3);
        CFragMember mo, ma, mr;
        CHECK(CFM_FindCfrgMember(cf, (UInt32)nc, kLO64CFragArch, &mo) == 0 && CFM_FindCfrgMember(cf, (UInt32)nc, 0x4C413634u /* 'LA64' */, &ma) == 0 &&
              CFM_FindCfrgMember(cf, (UInt32)nc, 0x4C523634u /* 'LR64' */, &mr) == 0);
        CHECK(strcmp(mo.name, "Sample") == 0 && mo.where == kOnDiskFlat && mo.usage == kIsLib);
        CHECK(mo.offset == 0 && ma.offset >= mo.offset + mo.length && mr.offset >= ma.offset + ma.length && mr.offset + mr.length == nf);   /* back to back, no overlap */
        CHECK(((mo.offset | ma.offset | mr.offset) & 15) == 0);                                                                         /* 16-byte aligned */
        CHECK(CFM_FindCfrgMember(cf, (UInt32)nc, kMotorola68KCFragArch, NULL) == cfragArchitectureErr);

        CFragConnectionID fc = 0; void* fa = NULL;
        CHECK(GetMemFragment(fork + mo.offset, mo.length, "Sample", 0, &fc, NULL, msg) == 0);       /* this CPU's slice loads and runs */
        int (*fadd)(int, int) = NULL;
        CHECK(FindSymbol(fc, "sample_add", (void**)&fadd, NULL) == 0 && fadd && fadd(20, 22) == 42);
        CHECK(CloseConnection(&fc) == 0);
        CHECK(GetMemFragment(fork + ma.offset, ma.length, "Sample", 0, &fc, &fa, msg) == cfragArchitectureErr);   /* another CPU's slice is refused */
        CHECK(GetMemFragment(fork + mr.offset, mr.length, "Sample", 0, &fc, &fa, msg) == cfragArchitectureErr);
    }

    printf(fails ? "%d FAILED\n" : "cfm: all checks passed\n", fails);
    return fails != 0;
}
