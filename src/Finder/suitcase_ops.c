/* suitcase_ops.c - see Finder/suitcase_ops.h. */
#include <string.h>
#include "Finder/suitcase_ops.h"
#include "Finder/resfork_edit.h"
#include "ResourceMgr/ResourceMgr.h"
#include "MemoryMgr/MemoryManager.h"
#include "FS/vfs_ops.h"

enum { kMaxSel = 96 };
#define kOwnerCreator 0x4D4F5652u    /* 'MOVR' */


/* A resource's contents, copied into a handle of its own (NULL if it cannot be read). */
static Handle fetch(VRefNum v, FileID f, const SuitcaseItem* it, char name[32], uint8_t* attrs) {
    Handle h = NULL;
    name[0] = 0; *attrs = it->attrs;
    if (Suitcase_IsBlessed(v, f)) {
        Handle r = GetResource(it->type, it->id);
        if (!r) return NULL;
        u32 len = GetHandleSize(r);
        h = NewHandle((Size)len);
        if (h) {
            memcpy(*h, *r, len);
            ResID id; ResType t; char nm[256] = "";
            GetResInfo(r, &id, &t, nm);
            strncpy(name, nm, 31); name[31] = 0;
        }
    } else {
        int32_t len = ResFork_Get(v, f, it->type, it->id, NULL, 0, NULL, NULL);
        if (len < 0) return NULL;
        h = NewHandle(len ? (Size)len : 1);
        if (h) {
            if (len) ResFork_Get(v, f, it->type, it->id, *h, (uint32_t)len, attrs, name);
            else ResFork_Get(v, f, it->type, it->id, name, 0, attrs, name);
            SetHandleSize(h, (u32)len);
        }
    }
    return h;
}

static bool id_taken(const SuitcaseItem* have, int nHave, uint32_t type, int16_t id) {
    for (int i = 0; i < nHave; i++) if (have[i].type == type && have[i].id == id) return true;
    return false;
}

/* The first free ID for the type: near the old one for ordinary resources, 12..31 for desk accessories. */
static int16_t fresh_id(const SuitcaseItem* have, int nHave, uint32_t type, int16_t wanted) {
    int16_t lo = type == 0x44525652 ? 12 : 128, hi = type == 0x44525652 ? 31 : 32000;
    for (int16_t i = lo; i <= hi; i++) if (!id_taken(have, nHave, type, i)) return i;
    (void)wanted;
    return wanted;
}

static void pascal_of(const char* s, unsigned char out[256]) { size_t l = strlen(s); if (l > 31) l = 31; out[0] = (unsigned char)l; memcpy(out + 1, s, l); }

/* Puts the resources into a suitcase: through the Resource Manager for the blessed System file, else as a file edit. */
static int store(VRefNum v, FileID f, const ResPut* in, int n) {
    if (Suitcase_IsBlessed(v, f)) {
        for (int i = 0; i < n; i++) {
            Handle h = NewHandle((Size)(in[i].len ? in[i].len : 1));
            if (!h) return -108;
            memcpy(*h, in[i].data, in[i].len);
            SetHandleSize(h, in[i].len);
            unsigned char p[256]; pascal_of(in[i].name ? in[i].name : "", p);
            AddResource(h, in[i].type, in[i].id, p);
            SetResAttrs(h, in[i].attrs);
            ChangedResource(h);
        }
        return 0;
    }
    return ResFork_Edit(v, f, NULL, 0, in, n);
}

int Suitcase_Remove(VRefNum v, FileID f, SuitcaseDest dest, const SuitcaseItem* sel, int n) {
    (void)dest;
    if (n <= 0) return 0;
    if (Suitcase_IsBlessed(v, f)) {
        int gone = 0;
        for (int i = 0; i < n; i++) {
            Handle h = GetResource(sel[i].type, sel[i].id);     /* a resource not yet loaded has no handle to remove until it is asked for */
            if (h) { RemoveResource(h); gone++; }
        }
        return gone;
    }
    ResRef out[kMaxSel];
    if (n > kMaxSel) n = kMaxSel;
    for (int i = 0; i < n; i++) { out[i].type = sel[i].type; out[i].id = sel[i].id; }
    return ResFork_Edit(v, f, out, n, NULL, 0) == 0 ? n : 0;
}

static bool may_remove_from(VRefNum v, FileID f, SuitcaseDest d) { return d != kDestSystem || Suitcase_IsBlessed(v, f); }

int Suitcase_Transfer(VRefNum sv, FileID sf, SuitcaseDest sd, const SuitcaseItem* sel, int n,
                      VRefNum dv, FileID df, SuitcaseDest dd, bool move, SuitcaseReport* rep) {
    static SuitcaseItem have[kMaxSel * 2];
    static ResPut put[kMaxSel]; static Handle held[kMaxSel]; static SuitcaseItem done[kMaxSel]; static char names[kMaxSel][32];
    SuitcaseReport local; if (!rep) rep = &local;
    memset(rep, 0, sizeof *rep);
    if (sv == dv && sf == df) return 0;                                 /* onto itself */
    int nHave = Suitcase_List(dv, df, dd, have, kMaxSel);       /* (listing a blessed System file first writes out any pending change, so the checks below see it) */
    /* Every resource the file holds counts for "taken", not only the ones the suitcase lists (a System file keeps its sounds and DRVRs under shared IDs) */
    int np = 0;
    if (n > kMaxSel) n = kMaxSel;
    for (int i = 0; i < n; i++) {
        SuitcaseClass cls = Suitcase_ClassOf(sel[i].type, sel[i].id, sel[i].attrs, sel[i].name);
        bool taken = id_taken(have, nHave, sel[i].type, sel[i].id) || ResFork_Get(dv, df, sel[i].type, sel[i].id, NULL, 0, NULL, NULL) >= 0;
        const char* why = NULL;
        SuitcaseDecision d = Suitcase_Decide(dd, cls, taken, &why);
        if (d == kDropRefuse) { rep->refused++; if (!rep->message) rep->message = why; continue; }
        uint8_t at; Handle h = fetch(sv, sf, &sel[i], names[np], &at);
        if (!h) { rep->refused++; continue; }
        int16_t id = sel[i].id;
        if (d == kDropRenumber) {
            id = fresh_id(have, nHave, sel[i].type, id);
            have[nHave < kMaxSel * 2 ? nHave++ : nHave - 1] = (SuitcaseItem){ sel[i].type, id, at, "" };
            rep->renumbered++;
        } else { rep->accepted++; if (nHave < kMaxSel * 2) have[nHave++] = (SuitcaseItem){ sel[i].type, id, at, "" }; }
        HLock(h);
        put[np] = (ResPut){ sel[i].type, id, at, names[np][0] ? names[np] : NULL, *h, GetHandleSize(h) };
        held[np] = h; done[np] = sel[i]; np++;
    }
    int ok = np && store(dv, df, put, np) == 0;
    for (int i = 0; i < np; i++) DisposeHandle(held[i]);
    if (!ok) { rep->accepted = rep->renumbered = 0; if (np) rep->refused += np; return 0; }
    if (move && may_remove_from(sv, sf, sd)) Suitcase_Remove(sv, sf, sd, done, np);
    return np;
}

static void unique_name(VRefNum v, DirID dir, const char* want, char out[64]) {
    CatEntry e;
    strncpy(out, want, 40); out[40] = 0;
    for (int i = 2; VFS_Lookup(v, dir, out, &e) && i < 100; i++) {
        size_t l = strlen(want); if (l > 36) l = 36;
        memcpy(out, want, l); out[l] = 0;
        char num[8]; int k = 0, t = i; char rev[6]; int r = 0;
        while (t) { rev[r++] = (char)('0' + t % 10); t /= 10; }
        num[k++] = ' '; while (r) num[k++] = rev[--r]; num[k] = 0;
        strcat(out, num);
    }
}

int Suitcase_ExtractTo(VRefNum sv, FileID sf, SuitcaseDest sd, const SuitcaseItem* sel, int n,
                       VRefNum dv, DirID dir, bool move, SuitcaseReport* rep) {
    static ResPut put[kMaxSel]; static Handle held[kMaxSel]; static SuitcaseItem done[kMaxSel]; static char names[kMaxSel][32];
    SuitcaseReport local; if (!rep) rep = &local;
    memset(rep, 0, sizeof *rep);
    if (n > kMaxSel) n = kMaxSel;
    int total = 0, ndone = 0;
    for (int pass = 0; pass < 2; pass++) {                              /* 0: sounds and the like -> 'suit'; 1: desk accessories -> 'dfil' */
        SuitcaseClass want = pass ? kClassDA : kClassOther;
        int np = 0;
        for (int i = 0; i < n; i++) {
            if (Suitcase_ClassOf(sel[i].type, sel[i].id, sel[i].attrs, sel[i].name) != want) continue;
            uint8_t at; Handle h = fetch(sv, sf, &sel[i], names[np], &at);
            if (!h) { rep->refused++; continue; }
            HLock(h);
            put[np] = (ResPut){ sel[i].type, sel[i].id, at, names[np][0] ? names[np] : NULL, *h, GetHandleSize(h) };
            held[np] = h; done[np] = sel[i]; np++;
        }
        if (!np) continue;
        char fname[64]; FileID nid = 0;
        unique_name(dv, dir, np == 1 ? (names[0][0] ? names[0] : done[0].name) : "Suitcase", fname);
        int e = ResFork_Create(dv, dir, fname, pass ? 0x6466696C : 0x73756974, kOwnerCreator, put, np, &nid);
        for (int i = 0; i < np; i++) DisposeHandle(held[i]);
        if (e) { rep->refused += np; continue; }
        rep->accepted += np; total += np;
        if (move && may_remove_from(sv, sf, sd)) Suitcase_Remove(sv, sf, sd, done, np);
        ndone++;
    }
    (void)ndone;
    return total;
}
